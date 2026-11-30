"""Replay local multifunction set/reset and constant writes in stock AMZ firmware."""
# 20261130-5 add

import argparse
from dataclasses import dataclass
from pathlib import Path
import struct

from unicorn import UC_HOOK_CODE, UC_HOOK_MEM_WRITE
from unicorn.arm_const import UC_ARM_REG_PC

from verify_native_ascii_default_input import KEYBOARDS, validate
from verify_native_ascii_read_runtime import RECORD_BUFFER
from verify_native_drawing_drafts import git_blob
from verify_native_local_split_input import setup


NATIVE = ('docs/stage4-evidence/multi-function-button/physical/multi-function-button-lifecycle-r1/'
          'compiled/physical-native-reference')
RECORD_SIZE, COMMAND_START, COMMAND_SIZE = 640, 0x108, 0x34
TOUCH, START_SEQUENCE, EXECUTE_SEQUENCE = 0x800948CC, 0x800658F0, 0x80065F88
WRITE_DESCRIPTOR, WRITE_LOCAL, BIT_AREA = 0x8008300C, 0x80082BD8, 0x80308128
REFRESH, ACCEPT_SOUND = 0x8007A86C, 0x8003CB08
MAX_ADDRESS = 4095


@dataclass(frozen=True)
class Command:
    """Store the descriptor, target and value expected from one local command."""

    descriptor: int
    address: int
    space: str
    value: int

    @property
    def width(self):
        """Return the local write size in bytes."""
        return 1 if self.space == 'LB' else 2

    def destination(self, word_area):
        """Map the logical local register to its native runtime address."""
        if self.space == 'LB':
            return BIT_AREA + self.address
        return word_area + self.width * self.address


def selected_record(data):
    """Read exactly one type-38 object from a compiled control stream."""
    validate(len(data) % RECORD_SIZE == 0, 'unexpected control record stride')
    records = [data[start:start + RECORD_SIZE] for start in range(0, len(data), RECORD_SIZE)
               if data[start] == 38]
    validate(len(records) == 1, 'expected one multifunction button in the control stream')
    return records[0]


def parse_commands(record):
    """Predict writes for one to seven local set/reset and I16/U16 constant slots."""
    count = record[0x103]
    validate(1 <= count <= 7 and record[0x14] == 0 and record[0x274] == 0,
             'expected one to seven commands without touch gating or press configuration')
    commands = []
    for index in range(count):
        slot = COMMAND_START + index * COMMAND_SIZE
        family, operation, word_type = struct.unpack_from('<B3xBB', record, slot)
        if family == 1:
            descriptor, space = slot + 8, 'LB'
            validate(operation in (0, 1), 'expected a bit set or reset operation')
            value = 1 - operation
        else:
            descriptor, space = slot + 16, 'LW'
            validate(family == 2 and operation == 1 and word_type in (0, 2),
                     'expected a signed or unsigned 16-bit word constant')
            constant = struct.unpack_from('<d', record, slot + 8)[0]
            minimum, maximum = (-32768, 32767) if word_type == 0 else (0, 65535)
            validate(constant.is_integer() and minimum <= constant <= maximum,
                     'word constant is outside the configured test type')
            value = int(constant) & 0xFFFF
        address = struct.unpack_from('<I', record, descriptor + 8)[0]
        validate(record[descriptor:descriptor + 3] == b'\0' + space[-1].encode('ascii') + b'\0' and
                 address <= MAX_ADDRESS, 'expected a local descriptor and a valid register')
        commands.append(Command(descriptor, address, space, value))
    return commands


def mixed_record():
    """Encode an independent, ordered mixed fixture without a production writer."""
    record = bytearray(RECORD_SIZE)
    record[0] = 38
    struct.pack_into('<4HII', record, 4, 100, 80, 120, 40, 0, 9600)
    record[0x103] = 4
    for index, (space, address, value) in enumerate((('LB', 37, 1), ('LW', 37, 37),
                                                    ('LB', 38, 0), ('LW', 37, 91))):
        slot = COMMAND_START + index * COMMAND_SIZE
        if space == 'LB':
            record[slot] = 1
            record[slot + 4] = 1 - value
            descriptor = slot + 8
        else:
            record[slot] = 2
            record[slot + 4:slot + 6] = b'\1\2'
            struct.pack_into('<d', record, slot + 8, value)
            descriptor = slot + 16
        record[descriptor + 1] = ord(space[-1])
        struct.pack_into('<I', record, descriptor + 8, address)
    return bytes(record)


