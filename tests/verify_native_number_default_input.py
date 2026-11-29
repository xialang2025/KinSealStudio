"""Run V122 local I16 keyboard input with two unmodified vendor firmware images."""
# 20261129-6 add
import argparse
from dataclasses import dataclass
import json
from pathlib import Path
import struct

from unicorn import Uc, UC_ARCH_ARM, UC_HOOK_CODE, UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE, UC_MODE_ARM
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_SP

from verify_native_ascii_default_input import KEYBOARDS, KEY_EVENT, Keyboard, validate
from verify_native_ascii_read_runtime import ARGUMENT_REGISTERS, RECORD_BUFFER, RETURN, STACK, WORD_POINTER, digest
from verify_native_drawing_drafts import ROOT, git_blob
from verify_native_number_read_runtime import make_record


@dataclass(frozen=True)
class NumericKeyboard:
    common: Keyboard
    opener: int
    default_rom: int
    callback: int
    confirm: int
    local_store: int
    monitor: int
    feedback: int
    graphics: tuple[int, ...]


TARGETS = (
    NumericKeyboard(KEYBOARDS[0], 0x800379C4, 0x800C01B8, 0x8005CBEC, 0x80037D84, 0x80082D28,
                    0x8007ECE0, 0x8008413C, (0x8008446C, 0x80032A64, 0x80091788, 0x80086F24)),
    NumericKeyboard(KEYBOARDS[1], 0x80035704, 0x800A7DE0, 0x8005824C, 0x80035AC4, 0x8007BF00,
                    0x80078D2C, 0x8007D314, (0x8007D644, 0x80031D34, 0x80088F10, 0x80080010)),
)

KEYS = {character: 0x92C + index for index, character in enumerate("5678901234")}
KEYS["-"] = 0x938
CANCEL, ENTER = 0x93B, 0x93C
INITIAL_WORD, NEXT_WORD = 17, -125
ORIGINAL_DIRECTORY = "docs/stage4-evidence/number/native/compiled/number-default-r1"


def generated_record(register, bounds, original_default_byte):
    """Encode only the active I16 local input properties on an independent numeric record."""
    record = bytearray(make_record(0, register, False))
    record[0x10A] = 1
    record[0x10D] = 1
    record[0x11B] = original_default_byte
    struct.pack_into("<H", record, 0x11C, 0xFFFF)
    struct.pack_into("<2d", record, 0x168, bounds[1], bounds[0])
    record[0x255] = 1
    return bytes(record)


def profile(record):
    """Read the class, input mode, address and constant bounds from the device record."""
    validate(len(record) == 640 and record[0] == 12 and record[0x10A] == 1 and record[0x10D] == 1 and
             record[0x10B] == 0 and record[0x11A] == 0 and record[0x112] == 0 and
             struct.unpack_from("<2H", record, 0x12C) == (0, 0) and
             struct.unpack_from("<H", record, 0x134)[0] == 0, "record is outside the local I16 keyboard profile")
    monitor, target = (struct.unpack_from("<I", record, offset)[0] for offset in (0x180, 0x258))
    validate(monitor == target and record[0x178:0x17A] == record[0x250:0x252] == b"\0W" and target < 4095,
             "record must use one common local LW address with room for a test sentinel")
    upper, lower = struct.unpack_from("<2d", record, 0x168)
    validate(-32768 <= lower <= upper <= 32767 and lower.is_integer() and upper.is_integer(),
             "the record has invalid I16 input limits")
    return target, int(lower), int(upper)


