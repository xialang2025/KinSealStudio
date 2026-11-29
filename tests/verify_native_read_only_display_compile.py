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
        if family == "number" and input_enabled:  # 20261129-6 add
            assert record[0x10d] == 1 and record[0x11a] == 0 and record[0x11c:0x11e] == b"\xff\xff"
            assert struct.unpack_from("<I", record, 0x258)[0] == physical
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
    input_dir.mkdir()  # 20261129-6 change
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
            "defaultInputRoutes":input_routes, "addressOverflowRejected":True}


def exercise_numeric_input(exe, work):  # 20261129-6 add
    """Round-trip constant input bounds and an independent inactive input address draft."""
    input_source = FIXTURES / "number-amz-v51.sm"
    initial, edited, restored = (work / name for name in ("initial.ksp", "edited.sm", "restored.ksp"))
    run(exe, work, "--migrate-project", input_source, initial)
    model = json.loads(initial.read_bytes())
    obj, properties = current(model, "number")
    obj["address"] = properties["monitorAddress"] = "LW37"
    properties.update(allowInput=True, inputMinimum="-10", inputMaximum="140", inputAddress="LW25")
    initial.write_text(json.dumps(model, ensure_ascii=False), "utf-8")
    run(exe, work, "--export-native-project", initial, edited)
    edited_raw = edited.read_bytes()
    fields = layout(exe, work, edited)
    prefix = "object[0].display."
    assert [value(edited_raw, fields, prefix + k) for k in ("3", "25", "26", "31")] == [1, "140", "-10", 0]
    run(exe, work, "--migrate-project", edited, restored)
    assert current(json.loads(restored.read_bytes()), "number")[1] == properties
    routes = control(exe, work, edited_raw, "number", 65536, input_enabled=1)
    pkg = work / ROUTES[0]
    controls = pkg / "ControlPara.dat"
    record = controls.read_bytes()
    assert struct.unpack_from("<2d", record, 0x168) == (140, -10)
    assert struct.unpack_from("<I", record, 0x258)[0] == 37
    manifest_path = pkg / "compiler-manifest.json"
    manifest = json.loads(manifest_path.read_bytes())
    negatives = {"customKeyboard": (0x11a, b"\x01"), "addressLimits": (0x134, b"\x01"),
                 "inactiveDraftWrite": (0x258, b"\x19"), "reversedLimits": (0x170, struct.pack("<d", 141))}
    for kind, (offset, item) in negatives.items():  # 20261129-7 change
        modified = record[:offset] + item + record[offset+len(item):]
        controls.write_bytes(modified)
        manifest["files"]["ControlPara.dat"]["sha256"] = sha(modified)
        manifest_path.write_text(json.dumps(manifest), "utf-8")
        reply = json.loads(run(exe, work, "--verify-compiled-package", pkg, success=False))
        assert ("LW" if kind == "inactiveDraftWrite" else "I16") in reply["message"], reply
    return {"routes": routes, "monitorAndWrite": "LW37", "inactiveInputDraft": "LW25", "bounds": [-10, 140],
            "rejectedPayloadMutations": list(negatives)}


