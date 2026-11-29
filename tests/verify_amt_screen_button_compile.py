"""Verify the frozen AMT single-page screen button through both compile paths and ARM dispatch."""
# 20261129-19 add
import argparse
from copy import deepcopy
import io
import json
from pathlib import Path
import struct
import subprocess
from tempfile import TemporaryDirectory
from zipfile import ZipFile
import zlib

from unicorn import UC_HOOK_CODE, UC_HOOK_MEM_WRITE
from unicorn.arm_const import UC_ARM_REG_PC

from verify_amz_firmware_page_images import firmware_frame
from verify_native_bar_chart_runtime import decoder_image
from verify_native_drawing_drafts import ROOT, run
from verify_native_local_split_input import PANELS, RECORD_BUFFER, setup
from verify_native_screen_button_control import DEFINED, digest

REVISION = "7b525fea"
REFERENCE = "docs/stage4-evidence/screen-button/physical/screen-button-lifecycle-r1/compiled/physical-native-reference"
SOURCE_SHA = "a993e8e599292fdff38fd1d1c878c70ef5864ea4effdd41bc3f05ea24e7b5150"
KNS_SHA = "c6ea841a438fca12cf596aca3534791e54e369418b853f340391c0c1b8c25cd6"
PAGE_TABLE = 0x8016BFA8
DISPATCH = 0x8007F13C
NAVIGATION = 0x80079B80
ACTIVE_WRITE = 0x80079D18
PREVIOUS_WRITE = 0x80079C54
LEVEL_WRITE = 0x80079C1C
SYSTEM_READS = (2, 3, 4, 8, 0x14, 0x15, 0x16, 2172, 2173, 2174, 2175)
DISPLAY_STUBS = {
    0x8003A5C4: "sound",
    0x8009A0D4: "report new authorization level",
    0x80074830: "notification or macro service",
    0x8007EF90: "leave current page service",
    0x8003A038: "graphics service",
    0x80039FF8: "graphics service",
    0x8006A678: "transition-time NAND reload",
    0x800325C4: "graphics service",
    0x80079B14: "post-page services",
    0x80074658: "run target-page post-transition control actions",
    0x8005FE94: "temporary state cleanup",
}


def blob(name):
    """Read one unchanged blob from the historical vendor evidence."""
    return subprocess.check_output(["git", "show", f"{REVISION}:{REFERENCE}/{name}"], cwd=ROOT)


def emulate(parts, expected_level, action_override=None):
    """Load an actual DAT record and dispatch a simulated accepted click through the original AMT ARM code."""
    keyboard = PANELS[1].keyboard
    firmware = keyboard.firmware
    cpu, invoke, stub = setup(keyboard)
    record = bytearray(parts["ControlPara.dat"])
    if action_override is not None:
        struct.pack_into("<I", record, 0x118, action_override)
        record[0x10D] = 0
    cpu.mem_write(RECORD_BUFFER, bytes(record))
    invoke(firmware.loader, 0, 0, RECORD_BUFFER)
    assert cpu.mem_read(firmware.object_base + 0x284, 1)[0] == 10
    assert cpu.mem_read(firmware.object_base + 0x106, 1)[0] == 2
    cpu.mem_write(PAGE_TABLE, parts["SheetPara.dat"])
    cpu.mem_write(firmware.current_page, parts["SysPara.dat"][:100])
    cpu.mem_write(firmware.current_page + 0x16, b"\x07")
    cpu.mem_write(firmware.current_page + 0x22, b"\x00")
    # The operator's accepted release and expired timer are supplied as ordinary UI inputs.
    cpu.mem_write(firmware.object_base + 0x286, b"\x01")
    stub(0x80054ED0, 0)
    stub(0x8005434C, 1)
    for address in DISPLAY_STUBS:
        stub(address)
    calls, writes = [], []

    def capture_navigation(machine, address, size, context):
        """Record the exact transition branch without modifying its instructions."""
        calls.append(address)

    def capture_state(machine, access, address, size, value, context):
        """Record the actual page/level stores and their program counters."""
        if address in (firmware.current_page + 0x15, firmware.current_page + 0x16, firmware.current_page + 0x22):
            writes.append((machine.reg_read(UC_ARM_REG_PC), address - firmware.current_page, size, value))

    cpu.hook_add(UC_HOOK_CODE, capture_navigation, begin=NAVIGATION, end=NAVIGATION)
    cpu.hook_add(UC_HOOK_MEM_WRITE, capture_state, begin=firmware.current_page + 0x15, end=firmware.current_page + 0x22)
    invoke(DISPATCH, 0)
    assert calls == [NAVIGATION]
    expected = [(PREVIOUS_WRITE, 0x22, 1, 0), (ACTIVE_WRITE, 0x15, 1, 0)]
    if action_override is None:
        expected.insert(0, (LEVEL_WRITE, 0x16, 1, 1))
    assert writes == expected, (writes, expected)
    assert list(cpu.mem_read(firmware.current_page + 0x15, 2)) == [0, expected_level]
    return {"newLevel": expected_level, "activePage": 0, "writes": [[hex(pc), offset, size, value]
                          for pc, offset, size, value in writes]}


