"""Replay stock V122 numeric wheel movement and local word writes."""
# 20261130-3 add

import argparse
from pathlib import Path
import struct

from unicorn import UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3

from verify_native_ascii_default_input import KEYBOARDS, validate
from verify_native_ascii_read_runtime import RECORD_BUFFER
from verify_native_drawing_drafts import git_blob
from verify_native_local_split_input import setup


NATIVE = 'docs/stage4-evidence/wheel/physical/wheel-lifecycle-r1/compiled/physical-native-reference'
SAMPLE_TOUCH = 0x8004E5F4
READ_GUI_COORDINATES = 0x8004A348
STEP_WHEEL = 0x80084A4C
ACCUMULATED_MOVEMENT = 0x80158348
TOUCH_STATE = 0x8015834C
WRITE_PATH = (0x8008300C, 0x80082BD8)


def observe(record):
    """Use the original loader, motion sampler, numeric stepper and local word driver."""
    validate(len(record) == 640 and record[0] == 51,
             'expected one type-51 V122 record')
    validate(record[0x100] == 1 and record[0x13C:0x13F] == b'\0W\0',
             'expected the numeric wheel and its local word descriptor')
    wrap, sensitivity = record[0x101:0x103]
    maximum, minimum, _, step = struct.unpack_from('<4d', record, 0x11C)
    lw_index = struct.unpack_from('<I', record, 0x144)[0]
    validate(wrap in (0, 1) and 1 <= sensitivity <= 99 and lw_index <= 4095 and
             all(0 <= number <= 65535 and number.is_integer() for number in (minimum, maximum, step)) and
             step > 0 and maximum - minimum >= 2 * step,
             'record is outside the local integer wheel test profile')
    minimum, maximum, step = int(minimum), int(maximum), int(step)
    center = (minimum + maximum) // 2

    keyboard = KEYBOARDS[0]
    firmware = keyboard.firmware
    cpu, invoke, _stub = setup(keyboard)
    obj = firmware.object_base
    destination = keyboard.word_area + 2 * lw_index
    neighbors = [keyboard.word_area + 2 * word for word in (lw_index - 1, lw_index + 1) if 0 <= word <= 4095]
    actions = []
    touch_x, touch_y = 200, 200

    def inject_coordinates(machine, _address, _size, _data):
        # Stub only delivery of the GUI coordinates. The stock code sums and consumes the deltas.
        pointer = machine.reg_read(UC_ARM_REG_R0)
        machine.mem_write(pointer, struct.pack('<2IB', touch_x, touch_y, 1))
        machine.reg_write(UC_ARM_REG_PC, machine.reg_read(UC_ARM_REG_LR))

    def capture_action(machine, entry, _size, _data):
        if entry == WRITE_PATH[0]:
            validate(machine.reg_read(UC_ARM_REG_R0) == 0 and machine.reg_read(UC_ARM_REG_R1) == 0 and
                     machine.reg_read(UC_ARM_REG_R2) == obj + 0x13C, 'stepper used the wrong write descriptor')
        else:
            validate(machine.reg_read(UC_ARM_REG_R1) == ord('W') and machine.reg_read(UC_ARM_REG_R2) == lw_index and
                     machine.reg_read(UC_ARM_REG_R3) == 1, 'stepper wrote outside the addressed U16 word')
        actions.append(entry)

    def value():
        return struct.unpack('<H', cpu.mem_read(destination, 2))[0]

    def seed_value(number):
        cpu.mem_write(destination, struct.pack('<H', number))
        invoke(firmware.local_poll)
        validate(struct.unpack('<d', cpu.mem_read(obj + 0x148, 8))[0] == number,
                 'stock polling did not read the configured local word')

    def check_step(expected, writes, consumes, refresh=False):
        # Test refresh separately so the motion threshold is measured without an old redraw flag.
        cpu.mem_write(obj + 0x289, bytes((int(refresh),)))
        actions.clear()
        before = bytes(cpu.mem_read(ACCUMULATED_MOVEMENT, 4))
        invoke(STEP_WHEEL, 0)
        validate(value() == expected and tuple(actions) == (WRITE_PATH if writes else ()),
                 f'wheel did not produce the expected {"write" if writes else "no-write"} at {expected}')
        validate(bytes(cpu.mem_read(ACCUMULATED_MOVEMENT, 4)) == (bytes(4) if consumes else before),
                 'wheel did not consume the displacement as expected')

    cpu.mem_write(RECORD_BUFFER, record)
    invoke(firmware.loader, 0, 0, RECORD_BUFFER)
    validate(cpu.mem_read(obj + 0x284, 1) == b'\x33' and
             struct.unpack('<I', cpu.mem_read(obj + 0x5A0, 4))[0] == obj + 0x13C,
             'stock loader did not register the wheel word descriptor')
    cpu.mem_write(firmware.current_page + 0x1E, b'\1')
    for index, neighbor in enumerate(neighbors):
        cpu.mem_write(neighbor, struct.pack('<H', 0xA55A + index))
    for entry in WRITE_PATH:
        cpu.hook_add(UC_HOOK_CODE, capture_action, begin=entry, end=entry)
    cpu.hook_add(UC_HOOK_CODE, inject_coordinates, begin=READ_GUI_COORDINATES, end=READ_GUI_COORDINATES)

    seed_value(center)
    cpu.mem_write(TOUCH_STATE, b'\2')
    for displacement, expected_delta, expected, writes in (
        (0, 0, center, False),
        (-(sensitivity - 1), -(sensitivity - 1), center, False),
        (-sensitivity, -sensitivity, center, False),
        (-(sensitivity + 1), -(sensitivity + 1), center + step, True),
        (0, sensitivity + 1, center, True),
    ):
        touch_y = 200 + displacement
        invoke(SAMPLE_TOUCH)
        validate(struct.unpack('<2h', cpu.mem_read(ACCUMULATED_MOVEMENT, 4)) == (0, expected_delta),
                 'stock GUI sampler did not accumulate the expected Y displacement')
        check_step(expected, writes, writes)

    for initial, delta, expected, writes, consumes, refresh in (
        (center, sensitivity, center, False, False, False),
        (center, -300, center + step, True, True, False),
        (maximum - 1, -(sensitivity + 1), maximum, True, True, False),
        (minimum + 1, sensitivity + 1, minimum, True, True, False),
        (maximum, -(sensitivity + 1), minimum if wrap else maximum, bool(wrap), True, False),
        (minimum, sensitivity + 1, maximum if wrap else minimum, bool(wrap), True, False),
        (center, 0, center, True, False, True),
    ):
        seed_value(initial)
        cpu.mem_write(ACCUMULATED_MOVEMENT, struct.pack('<2h', 7, delta))
        check_step(expected, writes, consumes, refresh)

    for index, neighbor in enumerate(neighbors):
        validate(struct.unpack('<H', cpu.mem_read(neighbor, 2))[0] == 0xA55A + index,
                 'U16 wheel change overwrote a neighboring word')
    return lw_index, sensitivity, minimum, maximum, step, wrap


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--record', type=Path, action='append', default=[], help='additional compiled ControlPara.dat')
    args = parser.parse_args()
    original = observe(git_blob(NATIVE, 'ControlPara.dat'))
    validate(original == (0, 20, 0, 100, 1, 0), 'unexpected frozen wheel profile')
    print('original: LW0 50 -> 51 -> 50, sensitivity 20, end limits and real single-word writes verified')
    for path in args.record:
        address, sensitivity, minimum, maximum, step, wrap = observe(path.read_bytes())
        print(f'{path}: LW{address}, sensitivity={sensitivity}, range={minimum}..{maximum}, step={step}, wrap={wrap}')


if __name__ == '__main__':
    main()
