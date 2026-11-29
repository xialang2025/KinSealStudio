"""Round-trip the project editor's clock fields through V122 SM and normal device compilation."""
# 20261129-10 add

from pathlib import Path
from tempfile import TemporaryDirectory
import argparse
import json
import struct
import zipfile

from verify_amz_local_page_io import edit, layout, sha, value
from verify_native_drawing_drafts import ROOT, run
from verify_native_system_clock import original_clocks


SOURCE = ROOT / "tests/fixtures/native-source/data-display/time-amz-v51.sm"
ORIGINAL_CASES = (
    ("seconds-native", "AMZ-RTC-SECONDS-NATIVE-SAVED.sm", "native-time-final",
     (0, 1), "63ec566c55c3800dac70d9412c22eca0dfc8c1a096964ac9110c1d59cd4b22b9"),
    ("date-native", "AMZ-RTC-DATE-NATIVE-SAVED.sm", "native-date-final",
     (8, 1), "69174d99ec298af6f86e8657d84a4e6fee4a61f471d89a27ca19115a0a2c2a4a"),
)
FLAG_PREFIX = "object[0].display."
PREVIEW = "object[0].child[0].text.head.4"
CASES = (
    ("date", (1, 0, 0), 2, 0, "YYYY-MM-DD"),
    ("seconds", (0, 1, 0), 0, 1, " HH:MM:SS"),
    ("weekday", (0, 0, 1), 0, 0, "(Mon)"),
    ("date-clock", (1, 1, 0), 0, 1, "YYYY/MM/DD HH:MM:SS"),
    ("date-weekday-clock", (1, 1, 1), 8, 3, "DD-MM-YYYY (Mon) HH-MM-SS"),
)


def time_model(doc):
    """Find the single clock in the current public project model."""
    return doc["pages"][0]["objects"][0]["timeDisplay"]


def exercise(exe, work):
    """Compare only the intended stream fields, then load both generated device records."""
    raw = SOURCE.read_bytes()
    fields = layout(exe, work, SOURCE)
    start = work / "clock.ksp"
    run(exe, work, "--migrate-project", SOURCE, start)
    initial = start.read_bytes()
    rows = []
    for name, flags, date_format, time_format, text in CASES:
        case = work / name
        case.mkdir()
        project = json.loads(initial)
        model = time_model(project)
        model.update(showDate=bool(flags[0]), showTime=bool(flags[1]), showWeek=bool(flags[2]),
                     dateFormat=date_format, timeFormat=time_format)
        draft, native, restored = (case / filename for filename in ("input.ksp", "input.sm", "restored.ksp"))
        draft.write_text(json.dumps(project, ensure_ascii=False), "utf-8")
        run(exe, case, "--export-native-project", draft, native)
        changes = {FLAG_PREFIX + str(k): flag for k, flag in zip((10, 11, 12), flags)}
        changes.update({FLAG_PREFIX + "6": date_format, FLAG_PREFIX + "7": time_format})
        changes.update({FLAG_PREFIX + "14": text, PREVIEW: text})
        assert native.read_bytes() == edit(raw, fields, changes), name
        new_fields = layout(exe, case, native)
        assert value(native.read_bytes(), new_fields, PREVIEW) == text
        run(exe, case, "--migrate-project", native, restored)
        assert time_model(json.loads(restored.read_bytes())) == model
        records = []
        for route in ("--compile-project", "--compile-native-media-parts"):
            target = case / route
            run(exe, case, route, native, target)
            record = (target / "ControlPara.dat").read_bytes()
            assert len(record) == 640 and record[0] == 17 and record[0x108:0x10b] == bytes(flags)
            assert struct.unpack_from("<HH", record, 0x11a) == (date_format, time_format)
            records.append(record)
        assert records[0] == records[1]
        rows.append(dict(case=name, source=sha(native.read_bytes()), record=sha(records[0]), preview=text))

    # The original compiler trusts the typed indices when the two preview copies are stale.
    stale_source, stale_model, preserved = (work / n for n in ("stale.sm", "stale.ksp", "preserved.sm"))
    stale_source.write_bytes(edit(raw, fields, {FLAG_PREFIX + "11": 1,
                                               FLAG_PREFIX + "14": "YYYY/MM/DD HH:MM:SS",
                                               PREVIEW: "YYYY/MM/DD HH:MM:SS"}))
    run(exe, work, "--migrate-project", stale_source, stale_model)
    assert time_model(json.loads(stale_model.read_bytes()))["timeFormat"] == 0
    run(exe, work, "--export-native-project", stale_model, preserved)
    assert preserved.read_bytes() == stale_source.read_bytes()
    stale_payload = work / "stale-payload"
    run(exe, work, "--compile-project", stale_source, stale_payload)
    assert struct.unpack_from("<H", (stale_payload / "ControlPara.dat").read_bytes(), 0x11c)[0] == 0
    return rows


