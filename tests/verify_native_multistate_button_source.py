"""Verify V122 multi-state button canvas import and retained-source edits."""
# 20261129-9 add
import argparse
import json
from pathlib import Path
import tempfile

from verify_amz_local_page_io import edit, layout
from verify_native_drawing_drafts import ROOT, git_blob, run


SOURCE_FOLDER = "docs/stage4-evidence/multi-state-button/native"
SOURCES = (
    "multi-state-button-default.sm",
    "state3-after-shrink-regrow.sm",
    "state3-state2-marked-noimage.sm",
)
PREFIX = "object[0]."


def read_model(executable, temporary, source, target):
    """Use the normal migration entry and inspect the independent model object."""
    run(executable, temporary, "--migrate-project", source, target)
    project = json.loads(target.read_bytes())
    objects = project["pages"][0]["objects"]
    assert len(objects) == 1 and objects[0]["type"] == "multistate"
    assert "bitButton" not in objects[0] and not objects[0].get("address")
    return project, objects[0]["multiStateButton"]


def changed_fields(executable, temporary, original, actual):
    """Compare each encoded primitive even when a string edit shifts later spans."""
    before, after = [layout(executable, temporary, source) for source in (original, actual)]
    first, second = original.read_bytes(), actual.read_bytes()
    assert before.keys() == after.keys()
    return {
        key for key, field in before.items()
        if first[field["start"]:field["end"]] != second[after[key]["start"]:after[key]["end"]]
    }


def verify_source(executable, temporary, name):
    """Assert unchanged source bytes, a real editor edit and a second semantic reopen."""
    source = temporary / name
    model = temporary / (source.stem + ".ksp")
    output = temporary / (source.stem + "-saved.sm")
    reopened = temporary / (source.stem + "-reopened.ksp")
    reference = git_blob(SOURCE_FOLDER, name)
    source.write_bytes(reference)
    project, button = read_model(executable, temporary, source, model)
    assert button["stateCount"] == 3 and len(button["extraStates"]) == 1
    assert button["monitorAddress"] == button["writeAddress"] == "LW0"
    assert button["dataType"] == 0 and button["action"] == 0
    if "marked" in name:
        assert not button["extraStates"][0]["useImage"]
        assert button["extraStates"][0]["sharedText"] == "C15_STATE2_KEEP"
    run(executable, temporary, "--export-native-project", model, output)
    assert output.read_bytes() == reference, name
    output.unlink()
    button.update(action=1, dataType=1, monitorAddress="LW37", writeAddress="LW38")
    model.write_text(json.dumps(project, ensure_ascii=False), encoding="utf-8")
    run(executable, temporary, "--export-native-project", model, output)
    expected = {PREFIX + "multi.operation", PREFIX + "multi.head.0"}
    expected.update(PREFIX + f"multi.address{index}.{part}" for index in range(2) for part in (0, 4))
    assert changed_fields(executable, temporary, source, output) == expected
    _, roundtrip = read_model(executable, temporary, output, reopened)
    assert roundtrip == button
    return source, project, button, model


def verify_unsupported(executable, temporary, source, project, button, model):
    """Keep unsupported state-list edits and value mappings in the archival editor."""
    output = temporary / "must-not-exist.sm"
    button["stateCount"] = 2
    button["extraStates"] = []
    model.write_text(json.dumps(project, ensure_ascii=False), encoding="utf-8")
    run(executable, temporary, "--export-native-project", model, output, success=False)
    assert not output.exists()
    fields = layout(executable, temporary, source)
    invalid = temporary / "nonconsecutive-state.sm"
    invalid.write_bytes(edit(source.read_bytes(), fields, {PREFIX + "multi.value[2]": 0}))
    run(executable, temporary, "--migrate-project", invalid, output, success=False)
    assert not output.exists()


def verify_new_source(executable, temporary):
    """Export a normal Lite-authored three-state object without a retained source project."""
    sample = ROOT / "samples/stage4/multi-state-button.ksp"
    project = json.loads(sample.read_bytes())
    page = project["pages"][0]
    original = next(obj for obj in page["objects"] if obj["type"] == "multistate")
    page["objects"] = [original]
    project.update(projectName="KS Multi-state new source", targetModel="AMZ070W01")
    assert not project.get("nativeSourceSnapshot")
    original.update(name="TEST-MULTI", x=320, y=150, width=120, height=60, layer=6)
    button = original["multiStateButton"]
    button.update(stateCount=3, action=1, monitorAddress="LW37", writeAddress="LW38")
    button["extraStates"] = button["extraStates"][:1]
    extra = button["extraStates"][0]
    extra["sharedText"] = "STATE-2"
    extra["text"]["texts"] = {project["languages"][0]: "STATE-2"}
    model = temporary / "fresh.ksp"
    source = temporary / "fresh.sm"
    reopened = temporary / "fresh-reopened.ksp"
    model.write_text(json.dumps(project, ensure_ascii=False), encoding="utf-8")
    run(executable, temporary, "--export-native-project", model, source)
    result, found = read_model(executable, temporary, source, reopened)
    assert result["projectName"] == project["projectName"]
    obj = result["pages"][0]["objects"][0]
    for key in ("name", "width", "height", "x", "y", "layer"):
        assert obj[key] == original[key], (key, obj[key], original[key])
    for key in ("stateCount", "action", "monitorAddress", "writeAddress"):
        assert found[key] == button[key]
    assert found["extraStates"][0]["sharedText"] == "STATE-2"
    saved = temporary / "fresh-resaved.sm"
    run(executable, temporary, "--export-native-project", reopened, saved)
    assert source.read_bytes() == saved.read_bytes()


def main():
    """Check three distinct original streams in an isolated temporary directory."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", type=Path, required=True)
    args = parser.parse_args()
    executable = args.exe.resolve()
    with tempfile.TemporaryDirectory(dir=ROOT / "build", prefix="multistate-source-") as directory:
        temporary = Path(directory)
        for name in SOURCES:
            source, project, button, model = verify_source(executable, temporary, name)
        verify_unsupported(executable, temporary, source, project, button, model)
        verify_new_source(executable, temporary)
    print("Three original V122 sources and a new Lite project passed the multi-state source round-trips.")


if __name__ == "__main__":
    main()
