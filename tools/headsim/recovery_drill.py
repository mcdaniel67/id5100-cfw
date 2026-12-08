#!/usr/bin/env python3
"""Simulated CONTROLLER recovery drill (notes/HEAD-UI.md).

Runs the real head boot block with the install-trailer app pointer erased (a
blank or interrupted head app) and plays the stock updater's CONTROLLER
sequence on USART3, the bytes MAIN relays, exactly as captured from the stock
updater's protocol: model string, zero echo, seed, variant, version frame,
loader length, then the real chain-encoded CONTROLLER loader. The optional
flash model verifies complete restore and interrupted boot in Unicorn.

    work/venv/bin/python tools/headsim/recovery_drill.py
"""
from __future__ import annotations

import argparse
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import sim  # noqa: E402
from display_drill import DisplayDrill, RETURN, STACK, link_frame  # noqa: E402
import update_head  # noqa: E402
import wirecodec  # noqa: E402
from unicorn import UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE  # noqa: E402
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_SP  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
PORT = "USART3"
SEED, VARIANT = 0xB9, 0x1E


PAGE = 0x800
BLOCK = 128
COMPARE_END = 0x4000
PROGRAM_END = 0xBF800
APP_ENTRY = 0x08031182
AIRCR = 0xE000ED0C

# Pages actually requested by the stock boot code after the loader arrives.
APP_PAGES = {sim.FLASH + offset for offset in range(0x4000, 0x85000, PAGE)}
APP_PAGES.add(sim.FLASH + 0xBF000)


class FlashModel:
    """Immediate page erase and programming, with the app window enforced."""
    def __init__(self, head):
        self.pages = []
        self.programmed = set()
        self.reset_requested = False
        self.bank_address = {}
        head.uc.hook_add(UC_HOOK_MEM_WRITE, self._control,
                         begin=sim.FLASH_IF, end=sim.FLASH_IF + 0x60)
        head.uc.hook_add(UC_HOOK_MEM_READ, self._control_read,
                         begin=sim.FLASH_IF + 0x10, end=sim.FLASH_IF + 0x50)
        head.uc.hook_add(UC_HOOK_MEM_WRITE, self._program,
                         begin=sim.FLASH, end=sim.FLASH + sim.FLASH_SZ - 1)
        head.uc.hook_add(UC_HOOK_MEM_WRITE, self._reset, begin=AIRCR, end=AIRCR)

    def _control_read(self, uc, kind, addr, size, value, user):
        if addr - sim.FLASH_IF in (0x10, 0x50):
            value = int.from_bytes(uc.mem_read(addr, size), "little")
            uc.mem_write(addr, (value & ~0x40).to_bytes(size, "little"))

    def _control(self, uc, kind, addr, size, value, user):
        off = addr - sim.FLASH_IF
        if off in (0x14, 0x54):
            self.bank_address[off - 4] = value
        if off not in (0x10, 0x50) or value & 0x42 != 0x42:
            return
        page = self.bank_address.get(off)
        if page not in APP_PAGES:
            raise RuntimeError(f"unexpected CONTROLLER erase request at {page!r}")
        self.pages.append(page)
        uc.mem_write(page, b"\xff" * PAGE)

    def _program(self, uc, kind, addr, size, value, user):
        if size != 2 or addr % 2 or (addr & -PAGE) not in APP_PAGES:
            raise RuntimeError(f"out-of-window CONTROLLER program at {addr:#x}")
        old = int.from_bytes(uc.mem_read(addr, 2), "little")
        if old & value != value:
            raise RuntimeError(f"CONTROLLER program requires an erase at {addr:#x}")
        if addr in self.programmed:
            raise RuntimeError(f"duplicate CONTROLLER halfword program at {addr:#x}")
        self.programmed.add(addr)

    def _reset(self, uc, kind, addr, size, value, user):
        self.reset_requested = (value & 0xFFFF0004) == 0x05FA0004


def check_reboot(image, entry):
    reboot = sim.Head(image, erase_trailer=False)
    reboot.uc.emu_start(reboot.reset() | 1, entry, count=1_000_000)
    if reboot.uc.reg_read(UC_ARM_REG_PC) != entry:
        raise RuntimeError("CONTROLLER did not branch to the restored app")