def check_parts(actual, original, decoder):
    """Compare the measured ordinary screen members and the complete device image."""
    exact = ("SheetPara.dat", "SheetPixel.dat", "PicLenPara.dat", "ControlPixel.dat")
    for name in exact:
        assert actual[name] == original[name], (name, digest(actual[name]), digest(original[name]))
    for start, end in DEFINED:
        assert actual["ControlPara.dat"][start:end] == original["ControlPara.dat"][start:end], (start, end)
    system, old = actual["SysPara.dat"], original["SysPara.dat"]
    assert all(system[index] == old[index] for index in SYSTEM_READS)
    actual_length = struct.unpack_from("<I", actual["PicLenPara.dat"], 2408)[0]
    frame = firmware_frame(decoder, actual["ControlPixel.dat"][:actual_length], 40000)
    return {name: digest(actual[name]) for name in exact} | {"rgb565SHA256": digest(frame)}


def check_rejections(exe, work, model):
    """Verify the active unsupported toggles still reject before output."""
    raw = json.loads(model.read_bytes())
    for field in ("indicator", "notice", "pressTimeEnabled", "flash", "touch", "visibility"):
        project = deepcopy(raw)
        common = project["pages"][0]["objects"][0]["screenButton"]["common"]
        if field == "flash":
            common["states"][0][field] = True
        elif field in ("touch", "visibility"):
            common[field]["visibilityEnabled"] = True
            common[field]["levelEnabled"] = True
        else:
            common[field] = True
        edited = work / f"rejected-{field}.ksp"
        edited.write_text(json.dumps(project, ensure_ascii=False), encoding="utf-8")
        run(exe, work, "--validate-project", edited)
        output = work / f"rejected-{field}"
        run(exe, work, "--compile-project", edited, output, success=False)
        assert not output.exists()
    page = deepcopy(raw["pages"][0])
    page.update(id="page-2", name="Second page", objects=[])
    raw["pages"].append(page)
    raw["pageOrder"].append(page["id"])
    raw.pop("nativeSourceSnapshot", None)
    raw.pop("nativeSourceWarnings", None)
    dual = work / "amt-two-pages.ksp"
    dual.write_text(json.dumps(raw, ensure_ascii=False), encoding="utf-8")
    run(exe, work, "--validate-project", dual)
    output = work / "amt-two-pages"
    run(exe, work, "--compile-project", dual, output, success=False)
    assert not output.exists()
    return 7


def main():
    """Check SM/KSP and media artifacts and preserve the independent ARM observations."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", type=Path, required=True)
    parser.add_argument("--scratch", type=Path, required=True)
    parser.add_argument("--receipt", type=Path)
    args = parser.parse_args()
    exe = args.exe.resolve(strict=True)
    decoder = decoder_image()
    source, kns = blob("input-native.sm"), blob("load.kns")
    assert digest(source) == SOURCE_SHA and digest(kns) == KNS_SHA
    with ZipFile(io.BytesIO(kns)) as vendor:
        original = {n:vendor.read(n) for n in vendor.namelist()}
    result = {"firmware": PANELS[1].keyboard.firmware.sha256, "executable": digest(exe.read_bytes()),
              "originalSource": SOURCE_SHA, "originalPackage": KNS_SHA,
              "originalRuntime": emulate(original, 1),
              "originalReturnRuntime": emulate(original, 7, action_override=1), "routes": {}}
    with TemporaryDirectory(dir=args.scratch.resolve()) as tmp:
        work = Path(tmp)
        path, model = work / "input-native.sm", work / "input.ksp"
        path.write_bytes(source)
        run(exe, work, "--migrate-project", path, model)
        for label, input_path in (("sm", path), ("ksp", model), ("media", path)):
            output = work / label
            if label == "media":
                run(exe, work, "--compile-native-media-parts", input_path, output, "--without-com1-driver")
            else:
                run(exe, work, "--compile-project", input_path, output)
                run(exe, work, "--verify-compiled-package", output)
                assert zlib.decompress((output / "upLoad.knr").read_bytes()[4:]) == source
            actual = {name: (output / name).read_bytes() for name in
                      ("SysPara.dat", "SheetPara.dat", "SheetPixel.dat", "PicLenPara.dat", "ControlPixel.dat", "ControlPara.dat")}
            result["routes"][label] = {"imageAndSheet": check_parts(actual, original, decoder),
                                       "runtime": emulate(actual, 1), "returnRuntime": emulate(actual, 7, action_override=1)}
        contract = work / "contract.json"
        run(exe, work, "--transfer-contract", path, contract)
        details = json.loads(contract.read_bytes())
        identify = next(row for row in details["operations"] if row["name"] == "identify")
        assert identify["expectedReply"]["firstByte"] == "4c"
        result["transferContract"] = digest(contract.read_bytes())
        result["refusedOptionsAndTopology"] = check_rejections(exe, work, model)
    if args.receipt:
        args.receipt.write_text(json.dumps(result, ensure_ascii=False, indent=2)+"\n",encoding="utf-8")
    print("AMT standalone SM/KSP and media compilation, five exact image hashes, ARM dispatch, six rejected options and rejected AMT dual pages passed.")


if __name__ == "__main__":
    main()
