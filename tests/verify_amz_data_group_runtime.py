"""Replay the stock AMZ type-14 trigger, read and drawing paths with a local I16 record."""
# 20261129-31 add

import argparse
from pathlib import Path
import struct

from unicorn import UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC

from verify_native_ascii_default_input import KEYBOARDS, validate
from verify_native_ascii_read_runtime import ARGUMENT_REGISTERS, RECORD_BUFFER
from verify_native_drawing_drafts import git_blob
from verify_native_local_split_input import setup


NATIVE = ('docs/stage4-evidence/data-group/physical/data-group-lifecycle-r1/'
          'compiled/physical-native-reference')
POINT_COUNT = 100
FIRST_VALUES = (-10, 250, 500, 1000, 1740) * 20
SECOND_VALUES = (875, *FIRST_VALUES[1:])


def observe(record):
    """Run loading, two trigger edges and rendering while observing the native graph calls."""
    validate(len(record) == 640 and record[:4] == b'\x0e\0\0\0', 'expected a 640-byte type-14 record')
    x, y, width, height, offset, size = struct.unpack_from('<4HII', record, 4)
    validate((width, height, offset, size) == (241, 161, 0, 77602), 'invalid single-frame geometry')
    validate(struct.unpack_from('<4I', record, 0x100) == (x + 36, y + 13, 186, 122), 'invalid plot geometry')
    validate(record[0x110] == 0 and struct.unpack_from('<I', record, 0x118)[0] == POINT_COUNT and
             struct.unpack_from('<I4x2d', record, 0x124) == (0, 0, 1000) and
             struct.unpack_from('<H', record, 0x1f8)[0] == 0, 'expected constant 100-point I16 range')
    validate(record[0x168:0x16a] == b'\0W' and record[0x18c:0x18e] == b'\0B', 'expected local LW and LB')
    read = struct.unpack_from('<I', record, 0x170)[0]
    trigger = struct.unpack_from('<I', record, 0x194)[0]
    color = struct.unpack_from('<I', record, 0x1fc)[0]
    style = record[0x200] - 1
    validate(read <= 3996 and trigger <= 4095 and 0 <= style <= 4, 'local register or style outside verified bounds')

    panel = KEYBOARDS[0]
    cpu, invoke, stub = setup(panel)
    obj = panel.firmware.object_base

    def word(address):
        return struct.unpack('<I', cpu.mem_read(address, 4))[0]

    def capture(address, sink):
        def hook(machine, _address, _size, _data):
            sink(tuple(machine.reg_read(register) for register in ARGUMENT_REGISTERS))
            machine.reg_write(UC_ARM_REG_PC, machine.reg_read(UC_ARM_REG_LR))

        cpu.hook_add(UC_HOOK_CODE, hook, begin=address, end=address)

    cpu.mem_write(RECORD_BUFFER, record)
    invoke(panel.firmware.loader, 0, 0, RECORD_BUFFER)
    validate(cpu.mem_read(obj, 0x214) == record[:0x214] and cpu.mem_read(obj + 0x284, 1) == b'\x0e',
             'AMZ loader did not install the type-14 record')
    stub(0x8004c7a8, 0)  # The device's current data-group index is zero in this one-control test.
    stub(0x8004ec38, obj)
    for entry in (0x80085d38, 0x80070104):
        stub(entry)

    plots, backgrounds, colors, styles = [], [], [], []

    def capture_plot(arguments):
        points, count, fill, _ = arguments
        validate((count, fill) == (POINT_COUNT, 0), 'unexpected open-polyline parameters')
        plots.append(tuple(struct.iter_unpack('<2h', cpu.mem_read(points, count * 4))))

    capture(0x80048c70, capture_plot)
    capture(0x8004718c, backgrounds.append)
    capture(0x8004a4e8, colors.append)
    capture(0x8004a554, styles.append)

    # Follow the stock routine's pointers to the local word cache, LB bank, pending flag and sample buffer.
    local_words = word(word(word(0x800520a0)))
    local_bit = word(0x8007ef38) + trigger
    pending = word(0x80052094)
    samples = word(0x800520a4)
    cpu.mem_write(local_words + 2 * read, struct.pack('<100h', *FIRST_VALUES))
    invoke(0x80037568, 0)
    validate(cpu.mem_read(obj + 0x144, 2) == struct.pack('<H', POINT_COUNT), 'point count did not initialize')

    previous = None
    for step, bit in enumerate((0, 1, 1, 0, 1)):
        if step == 2:
            cpu.mem_write(local_words + 2 * read, struct.pack('<h', SECOND_VALUES[0]))
        cpu.mem_write(local_bit, bytes((bit,)))
        invoke(0x8007ee68)
        edge = step in (1, 4)
        validate(cpu.mem_read(pending, 1) == bytes((edge,)), f'wrong trigger state at step {step}')
        invoke(0x80051e90)
        validate(cpu.mem_read(pending, 1) == b'\0', 'sample job was not consumed')
        if edge:
            expected = SECOND_VALUES if step == 4 else FIRST_VALUES
            validate(struct.unpack('<100f', cpu.mem_read(samples, 400)) == expected,
                     f'wrong I16 samples at step {step}')
        elif previous is not None:
            validate(cpu.mem_read(samples, 400) == previous, 'sample buffer changed without a trigger')
        invoke(0x800750d8, 0)
        # Drawing can clip values in-place. Compare the post-draw state while the trigger is held.
        previous = bytes(cpu.mem_read(samples, 400))

    validate(len(plots) == 2 and len(backgrounds) == 2,
             'graph should redraw exactly once for each 0-to-1 edge')
    validate([row[0] for row in colors] == [color, color] and [row[0] for row in styles] == [style, style],
             'polyline color or pen style differs from the record')
    validate(plots[0][0] == (36, 134) and plots[0][3:5] == ((41, 13), (43, 13)) and
             plots[1][0][1] < plots[0][0][1] and plots[1][1:] == plots[0][1:],
             'signed samples, range clipping or the next trigger produced unexpected points')
    return plots


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--record', type=Path, action='append', default=[],
                        help='also replay a Lite-generated ControlPara.dat and compare all plotted points')
    args = parser.parse_args()
    reference = observe(git_blob(NATIVE, 'ControlPara.dat'))
    print('original: two trigger edges each drew 100 points; hold did not resample')
    for path in args.record:
        validate(observe(path.read_bytes()) == reference, f'{path}: plotted points differ from the original')
        print(f'{path}: both 100-point polylines match the original')


if __name__ == '__main__':
    main()
