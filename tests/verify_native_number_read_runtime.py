"""Run V122 local I16 display and keyboard guards on the shipped AMZ ARM code."""
# 20261129-1 add
import argparse
import json
from pathlib import Path
import struct
from tempfile import TemporaryDirectory

from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE, UC_HOOK_MEM_READ
from unicorn.arm_const import (UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0,
                              UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_SP)

from verify_amz_local_page_io import edit, sha, value
from verify_native_drawing_drafts import ROOT, REVISION, git_blob, run
from verify_native_value_display_parts import NAMES, verify_frames


FIRMWARE_SHA256 = "7f625b7a967c1ecc0ff5db1fba4d6ed68cb1d9474216e87009395f1d53a88db5"
CASE_VALUES = (-11, -10, 0, 123, 140, 141, 141)
TEST_LIMITS = (-10, 140)  # 20261129-3 add: Match the two limits in the AMZ source fixture.
REGISTERS = (0, 37)
BOX = (160, 120, 200, 100)
TEXT_COLOR = 0x674523
FRAME_COLORS = ("#a0a0ff", "#00ffff", "#ff0000")
NUMBER_SOURCE = ROOT / "tests/fixtures/native-source/data-display/number-amz-v51.sm"
BASE = 0x8019C5E4
WORD_TABLE = 0x80490000
RECORD_AT = 0x804B0000
PIXELS_AT = 0x804BAD00
SP = 0x804EF000
RETURN = 0x804F0000
KEYBOARD_MODE = 0x801F8833
NUMERIC_TEXT = 0x8033BE08

# Keep the constructor, visibility and touch guards, formatter, font-index selection,
# bitmap pointer calculation, and redraw decisions. Stub graphics entry points and
# the board tick source. Nothing executes against a physical panel or a driver.
DISPLAY_HOOKS = {
    0x800824DC: "bitmap",
    0x8002B56C: "font",
    0x8002B3B0: "font",
    0x8002A2AC: "formatted",
    0x8002A320: "color",
    0x8002A2EC: "alignment",
    0x8002A1A8: "object-position",
    0x8002A364: "paint-object",
    0x8004A900: "layer-composition",
    0x800933F8: "clear-object",
    0x8003F098: "common-redraw",
    0x800B0E54: "board-tick",
}


def intervals(offsets):
    """Retain precise contiguous ranges for later comparison to the encoder."""
    groups = []
    for offset in sorted(offsets):
        if groups and offset == groups[-1][1] + 1:
            groups[-1][1] = offset
        else:
            groups.append([offset, offset])
    return [f"{first:03X}" if first == last else f"{first:03X}-{last:03X}" for first, last in groups]


def make_record(font, register, active_range, limits=TEST_LIMITS, text_color=TEXT_COLOR):
    """Build an independent fixture by assigning fields to a fresh 640-byte buffer."""
    record = bytearray(640)
    record[0] = 12
    frame_size = BOX[2] * BOX[3] * 2
    struct.pack_into("<4HII", record, 4, *BOX, 0, 3 * frame_size)
    record[0x10C] = active_range
    struct.pack_into("<H", record, 0x110, 1)
    struct.pack_into("<4H", record, 0x11E, *BOX)
    struct.pack_into("<4H", record, 0x126, 0, font, 5, 0)
    struct.pack_into("<4I", record, 0x138, text_color, 0xFFA0A0, 0xFFFF00, 0xFF)
    lower, upper = limits
    struct.pack_into("<6d", record, 0x148, 1, 0, upper, lower, 32767, -32768)
    for offset in (0x178, 0x1C0, 0x1E4, 0x208, 0x22C, 0x250):
        record[offset:offset + 4] = b"\x00W\x00\x01"
    for offset in (0x180, 0x258):
        struct.pack_into("<I", record, offset, register)
    return bytes(record)


