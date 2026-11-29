"""Verify the V122 local ASCII keyboard with V5.1 packages and two stock ARM images."""
# 20261129-5 add
import argparse
from dataclasses import dataclass
import json
from pathlib import Path
import struct
import tempfile
from zipfile import ZipFile
import zlib

from unicorn import Uc, UC_ARCH_ARM, UC_HOOK_CODE, UC_MODE_ARM
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_SP

from verify_amz_local_page_io import layout, value
from verify_native_ascii_read_runtime import (
    ARGUMENT_REGISTERS, FIRMWARE, RECORD_BUFFER, RETURN, STACK, WORD_POINTER,
    Firmware, digest, read_only_record, simulate,
)
from verify_native_drawing_drafts import ROOT, objects, run


@dataclass(frozen=True)
class Keyboard:
    firmware: Firmware
    touch: int
    dispatcher: int
    table_loader: int
    default_table: int
    event_callback: int
    widget_id: int
    local_writer: int
    message: int
    mode: int
    limits: int
    text: int
    length: int
    word_table: int
    word_area: int
    letter_table: int
    intercepted: tuple[int, ...]


KEYBOARDS = (
    Keyboard(FIRMWARE[0], 0x800948CC, 0x8003D894, 0x80047DA8, 0x800BE440,
             0x8005C244, 0x80091F58, 0x80082BD8, 0x80348BD4, 0x801F8833, 0x8026F6A4,
             0x8034D6B0, 0x80158510, 0x801588C8, 0x80318128, 0x80157EC0,
             (0x8003CB08, 0x8005CA94, 0x8003C57C, 0x80083FB0, 0x80048F24, 0x8005CB28)),
    Keyboard(FIRMWARE[1], 0x8008BFC4, 0x8003AE44, 0x80044958, 0x800A6068,
             0x80057960, 0x800896E0, 0x8007BDB0, 0x80226914, 0x8016AD6B, 0x8018A3DC,
             0x802281D4, 0x80100368, 0x8010072C, 0x80213E68, 0x800FFD30,
             (0x8003A5C4, 0x800580F8, 0x8003A038, 0x8007D188, 0x80045AD4, 0x80058188)),
)

LOCAL_ADDRESS = 321
KEY_EVENT = 0x804B2000
ENTER, CANCEL = 0x94A, 0x949
ALPHABET = b"QWERTYUIOPASDFGHJKLZXCVBNM"
INPUT_FIXTURE = ROOT / "tests/fixtures/native-source/data-display/ascii-input-amz-v51.sm"
UNCHANGED_SECTIONS = ("SheetPara.dat", "SheetPixel.dat", "ControlPixel.dat", "PicLenPara.dat", "AddrPara.dat")


def validate(condition, description):
    """Keep the checks active even if Python is run with optimization."""
    if not condition:
        raise ValueError(description)


def input_record(count, swap=False):
    """Produce the field hypothesis independently of both production compilers."""
    record = bytearray(read_only_record(LOCAL_ADDRESS, count, swap))
    record[0x10A] = 1
    struct.pack_into("<H", record, 0x11A, 0xFFFF)
    record[0x1A5] = ord("W")
    struct.pack_into("<I", record, 0x1AC, LOCAL_ADDRESS)
    return bytes(record)


