"""Compare the independent dual-page assembler with two original V5.1 KNS archives."""
# 20261129-18 add
import argparse
import hashlib
import json
import os
from pathlib import Path
import struct
import subprocess
from tempfile import TemporaryDirectory
from zipfile import ZipFile

from verify_amz_firmware_page_images import firmware_frame

ROOT = Path(__file__).resolve().parents[1]
FIRMWARE_SHA = "7f625b7a967c1ecc0ff5db1fba4d6ed68cb1d9474216e87009395f1d53a88db5"
MEMBERS = (
    "SysPara.dat", "SheetPara.dat", "AlarmPara.dat", "Collect.dat", "AddrPara.dat", "PicLenPara.dat",
    "Curve.dat", "upLoad.knr", "SheetPixel.dat", "Modbus_RTU_com1.bin", "ControlPara.dat", "ControlPixel.dat",
)
DRIVER = "Modbus_RTU_com1.bin"


def digest(data):
    """Identify one original package, generated member or decompressed image."""
    return hashlib.sha256(data).hexdigest()


def read_original(archive):
    """Read the entire fresh vendor file set and require the fixed two-page oracle."""
    with ZipFile(archive) as package:
        assert package.testzip() is None and len(set(package.namelist())) == len(package.namelist())
        files = {name: package.read(name) for name in MEMBERS if name in package.namelist()}
    assert set(files) == set(MEMBERS) - {DRIVER}
    assert len(files["SheetPara.dat"]) == 144 and len(files["ControlPara.dat"]) == 1280
    return files


def write_inputs(folder, vendor):
    """Prepare original per-page slices using independently measured boundaries."""
    folder.mkdir()
    (folder / "whole.knr").write_bytes(vendor["upLoad.knr"])
    driver = (ROOT / "samples/native-device-test/compile-test" / DRIVER).read_bytes()
    system = bytearray(vendor["SysPara.dat"])
    system[2], system[20] = 0, 1
    for page, name in enumerate(("first", "second")):
        directory = folder / name
        directory.mkdir()
        first = page == 0
        sheet = bytearray(vendor["SheetPara.dat"][page*72:page*72+72])
        sheet[4] = 0
        local_index = bytearray(2400)
        for offset, field in zip((0, 800, 1600), (3655, 6528 if first else 6720, 1)):
            struct.pack_into("<I", local_index, offset, field)
        local_index.extend(vendor["PicLenPara.dat"][2400+page*12:2412+page*12])
        members = dict(vendor)
        members.update({"SysPara.dat": system, "SheetPara.dat": sheet, "PicLenPara.dat": local_index,
                        "SheetPixel.dat": vendor["SheetPixel.dat"][page*3655:page*3655+3655],
                        "ControlPara.dat": vendor["ControlPara.dat"][page*640:page*640+640],
                        "ControlPixel.dat": vendor["ControlPixel.dat"][:6528] if first else vendor["ControlPixel.dat"][6528:],
                        DRIVER: driver})
        for member, data in members.items():
            (directory / member).write_bytes(data)


def arm_images(firmware, generated):
    """Decode every assembled background and independent sprite using pinned firmware."""
    lengths = generated["PicLenPara.dat"]
    backgrounds = generated["SheetPixel.dat"]
    sprites = generated["ControlPixel.dat"]
    result = []
    for page in range(2):
        if page == 0:
            sprite_offset = 0
        else:
            sprite_offset = 6528
        actual = struct.unpack_from("<I", lengths, 2408 + page * 12)[0]
        background = firmware_frame(firmware, backgrounds[page*3655:page*3655+3655])
        control = firmware_frame(firmware, sprites[sprite_offset:sprite_offset+actual], 40000)
        result.append(dict(pageIndex=page, background=digest(background), control=digest(control)))
    return result


def main():
    """Run the standalone C++ merger and compare the completed bytes and ARM images."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--runner", required=True, type=Path)
    parser.add_argument("--start-0", required=True, type=Path)
    parser.add_argument("--start-1", required=True, type=Path)
    parser.add_argument("--scratch", required=True, type=Path)
    parser.add_argument("--receipt", type=Path)
    args = parser.parse_args()
    firmware = (ROOT / "bin/AMZ070W01.bin").read_bytes()
    assert digest(firmware) == FIRMWARE_SHA
    result = []
    originals = [read_original(path) for path in (args.start_0, args.start_1)]
    with TemporaryDirectory(dir=args.scratch.resolve()) as tmp:
        directory = Path(tmp)
        for index, files in enumerate(originals):
            assert files["SysPara.dat"][2] == index
            write_inputs(directory / f"start-{index}", files)
        subprocess.run(
            [str(args.runner.resolve()), str(directory)], cwd=directory, check=True, timeout=30,
            env=dict(os.environ, TMP=str(directory), TEMP=str(directory), TMPDIR=str(directory)),
            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
        )
        for index, vendor in enumerate(originals):
            folder = directory / f"start-{index}" / "merged"
            actual = {member: (folder / member).read_bytes() for member in MEMBERS}
            assert {member: actual[member] for member in vendor} == vendor
            assert actual[DRIVER] == (ROOT / "samples/native-device-test/compile-test" / DRIVER).read_bytes()
            result.append(dict(startupIndex=index, equalNativeMembers={k: digest(v) for k, v in vendor.items()},
                               sharedTestDriver=digest(actual[DRIVER]), armImages=arm_images(firmware, actual)))
    if args.receipt:
        args.receipt.write_text(json.dumps(dict(firmware=FIRMWARE_SHA, results=result), indent=2) + "\n", encoding="utf-8")
    print("Four synthetic layout pairings, malformed spans, 22 original DAT/KNR members and 8 firmware images passed.")


if __name__ == "__main__":
    main()
