"""Run the V122 default history table and collector through the stock AMZ ARM path."""
# 20261129-27 add

import argparse
import hashlib
import json
from pathlib import Path
import re
import struct
from tempfile import TemporaryDirectory

from unicorn import UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC

from verify_native_ascii_default_input import KEYBOARDS, validate
from verify_native_ascii_read_runtime import ARGUMENT_REGISTERS, RECORD_BUFFER
from verify_native_drawing_drafts import git_blob, objects, run
from verify_native_local_split_input import setup


NATIVE = ("docs/stage4-evidence/history-data/physical/history-data-baseline-r1/"
          "compiled/physical-native-reference")
SOURCE_SHA256 = "526117795f66b88c0c2c25f603d563a8c45a5fb9021ab2d291260e171f7fc7c1"
PANEL = KEYBOARDS[0]
COLLECT_MEMORY = 0x804B3000
FLASH_STAGING = 0x804B4000
HISTORY_BUFFER = 0x804D8000
TABLE_DRAW = 0x80056944
COLLECT_INITIALIZE = 0x80070B70
COLLECT_TICK = 0x8005BFB8
LOCAL_CAPTURE = 0x80061CF0
TABLE_TEXT = 0x800481B0
TABLE_BITMAP = 0x8004718C
EXPECTED_BOXES = ((0, 30, 108, 60), (108, 30, 214, 60), (215, 30, 323, 60))


def sha256(data):
    """Identify the compared parts and runtime image without storing duplicate bytes."""
    return hashlib.sha256(data).hexdigest()


def source_expectations(exe, work, source):
    """Read the selected LW and display geometry from the compiler's own typed input."""
    model_path = work / "source.ksp"
    run(exe, work, "--migrate-project", source, model_path)
    model = json.loads(model_path.read_bytes())
    table_objects = objects(model)
    nodes = [node for node in model["configurationNodes"] if node["kind"] == "dataCollection"]
    validate(len(table_objects) == 1 and len(nodes) == 1, "expected one table and a single collector")
    table = table_objects[0]
    validate(table["type"] == "historydata", "expected a history data table")
    properties = nodes[0]["properties"]
    history = table["historyData"]
    validate(history["collectionId"] == nodes[0]["id"] and
             len(history["columns"]) == len(properties["items"]) == 1 and
             history["columns"][0]["sourceItemId"] == properties["items"][0]["id"],
             "the history table has no stable binding to its only collection item")
    validate(properties["sampleLength"] == properties["sampleCount"] == properties["interval"] == 1 and
             properties["dataType"] == properties["samplingMode"] == 0 and
             not properties["notice"] and not properties["fullStop"] and
             history["rows"] == 5 and history["fontSize"] == 16 and
             history["showDate"] and history["showTime"] and history["columns"][0]["shown"],
             "the source is outside the one-second U16 history profile")
    register = re.fullmatch(r"LW(0|[1-9][0-9]{0,3})", properties["readAddress"])
    validate(register is not None and int(register.group(1)) <= 4095, "expected a canonical local LW")
    geometry = (table["x"] - 2, table["y"] - 2, table["width"] + 4, table["height"] + 4)
    validate(geometry[2:] == (324, 184), "expected the default frame including its two-pixel border")
    return model["targetModel"], int(register.group(1)), geometry


def verify_fields(collect, control, address, geometry):
    """Check the file fields read by the scoped runtime without requiring native stack residue."""
    x, y, width, height = geometry
    validate(len(collect) == 1424 and len(control) == 640 and control[:4] == b"\x20\0\0\0",
             "incorrect history wire segment lengths or control type")
    validate(collect[:7] == b"\0\0\x01\0\0\0\x01" and
             struct.unpack_from("<3H", collect, 0x0C) == (1, 1, 90) and
             struct.unpack_from("<I", collect, 0x14)[0] == 1 and
             collect[0x20:0x22] == b"\0B" and collect[0x44:0x46] == b"\0W" and
             collect[0x68:0x6A] == b"\0B" and struct.unpack_from("<I", collect, 0x4C)[0] == address and
             collect[0x8C:0x90] == b"\0\x04\0\0" and collect[0xA0:0xA7] == b"data_0\0",
             "Collect.dat differs from the one-word periodic sampled channel")
    validate(struct.unpack_from("<4HII", control, 4) == (x, y, width, height, 0, 119232) and
             struct.unpack_from("<4I2B3HII", control, 0x100) == (x, y + 30, width, 154, 1, 1, 0, 5, 3, 0, 0) and
             control[0x120] == 1, "history record geometry, row count, or column flags differ")
    native_column_width = 320 * (1.0 / 3.0)
    boundaries = tuple(((x + 2 + index * native_column_width) - x) / width for index in (1, 2))
    validate(struct.unpack_from("<2d", control, 0x140) == boundaries,
             "history record fractions do not match the native scene-coordinate arithmetic")


