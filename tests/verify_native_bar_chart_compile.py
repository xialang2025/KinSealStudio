"""Verify the normal V122 solid bar chart compiler without opening a device."""
# 20261129-8 add

import argparse
import hashlib
import json
from pathlib import Path
import struct
import sys
from tempfile import TemporaryDirectory
from unittest.mock import patch

from verify_native_drawing_drafts import ROOT, git_blob, run

sys.path.insert(0, str(ROOT / "tools"))
from export_native_chart_members import derive


CREATED = "docs/stage4-evidence/chart/native/compiled/bar-default-r4"
REOPENED = "docs/stage4-evidence/chart/physical/chart-bar-baseline-r1/compiled/physical-native-reference"
ROUTES = ("--compile-project", "--compile-native-media-parts")
MATCHED = ("SheetPara.dat", "SheetPixel.dat", "ControlPixel.dat", "PicLenPara.dat",
           "AddrPara.dat", "Collect.dat", "Curve.dat")


def sha(data):
    """Return a content identity independent of the build directory."""
    return hashlib.sha256(data).hexdigest()


def active_fields(record):
    """Read the documented chart fields and the three local register descriptors."""
    if len(record) != 640:
        raise ValueError("invalid control record length")
    spans = ((0, 4), (4, 20), (0x100, 0x105), (0x106, 0x124),
             (0x124, 0x127), (0x12C, 0x130),
             (0x148, 0x14B), (0x150, 0x154), (0x16C, 0x16F), (0x174, 0x178))
    return {f"{start:03x}": record[start:end].hex() for start, end in spans}


def compile_bar(exe, scratch, source, label):
    """Run both public compile paths and check that the normal package is complete."""
    outputs = {}
    for index, route in enumerate(ROUTES):
        directory = scratch / f"{label}-{index}"
        reply = json.loads(run(exe, scratch, route, source, directory))
        if not reply["ok"]:
            raise ValueError(f"{route} failed for {label}: {reply}")
        outputs[route] = {name: (directory / name).read_bytes() for name in (*MATCHED, "ControlPara.dat")}
        if route == "--compile-project":
            manifest = json.loads(run(exe, scratch, "--verify-compiled-package", directory))
            if not manifest.get("complete") or manifest.get("offlineOnly") or manifest.get("deviceAcknowledged"):
                raise ValueError("wrong normal completion state")
    if outputs[ROUTES[0]] != outputs[ROUTES[1]]:
        raise ValueError("the two compiler entry points produced different chart members")
    return outputs[ROUTES[0]]


def factory(exe, scratch):
    """Compare seven complete original members and only the supported active fields from both captures."""
    source = ROOT / "resources/native-chart-bar.sm"
    original = source.read_bytes()
    if git_blob(REOPENED, "input-native.sm") != original:
        raise ValueError("the historical reopen belongs to another source")
    if git_blob("docs/stage4-evidence/chart/native", "bar-default.sm") != original:
        raise ValueError("the historical creation belongs to another source")
    actual = compile_bar(exe, scratch, source, "factory")
    for directory in (CREATED, REOPENED):
        for name in MATCHED:
            if actual[name] != git_blob(directory, name):
                raise ValueError(f"chart member differs: {directory} {name}")
        if active_fields(actual["ControlPara.dat"]) != active_fields(git_blob(directory, "ControlPara.dat")):
            raise ValueError(f"active chart fields differ: {directory}")
    return {"sourceSha256": sha(original), "members": {name: sha(actual[name]) for name in MATCHED},
            "activeFields": active_fields(actual["ControlPara.dat"])}


def modified(exe, scratch):
    """Compile a new model with its own colors, dimensions, position and local LW address."""
    ksp = scratch / "authored.ksp"
    run(exe, scratch, "--migrate-project", ROOT / "resources/native-chart-bar.sm", ksp)
    model = json.loads(ksp.read_bytes())
    control, = model["pages"][0]["objects"]
    control.update(x=146, y=127, width=215, height=147)
    control["chart"]["bar"].update(address="LW700", background="#ddccbb", foreground="#123abc")
    ksp.write_text(json.dumps(model, ensure_ascii=False), encoding="utf8")
    sm = scratch / "authored.sm"
    run(exe, scratch, "--export-native-project", ksp, sm)
    from_ksp = compile_bar(exe, scratch, ksp, "authored-ksp")
    from_sm = compile_bar(exe, scratch, sm, "authored-sm")
    if from_sm != from_ksp:
        raise ValueError("edited SM and KSP produced different device members")
    reference_directory = scratch / "independent-parts"
    reference_directory.mkdir()
    with patch("export_native_chart_members.run", run):
        expected = derive(exe, reference_directory, sm)
    if any(from_sm[name] != expected[name] for name in MATCHED):
        raise ValueError("compiled edited frames disagree with the independently generated chart fields")
    record = from_sm["ControlPara.dat"]
    if (struct.unpack_from("<4HII", record, 4) != (146, 127, 215, 147, 0, 4 * 215 * 147) or
        struct.unpack_from("<I", record, 0x12C)[0] != 700 or
        struct.unpack_from("<ddd", record, 0x10C) != (0.0, 0.0, 100.0)):
        raise ValueError("edited chart geometry, monitor or constants are incorrect")
    return model, {"sourceSha256": sha(sm.read_bytes()), "recordSha256": sha(record), "LW": 700}


def unsupported(exe, scratch, model):
    """Reject chart families and runtime options that have no verified production compiler."""
    inputs = [ROOT / "resources" / f"native-chart-{name}.sm" for name in ("meter", "donut")]
    for key, value in (("direction", 1), ("dynamicRange", True), ("dataType", 3),
                       ("maximum", "200"), ("pattern", 2), ("address", "LW4096")):
        changed = json.loads(json.dumps(model))
        changed["pages"][0]["objects"][0]["chart"]["bar"][key] = value
        case = scratch / f"reject-{key}.ksp"
        case.write_text(json.dumps(changed, ensure_ascii=False), encoding="utf8")
        inputs.append(case)
    for source in inputs:
        for index, route in enumerate(ROUTES):
            dest = scratch / f"{source.stem}-rejected-{index}"
            response = json.loads(run(exe, scratch, route, source, dest, success=False))
            if response["ok"] or dest.exists():
                raise ValueError(f"unknown chart variant published device members: {source}")
    return [item.stem for item in inputs]


def main():
    """Run the historical and newly authored offline chart checks."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", required=True, type=Path)
    parser.add_argument("--scratch", required=True, type=Path)
    parser.add_argument("--receipt", type=Path)
    args = parser.parse_args()
    exe = args.exe.resolve(strict=True)
    with TemporaryDirectory(prefix="native-bar-test-", dir=args.scratch.resolve(strict=True)) as temp:
        scratch = Path(temp)
        result = {"executableSha256": sha(exe.read_bytes()), "factory": factory(exe, scratch)}
        model, result["edited"] = modified(exe, scratch)
        result["refused"] = unsupported(exe, scratch, model)
    if args.receipt:
        args.receipt.write_text(json.dumps(result, ensure_ascii=False, indent=2) + "\n", encoding="utf8")
    print(json.dumps({"originalMembersExact": len(MATCHED), "compileRoutes": len(ROUTES),
                      "unsupportedVariants": len(result["refused"])}))


if __name__ == "__main__":
    main()
