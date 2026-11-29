"""Reproduce AMZ history-alarm row selection with original and Lite project records."""
# 20261129-26 add

import argparse
import hashlib
import json
from pathlib import Path
import struct
from tempfile import TemporaryDirectory
from zipfile import ZipFile

from unicorn import Uc, UC_ARCH_ARM, UC_HOOK_CODE, UC_HOOK_MEM_READ, UC_MODE_ARM
from unicorn.arm_const import (
    UC_ARM_REG_CPSR, UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0,
    UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_SP,
)

from verify_native_drawing_drafts import ROOT, run


FIRMWARE_SHA = '7f625b7a967c1ecc0ff5db1fba4d6ed68cb1d9474216e87009395f1d53a88db5'
RAM_SHA = '2b87b995ce968a2551508364a388246f48343ad4f37e337d3ac921ca40ed0021'
MEMBERS = ('ControlPara.dat', 'AlarmPara.dat')
MATCHED_FIELDS = ((0, 20), (0x100, 0x112), (0x114, 0x138), (0x138, 0x13c),
                  (0x142, 0x146), (0x14c, 0x150), (0x158, 0x168))
CONTROL_STRIDE = 640
ARM_CONTROL_COPY = 0x168
CONTROL_SLOT = 0x8019c5e4
BIT_ALARM_CONFIG = 0x802b68f0
CONDITION_ALARM_CONFIG = 0x802d0120
LANGUAGE_STATE = 0x80158352
HISTORY = 0x802d23d0
HISTORY_BYTES = 0x12802
HISTORY_TAIL = 0x803048e4
HISTORY_COLUMNS = ((2, 50), (0xc802, 12), (0xf802, 12))
LW_BASE = 0x80318128
SORT_WORD = 3915
SORT_ADDRESS = LW_BASE + 2 * SORT_WORD
ARM_APPEND = 0x80024b94
ARM_DRAW = 0x800241e0
ARM_FORMAT = 0x80020628
GUI_GEOMETRY = 0x8004ec38
GUI_TEXT = 0x800481b0
DRAW_BOUNDARIES = {GUI_GEOMETRY, GUI_TEXT, 0x80085d38, 0x80052e6c,
                   0x8004a5cc, 0x8004718c, 0x8004a4e8, 0x80070104}
STOP = 0x804f0000
STACK = 0x804ef000
GEOMETRY = 0x804ee000
STALE = ('旧甲', '旧乙', '旧丙', '旧丁', '旧戊')
NEW_MESSAGE = b'HIST-LB0'


def sha(data):
    """Return the exact SHA-256 of an input blob."""
    return hashlib.sha256(data).hexdigest()


def native_members(path):
    """Read the original control and alarm members without extracting the archive."""
    members = {}
    with ZipFile(path) as archive:
        for member in MEMBERS:
            candidates = [item for item in archive.infolist()
                          if item.filename.replace('\\', '/').rsplit('/', 1)[-1] == member]
            if len(candidates) != 1 or candidates[0].file_size > 640 * 1024:
                raise ValueError(f'Original archive needs one bounded {member} member')
            members[member] = archive.read(candidates[0])
    return members


def decode_inputs(members):
    """Find the history control and verify that row zero is the local test alarm."""
    data = members['ControlPara.dat']
    if len(data) % CONTROL_STRIDE:
        raise ValueError('Incomplete device control record')
    records = [data[offset:offset + CONTROL_STRIDE] for offset in range(0, len(data), CONTROL_STRIDE)
               if data[offset] == 20]
    if len(records) != 1 or struct.unpack_from('<I', records[0], 0x120)[0] != len(STALE):
        raise ValueError('Expected one type-20 control with five visible rows')
    alarm = members['AlarmPara.dat']
    if (len(alarm) != 47840 or alarm[:4] != b'\x01\x01\0\0' or alarm[9] != ord('B') or
            struct.unpack_from('<I', alarm, 16)[0] != 0 or alarm[44] != 1 or
            alarm[68:118].split(b'\0', 1)[0] != NEW_MESSAGE or alarm[38960] != 0):
        raise ValueError('Expected a one-second local LB0 registration for HIST-LB0')
    return records[0], alarm


def invoke(cpu, entry):
    """Call a real ARM entry with zero arguments and require a normal return."""
    cpu.reg_write(UC_ARM_REG_CPSR, 0x13)
    for register in (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3):
        cpu.reg_write(register, 0)
    cpu.reg_write(UC_ARM_REG_LR, STOP)
    cpu.reg_write(UC_ARM_REG_SP, STACK)
    cpu.emu_start(entry, STOP, timeout=2000000, count=2000000)
    if cpu.reg_read(UC_ARM_REG_PC) != STOP or cpu.reg_read(UC_ARM_REG_SP) != STACK:
        raise AssertionError(f'ARM routine at {entry:#010x} failed to return')


