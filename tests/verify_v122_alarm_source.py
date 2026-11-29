"""Check retained V122 local bit alarm source against original SM blobs and typed spans."""
# 20261129-21 add
import argparse
import hashlib
import json
from pathlib import Path
from tempfile import TemporaryDirectory

from verify_amz_local_page_io import layout, value
from verify_native_drawing_drafts import ROOT, git_blob, objects, run


EVIDENCE = "docs/stage4-evidence"
CASES = (
    ("alarm-bar", "alarm-bit-registration.sm", None, "2f4f0afc777a536a9b4ddd5e73b935cf1bea13174228a4a4f32116a13bcc67fa"),
    ("alarm-bar", "alarm-default.sm", "alarmbar", "6a036e0defa26debf2e34572143afeabdc11fcf6e1952d1e2f9d82a873a56ca1"),
    ("alarm-display", "alarm-display-default.sm", "alarmdisplay", "183b821250b18450dd25e523eb52b3ef0049fa63068af9fa125dfb2b4fe7570e"),
    ("alarm-display", "alarm-display-custom.sm", "alarmdisplay", "d54d19f3d9d7526256bf7108a3cf07253224990e287b4e2795ede937c795f85a"),
    ("history-alarm", "history-alarm-default.sm", "historyalarm", "f6bea40885204f6726612129e049b90534e1d83786e13a308ded3c74484ee0fa"),
    ("history-alarm", "history-alarm-custom.sm", "historyalarm", "03712abbc30cf679f8c9c8c92ec70de72d3acbc9acd51147216652072d24ff64"),
)


def registration(model):
    """Select the sole active global alarm registration, even in a project without alarm objects."""
    node, = [node for node in model["configurationNodes"] if node["kind"] == "alarm"]
    assert node["active"] and node["implemented"] and node["ownerPageId"] == ""
    return node["properties"]


def allowed_edit(name):
    """Identify the primitive ranges touched by the tested editor actions."""
    return (
        name in ("config.d4.0", "config.d4.4", "object[0].group.metadata-name", "object[0].private.5",
                 "object[0].child[0].rectangle.6")
        or name.startswith("config.108[")
        or name.startswith("object[0].child[") and name.endswith(
            (".rectangle.9", ".rectangle.10", ".text.tail.10", ".text.tail.11", ".stroke.3", ".stroke.4")
        )
    )


def verify_case(exe, work, family, name, object_type, identity):
    """Check exact untouched output, permitted edits, and preservation of unknown fields."""
    source = work / name
    raw = git_blob(EVIDENCE + "/" + family + "/native", name)
    assert hashlib.sha256(raw).hexdigest() == identity
    source.write_bytes(raw)
    project = work / "imported.ksp"
    run(exe, work, "--migrate-project", source, project)
    model = json.loads(project.read_bytes())
    properties = registration(model)
    assert properties["readAddress"] == "LB0" and properties["scanSeconds"] == 1 and properties["count"] == 2
    assert [row["messages"]["中文"] for row in properties["rows"]] == ["ALM1", "ALM2"]
    bilingual = "custom" in name
    if bilingual:
        assert all(row["messages"]["English"] == "" for row in properties["rows"])
    if object_type:
        obj, = objects(model)
        assert obj["type"] == object_type
        assert (obj["x"], obj["y"], obj["width"], obj["height"]) == (
            160 if object_type == "alarmbar" else 150, 120, 320, 60 if object_type == "alarmbar" else 160
        )
        if object_type != "alarmbar":
            display = obj["alarmDisplay"]
            assert display["showDate"] == display["showTime"] == (not bilingual)
            assert (display["fontSize"], display["rows"]) == ((24, 20) if bilingual else (16, 5))
            if bilingual:
                assert display["captions"]["English"] == {"message": "EN Message", "date": "EN Date", "time": "EN Time"}
                assert display["frameColor"] == "#0000ff" and display["titleColor"] == "#ff0000"
    else:
        assert not objects(model)
    no_change = work / "unchanged.sm"
    run(exe, work, "--export-native-project", project, no_change)
    assert no_change.read_bytes() == raw, f"{name}: the no-op round trip changed retained bytes"
    properties["readAddress"] = "LB37"
    properties["rows"][0]["used"] = False
    properties["rows"][0]["messages"]["中文"] = "本地报警编辑"
    if bilingual:
        properties["rows"][0]["messages"]["English"] = "Edited message"
    if object_type:
        obj["x"] += 7
        obj["y"] += 11
        obj["name"] = "Moved alarm"
        if object_type == "alarmbar":
            obj["alarmBar"]["frameColor"] = "#123456"
    edited = work / "edited.sm"
    project.write_text(json.dumps(model, ensure_ascii=False), encoding="utf-8")
    run(exe, work, "--export-native-project", project, edited)
    first, last = layout(exe, work, source), layout(exe, work, edited)
    assert first.keys() == last.keys()
    modified = edited.read_bytes()
    for field in first:
        if not allowed_edit(field):
            assert raw[first[field]["start"]:first[field]["end"]] == modified[last[field]["start"]:last[field]["end"]], field
    assert value(modified, last, "config.d4.0") == "LB37"
    assert value(modified, last, "config.108[0].1") == "本地报警编辑"
    run(exe, work, "--migrate-project", edited, project)
    reopened = json.loads(project.read_bytes())
    assert registration(reopened) == properties
    if object_type:
        moved, = objects(reopened)
        assert (moved["x"], moved["y"], moved["name"]) == (obj["x"], obj["y"], obj["name"])
        key = "alarmBar" if object_type == "alarmbar" else "alarmDisplay"
        assert moved[key] == obj[key]
        obj["width"] += 1
        project.write_text(json.dumps(model, ensure_ascii=False), encoding="utf-8")
        run(exe, work, "--export-native-project", project, edited, success=False)
        assert edited.read_bytes() == modified, "failed resize must leave the previous output unchanged"
    return name


def main():
    """Run the checks inside one auto-cleaned Z-drive build directory."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("--scratch", type=Path, default=ROOT / "build")
    args = parser.parse_args()
    exe = args.exe.resolve()
    with TemporaryDirectory(prefix="v122-alarm-source-", dir=args.scratch.resolve(strict=True)) as temp:
        work = Path(temp)
        for case in CASES:
            print(verify_case(exe, work, *case))
        source = work / "condition.sm"
        project = work / "unsupported.ksp"
        source.write_bytes(git_blob(EVIDENCE + "/alarm-bar/native", "alarm-condition.sm"))
        run(exe, work, "--migrate-project", source, project, success=False)
        assert not project.exists(), "active condition alarm must not produce a lossy project"


if __name__ == "__main__":
    main()
