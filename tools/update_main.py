#!/usr/bin/env python3
"""Native ID-5100 MAIN preparation, transcript replay and readback."""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import secrets
import select
from pathlib import Path
import sys
import termios
import time

import cfw_build
import dbg
import patcher
import update_probe
import wirecodec as wire

STOCK = Path(__file__).resolve().parents[1] / "extracted/5100_fu_release_e8.exe"
FLASH = 0xFFF00000
PROTECTED = 0xFBF00
BOOT = 0xFC000
VARIANT = 0x1E
ENTRY_AT = 0x1E400
ENTRY_SIZE = 0x400
# Remote entry is gated on the code that serves it, not on a version list.
# The platform at 0xFFFFB000 handles the debug link and the reset into the
# stock update listener; the RAM utility re-checks magics, layout revisions
# and idle state on the radio and refuses (code 1/2) on anything else.
PLATFORM_AT, PLATFORM_SIZE = 0xFFFFB000, 2504
QUALIFIED_PLATFORMS = {
    # 1.84-E00 (also 1.85-E00, 1.86-E00): check-entry and a remote write
    # (1.84 -> 1.85) passed live on 2026-12-14 with update-entry-184.bin.
    "495edbdf4ffa32f2ba9d4dd858ae5fdc6a207b7d74e8725ad21890e4b77ad846",
    # Launcher builds 1.94-E00 to 1.96-E00: check-entry --qualify passed live
    # on 2026-12-21 with the same utility.
    "02521795e9f1848c75ae36c5f0f8fa99997d9c52a8dc29ed45f8013cef5ee707",
}
MESSAGE_AWARE_ENTRY = "c82cb943eb3f77d1b8f78a83cda879d7a124c2079d3a08968a5e78bf5f68cc31"
LEGACY_TRIGGERS = (b"1.54-E00", b"1.55-E00", b"1.56-E00", b"1.57-E00", b"1.58-E00",
                   b"1.59-E00", b"1.60-E00",
                   b"1.61-E00", b"1.62-E00", b"1.63-E00", b"1.64-E00", b"1.65-E00", b"1.66-E00", b"1.67-E00", b"1.68-E00",
                   b"1.71-E00", b"1.73-E00", b"1.80-E00", b"1.82-E00",
                   # 1.83: platform and update utility byte-identical to 1.82
                   # (see docs/INSTALL.md). Run the non-writing check-entry first.
                   b"1.83-E00")


def prepare(candidate: Path, stock: Path, expected_sha256: str | None = None, *, from_head=None):
    raw, build, official = patcher.load_artifact(candidate)
    if expected_sha256 is not None and patcher.sha256(raw) != expected_sha256.lower():
        raise ValueError("candidate artifact SHA-256 does not match --expect-sha256")
    reference, reference_build = patcher.load_official(stock)
    original = patcher.extract(reference, reference_build).plaintext
    image = patcher.extract(raw, build, verify_hashes=official)
    main = image.plaintext["M_app"]
    for name, data in original.items():
        if name != "M_app" and image.plaintext[name] != data:
            raise ValueError(f"{name} differs from pinned E8")
    before = original["M_app"]
    if main[PROTECTED:] != before[PROTECTED:]:
        raise ValueError("protected MAIN tail differs from pinned E8")
    if main[0x489:0x49a] != before[0x489:0x49a]:
        raise ValueError("MAIN boot handshake version strings changed")
    versions = patcher.installed_versions(image, allow_version_drift=not official)
    patcher.check_identity_record("MAIN", versions["MAIN"])
    patcher.check_boot_version(versions["MAIN"])
    if versions["MAIN"][5:] != b"E00":
        raise ValueError("expected MAIN E00 variant")
    if from_head is not None:
        patcher.check_identity_record("CONTROLLER", from_head)
        # Neither transfer path selects CONTROLLER. Expect its installed version.
        versions["CONTROLLER"] = from_head
    return raw, image, before, versions