def verify_runtime(firmware, initialized_ram, record, alarm):
    """Append one record using ARM code, then compare the retained and reversed display order."""
    cpu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    cpu.mem_map(0x80000000, 0x500000)
    cpu.mem_write(0x80020000, firmware[32:])
    cpu.mem_write(0x8011383c, initialized_ram)
    # Type 20 startup copies the first 0x168 bytes of the disk record into the runtime slot.
    cpu.mem_write(CONTROL_SLOT, record[:ARM_CONTROL_COPY])
    cpu.mem_write(CONTROL_SLOT + 0x284, b'\x14')
    cpu.mem_write(GEOMETRY, record[:20])
    cpu.mem_write(BIT_ALARM_CONFIG, alarm[:38960])
    cpu.mem_write(CONDITION_ALARM_CONFIG, b'\0')
    cpu.mem_write(LANGUAGE_STATE, struct.pack('<2H', 0, 1))
    cpu.mem_write(HISTORY, bytes(HISTORY_BYTES))
    cpu.mem_write(HISTORY_TAIL, bytes(3702))
    for index, message in enumerate(STALE):
        values = (message.encode('cp936'), b'2020/01/01', f'01:02:0{index}'.encode('ascii'))
        for (offset, size), value in zip(HISTORY_COLUMNS, values):
            cpu.mem_write(HISTORY + offset + index * size, value.ljust(size, b'\0'))
    cpu.mem_write(HISTORY, struct.pack('<H', len(STALE)))
    drawn = []
    sort_reads = []

    def read_sort(machine, _access, address, size, _value, _context):
        """Observe every original instruction reading the sort word."""
        if address != SORT_ADDRESS or size != 2:
            raise AssertionError('Unexpected access to the history sort word')
        sort_reads.append(int.from_bytes(machine.mem_read(address, size), 'little'))

    def draw_boundary(machine, address, _size, _context):
        """Supply consistent GUI metrics and record the firmware-selected message."""
        if address == ARM_FORMAT:
            template = bytes(machine.mem_read(machine.reg_read(UC_ARM_REG_R1), 16)).split(b'\0', 1)[0]
            value = {b'%04d/%02d/%02d': b'2026/11/29', b'%02d:%02d:%02d': b'10:20:30'}[template]
            machine.mem_write(machine.reg_read(UC_ARM_REG_R0), value + b'\0')
            machine.reg_write(UC_ARM_REG_R0, len(value))
        elif address in DRAW_BOUNDARIES:
            if address == GUI_GEOMETRY:
                machine.reg_write(UC_ARM_REG_R0, GEOMETRY)
            elif address == GUI_TEXT:
                pointer = machine.reg_read(UC_ARM_REG_R0)
                if HISTORY + 2 <= pointer < HISTORY + 0xc802:
                    index, remainder = divmod(pointer - HISTORY - 2, 50)
                    if remainder:
                        raise AssertionError('The renderer read a partial message slot')
                    text = bytes(machine.mem_read(pointer, 50)).split(b'\0', 1)[0].decode('cp936')
                    drawn.append((index, text))
        else:
            return
        machine.reg_write(UC_ARM_REG_PC, machine.reg_read(UC_ARM_REG_LR))

    def read_display(name, order, expected_rows):
        """Render one sample and verify that the history bytes are unaffected."""
        original_history = bytes(cpu.mem_read(HISTORY, HISTORY_BYTES))
        cpu.mem_write(SORT_ADDRESS, struct.pack('<H', order))
        # Supply the redraw latch and an already-elapsed scan interval.
        cpu.mem_write(CONTROL_SLOT + 0x130, struct.pack('<d', 1000.0))
        cpu.mem_write(CONTROL_SLOT + 0x289, b'\x01')
        drawn.clear()
        sort_reads.clear()
        invoke(cpu, ARM_DRAW)
        if drawn != expected_rows or not sort_reads or set(sort_reads) != {order}:
            raise AssertionError(f'{name}: unexpected displayed messages {drawn!r}')
        if bytes(cpu.mem_read(HISTORY, HISTORY_BYTES)) != original_history:
            raise AssertionError(f'{name}: drawing changed history data')
        return dict(case=name, sortWordValue=order, sortWordReads=len(sort_reads), display=drawn.copy())

    cpu.hook_add(UC_HOOK_CODE, draw_boundary)
    cpu.hook_add(UC_HOOK_MEM_READ, read_sort, begin=SORT_ADDRESS, end=SORT_ADDRESS + 1)
    oldest = list(enumerate(STALE))
    newest = [(len(STALE), NEW_MESSAGE.decode('ascii')), *reversed(oldest[1:])]
    samples = [read_display('five-stale-oldest', 0, oldest)]
    before = bytes(cpu.mem_read(HISTORY, HISTORY_BYTES))
    invoke(cpu, ARM_APPEND)
    after = bytes(cpu.mem_read(HISTORY, HISTORY_BYTES))
    message_start = 2 + len(STALE) * 50
    if struct.unpack_from('<H', after)[0] != len(STALE) + 1 or (
            after[message_start:message_start + 50] != NEW_MESSAGE.ljust(50, b'\0')):
        raise AssertionError('ARM alarm append did not write the sixth record')
    for offset, size in HISTORY_COLUMNS:
        end = offset + len(STALE) * size
        if before[offset:end] != after[offset:end]:
            raise AssertionError('ARM alarm append rewrote old records')
    samples.append(read_display('six-with-new-oldest', 0, oldest))
    samples.append(read_display('six-with-new-newest', 1, newest))
    samples.append(read_display('six-restored-oldest', 0, oldest))
    return samples