def check_erased_trailer(image):
    at = sim.TRAILER_APP_PTR - sim.FLASH
    if image[at:at + 4] != b"\xff" * 4:
        raise RuntimeError("interrupted head app still carries an app pointer")
    interrupted = sim.Head(image, erase_trailer=False)
    interrupted.uc.emu_start(interrupted.reset() | 1, 0, count=500_000)
    if interrupted.exchange(PORT, b"ICOM3484F", 1) != b"\x55":
        raise RuntimeError("interrupted head app did not return to the boot listener")


def check_partial_trailer(image):
    # Interrupt between the two halfwords in the stock ascending program loop.
    partial = bytearray(image)
    at = sim.TRAILER_APP_PTR - sim.FLASH
    partial[at + 2:at + 4] = b"\xff\xff"
    target = int.from_bytes(partial[at:at + 4], "little") & ~1
    reboot = sim.Head(partial, erase_trailer=False)
    branch = 0x08001618  # BLX R0 to the app pointer after the trampoline check
    reboot.uc.emu_start(reboot.reset() | 1, branch, count=500_000)
    if (reboot.uc.reg_read(UC_ARM_REG_PC) != branch or
            reboot.uc.reg_read(UC_ARM_REG_R0) != target | 1):
        raise RuntimeError("partial head trailer did not reach expected branch")
    return target


