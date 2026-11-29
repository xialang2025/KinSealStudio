"""Exercise the standalone V122 slider source writer and both public compile routes."""
# 20261129-23 add

import argparse
import hashlib
import json
from pathlib import Path
from tempfile import TemporaryDirectory

from verify_native_drawing_drafts import git_blob, run


BASE = 'docs/stage4-evidence/slider/native'
FIXED_FIELDS = ((0, 0x14), (0x100, 0x104), (0x108, 0x10c), (0x148, 0x156),
                (0x158, 0x165), (0x168, 0x174), (0x177, 0x17e), (0x184, 0x188),
                (0x190, 0x195), (0x198, 0x1a8))
STABLE_MEMBERS = ('SheetPara.dat', 'SheetPixel.dat', 'ControlPixel.dat', 'PicLenPara.dat',
                  'AddrPara.dat', 'Collect.dat', 'Curve.dat')


def build(exe, scope, source):
    """Return complete local package files after validating the published manifest."""
    normal, media = scope / 'normal', scope / 'media'
    run(exe, scope, '--compile-project', source, normal)
    manifest = json.loads(run(exe, scope, '--verify-compiled-package', normal))
    assert manifest['complete'] and not manifest.get('offlineOnly', False)
    assert len(manifest['files']) == 12
    run(exe, scope, '--compile-native-media-parts', source, media)
    first = {name: (normal / name).read_bytes() for name in (*STABLE_MEMBERS, 'ControlPara.dat')}
    assert all(data == (media / name).read_bytes() for name, data in first.items())
    return first


def verify(exe, work):
    results = []
    for mode, reference in (('default', 'slider-default-r2'), ('left', 'slider-left-r4')):
        scope = work / mode
        scope.mkdir()
        source, model, roundtrip = (scope / name for name in ('original.sm', 'original.ksp', 'roundtrip.sm'))
        raw = git_blob(BASE, f'slider-{mode}.sm')
        source.write_bytes(raw)
        run(exe, scope, '--migrate-project', source, model)
        run(exe, scope, '--export-native-project', model, roundtrip)
        assert roundtrip.read_bytes() == raw, mode
        outputs = build(exe, scope, source)
        original = BASE + '/compiled/' + reference
        assert all(data == git_blob(original, name) for name, data in outputs.items() if name in STABLE_MEMBERS)
        control = outputs['ControlPara.dat']
        oracle = git_blob(original, 'ControlPara.dat')
        assert len(control) == 640 and all(control[a:b] == oracle[a:b] for a, b in FIXED_FIELDS)

        if mode == 'default':
            edit_scope = scope / 'edited'
            edit_scope.mkdir()
            changed = edit_scope / 'edited.sm'
            project = json.loads(model.read_bytes())
            obj, = project['pages'][0]['objects']
            obj.update(x=170, y=131)
            obj['slider']['address'] = 'LW37'
            model.write_text(json.dumps(project, ensure_ascii=False), encoding='utf-8')
            run(exe, edit_scope, '--export-native-project', model, changed)
            updated = build(exe, edit_scope, changed)['ControlPara.dat']
            assert int.from_bytes(updated[4:6], 'little') == 170
            assert int.from_bytes(updated[6:8], 'little') == 131
            assert int.from_bytes(updated[0x108:0x10c], 'little') == 37
        results.append(dict(mode=mode, source=hashlib.sha256(raw).hexdigest(), exactMembers=list(STABLE_MEMBERS)))
    return results


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--exe', required=True, type=Path)
    parser.add_argument('--scratch', required=True, type=Path)
    parser.add_argument('--receipt', type=Path)
    args = parser.parse_args()
    with TemporaryDirectory(prefix='slider-v122-', dir=args.scratch.resolve(strict=True)) as path:
        cases = verify(args.exe.resolve(strict=True), Path(path))
    if args.receipt:
        args.receipt.write_text(json.dumps(dict(cases=cases), indent=2) + '\n', encoding='utf-8')
    print('Two original slider saves and an edited local address passed both compile routes.')


if __name__ == '__main__':
    main()
