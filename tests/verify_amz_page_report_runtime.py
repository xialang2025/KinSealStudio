"""Execute the AMZ normal-page report from compiled V122 settings through the firmware's LW store."""
# 20261128-42 add
import argparse
import json
from pathlib import Path
import struct
from tempfile import TemporaryDirectory

from unicorn import Uc, UC_ARCH_ARM, UC_HOOK_CODE, UC_HOOK_MEM_WRITE, UC_MODE_ARM
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_R7, UC_ARM_REG_SP

from verify_amz_local_page_io import ROUTES, edit, layout, sha, value
from verify_native_drawing_drafts import ROOT, run

FIRMWARE_SHA = "7f625b7a967c1ecc0ff5db1fba4d6ed68cb1d9474216e87009395f1d53a88db5"
LW_BASE = 0x80318128
TARGET = 321
SOURCE_BUFFER = 0x803059c0 - 352
HMI_ROWS = 0x801f8880
PAGE_STATE = 0x801f881c
PAGE_TABLE = 0x801f9a70
RETURN = 0x804f0000
STACK = 0x804ef000


def run_report(firmware, rw, system, sheet, enabled, page_ids):
    """Load both compiled I/O tables with AMZ code and observe real ARM writes to a guarded LW bank."""
    if len(system) != 4998 or len(sheet) != 72 or sheet[4] != page_ids[0]:
        raise ValueError("Expected the ordinary single-page project and its V122 system segment")
    if (system[352], system[356:359], struct.unpack_from("<I", system, 364)[0]) != (
            int(enabled), bytes((0, ord("W"), 100)), TARGET):
        raise ValueError("Compiled HMI address or enable flag differs from the test source")
    cpu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    cpu.mem_map(0x80000000, 0x500000)
    cpu.mem_write(0x80020000, firmware[32:])
    cpu.mem_write(0x8011383c, rw)
    cpu.mem_write(SOURCE_BUFFER, system)
    cpu.reg_write(UC_ARM_REG_R7, SOURCE_BUFFER + 352)
    cpu.reg_write(UC_ARM_REG_SP, STACK)
    # This entry is immediately before the two 400-byte memcpy calls in the system loader.
    cpu.emu_start(0x80072098, 0x800720bc, timeout=1000000, count=4000)
    if cpu.reg_read(UC_ARM_REG_PC) != 0x800720bc or bytes(cpu.mem_read(HMI_ROWS, 800)) != system[352:1152]:
        raise AssertionError("The original loader did not copy both complete I/O arrays")
    for index, number in enumerate(page_ids):
        record = bytearray(sheet)
        record[4] = number
        cpu.mem_write(PAGE_TABLE + index * 72, bytes(record))
    # The caller supplies a normal page selection, just as the completed UI navigation would do.
    cpu.mem_write(PAGE_STATE + 0x1c, bytes(1))
    bank = struct.pack("<H", 0xa55a) * 65536
    cpu.mem_write(LW_BASE, bank)
    writes, code = [], []

    def monitor_store(machine, access, address, size, stored, context):
        """Record the writer PC, LW destination, width and value without changing CPU state."""
        writes.append((machine.reg_read(UC_ARM_REG_PC), address, size, stored))

    def monitor_code(machine, address, size, context):
        """Observe the firmware path and leave every instruction and function call intact."""
        code.append(address)

    cpu.hook_add(UC_HOOK_MEM_WRITE, monitor_store, begin=LW_BASE, end=LW_BASE + len(bank) - 1)
    cpu.hook_add(UC_HOOK_CODE, monitor_code)
    expected = bytearray(bank)
    cases = []
    for index in (*range(len(page_ids)), 0):
        number = page_ids[index]
        writes.clear()
        code.clear()
        cpu.mem_write(PAGE_STATE + 0x15, bytes((index,)))
        cpu.reg_write(UC_ARM_REG_R0, 0)
        cpu.reg_write(UC_ARM_REG_LR, RETURN)
        cpu.emu_start(0x800a7fac, RETURN, timeout=1000000, count=3000)
        if cpu.reg_read(UC_ARM_REG_PC) != RETURN or cpu.reg_read(UC_ARM_REG_SP) != STACK:
            raise AssertionError("The firmware report did not return normally")
        if enabled:
            struct.pack_into("<H", expected, 2 * TARGET, number)
        expected_writes = [(0x80082d28, LW_BASE + 2 * TARGET, 2, number)] if enabled else []
        if writes != expected_writes or cpu.mem_read(LW_BASE, len(bank)) != expected:
            raise AssertionError("Unexpected LW stores or change outside the reported word")
        if (0x8008300c in code) != enabled or (0x80082bd8 in code) != enabled:
            raise AssertionError("Unexpected HMI write dispatch")
        actual = bytes(cpu.mem_read(LW_BASE + 2 * (TARGET - 1), 6))
        cases.append(dict(pageTableIndex=index, pageNumber=number,
                          lw320Through322=list(struct.unpack("<3H", actual)),
                          firmwareInstructionCount=len(code), stores=[dict(pc=hex(pc), address=hex(addr),
                          bytes=size, value=v) for pc, addr, size, v in writes]))
    return cases


