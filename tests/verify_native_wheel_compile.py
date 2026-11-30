"""Compare original V122 wheel output and verify editable local numeric settings."""
# 20261130-3 add

import argparse
import hashlib
import json
from pathlib import Path
import struct
from tempfile import TemporaryDirectory
from zipfile import ZipFile

from verify_native_data_group_compile import COMMANDS, EXACT
from verify_native_drawing_drafts import git_blob, objects, run


REFERENCE = 'docs/stage4-evidence/wheel/physical/wheel-lifecycle-r1/compiled/physical-native-reference'
CONTROL_SPANS = ((0, 3), (4, 20), (0x100, 0x13f), (0x144, 0x148), (0x162, 0x166))


def verify(exe, work, source, native):
    """Compile normal and media outputs and verify original image and runtime fields."""
    direct, media = work / 'direct', work / 'media'
    run(exe, work, '--compile-project', source, direct)
    run(exe, work, '--compile-native-media-parts', source, media)
    plan = json.loads(run(exe, work, '--verify-compiled-package', direct))['transferPlan']
    assert [step['command'] for step in plan] == COMMANDS
    assert plan[-1]['optionsHex'] == '00000000' and plan[-1]['wireBytes'] == plan[4]['wireBytes'] == 0
    assert sum(bool(step['wireBytes']) for step in plan) == 11
    for name in EXACT:
        assert (direct / name).read_bytes() == (media / name).read_bytes() == native(name), name
    assert struct.unpack_from('<III', (direct / 'PicLenPara.dat').read_bytes(), 2400) == (0, 192, 185)
    record = (direct / 'ControlPara.dat').read_bytes()
    original = native('ControlPara.dat')
    assert len(record) == len(original) == 640 and record == (media / 'ControlPara.dat').read_bytes()
    assert all(record[start:end] == original[start:end] for start, end in CONTROL_SPANS), [
        hex(i) for start, end in CONTROL_SPANS for i in range(start, end) if record[i] != original[i]]
    return record, {'exactMembers': EXACT, 'controlComparedBytes': sum(b - a for a, b in CONTROL_SPANS),
                    'controlDifferentBytes': sum(a != b for a, b in zip(record, original)),
                    'commands': COMMANDS}


def verify_edit(exe, work, source):
    """Check default no-op export and a retained edit of address, rollover, and sensitivity."""
    ksp, output = work / 'typed.ksp', work / 'export.sm'
    run(exe, work, '--migrate-project', source, ksp)
    model = json.loads(ksp.read_bytes())
    item, = objects(model)
    assert item['type'] == 'wheel'
    run(exe, work, '--export-native-project', ksp, output)
    assert output.read_bytes() == source.read_bytes()
    item.update(name='Local wheel', x=item['x'] + 7, y=item['y'] + 9)
    item['wheel'].update(address='LW37', sensitivity=32, rollover=True)
    ksp.write_text(json.dumps(model, ensure_ascii=False), encoding='utf-8')
    run(exe, work, '--export-native-project', ksp, output)
    run(exe, work, '--migrate-project', output, work / 'readback.ksp')
    reopened, = objects(json.loads((work / 'readback.ksp').read_bytes()))
    for field in ('name', 'x', 'y', 'width', 'height', 'wheel'):
        assert reopened[field] == item[field], field
    compiled = work / 'edited'
    run(exe, work, '--compile-project', output, compiled)
    run(exe, work, '--verify-compiled-package', compiled)
    record = (compiled / 'ControlPara.dat').read_bytes()
    assert struct.unpack_from('<4H', record, 4) == (item['x'], item['y'], 200, 100)
    assert struct.unpack_from('<4H', record, 0x10c) == (item['x'], item['y'] + 11, 200, 16)
    assert record[0x100:0x103] == bytes((1, 1, 32))
    assert struct.unpack_from('<I', record, 0x144) == (37,)
    item['wheel']['rowCount'] = 5
    ksp.write_text(json.dumps(model, ensure_ascii=False), encoding='utf-8')
    rejected = work / 'unsupported'
    run(exe, work, '--compile-project', ksp, rejected, success=False)
    assert not rejected.exists()
    return record


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--exe', required=True, type=Path)
    parser.add_argument('--scratch', required=True, type=Path)
    parser.add_argument('--amz', nargs=2, type=Path, metavar=('SM', 'KNS'))
    parser.add_argument('--receipt', type=Path)
    parser.add_argument('--records', type=Path)
    args = parser.parse_args()
    records, results = {}, {}
    exe = args.exe.resolve(strict=True)
    with TemporaryDirectory(prefix='wheel-verify-', dir=args.scratch.resolve(strict=True)) as temporary:
        root = Path(temporary)
        amt = root / 'amt'
        amt.mkdir()
        source = amt / 'original.sm'
        source.write_bytes(git_blob(REFERENCE, 'input-native.sm'))
        records['amt'], results['amt'] = verify(exe, amt, source, lambda name: git_blob(REFERENCE, name))
        if args.amz:
            source, kns = args.amz
            work = root / 'amz'
            work.mkdir()
            with ZipFile(kns) as original:
                records['amz'], results['amz'] = verify(exe, work, source.resolve(strict=True), original.read)
        records['edited'] = verify_edit(exe, root, source.resolve(strict=True))
    for name, record in records.items():
        results.setdefault(name, {})['controlSHA256'] = hashlib.sha256(record).hexdigest()
        if args.records:
            (args.records / (name + '-control.dat')).write_bytes(record)
    if args.receipt:
        args.receipt.write_text(json.dumps(results, indent=2) + '\n', encoding='utf-8')
    print(f'{len(records)} wheel cases passed with original files, source edits and transport')


if __name__ == '__main__':
    main()
