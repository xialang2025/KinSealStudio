"""Verify reopened scene stacking and static brush caches against complete original V5.1 KNRs."""
# 20261128-46 add
import argparse
import hashlib
import itertools
import json
from pathlib import Path
import re
import struct
import tempfile
import zlib

from verify_native_drawing_drafts import ROOT, git_blob, run


FIXTURES = ROOT / "tests/fixtures/native-source"
ORIGINAL = FIXTURES / "reopened-scene"
OPEN_DIR = r"Z:\Project\vscode_prj_temp\REA\KinSealStudio\build"
LIVE = (
    ("field-io-alarm/AMZ-IO-LW321.sm", "io-lw321.knr", r"amz-io-20261128\AMZ-IO-LW321.sm"),
    ("curve-reopen-amz/AMZ-LIVE-01.sm", "live01.knr", r"native-live-20261128-check\AMZ-LIVE-01.sm"),
    ("curve-reopen-amz/native-saved.sm", "live01-reopened.knr", r"native-live-20261128-check\native-saved.sm"),
)


def inspect(exe, work, raw):
    """Read validated, ordered root-field spans from the exact original or decompressed source."""
    p = work / "inspect.sm"
    p.write_bytes(raw)
    info = json.loads(run(exe, work, "--inspect-native-source", p))
    assert info["bodyValidated"] and info["sha256"] == hashlib.sha256(raw).hexdigest()
    roots, spans = {}, {}
    for field in info["fields"]:
        key = field["path"]
        span = slice(field["start"], field["end"])
        spans[key] = span
        match = re.fullmatch(r"object\[(\d+)\]\.(.+)", key)
        if match:
            roots.setdefault(int(match[1]), {})[match[2]] = raw[span]
    return list(roots.values()), spans


def lineage(source, result):
    """Identify each root using its complete field set, independently of the proposed sort or object names."""
    candidates = []
    for order in itertools.permutations(range(len(source))):
        differences = sum(sum(a.get(k) != b.get(k) for k in a.keys() | b.keys())
                          for a, b in zip((source[i] for i in order), result))
        candidates.append((differences, order))
    candidates.sort()
    assert len(source) == len(result) and (len(candidates) == 1 or candidates[0][0] < candidates[1][0])
    return candidates[0][1]


def snapshot(exe, work, source, *options):
    """Invoke the deployed archive-only action, checking that it leaves the input unchanged."""
    p, out = work / "test.sm", work / "generated.knr"
    p.write_bytes(source)
    out.unlink(missing_ok=True)
    run(exe, work, "--build-native-media-snapshot", p, out, *options)
    assert p.read_bytes() == source
    return out.read_bytes()


def compare(exe, work, raw, expected, path):
    """Compare complete compressed archives, root identity, and both preview colors to the original."""
    actual = snapshot(exe, work, raw, "--native-opened-project", path)
    source = inspect(exe, work, raw)[0]
    observed = inspect(exe, work, zlib.decompress(expected[4:]))[0]
    made = inspect(exe, work, zlib.decompress(actual[4:]))[0]
    expected_order = lineage(source, observed)
    assert lineage(source, made) == expected_order
    changed = []
    for i, (item, old) in enumerate(zip(made, observed)):
        changed.extend(f"object[{i}].{key}" for key in sorted(item.keys() | old.keys()) if item.get(key) != old.get(key))
        if int.from_bytes(item["type"], "big") == 28:
            for key in ("rectangle.4", "rectangle.6", "rectangle.7", "text.tail.0", "text.tail.1", "text.tail.2"):
                assert item[key] == old[key], (path, i, key, item[key].hex(), old[key].hex())
    return dict(order=expected_order, completeKnrExact=actual == expected, remainingRootFields=changed)


