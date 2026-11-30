"""Compare V122 local dropdown file outputs and exercise SM edits."""
# 20261130-2 add

import argparse
import hashlib
import json
from pathlib import Path
import struct
from tempfile import TemporaryDirectory
from zipfile import ZipFile

from verify_native_data_group_compile import COMMANDS, EXACT
from verify_native_drawing_drafts import git_blob, objects, run


REFERENCE = 'docs/stage4-evidence/dropdown/physical/dropdown-lifecycle-r1/compiled/physical-native-reference'
CONTROL_SPANS = ((0, 20), (0x100, 0x101), (0x104, 0x110), (0x128, 0x144),
                 (0x17c, 0x19c), (0x27c, 0x27e))


def verify(exe, work, source, native):
    """Require both compilers to emit the original pixel, index and option data."""
    direct, media = work / 'direct', work / 'media'
    run(exe, work, '--compile-project', source, direct)
    run(exe, work, '--compile-native-media-parts', source, media)
    manifest = json.loads(run(exe, work, '--verify-compiled-package', direct))
    plan = manifest['transferPlan']
    assert [step['command'] for step in plan] == COMMANDS
    assert plan[-1]['optionsHex'] == '00000000' and plan[-1]['wireBytes'] == plan[4]['wireBytes'] == 0
    assert sum(bool(step['wireBytes']) for step in plan) == 11
    for name in EXACT:
        assert (direct / name).read_bytes() == (media / name).read_bytes() == native(name), name
    assert struct.unpack_from('<III', (direct / 'PicLenPara.dat').read_bytes(), 2400) == (0, 832, 807)
    record = (direct / 'ControlPara.dat').read_bytes()
    original = native('ControlPara.dat')
    assert len(record) == len(original) == 640 and record == (media / 'ControlPara.dat').read_bytes()
    assert all(record[start:end] == original[start:end] for start, end in CONTROL_SPANS)
    assert not (direct / 'DropListText.dat').exists() and not (media / 'DropListText.dat').exists()
    return record, {'exactMembers': EXACT, 'controlComparedBytes': sum(b - a for a, b in CONTROL_SPANS),
                    'controlDifferentBytes': sum(a != b for a, b in zip(record, original)),
                    'commands': COMMANDS}


def verify_edit(exe, work, source):
    """Save edits and verify that device selection uses both independent data rows."""
    ksp, output = work / 'typed.ksp', work / 'export.sm'
    run(exe, work, '--migrate-project', source, ksp)
    model = json.loads(ksp.read_bytes())
    item, = objects(model)
    assert item['type'] == 'dropdown'
    run(exe, work, '--export-native-project', ksp, output)
    assert output.read_bytes() == source.read_bytes()
    item.update(name='Local dropdown', x=item['x'] + 7, y=item['y'] + 9)
    item['dropdown'].update(address='LW37', entries=[{'value': '20', 'label': '待机'},
                                                      {'value': '700', 'label': '运行'}])
    ksp.write_text(json.dumps(model, ensure_ascii=False), encoding='utf-8')
    run(exe, work, '--export-native-project', ksp, output)
    run(exe, work, '--migrate-project', output, work / 'readback.ksp')
    actual, = objects(json.loads((work / 'readback.ksp').read_bytes()))
    for field in ('name', 'x', 'y', 'width', 'height', 'dropdown'):
        assert actual[field] == item[field], field
    compiled = work / 'edited'
    run(exe, work, '--compile-project', output, compiled)
    run(exe, work, '--verify-compiled-package', compiled)
    record = (compiled / 'ControlPara.dat').read_bytes()
    assert struct.unpack_from('<4H', record, 4) == (item['x'], item['y'], 200, 100)
    assert struct.unpack_from('<I', record, 0x10c) == (37,)
    assert struct.unpack_from('<2f', record, 0x13c) == (20, 700)
    assert record[0x17c:0x19c] == '待机'.encode('cp936').ljust(16, b'\0') + '运行'.encode('cp936').ljust(16, b'\0')
    item['dropdown']['entries'][1]['label'] = '字' * 8
    ksp.write_text(json.dumps(model, ensure_ascii=False), encoding='utf-8')
    rejected = work / 'unsupported'
    run(exe, work, '--compile-project', ksp, rejected, success=False)
    assert not rejected.exists()
    return record


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--exe', required=True, type=Path)
    parser.add_argument('--scratch', required=True, type=Path)
    parser.add_argument('--amz', nargs=2, type=Path, metavar=('SM', 'KNS'), action='append', default=[])
    parser.add_argument('--receipt', type=Path)
    parser.add_argument('--records', type=Path)
    args = parser.parse_args()
    records, results = {}, {}
    exe = args.exe.resolve(strict=True)
    with TemporaryDirectory(prefix='dropdown-verify-', dir=args.scratch.resolve(strict=True)) as temporary:
        root = Path(temporary)
        amt = root / 'amt'
        amt.mkdir()
        source = amt / 'original.sm'
        source.write_bytes(git_blob(REFERENCE, 'input-native.sm'))
        records['amt'], results['amt'] = verify(exe, amt, source, lambda name: git_blob(REFERENCE, name))
        for index, (source, kns) in enumerate(args.amz):
            key = f'amz{index}'
            work = root / key
            work.mkdir()
            with ZipFile(kns) as original:
                records[key], results[key] = verify(exe, work, source.resolve(strict=True), original.read)
        records['edited'] = verify_edit(exe, root, source.resolve(strict=True))
    for name, record in records.items():
        results.setdefault(name, {})['controlSHA256'] = hashlib.sha256(record).hexdigest()
        if args.records:
            (args.records / (name + '-control.dat')).write_bytes(record)
    if args.receipt:
        args.receipt.write_text(json.dumps(results, indent=2) + '\n', encoding='utf-8')
    print(f'{len(records)} dropdown cases passed with original output, SM edits and transfer contract')


if __name__ == '__main__':
    main()
