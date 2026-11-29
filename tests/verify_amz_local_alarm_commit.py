"""Compare AMZ local-alarm USB commits with and without the unneeded COM1 payload."""
# 20261129-29 add

import argparse
import json
from pathlib import Path
import struct
from tempfile import TemporaryDirectory
from zipfile import ZipFile

from unicorn import Uc, UC_ARCH_ARM, UC_HOOK_CODE, UC_MODE_ARM
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2

from verify_amz_history_alarm_runtime import (
    BIT_ALARM_CONFIG, CONDITION_ALARM_CONFIG, FIRMWARE_SHA, HISTORY, HISTORY_BYTES,
    HISTORY_TAIL, NEW_MESSAGE, RAM_SHA, ROOT, invoke, run, sha,
)


COMMAND = 0x8033A246
RECEIVE_COUNT = 0x801582CC
RECEIVED = 0x80BC0000
READBACK = 0x808C0000
TAIL_OFFSET = 3000
TAIL_BYTES = 3702
DRIVER_NAME = 'Modbus_RTU_com1.bin'
DRIVER_SHA = 'fddf11ab2cfec2b06fcdb408de1bb82fbe26707a97a9c2b2b4b0be382bc0290c'


def compile_local_alarm(exe, source, work):
    """Read exact disk resources and bind the tested command-only slot to their transfer contract."""
    package, contract_path = work / 'package', work / 'transfer.json'
    run(exe, work, '--compile-project', source, package)
    run(exe, work, '--transfer-contract', source, contract_path)
    contract = json.loads(contract_path.read_bytes())
    operations = contract['operations']
    system = (package / 'SysPara.dat').read_bytes()
    sheet = (package / 'SheetPixel.dat').read_bytes()
    assert contract['identity']['targetModel'] in ('AMZ070W01', 'AMZ070W01R')
    assert contract['identity']['sourceSha256'] == sha(source.read_bytes())
    assert not contract['usbAccessed'] and contract['startOptionsHex'] == '000000'
    assert operations[4]['commandHex'] == '0a' and operations[5]['wireSha256'] == sha(system)
    ending = [row.get('commandHex') for row in operations[-8:]]
    assert ending == ['0f', None, '35', '11', '35', '1b', '1a', None], f'Unexpected USB ending: {ending}'
    assert operations[-7]['name'] == 'SheetPixel.dat' and operations[-7]['wireSha256'] == sha(sheet)
    assert operations[-5]['optionsHex'] == '00000000'
    assert bytes.fromhex(operations[-5]['frameHex']) == b'KinSealStudioKiss\x11' + bytes(14)
    assert all(row['name'] != DRIVER_NAME for row in contract['segments'])
    assert any(row.get('commandHex') == '19' for row in operations)
    assert sheet[TAIL_OFFSET:TAIL_OFFSET + 2] == bytes(2)
    return system, sheet, (package / DRIVER_NAME).read_bytes(), sha(contract_path.read_bytes())


