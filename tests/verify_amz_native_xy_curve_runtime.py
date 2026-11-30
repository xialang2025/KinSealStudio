"""Verify normal local X-Y curve sampling in the stock AMZ ARM runtime."""
# 20261201-1 add

import argparse
from dataclasses import dataclass
import json
from pathlib import Path
import struct

from unicorn import UC_HOOK_CODE, UC_HOOK_MEM_READ
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2

from verify_native_ascii_default_input import KEYBOARDS, validate
from verify_native_ascii_read_runtime import RECORD_BUFFER, digest
from verify_native_drawing_drafts import git_blob
from verify_native_local_split_input import setup


NATIVE = ('docs/stage4-evidence/xy-curve/physical/xy-baseline-r1/'
          'compiled/physical-native-reference')
CURVE_BOOT, CURVE_POLL, DRAW = 0x800716F4, 0x8007F904, 0x80079BEC
FLASH_READ, CURVE_BLOCK, FLASH_BUFFER = 0x8002B6A8, 0x3B2, 0x808C0000
CURVE_ROW, PAIR_BUFFER, BIT_BASE = 0x8026F6C0, 0x8026F8C8, 0x80308128
DIGITIZED_X, DIGITIZED_Y = 0x80348590, 0x80348690
POLYLINE = 0x80048C70
GRAPHICS = (0x80085D38, 0x8004718C, 0x8004A4E8, 0x8004A554, 0x80070104)


@dataclass(frozen=True)
class Profile:
    """Keep the file operands used by the isolated I16 chart and its capture loop."""

    read: int
    trigger: int
    clear: int
    period: int
    limit: int


def decode(control, curve):
    """Accept the original fixed-size view with only one local I16 pair."""
    validate(len(control) == 640 and control[0] == 40 and len(curve) == 501 and curve[0] == 1,
             'expected one native type-40 control and one curve descriptor')
    validate(curve[2:4] == b'\0\x01' and curve[7] == 40 and curve[0x11:0x14] == b'\0W\0' and
             control[0x148:0x14B] == control[0x16C:0x16F] == b'\0B\0',
             'expected station-zero I16 LW and LB operands')
    x, y, width, height, offset, frame_bytes = struct.unpack_from('<4HII', control, 4)
    plot = struct.unpack_from('<4I', control, 0x100)
    period, limit, channels = struct.unpack_from('<3I', control, 0x110)
    validate((width, height, offset, frame_bytes) == (241, 161, 0, 77602) and
             plot == (x + 36, y + 13, 186, 122) and channels == 1 and
             struct.unpack_from('<4d', control, 0x120) == (0, 1000, 0, 1000),
             'expected the original single-channel 0–1000 chart layout')
    read, = struct.unpack_from('<I', curve, 0x19)
    trigger, = struct.unpack_from('<I', control, 0x150)
    clear, = struct.unpack_from('<I', control, 0x174)
    validate(read <= 4094 and trigger <= 4095 and clear <= 4095 and 1 <= period <= 255 and 2 <= limit <= 100,
             'expected in-range LB/LW addresses, sampling period and point count')
    return Profile(read, trigger, clear, period, limit)


def separate_operands(control, curve):
    """Construct a normal chart fixture with independent trigger and clear bits."""
    record, table = bytearray(control), bytearray(curve)
    struct.pack_into('<I', table, 0x19, 37)
    struct.pack_into('<I', record, 0x150, 37)
    struct.pack_into('<I', record, 0x174, 38)
    return bytes(record), bytes(table)


