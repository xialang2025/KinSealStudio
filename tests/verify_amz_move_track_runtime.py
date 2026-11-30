"""Replay stock V122 move-track loading, drawing, hit testing and local writes."""
# 20261130-4 add

import argparse
from pathlib import Path
import struct

from unicorn import UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3

from verify_native_ascii_default_input import KEYBOARDS, validate
from verify_native_ascii_read_runtime import ARGUMENT_REGISTERS, RECORD_BUFFER
from verify_native_drawing_drafts import git_blob
from verify_native_local_split_input import setup


NATIVE = 'docs/stage4-evidence/move-track/physical/move-track-lifecycle-r1/compiled/physical-native-reference'
NATIVE_VARIANT = 'docs/stage4-evidence/move-track/native/compiled/track-variant-r4'
DRAW = 0x800777E4
HIT_TEST = 0x8005863C
STEP_TRACK = 0x8008B444
READ_GUI_COORDINATES = 0x8004A348
DRAW_GRAPHICS = (0x80085D38, 0x800913EC, 0x80047CCC, 0x8004A5CC, 0x8004A4E8, 0x80048744,
                 0x80048B70, 0x80070104)
BITMAP_BLIT, MOVE_WIDGET = 0x80048658, 0x80092850
WRITE_PATH = (0x8008300C, 0x80082BD8, 0x800661AC)