def plan(prepared, identity_block):
    raw, image, before, versions = prepared
    recovery = identity_block == b"".join(
        patcher.PLACEHOLDER_MASKS[cpu] for cpu in patcher.IDENTITY_WIRE_ORDER
    )
    if recovery:
        identity = patcher.parse_identity_block(identity_block)
        selected = "MAIN"
    else:
        identity = patcher.check_identity_block(identity_block)
        if any(identity[cpu] != versions[cpu] for cpu in versions if cpu != "MAIN"):
            raise ValueError("companion versions differ from E8")
        if identity["MAIN"][5:] != b"E00":
            raise ValueError("radio MAIN variant differs from E8")
        # Icom's updater picks a CPU by version difference. This one always
        # writes MAIN, so every build can share one version (cfw_build.FAMILY).
        selected = "MAIN"
    main = image.plaintext["M_app"]
    return {
        "artifact_sha256": patcher.sha256(raw),
        "main_sha256": patcher.sha256(main),
        "identity": {cpu: record.decode("ascii") for cpu, record in identity.items()},
        "source": "resident boot server" if recovery else "app update listener",
        "candidate_build": cfw_build.from_image(main),
        "candidate_main": versions["MAIN"].decode("ascii"),
        "selected": selected,
        "bulk_blocks": sum(body != ERASED for _, body in blocks(main, 0, BOOT)),
        "protected_blocks_sent": 0,
        "changed_blocks_vs_stock": len(changed_offsets(main, before)),
        "sum16": f"{sum(main) & 0xffff:04x}",
    }


ERASED = b"\xff" * wire.BLOCK


def blocks(image, start, stop):
    for offset in range(start, stop, wire.BLOCK):
        yield offset, image[offset:offset + wire.BLOCK]


def changed_offsets(image, before):
    return [offset for offset, body in blocks(image, 0, len(image))
            if body != before[offset:offset + wire.BLOCK]]


def main_frames(image, *, stock_replay=False):
    if stock_replay:
        for offset, body in blocks(image, BOOT, len(image)):
            yield wire.build_frame("addressed", wire.MAIN_APP_BASE + offset, body)
    for offset, body in blocks(image, 0, BOOT):
        if body != ERASED:
            yield wire.build_frame("bulk", wire.MAIN_APP_BASE + offset, body)
    yield wire.SUM_SYNC + wire.escape((sum(image) & 0xffff).to_bytes(2, "big")) + b"\xfd"


def replay(candidate, stock, capture, log):
    _, image, _, _ = prepare(candidate, stock)
    variant, seed = wire.handshake_from_log(str(log))
    if variant != VARIANT:
        raise ValueError(f"unexpected E8 variant {variant:#x}")
    chain = wire.Session.from_handshake(variant, seed)
    chain.encode(image.plaintext["M_loader"])
    actual = b"".join(chain.encode(frame) for frame in main_frames(image.plaintext["M_app"], stock_replay=True))
    actual += chain.encode(wire.END_FRAME) + wire.BOOT_MODE_ON
    expected = capture.read_bytes()
    if actual != expected:
        mismatch = next((i for i, (a, b) in enumerate(zip(actual, expected)) if a != b),
                        min(len(actual), len(expected)))
        raise ValueError(f"capture differs at byte {mismatch:,} ({len(actual):,} generated, "
                         f"{len(expected):,} captured)")
    return len(actual)


def write_all(fd, data, timeout):
    deadline = time.monotonic() + timeout
    view = memoryview(data)
    while view:
        if not select.select([], [fd], [], max(0, deadline - time.monotonic()))[1]:
            raise TimeoutError("serial send timed out")
        try:
            count = os.write(fd, view)
        except BlockingIOError:
            continue
        if not count:
            raise OSError("serial port stopped accepting data")
        view = view[count:]


def read_exact(fd, length, timeout):
    deadline = time.monotonic() + timeout
    received = bytearray()
    while len(received) < length:
        if not select.select([fd], [], [], max(0, deadline - time.monotonic()))[0]:
            break
        try:
            part = os.read(fd, length - len(received))
        except BlockingIOError:
            continue
        if not part:
            break
        received.extend(part)
    return bytes(received)