def exercise(control, curve):
    """Drive original loading, local reads, sampling, projection and clear behavior."""
    profile = decode(control, curve)
    keyboard = KEYBOARDS[0]
    firmware = keyboard.firmware
    cpu, invoke, stub = setup(keyboard)
    obj = firmware.object_base
    cpu.mem_map(FLASH_BUFFER, 0x40000)
    word_start = keyboard.word_area + 2 * profile.read
    period_ticks = profile.period * 10
    same_bit = profile.trigger == profile.clear
    plots, reads, flash = [], [], []

    def return_zero(machine):
        machine.reg_write(UC_ARM_REG_R0, 0)
        machine.reg_write(UC_ARM_REG_PC, machine.reg_read(UC_ARM_REG_LR))

    def from_flash(machine, _entry, _size, _context):
        block, target, size = [machine.reg_read(reg) for reg in (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2)]
        validate((block, target, size) == (CURVE_BLOCK, FLASH_BUFFER, 0x40000),
                 'the native curve loader did not request its ordinary flash block')
        machine.mem_write(target, curve.ljust(size, b'\xff'))
        flash.append(block)
        return_zero(machine)

    def trace_words(_machine, _access, address, size, _value, _context):
        reads.append((address, size))

    def draw_polyline(machine, _entry, _size, _context):
        pointer, count = [machine.reg_read(reg) for reg in (UC_ARM_REG_R0, UC_ARM_REG_R1)]
        validate(count <= profile.limit, 'the native curve renderer exceeded its configured limit')
        plots.append(list(struct.iter_unpack('<2h', machine.mem_read(pointer, 4 * count))) if count else [])
        return_zero(machine)

    def read_pair(x, y):
        """Observe the default local poll consuming exactly two adjacent signed words."""
        cpu.mem_write(word_start, struct.pack('<2h', x, y))
        # The original scheduler sets the row's pending byte before stock local polling.
        cpu.mem_write(CURVE_ROW, b'\x01')
        reads.clear()
        invoke(CURVE_POLL)
        validate(reads == [(word_start, 2), (word_start + 2, 2)] and
                 cpu.mem_read(CURVE_ROW, 1) == b'\0',
                 'stock polling read the wrong registers or failed to clear the pending byte')
        observed = [struct.unpack('<f', cpu.mem_read(address, 4))[0]
                    for address in (DIGITIZED_X, DIGITIZED_Y)]
        validate(observed == [x, y], 'stock polling changed the signed X/Y values or their order')

    def step(trigger, clear, ticks):
        """Run the native chart at a particular pair of simulated local input levels."""
        validate(not same_bit or trigger == clear, 'shared LB cannot receive independent levels')
        cpu.mem_write(BIT_BASE + profile.trigger, bytes((trigger,)))
        cpu.mem_write(BIT_BASE + profile.clear, bytes((clear,)))
        invoke(firmware.local_poll)
        states = tuple(struct.unpack('<d', cpu.mem_read(obj + offset, 8))[0] for offset in (0x154, 0x178))
        validate(states == (trigger, clear), 'stock polling resolved the wrong trigger or clear bit')
        for _ in range(ticks):
            invoke(DRAW, 0)
        return cpu.mem_read(PAIR_BUFFER, 1)[0]

    cpu.hook_add(UC_HOOK_CODE, from_flash, begin=FLASH_READ, end=FLASH_READ)
    cpu.hook_add(UC_HOOK_CODE, draw_polyline, begin=POLYLINE, end=POLYLINE)
    cpu.hook_add(UC_HOOK_MEM_READ, trace_words, begin=keyboard.word_area, end=keyboard.word_area + 8191)
    for address in GRAPHICS:
        stub(address)
    cpu.mem_write(RECORD_BUFFER, control)
    stub(0x8004EC38, RECORD_BUFFER)
    invoke(CURVE_BOOT)
    validate(flash == [CURVE_BLOCK] and bytes(cpu.mem_read(CURVE_ROW, 52)) == curve[1:53],
             'stock boot did not load the exact 52-byte curve row')
    invoke(firmware.loader, 0, 0, RECORD_BUFFER)
    validate(bytes(cpu.mem_read(obj, 0x250)) == control[:0x250] and bytes(cpu.mem_read(obj + 0x284, 1)) == b'\x28',
             'stock page loader did not initialize type 40')
    cpu.mem_write(firmware.current_page + 0x1E, b'\x01')
    cpu.mem_write(0x801582F0, b'\x0a')

    read_pair(321, -25)
    validate(step(0, 0, period_ticks + 1) == 0 and not plots,
             'inactive trigger unexpectedly produced a point')
    read_pair(375, 125)
    validate(step(1, int(same_bit), period_ticks - 1) == 0,
             'the first sample fired ahead of its programmed period')
    validate(step(1, int(same_bit), 1) == 1 and plots[-1] == [(105, 118)],
             'the first full-period X/Y point did not project correctly')
    read_pair(500, 875)
    validate(step(1, int(same_bit), period_ticks) == 2 and plots[-1] == [(128, 28), (105, 118)],
             'the next sample under a sustained trigger failed to advance both coordinates')
    validate(step(1, int(same_bit), period_ticks) == 2, 'unchanged X/Y caused a duplicate point')
    points = plots[-1]
    validate(step(0, 0, 1) == 2, 'dropping the trigger alone cleared the chart')
    validate(step(int(same_bit), 1, 1) == 0 and
             bytes(cpu.mem_read(PAIR_BUFFER + 8, 8)) == bytes(8) and
             bytes(cpu.mem_read(PAIR_BUFFER + 0x408, 8)) == bytes(8),
             'the clear rising edge failed to erase both point columns')
    return dict(readWords=[profile.read, profile.read + 1], triggerBit=profile.trigger, clearBit=profile.clear,
                periodTicks=period_ticks, points=points, signedInput=[321, -25], cleared=True,
                curveSha256=digest(curve), controlSha256=digest(control))


def main():
    """Test frozen native data and optionally original AMZ or separately compiled Lite parts."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--parts', action='append', type=Path, default=[], help='directory containing Curve.dat and ControlPara.dat')
    parser.add_argument('--receipt', type=Path)
    args = parser.parse_args()
    original = tuple(git_blob(NATIVE, name) for name in ('ControlPara.dat', 'Curve.dat'))
    results = {'frozenOriginal': exercise(*original), 'independentAddressFixture': exercise(*separate_operands(*original))}
    for directory in args.parts:
        parts = tuple((directory / name).read_bytes() for name in ('ControlPara.dat', 'Curve.dat'))
        results[str(directory.resolve())] = exercise(*parts)
    if args.receipt:
        with args.receipt.open('x', encoding='utf-8', newline='\n') as output:
            json.dump(dict(deviceAccessed=False, cases=results), output, indent=2)
            output.write('\n')
    for name, result in results.items():
        print(f'{name}: LW{result["readWords"][0]}/{result["readWords"][1]} sampled by stock ARM; '
              f'points {result["points"]} and rising-edge clear verified')


if __name__ == '__main__':
    main()