def observe_runtime(collect, control, address):
    """Run actual cold initialization, one-second scheduling, data capture and table rendering."""
    cpu, invoke, stub = setup(PANEL)
    firmware = PANEL.firmware

    def word(position):
        return struct.unpack("<I", cpu.mem_read(position, 4))[0]

    def write_word(position, value):
        cpu.mem_write(position, struct.pack("<I", value))

    write_word(word(0x80070CA8), COLLECT_MEMORY)
    write_word(word(0x80061FEC), HISTORY_BUFFER)
    write_word(word(0x80070CB8), FLASH_STAGING)
    cpu.mem_write(COLLECT_MEMORY, collect)
    for entry in (0x8002B6A8, 0x80070F84, 0x80080B64):
        stub(entry)
    # Model empty persisted storage, then let the ROM calculate its active record length.
    stub(0x80020F48, 1)
    invoke(COLLECT_INITIALIZE)
    validate(cpu.mem_read(COLLECT_MEMORY + 1, 1) == b"\x01" and
             word(COLLECT_MEMORY + 0x14) == 1 and word(COLLECT_MEMORY + 0x18) == 0,
             "initialization did not produce a one-word record and empty capacity-one buffer")
    cpu.mem_write(RECORD_BUFFER, control)
    invoke(firmware.loader, 0, 0, RECORD_BUFFER)
    obj = firmware.object_base
    validate(cpu.mem_read(obj, 0x240) == control[:0x240] and cpu.mem_read(obj + 0x284, 1) == b"\x20",
             "firmware loader did not adopt the history-data object")
    stub(0x8004EC38, obj)
    for entry in (0x80085D38, 0x80052E6C, 0x8004A5CC, 0x8004A4E8, 0x80070104):
        stub(entry)

    captions = []
    backgrounds = []
    sample_calls = []

    def capture_text(machine, _entry, _size, _data):
        text, rect, *_ = (machine.reg_read(register) for register in ARGUMENT_REGISTERS)
        caption = bytes(machine.mem_read(text, 20)).split(b"\0", 1)[0].decode("ascii")
        box = struct.unpack("<4H", machine.mem_read(rect, 8))
        captions.append((caption, box))
        machine.reg_write(UC_ARM_REG_PC, machine.reg_read(UC_ARM_REG_LR))

    def capture_background(machine, _entry, _size, _data):
        backgrounds.append(tuple(machine.reg_read(register) for register in ARGUMENT_REGISTERS[:2]))
        machine.reg_write(UC_ARM_REG_PC, machine.reg_read(UC_ARM_REG_LR))

    cpu.hook_add(UC_HOOK_CODE, capture_text, begin=TABLE_TEXT, end=TABLE_TEXT)
    cpu.hook_add(UC_HOOK_CODE, capture_background, begin=TABLE_BITMAP, end=TABLE_BITMAP)
    cpu.hook_add(UC_HOOK_CODE, lambda *_: sample_calls.append(True), begin=LOCAL_CAPTURE, end=LOCAL_CAPTURE)

    def render():
        captions.clear()
        backgrounds.clear()
        cpu.mem_write(obj + 0x289, b"\x01")
        invoke(TABLE_DRAW, 0)
        validate(backgrounds == [(0, 0)] and cpu.mem_read(obj + 0x289, 1) == b"\0",
                 "history repaint did not restore the first-language table frame")
        return list(captions)

    validate(render() == [], "an empty history buffer painted a populated row")
    rtc = word(0x80061FC0)
    for offset, value in ((8, 34), (12, 12), (0x14, 29), (0x18, 11), (0x1C, 26)):
        write_word(rtc + offset, value)
    cpu.mem_write(word(0x8005C194), b"\x14")
    local_word = word(0x80061FF4) + 2 * address
    second = 0
    stub(0x800B0E54, lambda: second)
    observations = []
    # A second poll in the same RTC second must retain the prior value. The next second replaces it.
    for second, value, expected, expected_calls in ((56, 321, 321, 1), (56, 438, 321, 1), (57, 617, 617, 2)):
        write_word(rtc + 4, second)
        cpu.mem_write(local_word, struct.pack("<H", value))
        invoke(COLLECT_TICK)
        row = bytes(cpu.mem_read(HISTORY_BUFFER, 22))
        expected_date, expected_time = "26/11/29", f"12:34:{second}"
        validate(len(sample_calls) == expected_calls and word(COLLECT_MEMORY + 0x18) == 1 and
                 row[:10] == expected_date.encode("ascii").ljust(10, b"\0") and
                 row[10:20] == expected_time.encode("ascii").ljust(10, b"\0") and
                 row[20:22] == struct.pack("<H", expected),
                 f"native periodic capture produced the wrong row at second {second}: {row.hex()}")
        rendered = render()
        validate(rendered == list(zip((expected_time, expected_date, str(expected)), EXPECTED_BOXES)),
                 f"the runtime table rendered unexpected content or rectangles: {rendered}")
        observations.append({"second": second, "sampleCount": expected_calls, "row": row.hex(), "rendered": rendered})
    return observations