def transfer(image, loader, version, seed, send, receive):
    """Run a one-shot MAIN session. The caller owns identity and transport."""
    erasable = False  # the boot block erases only after the whole loader

    def expect(label, outgoing, expected, wait):
        try:
            send(outgoing, wait)
            actual = receive(len(expected), wait)
        except OSError as exc:
            raise OSError(f"{label}: {exc}") from exc
        if actual != expected:
            reply = actual.hex(" ") if actual else "timeout"
            hint = "" if erasable else "; nothing was erased, restart the radio before retrying"
            raise ValueError(f"{label}: expected {expected.hex(' ')}, received {reply}{hint}")

    expect("MAIN select", wire.model_frame(1), b"\xaa", 8)
    expect("model", b"ICOM3484M", b"\x55", 8)
    expect("sync", b"\0", b"\0", 8)
    expect("seed", bytes([seed]), bytes([seed ^ 0xff]), 8)
    expect("variant", bytes([VARIANT]), b"\xaa", 8)
    expect("version", version, b"\xaa", 0.5)
    length = wire.length_frame(len(loader))
    expect("loader length", length, length, 8)

    chain = wire.Session.from_handshake(VARIANT, seed)
    # FFFFC56C..FFFFC590 decodes and stores each loader byte without
    # transmitting. The next reply follows stock erase at FFFFC5DE.
    erasable = True
    expect("loader preprocessing", chain.encode(loader), b"\xaa", 30)

    for index, frame in enumerate(main_frames(image), 1):
        label = "MAIN checksum" if frame.startswith(wire.SUM_SYNC) else f"MAIN frame {index}"
        expect(label, chain.encode(frame), b"\xfb", 12)
        if index % 512 == 0:
            print(f"{index:,} MAIN frames verified", file=sys.stderr)
    # The stock loader resets here and sends no final ACK.
    send(chain.encode(wire.END_FRAME), 8)
    return index - 1


def close_update(identity, versions, send, receive):
    """Exit the app listener if stock reset returned there after programming."""
    if identity is None:
        return False
    if patcher.parse_identity_block(identity) != versions:
        raise ValueError("post-write update listener reported unexpected versions")
    send(wire.WAKE_MODE_OFF, 1)
    if receive(1, 1) != b"\xaa":
        raise ValueError("app listener did not acknowledge wake-mode-off")
    return True


def enter_listener(port, utility, *, controller_version=None, qualify=False):
    reply = port.request("P")
    if reply not in ("pNI7O3", "pNI7O4"):
        raise ValueError("remote entry requires the integrated debug platform")
    port.learn_version(reply)
    trigger = dbg.peek(port, FLASH + 0x480, 8)
    if dbg.peek(port, dbg.MOD_PTR, 4) != bytes(4):
        raise ValueError("unload the active RAM module before remote update")
    binary = utility.read_bytes()
    legacy = trigger in LEGACY_TRIGGERS
    if not legacy:
        # 1.84 onward: the installed platform must be one proven live, and only
        # the message-aware utility (it also refuses a pending phone message).
        port.layout = dict(port.layout, read=32, write=32)
        platform = hashlib.sha256(dbg.peek(port, PLATFORM_AT, PLATFORM_SIZE)).hexdigest()
        if qualify and platform not in QUALIFIED_PLATFORMS:
            # Only the no-write check-entry asks for this: it earns the receipt.
            print(f"qualifying platform {platform}")
        elif platform not in QUALIFIED_PLATFORMS:
            raise ValueError(f"remote entry is unqualified for {trigger!r}: installed platform "
                             f"{platform[:16]}... has no live entry receipt; use QUICK")
        if hashlib.sha256(binary).hexdigest() != MESSAGE_AWARE_ENTRY:
            raise ValueError("this platform requires the message-aware update-entry-184.bin")
    if not binary or len(binary) > ENTRY_SIZE or len(binary) % 4:
        raise ValueError("invalid update-entry utility size")
    if not legacy or trigger in (b"1.73-E00", b"1.80-E00", b"1.82-E00", b"1.83-E00"):
        # Use short RAM frames at 9600 baud. Always verify the entire
        # utility before requesting the one-shot reset.
        port.layout = dict(port.layout, read=32, write=32)
    dbg.upload(port, binary, ENTRY_AT)
    response = port.request(f"C{ENTRY_AT:08X}", timeout=1)
    if response is not None:
        code = dbg.check(response, "c")[8:]
        reason = {"00000001": "stock state or firmware layout differs",
                  "00000002": "voice, APRS TX or settings operation active"}
        raise ValueError(f"remote entry refused: {reason.get(code, code)}")

    # The successful call resets before replying. The identity is its receipt.
    update_probe.configure_port(port.fd)
    block = update_probe.probe(port.fd, 12, 0.6)
    if block is None:
        raise ValueError("no update listener after remote request")
    versions = {**patcher.STOCK_IDENTITY, "MAIN": trigger}
    if controller_version is not None:
        versions["CONTROLLER"] = controller_version
    if patcher.parse_identity_block(block) != versions:
        raise ValueError("remote update listener reported unexpected versions")
    return block


