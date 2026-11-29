"""Verify the stock V122 200×200 local I16 meter through the ARM drawing boundary."""
# 20261129-11 add
import argparse
from dataclasses import dataclass
import json
import math
from pathlib import Path
import struct

from unicorn import UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_SP

from verify_amz_firmware_page_images import firmware_frame
from verify_native_ascii_default_input import validate
from verify_native_ascii_read_runtime import ARGUMENT_REGISTERS, RECORD_BUFFER, digest
from verify_native_bar_chart_runtime import BarRuntime, FILES, FRAME, TARGETS as GRAPHICS_TARGETS, decoder_image
from verify_native_drawing_drafts import git_blob
from verify_native_local_split_input import setup


@dataclass(frozen=True)
class MeterRuntime:
    graphics: BarRuntime
    renderer: int
    color: int
    line: int
    overlay: int


TARGETS = (
    MeterRuntime(GRAPHICS_TARGETS[0], 0x80077058, 0x8004A4E8, 0x80048B70, 0x800AE7C8),
    MeterRuntime(GRAPHICS_TARGETS[1], 0x8007117C, 0x80047094, 0x80045720, 0x8009C500),
)

FACTORY = "docs/stage4-evidence/chart/native/compiled/meter-default-r7"
REOPENED = "docs/stage4-evidence/chart/physical/chart-meter-baseline-r1/compiled/physical-native-reference"
VALUES = (0, 0, 25, 50, 75, 100, -10, 110, 110)
ENDPOINTS = {0: (100, 53), 25: (147, 99), 50: (100, 146), 75: (53, 100), 100: (99, 53)}
TICK_ENDPOINTS = {(100, 46), (142, 58), (62, 62), (46, 100), (164, 100), (62, 138), (142, 142), (100, 164)}


def independent_record(x, y, word):
    """Build the known instrument fields in a fresh wire record without copying vendor fill."""
    record = bytearray(640)
    record[:4] = bytes.fromhex("0b 00 00 0e")
    struct.pack_into("<4HII", record, 4, x, y, 200, 200, 0, 80_000)
    struct.pack_into("<IH", record, 0x100, 2, 2)
    struct.pack_into("<6I", record, 0x108, 8, 0xFF, 0xFFFF00, 0xFF, 1, 1)
    struct.pack_into("<5d", record, 0x120, 0.0, 100.0, 53.57142857142858, x + 100.0, y + 100.0)
    record[0x149] = ord("W")
    struct.pack_into("<I", record, 0x150, word)
    return bytes(record)


def profile(record):
    """Read the admitted 200-pixel circular instrument, limits and local descriptor."""
    validate(len(record) == 640 and record[0] == 11 and struct.unpack_from("<I", record, 0x100)[0] == 2 and
             struct.unpack_from("<H", record, 0x104)[0] == 2 and struct.unpack_from("<I", record, 0x108)[0] == 8 and
             struct.unpack_from("<I", record, 0x11C)[0] == 1 and struct.unpack_from("<2d", record, 0x120) == (0.0, 100.0) and
             record[0x148:0x14B] == b"\0W\0", "the record is outside the default local I16 circular meter profile")
    x, y, width, height, frame_offset, frame_bytes = struct.unpack_from("<4HII", record, 4)
    radius, center_x, center_y = struct.unpack_from("<3d", record, 0x130)
    word = struct.unpack_from("<I", record, 0x150)[0]
    validate((width, height, frame_offset, frame_bytes) == (200, 200, 0, 80_000) and x + width <= 800 and y + height <= 480 and
             math.isclose(radius, 53.57142857142858) and math.isclose(center_x, x + 100) and
             math.isclose(center_y, y + 100) and word < 4096, "the default face geometry or local LW is invalid")
    return x, y, width, height, word