def exercise(target, record, text, action, expected):
    """Invoke normal loading, post-hit dispatch, ROM key callbacks, word store and monitor readback."""
    common = target.common
    firmware = common.firmware
    raw = (ROOT / "bin" / firmware.image).read_bytes()
    validate(digest(raw) == firmware.sha256, f"unexpected {firmware.name} image")
    cpu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    cpu.mem_map(0x80000000, 0x500000)
    cpu.mem_write(0x80020000, raw[32:])

    def invoke(entry, *args, stop=RETURN):
        cpu.reg_write(UC_ARM_REG_SP, STACK)
        cpu.reg_write(UC_ARM_REG_LR, RETURN)
        for register, argument in zip(ARGUMENT_REGISTERS, args + (0,) * (4 - len(args))):
            cpu.reg_write(register, argument)
        cpu.emu_start(entry, RETURN, count=500_000)
        validate(cpu.reg_read(UC_ARM_REG_PC) == stop, f"{firmware.name} call {entry:#x} did not reach {stop:#x}")

    def return_register(machine, _address, _size, value):
        machine.reg_write(UC_ARM_REG_R0, value() if callable(value) else value)
        machine.reg_write(UC_ARM_REG_PC, machine.reg_read(UC_ARM_REG_LR))

    if target == TARGETS[0]:
        initialized = (ROOT / "firmware_analysis/amz070w01-disasm-20261119/RW_8011383C.bin").read_bytes()
        validate(digest(initialized) == "2b87b995ce968a2551508364a388246f48343ad4f37e337d3ac921ca40ed0021",
                 "unexpected AMZ initialized data")
        cpu.mem_write(0x8011383C, initialized)
    else:
        invoke(0x80020128, 0x800FB2E8, 0x8010085C, 0x2360)
        invoke(0x800200C8, 0x8010085C, 0x800FB2E8, 0x5574)
        validate(digest(cpu.mem_read(0x800FB2E8, 0x5574)) ==
                 "2880fba2e52e80abc614fc84926459f55f2e833557307ddd866294b602e4fcd0",
                 "unexpected AMT initialized data")
        cpu.mem_write(0x8010085C, bytes(0x14EA78))

    register, lower, upper = profile(record)
    obj = firmware.object_base
    word = common.word_area + 2 * register
    initial = struct.pack("<2h", INITIAL_WORD, NEXT_WORD)
    cpu.mem_write(RECORD_BUFFER, record)
    invoke(firmware.loader, 0, 0, RECORD_BUFFER)
    expected_descriptor = obj + 0x178
    descriptor = struct.unpack("<I", cpu.mem_read(obj + 0x5A0, 4))[0]
    validate(cpu.mem_read(obj + 0x284, 1) == b"\x0C" and descriptor == expected_descriptor,
             "the loader did not create the type-12 local numeric monitor")
    cpu.mem_write(common.word_table, struct.pack("<I", WORD_POINTER))
    cpu.mem_write(WORD_POINTER, struct.pack("<I", common.word_area))
    cpu.mem_write(word, initial)
    invoke(target.monitor, 0, descriptor)
    cache = bytes(cpu.mem_read(obj + 0x184, 8))
    validate(struct.unpack("<d", cache) == (float(INITIAL_WORD),), "initial local monitor read gave an unexpected result")

    default_byte_reads, writelog, feedback, confirmed, opened = [], [], [], [], []

    def observe_read(machine, _access, address, size, _value, _data):
        if address <= obj + 0x11B < address + size:
            default_byte_reads.append(machine.reg_read(UC_ARM_REG_PC))

    def observe_write(machine, _access, address, size, value, _data):
        writelog.append((machine.reg_read(UC_ARM_REG_PC), address, size, value))

    def observe_entry(machine, _address, _size, _data):
        confirmed.append(machine.reg_read(UC_ARM_REG_R0))

    def observe_feedback(machine, address, size, _data):
        feedback.append(machine.reg_read(UC_ARM_REG_R1))
        return_register(machine, address, size, 0)

    cpu.hook_add(UC_HOOK_MEM_READ, observe_read, begin=obj + 0x108, end=obj + 0x177)
    cpu.hook_add(UC_HOOK_MEM_WRITE, observe_write, begin=word, end=word + 3)
    cpu.hook_add(UC_HOOK_CODE, lambda machine, *_: opened.append(machine.reg_read(UC_ARM_REG_R0)),
                 begin=target.opener, end=target.opener)
    cpu.hook_add(UC_HOOK_CODE, observe_entry, begin=target.confirm, end=target.confirm)
    cpu.hook_add(UC_HOOK_CODE, observe_feedback, begin=target.feedback, end=target.feedback)
    for entry in common.intercepted + target.graphics:
        cpu.hook_add(UC_HOOK_CODE, return_register, 0, begin=entry, end=entry)

    cpu.mem_write(obj + 0x286, b"\x01")  # A preceding hit test selected this object.
    invoke(common.touch, 0)
    validate(opened == [0] and cpu.mem_read(common.message + 0xE, 1) == b"\x01" and
             cpu.mem_read(common.mode, 1) == b"\x02" and
             struct.unpack("<2d", cpu.mem_read(common.limits, 16)) == (float(upper), float(lower)),
             "the type-12 touch path did not request its numeric keyboard and configured bounds")

    table = []

    def capture_table(machine, _address, _size, _data):
        table.extend(machine.reg_read(register) for register in ARGUMENT_REGISTERS[:3])
        machine.emu_stop()

    handle = cpu.hook_add(UC_HOOK_CODE, capture_table, begin=common.table_loader, end=common.table_loader)
    invoke(common.dispatcher, stop=common.table_loader)
    cpu.hook_del(handle)
    validate(table == [target.default_rom, 19, target.callback], "unexpected default numeric keyboard ROM table")
    cpu.mem_write(common.message + 0xE, b"\0")  # The interrupted UI initialization would clear the pending request.

    key_id = 0
    cpu.hook_add(UC_HOOK_CODE, return_register, lambda: key_id, begin=common.widget_id, end=common.widget_id)
    cpu.mem_write(KEY_EVENT, struct.pack("<III", 0x26, 0, 1))
    for character in text:
        key_id = KEYS[character]
        invoke(target.callback, KEY_EVENT)
    typed = struct.unpack("<I", cpu.mem_read(common.length, 4))[0]
    validate(typed == len(text) and cpu.mem_read(common.text, typed) == text.encode("ascii"),
             "numeric key mapping did not produce the test input")
    validate(not writelog and cpu.mem_read(word, 4) == initial and cpu.mem_read(obj + 0x184, 8) == cache,
             "typing modified the LW word or numeric cache before confirmation")

    feedback.clear()
    key_id = ENTER if action == "enter" else CANCEL
    invoke(target.callback, KEY_EVENT)
    if expected is None:
        validate(not confirmed and not writelog and cpu.mem_read(word, 4) == initial and
                 cpu.mem_read(obj + 0x184, 8) == cache, "Cancel or rejected Enter unexpectedly wrote a value")
        if action == "enter":
            validate(feedback == [1], "out-of-bounds value did not signal the rejected numeric input")
    else:
        validate(confirmed == [0] and writelog == [(target.local_store, word, 2, expected & 0xFFFF)] and
                 cpu.mem_read(word, 4) == struct.pack("<2h", expected, NEXT_WORD),
                 "accepted Enter did not write exactly one signed word")
        invoke(target.monitor, 0, descriptor)
        validate(struct.unpack("<d", cpu.mem_read(obj + 0x184, 8)) == (float(expected),),
                 "post-write local monitor readback differs from the accepted I16 value")

    return {"typed": text, "action": action, "word": INITIAL_WORD if expected is None else expected,
            "wroteWord": expected is not None, "rejectFeedback": action == "enter" and expected is None,
            "nextWordUnchanged": True, "offset11BReads": [f"{pc:#x}" for pc in default_byte_reads]}