def check_display(firmware, initialized, record, register, font, active_range, text_color, limits=TEST_LIMITS):
    """Execute original construction, read, page dispatch and the read-only input branch."""
    if len(record) != 640 or record[0] != 12 or record[0x10A] != 0 or record[0x10C] != active_range:
        raise ValueError("the supplied record is not the expected read-only I16 fixture")
    lower, upper = limits
    if active_range and (struct.unpack_from("<H", record, 0x132)[0] != 0 or
                         struct.unpack_from("<2d", record, 0x158) != (upper, lower)):
        raise ValueError("the supplied record does not encode the expected constant bounds")
    emulator = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    emulator.mem_map(0x80000000, 0x500000)
    emulator.mem_write(0x80020000, firmware[32:])
    emulator.mem_write(0x8011383C, initialized)
    emulator.mem_write(0x8015841C, struct.pack("<I", PIXELS_AT))
    # The board's W memory slot points to a slot which in turn points to the word table.
    emulator.mem_write(0x801588C8, struct.pack("<I", 0x80480000))
    emulator.mem_write(0x80480000, struct.pack("<I", WORD_TABLE))
    emulator.mem_write(WORD_TABLE, b"\xad\x00" * 40)
    emulator.mem_write(RECORD_AT, record)
    emulator.mem_write(BASE + 0x278, b"\xa5" * 8)
    calls = []
    active_reads = set()

    def observe_read(uc, access, address, size, value, user_data):
        active_reads.update(range(address - BASE, address - BASE + size))

    def capture_output(uc, address, size, user_data):
        name = DISPLAY_HOOKS[address]
        first, second, third, fourth = [uc.reg_read(register) for register in
                                       (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3)]
        if name == "bitmap":
            calls.append(("bitmap", second, third, fourth - PIXELS_AT))
        elif name == "font":
            calls.append(("font", second, third))
        elif name == "formatted" and second == NUMERIC_TEXT:
            text = bytes(uc.mem_read(second, 64)).split(b"\0", 1)[0].decode("ascii")
            calls.append(("formatted", text))
        elif name == "color":
            calls.append(("color", third))
        elif name == "alignment":
            calls.append(("alignment", second))
        elif name == "board-tick":
            uc.reg_write(UC_ARM_REG_R0, 0)
        uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR))

    def call(start, r0=0, r1=0, r2=0, stop=RETURN):
        emulator.reg_write(UC_ARM_REG_SP, SP)
        emulator.reg_write(UC_ARM_REG_LR, RETURN)
        for index, value in ((UC_ARM_REG_R0, r0), (UC_ARM_REG_R1, r1), (UC_ARM_REG_R2, r2)):
            emulator.reg_write(index, value)
        emulator.emu_start(start, stop, timeout=1_000_000, count=100_000)
        if emulator.reg_read(UC_ARM_REG_PC) != stop:
            raise ValueError(f"firmware call {start:#x} did not reach {stop:#x}")

    emulator.hook_add(UC_HOOK_MEM_READ, observe_read, begin=BASE, end=BASE + 0x5C7)
    for address in DISPLAY_HOOKS:
        emulator.hook_add(UC_HOOK_CODE, capture_output, begin=address, end=address)

    # Dispatch starts with the 640-byte table, letting the firmware select type 12 itself.
    call(0x800AA6BC, r2=RECORD_AT)
    if (bytes(emulator.mem_read(BASE, 0x278)) != record[:0x278] or
            bytes(emulator.mem_read(BASE + 0x278, 8)) != b"\xa5" * 8 or
            bytes(emulator.mem_read(BASE + 0x284, 1)) != b"\x0c" or
            emulator.mem_read(BASE + 0x28A, 1)[0] != 11):
        raise ValueError("type, copy size, or number of registered descriptors differs")
    offsets = (0x178, 0x1C0, 0x1E4, 0x208, 0x22C, 0x250)
    registered = struct.unpack("<6I", emulator.mem_read(BASE + 0x5A0, 24))
    if registered != tuple(BASE + offset for offset in offsets):
        raise ValueError("the six number-specific descriptors were not bound")

    results = []
    previous = None
    for value in CASE_VALUES:
        word = WORD_TABLE + 2 * register
        emulator.mem_write(word, struct.pack("<h", value))
        # Use the monitor pointer emitted by the actual constructor.
        call(0x8007ECE0, r1=registered[0])
        if struct.unpack("<d", emulator.mem_read(BASE + 0x184, 8))[0] != value:
            raise ValueError("firmware read the wrong register or interpreted the wrong type")
        calls.clear()
        call(0x80031450, r1=1)
        frame_size = BOX[2] * BOX[3] * 2
        frame = 2 if active_range and value <= lower else 1 if active_range and value >= upper else 0
        expected = [("bitmap", BOX[2], BOX[3], frame * frame_size), ("font", 0, font),
                    ("formatted", str(value)), ("color", text_color), ("alignment", 14)]
        if calls != expected * (2 if previous is None else int(previous != value)):
            raise ValueError(f"value {value} after {previous}: unexpected draw calls {calls!r}")
        results.append(dict(value=value, text=str(value) if calls else None, frame=frame if calls else None))
        previous = value

    # Use the real entry used by type-12 touch confirmation. Turning input off leaves
    # the keyboard mode and the entire test word table untouched.
    words = bytes(emulator.mem_read(WORD_TABLE, 80))
    before = emulator.mem_read(KEYBOARD_MODE, 1)[0]
    call(0x800379C4)  # 20261129-6 change: Type 12 dispatches here, separate from ASCII.
    if emulator.mem_read(KEYBOARD_MODE, 1)[0] != before or bytes(emulator.mem_read(WORD_TABLE, 80)) != words:
        raise ValueError("the read-only path opened input or changed the local word table")
    # Prove the oracle can see the input-enabled branch without opening a keyboard.
    emulator.mem_write(BASE + 0x10A, b"\x01")
    call(0x800379C4, stop=0x80037D40)  # 20261129-6 change
    if emulator.mem_read(KEYBOARD_MODE, 1)[0] != 2:
        raise ValueError("input-enabled positive control did not request numeric keyboard mode 2")
    return dict(register=f"LW{register}", fontIndex=font, displayRange=bool(active_range),
                constantBounds=list(limits) if active_range else None,
                recordSHA256=sha(record), dataReads=intervals(p for p in active_reads if p < 640),
                readSequence=results, keyboardModeWithReadOnly=before, keyboardModeWithInput=2)