def controls(exe, work, raw):
    """Exercise alternate real depths, brush values, a mismatched style row and both non-open routes."""
    original, spans = inspect(exe, work, raw)
    for options in ((), ("--native-work-directory", r"X:\elsewhere")):
        after = inspect(exe, work, zlib.decompress(snapshot(exe, work, raw, *options)[4:]))[0]
        assert original == after
    data = bytearray(raw)
    for i, z in enumerate((4.0, 1.0, -2.0, 4.0)):
        data[spans[f"object[{i}].z"]] = struct.pack(">d", z)
    rgb = (0x23, 0x58, 0xaa)
    brush = struct.pack(">B5H", 1, 65535, *(v * 257 for v in rgb), 0)
    data[spans["object[0].rectangle.6"]] = brush
    data[spans["object[0].static.194[0].12"]] = struct.pack(">I", 14) + "#2358aa".encode("utf-16-be")
    # An independently inconsistent foreground row is outside the accepted color profile.
    data[spans["object[0].static.194[0].13"]] = struct.pack(">I", 14) + "#a67324".encode("utf-16-be")
    before = inspect(exe, work, data)[0]
    result = snapshot(exe, work, data, "--native-opened-project", r"X:\alternate\mixed-depths.sm")
    after = inspect(exe, work, zlib.decompress(result[4:]))[0]
    assert lineage(before, after) == (3, 0, 1, 2)
    assert after[1]["text.tail.1"] == brush and after[1]["text.tail.2"] == before[0]["text.tail.2"]
    # The same independent curve and table roots surround the text when a non-default opacity is used.
    for field in ("static.head.4", "static.194[0].14", "text.tail.7"):
        data[spans["object[0]." + field]] = struct.pack(">I", 73)
    consistent = snapshot(exe, work, data, "--native-opened-project", r"X:\alternate\opacity.sm")
    item = inspect(exe, work, zlib.decompress(consistent[4:]))[0][1]
    rgba = brush[:1] + struct.pack(">H", 73 * 257) + brush[3:]
    assert item["rectangle.6"] == rgba and item["text.tail.1"] == rgba
    assert item["rectangle.4"][1:3] == rgba[1:3] and item["text.tail.0"] == before[0]["text.tail.0"]
    assert item["text.tail.2"] == before[0]["text.tail.2"]
    data[spans["object[0].static.head.4"]] = struct.pack(">I", 74)
    inconsistent = snapshot(exe, work, data, "--native-opened-project", r"X:\alternate\conflict.sm")
    item = inspect(exe, work, zlib.decompress(inconsistent[4:]))[0][1]
    assert (item["text.tail.1"], item["rectangle.4"]) == (before[0]["text.tail.1"], before[0]["rectangle.4"])


def verify(exe, work):
    """Run three live inputs, eight stacking or brush witnesses and the single-item historical control."""
    result = {}
    for source, name, location in LIVE:
        raw, expected = (FIXTURES / source).read_bytes(), (ORIGINAL / name).read_bytes()
        path = OPEN_DIR + "\\" + location
        row = compare(exe, work, raw, expected, path)
        assert row["order"] == (3, 2, 1, 0)
        if name == "io-lw321.knr":
            assert row["completeKnrExact"]
            source_path = work / "media.sm"
            source_path.write_bytes(raw)
            run(exe, work, "--compile-native-media-parts", source_path, work / "media", "--native-opened-project", path)
            assert (work / "media/upLoad.knr").read_bytes() == expected and source_path.read_bytes() == raw
            controls(exe, work, raw)
        result[name] = row
    historical = ROOT / "docs/文件规则/样例/V122介质图库次序与原厂运行字段_20261128.json"
    rows = json.loads(historical.read_bytes())["historicalOpenedProjects"]["rows"]
    selected = ("static-odd2-", "/marker-a-r1/", "/marker-b-fixed-r1/", "two-objects-reopen", "two-polylines-reopen")
    for row in rows:
        ref = row["reference"]
        if any(key in ref for key in selected):
            raw = git_blob(ref, "input-native.sm")
            assert hashlib.sha256(raw).hexdigest() == row["source"]
            result[ref] = compare(exe, work, raw, git_blob(ref, "upLoad.knr"), row["openedProject"])
            if ref.endswith("static-odd2-opacity128-top"):
                # The original has two language rows. An unresolved active style must retain its own cached brushes.
                mutated = bytearray(raw)
                roots, spans = inspect(exe, work, raw)
                assert int.from_bytes(roots[1]["static.194.count"], "big") == 2
                mutated[spans["object[1].static.194[1].14"]] = struct.pack(">I", 94)
                archive = snapshot(exe, work, mutated, "--native-opened-project", row["openedProject"])
                rebuilt = inspect(exe, work, zlib.decompress(archive[4:]))[0][0]
                for key in ("rectangle.4", "rectangle.6", "rectangle.7", "text.tail.1", "text.tail.2"):
                    assert rebuilt[key] == roots[1][key], (ref, key)
    assert len(result) == 12
    return dict(exeSha256=hashlib.sha256(exe.read_bytes()).hexdigest(), cases=result)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("--scratch", type=Path, required=True)
    parser.add_argument("--receipt", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(dir=args.scratch.resolve()) as folder:
        evidence = verify(args.exe.resolve(), Path(folder))
    if args.receipt:
        args.receipt.write_text(json.dumps(evidence, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    print("12 original scene comparisons and separate context, depth and color controls passed")
