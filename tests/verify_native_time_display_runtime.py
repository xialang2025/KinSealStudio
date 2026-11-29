"""Run complete AMZ type-17 object construction, live address scan and normal-page repaint dispatch."""
# 20261129-0 add
import argparse
import json
from pathlib import Path
import struct
from tempfile import TemporaryDirectory

from unicorn import Uc, UC_ARCH_ARM, UC_HOOK_CODE, UC_MODE_ARM
from unicorn.arm_const import (UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_R1,
                               UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_SP)
from verify_amz_firmware_page_images import digest, firmware_frame
from verify_amz_local_page_io import ROUTES, layout
from verify_native_drawing_drafts import ROOT, REVISION, git_blob, run

FIRMWARE_HASH = "7f625b7a967c1ecc0ff5db1fba4d6ed68cb1d9474216e87009395f1d53a88db5"
RW_HASH = "2b87b995ce968a2551508364a388246f48343ad4f37e337d3ac921ca40ed0021"
REF = "docs/stage4-evidence/time"
DEFAULT = REF + "/native/compiled/time-default-r1"
SIZE24 = REF + "/native/compiled/time-bilingual-style24-r1"
V51_SOURCE = ROOT / "tests/fixtures/native-source/data-display/time-amz-v51.sm"
V51_SHA = "69101fdf3ff35888b0e81059bd6404d52c0d090a847e7e5be7f27b6366304952"
RECORD, FRAME, INDEX, SHEET = "ControlPara.dat", "ControlPixel.dat", "PicLenPara.dat", "SheetPara.dat"
OBJECT, PAGE, RTC = 0x8019C5E4, 0x801F881C, 0x80179568
BITMAP, INCOMING, RETURN, STACK = 0x80490000, 0x804B0000, 0x804D0000, 0x804EF000
ARGUMENTS = (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3)


def canonical_record(index):
    """Construct one independent display-only record from the frozen single-widget source defaults."""
    record = bytearray(640)
    record[0] = 17
    for origin in (4, 0x10e):
        struct.pack_into("<4H", record, origin, 160, 120, 200, 100)
    struct.pack_into("<II", record, 12, 0, 40000)
    record[0x108] = 1
    struct.pack_into("<H", record, 0x10c, 1)
    struct.pack_into("<H", record, 0x118, index)
    record[0x124:0x128] = bytes.fromhex("a0a0ff00")
    return bytes(record)