def check_record(record):
    """Test the original numerical range, both limits and immediately out-of-range entries."""
    register, lower, upper = profile(record)
    cases = [(str(lower), "enter", lower), (str(upper), "enter", upper),
             (str(lower - 1), "enter", None), (str(upper + 1), "enter", None), ("123", "cancel", None)]
    cases.extend((str(number), "enter", number if lower <= number <= upper else None) for number in (123, -10))
    cases = list(dict.fromkeys(cases))
    return {"recordSha256": digest(record), "register": f"LW{register}", "inputBounds": [lower, upper],
            "offset11B": record[0x11B],
            "results": {target.common.firmware.name: [exercise(target, record, *case) for case in cases]
                        for target in TARGETS}}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--record", type=Path, action="append", default=[])
    parser.add_argument("--receipt", type=Path)
    args = parser.parse_args()
    original = git_blob(ORIGINAL_DIRECTORY, "ControlPara.dat")
    report = {"scope": "stock ARM type-12 post-hit touch, ROM keyboard selection, key callback, I16 store and monitor",
              "physicalDeviceAccessed": False,
              "firmwareSha256": {target.common.firmware.name: target.common.firmware.sha256 for target in TARGETS},
              "frozenV51": check_record(original),
              "independentNarrowBounds": {str(bit): check_record(generated_record(321, (-10, 140), bit))
                                          for bit in (0, 1)},
              "additionalRecords": [check_record(path.read_bytes()) for path in args.record]}
    rendered = json.dumps(report, ensure_ascii=False, indent=2) + "\n"
    if args.receipt:
        with args.receipt.open("x", encoding="utf8") as output:
            output.write(rendered)
    else:
        print(rendered, end="")


if __name__ == "__main__":
    main()
