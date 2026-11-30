"""Compare the local V122 recipe compiler with frozen and live original output."""
# 20261130-7 add

import argparse
import hashlib
import json
from pathlib import Path
import struct
from tempfile import TemporaryDirectory
from zipfile import ZipFile

from verify_native_drawing_drafts import git_blob, objects, run


REFERENCE = 'docs/stage4-evidence/recipe/physical/recipe-lifecycle-r1/compiled/physical-native-reference'
COMMANDS = (0x0a, 0x0b, 0x0c, 0x0e, 0x16, 0x15, 0x12, 0x14, 0x0d, 0x1e, 0x0f, 0x11)
EXACT = ('AddrPara.dat', 'SheetPara.dat', 'SheetPixel.dat', 'PicLenPara.dat', 'Curve.dat')
FIELDS = {
    'ControlPara.dat': ((0, 3), (4, 20), (0x100, 0x103), (0x104, 0x10d), (0x110, 0x128)),
    'Recipe.dat': ((0, 0x1e), (0x68, 0x7c), (0x1008, 0x1010), (0x33008, 0x33048)),
    'Collect.dat': ((0, 3), (6, 7), (0x0c, 0x15), (0x20, 0x23), (0x44, 0x47),
                    (0x4c, 0x50), (0x68, 0x6b),
                    *((0x8c + 0x28 * i, 0x8e + 0x28 * i) for i in range(3)),
                    *((0xa0 + 0x28 * i, 0xa6 + 0x28 * i) for i in range(3))),
}


def compare(exe, work, source, reference, parts=None):
    """Check persistent recipe output separately from the preserve-mode USB plan."""
    direct, media = parts or work / 'direct', work / 'media'
    run(exe, work, '--compile-project', source, direct)
    run(exe, work, '--compile-native-media-parts', source, media)
    manifest = json.loads(run(exe, work, '--verify-compiled-package', direct))
    plan = manifest['transferPlan']
    assert tuple(step['command'] for step in plan) == COMMANDS
    assert plan[-1]['optionsHex'] == '00000000' and plan[-1]['wireBytes'] == plan[4]['wireBytes'] == 0
    assert 'Recipe.dat' in manifest['files'] and 'ControlPixel.dat' not in manifest['files']
    assert len((direct / 'PicLenPara.dat').read_bytes()) == 2400
    for name in EXACT:
        assert (direct / name).read_bytes() == (media / name).read_bytes() == reference(name), name
    results = {}
    for name, spans in FIELDS.items():
        lite, native = (direct / name).read_bytes(), reference(name)
        assert lite == (media / name).read_bytes() and len(lite) == len(native), name
        positions = [offset for begin, end in spans for offset in range(begin, end)]
        deltas = [offset for offset in positions if lite[offset] != native[offset]]
        assert not deltas, (name, [hex(offset) for offset in deltas])
        results[name] = {'activeComparedBytes': len(positions),
                         'differentBytes': sum(a != b for a, b in zip(lite, native)),
                         'sha256': hashlib.sha256(lite).hexdigest()}
    return {'exactMembers': EXACT, 'activeFields': results, 'commands': COMMANDS}


def edit(exe, work, source):
    """Change one recipe name, all four U16 values and the displayed position, then recompile."""
    ksp, unchanged, edited = work / 'default.ksp', work / 'same.sm', work / 'values.sm'
    run(exe, work, '--migrate-project', source, ksp)
    run(exe, work, '--export-native-project', ksp, unchanged)
    assert unchanged.read_bytes() == source.read_bytes()
    model = json.loads(ksp.read_bytes())
    item, = objects(model)
    recipe, = model['configurationNodes']
    assert recipe['kind'] == 'recipe' and recipe['name'] == 'C31One'
    values = [17, 256, 32768, 65535]
    recipe['name'] = 'AMZRecipe1'
    recipe['properties']['values'] = [[str(value)] for value in values]
    item.update(name='AMZ four values', x=104, y=98)
    ksp.write_text(json.dumps(model, ensure_ascii=False), encoding='utf-8')
    run(exe, work, '--export-native-project', ksp, edited)
    readback = work / 'reopened.ksp'
    run(exe, work, '--migrate-project', edited, readback)
    loaded = json.loads(readback.read_bytes())
    assert loaded['configurationNodes'] == model['configurationNodes']
    found, = objects(loaded)
    assert (found['name'], found['x'], found['y']) == (item['name'], 104, 98)
    output = work / 'edited-product'
    run(exe, work, '--compile-project', edited, output)
    run(exe, work, '--verify-compiled-package', output)
    raw = (output / 'Recipe.dat').read_bytes()
    assert raw[0x0a:0x14] == b'AMZRecipe1' and struct.unpack_from('<4H', raw, 0x1008) == tuple(values)
    control = (output / 'ControlPara.dat').read_bytes()
    assert struct.unpack_from('<4H', control, 4) == (104, 98, 620, 300)
    return edited.read_bytes(), hashlib.sha256(raw).hexdigest()


def main():
    """Run the public compiler on AMT and AMZ originals and one edited source."""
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
    with TemporaryDirectory(prefix='recipe-verify-', dir=args.scratch.resolve(strict=True)) as temporary:
        work = Path(temporary)
        amt, amz = work / 'amt', work / 'amz'
        amt.mkdir()
        amz.mkdir()
        input_path = amt / 'input.sm'
        input_path.write_bytes(git_blob(REFERENCE, 'input-native.sm'))
        results = {'amt': compare(exe, amt, input_path, lambda name: git_blob(REFERENCE, name))}
        with ZipFile(archive) as original:
            results['amz'] = compare(exe, amz, source, original.read, args.parts)
        edited, digest = edit(exe, work, source)
        results['editedRecipeSHA256'] = digest
        if args.edited_sm:
            args.edited_sm.write_bytes(edited)
    if args.receipt:
        args.receipt.write_text(json.dumps(results, indent=2) + '\n', encoding='utf-8')
    print('AMT and AMZ recipe output, firmware-drawn view and retained four-value edit verified')


if __name__ == '__main__':
    main()
