"""Check separate monitor and keyboard LW addresses with two stock V122 ARM runtimes."""
# 20261129-7 add
import argparse
from dataclasses import dataclass
import json
from pathlib import Path
import struct

from unicorn import Uc, UC_ARCH_ARM, UC_HOOK_CODE, UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE, UC_MODE_ARM
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_SP

from verify_native_ascii_default_input import (
    ALPHABET, ENTER as ASCII_ENTER, KEYBOARDS, KEY_EVENT, Keyboard,
    exercise as exercise_same_ascii, input_record, validate,
)
from verify_native_ascii_read_runtime import ARGUMENT_REGISTERS, RECORD_BUFFER, RETURN, STACK, WORD_POINTER, digest
from verify_native_drawing_drafts import ROOT
from verify_native_number_default_input import KEYS, TARGETS, NumericKeyboard, generated_record
from verify_native_number_read_runtime import DISPLAY_HOOKS


@dataclass(frozen=True)
class Panel:
    keyboard: Keyboard
    number: NumericKeyboard
    number_draw: int
    number_text: int
    number_graphics: tuple[int, ...]
    number_same_flag_read: int
    ascii_same_flag_read: int
    ascii_draw_flag_read: int
    ascii_no_text: int


PANELS = (
    Panel(KEYBOARDS[0], TARGETS[0], 0x80031450, 0x8033BE08, tuple(DISPLAY_HOOKS),
          0x8003824C, 0x80023134, 0x80074BFC, 0x80074C04),
    Panel(KEYBOARDS[1], TARGETS[1], 0x8003071C, 0x80219B48,
          (0x8007B7C0, 0x8002B42C, 0x8002B270, 0x8002A16C, 0x8002A1E0, 0x8002A1AC, 0x8002A068,
           0x8002A224, 0x800474AC, 0x8008AB80, 0x8003C55C),
          0x80035F8C, 0x80023098, 0x8006ED20, 0x8006ED28),
)

MONITOR_LW, INPUT_LW = 0, 37
WORD_SENTINEL = b"\x5A\xA5"
NUMBER_MONITOR, NUMBER_INPUT = 17, -6
ASCII_MONITOR, ASCII_INPUT = b"READ\0\0", b"INPUT\0"


def split_record(family):
    """Encode the variable under test without copying the original ControlPara.dat."""
    if family == "ascii":
        record = bytearray(input_record(5))
        record[0x10C] = 0
        struct.pack_into("<I", record, 0x140, MONITOR_LW)
        struct.pack_into("<I", record, 0x1AC, INPUT_LW)
    else:
        record = bytearray(generated_record(MONITOR_LW, (-10, 140), 0))
        record[0x10D] = 0
        struct.pack_into("<I", record, 0x258, INPUT_LW)
    return bytes(record)


def setup(keyboard):
    """Load and initialize the exact stock code for an independent ARM run."""
    firmware = keyboard.firmware
    raw = (ROOT / "bin" / firmware.image).read_bytes()
    validate(digest(raw) == firmware.sha256, f"unexpected {firmware.name} image")
    cpu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    cpu.mem_map(0x80000000, 0x500000)
    cpu.mem_write(0x80020000, raw[32:])

    def invoke(address, *args, stop=RETURN):
        cpu.reg_write(UC_ARM_REG_SP, STACK)
        cpu.reg_write(UC_ARM_REG_LR, RETURN)
        for register, argument in zip(ARGUMENT_REGISTERS, args + (0,) * (4 - len(args))):
            cpu.reg_write(register, argument)
        cpu.emu_start(address, RETURN, count=500_000)
        validate(cpu.reg_read(UC_ARM_REG_PC) == stop, f"{firmware.name} call {address:#x} did not reach {stop:#x}")

    def stub(address, result=0):
        def return_value(machine, _address, _size, value):
            machine.reg_write(UC_ARM_REG_R0, value() if callable(value) else value)
            machine.reg_write(UC_ARM_REG_PC, machine.reg_read(UC_ARM_REG_LR))

        cpu.hook_add(UC_HOOK_CODE, return_value, result, begin=address, end=address)

    if keyboard == KEYBOARDS[0]:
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
    cpu.mem_write(keyboard.word_table, struct.pack("<I", WORD_POINTER))
    cpu.mem_write(WORD_POINTER, struct.pack("<I", keyboard.word_area))
    for graphics in keyboard.intercepted:
        stub(graphics)
    return cpu, invoke, stub


