#!/usr/bin/env python3
"""Trace the ID-5100 CONTROLLER handshake, or explicitly program a pinned image."""
import argparse
from pathlib import Path
import secrets
import sys
import termios
import time

import dbg
import patcher
import update_main
import update_probe
import wirecodec as wire

BLOCK = 128
COMPARE_END = 0x4000
APP_ERASE_END = 0x85000
TRAILER_PAGE = 0xBF000
PROGRAM_END = 0xBF800
ERASED = b"\xff" * BLOCK


def expect(exchange, label, sent, expected, seconds):
    reply = exchange(label, sent, len(expected), seconds)
    if reply != expected:
        raise ValueError(f"{label}: expected {expected.hex(' ')}, received {reply.hex(' ') or 'timeout'}")


def handshake(version, seed, exchange):
    expect(exchange, "CONTROLLER select", wire.model_frame(2), b"\xaa", 8)
    # MAIN selects the relay before the head has switched from its app parser.
    # Before sync the head accepts only the model string, so repeat only this
    # packet, on silence or a stray byte (stale app traffic can sit in the
    # input queue). Every subsequent step runs immediately.
    for _ in range(8):
        reply = exchange("head model", b"ICOM3484F", 1, 1, flush=True)
        if reply == b"\x55":
            break
    if reply != b"\x55":
        raise ValueError(f"head model: expected 55, received {reply.hex(' ') or 'timeout'}")
    for label, sent, expected, seconds in (
        ("sync", b"\0", b"\0", 8),
        ("seed", bytes([seed]), bytes([seed ^ 0xff]), 8),
        ("variant", bytes([update_main.VARIANT]), b"\xaa", 8),
        ("head version", version, b"\xaa", 0.5),
    ):
        expect(exchange, label, sent, expected, seconds)


def head_frames(image):
    for offset in range(0, PROGRAM_END, BLOCK):
        body = image[offset:offset + BLOCK]
        compare = offset < COMPARE_END
        if not compare and body == ERASED:
            continue
        command = 8 if compare else 0
        frame = b"\xfe\xfe" + bytes([command]) + wire.escape(offset.to_bytes(3, "big") + body) + b"\xfd"
        yield ("compare" if compare else "write"), offset, frame


def program(image, loader, seed, exchange):
    chain = wire.Session.from_handshake(update_main.VARIANT, seed)
    expect(exchange, "loader preprocessing", chain.encode(loader), b"\xaa", 30)
    written = checked = 0
    for action, offset, frame in head_frames(image):
        expect(exchange, f"head {action} {offset:#07x}", chain.encode(frame), b"\xfb", 8)
        if action == "write":
            written += 1
            if written % 512 == 0:
                print(f"{written:,} CONTROLLER write frames acknowledged", flush=True)
        else:
            checked += 1
    checksum = sum(image[:PROGRAM_END]) & 0xFFFF
    closing = wire.SUM_SYNC + wire.escape(checksum.to_bytes(2, "big")) + b"\xfd"
    expect(exchange, "head image checksum", chain.encode(closing), b"\xfb", 8)
    expect(exchange, "head finish", chain.encode(wire.END_FRAME), b"EXIT ", 8)
    return checked, written


def prepare(candidate, expected_sha256):
    raw, build, official = patcher.load_artifact(candidate)
    if expected_sha256 is not None and patcher.sha256(raw) != expected_sha256.lower():
        raise ValueError("candidate artifact SHA-256 does not match --expect-sha256")
    image = patcher.extract(raw, build, verify_hashes=official)
    official_raw, official_build = patcher.load_official(update_main.STOCK)
    stock = patcher.extract(official_raw, official_build).plaintext
    for name, data in stock.items():
        if name not in ("M_app", "F_app") and image.plaintext[name] != data:
            raise ValueError(f"{name} differs from pinned E8")
    head, original = image.plaintext["F_app"], stock["F_app"]
    if head[:COMPARE_END] != original[:COMPARE_END] or head[TRAILER_PAGE:] != original[TRAILER_PAGE:]:
        raise ValueError("head boot block or trailer differs from pinned E8")
    if head[APP_ERASE_END:TRAILER_PAGE] != b"\xff" * (TRAILER_PAGE - APP_ERASE_END):
        raise ValueError("head image contains data outside erased app pages")
    return image, official