def exercise(keyboard, record, text, final_key, expected):
    """Run loader, post-hit dispatch, ROM keyboard selection, real key mapping and local write."""
    firmware = keyboard.firmware
    raw = (ROOT / "bin" / firmware.image).read_bytes()
    validate(digest(raw) == firmware.sha256 and len(record) == 640,
             "unexpected firmware or record revision")
    cpu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    cpu.mem_map(0x80000000, 0x500000)
    cpu.mem_write(0x80020000, raw[32:])

    def invoke(address, *args, stop=RETURN):
        cpu.reg_write(UC_ARM_REG_SP, STACK)
        cpu.reg_write(UC_ARM_REG_LR, RETURN)
        for register, value in zip(ARGUMENT_REGISTERS, args + (0,) * (4 - len(args))):
            cpu.reg_write(register, value)
        cpu.emu_start(address, RETURN, count=500_000)
        validate(cpu.reg_read(UC_ARM_REG_PC) == stop,
                 f"{firmware.name} routine {address:#x} stopped at {cpu.reg_read(UC_ARM_REG_PC):#x}")

    def return_value(machine, _address, _size, result):
        machine.reg_write(UC_ARM_REG_R0, result() if callable(result) else result)
        machine.reg_write(UC_ARM_REG_PC, machine.reg_read(UC_ARM_REG_LR))

    if firmware == FIRMWARE[0]:
        initialized = (ROOT / "firmware_analysis/amz070w01-disasm-20261119/RW_8011383C.bin").read_bytes()
        validate(digest(initialized) == "2b87b995ce968a2551508364a388246f48343ad4f37e337d3ac921ca40ed0021",
                 "unexpected AMZ initialized data")
        cpu.mem_write(0x8011383C, initialized)
    else:
        invoke(0x80020128, 0x800FB2E8, 0x8010085C, 0x2360)
        invoke(0x800200C8, 0x8010085C, 0x800FB2E8, 0x5574)
        validate(digest(cpu.mem_read(0x800FB2E8, 0x5574)) ==
                 "2880fba2e52e80abc614fc84926459f55f2e833557307ddd866294b602e4fcd0",
                 "unexpected AMT initialized data")
        cpu.mem_write(0x8010085C, bytes(0x14EA78))

    obj = firmware.object_base
    count = struct.unpack_from("<H", record, 0x12A)[0]
    address = struct.unpack_from("<I", record, 0x140)[0]
    write_address = struct.unpack_from("<I", record, 0x1AC)[0]
    validate(address == write_address == LOCAL_ADDRESS, "test record must use LW321 for both descriptors")
    width = (count + 1) // 2 * 2
    initial_words = b"_" * width + b"\x5A\xA5"
    initial_cache = b"~" * width
    target = keyboard.word_area + 2 * address

    cpu.mem_write(RECORD_BUFFER, record)
    invoke(firmware.loader, 0, 0, RECORD_BUFFER)
    cpu.mem_write(obj + 0x286, b"\x01")  # Preceding hit testing identifies this object.
    cpu.mem_write(keyboard.word_table, struct.pack("<I", WORD_POINTER))
    cpu.mem_write(WORD_POINTER, struct.pack("<I", keyboard.word_area))
    cpu.mem_write(target, initial_words)
    cpu.mem_write(obj + 0x38B, initial_cache)
    for entry in keyboard.intercepted:
        cpu.hook_add(UC_HOOK_CODE, return_value, 0, begin=entry, end=entry)
    invoke(keyboard.touch, 0)
    validate(cpu.mem_read(keyboard.message + 0xF, 1) == b"\x01" and
             cpu.mem_read(keyboard.mode, 1) == b"\x05" and
             struct.unpack("<dd", cpu.mem_read(keyboard.limits, 16)) == (float(count), 0.0),
             "post-hit touch did not request ASCII input with the configured limits")

    table = []

    def capture_table(machine, _address, _size, _data):
        table.extend((machine.reg_read(UC_ARM_REG_R0), machine.reg_read(UC_ARM_REG_R1)))
        machine.emu_stop()

    handle = cpu.hook_add(UC_HOOK_CODE, capture_table, begin=keyboard.table_loader, end=keyboard.table_loader)
    invoke(keyboard.dispatcher, stop=keyboard.table_loader)
    cpu.hook_del(handle)
    validate(table == [keyboard.default_table, 34], "unexpected default keyboard resource")
    cpu.mem_write(keyboard.message + 0xF, b"\0")  # The intercepted widget initialization would clear the request.

    keys = {}
    for index in range(len(ALPHABET)):
        char_ptr = struct.unpack("<I", cpu.mem_read(keyboard.letter_table + 4 * index, 4))[0]
        keys[cpu.mem_read(char_ptr, 1)[0]] = 0x92C + index
    validate(bytes(keys) == ALPHABET, "default keyboard letter table differs")
    key = 0
    cpu.hook_add(UC_HOOK_CODE, return_value, lambda: key, begin=keyboard.widget_id, end=keyboard.widget_id)
    cpu.mem_write(KEY_EVENT, struct.pack("<III", 0x26, 0, 1))

    writes = []

    def capture_write(machine, _address, _size, _data):
        writes.append(tuple(machine.reg_read(register) for register in ARGUMENT_REGISTERS))

    cpu.hook_add(UC_HOOK_CODE, capture_write, begin=keyboard.local_writer, end=keyboard.local_writer)
    for character in text:
        key = keys[character]
        invoke(keyboard.event_callback, KEY_EVENT)
    typed = struct.unpack("<I", cpu.mem_read(keyboard.length, 4))[0]
    validate(typed == len(text) and cpu.mem_read(keyboard.text, typed) == text,
             "the keyboard callback did not buffer the requested characters")
    validate(not writes and cpu.mem_read(target, width + 2) == initial_words and
             cpu.mem_read(obj + 0x38B, width) == initial_cache,
             "typing changed LW or object cache before confirmation")
    key = final_key
    invoke(keyboard.event_callback, KEY_EVENT)

    if expected is None:
        validate(not writes and cpu.mem_read(target, width + 2) == initial_words and
                 cpu.mem_read(obj + 0x38B, width) == initial_cache,
                 "Cancel or rejected Enter unexpectedly changed LW or object cache")
    else:
        validate(len(expected) == width and writes == [(0, ord("W"), write_address, width)] and
                 cpu.mem_read(target, width + 2) == expected + initial_words[-2:] and
                 cpu.mem_read(obj + 0x38B, width) == expected,
                 "accepted Enter did not write and cache the expected word span")
    return {"inputLength": typed, "lastKey": "Enter" if final_key == ENTER else "Cancel",
            "writtenWords": width // 2 if writes else 0,
            "writtenBytesSha256": digest(expected) if writes else None,
            "nextWordUnchanged": True, "cacheMatchesExpected": True}