def exercise(panel, record, text, confirm, valid):
    """Test open, character callbacks, confirmation, visible text path and unchanged neighbors."""
    validate(len(record) == 640 and record[0] in (12, 16), "expected a complete numeric or ASCII control")
    is_ascii = record[0] == 16
    keyboard, number = panel.keyboard, panel.number
    firmware = keyboard.firmware
    cpu, invoke, stub = setup(keyboard)
    obj = firmware.object_base
    width = 6 if is_ascii else 2
    monitor_value = ASCII_MONITOR if is_ascii else struct.pack("<h", NUMBER_MONITOR)
    old_input = ASCII_INPUT if is_ascii else struct.pack("<h", NUMBER_INPUT)
    monitor_descriptor, input_descriptor = (0x138, 0x1A4) if is_ascii else (0x178, 0x250)
    monitor_lw, input_lw = (struct.unpack_from("<I", record, base + 8)[0] for base in (monitor_descriptor, input_descriptor))
    monitor = keyboard.word_area + 2 * monitor_lw
    destination = keyboard.word_area + 2 * input_lw
    lower_address, higher_address = sorted((monitor, destination))
    monitor_cache = obj + (0x28B if is_ascii else 0x184)
    monitor_bytes = monitor_value if is_ascii else struct.pack("<d", NUMBER_MONITOR)
    cache_size = len(monitor_bytes)
    same_flag = 0x10C if is_ascii else 0x10D

    validate(record[0x10A] == 1 and
             record[same_flag] == 0 and
             record[0x110 if is_ascii else 0x112] == 0 and
             record[0x118 if is_ascii else 0x11A] == 0 and
             record[monitor_descriptor:monitor_descriptor + 2] == record[input_descriptor:input_descriptor + 2] == b"\0W" and
             max(input_lw, monitor_lw) + width // 2 < 4096 and input_lw > 0 and higher_address - lower_address > width + 2,
             "this fixture requires distinct local LW spans with room for neighboring sentinel words")
    if is_ascii:
        validate(record[0x10D] == 0 and struct.unpack_from("<H", record, 0x12A)[0] == 5,
                 "the ASCII fixture must use five un-swapped characters")
        resource = [keyboard.default_table, 34, keyboard.event_callback]
        final_id, cancel_id = 0x94A, 0x949
        mode, request = 5, 0xF
        key_ids = {chr(character): 0x92C + index for index, character in enumerate(ALPHABET)}
        limit_values = (5.0, 0.0)
        expected_write = text.encode("ascii").ljust(width, b"\0")
    else:
        validate(struct.unpack_from("<2H", record, 0x12C) == (0, 0), "the numeric fixture must use I16 integers")
        resource = [number.default_rom, 19, number.callback]
        final_id, cancel_id = 0x93C, 0x93B
        mode, request = 2, 0xE
        key_ids = KEYS
        limit_values = struct.unpack_from("<2d", record, 0x168)
        expected_write = struct.pack("<h", int(text)) if valid else b""
        for graphics in number.graphics:
            stub(graphics)
        stub(number.feedback)
        for graphics in panel.number_graphics:
            if graphics != firmware.graphics_calls["text"]:
                stub(graphics)

    cpu.mem_write(RECORD_BUFFER, record)
    invoke(firmware.loader, 0, 0, RECORD_BUFFER)
    validate(cpu.mem_read(obj + 0x284, 1) == record[:1] and
             struct.unpack("<I", cpu.mem_read(obj + 0x5A0, 4))[0] == obj + monitor_descriptor,
             "the firmware loader did not register the expected local descriptor")
    cpu.mem_write(monitor, monitor_value + WORD_SENTINEL)
    cpu.mem_write(destination - 2, WORD_SENTINEL + old_input + WORD_SENTINEL)
    descriptor_reads = {"monitor": [], "input": []}

    def observe_descriptor(machine, _access, address, size, _value, _data):
        for name, offset in (("monitor", monitor_descriptor), ("input", input_descriptor)):
            if address <= obj + offset + 3 < address + size:
                descriptor_reads[name].append(machine.reg_read(UC_ARM_REG_PC))

    cpu.hook_add(UC_HOOK_MEM_READ, observe_descriptor, begin=obj + monitor_descriptor, end=obj + input_descriptor + 0x23)

    def poll_monitor():
        if is_ascii:
            cpu.mem_write(firmware.current_page + 0x1E, b"\x01")
            cpu.mem_write(firmware.current_page + 0x1C, b"\x00")
            invoke(firmware.local_poll)
        else:
            invoke(number.monitor, 0, obj + monitor_descriptor)
        validate(cpu.mem_read(monitor_cache, cache_size) == monitor_bytes, "the monitor cache changed")

    poll_monitor()
    initial_text_reads, writes, selected, flag_reads = [], [], [], []

    def observe_lw_read(machine, _access, address, size, _value, _data):
        if monitor <= address < monitor + width or destination <= address < destination + width:
            initial_text_reads.append((machine.reg_read(UC_ARM_REG_PC), address, size))

    def observe_lw_write(machine, _access, address, size, value, _data):
        writes.append((machine.reg_read(UC_ARM_REG_PC), address, size, value))

    def observe_same_flag(machine, _access, address, size, _value, _data):
        if address <= obj + same_flag < address + size:
            flag_reads.append(machine.reg_read(UC_ARM_REG_PC))

    def capture_resource(machine, _address, _size, _data):
        selected.extend(machine.reg_read(register) for register in ARGUMENT_REGISTERS[:3])
        machine.emu_stop()

    # Leave distinct live LW data, monitor cache, and leftover keyboard characters before opening.
    cpu.mem_write(keyboard.text, b"STALE\0")
    cpu.mem_write(keyboard.length, struct.pack("<I", 5))
    cpu.mem_write(obj + 0x286, b"\x01")
    read_hook = cpu.hook_add(UC_HOOK_MEM_READ, observe_lw_read, begin=lower_address, end=higher_address + width - 1)
    cpu.hook_add(UC_HOOK_MEM_READ, observe_same_flag, begin=obj + 0x108, end=obj + 0x10F)
    cpu.hook_add(UC_HOOK_MEM_WRITE, observe_lw_write, begin=lower_address - 2, end=higher_address + width + 1)
    invoke(keyboard.touch, 0)
    validate(cpu.mem_read(keyboard.message + request, 1)[0] == 1 and cpu.mem_read(keyboard.mode, 1)[0] == mode and
             struct.unpack("<2d", cpu.mem_read(keyboard.limits, 16)) == limit_values, "the touch did not request the default keyboard")
    hook = cpu.hook_add(UC_HOOK_CODE, capture_resource, begin=keyboard.table_loader, end=keyboard.table_loader)
    invoke(keyboard.dispatcher, stop=keyboard.table_loader)
    cpu.hook_del(hook)
    cpu.hook_del(read_hook)
    validate(selected == resource and not initial_text_reads and
             cpu.mem_read(keyboard.length, 4) == b"\0" * 4 and cpu.mem_read(keyboard.text, 6) == b"\0" * 6,
             "keyboard initialization did not start with an empty buffer")
    cpu.mem_write(keyboard.message + request, b"\0")  # The intercepted UI initialization clears the request.

    current_key = 0
    stub(keyboard.widget_id, lambda: current_key)
    cpu.mem_write(KEY_EVENT, struct.pack("<III", 0x26, 0, 1))
    for character in text:
        current_key = key_ids[character]
        invoke(resource[2], KEY_EVENT)
    validate(struct.unpack("<I", cpu.mem_read(keyboard.length, 4))[0] == len(text) and
             cpu.mem_read(keyboard.text, len(text)) == text.encode("ascii") and not writes,
             "editing should only modify the keyboard buffer")
    current_key = final_id if confirm else cancel_id
    invoke(resource[2], KEY_EVENT)

    should_write = confirm and valid
    expected = expected_write if should_write else old_input
    validate(cpu.mem_read(destination - 2, width + 4) == WORD_SENTINEL + expected + WORD_SENTINEL and
             cpu.mem_read(monitor, width + 2) == monitor_value + WORD_SENTINEL and
             cpu.mem_read(monitor_cache, cache_size) == monitor_bytes, "a target neighbor or monitor value changed")
    if should_write:
        validate((panel.ascii_same_flag_read if is_ascii else panel.number_same_flag_read) in flag_reads,
                 "accepted input did not consult the monitor-link flag")
        actual_stores = [(address, size) for _, address, size, _ in writes]
        validate(actual_stores == [(destination + index, 2) for index in range(0, width, 2)],
                 "the confirmation did not perform exactly the expected local word writes")
        if is_ascii:
            validate(cpu.mem_read(obj + 0x38B, width) == expected_write, "ASCII input cache did not follow the separate write")
    else:
        validate(not writes, "Cancel or rejected input wrote a local word")
    poll_monitor()

    rendered, guard = [], []

    def observe_text(machine, _address, _size, _data):
        pointer = machine.reg_read(UC_ARM_REG_R1)
        if pointer == panel.number_text:
            rendered.append(bytes(machine.mem_read(pointer, 16)).split(b"\0", 1)[0].decode("ascii"))
        machine.reg_write(UC_ARM_REG_PC, machine.reg_read(UC_ARM_REG_LR))

    if is_ascii:
        cpu.hook_add(UC_HOOK_CODE, lambda machine, *_: guard.append(True), begin=panel.ascii_no_text, end=panel.ascii_no_text)
        cpu.hook_add(UC_HOOK_CODE, lambda machine, *_: rendered.append("prepared"),
                     begin=firmware.text_ready, end=firmware.text_ready)
        invoke(firmware.text_renderer, 0)
        validate(guard == [True] and not rendered and panel.ascii_draw_flag_read in flag_reads,
                 "ASCII split renderer did not take the native no-text branch")
    else:
        graphics = firmware.graphics_calls["text"]
        cpu.hook_add(UC_HOOK_CODE, observe_text, begin=graphics, end=graphics)
        invoke(panel.number_draw, 0, 1)
        validate(rendered and set(rendered) == {str(NUMBER_MONITOR)}, "numeric monitor drew the wrong live value")

    return {"typed": text, "action": "enter" if confirm else "cancel", "writtenWords": len(writes),
            "outputHex": expected.hex(), "monitorHex": monitor_value.hex(), "monitoredCacheMatchesLW": True,
            "monitorText": rendered[0] if rendered else None, "initialKeyboardText": "",
            "bothNeighborWordsUnchanged": True, "sameFlagConsumers": [f"{pc:#x}" for pc in sorted(set(flag_reads))],
            "descriptorByte3Consumers": {name: [f"{pc:#x}" for pc in sorted(set(items))]
                                         for name, items in descriptor_reads.items()}}


