"""Replay a V122 dropdown's native population, select dispatch and local LW write."""
# 20261130-2 add

import argparse
from pathlib import Path
import struct

from unicorn import UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_R1

from verify_native_ascii_default_input import KEYBOARDS, validate
from verify_native_ascii_read_runtime import RECORD_BUFFER
from verify_native_drawing_drafts import git_blob
from verify_native_local_split_input import setup


NATIVE = 'docs/stage4-evidence/dropdown/physical/dropdown-lifecycle-r1/compiled/physical-native-reference'
CREATE = 0x8003FA68
APPEND = 0x80035C00
TOUCH = 0x800948CC
DISPLAY_MATCH = 0x80075B2C
TOUCH_STATE = 0x8015840C
PENDING_SELECTION = 0x801584A4
GUI_LOCK_DEPTH = 0x80158B50
GUI_COMPONENT = 0x804B3000
GUI_HANDLE = 7
WRITE_PATH = (0x8008300C, 0x80082BD8, 0x800661AC, 0x8007A86C)
GUI_SERVICES = (0x80090D84, 0x800366B0, 0x8003649C, 0x80036620, 0x80036654, 0x800363F4,
                0x80036450, 0x80036560, 0x800363A0, 0x80036524, 0x800495E0, 0x8004AF04,
                0x8009270C, 0x80092978, 0x80091E38, 0x80036034, 0x8002F2D4)