def check_capacity(keyboard):
    """Exercise limits with a complete independently encoded same-address record."""
    rows = {}
    for count in (1, 5, 6, 30, 31, 255, 256):
        text = (ALPHABET * 10)[:min(count, 255)]
        record = input_record(count)
        full_width = (count + 1) // 2 * 2
        rows[str(count)] = {
            "confirm": exercise(keyboard, record, text, ENTER, text.ljust(full_width, b"\0")),
            "cancel": exercise(keyboard, record, text, CANCEL, None),
        }
        if count < 255:
            rows[str(count)]["overLimit"] = exercise(keyboard, record, text + b"X", ENTER, None)
    return rows


def source_values(executable, work, path):
    """Decode the private type fields from the exact SM before interpreting either DAT."""
    raw = path.read_bytes()
    fields = layout(executable, work, path)
    return {key: value(raw, fields, key) for key in fields if key.startswith("object[0].display.")}


def check_official(executable, work, evidence):
    """Compare paired V5.1 source, embedded snapshots and complete KNS sections."""
    cases = (("input", "AMZ-ASCII-INPUT.sm", "ascii-input-native-out"),
             ("readOnly", "AMZ-ASCII-READ-V51.sm", "ascii-native-out"))
    reports, records, native_fields, sections = {}, {}, {}, {}
    for case, source_name, out_name in cases:
        source = evidence / source_name
        out = evidence / out_name / "compile"
        kns = out / "load.kns"
        with ZipFile(kns) as package:
            members = package.namelist()
            validate(len(members) == len(set(members)) == 18, "unexpected official KNS members")
            sections[case] = {name: digest(package.read(name)) for name in sorted(members)}
            records[case] = package.read("ControlPara.dat")
            knr = package.read("upLoad.knr")
        validate(records[case] == (out / "ControlPara.dat").read_bytes(),
                 "packaged and loose ControlPara.dat differ")
        native_fields[case] = source_values(executable, work, source)
        snapshot = work / (case + ".sm")
        snapshot.write_bytes(zlib.decompress(knr[4:]))
        validate(int.from_bytes(knr[:4], "big") == snapshot.stat().st_size and
                 source_values(executable, work, snapshot) == native_fields[case],
                 "embedded source differs from saved ASCII fields")
        reports[case] = {"sourceSha256": digest(source.read_bytes()), "knsSha256": digest(kns.read_bytes()),
                         "recordSha256": digest(records[case]), "recordBytes": len(records[case]),
                         "embeddedSourceSha256": digest(snapshot.read_bytes()), "knsMembers": len(members)}

    display_prefix = "object[0].display."
    controls = {str(index): native_fields["input"][display_prefix + str(index)] for index in (4, 8, 20, 22)}
    validate(controls == {"4": 1, "8": 5, "20": 1, "22": 0} and native_fields["readOnly"][display_prefix + "4"] == 0 and
             native_fields["input"] == (native_fields["readOnly"] | {display_prefix + "4": 1}),
             "official pair does not isolate the allow-input source flag")
    for field in (13, 21):
        descriptor = tuple(native_fields["input"][f"{display_prefix}{field}.{item}"] for item in range(6))
        validate(descriptor == ("LW321", 0, 1, 0, "321", "LW"), "original source does not use local LW321")
    validate(sections["input"].keys() == sections["readOnly"].keys() and
             all(sections["input"][name] == sections["readOnly"][name] for name in UNCHANGED_SECTIONS),
             "the official pair changed layout, raster or address sections")
    for case, record in records.items():
        validate(len(record) == 640 and record[0x10A] == (case == "input") and
                 struct.unpack_from("<I", record, 0x140)[0] == LOCAL_ADDRESS and
                 record[0x1A4:0x1B0] == bytes.fromhex("00 57 00 08 00 01 20 03 41 01 00 00"),
                 "unexpected official default LW321 keyboard descriptor")
        validate(not any(record[index] for index in (0x14, 0x15, 0x110, 0x111, 0x118, 0x12C, 0x274)) and
                 record[0x11A:0x11C] == b"\xFF\xFF", "official input uses nondefault gates")
    reports["sourceFields"] = controls
    reports["monitorAndInput"] = "LW321"
    reports["unchangedSections"] = {name: sections["input"][name] for name in UNCHANGED_SECTIONS}
    reports["controlParaDifferingBytes"] = sum(a != b for a, b in zip(records["input"], records["readOnly"]))
    reports["inputResults"] = {keyboard.firmware.name: exercise(keyboard, records["input"], b"XYZ", ENTER,
                                                                b"XYZ\0\0\0") for keyboard in KEYBOARDS}
    return reports