def decode(files, decoder):
    """Check the page and one aligned compressed sprite before running the native reader."""
    record, compressed, index, sheet = (files[key] for key in FILES)
    profile(record)
    validate(len(sheet) == 72 and struct.unpack_from("<H", sheet, 2)[0] == 1 and struct.unpack_from("<I", sheet, 68)[0] == 80_000 and
             len(index) == 2412, "the page and frame index must describe a single meter")
    kind, span, payload = struct.unpack_from("<3I", index, 2400)
    validate(kind == 0 and 0 < payload <= span == (payload + 31) // 32 * 32 and span == len(compressed),
             "the meter sprite padding or payload length is invalid")
    return firmware_frame(decoder, compressed[:payload], 80_000), (kind, span, payload)


def invoke_meter(target, record, sprite):
    """Exercise loading, actual LW polling, repaint decisions and both needle primitives."""
    graphics = target.graphics
    panel = graphics.panel
    keyboard = panel.keyboard
    firmware = keyboard.firmware
    cpu, invoke, stub = setup(keyboard)
    cpu.mem_map(FRAME, 0x20000)
    cpu.mem_write(FRAME, sprite)
    cpu.mem_write(graphics.page_frame_pointer, struct.pack("<I", FRAME))
    cpu.mem_write(RECORD_BUFFER, record)
    for entry in graphics.graphics:
        stub(entry)

    obj = firmware.object_base
    x, y, width, height, word = profile(record)
    cell = keyboard.word_area + 2 * word
    color_word = struct.unpack_from("<I", record, 0x10C)[0]
    invoke(firmware.loader, 0, 0, RECORD_BUFFER)
    validate(cpu.mem_read(obj, 0x190) == record[:0x190] and cpu.mem_read(obj + 0x284, 1) == b"\x0B" and
             cpu.mem_read(obj + 0x28A, 1) == b"\x06" and
             struct.unpack("<I", cpu.mem_read(obj + 0x5A0, 4))[0] == obj + 0x148,
             "instrument loader did not bind its only private monitor descriptor")
    cpu.mem_write(firmware.current_page + 0x1E, b"\x01")
    cpu.mem_write(firmware.current_page + 0x1C, b"\0")
    cpu.mem_write(obj + 0x289, b"\x01")  # Request an initial repaint.

    events, rendered = [], []

    def capture(machine, _address, _size, name):
        args = tuple(machine.reg_read(register) for register in ARGUMENT_REGISTERS)
        stack = machine.reg_read(UC_ARM_REG_SP)
        if name == "bitmap":
            value = (args, struct.unpack("<6I", machine.mem_read(stack, 24)))
        elif name == "color":
            value = args[0]
        elif name == "line":
            value = args
        else:
            value = struct.unpack("<2d", struct.pack("<4I", *args)) + struct.unpack("<2d", machine.mem_read(stack, 16))
        events.append((name, value))
        machine.reg_write(UC_ARM_REG_PC, machine.reg_read(UC_ARM_REG_LR))

    for entry, name in ((graphics.bitmap, "bitmap"), (target.color, "color"), (target.line, "line"), (target.overlay, "overlay")):
        cpu.hook_add(UC_HOOK_CODE, capture, name, begin=entry, end=entry)
    cpu.hook_add(UC_HOOK_CODE, lambda *_: rendered.append(True), begin=target.renderer, end=target.renderer)

    previous = None
    rows = []
    for value in VALUES:
        cpu.mem_write(cell, struct.pack("<h", value))
        invoke(firmware.local_poll)
        cached = struct.unpack("<d", cpu.mem_read(obj + 0x154, 8))[0]
        validate(cached == float(value), "generic local polling did not update the signed instrument cache")
        events.clear()
        rendered.clear()
        invoke(panel.number_draw, 0, 1)
        end_x, end_y = ENDPOINTS[min(100, max(0, value))]
        copies = (2 if previous is None else 1) if previous != value else 0
        line = (100, 100, end_x, end_y)
        overlay = (float(end_x), float(end_y), 100.0, 100.0)
        background = ("bitmap", ((0, 0, width, height), (1, 1, 16, 2 * width, FRAME, 0)))
        expected = [background] * copies + [("color", color_word), ("line", line), ("overlay", overlay)] if copies else []
        validate(events == expected and len(rendered) == int(copies > 0),
                 f"wrong face or needle drawing for LW{word}={value}: {events}")
        validate(cpu.mem_read(cell, 2) == struct.pack("<h", value) and
                 struct.unpack("<d", cpu.mem_read(obj + 0x164, 8))[0] == float(value),
                 "the drawing path changed the LW or tracked the wrong previous value")
        rows.append({"value": value, "cached": cached, "faceBlits": copies, "line": line if copies else None,
                     "overlayEndpointCenter": overlay if copies else None})
        previous = value
    validate(cpu.mem_read(FRAME, len(sprite)) == sprite, "needle drawing mutated the source face sprite")
    return {"monitor": f"LW{word}", "geometry": [x, y, width, height], "needleColorWord": color_word, "values": rows}