def verify_original(exe, work, references):
    """Verify the two original editor saves and optionally compare their original media archives."""
    rows = []
    for name, filename, folder, indices, expected_hash in ORIGINAL_CASES:
        case = work / name
        case.mkdir()
        source = SOURCE.with_name(name + '-amz-v51.sm')
        raw = source.read_bytes()
        assert sha(raw) == expected_hash
        draft, restored = case / 'clock.ksp', case / 'roundtrip.sm'
        run(exe, case, '--migrate-project', source, draft)
        run(exe, case, '--export-native-project', draft, restored)
        assert restored.read_bytes() == raw, name
        ordinary, media = case / 'ordinary', case / 'media'
        run(exe, case, '--compile-project', source, ordinary)
        run(exe, case, '--verify-compiled-package', ordinary)
        row = dict(sample=name, source=expected_hash, roundtripExact=True, indices=list(indices))
        options = []
        if references:
            archive = references / folder / 'compile/load.kns'
            time = original_clocks(archive.read_bytes())['matchingSystemTime']
            options += ['--native-compile-time', time]
            if name == 'seconds-native':
                # The date capture was exported immediately after Save As. The source is the active document.
                options += ['--native-opened-project', references / filename]
        run(exe, case, '--compile-native-media-parts', source, media, *options)
        control = (media / 'ControlPara.dat').read_bytes()
        assert control == (ordinary / 'ControlPara.dat').read_bytes()
        assert control[0x108:0x10b] == bytes((1, 1, 0))
        assert struct.unpack_from('<HH', control, 0x11a) == indices
        if references:
            with zipfile.ZipFile(archive) as vendor:
                assert vendor.testzip() is None
                expected = {Path(n).name: vendor.read(n) for n in vendor.namelist()}
            exact, different, unavailable = [], {}, []
            for member, original in expected.items():
                generated = media / member
                if not generated.is_file():
                    unavailable.append(member)
                    continue
                actual = generated.read_bytes()
                if original == actual:
                    exact.append(member)
                else:
                    difference = [i for i, (a, b) in enumerate(zip(original, actual)) if a != b]
                    different[member] = dict(nativeLength=len(original), liteLength=len(actual),
                                             changedSpanBytes=len(difference), firstOffset=difference[0] if difference else None)
            native_control = expected['ControlPara.dat']
            used = {0, *range(4, 0x16), *range(0x108, 0x10d), *range(0x10e, 0x116),
                    *range(0x118, 0x11e), *range(0x120, 0x127)}
            assert len(native_control) == len(control) == 640
            assert all(native_control[i] == control[i] for i in used)
            assert {'SheetPara.dat', 'SheetPixel.dat', 'ControlPixel.dat', 'PicLenPara.dat'} <= set(exact)
            row.update(originalPackage=sha(archive.read_bytes()), originalClock=time, knownControlBytes=len(used),
                       exactMembers=exact, differentMembers=different, unavailableMembers=unavailable)
        rows.append(row)
    return rows


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", type=Path, required=True)
    parser.add_argument("--scratch", type=Path, required=True)
    parser.add_argument("--receipt", type=Path)
    parser.add_argument("--native-reference-root", type=Path)
    args = parser.parse_args()
    with TemporaryDirectory(dir=args.scratch.resolve()) as temporary:
        rows = exercise(args.exe.resolve(), Path(temporary))
        originals = verify_original(args.exe.resolve(), Path(temporary),
                                    args.native_reference_root.resolve() if args.native_reference_root else None)
    if args.receipt:
        evidence = dict(exe=sha(args.exe.read_bytes()), cases=rows, originals=originals)
        args.receipt.write_text(json.dumps(evidence, ensure_ascii=False, indent=2) + "\n", "utf-8")
    print(f"{len(rows)} clock modes and {len(originals)} original saves passed both device compilers")


if __name__ == "__main__":
    main()