def replay(firmware, ram, system, sheet, driver, previous_alarm, include_slot):
    """Execute stock USB start, segment commit, project commit and history load against mocked NAND."""
    cpu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    for address, size in ((0x80000000, 0x500000), (READBACK, 0x20000), (RECEIVED, 0x20000)):
        cpu.mem_map(address, size)
    cpu.mem_write(0x80020000, firmware[32:])
    cpu.mem_write(0x8011383C, ram)
    cpu.mem_write(BIT_ALARM_CONFIG, bytes([previous_alarm]))
    cpu.mem_write(CONDITION_ALARM_CONFIG, b'\0')
    valid_tail = (b'\x01\0' + NEW_MESSAGE).ljust(TAIL_BYTES, b'\0')
    cpu.mem_write(HISTORY_TAIL, valid_tail)
    # The preserved primary block starts with one record, independently of the downloaded project.
    primary = (b'\x01\0PRIMARY').ljust(HISTORY_BYTES, b'\0')
    nand = {0x389: primary}
    operations = []
    phase = None
    # Skip screen/USB/timing functions and the extra COM1 load into a separate RAM buffer.
    boundaries = {0x8003CE60, 0x8003CEBC, 0x8008DF1C, 0x80071534}

    def hardware(machine, address, _size, _context):
        """Record complete NAND requests and feed the recorded bytes back to real firmware."""
        block, pointer, size = [machine.reg_read(reg) for reg in (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2)]
        if address == 0x8002B818:
            nand[block] = bytes(machine.mem_read(pointer, size))
            operations.append((phase, 'write', hex(block), size))
        elif address == 0x8002B6A8:
            machine.mem_write(pointer, nand.get(block, b'')[:size].ljust(size, b'\xff'))
            operations.append((phase, 'read', hex(block), size))
        elif address == 0x8002B64C:
            nand.pop(block, None)
            operations.append((phase, 'erase', hex(block), 0))
        elif address not in boundaries:
            return
        machine.reg_write(UC_ARM_REG_R0, 0)
        machine.reg_write(UC_ARM_REG_PC, machine.reg_read(UC_ARM_REG_LR))

    for address in boundaries | {0x8002B818, 0x8002B6A8, 0x8002B64C}:
        cpu.hook_add(UC_HOOK_CODE, hardware, begin=address, end=address)

    def command(code, options=b'', data=b''):
        """Supply a complete command and a received payload without an attached USB device."""
        frame = (b'KinSealStudioKiss' + bytes([code]) + options).ljust(32, b'\0')
        cpu.mem_write(COMMAND, frame)
        invoke(cpu, 0x8003E894)
        if data:
            cpu.mem_write(RECEIVED, data)
            cpu.mem_write(RECEIVE_COUNT, struct.pack('<I', len(data)))

    phase = 'start'
    command(0x34)
    command(0x35)
    phase = 'system'
    command(0x0A, data=system)
    command(0x35)
    assert ('system', 'erase', '0x395', 0) in operations and nand[0x389] == primary
    if include_slot:
        phase = 'empty-0x19'
        command(0x19)
        assert struct.unpack('<I', cpu.mem_read(0x801582B8, 4))[0] == 0x3C1
        command(0x35)
        assert not any(row[0] == phase for row in operations)
    phase = 'sheet'
    command(0x0F, data=sheet)
    command(0x35)
    phase = 'driver'
    command(0x11, struct.pack('<I', len(driver)), driver)
    command(0x35)
    latest_readback = driver or sheet
    assert bytes(cpu.mem_read(READBACK, len(latest_readback))) == latest_readback
    residual = bytes(cpu.mem_read(READBACK + TAIL_OFFSET, TAIL_BYTES))
    phase = 'commit'
    command(0x1B)
    saved_tail = nand[0x395][TAIL_OFFSET:TAIL_OFFSET + TAIL_BYTES]
    assert saved_tail == (valid_tail if previous_alarm else residual)
    assert nand[0x389] == primary
    phase = 'boot'
    cpu.mem_write(BIT_ALARM_CONFIG, b'\x01')
    cpu.mem_write(HISTORY, bytes(HISTORY_BYTES))
    cpu.mem_write(HISTORY_TAIL, bytes(TAIL_BYTES))
    invoke(cpu, 0x800707D8)
    invoke(cpu, 0x800718FC)
    expected_tail_rows = 1 if previous_alarm else 32 if driver else 0
    count = struct.unpack('<H', cpu.mem_read(HISTORY, 2))[0]
    first, second = (bytes(cpu.mem_read(HISTORY + 2 + 50 * index, 50)) for index in range(2))
    assert count == 1 + expected_tail_rows and first == primary[2:52]
    assert second == (saved_tail[2:52] if expected_tail_rows else bytes(50))
    assert not any(action != 'read' and block == '0x389' for _, action, block, _ in operations)
    return dict(previousAlarmEnabled=previous_alarm, empty0x19Present=include_slot,
                com1DriverBytes=len(driver), bootHistoryRows=count, resumedTailRows=expected_tail_rows,
                firstTailMessageHex=second.hex(), flashOperations=operations)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--lite-exe', type=Path, required=True)
    parser.add_argument('--source', type=Path, required=True)
    parser.add_argument('--native-kns', type=Path, required=True)
    parser.add_argument('--scratch', type=Path, default=ROOT / 'build')
    parser.add_argument('--receipt', type=Path)
    args = parser.parse_args()
    firmware = (ROOT / 'bin/AMZ070W01.bin').read_bytes()
    ram = (ROOT / 'firmware_analysis/amz070w01-disasm-20261119/RW_8011383C.bin').read_bytes()
    assert sha(firmware) == FIRMWARE_SHA and sha(ram) == RAM_SHA
    with ZipFile(args.native_kns) as archive:
        member = archive.getinfo(DRIVER_NAME)
        assert member.file_size == 12496
        original_driver = archive.read(member)
    assert sha(original_driver) == DRIVER_SHA
    exe, source, scratch = (path.resolve(strict=True) for path in (args.lite_exe, args.source, args.scratch))
    assert scratch.is_relative_to((ROOT / 'build').resolve(strict=True))
    exe_sha, source_sha = sha(exe.read_bytes()), sha(source.read_bytes())
    with TemporaryDirectory(prefix='amz-alarm-commit-', dir=scratch) as temporary:
        system, sheet, driver, contract_sha = compile_local_alarm(exe, source, Path(temporary))
    assert (sha(exe.read_bytes()), sha(source.read_bytes())) == (exe_sha, source_sha)
    assert driver == original_driver
    cases = [replay(firmware, ram, system, sheet, payload, active, True)
             for active in (False, True) for payload in (original_driver, b'')]
    without_0x19 = replay(firmware, ram, system, sheet, original_driver, False, False)
    assert without_0x19['flashOperations'] == cases[0]['flashOperations']
    if args.receipt:
        result = dict(firmwareSha256=FIRMWARE_SHA, ramSha256=RAM_SHA, com1DriverSha256=DRIVER_SHA,
                      sourceSha256=source_sha, exeSha256=exe_sha,
                      sysParaSha256=sha(system), sheetPixelSha256=sha(sheet), contractSha256=contract_sha,
                      deviceAccessed=False, cases=cases + [without_0x19])
        with args.receipt.open('x', encoding='utf-8', newline='\n') as output:
            json.dump(result, output, indent=2)
            output.write('\n')
    print('AMZ ARM confirmed command-only COM1 avoids 32 spurious rows and preserves the test history.')


if __name__ == '__main__':
    main()