def observe(data):
    """Use the native loader, touch dispatcher, poller and local register stores."""
    record = selected_record(data)
    commands = parse_commands(record)
    keyboard = KEYBOARDS[0]
    firmware = keyboard.firmware
    cpu, invoke, stub = setup(keyboard)
    obj = firmware.object_base
    destinations = {command.destination(keyboard.word_area): command for command in commands}
    steps, writes = [], []

    def trace_step(_machine, address, _size, _data):
        steps.append(address)

    def trace_write(machine, _access, address, width, value, _data):
        writes.append((machine.reg_read(UC_ARM_REG_PC), address, width, value))

    def check_polled_bits(expected):
        """Compare every bit cache with the expected value of its own register."""
        for command in commands:
            if command.space == 'LB':
                destination = command.destination(keyboard.word_area)
                cached = struct.unpack('<d', cpu.mem_read(obj + command.descriptor + 12, 8))[0]
                validate(cached == expected[destination], 'stock polling did not read back the local bit')

    cpu.mem_write(RECORD_BUFFER, record)
    invoke(firmware.loader, 0, 0, RECORD_BUFFER)
    validate(cpu.mem_read(obj + 0x284, 1) == b'\x26' and
             cpu.mem_read(obj + 0x28A, 1) == bytes([4 + len(commands)]) and
             struct.unpack(f'<{len(commands)}I', cpu.mem_read(obj + 0x59C, 4 * len(commands))) ==
             tuple(obj + command.descriptor for command in commands),
             'stock loader did not register the expected ordered descriptors')
    cpu.mem_write(firmware.current_page + 0x1E, b'\1')

    # Touch dispatch follows hit testing. The test suppresses only audible feedback.
    cpu.mem_write(obj + 0x286, b'\1')
    stub(ACCEPT_SOUND)
    for entry in (START_SEQUENCE, EXECUTE_SEQUENCE, WRITE_DESCRIPTOR, WRITE_LOCAL, REFRESH):
        cpu.hook_add(UC_HOOK_CODE, trace_step, begin=entry, end=entry)
    cpu.hook_add(UC_HOOK_MEM_WRITE, trace_write, begin=BIT_AREA,
                 end=keyboard.word_area + MAX_ADDRESS * 2 + 1)

    # Seed target values and unaffected neighboring registers with distinguishable data.
    guards = {}
    for destination, command in destinations.items():
        for delta in (-1, 1):
            neighbor = destination + delta * command.width
            if 0 <= command.address + delta <= MAX_ADDRESS and neighbor not in destinations:
                guards[neighbor] = b'\xA5' if command.width == 1 else b'\xA5\x5A'
    for neighbor, sentinel in guards.items():
        cpu.mem_write(neighbor, sentinel)
    initial = {destination: 1 - command.value if command.width == 1 else command.value ^ 0x8000
               for destination, command in destinations.items()}
    for destination, value in initial.items():
        cpu.mem_write(destination, value.to_bytes(destinations[destination].width, 'little'))

    invoke(firmware.local_poll)
    validate(not steps and not writes, 'the startup poll executed a write command')
    check_polled_bits(initial)
    invoke(TOUCH, 0)
    expected_steps = [START_SEQUENCE, EXECUTE_SEQUENCE] + [WRITE_DESCRIPTOR, WRITE_LOCAL] * len(commands) + [REFRESH]
    validate(steps == expected_steps, f'executed an unexpected command path: {steps!r}')
    expected_writes = [(command.destination(keyboard.word_area), command.width, command.value) for command in commands]
    validate([write[1:] for write in writes] == expected_writes and
             all(WRITE_LOCAL <= write[0] < 0x80082E30 for write in writes),
             f'local writes did not match the commands in order: {writes!r}')

    invoke(firmware.local_poll)
    validate(steps == expected_steps and len(writes) == len(commands), 'the readback poll issued another write')
    for destination, command in destinations.items():
        validate(cpu.mem_read(destination, command.width) == command.value.to_bytes(command.width, 'little'),
                 f'{command.space}{command.address} did not retain its last commanded value')
    check_polled_bits({destination: command.value for destination, command in destinations.items()})
    for neighbor, sentinel in guards.items():
        validate(cpu.mem_read(neighbor, len(sentinel)) == sentinel, 'a neighboring register was modified')
    return [(command.space, command.address, command.value) for command in commands]


def main():
    """Exercise the frozen original, independent mixed fixture and optional compiled records."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--record', type=Path, action='append', default=[], help='additional compiled ControlPara.dat')
    args = parser.parse_args()
    original = observe(git_blob(NATIVE, 'ControlPara.dat'))
    validate(original == [('LB', 0, 1)], 'unexpected frozen multifunction fixture')
    print('Original default: LB0 = 1 verified in stock AMZ firmware')
    mixed = observe(mixed_record())
    validate(mixed == [('LB', 37, 1), ('LW', 37, 37), ('LB', 38, 0), ('LW', 37, 91)],
             'unexpected independent mixed fixture result')
    print('Mixed fixture: LB37 = 1, LW37 = 37, LB38 = 0, LW37 = 91 executed in order')
    for path in args.record:
        result = observe(path.read_bytes())
        print(f'{path}: ' + ', '.join(f'{space}{address} = {value}' for space, address, value in result))


if __name__ == '__main__':
    main()
