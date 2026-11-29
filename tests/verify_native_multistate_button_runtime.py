"""Run the original AMZ three-state button code against original and generated device records."""
# 20261129-9 add
import argparse
import hashlib
from pathlib import Path
import struct
import tempfile

from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE
from unicorn.arm_const import (UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0,
                              UC_ARM_REG_R2, UC_ARM_REG_SP)

from verify_native_drawing_drafts import ROOT, git_blob, run
from verify_native_lamp_artwork import frames


FIRMWARE_SHA256 = "7f625b7a967c1ecc0ff5db1fba4d6ed68cb1d9474216e87009395f1d53a88db5"
ORIGINAL = "docs/stage4-evidence/multi-state-button/native/compiled/multi-state-button-default-r1"
BASE = 0x8019C5E4
WORD_RAM = 0x80318128
RECORD = 0x804B0000
STACK = 0x804EF000
RETURN = 0x804F0000
VALUE = 0x8026F6B8
KEYBOARD_MODE = 0x801F8833
GUI_HOOKS = (0x8007A86C, 0x8007468C, 0x800661AC, 0x80036C34,
             0x80042234, 0x800687E8, 0x8005CA94)
CASES = (
    (0, False, 1, 0, None),
    (1, False, 2, 0, 1),
    (1, True, 2, 2, None),
    (2, False, 2, 1, 0),
    (3, False, 0, 2, 0),
    (4, True, 0, 0, 2),
    (5, False, 1, 2, None),
)


def sha(data):
    """Identify exact fixture inputs and original firmware."""
    return hashlib.sha256(data).hexdigest()


def verify_record(firmware, initialized, record):
    """Exercise the firmware constructor, keyboard setup and actual local RAM writer."""
    assert len(record) == 640 and record[0] == 10
    assert struct.unpack_from("<H", record, 0x106)[0] == 5
    assert struct.unpack_from("<3I", record, 0x110) == (3, 0, 0)
    for action, same, monitor, write, expected in CASES:
        emulator = Uc(UC_ARCH_ARM, UC_MODE_ARM)
        emulator.mem_map(0x80000000, 0x500000)
        emulator.mem_write(0x80020000, firmware[32:])
        emulator.mem_write(0x8011383C, initialized)
        emulator.mem_write(RECORD, record)
        writes = []
        keyboard_maximum = []

        def capture(uc, address, _size, _data):
            if address == 0x8008300C:
                assert uc.reg_read(UC_ARM_REG_R2) == BASE + 0x140
                writes.append(struct.unpack("<I", uc.mem_read(0x801583CD, 4))[0])
                return  # Let the original write routine update the actual emulated LW memory.
            if address == 0x80042234:
                keyboard_maximum.append(struct.unpack("<d", uc.mem_read(uc.reg_read(UC_ARM_REG_SP), 8))[0])
            uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR))

        def call(address, argument=0):
            emulator.reg_write(UC_ARM_REG_R0, 0)
            emulator.reg_write(UC_ARM_REG_R2, argument)
            emulator.reg_write(UC_ARM_REG_SP, STACK)
            emulator.reg_write(UC_ARM_REG_LR, RETURN)
            emulator.emu_start(address, RETURN, timeout=1_000_000, count=100_000)
            assert emulator.reg_read(UC_ARM_REG_PC) == RETURN

        for function in (*GUI_HOOKS, 0x8008300C):
            emulator.hook_add(UC_HOOK_CODE, capture, begin=function, end=function)
        call(0x800AA6BC, RECORD)
        assert bytes(emulator.mem_read(BASE, 0x1C0)) == record[:0x1C0]
        assert struct.unpack("<2I", emulator.mem_read(BASE + 0x5A4, 8)) == (BASE + 0x11C, BASE + 0x140)
        emulator.mem_write(WORD_RAM, struct.pack("<40H", *([299] * 40)))
        emulator.mem_write(WORD_RAM + 2 * 37, struct.pack("<H", write))
        emulator.mem_write(BASE + 0x10C, bytes([same]))
        emulator.mem_write(BASE + 0x114, struct.pack("<I", action))
        for offset, index, cache in ((0x11C, 37 if same else 12, monitor), (0x140, 37, write)):
            emulator.mem_write(BASE + offset, b"\0W\0\1\0\0\0\0" + struct.pack("<Id", index, cache))
        call(0x8006C964)
        assert writes == ([] if expected is None else [expected]), (action, same, writes)
        if action == 0:
            # Opening the built-in numeric keypad does not write; only its confirmation entry does.
            assert keyboard_maximum == [2.0]
            assert emulator.mem_read(KEYBOARD_MODE, 1)[0] == 2
            emulator.mem_write(VALUE, struct.pack("<d", 2))
            call(0x8006C694)
            assert writes == [2]
            expected = 2
        before, actual, after = struct.unpack("<3H", emulator.mem_read(WORD_RAM + 2 * 36, 6))
        assert (before, actual, after) == (299, write if expected is None else expected, 299)


def compare_compiled(executable, source, native, firmware, initialized):
    """Compare both public compiler routes against the vendor graph and frame layout."""
    native_record = (native / "ControlPara.dat").read_bytes()
    frame_bytes = struct.unpack_from("<H", native_record, 8)[0] * struct.unpack_from("<H", native_record, 10)[0] * 2
    frame_names = ("ControlPixel.dat", "PicLenPara.dat")
    native_frames = frames(firmware, {name: (native / name).read_bytes() for name in frame_names}, frame_bytes)
    assert len(native_frames) == 3
    # 0x54 is in the disabled common address descriptor. V5.1 emits both 0 and FF in this byte.
    stable = (0, 1, 2, *range(4, 22), 0x106, 0x107, 0x10C, *range(0x110, 0x11E),
              *range(0x124, 0x128), 0x140, 0x141, *range(0x148, 0x14C), *range(0x1BC, 0x1C0))
    with tempfile.TemporaryDirectory(dir=ROOT / "build", prefix="multistate-compile-") as temporary:
        work = Path(temporary)
        for route in ("--compile-project", "--compile-native-media-parts"):
            output = work / route.removeprefix("--")
            run(executable, work, route, source, output)
            record = (output / "ControlPara.dat").read_bytes()
            differences = {hex(index): (native_record[index], record[index]) for index in stable
                           if record[index] != native_record[index]}
            assert not differences, (route, differences)
            assert frames(firmware, {name: (output / name).read_bytes() for name in frame_names}, frame_bytes) == native_frames
            verify_record(firmware, initialized, record)


def main():
    """Run the firmware oracle locally. Optionally verify actual device compiler products."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", type=Path)
    parser.add_argument("--source", type=Path)
    parser.add_argument("--native-directory", type=Path)
    args = parser.parse_args()
    if args.exe and not (args.source and args.native_directory):
        parser.error("--exe requires --source and --native-directory")
    firmware = (ROOT / "bin/AMZ070W01.bin").read_bytes()
    assert sha(firmware) == FIRMWARE_SHA256
    initialized = (ROOT / "firmware_analysis/amz070w01-disasm-20261119/RW_8011383C.bin").read_bytes()
    record = (args.native_directory / "ControlPara.dat").read_bytes() if args.native_directory else git_blob(ORIGINAL, "ControlPara.dat")
    verify_record(firmware, initialized, record)
    print(f"Seven original ARM keyboard and LW readback cases passed ({sha(record)}).")
    if args.exe:
        compare_compiled(args.exe.resolve(), args.source.resolve(), args.native_directory.resolve(), firmware, initialized)
        print("Both compiler routes produced three exact RGB565 frames and passed the ARM readbacks.")


if __name__ == "__main__":
    main()
