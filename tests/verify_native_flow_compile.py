"""Verify V122 local flow SM edits, animation frames and USB packaging."""
# 20261130-1 add

import argparse
import hashlib
import json
from pathlib import Path
import struct
from tempfile import TemporaryDirectory
from zipfile import ZipFile

from verify_amz_local_page_io import layout, value
from verify_native_data_group_compile import COMMANDS, EXACT
from verify_native_drawing_drafts import git_blob, objects, run


REFERENCE = 'docs/stage4-evidence/flow/physical/flow-lifecycle-r1/compiled/physical-native-reference'


def verify_compile(exe, work, source, reference):
    """Compile two routes against the same original source context."""
    direct, media = work / 'direct', work / 'media'
    run(exe, work, '--compile-project', source, direct)
    run(exe, work, '--compile-native-media-parts', source, media)
    plan = json.loads(run(exe, work, '--verify-compiled-package', direct))['transferPlan']
    assert [step['command'] for step in plan] == COMMANDS
    assert plan[-1]['optionsHex'] == '00000000' and plan[-1]['wireBytes'] == plan[4]['wireBytes'] == 0
    assert sum(bool(step['wireBytes']) for step in plan) == 11
    for name in EXACT:
        assert (direct / name).read_bytes() == (media / name).read_bytes() == reference(name), name
    lengths = (direct / 'PicLenPara.dat').read_bytes()
    assert tuple(struct.iter_unpack('<III', lengths[2400:])) == (
        (0, 2176, 2154), (0, 3168, 3137), (0, 2432, 2424))
    generated = (direct / 'ControlPara.dat').read_bytes()
    native = reference('ControlPara.dat')
    assert generated == (media / 'ControlPara.dat').read_bytes()
    assert generated[:20] == native[:20] and generated[0x100:0x118] == native[0x100:0x118]
    return generated, {
        'exactMembers': list(EXACT),
        'controlComparedBytes': 44,
        'controlDifferentBytes': sum(left != right for left, right in zip(native, generated)),
        'pixelSHA256': hashlib.sha256((direct / 'ControlPixel.dat').read_bytes()).hexdigest(),
        'transferCommands': COMMANDS,
    }


def verify_edit(exe, work, source):
    """Reopen both the unmodified and edited source and verify device linkage."""
    ksp, written = work / 'typed.ksp', work / 'written.sm'
    run(exe, work, '--migrate-project', source, ksp)
    model = json.loads(ksp.read_bytes())
    item, = objects(model)
    assert item['type'] == 'flow'
    cfg = item['flowBlock']
    assert (cfg['pattern'], cfg['count'], cfg['speed'], cfg['vertical'], cfg['direction']) == (5, 3, 1, False, 0)
    run(exe, work, '--export-native-project', ksp, written)
    assert source.read_bytes() == written.read_bytes()
    item.update(name='Flow edit', x=item['x'] + 7, y=item['y'] + 9)
    cfg.update(triggerAddress='LB37')
    ksp.write_text(json.dumps(model, ensure_ascii=False), encoding='utf-8')
    run(exe, work, '--export-native-project', ksp, written)
    reopened = written.read_bytes()
    fields = layout(exe, work, written)
    assert value(reopened, fields, 'object[0].private.19') == 'LB37'
    assert value(reopened, fields, 'object[0].private.21.0') == 'LB37'
    run(exe, work, '--migrate-project', written, ksp)
    fresh, = objects(json.loads(ksp.read_bytes()))
    for field in ('type', 'x', 'y', 'width', 'height', 'flowBlock', 'name'):
        assert fresh[field] == item[field], field
    output = work / 'edited'
    run(exe, work, '--compile-project', written, output)
    run(exe, work, '--verify-compiled-package', output)
    record = (output / 'ControlPara.dat').read_bytes()
    assert struct.unpack_from('<4H', record, 4) == (item['x'], item['y'], 201, 101)
    assert struct.unpack_from('<I', record, 0x114) == (37,)
    cfg.update(count=4)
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
    results, records = {}, {}
    exe = args.exe.resolve(strict=True)
    with TemporaryDirectory(prefix='compile-flow-', dir=args.scratch.resolve(strict=True)) as directory:
        root = Path(directory)
        amt = root / 'amt'
        amt.mkdir()
        source = amt / 'original.sm'
        source.write_bytes(git_blob(REFERENCE, 'input-native.sm'))
        records['amt'], results['amt'] = verify_compile(exe, amt, source, lambda name: git_blob(REFERENCE, name))
        if args.amz_original:
            amz = root / 'amz'
            amz.mkdir()
            source = args.amz_original[0].resolve(strict=True)
            with ZipFile(args.amz_original[1]) as package:
                records['amz'], results['amz'] = verify_compile(exe, amz, source, package.read)
        records['edited'] = verify_edit(exe, root, source)
    for name, record in records.items():
        results.setdefault(name, {})['controlSHA256'] = hashlib.sha256(record).hexdigest()
        if args.records:
            (args.records / (name + '-control.dat')).write_bytes(record)
    if args.receipt:
        args.receipt.write_text(json.dumps(results, indent=2) + '\n', encoding='utf-8')
    print(f'{len(records)} flow cases passed, with complete original frames, source edits and transport plan')


if __name__ == '__main__':
    main()
