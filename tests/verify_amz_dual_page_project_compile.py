"""Exercise the real AMZ dual-page USB-preparation and offline media commands."""
# 20261129-18 add
import argparse
import json
from pathlib import Path
import struct
from tempfile import TemporaryDirectory
from zipfile import ZipFile
import zlib

from verify_amz_dual_page_payload import FIRMWARE_SHA, ROOT, digest, arm_images
from verify_native_drawing_drafts import run
from verify_native_screen_button_control import DEFINED

EXACT_MEMBERS = ("SheetPara.dat", "SheetPixel.dat", "PicLenPara.dat", "ControlPixel.dat")


def file_bytes(folder, names):
    """Load the requested immutable on-disk members."""
    return {name: (folder / name).read_bytes() for name in names}


def check_package(package, vendor, firmware, source, start, media):
    """Bind two independent device pages and control ranges to the matching original compile."""
    parts = file_bytes(package, (*EXACT_MEMBERS, "SysPara.dat", "ControlPara.dat", "upLoad.knr"))
    assert len(parts["SheetPara.dat"]) == 144 and len(parts["ControlPara.dat"]) == 1280
    sys = parts["SysPara.dat"]
    assert (sys[2], sys[20]) == (start, 2)
    assert [parts["SheetPara.dat"][index*72+4] for index in range(2)] == [0, 9]
    for name in EXACT_MEMBERS:
        assert parts[name] == vendor.read(name), (start, media, name, digest(parts[name]), digest(vendor.read(name)))
    control = parts["ControlPara.dat"]
    expected = vendor.read("ControlPara.dat")
    for offset in (0, 640):
        for begin, end in DEFINED:
            a, b = offset+begin, offset+end
            assert control[a:b] == expected[a:b], (start, media, offset, begin, end)
    upload = parts["upLoad.knr"]
    decoded = zlib.decompress(upload[4:])
    assert int.from_bytes(upload[:4],"big") == len(decoded)
    if not media:
        assert decoded == source.read_bytes()
    return dict(exactOriginalMembers={name: digest(parts[name]) for name in EXACT_MEMBERS},
                systemSHA256=digest(sys), controlSHA256=digest(control),
                archiveSourceSHA256=digest(decoded), frames=arm_images(firmware, parts))


def rejected_manifest(exe, work, package):
    """Mutate a target and refresh its file hash, so rejection must come from structural verification."""
    control_file = package / "ControlPara.dat"
    control = bytearray(control_file.read_bytes())
    old = bytes(control)
    assert control[0x120] == 1
    manifest = package / "compiler-manifest.json"
    before = manifest.read_bytes()
    try:
        for bad_target in (9, 0):
            # Index 9 is out of range; index 0 is in range but contradicts the archived source.
            struct.pack_into("<I", control, 0x120, bad_target)
            metadata = json.loads(before)
            control_file.write_bytes(control)
            metadata["files"]["ControlPara.dat"]["sha256"] = digest(control)
            transfer = next(entry for entry in metadata["transferPlan"] if entry["name"] == "ControlPara.dat")
            transfer["wireSha256"] = digest(control)
            manifest.write_text(json.dumps(metadata), encoding="utf-8")
            run(exe, work, "--verify-compiled-package", package, success=False)
    finally:
        control_file.write_bytes(old)
        manifest.write_bytes(before)


def main():
    """Compile SM and KSP inputs, re-verify artifacts, and generate an offline transfer contract."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", type=Path, required=True)
    parser.add_argument("--start-0", type=Path, required=True)
    parser.add_argument("--start-1", type=Path, required=True)
    parser.add_argument("--kns-0", type=Path, required=True)
    parser.add_argument("--kns-1", type=Path, required=True)
    parser.add_argument("--scratch", type=Path, required=True)
    parser.add_argument("--receipt", type=Path)
    args = parser.parse_args()
    firmware = (ROOT / "bin/AMZ070W01.bin").read_bytes()
    assert digest(firmware) == FIRMWARE_SHA
    executable = args.exe.resolve(strict=True)
    results = []
    with TemporaryDirectory(dir=args.scratch.resolve()) as tmp:
        work = Path(tmp)
        for index, (source, original) in enumerate(((args.start_0, args.kns_0), (args.start_1, args.kns_1))):
            source = source.resolve(strict=True)
            result = {"startupIndex": index, "sourceSHA256": digest(source.read_bytes())}
            model = work / f"{index}.ksp"
            contract = work / f"{index}.json"
            run(executable, work, "--migrate-project", source, model)
            capabilities = json.loads(run(executable, work, "--project-capabilities", source))
            assert capabilities["deviceCompile"]["status"] == "candidate"
            assert capabilities["deviceCompile"]["usbAccessed"] is False
            run(executable, work, "--transfer-contract", source, contract)
            details = json.loads(contract.read_bytes())
            sheet = next(segment for segment in details["segments"] if segment["name"] == "SheetPara.dat")
            assert sheet["wireBytes"] == 144
            assert any(op["name"] == "SheetPara.dat/command" for op in details["operations"])
            result["transferContract"] = dict(sheet=sheet, sha256=digest(contract.read_bytes()))
            with ZipFile(original) as vendor:
                for label, path, media in (("sm", source, False), ("ksp", model, False), ("media", source, True)):
                    output = work / f"{index}-{label}"
                    if media:
                        run(executable, work, "--compile-native-media-parts", path, output, "--without-com1-driver")
                    else:
                        run(executable, work, "--compile-project", path, output)
                        run(executable, work, "--verify-compiled-package", output)
                    result[label] = check_package(output, vendor, firmware, source, index, media)
                    if label == "sm":
                        rejected_manifest(executable, work, output)
            results.append(result)
    receipt = dict(executableSHA256=digest(executable.read_bytes()), firmwareSHA256=FIRMWARE_SHA, builds=results)
    if args.receipt:
        args.receipt.write_text(json.dumps(receipt, ensure_ascii=False, indent=2)+"\n", encoding="utf-8")
    print("Two source projects, six published packages, and two offline transfer contracts passed.")


if __name__ == "__main__":
    main()