def observe(record):
    """Use stock list assembly, selection dispatch and local I/O with synthetic GUI state."""
    validate(len(record) == 640 and record[0] == 39,
             'expected one type-39 V122 record')
    validate(record[0x100] == 0 and record[0x104:0x107] == b'\0W\0',
             'the regression covers the local U16 address path')
    validate(record[1] == 0 and record[0x16] == 0,
             'the regression expects no enabled macro or notification')
    address = struct.unpack_from('<I', record, 0x10C)[0]
    count = struct.unpack_from('<I', record, 0x128)[0]
    validate(address <= 4095 and 2 <= count <= 15, 'unsupported local address or option count')
    values = struct.unpack_from(f'<{count}f', record, 0x13C)
    validate(all(0 <= value <= 65535 and value.is_integer() for value in values),
             'row data is outside the U16 test profile')
    labels = []
    for row in range(count):
        start = 0x17C + 16 * row
        field = record[start:start + 16]
        validate(b'\0' in field, f'row {row} is missing the native string terminator')
        labels.append(field.split(b'\0', 1)[0])

    keyboard = KEYBOARDS[0]
    firmware = keyboard.firmware
    cpu, invoke, stub = setup(keyboard)
    obj = firmware.object_base
    destination = keyboard.word_area + 2 * address
    neighbors = [keyboard.word_area + 2 * word for word in (address - 1, address + 1) if 0 <= word <= 4095]
    appended, actions = [], []

    def capture_row(machine, _address, _size, _data):
        validate(machine.reg_read(UC_ARM_REG_R0) == GUI_HANDLE, 'invalid native component ID')
        pointer = machine.reg_read(UC_ARM_REG_R1)
        appended.append(bytes(machine.mem_read(pointer, 16)).split(b'\0', 1)[0])
        machine.reg_write(UC_ARM_REG_PC, machine.reg_read(UC_ARM_REG_LR))

    def capture_action(_machine, address, _size, _data):
        actions.append(address)

    def event(state, row):
        cpu.mem_write(GUI_COMPONENT + 0x28, struct.pack('<H', row))
        cpu.mem_write(TOUCH_STATE, struct.pack('<I', state))
        invoke(TOUCH, 0)

    def current_word():
        return struct.unpack('<H', cpu.mem_read(destination, 2))[0]

    def check_display(value, expected_row):
        invoke(firmware.local_poll)
        validate(struct.unpack('<d', cpu.mem_read(obj + 0x110, 8))[0] == value,
                 'stock local polling did not read back the value')
        cpu.mem_write(GUI_COMPONENT + 0x28, struct.pack('<H', (expected_row + 1) % count))
        # The menu widget lock is synthetic. Keep this call above its UI unlock branch.
        cpu.mem_write(GUI_LOCK_DEPTH, struct.pack('<I', 2))
        invoke(DISPLAY_MATCH, 0)
        validate(struct.unpack('<H', cpu.mem_read(GUI_COMPONENT + 0x28, 2))[0] == expected_row,
                 'the monitor did not display the matching or fallback row')

    # The parser consumes a 640-byte stride; the type-39 loader copies four guard bytes beyond it.
    cpu.mem_write(RECORD_BUFFER, record + bytes(4))
    invoke(firmware.loader, 0, 0, RECORD_BUFFER)
    validate(cpu.mem_read(obj + 0x284, 1) == b'\x27' and
             struct.unpack('<I', cpu.mem_read(obj + 0x58C, 4))[0] == obj + 0x104,
             'stock loader did not register the local dropdown descriptor')
    for service in GUI_SERVICES:
        stub(service)
    # The original getter still reads the selected row from the component. Only UI services are emulated.
    stub(0x80036074, GUI_HANDLE)
    stub(0x80046EF8, GUI_COMPONENT)
    cpu.hook_add(UC_HOOK_CODE, capture_row, begin=APPEND, end=APPEND)
    for address_entry in WRITE_PATH:
        cpu.hook_add(UC_HOOK_CODE, capture_action, begin=address_entry, end=address_entry)

    invoke(CREATE, 0, 0)
    validate(appended == labels and not actions, 'native list assembly changed labels or wrote a register')
    cpu.mem_write(GUI_COMPONENT + 0x2e, struct.pack('<H', count))
    cpu.mem_write(firmware.current_page + 0x1E, b'\1')
    cpu.mem_write(obj + 0x286, b'\1')
    for index, neighbor in enumerate(neighbors):
        cpu.mem_write(neighbor, struct.pack('<H', 0xA55A + index))

    selections = []
    for row in (count - 1, 0):
        expected = int(values[row])
        initial = expected ^ 0x8000
        cpu.mem_write(destination, struct.pack('<H', initial))
        actions.clear()
        # A closed/cancelled UI supplies no pending selection. This does not simulate gesture recognition.
        cpu.mem_write(PENDING_SELECTION, b'\0')
        event(0, row)
        event(1, row)
        validate(current_word() == initial and not actions, 'the unarmed dropdown wrote a register')
        event(2, row)
        validate(cpu.mem_read(PENDING_SELECTION, 1) == b'\1' and current_word() == initial and not actions,
                 'opening did not arm the selection or executed a premature write')
        event(1, row)
        validate(cpu.mem_read(PENDING_SELECTION, 1) == b'\0' and current_word() == expected and
                 tuple(actions) == WRITE_PATH, 'stock commit did not issue the selected local value exactly once')
        event(1, row)
        validate(tuple(actions) == WRITE_PATH and current_word() == expected,
                 'held selection repeated the write')
        check_display(expected, values.index(expected))
        validate(tuple(actions) == WRITE_PATH, 'monitor refresh performed a subsequent write')
        selections.append(expected)

    # Native search also compares the first dormant slot before choosing its no-match fallback.
    spare = struct.unpack_from('<f', record, 0x13C + 4 * count)[0]
    unmatched = next(value for value in range(count + 2) if value not in values and value != spare)
    cpu.mem_write(destination, struct.pack('<H', unmatched))
    actions.clear()
    check_display(unmatched, 0)
    validate(current_word() == unmatched and not actions, 'falling back to row zero wrote a register')

    for index, neighbor in enumerate(neighbors):
        validate(struct.unpack('<H', cpu.mem_read(neighbor, 2))[0] == 0xA55A + index,
                 'U16 selection overwrote a neighboring register')
    return address, appended, selections


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--record', type=Path, action='append', default=[], help='additional compiled ControlPara.dat')
    args = parser.parse_args()
    original = observe(git_blob(NATIVE, 'ControlPara.dat'))
    validate(original == (0, [b'state_0', b'state_1'], [1, 0]), 'unexpected frozen dropdown result')
    print('original: state_0/state_1 populated; selected LW0 = 1 then 0; hold did not repeat')
    for path in args.record:
        address, labels, selected = observe(path.read_bytes())
        print(f'{path}: {len(labels)} labels populated; selected LW{address} = {selected[0]} then {selected[1]}')


if __name__ == '__main__':
    main()
