"""Check the V122 local live trend and XY controls against native files and source edits."""
# 20261201-1 add

import argparse
import hashlib
import json
from pathlib import Path
import struct
from tempfile import TemporaryDirectory
from zipfile import ZipFile

from verify_native_data_group_compile import COMMANDS
from verify_native_drawing_drafts import git_blob, objects, run


EXACT = ('AddrPara.dat', 'Collect.dat', 'SheetPara.dat', 'SheetPixel.dat', 'PicLenPara.dat', 'ControlPixel.dat')
REFERENCES = {
    'trend': 'docs/stage4-evidence/trend/physical/trend-lifecycle-r1/compiled/physical-native-reference',
    'xycurve': 'docs/stage4-evidence/xy-curve/physical/xy-curve-lifecycle-r1/compiled/physical-native-reference',
}
CONTROL_FIELDS = {
    'trend': ((0, 3), (4, 20), (0x100, 0x11d), (0x120, 0x122), (0x124, 0x134),
              (0x13c, 0x13f), (0x144, 0x148), (0x160, 0x16c), (0x184, 0x189), (0x18c, 0x19c)),
    'xycurve': ((0, 3), (4, 20), (0x100, 0x140), (0x148, 0x14b), (0x150, 0x154),
                (0x16c, 0x16f), (0x174, 0x178), (0x190, 0x195), (0x198, 0x1a8)),
}
CURVE_FIELDS = ((0, 8), (9, 0x15), (0x19, 0x1d))


def compare(exe, work, source, original, kind, parts=None):
    """Require exact background and indexes and compare meaningful runtime fields."""
    direct, media = parts or work / 'direct', work / 'media'
    run(exe, work, '--compile-project', source, direct)
    run(exe, work, '--compile-native-media-parts', source, media)
    plan = json.loads(run(exe, work, '--verify-compiled-package', direct))['transferPlan']
    assert [step['command'] for step in plan] == COMMANDS
    assert plan[-1]['optionsHex'] == '00000000' and plan[-1]['wireBytes'] == plan[4]['wireBytes'] == 0
    length, effective = (3136, 3128) if kind == 'trend' else (3200, 3171)
    assert struct.unpack_from('<3I', (direct / 'PicLenPara.dat').read_bytes(), 2400) == (0, length, effective)
    for name in EXACT:
        assert (direct / name).read_bytes() == (media / name).read_bytes() == original(name), name
    evidence = {}
    for name, spans in (('ControlPara.dat', CONTROL_FIELDS[kind]), ('Curve.dat', CURVE_FIELDS)):
        payload, baseline = (direct / name).read_bytes(), original(name)
        assert payload == (media / name).read_bytes() and len(payload) == len(baseline), name
        offsets = [index for start, end in spans for index in range(start, end)]
        assert all(payload[index] == baseline[index] for index in offsets), (
            kind, name, [hex(index) for index in offsets if payload[index] != baseline[index]])
        evidence[name] = {'comparedBytes': len(offsets), 'differentBytes': sum(a != b for a, b in zip(payload, baseline))}
    return {'exactMembers': EXACT, 'controlAndCurve': evidence,
            'controlPixelSHA256': hashlib.sha256((direct / 'ControlPixel.dat').read_bytes()).hexdigest(),
            'commands': COMMANDS}


def edit(exe, work, source, kind, variant, published):
    """Verify three local address roles and the full retained V122 model on round trip."""
    ksp, same, edited = work / 'sample.ksp', work / 'untouched.sm', work / 'edited.sm'
    run(exe, work, '--migrate-project', source, ksp)
    run(exe, work, '--export-native-project', ksp, same)
    assert same.read_bytes() == source.read_bytes()
    project = json.loads(ksp.read_bytes())
    item, = objects(project)
    assert item['type'] == kind
    item.update(x=item['x'] + 7, y=item['y'] + 9, name='AMZ scoped local curve')
    properties = item[kind]
    properties.update(readAddress='LW37', triggerAddress='LB37', clearAddress='LB38')
    properties['channels'][0].update(color='#0000ff', lineStyle=2)
    ksp.write_text(json.dumps(project, ensure_ascii=False), encoding='utf-8')
    run(exe, work, '--export-native-project', ksp, edited)
    loaded = work / 'reopened.ksp'
    run(exe, work, '--migrate-project', edited, loaded)
    found, = objects(json.loads(loaded.read_bytes()))
    for field in (kind, 'x', 'y', 'width', 'height', 'name'):
        assert found[field] == item[field], field
    run(exe, work, '--compile-project', edited, variant)
    run(exe, work, '--verify-compiled-package', variant)
    record = (variant / 'ControlPara.dat').read_bytes()
    assert struct.unpack_from('<4H', record, 4) == (item['x'], item['y'], 241, 161)
    trigger, clear = (0x144, 0x168) if kind == 'trend' else (0x150, 0x174)
    assert struct.unpack_from('<I', record, trigger) == (37,) and struct.unpack_from('<I', record, clear) == (38,)
    assert struct.unpack_from('<I', (variant / 'Curve.dat').read_bytes(), 0x19) == (37,)
    published.write_bytes(edited.read_bytes())


def main():
    """Compile and compare two original models, then export an editable AMZ variant."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--exe', required=True, type=Path)
    parser.add_argument('--scratch', required=True, type=Path)
    parser.add_argument('--source', required=True, type=Path)
    parser.add_argument('--native', required=True, type=Path)
    parser.add_argument('--kind', required=True, choices=tuple(REFERENCES))
    parser.add_argument('--output', required=True, type=Path)
    args = parser.parse_args()
    exe, source, archive = (p.resolve(strict=True) for p in (args.exe, args.source, args.native))
    root = args.output.resolve(strict=True)
    with TemporaryDirectory(prefix=args.kind + '-verify-', dir=args.scratch.resolve(strict=True)) as temporary:
        work = Path(temporary)
        amt, amz, edits = work / 'amt', work / 'amz', work / 'edits'
        for folder in (amt, amz, edits):
            folder.mkdir()
        default = amt / 'original.sm'
        reference = REFERENCES[args.kind]
        default.write_bytes(git_blob(reference, 'input-native.sm'))
        evidence = {'amt': compare(exe, amt, default, lambda name: git_blob(reference, name), args.kind)}
        with ZipFile(archive) as native:
            evidence['amz'] = compare(exe, amz, source, native.read, args.kind, root / 'lite-default')
        edit(exe, edits, source, args.kind, root / 'lite-address-variant', root / 'AMZ-LITE-LW37.sm')
    (root / 'verify.json').write_text(json.dumps(evidence, indent=2) + '\n', encoding='utf-8')
    print(f'{args.kind}: both native comparisons and the three edited local addresses passed')


if __name__ == '__main__':
    main()
