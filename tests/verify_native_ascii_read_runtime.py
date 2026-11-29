"""Check an independently encoded, local, read-only V122 ASCII display in two stock ARM images."""
# 20261129-2 add
import argparse
from dataclasses import dataclass
import hashlib
import json
from pathlib import Path
import struct
import tempfile

from unicorn import Uc, UC_ARCH_ARM, UC_HOOK_CODE, UC_MODE_ARM
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_SP

from verify_amz_local_page_io import layout, value
from verify_native_drawing_drafts import ROOT, git_blob, objects, run


ARCHIVE = "docs/stage4-evidence/ascii/native/compiled"
ARGUMENT_REGISTERS = (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3)
RECORD_BUFFER, WORD_POINTER, WORD_BUFFER = 0x804B0000, 0x804B1000, 0x804C1000
STACK, RETURN = 0x804EF000, 0x804FF000
GEOMETRY = (160, 120, 200, 100)
LOCAL_BYTES = b"ABCDEF"


@dataclass(frozen=True)
class Firmware:
    name: str
    image: str
    sha256: str
    object_base: int
    loader: int
    local_poll: int
    current_page: int
    word_pointer_literal: int
    text_renderer: int
    text_buffer_literal: int
    text_ready: int
    graphics_calls: dict[str, int]


FIRMWARE = (
    Firmware("AMZ070W01", "AMZ070W01.bin", "7f625b7a967c1ecc0ff5db1fba4d6ed68cb1d9474216e87009395f1d53a88db5",
             0x8019C5E4, 0x800AA6BC, 0x8007DE80, 0x801F881C, 0x8007E4AC, 0x80074BD8, 0x80074E24, 0x80074CAC,
             {"background": 0x80047640, "font_size": 0x8002B56C, "font": 0x8003922C, "text": 0x8002A2AC,
              "color": 0x8002A320, "alignment": 0x8002A2EC}),
    Firmware("AMT070W124-L800X480R", "AMT070W124-L800X480R.bin",
             "74d510f150dc8edadf8e967bdb3c00ca5790ca68b9da6f906125a5234a485c24",
             0x80146B34, 0x8009AA08, 0x80077EE0, 0x8016AD54, 0x8007850C, 0x8006ECFC, 0x8006EF48, 0x8006EDD0,
             {"background": 0x800441F0, "font_size": 0x8002B42C, "font": 0x80036F38, "text": 0x8002A16C,
              "color": 0x8002A1E0, "alignment": 0x8002A1AC}),
)


def digest(data):
    """Bind the receipt to the exact input or generated record."""
    return hashlib.sha256(data).hexdigest()


def reference(variant, name):
    """Read an original artifact from the frozen vendor evidence."""
    return git_blob(f"{ARCHIVE}/ascii-{variant}-r1", name)


def read_only_record(address, count, swap, font=0, color=0, geometry=GEOMETRY):
    """Write active record fields from parameters without using vendor record bytes."""
    record = bytearray(640)
    record[0] = 0x10
    struct.pack_into("<4HII", record, 4, *geometry, 0, 2 * geometry[2] * geometry[3])
    record[0x10C] = 1
    record[0x10D] = swap
    struct.pack_into("<H", record, 0x10E, 1)  # Center.
    struct.pack_into("<4H", record, 0x11C, *geometry)
    struct.pack_into("<HH", record, 0x128, font, count)
    struct.pack_into("<II", record, 0x130, color, 0xFFA0A0)
    record[0x139] = ord("W")
    struct.pack_into("<I", record, 0x140, address)
    record[0x1A9] = 1  # Skip the dormant input descriptor in the local poll.
    return bytes(record)


