"""Compare V122 multifunction source edits and both device compiler routes."""
# 20261130-5 add

import argparse
import hashlib
import json
from pathlib import Path
import struct
from tempfile import TemporaryDirectory
from zipfile import ZipFile

from verify_native_data_group_compile import COMMANDS, EXACT
from verify_native_drawing_drafts import git_blob, objects, run


REFERENCE = ('docs/stage4-evidence/multi-function-button/physical/'
             'multi-function-button-lifecycle-r1/compiled/physical-native-reference')
PIXEL_MEMBER = 'ControlPixel.dat'


def verify(exe, folder, source, native):
    """Check agreement in the complete active records, image stream and transfer plan."""
    direct, media = folder / 'direct', folder / 'media'
    run(exe, folder, '--compile-project', source, direct)
    run(exe, folder, '--compile-native-media-parts', source, media)
    plan = json.loads(run(exe, folder, '--verify-compiled-package', direct))['transferPlan']
    assert [step['command'] for step in plan] == COMMANDS
    assert plan[-1]['optionsHex'] == '00000000' and plan[-1]['wireBytes'] == plan[4]['wireBytes'] == 0
    for name in EXACT:
        assert (direct / name).read_bytes() == (media / name).read_bytes(), name
        if name != PIXEL_MEMBER:
            assert (direct / name).read_bytes() == native(name), name
    assert struct.unpack_from('<III', (direct / 'PicLenPara.dat').read_bytes(), 2400) == (0, 6464, 6458)
    pixels = (direct / PIXEL_MEMBER).read_bytes()
    reference_pixels = native(PIXEL_MEMBER)
    assert pixels[:6458] == reference_pixels[:6458]
    record = (direct / 'ControlPara.dat').read_bytes()
    reference_record = native('ControlPara.dat')
    assert record == (media / 'ControlPara.dat').read_bytes()
    assert len(record) == len(reference_record) == 640
    spans = [(0, 20), (0x100, 0x108)]
    for index in range(record[0x103]):
        slot = 0x108 + 0x34 * index
        descriptor = slot + (8 if record[slot] == 1 else 16)
        spans.extend(((slot, slot + 1), (slot + 4, slot + 5),
                      (descriptor, descriptor + 4), (descriptor + 8, descriptor + 12)))
        if record[slot] == 2:
            spans.append((slot + 5, slot + 7))
            spans.append((slot + 8, slot + 16))
    assert all(record[start:end] == reference_record[start:end] for start, end in spans), [
        hex(index) for start, end in spans for index in range(start, end) if record[index] != reference_record[index]]
    return record, {
        'exactFixedMembers': [name for name in EXACT if name != PIXEL_MEMBER] +
                             ([PIXEL_MEMBER] if pixels == reference_pixels else []),
        'controlComparedBytes': sum(end - start for start, end in spans),
        'controlDifferentBytes': sum(a != b for a, b in zip(record, reference_record)),
        'pixelStreamSHA256': hashlib.sha256(pixels[:6458]).hexdigest(),
        'pixelTail': pixels[6458:].hex(),
        'nativePixelTail': reference_pixels[6458:].hex(),
        'commands': COMMANDS,
    }


def verify_edit(exe, folder, source, published_export):
    """Retain the untouched source and verify a reordered, edited command list on reopen."""
    ksp, recreated = folder / 'source.ksp', folder / 'untouched.sm'
    run(exe, folder, '--migrate-project', source, ksp)
    run(exe, folder, '--export-native-project', ksp, recreated)
    assert recreated.read_bytes() == source.read_bytes()
    model = json.loads(ksp.read_bytes())
    item, = objects(model)
    assert item['type'] == 'multifunction'
    bit, word = item['multiFunctionButton']['commands']
    assert (bit['address'], bit['operation']) == ('LB37', 0)
    assert (word['address'], word['operation'], word['dataType'], word['value']) == ('LW37', 1, 2, '37')
    bit.update(operation=1, address='LB38')
    word.update(address='LW42', value='91')
    item['multiFunctionButton']['commands'] = [word, bit]
    item.update(name='AMZ-MF-REORDERED', x=item['x'] + 5, y=item['y'] + 7)
    edit = folder / 'edited.sm'
    ksp.write_text(json.dumps(model, ensure_ascii=False), encoding='utf-8')
    run(exe, folder, '--export-native-project', ksp, edit)
    readback = folder / 'readback.ksp'
    run(exe, folder, '--migrate-project', edit, readback)
    reopened, = objects(json.loads(readback.read_bytes()))
    for field in ('name', 'x', 'y', 'width', 'height', 'multiFunctionButton'):
        assert reopened[field] == item[field], field
    out = folder / 'edited-device'
    run(exe, folder, '--compile-project', edit, out)
    run(exe, folder, '--verify-compiled-package', out)
    if published_export:
        published_export.write_bytes(edit.read_bytes())
    record = (out / 'ControlPara.dat').read_bytes()
    assert (record[0], record[0x103], record[0x108], record[0x13c]) == (38, 2, 2, 1)
    assert struct.unpack_from('<d', record, 0x110) == (91.0,)
    assert struct.unpack_from('<I', record, 0x120) == (42,)
    assert record[0x140] == 1 and struct.unpack_from('<I', record, 0x14c) == (38,)
    bit['operation'] = 3
    ksp.write_text(json.dumps(model, ensure_ascii=False), encoding='utf-8')
    rejected = folder / 'unsupported'
    run(exe, folder, '--compile-project', ksp, rejected, success=False)
    assert not rejected.exists()
    return record


def main():
    """Execute frozen AMT and controlled AMZ default and mixed samples."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--exe', required=True, type=Path)
    parser.add_argument('--scratch', required=True, type=Path)
    parser.add_argument('--amz', nargs=2, required=True, type=Path, metavar=('SM', 'KNS'))
    parser.add_argument('--mixed', nargs=2, required=True, type=Path, metavar=('SM', 'KNS'))
    parser.add_argument('--receipt', type=Path)
    parser.add_argument('--records', type=Path)
    parser.add_argument('--edited-sm', type=Path)
    args = parser.parse_args()
    exe = args.exe.resolve(strict=True)
    records, results = {}, {}
    with TemporaryDirectory(prefix='multi-function-verify-', dir=args.scratch.resolve(strict=True)) as temporary:
        root = Path(temporary)
        work = root / 'amt'
        work.mkdir()
        source = work / 'original.sm'
        source.write_bytes(git_blob(REFERENCE, 'input-native.sm'))
        records['amt'], results['amt'] = verify(exe, work, source, lambda name: git_blob(REFERENCE, name))
        for name, pair in (('amz', args.amz), ('mixed', args.mixed)):
            source, kns = pair
            work = root / name
            work.mkdir()
            with ZipFile(kns) as original:
                records[name], results[name] = verify(exe, work, source.resolve(strict=True), original.read)
        records['edited'] = verify_edit(exe, root, args.mixed[0].resolve(strict=True), args.edited_sm)
    for name, record in records.items():
        results.setdefault(name, {})['controlSHA256'] = hashlib.sha256(record).hexdigest()
        if args.records:
            (args.records / (name + '-control.dat')).write_bytes(record)
    if args.receipt:
        args.receipt.write_text(json.dumps(results, indent=2) + '\n', encoding='utf-8')
    print(f'{len(records)} multifunction cases passed with native output, source edits and USB contract')


if __name__ == '__main__':
    main()