def run(candidate, utility, path, expected_sha256, write, from_head):
    image, official = prepare(candidate, expected_sha256)
    versions = patcher.installed_versions(image, allow_version_drift=not official)
    port = dbg.Port(path, 9600)
    try:
        block = update_main.enter_listener(port, utility, controller_version=from_head)
        identity = patcher.check_identity_block(block)
        selection = patcher.install_selection(image, identity, allow_version_drift=not official)
        differences = [result["cpu"] for result in selection["comparisons"] if result["relation"] != "equal"]
        if differences != ["CONTROLLER"]:
            raise ValueError(f"refused: live identity differs for {differences}, expected only CONTROLLER")
        print("Live identity: " + ", ".join(record.decode("ascii") for record in identity.values()), flush=True)

        def exchange(label, sent, length, wait, flush=False):
            if flush:
                termios.tcflush(port.fd, termios.TCIFLUSH)
            started = time.monotonic()
            update_main.write_all(port.fd, sent, wait)
            reply = update_main.read_exact(port.fd, length, wait)
            if not label.startswith(("head compare ", "head write ")):
                packet = sent.hex(' ') if len(sent) <= 16 else f"{len(sent)} bytes"
                print(f"{label}: {packet} → {reply.hex(' ') or 'timeout'} "
                      f"({(time.monotonic() - started) * 1000:.0f} ms)", flush=True)
            return reply

        seed = secrets.randbelow(256)
        handshake(versions["CONTROLLER"], seed, exchange)
        loader = image.plaintext["F_loader"]
        length = wire.length_frame(len(loader))
        expect(exchange, "loader length", length, length, 15)
        if not write:
            print("Head accepted the complete handshake. Stopped before sending the loader.")
            return
        checked, written = program(image.plaintext["F_app"], loader, seed, exchange)
        termios.tcdrain(port.fd)
        time.sleep(3)
        print(f"{checked} comparisons and {written:,} writes acknowledged.", flush=True)
        reply = update_probe.probe(port.fd, 3, 0.8)
        if reply is None:
            raise ValueError("finish acknowledged, but post-update identity did not return")
        after = patcher.check_identity_block(reply)
        print("Post-update identity: " + ", ".join(record.decode("ascii") for record in after.values()), flush=True)
        if after not in (identity, versions):
            raise ValueError("head update finished with unexpected versions")
        update_main.close_update(reply, after,
                                 lambda payload, wait: update_main.write_all(port.fd, payload, wait),
                                 lambda length, wait: update_main.read_exact(port.fd, length, wait))
        time.sleep(3)
        if after != versions:
            raise ValueError("write and finish acknowledged, but the head still reports its previous version")
    finally:
        port.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("--enter-with", type=Path, required=True)
    parser.add_argument("--port", default=update_probe.DEFAULT_PORT)
    parser.add_argument("--expect-sha256")
    parser.add_argument("--from-head", default="1.21-000", help="expected currently installed head version")
    parser.add_argument("--write", action="store_true", help="send the loader and program CONTROLLER")
    args = parser.parse_args()
    if args.write and args.expect_sha256 is None:
        parser.error("--write requires --expect-sha256")
    try:
        from_head = args.from_head.encode("ascii")
        patcher.check_identity_record("CONTROLLER", from_head)
        run(args.candidate, args.enter_with, args.port, args.expect_sha256, args.write, from_head)
    except (OSError, termios.error, ValueError, patcher.PatcherError) as exc:
        print(f"head update: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