def simulate(firmware, record, local_bytes=LOCAL_BYTES, poll_blocked=False):
    """Run normal loading, local polling, and text preparation with graphics calls intercepted."""
    raw = (ROOT / "bin" / firmware.image).read_bytes()
    if digest(raw) != firmware.sha256 or len(record) != 640:
        raise ValueError("unexpected firmware or record revision")
    cpu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    cpu.mem_map(0x80000000, 0x500000)
    cpu.mem_write(0x80020000, raw[32:])
    if firmware.name == "AMZ070W01":
        initialized = (ROOT / "firmware_analysis/amz070w01-disasm-20261119/RW_8011383C.bin").read_bytes()
        if digest(initialized) != "2b87b995ce968a2551508364a388246f48343ad4f37e337d3ac921ca40ed0021":
            raise ValueError("unexpected AMZ initialized data")
        cpu.mem_write(0x8011383C, initialized)

    def read_word(address):
        return struct.unpack("<I", cpu.mem_read(address, 4))[0]

    def write_word(address, value):
        cpu.mem_write(address, struct.pack("<I", value))

    def invoke(entry, *args):
        cpu.reg_write(UC_ARM_REG_SP, STACK)
        cpu.reg_write(UC_ARM_REG_LR, RETURN)
        for register, value in zip(ARGUMENT_REGISTERS, args + (0,) * (4 - len(args))):
            cpu.reg_write(register, value)
        cpu.emu_start(entry, RETURN, timeout=1_000_000, count=25_000)
        if cpu.reg_read(UC_ARM_REG_PC) != RETURN:
            raise ValueError(f"firmware routine {entry:#x} did not return")

    obj = firmware.object_base
    cpu.mem_write(RECORD_BUFFER, record)
    invoke(firmware.loader, 0, 0, RECORD_BUFFER)
    if (cpu.mem_read(obj + 0x284, 1) != b"\x10" or cpu.mem_read(obj + 0x13B, 1) != b"@" or
        cpu.mem_read(obj + 0x28A, 1) != b"\x0a" or read_word(obj + 0x5A0) != obj + 0x138):
        raise ValueError("ASCII loader did not register the expected local monitor descriptor")
    cpu.mem_write(firmware.current_page + 0x1E, b"\x01")
    cpu.mem_write(firmware.current_page + 0x1C, b"\x00")
    write_word(read_word(firmware.word_pointer_literal), WORD_POINTER)
    write_word(WORD_POINTER, WORD_BUFFER)
    local_word = struct.unpack_from("<I", record, 0x140)[0]
    count = struct.unpack_from("<H", record, 0x12A)[0]
    if len(local_bytes) != (count + 1) // 2 * 2:
        raise ValueError("test input does not cover exactly the entire LW span")
    cpu.mem_write(WORD_BUFFER + local_word * 2, local_bytes)
    invoke(firmware.local_poll)
    cache = cpu.mem_read(obj + 0x28B, len(local_bytes))
    if poll_blocked:
        if any(cache):
            raise ValueError(f"{firmware.name} read LW{local_word} past its start-address check")
        return {"localPollBlocked": True}
    if cache != local_bytes:
        raise ValueError(f"{firmware.name} local poll did not fetch the expected bytes at LW{local_word}")

    observations = {}

    def capture_text(cpu, _address, _size, _data):
        buffer = cpu.mem_read(read_word(firmware.text_buffer_literal), 256)
        observations["text"] = bytes(buffer).split(b"\x00", 1)[0].decode("ascii")

    def capture_graphics(cpu, _address, _size, name):
        observations[name] = tuple(cpu.reg_read(reg) for reg in ARGUMENT_REGISTERS)
        cpu.reg_write(UC_ARM_REG_PC, cpu.reg_read(UC_ARM_REG_LR))

    cpu.hook_add(UC_HOOK_CODE, capture_text, begin=firmware.text_ready, end=firmware.text_ready)
    for name, entry in firmware.graphics_calls.items():
        cpu.hook_add(UC_HOOK_CODE, capture_graphics, name + "_args", begin=entry, end=entry)
    invoke(firmware.text_renderer, 0)

    if observations["background_args"][:3] != (0, 0, 0):
        raise ValueError("ASCII renderer did not select the expected frame")
    return {"text": observations["text"], "font": observations["font_args"][:3],
            "colorWord": observations["color_args"][2], "alignmentFlags": observations["alignment_args"][1]}


def audit_import(executable):
    """Record the historical import's unresolved swap option without treating a corrected importer as a failure."""
    with tempfile.TemporaryDirectory(dir=ROOT / "build") as scratch:
        work = Path(scratch)
        source, model = work / "input.sm", work / "state.ksp"
        source_bytes = reference("default", "input-native.sm")
        source.write_bytes(source_bytes)
        source_swap = bool(value(source_bytes, layout(executable, work, source), "object[0].display.22"))
        run(executable, work, "--migrate-project", source, model)
        control, = objects(json.loads(model.read_bytes()))
        imported = control["asciiDisplay"]
        original_swap = bool(reference("default", "ControlPara.dat")[0x10D])
        if source_swap != original_swap:
            raise ValueError("frozen ASCII source and compiled record disagree on swap bytes")
        return {"sourceSha256": digest(source_bytes), "executableSha256": digest(executable.read_bytes()),
                "allowInput": imported["common"]["allowInput"], "originalSourceSwapBytes": source_swap,
                "importedSwapBytes": imported["swapBytes"],
                "nativeRecordSwapBytes": original_swap, "swapDiffers": imported["swapBytes"] != original_swap}


