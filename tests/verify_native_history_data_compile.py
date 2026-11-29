"""Compare compiled type-32 history data with original project, frame and transfer evidence."""
# 20261129-30 add

import argparse
import hashlib
import json
from pathlib import Path
import struct
from tempfile import TemporaryDirectory
from zipfile import ZipFile

from verify_native_drawing_drafts import git_blob, run


BASE = 'docs/stage4-evidence/history-data/physical'
EXACT = ('AddrPara.dat', 'SheetPara.dat', 'SheetPixel.dat', 'PicLenPara.dat', 'ControlPixel.dat')
COLLECT_FIELDS = (2, 6, 12, 14, 16, 20, 0x21, 0x45, 0x69, 0x8d, *range(0x4c, 0x50), *range(0xa0, 0xa6))
CONTROL_SPANS = ((0, 20), (0x100, 0x124), (0x140, 0x150))


def check_project(exe, work, source, reference, address, geometry):
    """Validate the wired collection record, control view, original rasters and contract."""
    media, direct = work / 'media', work / 'direct'
    run(exe, work, '--compile-project', source, direct)
    run(exe, work, '--compile-native-media-parts', source, media)
    manifest = json.loads(run(exe, work, '--verify-compiled-package', direct))
    plan = manifest['transferPlan']
    assert manifest['complete'] and not manifest.get('offlineOnly')
    assert [row['command'] for row in plan] == [0x0a, 0x0b, 0x0c, 0x0e, 0x16, 0x15, 0x12, 0x14, 0x0d,
                                               0x1e, 0x10, 0x0f, 0x11]
    assert plan[-1]['optionsHex'] == '00000000' and plan[-1]['wireBytes'] == plan[4]['wireBytes'] == 0
    assert sum(bool(row['wireBytes']) for row in plan) == 11
    collect = (direct / 'Collect.dat').read_bytes()
    control = (direct / 'ControlPara.dat').read_bytes()
    assert struct.unpack_from('<4H', control, 4) == geometry
    assert struct.unpack_from('<I', collect, 0x4c) == (address,)
    assert len(collect) == 1424 and len(control) == 640
    assert (direct / 'SheetPixel.dat').read_bytes()[3000:3002] == bytes(2)
    assert struct.unpack_from('<3I', (direct / 'PicLenPara.dat').read_bytes(), 2400) == (0, 1952, 1943)
    for name in EXACT:
        raw = (direct / name).read_bytes()
        assert raw == reference(name) == (media / name).read_bytes(), name
    native_collect = reference('Collect.dat')
    native_control = reference('ControlPara.dat')
    assert all(collect[index] == native_collect[index] for index in COLLECT_FIELDS)
    assert all(control[a:b] == native_control[a:b] for a, b in CONTROL_SPANS)
    return {
        'collectSha256': hashlib.sha256(collect).hexdigest(),
        'controlSha256': hashlib.sha256(control).hexdigest(),
        'equalMembers': list(EXACT),
        'collectFields': len(COLLECT_FIELDS),
        'controlFields': sum(b - a for a, b in CONTROL_SPANS),
        'segmentCommands': len(plan),
        'nonEmptyTransfers': sum(bool(row['wireBytes']) for row in plan),
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--exe', type=Path, required=True)
    parser.add_argument('--scratch', type=Path, default=Path('build'))
    parser.add_argument('--field-compare', type=Path, nargs=2, metavar=('SM', 'KNS'))
    parser.add_argument('--receipt', type=Path)
    args = parser.parse_args()
    exe = args.exe.resolve(strict=True)
    result = {}
    with TemporaryDirectory(prefix='history-data-compile-', dir=args.scratch.resolve(strict=True)) as path:
        root = Path(path)
        for run_name in ('history-data-baseline-r1', 'history-data-lifecycle-r1'):
            folder = f'{BASE}/{run_name}/compiled/physical-native-reference'
            work = root / run_name
            work.mkdir()
            source = work / 'input.sm'
            source.write_bytes(git_blob(folder, 'input-native.sm'))
            result[run_name] = check_project(exe, work, source, lambda name: git_blob(folder, name),
                                             0, (148, 98, 324, 184))
        if args.field_compare:
            work = root / 'amz'
            work.mkdir()
            source, kns = args.field_compare
            with ZipFile(kns) as archive:
                result['amz-lw37'] = check_project(exe, work, source.resolve(strict=True), archive.read,
                                                  37, (173, 118, 324, 184))
    if args.receipt:
        args.receipt.write_text(json.dumps(result, indent=2) + '\n', encoding='utf-8')
    for case in result:
        print(f'{case}: five exact native members, source-controlled records and USB contract verified')


if __name__ == '__main__':
    main()
