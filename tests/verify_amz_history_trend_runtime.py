"""Replay local, one-second V122 history trends in the stock AMZ runtime."""
# 20261130-6 add

import argparse
from pathlib import Path
import struct

from unicorn import UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0

from verify_amz_history_data_runtime import (
    COLLECT_INITIALIZE, COLLECT_MEMORY, COLLECT_TICK, FLASH_STAGING, HISTORY_BUFFER, LOCAL_CAPTURE, PANEL,
)
from verify_native_ascii_default_input import validate
from verify_native_ascii_read_runtime import ARGUMENT_REGISTERS, RECORD_BUFFER
from verify_native_drawing_drafts import git_blob
from verify_native_local_split_input import setup


NATIVE = ('docs/stage4-evidence/history-trend/physical/history-baseline-r1/'
          'compiled/physical-native-reference')
TREND_DRAW, FIND_START_ROW = 0x800764E4, 0x800B1718
PLOT_POINTS, DRAW_TIME_LABEL, DRAW_BITMAP = 0x80048C70, 0x80048138, 0x8004718C
GUI_CALLS = (0x80085D38, 0x8004A5CC, 0x8004A4E8, 0x8004A554, 0x80056064, 0x80070104)
ROW_BYTES = 22
SAMPLE_DATE = b'26/11/29\0\0'


def selected_control(data):
    """Find one type-47 record in an independently compiled control stream."""
    validate(len(data) % 640 == 0, 'unexpected native control stride')
    matches = [data[start:start + 640] for start in range(0, len(data), 640) if data[start] == 47]
    validate(len(matches) == 1, 'expected one history trend control')
    return matches[0]


def parse_parts(collect, control):
    """Check the local periodic profile and the one-line native plot parameters."""
    validate(len(collect) == 1424, 'expected one complete Collect.dat segment')
    address = struct.unpack_from('<I', collect, 0x4C)[0]
    capacity = struct.unpack_from('<I', collect, 0x14)[0]
    validate(collect[:7] == b'\0\0\x01\0\0\0\x01' and collect[0x0C:0x10] == b'\x01\0\x01\0' and
             collect[0x44:0x47] == b'\0W\0' and collect[0x8C:0x90] == b'\0\x04\0\0' and
             address <= 4095 and 1 <= capacity <= 4, 'expected one U16/LW item, periodic sampling and overwrite')
    x, y, width, height, _offset, byte_count = struct.unpack_from('<4HII', control, 4)
    left, top, plot_width, plot_height = struct.unpack_from('<4I', control, 0x114)
    plot = (left - x, top - y, plot_width, plot_height)
    validate((width, height, byte_count) == (241, 161, 2 * 241 * 161) and plot == (36, 13, 186, 122) and
             struct.unpack_from('<7H', control, 0x100) == (1, 1, 0, 0, 16, 0, 4) and
             struct.unpack_from('<I', control, 0x124)[0] == 1 and
             struct.unpack_from('<2d', control, 0x12C) == (0, 1000) and
             struct.unpack_from('<I2d', control, 0x144) == (0, 1000, 0),
             'expected the default one-hour trend with one 0–1000 channel')
    return address, capacity, plot


