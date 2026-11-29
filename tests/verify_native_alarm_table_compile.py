"""Compare current and historical V122 alarm table compilation with original device members."""
# 20261129-25 add

import argparse
import hashlib
import json
from pathlib import Path
import struct
from tempfile import TemporaryDirectory
from zipfile import ZipFile

from verify_native_alarm_bar_compile import compare_tables, compile_project
from verify_native_drawing_drafts import git_blob, objects, run


ROLES = (('alarm-display', 18), ('history-alarm', 20))
EXACT_MEMBERS = ('AddrPara.dat', 'ControlPixel.dat', 'PicLenPara.dat', 'SheetPara.dat', 'SheetPixel.dat')


def sha(data):
    return hashlib.sha256(data).hexdigest()


def reference(folder, session):
    return f'docs/stage4-evidence/{folder}/physical/{folder}-{session}-r1/compiled/physical-native-reference'


def review_table(exe, work, folder, record_type):
    """Compile the untouched source for USB and media, then verify a moved table."""
    native = reference(folder, 'baseline')
    source = work / f'{folder}.sm'
    source.write_bytes(git_blob(native, 'input-native.sm'))
    normal, transfer = compile_project(exe, work, source)
    packed = (normal / 'ControlPara.dat').read_bytes()
    column_offset = 0x15c if record_type == 18 else 0x158
    assigned = [(0, 20), (0x100, 0x112), (0x114, 0x138), (0x138, 0x13c),
                (0x142, 0x146), (0x14c, 0x150), (column_offset, column_offset + 16)]
    member_hashes = {name: sha((normal / name).read_bytes()) for name in EXACT_MEMBERS}
    for session in ('baseline', 'lifecycle'):
        ref = reference(folder, session)
        original = git_blob(ref, 'ControlPara.dat')
        assert len(packed) == len(original) == 640 and packed[0] == record_type
        assert all(original[a:b] == packed[a:b] for a, b in assigned), (folder, session)
        for name, digest in member_hashes.items():
            assert sha(git_blob(ref, name)) == digest, (folder, session, name)
            assert (work / 'media' / name).read_bytes() == (normal / name).read_bytes()
    assert struct.unpack_from('<III', (normal / 'PicLenPara.dat').read_bytes(), 2400) == (0, 1824, 1801)
    alarm = compare_tables(exe, work, source, normal)

    changed = work / 'edited.ksp'
    moved = work / 'moved.sm'
    edit = work / 'edit'
    edit.mkdir()
    run(exe, work, '--migrate-project', source, changed)
    model = json.loads(changed.read_bytes())
    obj, = objects(model)
    obj['x'] += 7
    obj['y'] += 11
    changed.write_text(json.dumps(model, ensure_ascii=False), encoding='utf-8')
    run(exe, work, '--export-native-project', changed, moved)
    edited, _ = compile_project(exe, edit, moved)
    data = (edited / 'ControlPara.dat').read_bytes()
    assert struct.unpack_from('<4H', data, 4) == (155, 129, 324, 164)
    assert struct.unpack_from('<4I', data, 0x100) == (155, 156, 324, 137)
    assert (edited / 'ControlPixel.dat').read_bytes() == (normal / 'ControlPixel.dat').read_bytes()
    assert (edited / 'AlarmMuti.dat').read_bytes() == (normal / 'AlarmMuti.dat').read_bytes()
    return dict(source=sha(source.read_bytes()), original=member_hashes, recordType=record_type,
                assignedControlBytes=sum(b - a for a, b in assigned), alarm=alarm, transfer=transfer)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--exe', type=Path, required=True)
    parser.add_argument('--scratch', type=Path, default=Path('build'))
    parser.add_argument('--receipt', type=Path)
    parser.add_argument('--field-compare', type=Path, nargs=2, action='append', default=[],
                        metavar=('SM', 'NATIVE_KNS'))
    args = parser.parse_args()
    exe = args.exe.resolve(strict=True)
    with TemporaryDirectory(prefix='alarm-table-', dir=args.scratch.resolve(strict=True)) as outer:
        root = Path(outer)
        result = {}
        for folder, record in ROLES:
            work = root / folder
            work.mkdir()
            result[folder] = review_table(exe, work, folder, record)
            print(f'{folder}: both original runs and a moved-source build passed', flush=True)
        for index, (source, native) in enumerate(args.field_compare):  # 20261129-28 add
            media = root / f'field-{index}'
            run(exe, root, '--compile-native-media-parts', source.resolve(strict=True), media)
            with ZipFile(native) as original:
                for name in ('ControlPixel.dat', 'PicLenPara.dat'):
                    candidate = (media / name).read_bytes()
                    assert candidate == original.read(name), (source.name, name)
            print(f'{source.name}: all frames and offsets match native KNS', flush=True)
    if args.receipt:
        args.receipt.write_text(json.dumps(result, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')


if __name__ == '__main__':
    main()
