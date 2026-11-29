"""Verify the typed V122 local data-group source against both original input layouts."""
# 20261129-26 add

import argparse
import hashlib
import json
from pathlib import Path
from tempfile import TemporaryDirectory

from verify_amz_local_page_io import layout, value
from verify_native_drawing_drafts import git_blob, objects, run


def verify(exe, work, name, sampled):
    """Exercise the no-op writer, changed local operands, and mirrored stroke fields."""
    original = work / f'{name}.sm'
    imported = work / 'typed.ksp'
    output = work / 'written.sm'
    raw = git_blob('docs/stage4-evidence/data-group/native', original.name)
    original.write_bytes(raw)
    run(exe, work, '--migrate-project', original, imported)
    model = json.loads(imported.read_bytes())
    item, = objects(model)
    group = item['datagroup']
    assert item['type'] == 'datagroup'
    assert (group['dataType'], group['sampleMode'], group['samplePoints'], group['rangeSource']) == (
        (1, 1, 250, 1) if sampled else (0, 0, 100, 0)
    )
    run(exe, work, '--export-native-project', imported, output)
    assert output.read_bytes() == raw, name

    item['name'] = 'Edited local data group'
    item['x'] += 7
    item['y'] += 9
    group.update(triggerAddress='LB37', readAddress='LW41', channelColor='#123456', lineStyle=2)
    if sampled:
        group.update(sampleAddress='LW53', maximumAddress='LW61')
    imported.write_text(json.dumps(model, ensure_ascii=False), encoding='utf-8')
    run(exe, work, '--export-native-project', imported, output)
    edited = output.read_bytes()
    fields = layout(exe, work, output)
    assert value(edited, fields, 'object[0].private.4.0') == 'LB37'
    assert value(edited, fields, 'object[0].private.5.0') == 'LW41'
    assert value(edited, fields, 'object[0].private.channel[0].1') == 3
    if sampled:
        assert value(edited, fields, 'object[0].private.6.0') == 'LW53'
        assert value(edited, fields, 'object[0].private.tail.21.0') == 'LW61'
    run(exe, work, '--migrate-project', output, imported)
    roundtrip, = objects(json.loads(imported.read_bytes()))
    for key in ('name', 'x', 'y', 'width', 'height', 'datagroup'):
        assert roundtrip[key] == item[key], (name, key)
    item['width'] += 1
    imported.write_text(json.dumps(model, ensure_ascii=False), encoding='utf-8')
    run(exe, work, '--export-native-project', imported, output, success=False)
    assert output.read_bytes() == edited
    return hashlib.sha256(raw).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--exe', type=Path, required=True)
    parser.add_argument('--scratch', type=Path, default=Path('build'))
    args = parser.parse_args()
    with TemporaryDirectory(prefix='v122-data-group-', dir=args.scratch.resolve(strict=True)) as parent:
        for name, sampled in (('group-default', False), ('group-address', True)):
            work = Path(parent) / name
            work.mkdir()
            digest = verify(args.exe.resolve(strict=True), work, name, sampled)
            print(f'{name}: {digest}')


if __name__ == '__main__':
    main()
