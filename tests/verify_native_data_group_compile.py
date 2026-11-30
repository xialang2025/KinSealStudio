"""Compare the ordinary local data-group compiler with native V5.1 exports."""
# 20261130-0 add

import argparse
import hashlib
import json
from pathlib import Path
import struct
from tempfile import TemporaryDirectory
from zipfile import ZipFile

from verify_native_drawing_drafts import git_blob, objects, run


NATIVE = 'docs/stage4-evidence/data-group/physical/data-group-lifecycle-r1/compiled/physical-native-reference'
EXACT = ('AddrPara.dat', 'Collect.dat', 'Curve.dat', 'ControlPixel.dat',
         'PicLenPara.dat', 'SheetPara.dat', 'SheetPixel.dat')
COMMANDS = [0x0a, 0x0b, 0x0c, 0x0e, 0x16, 0x15, 0x12, 0x14, 0x0d, 0x1e, 0x10, 0x0f, 0x11]
# Compare the runtime fields separately from bytes that vary between native runs.
CONTROL_SPANS = ((0, 0x14), (0x100, 0x111), (0x118, 0x140), (0x146, 0x14c),
                 (0x168, 0x16a), (0x170, 0x174), (0x18c, 0x18e), (0x194, 0x198),
                 (0x1b0, 0x1bc), (0x1d4, 0x1d6), (0x1dc, 0x1e0), (0x1f4, 0x214))


def check(exe, work, source, reference):
    """Exercise both public outputs and verify the exact frame and transfer plan."""
    direct, media = work / 'direct', work / 'media'
    run(exe, work, '--compile-project', source, direct)
    run(exe, work, '--compile-native-media-parts', source, media)
    plan = json.loads(run(exe, work, '--verify-compiled-package', direct))['transferPlan']
    assert [step['command'] for step in plan] == COMMANDS
    assert plan[-1]['optionsHex'] == '00000000' and plan[-1]['wireBytes'] == plan[4]['wireBytes'] == 0
    assert sum(bool(step['wireBytes']) for step in plan) == 11
    exact = []
    for name in EXACT:
        observed = (direct / name).read_bytes()
        assert observed == reference(name) == (media / name).read_bytes(), name
        exact.append(name)
    assert struct.unpack_from('<3I', (direct / 'PicLenPara.dat').read_bytes(), 2400) == (0, 3392, 3366)
    record = (direct / 'ControlPara.dat').read_bytes()
    native = reference('ControlPara.dat')
    assert record == (media / 'ControlPara.dat').read_bytes()
    assert len(record) == len(native) == 640
    assert all(record[start:end] == native[start:end] for start, end in CONTROL_SPANS), [
        hex(i) for start, end in CONTROL_SPANS for i in range(start, end) if record[i] != native[i]]
    return record, {'exact': exact, 'controlFields': sum(end - start for start, end in CONTROL_SPANS),
                    'controlDifferences': sum(a != b for a, b in zip(record, native)),
                    'commands': COMMANDS}


def check_edit(exe, work, source):
    """Require native export and compilation to agree for moved and changed local operands."""
    ksp, modified = work / 'edition.ksp', work / 'changed.sm'
    run(exe, work, '--migrate-project', source, ksp)
    model = json.loads(ksp.read_bytes())
    item, = objects(model)
    item['x'] += 7
    item['y'] += 9
    item['datagroup'].update(triggerAddress='LB37', readAddress='LW41')
    ksp.write_text(json.dumps(model, ensure_ascii=False), encoding='utf-8')
    run(exe, work, '--export-native-project', ksp, modified)
    output = work / 'changed'
    run(exe, work, '--compile-project', modified, output)
    run(exe, work, '--verify-compiled-package', output)
    record = (output / 'ControlPara.dat').read_bytes()
    assert struct.unpack_from('<4H', record, 4) == (item['x'], item['y'], 241, 161)
    assert struct.unpack_from('<4I', record, 0x100) == (item['x'] + 36, item['y'] + 13, 186, 122)
    assert struct.unpack_from('<I', record, 0x170) == (41,)
    assert struct.unpack_from('<I', record, 0x194) == (37,)
    item['datagroup']['samplePoints'] = 101
    ksp.write_text(json.dumps(model, ensure_ascii=False), encoding='utf-8')
    rejected = work / 'unsupported'
    run(exe, work, '--compile-project', ksp, rejected, success=False)
    assert not rejected.exists()
    return record


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--exe', required=True, type=Path)
    parser.add_argument('--scratch', required=True, type=Path)
    parser.add_argument('--amz-original', nargs=2, type=Path, metavar=('SM', 'KNS'))
    parser.add_argument('--receipt', type=Path)
    parser.add_argument('--records', type=Path)
    args = parser.parse_args()
    exe = args.exe.resolve(strict=True)
    cases = {}
    records = {}
    with TemporaryDirectory(prefix='data-group-compile-', dir=args.scratch.resolve(strict=True)) as path:
        root = Path(path)
        baseline = root / 'amt'
        baseline.mkdir()
        source = baseline / 'input.sm'
        source.write_bytes(git_blob(NATIVE, 'input-native.sm'))
        records['amt'], cases['amt'] = check(exe, baseline, source, lambda name: git_blob(NATIVE, name))
        if args.amz_original:
            amz = root / 'amz'
            amz.mkdir()
            source = args.amz_original[0].resolve(strict=True)
            with ZipFile(args.amz_original[1]) as package:
                records['amz'], cases['amz'] = check(exe, amz, source, package.read)
        records['edited'] = check_edit(exe, root, source)
    for name, record in records.items():
        cases.setdefault(name, {})['sha256'] = hashlib.sha256(record).hexdigest()
        if args.records:
            (args.records / (name + '-control.dat')).write_bytes(record)
    if args.receipt:
        args.receipt.write_text(json.dumps(cases, indent=2) + '\n', encoding='utf-8')
    print(f'{len(cases)} data group cases passed with original files, local edits and transfer contract')


if __name__ == '__main__':
    main()