def main():
    """Verify caller-supplied compile artifacts and optionally write a replay receipt."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--native-kns', required=True, type=Path)
    lite = parser.add_mutually_exclusive_group(required=True)
    lite.add_argument('--lite-package', type=Path)
    lite.add_argument('--lite-exe', type=Path)
    parser.add_argument('--source', type=Path, help='Project to compile with --lite-exe')
    parser.add_argument('--scratch', type=Path, default=ROOT / 'build')
    parser.add_argument('--receipt', type=Path, help='New JSON path for this run')
    options = parser.parse_args()
    if bool(options.source) != bool(options.lite_exe):
        parser.error('--source is required with --lite-exe and applies only to that route')

    firmware = (ROOT / 'bin/AMZ070W01.bin').read_bytes()
    ram = (ROOT / 'firmware_analysis/amz070w01-disasm-20261119/RW_8011383C.bin').read_bytes()
    if sha(firmware) != FIRMWARE_SHA or sha(ram) != RAM_SHA:
        raise ValueError('Unexpected AMZ firmware or initialized RAM')
    native = native_members(options.native_kns)
    lite_exe_sha = None
    source_sha = None
    if options.lite_package:
        compiled = {name: (options.lite_package / name).read_bytes() for name in MEMBERS}
    else:
        exe = options.lite_exe.resolve(strict=True)
        source = options.source.resolve(strict=True)
        lite_exe_sha, source_sha = sha(exe.read_bytes()), sha(source.read_bytes())
        scratch = options.scratch.resolve(strict=True)
        if not scratch.is_relative_to((ROOT / 'build').resolve(strict=True)):
            parser.error('--scratch must be within the project build directory')
        with TemporaryDirectory(prefix='amz-history-', dir=scratch) as temporary:
            staging = Path(temporary)
            package = staging / 'package'
            run(exe, staging, '--compile-project', source, package)
            compiled = {name: (package / name).read_bytes() for name in MEMBERS}
        if sha(exe.read_bytes()) != lite_exe_sha or sha(source.read_bytes()) != source_sha:
            raise ValueError('The Lite executable or input source changed during compilation')

    original_control, original_alarm = decode_inputs(native)
    lite_control, lite_alarm = decode_inputs(compiled)
    if any(original_control[start:end] != lite_control[start:end] for start, end in MATCHED_FIELDS):
        raise AssertionError('An assigned type-20 field differs between the original and Lite control')
    samples = verify_runtime(firmware, ram, original_control, original_alarm)
    if samples != verify_runtime(firmware, ram, lite_control, lite_alarm):
        raise AssertionError('Original and Lite controls chose different message slots')
    if options.receipt:
        report = dict(firmwareSha256=FIRMWARE_SHA, initializedRamSha256=RAM_SHA,
                      originalKnsSha256=sha(options.native_kns.read_bytes()), liteExeSha256=lite_exe_sha,
                      liteSourceSha256=source_sha, originalControlSha256=sha(original_control),
                      liteControlSha256=sha(lite_control), originalMembers={k: sha(v) for k, v in native.items()},
                      liteMembers={k: sha(v) for k, v in compiled.items()},
                      matchedType20Bytes=sum(end - start for start, end in MATCHED_FIELDS),
                      matchedType20ByteRanges=MATCHED_FIELDS, sortWord=f'LW{SORT_WORD}',
                      sortRamAddress=hex(SORT_ADDRESS), historyRamAddress=hex(HISTORY),
                      armAppendAddress=hex(ARM_APPEND), armDrawAddress=hex(ARM_DRAW),
                      stubbedGuiAddresses=sorted(hex(address) for address in DRAW_BOUNDARIES),
                      stubbedDateTimeFormatter=hex(ARM_FORMAT), deviceAccessed=False, samples=samples)
        with options.receipt.open('x', encoding='utf-8', newline='\n') as output:
            json.dump(report, output, ensure_ascii=False, indent=2)
            output.write('\n')
    print('AMZ type-20 verified for both builds: append retained the oldest five rows and LW3915 exposed the newest.')


if __name__ == '__main__':
    main()