def enter_and_return(utility, path, baud, *, from_head=None, qualify=False):
    port = dbg.Port(path, baud)
    try:
        identity = enter_listener(port, utility, controller_version=from_head, qualify=qualify)
        versions = patcher.parse_identity_block(identity)
        close_update(identity, versions,
                     lambda data, wait: write_all(port.fd, data, wait),
                     lambda length, wait: read_exact(port.fd, length, wait))
        time.sleep(3)
        port.switch(baud)
        for _ in range(3):
            reply = port.request("P")
            if reply in ("pNI7O3", "pNI7O4"):
                print(f"Remote QUICK identity {versions['MAIN'].decode('ascii')}; "
                      f"normal debug returned as {reply[1:]}")
                return
        raise ValueError("wake-mode-off acknowledged; normal debug did not return")
    finally:
        port.close()


def program_main(fd, prepared, block):
    _, image, _, versions = prepared
    report = plan(prepared, block)
    print(json.dumps(report, indent=2), flush=True)

    def send(data, wait):
        write_all(fd, data, wait)

    def receive(length, wait):
        return read_exact(fd, length, wait)

    try:
        frames = transfer(image.plaintext["M_app"], image.plaintext["M_loader"],
                          versions["MAIN"], secrets.randbelow(256), send, receive)
        termios.tcdrain(fd)
        time.sleep(5)  # cable lines held through the stock loader's reset
        if close_update(update_probe.probe(fd, 2, 0.6), versions, send, receive):
            time.sleep(3)  # app listener resets after acknowledging wake-mode-off
    except (OSError, termios.error, ValueError, KeyboardInterrupt):
        print("MAIN session interrupted; use QUICK or the resident boot server "
              "and the preserved updater for recovery.", file=sys.stderr)
        raise
    print(f"{frames:,} MAIN data frames and closing checksum acknowledged. "
          f"Finish sent. Check that the radio reports {report['candidate_build']}, then run readback.")


def write_main(candidate, stock, path, utility=None, baud=9600, *, expected_sha256=None, from_head=None):
    prepared = prepare(candidate, stock, expected_sha256, from_head=from_head)
    if utility is not None:
        port = dbg.Port(path, baud)
        try:
            block = enter_listener(port, utility, controller_version=from_head)
            program_main(port.fd, prepared, block)
        finally:
            port.close()
        return

    fd = update_probe.open_port(path)
    try:
        block = update_probe.probe(fd, 3, 0.6)
        if block is None:
            raise ValueError("no identity reply; power on holding QUICK")
        program_main(fd, prepared, block)
    finally:
        os.close(fd)


def identity_from_port(path):
    fd = update_probe.open_port(path)
    try:
        block = update_probe.probe(fd, 3, 0.6)
    finally:
        os.close(fd)
    if block is None:
        raise ValueError("no identity reply; power on holding QUICK")
    return block


def read_debug_block(port, address):
    block = bytearray()
    for offset in range(0, wire.BLOCK, 48):
        at = address + offset
        count = min(48, wire.BLOCK - offset)
        payload = f"R{at:08X}{count:02X}"
        for attempt in range(2):
            response = port.request(payload)
            if response is not None:
                break
            if not attempt:
                # The resident SCI5 watchdog may recover after the request deadline.
                time.sleep(1)
        prefix = f"r{at:08X}"
        if not response or not response.startswith(prefix):
            raise ValueError(f"MAIN readback at {at:#010x}: unexpected reply {response!r}")
        data = bytes.fromhex(response[len(prefix):])
        if len(data) != count:
            raise ValueError(f"MAIN readback at {at:#010x}: short reply")
        block.extend(data)
    return bytes(block)


