"""Run a V122 local I16 vertical bar through both stock ARM renderers."""
# 20261129-8 add
import argparse
from dataclasses import dataclass
import json
from pathlib import Path
import struct

from unicorn import UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_SP

from verify_amz_firmware_page_images import firmware_frame
from verify_native_ascii_default_input import validate
from verify_native_ascii_read_runtime import ARGUMENT_REGISTERS, RECORD_BUFFER, RETURN, STACK, digest
from verify_native_bar_chart_compile import CREATED, REOPENED
from verify_native_drawing_drafts import ROOT, git_blob
from verify_native_local_split_input import PANELS, Panel, setup


@dataclass(frozen=True)
class BarRuntime:
    panel: Panel
    draw: int
    bitmap: int
    page_frame_pointer: int
    crop_buffer_pointer: int
    graphics: tuple[int, ...]


TARGETS = (
    BarRuntime(PANELS[0], 0x80075CC4, 0x80048658, 0x8015841C, 0x801588F8,
               (0x8004A47C, 0x800933F8, 0x80092BD4, 0x8004A468)),
    BarRuntime(PANELS[1], 0x8006FDE8, 0x80045208, 0x80100750, 0x80100758,
               (0x80047028, 0x8008AB80, 0x8008A35C, 0x80047014)),
)

FILES = ("ControlPara.dat", "ControlPixel.dat", "PicLenPara.dat", "SheetPara.dat")
FRAME, CROP = 0x80500000, 0x80690000
VALUES = (0, 0, 25, 50, 100, -10, 110, 110)
DESCRIPTORS = (0x124, 0x148, 0x16C)
DECODERS = (0x800AB414, 0x8009B760)
DECODER_SHA256 = "b11f25a8baa40c66e40ac7e5899b308e637f24b0b8ade3a31fe791297e0cff7a"


def decoder_image():
    """Bind the RGB565 decompressor to the identical instruction bytes in both images."""
    images = [(ROOT / "bin" / row.panel.keyboard.firmware.image).read_bytes() for row in TARGETS]
    for image, decoder, target in zip(images, DECODERS, TARGETS):
        begin = decoder - 0x80020000 + 32
        validate(digest(image) == target.panel.keyboard.firmware.sha256 and
                 digest(image[begin:begin + 612]) == DECODER_SHA256,
                 "the original chart frame decoder or firmware revision changed")
    return images[0]