def verify(exe, source, work, firmware, rw):
    """Compile the selected HMI address with the flag on and off, then execute both device-file routes."""
    original = source.read_bytes()
    fields = layout(exe, work, source)
    flag = "config.13c.0"
    if value(original, fields, flag) != 1 or value(original, fields, "config.140.0") != "LW321":
        raise ValueError("Initial source does not request reporting to LW321")
    disabled = work / "retained-LW321-off.sm"
    disabled.write_bytes(edit(original, fields, {flag: 0}))
    delta = [i for i, (a, b) in enumerate(zip(original, disabled.read_bytes())) if a != b]
    if len(delta) != 1 or len(original) != disabled.stat().st_size:
        raise AssertionError("Disabling the source changed another field")
    initial = sha(exe.read_bytes())
    routes = []
    for path, enabled in ((source, True), (disabled, False)):
        for command in ROUTES:
            out = work / (str(enabled) + command)
            run(exe, work, command, path, out)
            sysdata = (out / "SysPara.dat").read_bytes()
            sheet = (out / "SheetPara.dat").read_bytes()
            # Index 0 uses the emitted record unchanged; two further slots model lawful sparse page numbers.
            pages = (0, 7, 127)
            routes.append(dict(route=command, enabled=enabled, sourceSHA256=sha(path.read_bytes()),
                               sysParaSHA256=sha(sysdata), sheetParaSHA256=sha(sheet),
                               runs=run_report(firmware, rw, sysdata, sheet, enabled, pages)))
    if initial != sha(exe.read_bytes()):
        raise AssertionError("The executable changed during verification")
    return dict(executableSHA256=initial, changedSourceByte=delta[0], outputs=routes)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", required=True, type=Path, action="append")
    parser.add_argument("--source", type=Path, default=ROOT / "tests/fixtures/native-source/field-io-alarm/AMZ-IO-LW321.sm")
    parser.add_argument("--scratch", required=True, type=Path)
    parser.add_argument("--receipt", type=Path)
    options = parser.parse_args()
    firmware = (ROOT / "bin/AMZ070W01.bin").read_bytes()
    rw = (ROOT / "firmware_analysis/amz070w01-disasm-20261119/RW_8011383C.bin").read_bytes()
    if sha(firmware) != FIRMWARE_SHA:
        raise ValueError("Unexpected AMZ070W01 firmware")
    builds = []
    for executable in options.exe:
        with TemporaryDirectory(dir=options.scratch.resolve()) as tmp:
            builds.append(verify(executable.resolve(), options.source.resolve(), Path(tmp), firmware, rw))
    result = dict(firmwareSHA256=sha(firmware), initializedRamSHA256=sha(rw), compilerRuns=builds,
                  emulation=dict(loaderEntry="0x80072098", reportEntry="0x800a7fac", storePC="0x80082d28",
                  lwBank="0x80318128", checkedWordCount=65536, lw321Address=hex(LW_BASE+2*TARGET),
                  functionStubs=0, input="System loader buffer and normal UI page selection supplied by the test; "
                  "page 0 is the compiled sheet and slots 1 and 2 clone it with page numbers 7 and 127."))
    if options.receipt:
        options.receipt.write_text(json.dumps(result, ensure_ascii=False, indent=1) + "\n", encoding="utf8")
    print(len(builds) * 16, "normal ARM page-report invocations and their complete LW banks verified")
