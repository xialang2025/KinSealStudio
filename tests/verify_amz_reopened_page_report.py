"""Compare the AMZ reopened drawing's local page-report row and page raster at both public entry points."""
# 20261128-42 add
import argparse
import hashlib
import json
from pathlib import Path
import tempfile
import zipfile

from verify_amz_local_page_io import FIELDS, ROUTES, ROOT, edit, layout, predicted, run


BASE = ROOT / "tests/fixtures/native-source/curve-reopen-amz"
TARGET = "731ebdfd55bc7fe8fa051029495afe529665530dd90cf01d7a9277d336351e91"
CHANGES = {"config.13c.0": 1, "config.140.0": "LW321", "config.140.2": 1,
           "config.140.3": 100, "config.140.4": "321", "config.140.6": 1}


def check(exe, work, archive=None):
    """Compile valid addresses and reject ambiguous or external I/O without publishing output."""
    source = BASE / "AMZ-LIVE-02.sm"
    fields = layout(exe, work, source)
    raw = source.read_bytes()
    native_page = (BASE / "native-02-SheetPixel.dat").read_bytes()
    native_len = (BASE / "native-02-PicLenPara.dat").read_bytes()
    cases = []
    native = None
    if archive:
        with zipfile.ZipFile(archive) as bundle:
            assert bundle.testzip() is None
            native = bundle.read("SysPara.dat")
            assert bundle.read("SheetPixel.dat") == native_page
            assert bundle.read("PicLenPara.dat") == native_len
        assert len(native) == 4998
    for word, enabled in ((0, 1), (1, 1), (321, 1), (65535, 1), (321, 0)):
        changes = {**CHANGES, "config.140.0": f"LW{word}", "config.140.4": str(word), "config.13c.0": enabled}
        sample = work / f"address-{word}-{enabled}.sm"
        sample.write_bytes(edit(raw, fields, changes))
        expectation = predicted(sample.read_bytes(), layout(exe, work, sample))
        if word == 321 and enabled:
            assert hashlib.sha256(sample.read_bytes()).hexdigest() == TARGET
            if native is not None:
                assert bytes(native[i] for i in FIELDS) == expectation
        for route in ROUTES:
            dest = work / f"{word}-{enabled}{route}"
            run(exe, work, route, sample, dest)
            system = (dest / "SysPara.dat").read_bytes()
            assert len(system) == 4998 and bytes(system[i] for i in FIELDS) == expectation
            assert (dest / "SheetPixel.dat").read_bytes() == native_page
            assert (dest / "PicLenPara.dat").read_bytes() == native_len
            cases.append({"address": word, "enabled": enabled, "route": route, "fields": expectation.hex()})
    for label, replacements in {
        "external": {"config.140.1": 1}, "station": {"config.140.3": 1},
        "type": {"config.140.6": 0}, "text": {"config.140.0": "LW123"},
        "overflow": {"config.140.0": "LW65536", "config.140.4": "65536"},
        "other-row": {"config.13c.1": 1}, "visibility": {"object[1].curve.visibility.0": 1},
        "plc-switch": {"config.188.0": 1, "config.18c.2": 1, "config.18c.6": 1},
    }.items():
        sample = work / f"{label}.sm"
        sample.write_bytes(edit(raw, fields, {**CHANGES, **replacements}))
        for route in ROUTES:
            dest = work / f"{label}{route}"
            run(exe, work, route, sample, dest, success=False)
            assert not dest.exists()
            cases.append({"rejected": label, "route": route})
    return {"exeSHA256": hashlib.sha256(exe.read_bytes()).hexdigest(),
            "sourceSHA256": TARGET, "nativeSysSHA256": hashlib.sha256(native).hexdigest() if native else None,
            "archiveSHA256": hashlib.sha256(archive.read_bytes()).hexdigest() if archive else None,
            "cases": cases}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("--work", required=True, type=Path)
    parser.add_argument("--native-package", type=Path)
    parser.add_argument("--receipt", required=True, type=Path)
    options = parser.parse_args()
    with tempfile.TemporaryDirectory(dir=options.work.resolve()) as tmp:
        report = check(options.exe.resolve(), Path(tmp), options.native_package)
    options.receipt.write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n", encoding="utf8")
    print(len(report["cases"]), "compiled or rejected as expected")
