"""Check the fixed native meter through the ordinary and offline media compilers."""
# 20261129-11 add
import argparse
import json
from pathlib import Path
from tempfile import TemporaryDirectory

from verify_native_drawing_drafts import ROOT, git_blob, objects, run
from verify_native_meter_runtime import FACTORY, REOPENED, FILES, check, decode, decoder_image, independent_record
from verify_native_ascii_read_runtime import digest


ROUTES = ("--compile-project", "--compile-native-media-parts")
MEMBERS = (*FILES, "SheetPixel.dat", "AddrPara.dat", "Collect.dat", "Curve.dat")
FACTORY_SOURCE = ROOT / "resources/native-chart-meter.sm"


def compile_meter(exe, work, source, name, created=False, target=None):
    """Compare the device members from both public entry points."""
    results = []
    for index, route in enumerate(ROUTES):
        out = work / f"{name}-{index}"
        flags = ("--native-created-drawing",) if created else ()
        response = json.loads(run(exe, work, route, source, out, *flags))
        if not response["ok"]:
            raise ValueError(f"failed {name} on {route}")
        results.append({file: (out / file).read_bytes() for file in MEMBERS})
        if index == 0:
            manifest = json.loads(run(exe, work, "--verify-compiled-package", out))
            if (not manifest.get("complete") or manifest.get("offlineOnly") or manifest.get("deviceAcknowledged") or
                    (target is not None and manifest.get("targetModel") != target)):
                raise ValueError(f"unexpected package status for {name}: {manifest}")
    if results[0] != results[1]:
        raise ValueError(f"ordinary package and media device member differences: {name}")
    return results[0]


def factory_meters(exe, work, decoder):
    """Verify both raster contexts against their corresponding archived original run."""
    reference_source = git_blob("docs/stage4-evidence/chart/native", "meter-default.sm")
    if FACTORY_SOURCE.read_bytes() != reference_source or git_blob(REOPENED, "input-native.sm") != reference_source:
        raise ValueError("the two historical raster contexts do not use the same SM")
    cases = {}
    for name, folder, created in (("created", FACTORY, True), ("reopened", REOPENED, False)):
        actual = compile_meter(exe, work, FACTORY_SOURCE, name, created)
        original = {key: git_blob(folder, key) for key in MEMBERS}
        frame, index = decode(actual, decoder)
        expected_frame, expected_index = decode(original, decoder)
        if frame != expected_frame or index != expected_index:
            raise ValueError(f"meter face or compressed length differs from the {name} reference")
        if actual["ControlPara.dat"] != independent_record(160, 120, 0):
            raise ValueError(f"the complete independently encoded {name} meter record differs")
        different_members = [key for key in MEMBERS if key != "ControlPara.dat" and actual[key] != original[key]]
        if different_members:
            raise ValueError(f"native {name} ancillary device member differences: {different_members}")
        equal = [key for key in MEMBERS if actual[key] == original[key]]
        cases[name] = {"frameSha256": digest(frame), "frameIndex": index, "identicalOriginalMembers": equal,
                       "recordSha256": digest(actual["ControlPara.dat"])}
    return cases


def edited_meter(exe, work, decoder, reopened_sha):
    """Write a fresh AMZ source and check moved placement, LW monitor and model identity."""
    ksp = work / "meter-model.ksp"
    sm = work / "meter-amz.sm"
    run(exe, work, "--migrate-project", FACTORY_SOURCE, ksp)
    model = json.loads(ksp.read_bytes())
    control, = objects(model)
    control.update(x=146, y=127)
    control["chart"]["meter"]["address"] = "LW37"
    model.pop("nativeSourceSnapshot")
    model.pop("nativeSourceWarnings", None)
    model["targetModel"] = "AMZ070W01R"
    ksp.write_text(json.dumps(model, ensure_ascii=False), encoding="utf8")
    fresh_ksp = compile_meter(exe, work, ksp, "amz-fresh-ksp", target="AMZ070W01R")
    run(exe, work, "--export-native-project", ksp, sm)
    # The native source stores AMZ070W01 even when an authored KSP names the AMZ070W01R panel.
    actual = compile_meter(exe, work, sm, "amz-sm", target="AMZ070W01")
    reread = work / "meter-amz-reopened.ksp"
    run(exe, work, "--migrate-project", sm, reread)
    model = json.loads(reread.read_bytes())
    from_ksp = compile_meter(exe, work, reread, "amz-ksp", target="AMZ070W01")
    frame, index = decode(actual, decoder)
    if (actual != fresh_ksp or actual != from_ksp or actual["ControlPara.dat"] != independent_record(146, 127, 37) or
            digest(frame) != reopened_sha):
        raise ValueError("the translated AMZ meter geometry, LW, source round-trip or face was changed")
    return model, check(actual, frame, index)


def unsupported(exe, work, model):
    """Ensure unverified configurations fail without publishing any output."""
    variations = {
        "address": "LW4096", "dataType": 3, "maximum": "200", "pointer": 2, "fontSize": 16,
    }
    variations = [(key, value, False) for key, value in variations.items()]
    variations.extend((("width", 205, True), ("subpixelX", 0.5, True)))
    names = []
    for key, value, geometry in variations:
        modified = json.loads(json.dumps(model))
        control, = objects(modified)
        (control if geometry else control["chart"]["meter"])[key] = value
        source = work / f"reject-{key}.ksp"
        source.write_text(json.dumps(modified, ensure_ascii=False), encoding="utf8")
        for index, route in enumerate(ROUTES):
            destination = work / f"reject-{key}-{index}"
            try:
                response = json.loads(run(exe, work, route, source, destination, success=False))
            except ValueError as exc:
                raise ValueError(f"{route} did not reject meter variant {key}") from exc
            if response["ok"] or destination.exists():
                raise ValueError(f"unsupported meter variant published device members: {key}")
        names.append(key)
    return names


def main():
    """Retain only the explicitly requested verification receipt."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", type=Path, required=True)
    parser.add_argument("--scratch", type=Path, required=True)
    parser.add_argument("--receipt", type=Path)
    args = parser.parse_args()
    exe = args.exe.resolve(strict=True)
    decoder = decoder_image()
    with TemporaryDirectory(prefix="native-meter-test-", dir=args.scratch.resolve(strict=True)) as temp:
        work = Path(temp)
        result = {"executableSha256": digest(exe.read_bytes()), "factory": factory_meters(exe, work, decoder)}
        model, result["editedAmz"] = edited_meter(exe, work, decoder, result["factory"]["reopened"]["frameSha256"])
        result["refused"] = unsupported(exe, work, model)
    if args.receipt:
        args.receipt.write_text(json.dumps(result, ensure_ascii=False, indent=2) + "\n", encoding="utf8")
    print(json.dumps({"originalContextsCompared": len(result["factory"]), "compileRoutes": len(ROUTES),
                      "unsupportedVariants": len(result["refused"])}))


if __name__ == "__main__":
    main()
