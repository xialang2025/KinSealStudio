"""Verify the published SM writeback and normal compiler for local read-only V122 value displays."""
# 20261129-1 add
import argparse
from copy import deepcopy
import hashlib
import json
from pathlib import Path
import struct
from tempfile import TemporaryDirectory

from verify_amz_local_page_io import edit, layout, value
from verify_native_drawing_drafts import ROOT, git_blob, run
from verify_native_value_display_parts import NAMES, current


FIXTURES = ROOT / "tests/fixtures/native-source/data-display"
ROUTES = ("--compile-project", "--compile-native-media-parts")


def sha(data):
    """Identify the source, compiler and generated members."""
    return hashlib.sha256(data).hexdigest()


def control(exe, directory, raw, family, limit, reference=None, input_enabled=0):
    """Verify a completed 12-member disk package and the same record from the native media route."""
    native = directory / "test.sm"
    native.write_bytes(raw)
    result = {}
    first = None
    for cli in ROUTES:
        dest = directory / cli
        run(exe, directory, cli, native, dest)
        record = (dest / "ControlPara.dat").read_bytes()
        assert len(record) == 640 and record[0] == (12 if family == "number" else 16)
        assert record[0x10a] == input_enabled and record[0x14:0x108] == bytes(0xf4)
        monitor, inactive = (0x178, 0x255) if family == "number" else (0x138, 0x1a9)
        assert record[monitor:monitor+2] == b"\0W" and record[inactive] == 1
        physical = struct.unpack_from("<I", record, monitor+8)[0]
        chars = struct.unpack_from("<H", record, 0x12a)[0]
        assert physical + (1 if family == "number" else (chars+1)//2) <= limit
        if reference is not None:
            for name in NAMES:
                assert (dest / name).read_bytes() == git_blob(reference, name), name
        if cli == "--compile-project":
            manifest = json.loads(run(exe, directory, "--verify-compiled-package", dest))
            assert manifest["complete"] and not manifest.get("offlineOnly", False)
        row = {n: sha((dest/n).read_bytes()) for n in ("ControlPara.dat", *NAMES)}
        if first is not None:
            assert first == row
        first = row
        result[cli] = row
    return result


def exercise(exe, root, family):
    """Cover a fresh AMZ witness, an AMT frozen derivative and an actual edited round trip."""
    original = f"docs/stage4-evidence/{family}/native/compiled/{family}-default-r1"
    source = FIXTURES / f"{family}-amz-v51.sm"
    raw = source.read_bytes()
    trial = root / family
    trial.mkdir()
    routes = control(exe, trial, raw, family, 65536)
    if family == "ascii":
        assert (trial/ROUTES[0]/"ControlPara.dat").read_bytes()[0x10d] == 0
    amtsm = root / (family+"-amt-original.sm")
    amtsm.write_bytes(git_blob(original, "input-native.sm"))
    layout_map = layout(exe, root, amtsm)
    flag = f"object[0].display.{3 if family == 'number' else 4}"
    input_dir = root / (family+"-input")
    input_routes = {}
    if family == "number":
        run(exe, root, "--compile-project", amtsm, input_dir, success=False)
        assert not input_dir.exists()
    else:
        input_dir.mkdir()
        input_routes = control(exe, input_dir, amtsm.read_bytes(), family, 4096, original, input_enabled=1)
    amt = root / (family+"-amt")
    amt.mkdir()
    amt_routes = control(exe, amt, edit(amtsm.read_bytes(), layout_map, {flag:0}), family, 4096, original)
    amt_ksp, saved_readonly = amt / "input.ksp", amt / "read-only.sm"
    run(exe, amt, "--migrate-project", amtsm, amt_ksp)
    old_model = json.loads(amt_ksp.read_bytes())
    assert current(old_model, family)[1]["allowInput"]
    current(old_model, family)[1]["allowInput"] = False
    amt_ksp.write_text(json.dumps(old_model, ensure_ascii=False), encoding="utf8")
    run(exe, amt, "--export-native-project", amt_ksp, saved_readonly)
    saved_raw = saved_readonly.read_bytes()
    assert value(saved_raw, layout(exe, amt, saved_readonly), flag) == 0

    folder = root / (family+"-roundtrip")
    folder.mkdir()
    before, changed, output, after = (folder / n for n in ("before.ksp","changed.ksp","edited.sm","actual.ksp"))
    run(exe, folder, "--migrate-project", source, before)
    model = json.loads(before.read_bytes())
    obj, p = current(model, family)
    base_address = 4096
    if family == "ascii":
        obj["asciiDisplay"]["swapBytes"] = True
        base_address = 4094       # Five characters occupy three words across the AMT boundary.
    addr = f"LW{base_address}"
    obj["address"] = p["inputAddress"] = p["monitorAddress"] = addr
    changed.write_text(json.dumps(model, ensure_ascii=False), encoding="utf8")
    run(exe, folder, "--export-native-project", changed, output)
    run(exe, folder, "--migrate-project", output, after)
    actual = json.loads(after.read_bytes())
    observed, fields = current(actual, family)
    assert fields["monitorAddress"] == addr and fields["inputAddress"] == addr and not fields["allowInput"]
    if family == "ascii":
        assert observed["asciiDisplay"]["swapBytes"]
    roundtrip = control(exe, folder, output.read_bytes(), family, 65536)
    if family == "ascii":
        assert (folder/ROUTES[0]/"ControlPara.dat").read_bytes()[0x10d] == 1

    overflow = deepcopy(model)
    # The same project exceeds the smaller AMT word table.
    overflow["targetModel"] = "AMT070W124-L800X480R"
    overflow.pop("nativeSourceSnapshot", None)
    failfile, faildir = folder / "overflow.ksp", folder / "missing"
    failfile.write_text(json.dumps(overflow, ensure_ascii=False), encoding="utf8")
    reply = json.loads(run(exe, folder, "--compile-project", failfile, faildir, success=False))
    assert not faildir.exists() and "LW" in reply["message"], reply
    return {"sourceSHA256":sha(raw), "amz":routes, "amt":amt_routes, "roundtrip":roundtrip,
            "inputRejected":family == "number", "defaultInputRoutes":input_routes, "addressOverflowRejected":True}


def main():
    """Run public compiler and SM import/export with original and generated project inputs."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("--scratch", required=True, type=Path)
    parser.add_argument("--receipt", type=Path)
    args = parser.parse_args()
    with TemporaryDirectory(dir=args.scratch.resolve()) as folder:
        stages = {family:exercise(args.exe.resolve(), Path(folder), family) for family in ("number","ascii")}
    receipt = {"exeSHA256":sha(args.exe.read_bytes()), "stages":stages}
    if args.receipt:
        args.receipt.write_text(json.dumps(receipt, ensure_ascii=False, indent=2)+"\n","utf8")
    print("14 normal compiler and media runs passed, including round trips, default ASCII input and address bounds")


if __name__ == "__main__":
    main()