def verify_display(firmware, rw, files, font):
    """Check one valid dated display package through the CPU up to the GUI drawing interface."""
    record, sheet, index, packed = (files[name] for name in (RECORD, SHEET, INDEX, FRAME))
    if len(record) != 640 or record[0] != 17 or len(sheet) != 72 or struct.unpack_from("<H", sheet, 2)[0] != 1:
        raise ValueError("Expected a single time object on one ordinary page")
    if len(index) != 2412 or struct.unpack_from("<III", index, 2400) != (0, 192, 185) or len(packed) != 192:
        raise ValueError("Time display frame/index differs from the frozen 200x100 source")
    bg = firmware_frame(firmware, packed[:185], 40000)
    if bg != struct.pack("<H", 0xa51f) * 20000:
        raise ValueError("The firmware decoded different background pixels")
    cpu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    cpu.mem_map(0x80000000, 0x500000)
    cpu.mem_write(0x80020000, firmware[32:])
    cpu.mem_write(0x8011383c, rw)
    cpu.mem_write(INCOMING, record)
    cpu.mem_write(PAGE + 0x1e, bytes((1,)))
    cpu.mem_write(BITMAP, bg)
    # Ordinary page selection reads the page bitmap pointer and publishes it to the draw routine.
    cpu.mem_write(0x8015841c, struct.pack("<I", BITMAP))
    texts, fonts, rects, alignments, bitmaps, colors, draws = [], [], [], [], [], [], []

    def graphics(machine, address, size, context):
        """Capture actual renderer arguments and return at the hardware graphics boundary."""
        args = [machine.reg_read(reg) for reg in ARGUMENTS]
        if address == 0x800481b0:
            texts.append(bytes(machine.mem_read(args[0], 64)).split(bytes(1), 1)[0].decode("ascii"))
            rects.append(struct.unpack("<4h", machine.mem_read(args[1], 8)))
            alignments.append(args[2])
        elif address == 0x8003930c:
            fonts.append((args[0], args[1]))
        elif address == 0x80048658:
            stack = machine.reg_read(UC_ARM_REG_SP)
            bitmaps.append(tuple(args) + struct.unpack("<III", machine.mem_read(stack + 8, 12)))
        elif address == 0x8004a4e8:
            colors.append(args[0])
        machine.reg_write(UC_ARM_REG_R0, 0)
        machine.reg_write(UC_ARM_REG_PC, machine.reg_read(UC_ARM_REG_LR))

    # Device settings and GUI/window/bitmap/font/text backends are outside the original CPU loops under test.
    for address in (0x8004a47c, 0x800933f8, 0x80092bd4, 0x80092528, 0x80070104, 0x8004a5cc,
                    0x800481b0, 0x8003930c, 0x80048658, 0x8004a4e8):
        cpu.hook_add(UC_HOOK_CODE, graphics, begin=address, end=address)

    def call(address, *values):
        """Execute a complete firmware function, verifying its true ARM return."""
        cpu.reg_write(UC_ARM_REG_SP, STACK)
        cpu.reg_write(UC_ARM_REG_LR, RETURN)
        for reg, value in zip(ARGUMENTS, values):
            cpu.reg_write(reg, value)
        cpu.emu_start(address, RETURN, timeout=5000000, count=3000000)
        if cpu.reg_read(UC_ARM_REG_PC) != RETURN:
            raise AssertionError(f"Firmware function {address:08x} did not return")
        return cpu.reg_read(UC_ARM_REG_R0)

    call(0x800aa6bc, 0, 0, INCOMING)
    if (bytes(cpu.mem_read(OBJECT, 0x278)) != record[:0x278] or cpu.mem_read(OBJECT+0x284, 1)[0] != 17 or
            cpu.mem_read(OBJECT+0x28a, 1)[0] != 5 or struct.unpack("<5I", cpu.mem_read(OBJECT+0x58c, 20))
            != tuple(OBJECT+i for i in (0x4c, 0x70, 0x94, 0xb8, 0xdc))):
        raise AssertionError("AMZ did not load the time union and its five descriptor slots")
    call(0x8007a4a8, 0)
    call(0x8007de80)
    if call(0x8005848c, 0) != 1 or call(0x80058590, 0) != 1:
        raise AssertionError("Display-only object did not pass the normal permission dispatch")
    cpu.mem_write(RTC + 4, struct.pack("<7I", 5, 7, 16, 5, 20, 11, 2026))
    for second, dirty in ((5, False), (5, False), (6, False), (6, True)):
        if dirty:
            cpu.mem_write(OBJECT + 0x289, bytes((1,)))
        cpu.mem_write(RTC + 4, struct.pack("<I", second))
        call(0x80031450, 0, 1)
        draws.append(len(texts))
    if (draws != [1, 1, 2, 3] or texts != ["2026/11/20 "] * 3 or fonts != [(font, 1)] * 3 or
            rects != [(0, 0, 200, 100)] * 3 or alignments != [14] * 3 or colors != [0] * 3 or
            bitmaps != [(0, 0, 200, 100, 16, 400, BITMAP)] * 4):
        raise AssertionError(f"Unexpected normal-page calls: {texts}, {fonts}, {rects}, {alignments}, {bitmaps}, {colors}")
    # A separate, valid level-only runtime condition checks the transition to hidden and back to visible.
    # This experiment starts after normal package verification and does not assert source encoding of this option.
    normal_bitmaps = len(bitmaps)
    cpu.mem_write(OBJECT + 0x15, bytes((1,)))
    cpu.mem_write(OBJECT + 0x22, bytes((1,)))
    cpu.mem_write(OBJECT + 0x1f, bytes((1,)))
    cpu.mem_write(RTC + 4, struct.pack("<I", 7))
    visibility = []
    for level, permitted, text_count in ((1, 0, 3), (2, 1, 4)):
        cpu.mem_write(PAGE + 0x16, bytes((level,)))
        if call(0x8005848c, 0) != permitted or call(0x80058590, 0) != 1:
            raise AssertionError("Visibility and touch permission gates did not dispatch independently")
        call(0x80031450, 0, 1)
        if len(texts) != text_count or bytes(cpu.mem_read(OBJECT + 0x286, 1)) != bytes((permitted,)):
            raise AssertionError("Hidden clock redrew or restored clock did not repaint")
        visibility.append(permitted)
    return dict(recordSHA256=digest(record), pixelSHA256=digest(bg), fontIndex=font,
                counts=draws, text=texts[0], windowRect=rects[0], alignment=alignments[0], backgroundCalls=normal_bitmaps,
                runtimeVisibilityLevels=[1, 2], runtimeVisibility=visibility, postLevelDrawCounts=[3, 4])


def frozen_files(folder):
    """Load archived inputs at the pinned revision even when this checkout lacks evidence directories."""
    return {name: git_blob(folder, name) for name in (RECORD, FRAME, INDEX, SHEET)}