def check(files, frame, index):
    """Bind dual-target runtime results to the original or compiled members."""
    outcomes = {target.graphics.panel.keyboard.firmware.name: invoke_meter(target, files["ControlPara.dat"], frame)
                for target in TARGETS}
    validate(len({json.dumps(outcome) for outcome in outcomes.values()}) == 1, "the two original meter renderers differ")
    return {"memberSha256": {key: digest(files[key]) for key in FILES}, "frameSha256": digest(frame),
            "frameIndex": index, "rgb565PaletteSize": len(set(struct.iter_unpack("<H", frame))), "targets": outcomes}


def difference(factory, reopened):
    """Locate the one-pixel differences at the original eight tick endpoints."""
    rows = []
    for index in range(40_000):
        offset = 2 * index
        first, second = (struct.unpack_from("<H", frame, offset)[0] for frame in (factory, reopened))
        if first != second:
            rows.append((index % 200, index // 200, f"{first:04x}", f"{second:04x}"))
    validate({row[:2] for row in rows} == TICK_ENDPOINTS and all(row[2] == "f800" for row in rows),
             "the original context pixel spans differ beyond the eight tick endpoints")
    return rows


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--parts", type=Path, action="append", default=[])
    parser.add_argument("--receipt", type=Path)
    args = parser.parse_args()
    decoder = decoder_image()
    reference = {name: {key: git_blob(folder, key) for key in FILES}
                 for name, folder in (("factory", FACTORY), ("reopened", REOPENED))}
    frames = {name: decode(files, decoder) for name, files in reference.items()}
    report = {"scope": "stock ARM LZO face decode, signed local LW polling, meter dispatch and needle drawing parameters",
              "physicalDeviceAccessed": False,
              "firmwareSha256": {target.graphics.panel.keyboard.firmware.name: target.graphics.panel.keyboard.firmware.sha256
                                 for target in TARGETS},
              "original": {name: check(files, *frames[name]) for name, files in reference.items()},
              "originalFaceDifferences": difference(frames["factory"][0], frames["reopened"][0]),
              "compiled": []}
    independent = reference["factory"] | {"ControlPara.dat": independent_record(146, 127, 37)}
    report["independentRecordWithOriginalFace"] = check(independent, *frames["factory"])
    for directory in args.parts:
        files = {key: (directory / key).read_bytes() for key in FILES}
        frame, index = decode(files, decoder)
        comparison = {name: sum(original != created for original, created in
                                zip(struct.iter_unpack("<H", raw), struct.iter_unpack("<H", frame)))
                      for name, (raw, _) in frames.items()}
        report["compiled"].append(check(files, frame, index) | {"differentFacePixels": comparison})

    rendered = json.dumps(report, ensure_ascii=False, indent=2) + "\n"
    if args.receipt:
        with args.receipt.open("x", encoding="utf8") as output:
            output.write(rendered)
    else:
        print(rendered, end="")


if __name__ == "__main__":
    main()