def readback(candidate, stock, path, baud, full):
    _, extraction, before, _ = prepare(candidate, stock)
    main = extraction.plaintext["M_app"]
    if full:
        offsets = range(0, len(main), wire.BLOCK)
    else:
        offsets = sorted({0x400, PROTECTED, BOOT, len(main) - wire.BLOCK,
                          *changed_offsets(main, before)})
    port = dbg.Port(path, baud)
    try:
        response = port.request("P")
        if not response or not response.startswith("pNI7O"):
            raise ValueError("normal-mode MAIN debug link is unavailable")
        port.learn_version(response)
        for offset in offsets:
            actual = read_debug_block(port, FLASH + offset)
            expected = main[offset:offset + wire.BLOCK]
            if actual != expected:
                mismatch = next((i for i, (a, b) in enumerate(zip(actual, expected))
                                 if a != b), min(len(actual), len(expected)))
                raise ValueError(f"MAIN readback mismatch at {FLASH + offset + mismatch:#010x}")
    finally:
        port.close()
    return len(offsets) * wire.BLOCK


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stock", type=Path, default=STOCK)
    parser.add_argument("--port", default=update_probe.DEFAULT_PORT)
    commands = parser.add_subparsers(dest="command", required=True)
    dry = commands.add_parser("dry-run", help="validate an image and preview MAIN selection")
    dry.add_argument("candidate", type=Path)
    dry.add_argument("--identity", help="offline comma-separated MAIN,SUB,CONTROLLER,DSP versions")
    capture = commands.add_parser("replay", help="reproduce a matching stock updater capture offline")
    capture.add_argument("candidate", type=Path)
    capture.add_argument("--stream", type=Path, default=Path(wire.CAPTURE_STREAM))
    capture.add_argument("--log", type=Path, default=Path(wire.CAPTURE_LOG))
    verify = commands.add_parser("readback", help="compare installed MAIN over the normal-mode debug link")
    verify.add_argument("candidate", type=Path)
    verify.add_argument("--baud", type=int, default=9600)
    verify.add_argument("--full", action="store_true")
    writer = commands.add_parser("write", help="program MAIN from QUICK, or from normal mode with --enter-with")
    writer.add_argument("candidate", type=Path)
    writer.add_argument("--enter-with", type=Path, help="enter QUICK from normal mode using the RAM utility")
    writer.add_argument("--baud", type=int, default=9600, help="normal debug baud for remote entry")
    for command in (dry, writer):
        command.add_argument("--expect-sha256", help="verify the candidate artifact before serial I/O")
        command.add_argument("--from-head", type=lambda value: value.encode("ascii"),
                             help="expected installed CONTROLLER version for the MAIN-only operation")
    cycle = commands.add_parser("check-entry", help="remotely enter update mode, query identity and return")
    cycle.add_argument("utility", type=Path)
    cycle.add_argument("--from-head", type=lambda value: value.encode("ascii"),
                       help="expected installed CONTROLLER version for the no-write cycle")
    cycle.add_argument("--baud", type=int, default=9600)
    cycle.add_argument("--qualify", action="store_true",
                       help="run the no-write cycle on a platform without a receipt")
    entry = commands.add_parser("enter", help="leave the radio in the app update listener for the vendor updater")
    entry.add_argument("utility", type=Path)
    entry.add_argument("--baud", type=int, default=9600)
    commands.add_parser("identity", help="read QUICK or resident boot-server identity")
    args = parser.parse_args()
    try:
        if args.command == "replay":
            size = replay(args.candidate, args.stock, args.stream, args.log)
            print(f"{size:,} bytes match the capture")
        elif args.command == "readback":
            size = readback(args.candidate, args.stock, args.port, args.baud, args.full)
            print(f"{size:,} MAIN bytes verified ({'full image' if args.full else 'sampled blocks'})")
        elif args.command == "write":
            write_main(args.candidate, args.stock, args.port, args.enter_with, args.baud,
                       expected_sha256=args.expect_sha256, from_head=args.from_head)
        elif args.command == "check-entry":
            enter_and_return(args.utility, args.port, args.baud, from_head=args.from_head, qualify=args.qualify)
        elif args.command == "enter":
            port = dbg.Port(args.port, args.baud)
            try:
                identity = patcher.parse_identity_block(enter_listener(port, args.utility))
            finally:
                port.close()
            print(json.dumps({cpu: rec.decode("ascii") for cpu, rec in identity.items()}, indent=2))
        elif args.command == "identity":
            identity = patcher.parse_identity_block(identity_from_port(args.port))
            print(json.dumps({cpu: rec.decode("ascii") for cpu, rec in identity.items()}, indent=2))
        else:
            prepared = prepare(args.candidate, args.stock, args.expect_sha256, from_head=args.from_head)
            block = (b"".join(record.strip().encode("ascii") for record in args.identity.split(","))
                     if args.identity is not None else identity_from_port(args.port))
            print(json.dumps(plan(prepared, block), indent=2))
    except KeyboardInterrupt:
        parser.exit(130, "update: interrupted\n")
    except (OSError, termios.error, ValueError, patcher.PatcherError) as exc:
        parser.exit(1, f"update: {exc}\n")


if __name__ == "__main__":
    main()
