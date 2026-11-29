"""Verify V122 circular chart records against both shipped ARM renderers."""
# 20261129-20 add

import argparse
from collections import Counter
from dataclasses import dataclass
import json
from pathlib import Path
import struct

from unicorn import UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_SP

from verify_amz_firmware_page_images import firmware_frame
from verify_native_ascii_default_input import validate
from verify_native_ascii_read_runtime import ARGUMENT_REGISTERS, RECORD_BUFFER, digest
from verify_native_bar_chart_runtime import FILES, FRAME, TARGETS as GRAPHICS_TARGETS, BarRuntime, decoder_image
from verify_native_drawing_drafts import ROOT, git_blob
from verify_native_local_split_input import setup


@dataclass(frozen=True)
class DonutRuntime:
    graphics: BarRuntime
    renderer: int
    color: int
    alpha: int
    arc: int


TARGETS = (
    DonutRuntime(GRAPHICS_TARGETS[0], 0x80074E44, 0x8004A4E8, 0x8004A57C, 0x80048498),
    DonutRuntime(GRAPHICS_TARGETS[1], 0x8006EF68, 0x80047094, 0x80047128, 0x80045048),
)
BASE = "docs/stage4-evidence/chart"
FACTORY = BASE + "/native/compiled/donut-default-r4"
REOPENED = BASE + "/physical/chart-donut-baseline-r1/compiled/physical-native-reference"
SOURCE_SHA = "f3e3294fafe3f77b80ca10bc7aa86b151f335e0fe07e812e5ef6c5cb2c5bd399"
SPRITE_SHA = "5fb37e2cd423e0d33be253a19ac547bb1da7bc1f8814d8a3cc7928114628ebbe"
VALUES = (0, 0, 1, 25, 50, 75, 99, 100, 110, 65535, 65535)
WIDTH = HEIGHT = 202
SURFACE_SIZE = WIDTH * HEIGHT * 2


def independent_record(x, y, local_word, color):
    """Construct the known record fields without importing any vendor control bytes."""
    record = bytearray(640)
    record[:4] = bytes.fromhex("0b00000e")
    struct.pack_into("<4HII", record, 4, x, y, WIDTH, HEIGHT, 0, SURFACE_SIZE)
    # Mode, U16 type, arc foreground, solid outline, full span, pen color and circle mode.
    struct.pack_into("<10I", record, 0x100, 3, 0, color, 0, 1, 0, 360, color, 0, 1)
    struct.pack_into("<5d", record, 0x128, 0.0, 100.0, 100.0, x + 101.0, y + 101.0)
    record[0x151] = ord("W")
    struct.pack_into("<I", record, 0x158, local_word)
    return bytes(record)


def profile(record):
    """Read only the known runtime and visible circle geometry fields."""
    validate(len(record) == 640 and record[0] == 11 and
             struct.unpack_from("<2I", record, 0x100) == (3, 0) and
             struct.unpack_from("<2I", record, 0x118)[0] == 360 and
             struct.unpack_from("<2I", record, 0x120) == (0, 1) and record[0x150:0x153] == b"\0W\0",
             "the record is outside the ordinary V122 U16 full-circle profile")
    x, y, width, height, frame, size = struct.unpack_from("<4HII", record, 4)
    minimum, maximum, radius, center_x, center_y = struct.unpack_from("<5d", record, 0x128)
    local_word = struct.unpack_from("<I", record, 0x158)[0]
    validate((width, height, frame, size) == (WIDTH, HEIGHT, 0, SURFACE_SIZE) and
             x + width <= 800 and y + height <= 480 and (minimum, maximum) == (0.0, 100.0) and
             (radius, center_x, center_y) == (100.0, x + 101.0, y + 101.0) and local_word < 4096,
             "invalid circular sprite, range, local LW or center")
    return x, y, local_word


def decode(files, decoder):
    """Check the loaded surface and unpack native RGB565 with the stock ARM decoder."""
    record, compressed, index, sheet = (files[key] for key in FILES)
    profile(record)
    validate(len(sheet) == 72 and struct.unpack_from("<H", sheet, 2)[0] == 1 and
             struct.unpack_from("<I", sheet, 68)[0] == SURFACE_SIZE and len(index) == 2412 and
             struct.unpack_from("<I", index, 1600)[0] == 1,
             "expected a single indexed 202×202 RGB565 circle")
    kind, span, payload = struct.unpack_from("<3I", index, 2400)
    validate(kind == 0 and 0 < payload <= span == (payload + 31) // 32 * 32 and span == len(compressed),
             "invalid circle compression entry")
    return firmware_frame(decoder, compressed[:payload], SURFACE_SIZE), [kind, span, payload]


