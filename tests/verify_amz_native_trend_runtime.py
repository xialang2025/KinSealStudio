"""Replay V122 local I16 trend sampling in the stock AMZ070W01 firmware."""
# 20261201-1 add

import argparse
from pathlib import Path
import struct

from unicorn import UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2

from verify_native_ascii_default_input import KEYBOARDS, validate
from verify_native_ascii_read_runtime import RECORD_BUFFER
from verify_native_drawing_drafts import git_blob
from verify_native_local_split_input import setup


NATIVE = (
    "docs/stage4-evidence/trend/physical/trend-baseline-r1/"
    "compiled/physical-native-reference"
)
SAMPLE_VALUES = (127, -123, 754, -32768, 32767)
SCHEDULE = 0x80033D2C
LOCAL_READ = 0x8007F904
GROUP_COUNT_POINTER = 0x80033DB8
GROUP_TABLE_POINTER = 0x80033DBC
LOCAL_WORDS_POINTER = 0x80065E98
POINT_BUFFER_POINTER = 0x80065EA0
POINT_BUFFER_SIZE = 0x4008
GROUP_SIZE = 0x34
READ_ADDRESS = 0x18
TICK_MS = 75
INTERVAL_MS = 1000
CURVE_BOOT, FLASH_READ, CURVE_BLOCK, FLASH_BUFFER = 0x800716F4, 0x8002B6A8, 0x3B2, 0x808C0000
TREND_DRAW, POLYLINE, BIT_BASE = 0x80077C54, 0x80048C70, 0x80308128
DRAW_SERVICES = (0x80085D38, 0x8004718C, 0x8004A4E8, 0x8004A554, 0x80070104)


def read_group(curve, control):
    """Validate a full default one-channel V122 file pair before adapting its group."""
    validate(len(curve) == 501 and curve[0] == 1 and len(control) == 640 and control[0] == 0x71,
             "expected the single-group V122 Curve.dat and its type-113 ControlPara.dat")
    group = curve[1:1 + GROUP_SIZE]
    address = struct.unpack_from("<I", group, READ_ADDRESS)[0]
    validate(group[:7] == b"\0\0\1\0\0\0\x71" and
             struct.unpack_from("<2I", group, 8) == (1, 0) and group[0x10:0x13] == b"\0W\0" and
             address <= 4095 and struct.unpack_from("<3I", control, 0x110) == (1, 60, 1),
             "expected an idle one-second signed I16 trend with one valid local LW address")
    return group, address


def replay(group):
    """Prove stock cycle timing, signed reads and shifting without modifying the LW bank."""
    address = struct.unpack_from("<I", group, READ_ADDRESS)[0]
    cpu, invoke, _ = setup(KEYBOARDS[0])

    def word(position):
        return struct.unpack("<I", cpu.mem_read(position, 4))[0]

    def points(count):
        if count == 0:
            return ()
        return struct.unpack(f"<{count}f", cpu.mem_read(buffer + 8, count * 4))

    groups = word(GROUP_TABLE_POINTER)
    buffer = word(POINT_BUFFER_POINTER)
    local = word(LOCAL_WORDS_POINTER) + address * 2
    cpu.mem_write(word(GROUP_COUNT_POINTER), struct.pack("<I", 1))
    cpu.mem_write(groups, bytes(group))
    cpu.mem_write(buffer, bytes(POINT_BUFFER_SIZE))
    # The stock timer observes elapsed time before adding the next 75 ms.
    accumulation_ticks = (INTERVAL_MS + TICK_MS - 1) // TICK_MS
    expected = ()
    for position, value in enumerate(SAMPLE_VALUES):
        register_value = struct.pack("<h", value)
        cpu.mem_write(local, register_value)
        for tick in range(1, accumulation_ticks + 1):
            invoke(SCHEDULE)
            invoke(LOCAL_READ)
            validate(cpu.mem_read(groups, 1) == b"\0" and
                     cpu.mem_read(groups + 5, 1) == bytes([position]) and
                     word(groups + 0x0C) == tick * TICK_MS and points(position) == expected,
                     f"LW{address}: trend sampled or moved earlier points before the 1 s deadline")
        invoke(SCHEDULE)
        validate(cpu.mem_read(groups, 1) == b"\1" and
                 cpu.mem_read(groups + 5, 1) == bytes([position + 1]) and
                 word(groups + 0x0C) == 0,
                 f"LW{address}: due tick did not mark the group ready and advance the point count")
        invoke(LOCAL_READ)
        expected = (float(value), *expected)
        validate(cpu.mem_read(groups, 1) == b"\0" and points(position + 1) == expected and
                 cpu.mem_read(local, 2) == register_value,
                 f"LW{address}: native signed sample or newest-to-oldest shift differs")
    return expected


