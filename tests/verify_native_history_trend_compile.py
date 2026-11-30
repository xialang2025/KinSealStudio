"""Verify the V122 local history trend and its native collector through public entry points."""
# 20261130-6 add

import argparse
import hashlib
import json
from pathlib import Path
import struct
from tempfile import TemporaryDirectory
from zipfile import ZipFile

from verify_native_data_group_compile import COMMANDS
from verify_native_drawing_drafts import git_blob, objects, run
from verify_native_history_data_compile import COLLECT_FIELDS, EXACT


REFERENCE = 'docs/stage4-evidence/history-trend/physical/history-baseline-r1/compiled/physical-native-reference'
ACTIVE = ((0, 20), (0x100, 0x10e), (0x110, 0x12a), (0x12c, 0x158))


def compare(exe, work, source, reference, direct=None):
    """Compare active records separately from native allocation residue."""
    direct, media = direct or work / 'direct', work / 'media'
    run(exe, work, '--compile-project', source, direct)
    run(exe, work, '--compile-native-media-parts', source, media)
    plan = json.loads(run(exe, work, '--verify-compiled-package', direct))['transferPlan']
    assert [step['command'] for step in plan] == COMMANDS
    assert plan[-1]['optionsHex'] == '00000000' and plan[-1]['wireBytes'] == plan[4]['wireBytes'] == 0
    assert struct.unpack_from('<3I', (direct / 'PicLenPara.dat').read_bytes(), 2400) == (0, 2368, 2358)
    for name in EXACT:
        assert (direct / name).read_bytes() == (media / name).read_bytes() == reference(name), name
    differences = {}
    for name, fields in (
        ('ControlPara.dat', [i for begin, end in ACTIVE for i in range(begin, end)]),
        ('Collect.dat', COLLECT_FIELDS),
        ('Curve.dat', range(17)),
    ):
        lite, native = (direct / name).read_bytes(), reference(name)
        assert len(lite) == len(native) and lite == (media / name).read_bytes(), name
        delta = [i for i in fields if lite[i] != native[i]]
        assert not delta, (name, [hex(i) for i in delta])
        differences[name] = {'activeBytes': len(fields), 'differentBytes': sum(a != b for a, b in zip(lite, native))}
    return {'equalMembers': EXACT, 'activeComparison': differences,
            'pixelSHA256': hashlib.sha256((direct / 'ControlPixel.dat').read_bytes()).hexdigest(),
            'commands': COMMANDS}


def edit(exe, work, source):
    """Exercise collected register, geometry and line-style edits while retaining original bytes."""
    ksp = work / 'history-trend.ksp'
    unchanged = work / 'unchanged.sm'
    run(exe, work, '--migrate-project', source, ksp)
    run(exe, work, '--export-native-project', ksp, unchanged)
    assert unchanged.read_bytes() == source.read_bytes()
    draft = json.loads(ksp.read_bytes())
    item, = objects(draft)
    collector, = draft['configurationNodes']
    assert item['type'] == 'historytrend' and collector['name'] == 'C24Default'
    item.update(name='History trend LW37', x=item['x'] + 5, y=item['y'] + 7)
    collector['name'] = 'C24History37'
    collector['properties']['readAddress'] = 'LW37'
    item['historytrend']['curves'][0].update(lineStyle=2, color='#0000ff')
    ksp.write_text(json.dumps(draft, ensure_ascii=False), encoding='utf-8')
    edited = work / 'edited.sm'
    run(exe, work, '--export-native-project', ksp, edited)
    loaded = work / 'edited.ksp'
    run(exe, work, '--migrate-project', edited, loaded)
    readback = json.loads(loaded.read_bytes())
    read_item, = objects(readback)
    for field in ('name', 'x', 'y', 'historytrend'):
        assert read_item[field] == item[field], field
    assert readback['configurationNodes'] == draft['configurationNodes']
    out = work / 'compiled-edited'
    run(exe, work, '--compile-project', edited, out)
    run(exe, work, '--verify-compiled-package', out)
    control = (out / 'ControlPara.dat').read_bytes()
    assert struct.unpack_from('<4H', control, 4) == (item['x'], item['y'], 241, 161)
    assert struct.unpack_from('<4I', control, 0x114) == (item['x'] + 36, item['y'] + 13, 186, 122)
    assert struct.unpack_from('<2I', control, 0x13c) == (0xff0000, 3)
    assert struct.unpack_from('<I', (out / 'Collect.dat').read_bytes(), 0x4c) == (37,)
    return edited.read_bytes()


def main():
    """Run the frozen and live native comparisons and a controlled semantic edit."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--exe', required=True, type=Path)
    parser.add_argument('--scratch', required=True, type=Path)
    parser.add_argument('--amz', nargs=2, required=True, type=Path, metavar=('SM', 'KNS'))
    parser.add_argument('--parts', type=Path)
    parser.add_argument('--receipt', type=Path)
    parser.add_argument('--edited-sm', type=Path)
    args = parser.parse_args()
    exe = args.exe.resolve(strict=True)
    source, archive = (path.resolve(strict=True) for path in args.amz)
    with TemporaryDirectory(prefix='history-trend-verify-', dir=args.scratch.resolve(strict=True)) as temporary:
        root = Path(temporary)
        amt, amz = root / 'amt', root / 'amz'
        amt.mkdir()
        amz.mkdir()
        original = amt / 'input.sm'
        original.write_bytes(git_blob(REFERENCE, 'input-native.sm'))
        results = {'amt': compare(exe, amt, original, lambda name: git_blob(REFERENCE, name))}
        with ZipFile(archive) as native:
            results['amz'] = compare(exe, amz, source, native.read, args.parts)
        output = edit(exe, root, source)
        if args.edited_sm:
            args.edited_sm.write_bytes(output)
    if args.receipt:
        args.receipt.write_text(json.dumps(results, indent=2) + '\n', encoding='utf-8')
    print('AMT and AMZ history trends passed native byte comparison and editable SM roundtrip')


if __name__ == '__main__':
    main()
