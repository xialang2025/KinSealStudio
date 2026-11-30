"""Verify the original silver-ball mover through both public compiler routes."""
# 20261130-4 add

import argparse
import hashlib
import json
from pathlib import Path
import struct
from tempfile import TemporaryDirectory
from zipfile import ZipFile

from verify_native_data_group_compile import COMMANDS, EXACT
from verify_native_drawing_drafts import git_blob, objects, run


REFERENCE = 'docs/stage4-evidence/move-track/physical/move-track-lifecycle-r1/compiled/physical-native-reference'
NATIVE = 'docs/stage4-evidence/move-track/native'
CONTROL_SPANS = ((0, 3), (4, 20), (0x100, 0x118), (0x11c, 0x120), (0x138, 0x13c), (0x15c, 0x16c))


def verify(exe, work, source, native):
    """Require the source-bound record, sprite and index to survive both compilation paths."""
    direct, media = work / 'direct', work / 'media'
    run(exe, work, '--compile-project', source, direct)
    run(exe, work, '--compile-native-media-parts', source, media)
    plan = json.loads(run(exe, work, '--verify-compiled-package', direct))['transferPlan']
    assert [step['command'] for step in plan] == COMMANDS
    assert plan[-1]['optionsHex'] == '00000000' and plan[-1]['wireBytes'] == plan[4]['wireBytes'] == 0
    assert sum(bool(step['wireBytes']) for step in plan) == 11
    for name in EXACT:
        assert (direct / name).read_bytes() == (media / name).read_bytes() == native(name), name
    assert struct.unpack_from('<III', (direct / 'PicLenPara.dat').read_bytes(), 2400) == (0, 11744, 11715)
    record = (direct / 'ControlPara.dat').read_bytes()
    original = native('ControlPara.dat')
    assert len(record) == len(original) == 640 and record == (media / 'ControlPara.dat').read_bytes()
    assert all(record[start:end] == original[start:end] for start, end in CONTROL_SPANS), [
        hex(i) for start, end in CONTROL_SPANS for i in range(start, end) if record[i] != original[i]]
    return record, {'exactMembers': EXACT, 'controlComparedBytes': sum(end-start for start,end in CONTROL_SPANS),
                    'controlDifferentBytes': sum(a != b for a, b in zip(record, original)),
                    'commands': COMMANDS}


def verify_edit(exe, work, source):
    """Verify save/reopen of the two preview coordinate forms and a local edit."""
    ksp, output = work / 'typed.ksp', work / 'export.sm'
    run(exe, work, '--migrate-project', source, ksp)
    model = json.loads(ksp.read_bytes())
    item, = objects(model)
    assert item['type'] == 'track'
    run(exe, work, '--export-native-project', ksp, output)
    assert output.read_bytes() == source.read_bytes()
    item.update(name='Local moving track', x=item['x'] + 7, y=item['y'] + 9)
    item['moveTrack'].update(address='LW37', distance=80, direction=3, minimum='7', maximum='88')
    ksp.write_text(json.dumps(model, ensure_ascii=False), encoding='utf-8')
    run(exe, work, '--export-native-project', ksp, output)
    run(exe, work, '--migrate-project', output, work / 'readback.ksp')
    reopened, = objects(json.loads((work / 'readback.ksp').read_bytes()))
    for field in ('name', 'x', 'y', 'width', 'height', 'moveTrack'):
        assert reopened[field] == item[field], field
    compiled = work / 'edited'
    run(exe, work, '--compile-project', output, compiled)
    run(exe, work, '--verify-compiled-package', compiled)
    record = (compiled / 'ControlPara.dat').read_bytes()
    assert struct.unpack_from('<4H', record, 4) == (item['x'], item['y'], 200, 100)
    assert struct.unpack_from('<IHH', record, 0x100) == (80, 3, 0)
    assert struct.unpack_from('<II', record, 0x10c) == (7, 88)
    assert struct.unpack_from('<I', record, 0x11c) == (37,)
    item['moveTrack']['distance'] = 0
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
    with TemporaryDirectory(prefix='move-track-verify-', dir=args.scratch.resolve(strict=True)) as temporary:
        root = Path(temporary)
        amt, variant = root / 'amt', root / 'amt-variant'
        amt.mkdir()
        variant.mkdir()
        source = amt / 'original.sm'
        source.write_bytes(git_blob(REFERENCE, 'input-native.sm'))
        records['amt'], results['amt'] = verify(exe, amt, source, lambda name: git_blob(REFERENCE, name))
        var_source = variant / 'variant.sm'
        var_source.write_bytes(git_blob(NATIVE, 'track-variant.sm'))
        records['variant'], results['variant'] = verify(
            exe, variant, var_source, lambda name: git_blob(NATIVE + '/compiled/track-variant-r4', name))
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
    print(f'{len(records)} move-track cases passed with native output, source edits and USB contract')


if __name__ == '__main__':
    main()
