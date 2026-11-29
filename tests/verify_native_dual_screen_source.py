"""Verify source navigation and startup selection in the V122 AMZ 000/009 pair."""
# 20261129-18 add

import argparse
import json
from pathlib import Path
from tempfile import TemporaryDirectory

from verify_amz_local_page_io import edit, layout, value
from verify_native_bar_chart_compile import sha
from verify_native_drawing_drafts import run


SOURCES = {"AMZ-DUAL-000-009.sm": "a65cae8f9556940e8df0360b59729080ed35a1c984121ae863cb4dfde3c2599a",
           "AMZ-DUAL-START-009.sm": "c90511ef963d830b54889f58803fcb5bfdb68d2787787e1fccac60d199ab2c7c"}
FIRST = "object[0].screen."
SECOND = "page[1].object[0].screen."


def migrate(exe, work, source, label):
    """Migrate through the ordinary public source loader."""
    ksp = work / f"{label}.ksp"
    run(exe, work, "--migrate-project", source, ksp)
    return json.loads(ksp.read_bytes())


def export(exe, work, model, label, success=True):
    """Save an editable KSP with the original bytes still attached."""
    ksp, sm = work / f"{label}-edited.ksp", work / f"{label}.sm"
    ksp.write_text(json.dumps(model, ensure_ascii=False), encoding="utf8")
    run(exe, work, "--export-native-project", ksp, sm, success=success)
    return sm


def details(model):
    """Read all ordered pages, runtime actions and stable target IDs for the compiler."""
    return {"numbers": [p["number"] for p in model["pages"]],
            "order": model["pageOrder"], "active": model["activePageId"], "startup": model["startupPageId"],
            "actions": [p["objects"][0]["screenButton"]["action"] for p in model["pages"]],
            "targets": [p["objects"][0]["screenButton"]["screenPageId"] for p in model["pages"]]}


def original(exe, work, samples):
    """Verify original navigation, startup independence and whole-file no-op round-trips."""
    models, bytes_by_name, report = [], [], {}
    for i, (label, fingerprint) in enumerate(SOURCES.items()):
        source = samples / label
        raw = source.read_bytes()
        if sha(raw) != fingerprint:
            raise ValueError("the test needs the named independent original source")
        model = migrate(exe, work, source, f"original-{i}")
        expected = {"numbers": [0, 9], "order": ["page-1", "page-2"], "active": "page-1",
                    "startup": f"page-{i + 1}", "actions": [0, 1], "targets": ["page-2", "page-1"]}
        if details(model) != expected or [len(p["objects"]) for p in model["pages"]] != [1, 1]:
            raise ValueError(f"wrong full dual-page model: {details(model)}")
        if export(exe, work, model, f"roundtrip-{i}").read_bytes() != raw:
            raise ValueError("unmodified dual-page project bytes changed")
        models.append(model)
        bytes_by_name.append(raw)
        report[label] = {"sha256": fingerprint, **expected}
    models[0]["startupPageId"] = models[1]["startupPageId"]
    if export(exe, work, models[0], "changed-startup").read_bytes() != bytes_by_name[1]:
        raise ValueError("editing the startup page differs from the second original SM")
    return models[1], report


def authored(exe, work, samples, model):
    """Edit a target and rename a startup page while preserving the verified index and unrelated data."""
    source = samples / "AMZ-DUAL-START-009.sm"
    raw, fields = source.read_bytes(), layout(exe, work, source)
    page, target = model["pages"]
    target["name"] = "P2-RENAMED"
    renamed = export(exe, work, model, "rename-target")
    expected = {"config.head.4": "P2-RENAMED", "page[1].head.18": "P2-RENAMED", FIRST + "1": "P2-RENAMED"}
    if renamed.read_bytes() != edit(raw, fields, expected):
        raise ValueError("target rename should change exactly the startup, target label and page-name fields")
    button = page["objects"][0]["screenButton"]
    button["screenPageId"] = page["id"]
    target["objects"][0]["screenButton"]["action"] = 0
    changed = export(exe, work, model, "new-target-and-action")
    expected.update({FIRST + "0": 0, FIRST + "1": page["name"], SECOND + "2": 0})
    if changed.read_bytes() != edit(raw, fields, expected):
        raise ValueError("target and navigation edits did not follow the exact source fields")
    reopened = migrate(exe, work, changed, "edited-reopened")
    if details(reopened) != details(model):
        raise ValueError("edited target or action changed after reopening")
    return {"changedFields": sorted(expected), "resultSha256": sha(changed.read_bytes()), "model": details(reopened)}


def refused(exe, work, samples):
    """Keep all pages structurally available when semantic topology or target fields are invalid."""
    source = samples / "AMZ-DUAL-000-009.sm"
    raw, fields = source.read_bytes(), layout(exe, work, source)
    cases = {
        "index-name-conflict": {FIRST + "0": 0},
        "invalid-startup": {"config.head.4": "MISSING"},
        "other-number": {"page[1].head.19": "008"},
        "window-action": {SECOND + "2": 2},
    }
    for label, changes in cases.items():
        candidate = work / f"invalid-{label}.sm"
        candidate.write_bytes(edit(raw, fields, changes))
        output = work / f"invalid-{label}.ksp"
        run(exe, work, "--migrate-project", candidate, output, success=False)
        if output.exists():
            raise ValueError(f"an unsupported source projected a portable model: {label}")
        archive = work / f"archived-{label}.sm"
        run(exe, work, "--resave-native-source", candidate, archive)
        retained = archive.read_bytes()
        if retained != candidate.read_bytes() or value(retained, layout(exe, work, archive), "project.pages.count") != 2:
            raise ValueError(f"retained source lost bytes or pages: {label}")
    return list(cases)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", required=True, type=Path)
    parser.add_argument("--originals", required=True, type=Path)
    parser.add_argument("--scratch", required=True, type=Path)
    parser.add_argument("--receipt", type=Path)
    args = parser.parse_args()
    exe, samples = args.exe.resolve(strict=True), args.originals.resolve(strict=True)
    with TemporaryDirectory(dir=args.scratch.resolve(strict=True), prefix="dual-screen-") as name:
        work = Path(name)
        model, evidence = original(exe, work, samples)
        report = {"exeSha256": sha(exe.read_bytes()), "originals": evidence,
                  "edited": authored(exe, work, samples, model), "refused": refused(exe, work, samples)}
    if args.receipt:
        args.receipt.write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n", encoding="utf8")
    print(json.dumps({"originals": len(evidence), "changedFields": len(report["edited"]["changedFields"]),
                      "refused": len(report["refused"])}))


if __name__ == "__main__":
    main()