def exercise_split_input(exe, work, family):  # 20261129-7 add
    """Use the normal KSP editor model to set an independent local LW and round-trip the SM."""
    ascii_control = family == "ascii"
    monitor = 321 if ascii_control else 0
    monitor_descriptor = 0x138 if ascii_control else 0x178
    input_descriptor = 0x1a4 if ascii_control else 0x250
    linked_byte = 0x10c if ascii_control else 0x10d
    source = FIXTURES / ("ascii-input-amz-v51.sm" if ascii_control else "number-input-limits-amz-v51.sm")
    current_ksp, saved, reopened = (work / name for name in ("current.ksp", "saved.sm", "reopened.ksp"))
    run(exe, work, "--migrate-project", source, current_ksp)
    model = json.loads(current_ksp.read_bytes())
    _, props = current(model, family)
    assert props["allowInput"] and props["sameMonitor"]
    props.update(sameMonitor=False, inputAddress="LW37")
    current_ksp.write_text(json.dumps(model, ensure_ascii=False), "utf-8")
    run(exe, work, "--export-native-project", current_ksp, saved)
    prefix = "object[0].display."
    lock, address = ("20", "21") if ascii_control else ("27", "28")
    expected = edit(source.read_bytes(), layout(exe, work, source),
                    {prefix+lock: 0, prefix+address+".0": "LW37", prefix+address+".4": "37"})
    assert saved.read_bytes() == expected
    run(exe, work, "--migrate-project", saved, reopened)
    assert current(json.loads(reopened.read_bytes()), family)[1] == props
    routes = {}
    for cli in ROUTES:
        part_dir = work / cli
        run(exe, work, cli, saved, part_dir)
        record = (part_dir / "ControlPara.dat").read_bytes()
        assert record[0x10a] == 1 and record[linked_byte] == 0
        assert struct.unpack_from("<I", record, monitor_descriptor+8)[0] == monitor
        assert struct.unpack_from("<I", record, input_descriptor+8)[0] == 37
        assert record[input_descriptor+5] == 1
        routes[cli] = {p: sha((part_dir/p).read_bytes()) for p in ("ControlPara.dat", *NAMES)}
        if cli == "--compile-project":
            manifest = json.loads(run(exe, work, "--verify-compiled-package", part_dir))
            assert manifest["complete"] and not manifest.get("offlineOnly", False)
    assert routes[ROUTES[0]] == routes[ROUTES[1]]

    # The same linked property can re-enable monitoring while preserving the independent draft.
    _, live = current(model, family)
    live["sameMonitor"] = True
    linked_sm = work / "linked.sm"
    current_ksp.write_text(json.dumps(model, ensure_ascii=False), "utf-8")
    run(exe, work, "--export-native-project", current_ksp, linked_sm)
    assert linked_sm.read_bytes() == edit(expected, layout(exe, work, saved), {prefix+lock: 1})
    linked_dir = work / "linked-payload"
    run(exe, work, "--compile-project", linked_sm, linked_dir)
    linked = (linked_dir / "ControlPara.dat").read_bytes()
    assert linked[linked_byte] == 1 and struct.unpack_from("<I", linked, input_descriptor+8)[0] == monitor

    # The monitor still fits the AMT SRAM. The independent active input crosses its upper boundary.
    live.update(sameMonitor=False, inputAddress="LW4094" if ascii_control else "LW4096")
    model["targetModel"] = "AMT070W124-L800X480R"
    model.pop("nativeSourceSnapshot", None)
    current_ksp.write_text(json.dumps(model, ensure_ascii=False), "utf-8")
    rejected = work / "input-overflow"
    reply = json.loads(run(exe, work, "--compile-project", current_ksp, rejected, success=False))
    assert not rejected.exists() and "LW" in reply["message"], reply
    return {"source": sha(expected), "routes": routes, "monitor": f"LW{monitor}", "input": "LW37",
            "linkedDraftRetained": True, "olderModelInputOverflowRejected": True}


def main():
    """Run public compiler and SM import/export with original and generated project inputs."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("--scratch", required=True, type=Path)
    parser.add_argument("--receipt", type=Path)
    args = parser.parse_args()
    with TemporaryDirectory(dir=args.scratch.resolve()) as folder:
        stages = {family:exercise(args.exe.resolve(), Path(folder), family) for family in ("number","ascii")}
        input_roundtrip = Path(folder) / "number-input-roundtrip"
        input_roundtrip.mkdir()
        stages["numericConstantInput"] = exercise_numeric_input(args.exe.resolve(), input_roundtrip)
        for family in ("number", "ascii"):
            split = Path(folder) / (family + "-split-input")
            split.mkdir()
            stages[family + "SplitInput"] = exercise_split_input(args.exe.resolve(), split, family)
    receipt = {"exeSHA256":sha(args.exe.read_bytes()), "stages":stages}
    if args.receipt:
        args.receipt.write_text(json.dumps(receipt, ensure_ascii=False, indent=2)+"\n","utf8")
    print("24 compiler and media runs passed, including numeric and ASCII split input and address bounds")


if __name__ == "__main__":
    main()
