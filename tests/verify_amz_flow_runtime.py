"""Replay stock AMZ flow-block loading, local-bit sampling and animation."""
# 20261130-1 add

import argparse
from pathlib import Path
import struct

from unicorn import UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_R1

from verify_native_ascii_default_input import KEYBOARDS, validate
from verify_native_ascii_read_runtime import RECORD_BUFFER
from verify_native_drawing_drafts import git_blob
from verify_native_local_split_input import setup


NATIVE = 'docs/stage4-evidence/flow/physical/flow-lifecycle-r1/compiled/physical-native-reference'
DRAW = 0x80078C28
FRAME_BLIT = 0x8004718C
CADENCE = {3: 8, 4: 4, 5: 2}


def observe(record, speed):
    """Follow the configured LB through the native sampler and count effective redraw calls."""
    validate(len(record) == 640 and record[:4] == b'\x15\0\0\1',
             'expected one type-21 V122 record')
    validate(struct.unpack_from('<2HII', record, 8) == (201, 101, 0, 121806),
             'expected a three-frame 201×101 flow block')
    validate(struct.unpack_from('<3H', record, 0x100) == (1, 0, 4) and
             record[0x10c:0x112] == b'\0B\0\1\0\0',
             'expected the default horizontal leftward flow and local bit descriptor')
    bit = struct.unpack_from('<I', record, 0x114)[0]
    validate(bit <= 4095, 'invalid local trigger address')

    # Low and high speed values are firmware test variants, not inferred original compiler output.
    input_record = bytearray(record)
    struct.pack_into('<H', input_record, 0x104, speed)
    panel = KEYBOARDS[0]
    firmware = panel.firmware
    cpu, invoke, stub = setup(panel)
    obj = firmware.object_base
    frames = []

    def get_word(address):
        return struct.unpack('<I', cpu.mem_read(address, 4))[0]

    def capture_frame(machine, _address, _size, _data):
        validate(machine.reg_read(UC_ARM_REG_R0) == 0, 'unexpected object index')
        frames.append(machine.reg_read(UC_ARM_REG_R1))
        machine.reg_write(UC_ARM_REG_PC, machine.reg_read(UC_ARM_REG_LR))

    def trigger(value):
        cpu.mem_write(local_bits + bit, bytes((value,)))
        cpu.mem_write(local_bits + ((bit + 1) % 4096), bytes((1 - value,)))
        invoke(firmware.local_poll)
        validate(struct.unpack('<d', cpu.mem_read(obj + 0x118, 8))[0] == value,
                 f'local LB{bit} did not feed the flow trigger')

    def state():
        return (bytes(cpu.mem_read(obj + 0x106, 4)), bytes(cpu.mem_read(obj + 0x289, 1)))

    cpu.hook_add(UC_HOOK_CODE, capture_frame, begin=FRAME_BLIT, end=FRAME_BLIT)
    stub(0x80085d38)
    stub(0x80070104)
    cpu.mem_write(RECORD_BUFFER, bytes(input_record))
    invoke(firmware.loader, 0, 0, RECORD_BUFFER)
    validate(bytes(cpu.mem_read(obj, 0x130)) == bytes(input_record[:0x130]) and
             cpu.mem_read(obj + 0x284, 1) == b'\x15' and
             cpu.mem_read(obj + 0x28a, 1) == b'\6' and
             get_word(obj + 0x5a0) == obj + 0x10c,
             'stock loader did not install the flow control and trigger descriptor')
    cpu.mem_write(firmware.current_page + 0x1e, b'\1')
    local_bits = get_word(0x8007E17C)
    cpu.mem_write(obj + 0x106, bytes(4))  # Start in phase zero at an empty cadence counter.
    cpu.mem_write(obj + 0x289, b'\0')

    trigger(0)
    initial = state()
    for _ in range(CADENCE[speed] + 1):
        invoke(DRAW, 0)
    validate(not frames and state() == initial, 'disabled flow advanced')

    trigger(1)
    for call in range(1, CADENCE[speed] * 4 + 1):
        invoke(DRAW, 0)
        validate(len(frames) == call // CADENCE[speed], f'invalid cadence at call {call}')
    validate(frames == [0, 1, 2, 0], f'wrong forward phase order: {frames}')

    invoke(DRAW, 0)  # Hold an incomplete cadence interval across a stop.
    trigger(0)
    paused = state()
    for _ in range(CADENCE[speed] * 2):
        invoke(DRAW, 0)
    validate(state() == paused and frames == [0, 1, 2, 0], 'pause discarded phase or counter')

    trigger(1)
    for call in range(1, CADENCE[speed]):
        invoke(DRAW, 0)
        validate(len(frames) == (5 if call == CADENCE[speed] - 1 else 4), 'resumed cadence changed')
    validate(frames[-1] == 1, 'resumed animation did not use the saved phase')
    return frames


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--record', type=Path, action='append', default=[],
                        help='also replay a Lite-generated FlowBlock ControlPara.dat')
    args = parser.parse_args()
    native = git_blob(NATIVE, 'ControlPara.dat')
    reference = {speed: observe(native, speed) for speed in CADENCE}
    print('original: LB sampling, phase 0→1→2→0, pause/resume and 8/4/2-call cadence verified')
    for path in args.record:
        validate({speed: observe(path.read_bytes(), speed) for speed in CADENCE} == reference,
                 f'{path}: flow trigger or frame cadence differs from the original')
        print(f'{path}: actual local LB sampling and all animation phases match the original')


if __name__ == '__main__':
    main()