def observations(collect, data):
    """Capture stock timed samples and draw calls, with RTC, flash and GUI service fixtures."""
    control = selected_control(data)
    address, capacity, plot = parse_parts(collect, control)
    cpu, invoke, stub = setup(PANEL)
    firmware = PANEL.firmware
    obj = firmware.object_base
    rtc_time = (12, 34, 0)
    sample_calls, labels, bitmaps, lines, windows = [], [], [], [], []

    def word(position):
        return struct.unpack('<I', cpu.mem_read(position, 4))[0]

    def write_word(position, value):
        cpu.mem_write(position, struct.pack('<I', value))

    def rtc_service():
        index = cpu.reg_read(UC_ARM_REG_R0)
        validate(4 <= index <= 6, 'expected a stock clock hour, minute or second read')
        return rtc_time[index - 4]

    def capture_gui(machine, entry, _size, _data):
        first, second, third, _ = (machine.reg_read(reg) for reg in ARGUMENT_REGISTERS)
        if entry == PLOT_POINTS:
            validate(second <= 4 and third == 0, 'unexpected native polyline primitive')
            pairs = list(struct.iter_unpack('<2h', machine.mem_read(first, 4 * second))) if second else []
            lines.append(pairs)
        elif entry == DRAW_TIME_LABEL:
            labels.append(bytes(machine.mem_read(first, 12)).split(b'\0', 1)[0].decode('ascii'))
        else:
            bitmaps.append((first, second))
        machine.reg_write(UC_ARM_REG_PC, machine.reg_read(UC_ARM_REG_LR))

    write_word(word(0x80070CA8), COLLECT_MEMORY)
    write_word(word(0x80061FEC), HISTORY_BUFFER)
    write_word(word(0x80070CB8), FLASH_STAGING)
    cpu.mem_write(COLLECT_MEMORY, collect)
    for entry in (0x8002B6A8, 0x80070F84, 0x80080B64):
        stub(entry)
    stub(0x80020F48, 1)  # Supply cold, empty persisted storage.
    invoke(COLLECT_INITIALIZE)
    validate(cpu.mem_read(COLLECT_MEMORY + 1, 1) == b'\x01' and
             word(COLLECT_MEMORY + 0x14) == capacity and word(COLLECT_MEMORY + 0x18) == 0,
             'native initialization did not produce an empty, one-word sample buffer')
    cpu.mem_write(RECORD_BUFFER, control)
    invoke(firmware.loader, 0, 0, RECORD_BUFFER)
    validate(cpu.mem_read(obj + 0x284, 1) == b'\x2F' and cpu.mem_read(obj, 0x21C) == control[:0x21C],
             'native loader did not adopt the type-47 configuration')

    stub(0x8004EC38, obj)
    stub(0x800B0E54, rtc_service)
    for entry in GUI_CALLS:
        stub(entry)
    for entry in (PLOT_POINTS, DRAW_TIME_LABEL, DRAW_BITMAP):
        cpu.hook_add(UC_HOOK_CODE, capture_gui, begin=entry, end=entry)
    cpu.hook_add(UC_HOOK_CODE, lambda *_: sample_calls.append(rtc_time), begin=LOCAL_CAPTURE, end=LOCAL_CAPTURE)
    cpu.hook_add(UC_HOOK_CODE, lambda *_: windows.append(cpu.reg_read(UC_ARM_REG_R0)),
                 begin=FIND_START_ROW, end=FIND_START_ROW)
    rtc = word(0x80061FC0)
    for offset, value in ((0x0C, 12), (0x14, 29), (0x18, 11), (0x1C, 26)):
        write_word(rtc + offset, value)
    cpu.mem_write(word(0x8005C194), b'\x14')  # Permit stock collection ticks.
    target = word(0x80061FF4) + 2 * address
    rows = []

    def render():
        labels.clear()
        bitmaps.clear()
        lines.clear()
        windows.clear()
        cpu.mem_write(obj + 0x289, b'\x01')  # The refresh scheduler marked the graph dirty.
        invoke(TREND_DRAW, 0)
        validate(bitmaps == [(0, 0)] and windows == [3600] and cpu.mem_read(obj + 0x289, 1) == b'\0',
                 'native trend did not use the one-hour plot and first-language backdrop')
        # The native window finder starts at index 1 for this fixture's nearby multi-row timestamps.
        visible = rows[1:]
        anchor, _ = (visible or rows or [((12, 34, 0), 0)])[0]
        absolute_minute = anchor[0] * 60 + anchor[1]
        expected_labels = [f'{(t // 60) % 24:02d}:{t % 60:02d}'
                           for t in range(absolute_minute, absolute_minute + 61, 15)]
        left, top, width, height = plot
        expected_points = [(left + int(((minute - anchor[1]) * 60 + second - anchor[2]) * width / 3600),
                            int(top + height - value * height / 1000)) for (_, minute, second), value in visible]
        validate(labels == expected_labels and lines == [expected_points],
                 f'unexpected stock time labels or plotted coordinates: {labels!r}, {lines!r}')
        return list(labels), list(lines[0])

    cold = render()
    count = 0
    for minute, second, value in ((34, 20, 321), (34, 20, 438), (34, 40, 617),
                                  (35, 0, 900), (35, 20, 100), (35, 40, 230)):
        rtc_time = (12, minute, second)
        write_word(rtc + 4, second)
        write_word(rtc + 8, minute)
        cpu.mem_write(target, struct.pack('<H', value))
        if not rows or rows[-1][0] != rtc_time:
            rows = (rows + [(rtc_time, value)])[-capacity:]
            count += 1
        invoke(COLLECT_TICK)
        expected_bytes = b''.join(SAMPLE_DATE + f'{hour:02d}:{m:02d}:{s:02d}'.encode('ascii') + b'\0\0' +
                                  struct.pack('<H', sample) for (hour, m, s), sample in rows)
        validate(word(COLLECT_MEMORY + 0x18) == len(rows) and len(sample_calls) == count and
                 cpu.mem_read(HISTORY_BUFFER, ROW_BYTES * len(rows)) == expected_bytes,
                 'stock collector did not retain the expected timestamped LW rows')
        final = render()
        validate(cpu.mem_read(target, 2) == struct.pack('<H', value) and
                 cpu.mem_read(HISTORY_BUFFER, len(expected_bytes)) == expected_bytes,
                 'trend rendering changed the sampled register or history rows')
    return address, capacity, cold, final


def verify_profile(collect, control):
    """Exercise unchanged parts and a separate four-row in-memory capacity variation."""
    result = observations(collect, control)
    if result[1] != 4:
        variant = bytearray(collect)
        struct.pack_into('<I', variant, 0x14, 4)
        result_four = observations(bytes(variant), control)
    else:
        result_four = result
    expected_points = [(36, 25), (37, 122), (38, 106)]
    validate(result_four[3][1] == expected_points, 'four rows did not produce the expected three-point polyline')
    return result, result_four


def main():
    """Verify the archived native pair and each supplied native or Lite parts directory."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--parts', type=Path, action='append', default=[], help='compiled directory containing both DAT files')
    args = parser.parse_args()
    native = [git_blob(NATIVE, part) for part in ('Collect.dat', 'ControlPara.dat')]
    result, _ = verify_profile(*native)
    validate(result[0] == 0 and result[1] == 1 and not result[3][1], 'unexpected archived default trend')
    print('Original AMT parts: stock AMZ loaded the trend, sampled LW0 and drew the one-hour time axis')
    for directory in args.parts:
        result, four_rows = verify_profile(*[(directory / part).read_bytes() for part in ('Collect.dat', 'ControlPara.dat')])
        address, capacity = result[:2]
        print(f'{directory}: LW{address}, capacity {capacity}, {len(result[3][1])} points in original configuration; '
              f'four-row test produced {four_rows[3][1]}')


if __name__ == '__main__':
    main()