def check_range_roundtrip(executable, work, firmware, initialized):  # 20261129-3 add
    """Edit the original project model, verify its SM fields and compile the reopened result."""
    source_bytes = NUMBER_SOURCE.read_bytes()
    prefix = "object[0].display."
    expected_source = {14: "48+142+241", 15: "230+24+55", 31: 1, 32: 0, 33: "140", 34: "-10"}
    model, saved, reopened = (work / name for name in ("draft.ksp", "edited.sm", "reopened.ksp"))

    def fields(path):
        data = path.read_bytes()
        report = json.loads(run(executable, work, "--inspect-native-source", path))
        if report["sha256"] != sha(data):
            raise ValueError("the field report belongs to a different source")
        return data, {field["path"]: field for field in report["fields"]}

    def changed_fields(before, after):
        old, old_fields = before
        new, new_fields = after
        if old_fields.keys() != new_fields.keys():
            raise ValueError("the source field layout changed")
        return {name for name, field in old_fields.items()
                if old[field["start"]:field["end"]] !=
                new[new_fields[name]["start"]:new_fields[name]["end"]]}

    run(executable, work, "--migrate-project", NUMBER_SOURCE, model)
    project = json.loads(model.read_bytes())
    props = project["pages"][0]["objects"][0]["numberDisplay"]
    if props["allowInput"] or props["displayRange"]:
        raise ValueError("the pristine AMZ range fixture changed")
    props.update(displayRange=True, displayRangeSource=0, displayMinimum="-10", displayMaximum="140",
                 highColor="#308ef1", lowColor="#e61837")
    frame_colors = (FRAME_COLORS[0], props["highColor"], props["lowColor"])
    model.write_text(json.dumps(project, ensure_ascii=False), encoding="utf8")
    run(executable, work, "--export-native-project", model, saved)
    original, edited = fields(NUMBER_SOURCE), fields(saved)
    expected_values = {prefix + str(index): expected for index, expected in expected_source.items()}
    expected_changed = set(expected_values) - {prefix + "32"}
    if changed_fields(original, edited) != expected_changed or edited[0] != edit(*original, expected_values):
        raise ValueError("the range edit changed an unexpected source field or did not save a requested field")
    if any(value(*edited, prefix + str(index)) != expected for index, expected in expected_source.items()):
        raise ValueError("the rewritten SM contains incorrect range limit, mode or color fields")

    run(executable, work, "--migrate-project", saved, reopened)
    reopened_project = json.loads(reopened.read_bytes())
    page = reopened_project["pages"][0]
    if page["objects"][0]["numberDisplay"] != props:
        raise ValueError("reopening SM did not restore the edited range and colors")
    layers = ("ControlPara.dat", *NAMES)
    result = {}
    compiled = {}
    for name, source in (("sm", saved), ("reopened-ksp", reopened)):
        for route in ("--compile-project", "--compile-native-media-parts"):
            output = work / f"{name}-{route[2:]}"
            run(executable, work, route, source, output)
            digests = {member: sha((output / member).read_bytes()) for member in layers}
            if not compiled:
                compiled = digests
                record = (output / "ControlPara.dat").read_bytes()
                for offset, color in zip((0x13C, 0x140, 0x144), frame_colors):
                    if record[offset:offset + 4] != bytes.fromhex(color[1:]) + b"\0":
                        raise ValueError(f"incorrect edited color at record offset {offset:#x}")
                verify_frames(firmware, output, BOX[2:], frame_colors, page["name"])
                result = check_display(firmware, initialized, record, 0, 0, True, 0)
            elif digests != compiled:
                raise ValueError("SM and reopened KSP compile paths produced different display files")

    # Turning the range off must preserve the raw limit draft in the native source.
    page["objects"][0]["numberDisplay"]["displayRange"] = False
    reopened.write_text(json.dumps(reopened_project, ensure_ascii=False), encoding="utf8")
    disabled = work / "disabled.sm"
    run(executable, work, "--export-native-project", reopened, disabled)
    disabled_fields = fields(disabled)
    if disabled_fields[0] != edit(*edited, {prefix + "31": 0}):
        raise ValueError("disabling the range changed its stored native draft")
    if NUMBER_SOURCE.read_bytes() != source_bytes:
        raise ValueError("the fixed baseline source was modified")
    result.update(changedSourceFields=sorted(expected_changed), sourceRangeFields=expected_source,
                  sourceSHA256=sha(source_bytes), savedSHA256=sha(edited[0]),
                  disabledSHA256=sha(disabled_fields[0]), disabledPreservedDraft=True,
                  compiledPaths=4, identicalCompiledFiles=compiled, checkedFrameColors=list(frame_colors))
    return result