def observe(record):
    """Use the original stock runtime and supply only external GUI operations and coordinates."""
    validate(len(record) == 640 and record[0] == 50, 'expected a complete type-50 V122 record')
    validate(record[0x114:0x117] == b'\0W\0' and record[0x16] == 0,
             'expected a local word address and disabled notifications')
    x, y, width, height, _offset, raw_bytes = struct.unpack_from('<4HII', record, 4)
    distance, direction, limit_mode = struct.unpack_from('<IHH', record, 0x100)
    minimum, maximum = struct.unpack_from('<2I', record, 0x10C)
    address = struct.unpack_from('<I', record, 0x11C)[0]
    validate(0 < width <= 800 and 0 < height <= 480 and x + width <= 800 and y + height <= 480 and
             raw_bytes == width * height * 2 and 0 < distance <= 900 and direction in range(4) and
             limit_mode == 0 and 0 <= minimum < maximum <= 65535 and address <= 4095,
             'record is outside the local constant-limit landscape test profile')
    center_x, center_y = x + width // 2, y + height // 2
    axis_x, axis_y = ((0, -1), (0, 1), (-1, 0), (1, 0))[direction]
    available = (center_y, 480 - center_y - height // 2, center_x, 800 - center_x - width // 2)[direction]
    travel = min(distance, available)
    validate(travel > 1, 'this fixture needs distinct track endpoints and a midpoint')

    keyboard = KEYBOARDS[0]
    firmware = keyboard.firmware
    cpu, invoke, stub = setup(keyboard)
    obj = firmware.object_base
    destination = keyboard.word_area + 2 * address
    neighbors = [keyboard.word_area + 2 * word for word in (address - 1, address + 1) if 0 <= word <= 4095]
    actions, graphics = [], []
    touch_x, touch_y = center_x, center_y

    def intercept_coordinates(machine, _address, _size, _data):
        pointer = machine.reg_read(UC_ARM_REG_R0)
        machine.mem_write(pointer, struct.pack('<2iB', touch_x, touch_y, 1))
        machine.reg_write(UC_ARM_REG_PC, machine.reg_read(UC_ARM_REG_LR))

    def capture_graphics(machine, address_entry, _size, _data):
        graphics.append((address_entry, tuple(machine.reg_read(reg) for reg in ARGUMENT_REGISTERS)))
        machine.reg_write(UC_ARM_REG_PC, machine.reg_read(UC_ARM_REG_LR))

    def capture_write(machine, address_entry, _size, _data):
        if address_entry == WRITE_PATH[0]:
            validate(machine.reg_read(UC_ARM_REG_R0) == 0 and machine.reg_read(UC_ARM_REG_R1) == 0 and
                     machine.reg_read(UC_ARM_REG_R2) == obj + 0x114, 'track used the wrong write descriptor')
        elif address_entry == WRITE_PATH[1]:
            validate(machine.reg_read(UC_ARM_REG_R1) == ord('W') and machine.reg_read(UC_ARM_REG_R2) == address and
                     machine.reg_read(UC_ARM_REG_R3) == 1, 'track wrote outside the addressed U16 word')
        actions.append(address_entry)

    def set_touch(displacement):
        nonlocal touch_x, touch_y
        touch_x = center_x + axis_x * displacement
        touch_y = center_y + axis_y * displacement

    def readback():
        return struct.unpack('<d', cpu.mem_read(obj + 0x120, 8))[0]

    cpu.mem_write(RECORD_BUFFER, record)
    invoke(firmware.loader, 0, 0, RECORD_BUFFER)
    validate(cpu.mem_read(obj + 0x284, 1) == b'\x32' and
             struct.unpack('<I', cpu.mem_read(obj + 0x5A0, 4))[0] == obj + 0x114,
             'native loader did not register the active track descriptor')
    cpu.mem_write(firmware.current_page + 0x1E, b'\1')
    for index, neighbor in enumerate(neighbors):
        cpu.mem_write(neighbor, struct.pack('<H', 0xA55A + index))
    for address_entry in DRAW_GRAPHICS:
        stub(address_entry)
    for address_entry in (BITMAP_BLIT, MOVE_WIDGET):
        cpu.hook_add(UC_HOOK_CODE, capture_graphics, begin=address_entry, end=address_entry)
    for address_entry in WRITE_PATH:
        cpu.hook_add(UC_HOOK_CODE, capture_write, begin=address_entry, end=address_entry)
    cpu.hook_add(UC_HOOK_CODE, intercept_coordinates, begin=READ_GUI_COORDINATES, end=READ_GUI_COORDINATES)

    displayed = []
    values = sorted({max(0, minimum - 1), minimum, (minimum + maximum) // 2, maximum, min(65535, maximum + 1)})
    for value in values:
        cpu.mem_write(destination, struct.pack('<H', value))
        invoke(firmware.local_poll)
        validate(readback() == value, 'stock polling did not read the configured local word')
        graphics.clear()
        invoke(DRAW, 0)
        displacement = (min(max(value, minimum), maximum) - minimum) * travel // (maximum - minimum)
        # Upward and leftward routes may move the image origin beyond the view edge.
        position_x, position_y = x + axis_x * displacement, y + axis_y * displacement
        expected_position = (position_x & 0xFFFFFFFF, position_y & 0xFFFFFFFF)
        validate([entry for entry, _ in graphics] == [BITMAP_BLIT, MOVE_WIDGET] and
                 graphics[0][1] == (0, 0, width, height) and graphics[1][1][1:3] == expected_position,
                 f'native draw moved to the wrong viewport for {value}')
        validate(struct.unpack('<H', cpu.mem_read(destination, 2))[0] == value and not actions,
                 'drawing a read-backed value modified the register')
        displayed.append((value, (position_x, position_y)))

    cpu.mem_write(obj + 0x285, b'\1')
    for displacement, expected in ((-11, 0), (-10, 1), (travel // 2, 1), (travel + 10, 1), (travel + 11, 0)):
        set_touch(displacement)
        invoke(HIT_TEST, 0)
        validate(cpu.reg_read(UC_ARM_REG_R0) == expected and not actions,
                 'native hit test did not match the track with its ten-pixel tolerance')

    selected = []
    for displacement in (-10, travel // 2, travel // 2, travel + 10):
        set_touch(displacement)
        actions.clear()
        cpu.mem_write(obj + 0x289, b'\0')
        invoke(STEP_TRACK, 0)
        expected = minimum + min(max(displacement, 0), travel) * (maximum - minimum) // travel
        validate(struct.unpack('<H', cpu.mem_read(destination, 2))[0] == expected and readback() == expected and
                 tuple(actions) == WRITE_PATH and cpu.mem_read(obj + 0x289, 1) == b'\1',
                 'native coordinate conversion did not write the clamped value and request refresh')
        selected.append(expected)

    for index, neighbor in enumerate(neighbors):
        validate(struct.unpack('<H', cpu.mem_read(neighbor, 2))[0] == 0xA55A + index,
                 'track overwrote a neighboring word')
    return address, direction, travel, displayed, selected


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--record', type=Path, action='append', default=[], help='additional compiled ControlPara.dat')
    args = parser.parse_args()
    default = observe(git_blob(NATIVE, 'ControlPara.dat'))
    variant = observe(git_blob(NATIVE_VARIANT, 'ControlPara.dat'))
    validate(default[:3] == (0, 3, 100) and default[4] == [0, 50, 50, 100], 'unexpected frozen track profile')
    validate(variant[1:3] == (0, 170) and variant[4] == [7, 47, 47, 88], 'unexpected long upward track profile')
    print('original: right 100 and up 900 (effective 170) draw, clamp, hit-test and real LW writes verified')
    for path in args.record:
        address, direction, travel, displayed, selected = observe(path.read_bytes())
        print(f'{path}: LW{address}, direction={direction}, effective distance={travel}, '
              f'{len(displayed)} draw cases, selected={selected}')


if __name__ == '__main__':
    main()