def restore(head, flash, image, chain, *, stock):
    if len(flash.pages) != len(APP_PAGES) or set(flash.pages) != APP_PAGES:
        raise RuntimeError(f"stock CONTROLLER erase coverage changed ({len(flash.pages)} requests)")
    if flash.pages[0] != sim.FLASH + 0xBF000:
        raise RuntimeError("stock CONTROLLER did not erase the trailer page first")
    check_erased_trailer(bytes(head.uc.mem_read(sim.FLASH, len(image))))

    def frame(command, offset):
        body = offset.to_bytes(3, "big") + image[offset:offset + BLOCK]
        return b"\xfe\xfe" + bytes([command]) + wirecodec.escape(body) + b"\xfd"

    def require_acks(frames):
        pending = bytearray()
        count = 0
        for packet in frames:
            pending.extend(chain.encode(packet))
            count += 1
            if count % 32 == 0:
                check_ack_batch(pending, 32)
                pending.clear()
        if pending:
            check_ack_batch(pending, count % 32)
        return count

    def check_ack_batch(pending, frames):
        if head.exchange(PORT, bytes(pending), frames) != b"\xfb" * frames:
            raise RuntimeError("CONTROLLER data frame failed in simulation")

    checked = require_acks(frame(8, offset) for offset in range(0, COMPARE_END, BLOCK))
    offsets = [offset for offset in range(COMPARE_END, PROGRAM_END, BLOCK)
               if image[offset:offset + BLOCK] != b"\xff" * BLOCK]
    if offsets[-1] != PROGRAM_END - BLOCK:
        raise RuntimeError("stock CONTROLLER trailer frame must be last")
    written = require_acks(frame(0, offset) for offset in offsets[:-1])
    check_erased_trailer(bytes(head.uc.mem_read(sim.FLASH, len(image))))
    written += require_acks([frame(0, offsets[-1])])
    if len(flash.programmed) != written * (BLOCK // 2):
        raise RuntimeError("unexpected CONTROLLER halfword program count")
    checksum = sum(image[:PROGRAM_END]) & 0xFFFF
    check_ack_batch(chain.encode(wirecodec.SUM_SYNC +
                                wirecodec.escape(checksum.to_bytes(2, "big")) + b"\xfd"), 1)
    if head.exchange(PORT, chain.encode(wirecodec.END_FRAME), 5) != b"EXIT ":
        raise RuntimeError("CONTROLLER finish failed in simulation")
    if not flash.reset_requested:
        raise RuntimeError("CONTROLLER did not request reset")
    restored = bytes(head.uc.mem_read(sim.FLASH, len(image)))
    if restored != image:
        raise RuntimeError("CONTROLLER simulated flash differs from the install image")
    check_reboot(restored, APP_ENTRY)
    print(f"erased {len(flash.pages)} pages, verified interruption reaches USART3")
    print(f"{checked} comparisons, {written} programmed frames, sum {checksum:04x}")
    action = "stock bytes restored" if stock else "candidate bytes installed"
    print(f"{action}, reset requested, app entry 0x{APP_ENTRY:08x} reached")
    target = check_partial_trailer(restored)
    print(f"partial trailer branches to 0x{target:08x}, bypassing the listener")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--app-entry", action="store_true",
                        help="enter the stock listener from the app's update gate")
    parser.add_argument("--program-sim", action="store_true",
                        help="model flash and run the stock CONTROLLER loader through restore")
    parser.add_argument("--host-transfer", action="store_true",
                        help="use the native host's frame, acknowledgment and finish logic")
    parser.add_argument("--running-image", type=Path,
                        help="head image present before the update (default: stock)")
    parser.add_argument("--install-image", type=Path,
                        help="head image sent by the updater (default: stock)")
    args = parser.parse_args()
    image = (ROOT / "work/images/F_app.bin").read_bytes()
    running = args.running_image.read_bytes() if args.running_image else image
    install = args.install_image.read_bytes() if args.install_image else image
    version = install[0x84C04:0x84C0C]
    if args.app_entry:
        app = DisplayDrill(running)
        head = app.head
        app.feed(link_frame(0, b"\x01"))
        head.uc.reg_write(UC_ARM_REG_SP, STACK)
        head.uc.reg_write(UC_ARM_REG_LR, RETURN | 1)
        pc, stop, count = 0x0803274E, RETURN, 50_000
        print("entered through the stock app gate with a valid trailer")
    else:
        head = sim.Head(running, erase_trailer=True)
        pc, stop, count = head.reset(), 0, 200_000
    flash = FlashModel(head) if args.program_sim or args.host_transfer else None
    head.uc.emu_start(pc | 1, stop, count=count)
    loader = (ROOT / "work/images/F_loader.bin").read_bytes()

    if args.host_transfer:
        def exchange(label, payload, want, _wait):
            # The simulator hosts the head directly. CPU select is MAIN's ACK.
            if label == "CONTROLLER select":
                return b"\xaa" if payload == wirecodec.model_frame(2) else b""
            budget = 40_000_000 if label == "loader preprocessing" else 4_000_000
            return head.exchange(PORT, payload, want, budget=budget)

        update_head.handshake(version, SEED, exchange)
        length = wirecodec.length_frame(len(loader))
        update_head.expect(exchange, "loader length", length, length, 15)
        checked, written = update_head.program(install, loader, SEED, exchange)
        restored = bytes(head.uc.mem_read(sim.FLASH, len(install)))
        if restored != install or not flash.reset_requested:
            raise RuntimeError("native CONTROLLER transfer did not install and reset")
        check_reboot(restored, APP_ENTRY)
        print(f"Native head host: {checked} comparisons, {written} writes, exact image and app reset")
        return 0

    steps = [
        ("model string", b"ICOM3484F", b"\x55"),
        ("zero", b"\x00", b"\x00"),
        ("seed", bytes([SEED]), bytes([SEED ^ 0xFF])),
        ("variant", bytes([VARIANT]), b"\xaa"),
        ("version frame", version, b"\xaa"),
        ("length", wirecodec.length_frame(len(loader)), wirecodec.length_frame(len(loader))),
    ]
    for name, send, want in steps:
        got = head.exchange(PORT, send, len(want))
        status = "ok" if got == want else "MISMATCH"
        print(f"{name:14} sent {send.hex(' '):<27} got {got.hex(' '):<8} want {want.hex(' '):<8} {status}")
        if got != want:
            return 1
    # The head sends one AA after receiving and preprocessing the whole loader.
    chain = wirecodec.Session.from_handshake(VARIANT, SEED)
    wire = chain.encode(loader)
    done = head.exchange(PORT, wire, 1, budget=40_000_000)
    left = len(head.rx[PORT])
    print(f"loader {len(loader)} B chain-encoded, consumed {len(wire) - left}/{len(wire)}")
    print(f"after the loader: {done.hex() or '-'} (want aa)")
    head.uc.emu_start(head.uc.reg_read(UC_ARM_REG_PC) | 1, 0, count=200_000)
    pc = head.uc.reg_read(UC_ARM_REG_PC)
    in_ram = 0x20000000 <= pc < 0x20014000
    print(f"pc now 0x{pc:08x}: {'executing the loader in RAM' if in_ram else 'NOT in RAM'}")
    if done != b"\xaa" or not in_ram or left:
        return 1
    if flash is not None:
        restore(head, flash, install, chain, stock=install == image)
    return 0


if __name__ == "__main__":
    sys.exit(main())