def main():
    """Check independent fixtures and optionally a result from the actual compiler."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--receipt", type=Path)
    parser.add_argument("--compiled-record", type=Path)
    parser.add_argument("--exe", type=Path, action="append", default=[])
    parser.add_argument("--source", type=Path, default=NUMBER_SOURCE)
    parser.add_argument("--compiled-register", type=int, choices=REGISTERS, default=0)
    parser.add_argument("--compiled-font-index", type=int, choices=(0, 1), default=0)
    parser.add_argument("--compiled-range", action="store_true",
                        help="Expect enabled constant bounds [-10, 140] in supplied compiler output.")
    parser.add_argument("--round-trip-range", action="store_true",
                        help="Edit the fixed AMZ fixture and verify native save, reopen, and both compile paths.")
    args = parser.parse_args()
    if args.round_trip_range and not args.exe:
        parser.error("--round-trip-range requires --exe")
    firmware = (ROOT / "bin/AMZ070W01.bin").read_bytes()
    initialized = (ROOT / "firmware_analysis/amz070w01-disasm-20261119/RW_8011383C.bin").read_bytes()
    if sha(firmware) != FIRMWARE_SHA256:
        raise ValueError("unexpected AMZ firmware revision")
    test_rows = [check_display(firmware, initialized, make_record(font, register, enabled),
                               register, font, enabled, TEXT_COLOR)
                 for register in REGISTERS for font in (0, 1) for enabled in (False, True)]
    # When both boundaries are equal the firmware compares the low boundary first.
    equal_limits = (0, 0)
    test_rows.append(check_display(firmware, initialized, make_record(0, 0, True, equal_limits),
                                   0, 0, True, TEXT_COLOR, equal_limits))
    original_rows = []
    for font, variant in enumerate(("default", "bilingual-style24")):
        folder = f"docs/stage4-evidence/number/native/compiled/number-{variant}-r1"
        original = git_blob(folder, "ControlPara.dat")
        if original[0x10A] != 1:
            raise ValueError("the expected original fixture no longer permits input")
        # Controlled single-byte test in memory, never presented as an original read-only compile.
        read_only = original[:0x10A] + b"\0" + original[0x10B:]
        row = check_display(firmware, initialized, read_only, 0, font, False, 0)
        row.update(case=variant, originalSHA256=sha(original), alteredOffset="10A")
        original_rows.append(row)
    emitted = []
    roundtrips = []
    if args.compiled_record:
        emitted.append(check_display(firmware, initialized, args.compiled_record.read_bytes(),
                                     args.compiled_register, args.compiled_font_index, args.compiled_range, 0))
    if args.exe:
        source = args.source.resolve()
        source_hash = sha(source.read_bytes())
        for executable in args.exe:
            executable = executable.resolve()
            with TemporaryDirectory(dir=ROOT / "build", prefix="number-runtime-") as directory:
                work = Path(directory)
                output = work / "compiled"
                run(executable, work, "--compile-project", source, output)
                record = (output / "ControlPara.dat").read_bytes()
                row = check_display(firmware, initialized, record, args.compiled_register,
                                    args.compiled_font_index, args.compiled_range, 0)
                if args.compiled_range:
                    model = work / "model.ksp"
                    run(executable, work, "--migrate-project", source, model)
                    page = json.loads(model.read_bytes())["pages"][0]
                    for offset, color in zip((0x13C, 0x140, 0x144), FRAME_COLORS):
                        if record[offset:offset + 4] != bytes.fromhex(color[1:]) + b"\0":
                            raise ValueError(f"incorrect range color at record offset {offset:#x}")
                    verify_frames(firmware, output, BOX[2:], FRAME_COLORS, page["name"])
                    row["checkedFrameColors"] = list(FRAME_COLORS)
                if sha(source.read_bytes()) != source_hash:
                    raise ValueError("the compiler modified the input source")
                row.update(sourceSHA256=source_hash, compilerSHA256=sha(executable.read_bytes()))
                emitted.append(row)
                if args.round_trip_range:
                    roundtrip = check_range_roundtrip(executable, work, firmware, initialized)
                    roundtrip["compilerSHA256"] = row["compilerSHA256"]
                    roundtrips.append(roundtrip)
    if len({row["recordSHA256"] for row in emitted if "compilerSHA256" in row}) > 1:
        raise ValueError("the supplied compilers generated different records for the same source")
    result = dict(firmwareSHA256=sha(firmware), initializedRWSHA256=sha(initialized),
                  archiveRevision=REVISION, readOnlyCases=test_rows, archivedReadOnlyMutations=original_rows,
                  emittedCompilerRecords=emitted, rangeRoundTrips=roundtrips,
                  examinedInputValues=list(CASE_VALUES), graphicsRendered=False)
    if args.receipt:
        args.receipt.write_text(json.dumps(result, ensure_ascii=False, indent=1) + "\n", encoding="utf8")
    print(f"{len(test_rows)} independent cases, {len(original_rows)} archived read-only mutations, "
          f"{len(emitted)} compiled records, {len(roundtrips)} edited range round trips, "
          f"{len(CASE_VALUES)} refresh calls per case")


if __name__ == "__main__":
    main()