def compile_cases(exe, work, firmware, rw):
    """Use the complete AMZ model profile, retaining the second sample's bilingual display fields."""
    rows = []
    canonical = V51_SOURCE.read_bytes()
    if digest(canonical) != V51_SHA:
        raise ValueError("The supplied V5.1 model fixture differs from the frozen AMZ time source")
    model_fields = layout(exe, work, V51_SOURCE)
    identity = ("header.2", "system.identity.1", "system.identity.6", "system.identity.7", "trailer.settings.2")
    for folder, label, font in ((DEFAULT, "default", 1), (SIZE24, "24-bilingual", 2)):
        case = work / label
        case.mkdir()
        source = V51_SOURCE
        if folder == SIZE24:
            source = case / "amz-24.sm"
            raw = git_blob(folder, "input-native.sm")
            source.write_bytes(raw)
            fields = layout(exe, case, source)
            for key in sorted(identity, key=lambda k: fields[k]["start"], reverse=True):
                src, dst = model_fields[key], fields[key]
                if src["kind"] != dst["kind"]:
                    raise ValueError("Incompatible model identity field " + key)
                raw = raw[:dst["start"]] + canonical[src["start"]:src["end"]] + raw[dst["end"]:]
            source.write_bytes(raw)
        for route in ROUTES:
            output = case / route[2:]
            run(exe, case, route, source, output)
            if route == "--compile-project":
                run(exe, case, "--verify-compiled-package", output)
            files = {name: (output / name).read_bytes() for name in (RECORD, FRAME, INDEX, SHEET)}
            expected = bytearray(canonical_record(font))
            expected[3], expected[0x10b] = 0x0e, 1
            if files[RECORD] != expected:
                raise AssertionError("The compiled 640-byte RTC record differs from the independent source profile")
            rows.append(dict(sourceSHA256=digest(source.read_bytes()), route=route, profile=label,
                             **verify_display(firmware, rw, files, font)))
    return rows


def main():
    """Record frozen, independently constructed and optionally production-compiled time packages."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", type=Path, help="also test both public compilation routes from AMZ sources")
    parser.add_argument("--compare-exe", type=Path, help="also compile with this candidate and require identical records and behavior")
    parser.add_argument("--receipt", type=Path)
    args = parser.parse_args()
    if args.compare_exe and not args.exe:
        parser.error("--compare-exe requires --exe")
    firmware = (ROOT/"bin/AMZ070W01.bin").read_bytes()
    rw = (ROOT/"firmware_analysis/amz070w01-disasm-20261119/RW_8011383C.bin").read_bytes()
    if digest(firmware) != FIRMWARE_HASH or digest(rw) != RW_HASH:
        raise ValueError("The AMZ code image or initialized data differ from the verified firmware")
    frozen, independent, compiled = [], [], []
    for folder, font in ((DEFAULT, 1), (REF+"/physical/time-lifecycle-r1/compiled/physical-native-reference", 1),
                         (REF+"/physical/time-native-baseline-r1/compiled/physical-native-reference", 1), (SIZE24, 2)):
        files = frozen_files(folder)
        frozen.append(dict(folder=folder, **verify_display(firmware, rw, files, font)))
        if folder in (DEFAULT, SIZE24):
            files[RECORD] = canonical_record(font)
            independent.append(verify_display(firmware, rw, files, font))
    if args.exe:
        with TemporaryDirectory(prefix="time-runtime-", dir=ROOT/"build") as directory:
            compiled = compile_cases(args.exe.resolve(), Path(directory), firmware, rw)
    if args.compare_exe:
        with TemporaryDirectory(prefix="time-runtime-", dir=ROOT/"build") as directory:
            if compiled != compile_cases(args.compare_exe.resolve(), Path(directory), firmware, rw):
                raise AssertionError("The two production candidates produced different records or rendering")
    receipt = dict(revision=REVISION, firmwareSHA256=FIRMWARE_HASH, initializedRWSHA256=RW_HASH,
                   exeSHA256=digest(args.exe.read_bytes()) if args.exe else None,
                   comparisonExeSHA256=digest(args.compare_exe.read_bytes()) if args.compare_exe else None,
                   original=frozen, independentlyConstructed=independent, compiled=compiled,
                   seconds=[5, 5, 6, 6], forceDirtyOnFourthCall=True, hardwareWrite=False)
    if args.receipt:
        args.receipt.write_text(json.dumps(receipt, ensure_ascii=False, indent=2) + "\n", encoding="utf8")
    print(f"Frozen {len(frozen)}, independently constructed {len(independent)}, compiled {len(compiled)} passed")


if __name__ == "__main__":
    main()
