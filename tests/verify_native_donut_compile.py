"""Verify the ordinary V122 full-circle device compiler against paired original builds."""
# 20261129-20 add

import argparse
import json
from pathlib import Path
import struct
from tempfile import TemporaryDirectory

from verify_native_bar_chart_compile import MATCHED, ROUTES, compile_bar, sha
from verify_native_drawing_drafts import ROOT, git_blob, run


BASE = "docs/stage4-evidence/chart"
FACTORY = BASE + "/native/compiled/donut-default-r4"
REOPENED = BASE + "/physical/chart-donut-baseline-r1/compiled/physical-native-reference"
SOURCE = ROOT / "resources/native-chart-donut.sm"
FIXED_RECORD_SPANS = ((0, 20), (0x100, 0x153), (0x158, 0x15C))


def make_record(x, y, word):
    """Make a clean independent circle record for comparison of the proven fields."""
    record = bytearray(640)
    record[:4] = bytes.fromhex("0b00000e")
    struct.pack_into("<4HII", record, 4, x, y, 202, 202, 0, 81608)
    struct.pack_into("<10I", record, 0x100, 3, 0, 0xFF, 0, 1, 0, 360, 0xFF, 0, 1)
    struct.pack_into("<5d", record, 0x128, 0, 100, 100, x + 101, y + 101)
    record[0x151] = ord("W")
    struct.pack_into("<I", record, 0x158, word)
    return record


def fields(record):
    """Keep instructions and active parameters while ignoring original runtime/cache bytes."""
    if len(record) != 640:
        raise ValueError("invalid control record length")
    return tuple(record[first:last] for first, last in FIXED_RECORD_SPANS)


def verify_factory(exe, work):
    """Compile one unaltered SM and compare every deterministic member against both contexts."""
    source = SOURCE.read_bytes()
    if git_blob(BASE + "/native", "donut-default.sm") != source or git_blob(REOPENED, "input-native.sm") != source:
        raise ValueError("comparison archives are not bound to the same original SM")
    actual = compile_bar(exe, work, SOURCE, "factory-donut")
    expected_fields = fields(make_record(159, 119, 0))
    if fields(actual["ControlPara.dat"]) != expected_fields:
        raise ValueError("generated circle record diverges from its specified fields")
    for context in (FACTORY, REOPENED):
        for name in MATCHED:
            if actual[name] != git_blob(context, name):
                raise ValueError(f"{name} differs from the original build: {context}")
        if fields(git_blob(context, "ControlPara.dat")) != expected_fields:
            raise ValueError(f"original circle record differs in active fields: {context}")
    return actual


def verify_edit(exe, work, factory):
    """Move the circle and choose another eligible local LW through both public source formats."""
    ksp, sm = work / "authored.ksp", work / "authored.sm"
    run(exe, work, "--migrate-project", SOURCE, ksp)
    model = json.loads(ksp.read_bytes())
    obj, = model["pages"][0]["objects"]
    obj.update(x=146, y=127)
    obj["chart"]["donut"]["address"] = "LW700"
    ksp.write_text(json.dumps(model, ensure_ascii=False), encoding="utf8")
    run(exe, work, "--export-native-project", ksp, sm)
    portable = compile_bar(exe, work, ksp, "authored-ksp")
    native = compile_bar(exe, work, sm, "authored-sm")
    if portable != native or any(native[name] != factory[name] for name in MATCHED):
        raise ValueError("moving a default circle should preserve its indexed sprite and same-page members")
    if fields(native["ControlPara.dat"]) != fields(make_record(145, 126, 700)):
        raise ValueError("edited circle record did not follow the center or LW address")
    return model, native


def verify_refusals(exe, work, model):
    """Refuse unsampled circle shape, line and positioning semantics before publishing any package."""
    cases = {"size": {"width": 199}, "top-edge": {"y": 1}, "left-edge": {"x": 1},
             "fractional-origin": {"subpixelX": 0.25}}
    donut_cases = {"arc": True, "opacity": 241, "lineColor": "#bc8129", "dataType": 2,
                   "fillWidth": 2, "maximum": "200", "address": "LW4096"}
    for label, value in donut_cases.items():
        cases[label] = {"donut": {label: value}}
    for label, updates in cases.items():
        copy = json.loads(json.dumps(model))
        obj, = copy["pages"][0]["objects"]
        if "donut" in updates:
            obj["chart"]["donut"].update(updates["donut"])
        else:
            obj.update(updates)
        path = work / f"unsupported-{label}.ksp"
        path.write_text(json.dumps(copy, ensure_ascii=False), encoding="utf8")
        for i, route in enumerate(ROUTES):
            destination = work / f"unsupported-{label}-{i}"
            reply = json.loads(run(exe, work, route, path, destination, success=False))
            if reply["ok"] or destination.exists():
                raise ValueError(f"unverified circle setting {label} published a package")
    return list(cases)


def verify_amz(exe, work, edited_model, edited):
    """Check the newly authored AMZ route without changing a retained AMT snapshot."""
    authored = json.loads(json.dumps(edited_model))
    authored.pop("nativeSourceSnapshot", None)
    authored.pop("nativeSourceWarnings", None)
    authored["targetModel"] = "AMZ070W01"
    ksp, sm = work / "authored-amz.ksp", work / "authored-amz.sm"
    ksp.write_text(json.dumps(authored, ensure_ascii=False), encoding="utf8")
    run(exe, work, "--export-native-project", ksp, sm)
    if (compile_bar(exe, work, ksp, "amz-ksp") != edited or
        compile_bar(exe, work, sm, "amz-sm") != edited):
        raise ValueError("the new AMZ target changed the local circle record, frame or page members")
    return {"sourceSha256": sha(sm.read_bytes()), "controlParaSha256": sha(edited["ControlPara.dat"])}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", type=Path, required=True)
    parser.add_argument("--scratch", type=Path, required=True)
    parser.add_argument("--receipt", type=Path)
    parser.add_argument("--runtime", action="store_true")
    args = parser.parse_args()
    exe = args.exe.resolve(strict=True)
    with TemporaryDirectory(prefix="donut-compile-", dir=args.scratch.resolve(strict=True)) as name:
        work = Path(name)
        factory = verify_factory(exe, work)
        edited_model, edited = verify_edit(exe, work, factory)
        report = {"executableSha256": sha(exe.read_bytes()), "exactMembers": {
            member: sha(factory[member]) for member in MATCHED}, "routes": ROUTES,
            "factoryRecordSha256": sha(factory["ControlPara.dat"]), "editedRecordSha256": sha(edited["ControlPara.dat"]),
            "unsupportedCases": verify_refusals(exe, work, edited_model),
            "authoredAmz": verify_amz(exe, work, edited_model, edited)}
        if args.runtime:
            from verify_native_donut_runtime import both, decode, decoder_image
            decoder = decoder_image()
            report["compiledRuntime"] = {
                label: both(package["ControlPara.dat"], decode(package, decoder)[0])
                for label, package in (("factory", factory), ("edited", edited))
            }
    rendered = json.dumps(report, ensure_ascii=False, indent=2) + "\n"
    if args.receipt:
        args.receipt.write_text(rendered, encoding="utf8")
    print(json.dumps({"exactMembers": len(MATCHED), "compileRoutes": len(ROUTES),
                      "unsupportedVariants": len(report["unsupportedCases"]), "dualFirmware": args.runtime}))


if __name__ == "__main__":
    main()
