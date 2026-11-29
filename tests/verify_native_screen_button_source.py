"""Verify retained V122 navigation edits without opening a panel."""
# 20261129-12 add

import argparse
import hashlib
import json
from pathlib import Path
import struct
from tempfile import TemporaryDirectory
from zipfile import ZipFile
import zlib

from verify_amz_local_page_io import edit, layout, value
from verify_native_drawing_drafts import ROOT, git_blob, run


FROZEN = "docs/stage4-evidence/screen-button/native"
SCREEN = "object[0].screen."
AMZ_CASES = {
    "RETURN": ("action", 1, "2"),
    "FLAG3-OFF": ("requireLogin", False, "3"),
    "FLAG5-OFF": ("changeLevel", False, "5"),
}


def store(path, data):
    """Write a fixture or edited model inside the current private test directory."""
    if isinstance(data, bytes):
        path.write_bytes(data)
    else:
        path.write_text(json.dumps(data, ensure_ascii=False), encoding="utf8")
    return path


def migrate(exe, work, source, label):
    """Open a complete native stream with the public model loader."""
    ksp = work / f"{label}.ksp"
    run(exe, work, "--migrate-project", source, ksp)
    model = json.loads(ksp.read_bytes())
    control, = model["pages"][0]["objects"]
    if control["type"] != "screen" or control["address"] or "bitButton" in control:
        raise ValueError("native subtype 2 was not projected as an address-free screen button")
    return model, control["screenButton"]


def export(exe, work, model, label):
    """Serialize one authored model through the normal SM exporter."""
    ksp = store(work / f"{label}-edit.ksp", model)
    saved = work / f"{label}.sm"
    run(exe, work, "--export-native-project", ksp, saved)
    return saved


def original_and_edited(exe, work, source):
    """Check no-op bytes, isolated navigation edits and the linked page-name mirror."""
    raw = source.read_bytes()
    fields = layout(exe, work, source)
    original, button = migrate(exe, work, source, "read-original")
    page, = original["pages"]
    if (button["action"], button["screenPageId"], button["requireLogin"],
        button["changeLevel"], button["newLevel"]) != (0, page["id"], True, True, 1):
        raise ValueError("the retained self-target or its options were misread")
    if export(exe, work, original, "byte-exact").read_bytes() != raw:
        raise ValueError("untouched native source bytes changed")

    button.update(action=1, requireLogin=False, changeLevel=False, newLevel=6)
    edited = export(exe, work, original, "return-options")
    expected = {SCREEN + "2": 1, SCREEN + "3": 0, SCREEN + "5": 0, SCREEN + "6": 6}
    if edited.read_bytes() != edit(raw, fields, expected):
        raise ValueError("return/options rewrote bytes outside their four fields")
    reopened, returned = migrate(exe, work, edited, "read-return")
    if returned != button:
        raise ValueError("reopened return options changed")

    returned["action"] = 0
    renamed = "\u753b\u9762_SCREEN_LINK_\u7532"
    reopened["pages"][0]["name"] = renamed
    saved = export(exe, work, reopened, "renamed-self")
    expected.pop(SCREEN + "2")
    expected.update({name: renamed for name in ("page.head.18", "config.head.4", "config.head.11",
                                                "trailer.settings.11", SCREEN + "1")})
    if saved.read_bytes() != edit(raw, fields, expected):
        raise ValueError("self destination and page name were not updated together")
    after, reread = migrate(exe, work, saved, "read-renamed")
    if reread != returned or after["pages"][0]["name"] != renamed:
        raise ValueError("the renamed self target did not reopen")
    return raw, fields


def compare_original_amz(exe, work, originals):
    """Reproduce three independent original GUI edits as full-file exact matches."""
    src = originals / "AMZ-SCREEN-BUTTON-BASE.sm"
    source = src.read_bytes()
    fields = layout(exe, work, src)
    for label, (key, new, field) in AMZ_CASES.items():
        expected = (originals / f"AMZ-SCREEN-BUTTON-{label}.sm").read_bytes()
        if expected != edit(source, fields, {SCREEN + field: int(new)}):
            raise ValueError(f"original GUI edit is not isolated: {label}")
        model, button = migrate(exe, work, src, f"amz-read-{label}")
        button[key] = new
        if export(exe, work, model, "amz-" + label).read_bytes() != expected:
            raise ValueError(f"Lite output differs from the original edit: {label}")