def sprite_frames(files, decoder):
    """Decode each indexed original or compiled LZO sprite with the stock ARM decoder."""
    record, compressed, index, sheet = (files[name] for name in FILES)
    validate(len(record) == 640 and record[0] == 11 and
             record[0x100:0x105] == b"\0" * 5 and struct.unpack_from("<H", record, 0x106)[0] == 2 and
             record[0x108:0x10C] == b"\0\0\x05\0" and struct.unpack_from("<2d", record, 0x114) == (0.0, 100.0) and
             record[0x124:0x127] == b"\0W\0", "record is outside the verified local I16 0..100 upward bar profile")
    x, y, width, height, first, total = struct.unpack_from("<4HII", record, 4)
    size = width * height * 2
    validate(width > 0 and height > 0 and x + width <= 800 and y + height <= 480 and first == 0 and total == 2 * size,
             "invalid rectangle or two-frame surface extent")
    validate(len(sheet) == 72 and struct.unpack_from("<H", sheet, 2)[0] == 1 and
             struct.unpack_from("<I", sheet, 68)[0] == total and len(index) == 2424,
             "inconsistent standalone bar frame index or page descriptor")
    cursor = 0
    frames = []
    for entry in (2400, 2412):
        kind, span, payload = struct.unpack_from("<III", index, entry)
        validate(kind == 0 and 0 < payload <= span == (payload + 31) // 32 * 32 and cursor + span <= len(compressed),
                 "invalid aligned chart sprite index")
        frame = firmware_frame(decoder, compressed[cursor:cursor + payload], size)
        validate(frame == frame[:2] * (size // 2), "the bar fixture must use two solid RGB565 frames")
        frames.append(frame)
        cursor += span
    validate(cursor == len(compressed), "extra sprite bytes follow the indexed frames")
    return frames


def exercise(target, record, frames):
    """Use true loading, generic local poll, chart dispatch, and foreground copy before the blit seam."""
    panel = target.panel
    keyboard = panel.keyboard
    firmware = keyboard.firmware
    cpu, invoke, stub = setup(keyboard)
    cpu.mem_map(FRAME, 0x300000)
    cpu.mem_write(FRAME, b"".join(frames))
    cpu.mem_write(target.page_frame_pointer, struct.pack("<I", FRAME))
    cpu.mem_write(target.crop_buffer_pointer, struct.pack("<I", CROP))
    cpu.mem_write(RECORD_BUFFER, record)
    for entry in target.graphics:
        stub(entry)

    obj = firmware.object_base
    register = struct.unpack_from("<I", record, 0x12C)[0]
    validate(register < 4096, "the fixture LW must fit both stock word regions")
    x, y, width, height = struct.unpack_from("<4H", record, 4)
    invoke(firmware.loader, 0, 0, RECORD_BUFFER)
    validate(cpu.mem_read(obj, 0x190) == record[:0x190] and cpu.mem_read(obj + 0x284, 1) == b"\x0B" and
             cpu.mem_read(obj + 0x28A, 1) == b"\x08" and
             struct.unpack("<3I", cpu.mem_read(obj + 0x5A0, 12)) == tuple(obj + offset for offset in DESCRIPTORS),
             "type-11 loader did not copy its prefix and bind the three native descriptors")
    cpu.mem_write(firmware.current_page + 0x1E, b"\x01")
    cpu.mem_write(firmware.current_page + 0x1C, b"\0")
    cpu.mem_write(obj + 0x289, b"\x01")  # Request the first draw for a newly selected page.

    blits, draw_calls = [], []

    def capture_blit(machine, _address, _size, _data):
        rect = tuple(machine.reg_read(register) for register in ARGUMENT_REGISTERS)
        params = struct.unpack("<6I", machine.mem_read(machine.reg_read(UC_ARM_REG_SP), 24))
        blits.append((rect, params))
        machine.reg_write(UC_ARM_REG_PC, machine.reg_read(UC_ARM_REG_LR))

    cpu.hook_add(UC_HOOK_CODE, capture_blit, begin=target.bitmap, end=target.bitmap)
    cpu.hook_add(UC_HOOK_CODE, lambda *_: draw_calls.append(True), begin=target.draw, end=target.draw)

    previous = None
    rows = []
    sentinel = b"\x33\xCC" * (width * height + 1)
    for value in VALUES:
        word = keyboard.word_area + 2 * register
        cpu.mem_write(word, struct.pack("<h", value))
        invoke(firmware.local_poll)
        cached = struct.unpack("<d", cpu.mem_read(obj + 0x130, 8))[0]
        validate(cached == float(value), "the real local poll did not read the signed LW at the chart descriptor")

        cpu.mem_write(CROP, sentinel)
        blits.clear()
        draw_calls.clear()
        cpu.reg_write(UC_ARM_REG_SP, STACK)
        cpu.reg_write(UC_ARM_REG_LR, RETURN)
        for argument, initial in zip(ARGUMENT_REGISTERS, (0, 1, 0, 0)):
            cpu.reg_write(argument, initial)
        cpu.emu_start(panel.number_draw, RETURN, count=4_000_000)
        validate(cpu.reg_read(UC_ARM_REG_PC) == RETURN, "ordinary page dispatcher did not finish")
        copies = int(value != previous)
        fill = height * min(100, max(0, value)) // 100
        filled_bytes = 2 * width * fill if copies else 0
        backdrop = (0, 0, width, height)
        foreground = (0, height - fill, width, fill)
        expected_blits = [(backdrop, (1, 1, 16, 2 * width, FRAME, 0)),
                          (foreground, (1, 1, 16, 2 * width, CROP, 0))]
        validate(len(draw_calls) == copies and blits == expected_blits * copies and
                 cpu.mem_read(CROP, len(sentinel)) == frames[1][:filled_bytes] + sentinel[filled_bytes:],
                 f"wrong rectangle, sprite pixels, or repaint state for LW{register}={value}")
        validate(cpu.mem_read(word, 2) == struct.pack("<h", value) and
                 struct.unpack("<d", cpu.mem_read(obj + 0x140, 8))[0] == float(value),
                 "the drawing path changed local LW data or published an incorrect previous sample")
        rows.append({"value": value, "cached": cached, "redraw": bool(copies),
                     "backgroundRect": backdrop if copies else None, "foregroundRect": foreground if copies else None,
                     "foregroundPixelsCopied": filled_bytes // 2})
        previous = value
    return {"word": f"LW{register}", "geometry": [x, y, width, height], "values": rows}


def check(files, decoder):
    """Compare target observations and bind them to the exact members used by the runtime."""
    frames = sprite_frames(files, decoder)
    outcomes = {target.panel.keyboard.firmware.name: exercise(target, files["ControlPara.dat"], frames) for target in TARGETS}
    validate(len({json.dumps(outcome) for outcome in outcomes.values()}) == 1, "the two original bar runtimes differ")
    return {"memberSha256": {name: digest(files[name]) for name in FILES},
            "frameSha256": [digest(frame) for frame in frames],
            "rgb565": [f"{int.from_bytes(frame[:2], 'little'):04x}" for frame in frames], "targets": outcomes}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--parts", type=Path, action="append", default=[])
    parser.add_argument("--receipt", type=Path)
    args = parser.parse_args()
    decoder = decoder_image()
    report = {"scope": "stock ARM LZO frame decode, signed local poll, ordinary page draw and RGB565 crop",
              "physicalDeviceAccessed": False,
              "commonDecoderSha256": DECODER_SHA256,
              "firmwareSha256": {target.panel.keyboard.firmware.name: target.panel.keyboard.firmware.sha256
                                 for target in TARGETS},
              "original": {label: check({name: git_blob(folder, name) for name in FILES}, decoder)
                           for label, folder in (("factory", CREATED), ("reopened", REOPENED))},
              "compiled": [check({name: (directory / name).read_bytes() for name in FILES}, decoder)
                           for directory in args.parts]}
    rendered = json.dumps(report, ensure_ascii=False, indent=2) + "\n"
    if args.receipt:
        with args.receipt.open("x", encoding="utf8") as output:
            output.write(rendered)
    else:
        print(rendered, end="")


if __name__ == "__main__":
    main()