def exercise(target, record, surface):
    """Run actual object loading, U16 LW polling, redraw dispatch and arc argument calculation."""
    graphics = target.graphics
    panel = graphics.panel
    keyboard = panel.keyboard
    firmware = keyboard.firmware
    cpu, invoke, stub = setup(keyboard)
    cpu.mem_map(FRAME, 0x20000)
    cpu.mem_write(FRAME, surface)
    cpu.mem_write(graphics.page_frame_pointer, struct.pack("<I", FRAME))
    cpu.mem_write(RECORD_BUFFER, record)
    for address in graphics.graphics:
        stub(address)

    x, y, local_word = profile(record)
    cell = keyboard.word_area + 2 * local_word
    obj = firmware.object_base
    color = struct.unpack_from("<I", record, 0x108)[0]
    alpha = record[0x114]
    invoke(firmware.loader, 0, 0, RECORD_BUFFER)
    validate(cpu.mem_read(obj, 0x190) == record[:0x190] and cpu.mem_read(obj + 0x284, 1) == b"\x0b" and
             cpu.mem_read(obj + 0x28A, 1) == b"\x06" and
             struct.unpack("<I", cpu.mem_read(obj + 0x5A0, 4))[0] == obj + 0x150,
             "the stock loader did not copy the known prefix and bind its private monitor descriptor")
    cpu.mem_write(firmware.current_page + 0x1E, b"\x01")
    cpu.mem_write(firmware.current_page + 0x1C, b"\0")
    cpu.mem_write(obj + 0x289, b"\x01")

    events, draws = [], []

    def capture(machine, _address, _size, name):
        args = tuple(machine.reg_read(register) for register in ARGUMENT_REGISTERS)
        sp = machine.reg_read(UC_ARM_REG_SP)
        if name == "bitmap":
            value = (args, struct.unpack("<6I", machine.mem_read(sp, 24)))
        elif name == "arc":
            value = (args, struct.unpack("<2i", machine.mem_read(sp, 8)))
        else:
            value = args[0]
        events.append((name, value))
        machine.reg_write(UC_ARM_REG_PC, machine.reg_read(UC_ARM_REG_LR))

    for address, name in ((graphics.bitmap, "bitmap"), (target.color, "color"),
                          (target.alpha, "alpha"), (target.arc, "arc")):
        cpu.hook_add(UC_HOOK_CODE, capture, name, begin=address, end=address)
    cpu.hook_add(UC_HOOK_CODE, lambda *_: draws.append(True), begin=target.renderer, end=target.renderer)

    bitmap = ("bitmap", ((0, 0, WIDTH, HEIGHT), (1, 1, 16, 2 * WIDTH, FRAME, 0)))
    prior = None
    rows = []
    for value in VALUES:
        cpu.mem_write(cell, struct.pack("<H", value))
        invoke(firmware.local_poll)
        cached = struct.unpack("<d", cpu.mem_read(obj + 0x15C, 8))[0]
        validate(cached == float(value), "generic local polling failed to read the original unsigned descriptor")
        events.clear()
        draws.clear()
        invoke(panel.number_draw, 0, 1)
        changed = value != prior
        span = -(min(100, value) * 360 // 100)
        expected = []
        if changed:
            if prior is None:
                expected.append(bitmap)
            expected.extend((("color", color), bitmap, ("alpha", alpha),
                             ("arc", ((101, 101, 100, 100), (span, 0)))))
        validate(events == expected and len(draws) == int(changed),
                 f"invalid stock arc or redraw behavior for LW{local_word}={value}: {events}")
        validate(cpu.mem_read(cell, 2) == struct.pack("<H", value) and
                 struct.unpack("<d", cpu.mem_read(obj + 0x16C, 8))[0] == float(value),
                 "rendering changed local LW or recorded an incorrect previous sample")
        rows.append({"value": value, "cached": cached, "redraw": changed,
                     "spanDegrees": span if changed else None, "backgroundCopies": events.count(bitmap)})
        prior = value
    validate(cpu.mem_read(FRAME, len(surface)) == surface, "arc rendering changed the base sprite")
    return {"localWord": local_word, "deviceGeometry": [x, y, WIDTH, HEIGHT],
            "colorRgb24Le": color, "alphaArgument": alpha, "values": rows}


def both(record, surface):
    """Require both original firmware variants to produce identical arc behavior."""
    outcomes = {t.graphics.panel.keyboard.firmware.name: exercise(t, record, surface) for t in TARGETS}
    validate(len({json.dumps(row) for row in outcomes.values()}) == 1, "original circle runtimes differ")
    return outcomes


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--receipt", type=Path)
    args = parser.parse_args()
    source = (ROOT / "resources/native-chart-donut.sm").read_bytes()
    validate(digest(source) == SOURCE_SHA and
             git_blob(BASE + "/native", "donut-default.sm") == git_blob(REOPENED, "input-native.sm") == source,
             "the two original circle archives do not use the same source")
    original = {label: {n: git_blob(path, n) for n in (*FILES, "SheetPixel.dat")}
                for label, path in (("factory", FACTORY), ("reopened", REOPENED))}
    compared = [name for name in original["factory"] if name != "ControlPara.dat"]
    validate(all(original["factory"][name] == original["reopened"][name] for name in compared),
             "the same-source circle background or sprite index differs across the original archives")
    decoder = decoder_image()
    surface, index = decode(original["factory"], decoder)
    palette = Counter(value for value, in struct.iter_unpack("<H", surface))
    validate(digest(surface) == SPRITE_SHA and palette[0xC6FF] == 39483 and len(palette) == 83,
             "the original RGB565 circle surface changed")
    runtime = {label: both(files["ControlPara.dat"], surface) for label, files in original.items()}
    generated = independent_record(145, 126, 700, 0xBC8129)
    runtime["independentRecord"] = both(generated, surface)
    report = {"sourceSha256": SOURCE_SHA, "sameSourceMembers": {n: digest(original["factory"][n]) for n in compared},
              "spriteIndex": index, "decodedSpriteSha256": SPRITE_SHA, "backgroundRgb565": "C6FF",
              "backgroundPixels": palette[0xC6FF], "decodedPaletteColors": len(palette),
              "recordChangesBetweenOriginalRuns": sum(a != b for a, b in
                                                       zip(original["factory"]["ControlPara.dat"],
                                                           original["reopened"]["ControlPara.dat"])),
              "generatedRecordSha256": digest(generated), "runtime": runtime,
              "scope": "stock LZO decode, loader, unsigned LW poll, normal page dispatch and arc arguments",
              "physicalDeviceAccessed": False}
    encoded = json.dumps(report, indent=2) + "\n"
    if args.receipt:
        with args.receipt.open("x", encoding="utf8") as output:
            output.write(encoded)
    else:
        print(encoded, end="")


if __name__ == "__main__":
    main()