def replay_plot(curve, control):
    """Load the compiled curve and prove the isolated trigger, projection and clear path."""
    group, address = read_group(curve, control)
    trigger = struct.unpack_from("<I", control, 0x144)[0]
    clear = struct.unpack_from("<I", control, 0x168)[0]
    validate(control[0x13C:0x13F] == control[0x160:0x163] == b"\0B\0" and
             trigger <= 4095 and clear <= 4095, "expected two station-zero local bit operands")
    if trigger == clear:
        # The vendor's default aliases both functions. A separate pair isolates their effects.
        adjusted = bytearray(control)
        trigger, clear = 37, 38
        struct.pack_into("<I", adjusted, 0x144, trigger)
        struct.pack_into("<I", adjusted, 0x168, clear)
        control = bytes(adjusted)

    keyboard = KEYBOARDS[0]
    firmware = keyboard.firmware
    cpu, invoke, stub = setup(keyboard)
    obj = firmware.object_base
    cpu.mem_map(FLASH_BUFFER, 0x40000)
    plots = []

    def word(position):
        return struct.unpack("<I", cpu.mem_read(position, 4))[0]

    def return_to_caller(machine):
        machine.reg_write(UC_ARM_REG_R0, 0)
        machine.reg_write(UC_ARM_REG_PC, machine.reg_read(UC_ARM_REG_LR))

    def read_flash(machine, _entry, _size, _context):
        block, target, size = (machine.reg_read(reg) for reg in (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2))
        validate((block, target, size) == (CURVE_BLOCK, FLASH_BUFFER, 0x40000), "unexpected stock curve flash read")
        machine.mem_write(target, curve.ljust(size, b"\xff"))
        return_to_caller(machine)

    def capture_polyline(machine, _entry, _size, _context):
        pointer, count = (machine.reg_read(reg) for reg in (UC_ARM_REG_R0, UC_ARM_REG_R1))
        validate(1 <= count <= 61, "stock polyline exceeded its 60 samples and leading anchor")
        plots.append(list(struct.iter_unpack("<2h", machine.mem_read(pointer, count * 4))))
        return_to_caller(machine)

    groups = word(GROUP_TABLE_POINTER)
    buffer = word(POINT_BUFFER_POINTER)
    local = word(LOCAL_WORDS_POINTER) + address * 2
    cpu.hook_add(UC_HOOK_CODE, read_flash, begin=FLASH_READ, end=FLASH_READ)
    cpu.hook_add(UC_HOOK_CODE, capture_polyline, begin=POLYLINE, end=POLYLINE)
    for service in DRAW_SERVICES:
        stub(service)
    stub(0x8004EC38, RECORD_BUFFER)
    cpu.mem_write(RECORD_BUFFER, control)
    invoke(CURVE_BOOT)
    validate(bytes(cpu.mem_read(groups, GROUP_SIZE)) == group, "stock loader changed the curve descriptor")
    invoke(firmware.loader, 0, 0, RECORD_BUFFER)
    validate(bytes(cpu.mem_read(obj, 0x244)) == control[:0x244] and cpu.mem_read(obj + 0x284, 1) == b"\x71",
             "stock page loader did not adopt the type-113 control record")
    cpu.mem_write(firmware.current_page + 0x1E, b"\1")
    cpu.mem_write(0x801582F0, b"\x0a")

    def sample(value):
        cpu.mem_write(local, struct.pack("<h", value))
        for _ in range((INTERVAL_MS + TICK_MS - 1) // TICK_MS + 1):
            invoke(SCHEDULE)
            invoke(LOCAL_READ)
        validate(struct.unpack("<f", cpu.mem_read(buffer + 8, 4))[0] == value,
                 "stock scheduler did not advance the latest signed point")

    def draw(trigger_level, clear_level):
        cpu.mem_write(BIT_BASE + trigger, bytes([trigger_level]))
        cpu.mem_write(BIT_BASE + clear, bytes([clear_level]))
        invoke(firmware.local_poll)
        levels = tuple(struct.unpack("<d", cpu.mem_read(obj + offset, 8))[0] for offset in (0x148, 0x16C))
        validate(levels == (trigger_level, clear_level), "stock polling read the wrong LB operands")
        invoke(TREND_DRAW, 0)

    sample(-25)
    draw(0, 0)
    validate(not plots, "an inactive trigger drew a polyline")
    sample(375)
    draw(1, 0)
    sample(500)
    draw(1, 0)
    expected = [(36, 73), (39, 88), (42, 134), (45, 134), (48, 134)]
    validate(len(plots) == 2 and plots[-1] == expected,
             f"stock drawing projection differs: {plots}")
    draw(0, 0)
    validate(len(plots) == 2 and cpu.mem_read(groups + 5, 1) == b"\3",
             "dropping the trigger cleared the sample buffer or continued drawing")
    draw(0, 1)
    validate(cpu.mem_read(groups + 5, 1) == b"\0" and cpu.mem_read(buffer + 8, 12) == bytes(12),
             "the clear rising edge did not clear the sample count and point history")
    return trigger, clear, expected


def verify(curve, control, description):
    """Exercise the actual group followed by one isolated alternate LW address."""
    group, address = read_group(curve, control)
    expected = replay(group)
    other_address = 37 if address != 37 else 0
    relocated = bytearray(group)
    struct.pack_into("<I", relocated, READ_ADDRESS, other_address)
    validate(replay(relocated) == expected, f"{description}: relocating the local address changed the point sequence")
    print(f"{description}: compiled LW{address} and comparison LW{other_address} "
          f"sampled signed I16 at the 1 s setting and retained {list(expected)} newest first")
    trigger, clear, points = replay_plot(curve, control)
    print(f"{description}: trigger LB{trigger}, clear LB{clear}, stock projected points {points}")


def main():
    """Run the frozen original and each optional native or Lite output directory."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--parts", type=Path, action="append", default=[],
                        help="directory containing Curve.dat and ControlPara.dat")
    args = parser.parse_args()
    verify(git_blob(NATIVE, "Curve.dat"), git_blob(NATIVE, "ControlPara.dat"), "Archived AMT reference")
    for directory in args.parts:
        verify((directory / "Curve.dat").read_bytes(), (directory / "ControlPara.dat").read_bytes(), directory)


if __name__ == "__main__":
    main()