def verify_original_package(exe, work, file):
    """Bind the recompiled V5.1 media record to the retained source it contains."""
    with ZipFile(file) as archive:
        names = archive.namelist()
        if len(names) != len(set(names)) or archive.testzip() is not None:
            raise ValueError("the original screen-button media archive has duplicate or corrupt members")
        snapshot = archive.read("upLoad.knr")
        record = archive.read("ControlPara.dat")
    reader = zlib.decompressobj()
    raw = reader.decompress(snapshot[4:], 16 * 1024 * 1024)
    if not reader.eof or reader.unused_data or len(raw) != int.from_bytes(snapshot[:4], "big"):
        raise ValueError("the original media source is not one complete bounded KNR stream")
    source = store(work / "original-media.sm", raw)
    fields = layout(exe, work, source)
    source_fields = [value(raw, fields, SCREEN + str(offset)) for offset in range(7)]
    index, target_name, action, login, opaque, change_level, level = source_fields
    compiled = struct.unpack_from("<4I", record, 0x118)
    if (len(record) != 640 or record[0] != 10 or struct.unpack_from("<H", record, 0x106)[0] != 2 or
        value(raw, fields, "object[0].switch.mode") != 2 or record[0x10C:0x10E] != bytes((login, change_level)) or
        compiled != (action, opaque, index, level)):
        raise ValueError("original subtype-2 DAT does not match its archived SM fields")
    model, button = migrate(exe, work, source, "read-original-media")
    if (index, target_name, button["action"], button["requireLogin"], button["changeLevel"], button["newLevel"]) != (
            0, model["pages"][0]["name"], action, bool(login), bool(change_level), level):
        raise ValueError("original media source did not reopen with its verified navigation properties")
    if export(exe, work, model, "original-media-resaved").read_bytes() != raw:
        raise ValueError("source extracted from the user's original package did not round-trip byte-exactly")
    return {"archiveSha256": hashlib.sha256(file.read_bytes()).hexdigest(), "membersWithVerifiedCrc": len(names),
            "archiveSourceSha256": hashlib.sha256(raw).hexdigest(), "archiveSourceBytes": len(raw),
            "originalControlParaSha256": hashlib.sha256(record).hexdigest(), "controlType": 10, "controlSubtype": 2,
            "sourceFields": source_fields, "fieldsInt32LeAt118Through124": list(compiled)}


def refusals(exe, work, original, raw, fields):
    """Retain the archive and deny unsupported active targets, topology and device compilation."""
    multi_template = ROOT / "tests/fixtures/native-source/multipage/C-third-page-number9.sm"
    multi_data = multi_template.read_bytes()
    multi_fields = layout(exe, work, multi_template)
    root = raw[fields["object[0].movable"]["start"]:fields["object[0].z"]["end"]]
    count = multi_fields["page.objects.count"]
    multi = multi_data[:count["start"]] + b"\0\0\0\x01" + root + multi_data[count["end"]:]
    cases = {
        "unsupported-target": edit(raw, fields, {SCREEN + "0": 1}),
        "unsupported-window": edit(raw, fields, {SCREEN + "2": 2}),
        "unsupported-monitor": edit(raw, fields, {"object[0].switch.248.5": 1}),
        "full-multipage": multi,
    }
    for label, source in cases.items():
        sm = store(work / f"{label}.sm", source)
        saved = work / f"{label}-archive.sm"
        run(exe, work, "--resave-native-source", sm, saved)
        if saved.read_bytes() != source:
            raise ValueError(f"the source archive was altered: {label}")
        out = work / f"{label}.ksp"
        run(exe, work, "--migrate-project", sm, out, success=False)
        if out.exists():
            raise ValueError(f"an unverified screen model was published: {label}")
    full = work / "full-multipage.sm"
    if value(multi, layout(exe, work, full), "project.pages.count") != 3:
        raise ValueError("the archive did not retain all three original pages")
    empty_ksp = work / "empty-multipage.ksp"
    run(exe, work, "--migrate-project", multi_template, empty_ksp)
    model = json.loads(empty_ksp.read_bytes())
    source_model, _ = migrate(exe, work, original, "for-multipage-export")
    model["pages"][0]["objects"] = source_model["pages"][0]["objects"]
    ksp = store(work / "multi-screen-edit.ksp", model)
    out = work / "multi-screen-edit.sm"
    run(exe, work, "--export-native-project", ksp, out, success=False)
    if out.exists():
        raise ValueError("an unverified multipage screen edit produced an SM")
    # The original single-page AMT fixture is a supported device case.
    single = work / "device-single"
    run(exe, work, "--compile-project", original, single)
    run(exe, work, "--verify-compiled-package", single)
    unsupported = work / "device-multi"
    run(exe, work, "--compile-project", full, unsupported, success=False)
    if unsupported.exists():
        raise ValueError("unverified multi-page device package was published")


def main():
    """Run the byte comparisons and topology safeguards in one private directory."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", type=Path, required=True)
    parser.add_argument("--scratch", type=Path, required=True)
    parser.add_argument("--amz-samples", type=Path)
    parser.add_argument("--original-kns", type=Path)
    parser.add_argument("--receipt", type=Path)
    args = parser.parse_args()
    exe = args.exe.resolve(strict=True)
    result = {"exeSha256": hashlib.sha256(exe.read_bytes()).hexdigest(),
              "unchangedFactory": True, "originalAmzEditsExact": len(AMZ_CASES) if args.amz_samples else 0,
              "verifiedScreenEdits": 5, "unsupportedSourceCases": 5, "unsupportedDeviceCases": 1, "singleDeviceCompiled": True}
    with TemporaryDirectory(prefix="screen-source-", dir=args.scratch.resolve(strict=True)) as name:
        work = Path(name)
        source = store(work / "factory.sm", git_blob(FROZEN, "screen-button-default.sm"))
        raw, fields = original_and_edited(exe, work, source)
        refusals(exe, work, source, raw, fields)
        if args.amz_samples:
            compare_original_amz(exe, work, args.amz_samples.resolve(strict=True))
        if args.original_kns:
            result["originalPackage"] = verify_original_package(exe, work, args.original_kns.resolve(strict=True))
    if args.receipt:
        store(args.receipt, result)
    print(json.dumps(result))


if __name__ == "__main__":
    main()