def cases_for(record):
    """Select accepted, cancelled and outside-limit keyboard input for the observed profile."""
    if record[0] == 16:
        return [("XYZ", True, True), ("ABC", False, False), ("ABCDEF", True, False)]
    maximum, minimum = struct.unpack_from("<2d", record, 0x168)
    tests = [("123", True, minimum <= 123 <= maximum), ("22", False, False),
             (str(int(minimum) - 1), True, False), (str(int(maximum) + 1), True, False)]
    return tests


def summarize(record):
    """Retain evaluated addresses and exact record identity for each firmware."""
    validate(len(record) == 640 and record[0] in (12, 16), "expected a complete numeric or ASCII control")
    monitor, target = (0x138, 0x1A4) if record[0] == 16 else (0x178, 0x250)
    return {"recordSha256": digest(record), "controlType": record[0],
            "monitor": f"LW{struct.unpack_from('<I', record, monitor + 8)[0]}",
            "input": f"LW{struct.unpack_from('<I', record, target + 8)[0]}",
            "descriptorByte3": {"monitor": record[monitor + 3], "input": record[target + 3]},
            "targets": {panel.keyboard.firmware.name: [exercise(panel, record, *case) for case in cases_for(record)]
                        for panel in PANELS}}


def check_ascii_descriptor_byte3(record, same_address):
    """Vary only the input descriptor byte while keeping the actual original fixture intact."""
    rows = {}
    for setting in (0, 3, 8):
        trial = bytearray(record)
        trial[0x1A7] = setting
        changed = bytes(trial)
        rows[str(setting)] = {panel.keyboard.firmware.name: (
            exercise_same_ascii(panel.keyboard, changed, b"XYZ", ASCII_ENTER, b"XYZ\0\0\0")
            if same_address else exercise(panel, changed, "XYZ", True, True)
        ) for panel in PANELS}
    validate(rows["0"] == rows["3"] == rows["8"], "ASCII local writes depended on input descriptor byte +3")
    return {"originalSha256": digest(record), "originalDescriptorByte3": record[0x1A7], "results": rows}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--record", type=Path, action="append", default=[])
    parser.add_argument("--ascii-byte3-originals", nargs=2, type=Path, metavar=("SPLIT_RECORD", "SAME_RECORD"))
    parser.add_argument("--receipt", type=Path)
    args = parser.parse_args()
    report = {"scope": "stock ARM keyboard and ordinary display logic with graphical calls intercepted",
              "physicalDeviceAccessed": False,
              "firmwareSha256": {panel.keyboard.firmware.name: panel.keyboard.firmware.sha256 for panel in PANELS},
              "independentRecords": {family: summarize(split_record(family)) for family in ("number", "ascii")},
              "recordInputs": [summarize(path.read_bytes()) for path in args.record]}
    if args.ascii_byte3_originals:
        report["asciiInputDescriptorByte3"] = {
            label: check_ascii_descriptor_byte3(path.read_bytes(), label == "same")
            for label, path in zip(("split", "same"), args.ascii_byte3_originals)
        }
    rendered = json.dumps(report, ensure_ascii=False, indent=2) + "\n"
    if args.receipt:
        with args.receipt.open("x", encoding="utf8") as output:
            output.write(rendered)
    else:
        print(rendered, end="")


if __name__ == "__main__":
    main()