def check_compilers(executables):
    """Feed actual ordinary and media outputs into the two stock firmware readers."""
    source = ROOT / "tests/fixtures/native-source/data-display/ascii-amz-v51.sm"
    source_hash = digest(source.read_bytes())
    rows = []
    with tempfile.TemporaryDirectory(prefix="ascii-compiler-", dir=ROOT / "build") as scratch:
        work = Path(scratch)
        for executable in executables:
            assert not audit_import(executable)["swapDiffers"]
            for mode in ("--compile-project", "--compile-native-media-parts"):
                output = work / str(len(rows))
                run(executable, work, mode, source, output)
                record = (output / "ControlPara.dat").read_bytes()
                assert record[0x10a] == 0 and record[0x10d] == 0
                observations = {image.name: simulate(image, record) for image in FIRMWARE}
                assert all(result == {"text": "ABCDE", "font": (0, 0, 0), "colorWord": 0,
                                      "alignmentFlags": 14} for result in observations.values())
                rows.append({"sourceSha256": source_hash, "exeSha256": digest(executable.read_bytes()),
                             "entry": mode, "recordSha256": digest(record), "targetResults": observations})
        assert digest(source.read_bytes()) == source_hash
    assert len({row["recordSha256"] for row in rows}) == 1
    return rows


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", type=lambda path: Path(path).resolve())
    parser.add_argument("--compiled-exe", type=lambda path: Path(path).resolve(), action="append", default=[])
    parser.add_argument("--receipt", type=Path)
    arguments = parser.parse_args()
    cases = {
        "native_default": (reference("default", "ControlPara.dat"), "ABCDE", 0, 0),
        "native_bilingual": (reference("bilingual-style24", "ControlPara.dat"), "ABCDE", 1, 0),
        "read_only_lw0": (read_only_record(0, 5, False), "ABCDE", 0, 0),
        "read_only_lw321": (read_only_record(321, 5, False), "ABCDE", 0, 0),
        "read_only_swap_odd": (read_only_record(321, 5, True, 1, 0x123456, (31, 44, 236, 97)), "BADC", 1, 0x123456),
        "read_only_swap_even": (read_only_record(321, 6, True), "BADCFE", 0, 0),
    }
    long_input = b"AB" * 127 + b"YZ"
    long_cases = {
        "read_only_255": (read_only_record(3968, 255, False), "AB" * 127 + "Y", 0, 0),
        "read_only_255_swapped": (read_only_record(3968, 255, True), "BA" * 127, 0, 0),
        "read_only_256": (read_only_record(3968, 256, False), "AB" * 127 + "Y", 0, 0),
        "read_only_256_swapped": (read_only_record(3968, 256, True), "BA" * 127, 0, 0),
    }
    report = {"scope": "stock ARM loader, local LW poll and text preparation; graphics APIs intercepted",
              "hardwareAccessed": False, "cases": {}}
    for name, (record, text, font, color) in (cases | long_cases).items():
        expected = {"text": text, "font": (0, font, 0), "colorWord": color, "alignmentFlags": 14}
        local_input = long_input if name in long_cases else LOCAL_BYTES
        observations = {image.name: simulate(image, record, local_input) for image in FIRMWARE}
        if any(actual != expected for actual in observations.values()):
            raise ValueError(f"ASCII case {name} differs from {expected}: {observations}")
        report["cases"][name] = {"sha256": digest(record), "targetResults": observations}
    report["firmwareSha256"] = {image.name: image.sha256 for image in FIRMWARE}
    amz, amt = FIRMWARE
    amz_range = simulate(amz, read_only_record(65408, 256, False), long_input)
    if amz_range["text"] != "AB" * 127 + "Y":
        raise ValueError("AMZ did not poll its upper 128-word span")
    report["addressBoundaryProbes"] = {
        "amz_last_128_words": {"start": 65408, "textLength": len(amz_range["text"])},
        "amz_start_65536": simulate(amz, read_only_record(65536, 5, False), poll_blocked=True),
        "amt_start_4097": simulate(amt, read_only_record(4097, 5, False), poll_blocked=True),
    }
    if arguments.exe:
        report["sourceImport"] = audit_import(arguments.exe)
    if arguments.compiled_exe:
        report["emittedCompilerRecords"] = check_compilers(arguments.compiled_exe)
    rendered = json.dumps(report, ensure_ascii=False, indent=2) + "\n"
    if arguments.receipt:
        with arguments.receipt.open("x", encoding="utf8") as output:
            output.write(rendered)
    else:
        print(rendered, end="")


if __name__ == "__main__":
    main()