def verify(exe, work, source):
    """Compare an original package against the current executable's compiled parts."""
    model, address, geometry = source_expectations(exe, work, source)
    output = work / "compiled"
    run(exe, work, "--compile-project", source, output)
    members = ("Collect.dat", "ControlPara.dat")
    original = {name: git_blob(NATIVE, name) for name in members}
    candidate = {name: (output / name).read_bytes() for name in members}
    validate(sha256(git_blob(NATIVE, "input-native.sm")) == SOURCE_SHA256, "unexpected original history source")
    verify_fields(original["Collect.dat"], original["ControlPara.dat"], 0, (148, 98, 324, 184))
    verify_fields(candidate["Collect.dat"], candidate["ControlPara.dat"], address, geometry)
    expected = observe_runtime(original["Collect.dat"], original["ControlPara.dat"], 0)
    observed = observe_runtime(candidate["Collect.dat"], candidate["ControlPara.dat"], address)
    validate(expected == observed, "original and Lite collection or display behavior differ")
    return {
        "firmware": PANEL.firmware.name,
        "firmwareSha256": PANEL.firmware.sha256,
        "executableSha256": sha256(exe.read_bytes()),
        "originalSourceSha256": SOURCE_SHA256,
        "sourceSha256": sha256(source.read_bytes()),
        "sourceTarget": model,
        "modelAddress": f"LW{address}",
        "geometry": geometry,
        "originalMembers": {name: sha256(data) for name, data in original.items()},
        "compiledMembers": {name: sha256(data) for name, data in candidate.items()},
        "coldStartBlank": True,
        "observations": observed,
        "physicalDeviceAccessed": False,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--lite-exe", required=True, type=Path)
    parser.add_argument("--source", required=True, type=Path)
    parser.add_argument("--scratch", required=True, type=Path)
    parser.add_argument("--receipt", type=Path)
    args = parser.parse_args()
    with TemporaryDirectory(prefix="amz-history-data-", dir=args.scratch.resolve(strict=True)) as temporary:
        report = verify(args.lite_exe.resolve(strict=True), Path(temporary), args.source.resolve(strict=True))
    if args.receipt:
        args.receipt.write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    print(f'{report["modelAddress"]}: empty table, one-second sample, duplicate-second suppression and replacement verified')


if __name__ == "__main__":
    main()