def check_compilers(executables, source, work):
    """Exercise both public compiler routes and re-open their typed SourceV122 project."""
    records = []
    source_hash = digest(source.read_bytes())
    for executable in executables:
        project = work / "model.ksp"
        run(executable, work, "--migrate-project", source, project)
        control, = objects(json.loads(project.read_bytes()))
        ascii_display = control["asciiDisplay"]
        validate(ascii_display["common"]["allowInput"] and not ascii_display["swapBytes"],
                 "compiler source import lost the supported defaults")
        for entry in ("--compile-project", "--compile-native-media-parts"):
            output = work / ("generated-" + str(len(records)))
            run(executable, work, entry, source, output)
            record = (output / "ControlPara.dat").read_bytes()
            parts = {name: digest((output / name).read_bytes()) for name in UNCHANGED_SECTIONS}
            commands = []
            validate(not any(path.name.startswith(("AMZ070W01", "AMT070W124")) for path in output.iterdir()),
                     "project compile included a device firmware image")
            if entry == "--compile-project":
                manifest = json.loads((output / "compiler-manifest.json").read_bytes())
                commands = [section["command"] for section in manifest["transferPlan"]]
                transferred_files = {section["name"] for section in manifest["transferPlan"] if section["wireBytes"]}
                validate(manifest["complete"] and not manifest["usbAccessed"] and
                         len(transferred_files) == len(manifest["files"]) == 12 and
                         transferred_files == manifest["files"].keys() and
                         manifest["files"]["ControlPara.dat"]["sha256"] == digest(record),
                         "the ordinary compile did not describe the emitted 12 project files")
            validate(len(record) == 640 and record[0] == 0x10 and
                     record[0x10A:0x10E] == bytes.fromhex("01 00 01 00") and
                     record[0x1A5] == ord("W") and record[0x1A9] == 1 and
                     record[0x11A:0x11C] == b"\xFF\xFF", "unexpected generated default input flags")
            result = {keyboard.firmware.name: {
                "enter": exercise(keyboard, record, b"XYZ", ENTER, b"XYZ\0\0\0"),
                "cancel": exercise(keyboard, record, b"ABC", CANCEL, None),
                "overLimit": exercise(keyboard, record, b"ABCDEF", ENTER, None),
                "displayAfterConfirmedWrite": simulate(keyboard.firmware, record, b"XYZ\0\0\0")["text"],
            } for keyboard in KEYBOARDS}
            validate(all(row["displayAfterConfirmedWrite"] == "XYZ" for row in result.values()),
                     "confirmed local bytes did not produce the expected monitor text")
            records.append({"exeSha256": digest(executable.read_bytes()), "sourceSha256": source_hash,
                            "route": entry, "recordSha256": digest(record), "companionPartSha256": parts,
                            "ordinaryTransferCommands": commands, "targetResults": result})
    validate(digest(source.read_bytes()) == source_hash, "file compilation modified the input SM")
    validate(len({row["recordSha256"] for row in records}) == 1,
             "compiled working and media records are different")
    validate(all(row["companionPartSha256"] == records[0]["companionPartSha256"] for row in records),
             "compiled working and media page and frame data are different")
    return records


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", type=lambda path: Path(path).resolve(), help="Lite used for official SM inspection")
    parser.add_argument("--evidence-dir", type=lambda path: Path(path).resolve())
    parser.add_argument("--source", type=lambda path: Path(path).resolve(), help="official input SM for compile checks")
    parser.add_argument("--compiled-exe", type=lambda path: Path(path).resolve(), action="append", default=[])
    parser.add_argument("--receipt", type=Path)
    args = parser.parse_args()
    if args.evidence_dir and not args.exe:
        parser.error("--evidence-dir requires --exe")
    if args.source and not args.compiled_exe:
        parser.error("--source requires --compiled-exe")

    result = {"scope": "stock ARM post-hit dispatch, default keyboard selection, key callback and local LW write",
              "physicalDeviceAccessed": False,
              "firmwareSha256": {keyboard.firmware.name: keyboard.firmware.sha256 for keyboard in KEYBOARDS},
              "capacities": {keyboard.firmware.name: check_capacity(keyboard) for keyboard in KEYBOARDS},
              "swapAndPadding": {keyboard.firmware.name: {
                  "swappedOddLength": exercise(keyboard, input_record(5, True), b"XYZ", ENTER, b"YX\0Z\0\0"),
                  "emptyEntry": exercise(keyboard, input_record(5), b"", ENTER, b"\0" * 6),
              } for keyboard in KEYBOARDS}}
    with tempfile.TemporaryDirectory(prefix="ascii-input-", dir=ROOT / "build") as scratch:
        work = Path(scratch)
        if args.evidence_dir:
            result["official"] = check_official(args.exe, work, args.evidence_dir)
        if args.compiled_exe:
            source = args.source or INPUT_FIXTURE
            result["compilerRecords"] = check_compilers(args.compiled_exe, source, work)
            if args.evidence_dir:
                validate(digest(source.read_bytes()) == result["official"]["input"]["sourceSha256"],
                         "compile source differs from the V5.1 input evidence")
                validate(all(row["companionPartSha256"] == result["official"]["unchangedSections"]
                             for row in result["compilerRecords"]),
                         "compiled page and frame parts differ from the V5.1 pair")

    rendered = json.dumps(result, ensure_ascii=False, indent=2) + "\n"
    if args.receipt:
        with args.receipt.open("x", encoding="utf8") as output:
            output.write(rendered)
    else:
        print(rendered, end="")


if __name__ == "__main__":
    main()
