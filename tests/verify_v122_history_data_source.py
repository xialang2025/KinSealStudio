"""Verify the V122 single-collector history table source and its linked local address."""
# 20261129-27 add

import argparse
import json
from pathlib import Path
from tempfile import TemporaryDirectory

from verify_amz_local_page_io import layout, value
from verify_native_drawing_drafts import git_blob, objects, run


def verify(exe, work):
    """Check exact untouched round-trip and the permitted table and collector edits."""
    source = work / 'history.sm'
    model_file = work / 'history.ksp'
    saved = work / 'saved.sm'
    raw = git_blob('docs/stage4-evidence/history-data/native', 'history-data-default.sm')
    source.write_bytes(raw)
    run(exe, work, '--migrate-project', source, model_file)
    model = json.loads(model_file.read_bytes())
    obj, = objects(model)
    collection, = [n for n in model['configurationNodes'] if n['kind'] == 'dataCollection']
    prop = collection['properties']
    assert obj['type'] == 'historydata'
    assert obj['historyData']['collectionId'] == collection['id']
    assert collection['name'] == 'C24Default' and prop['readAddress'] == 'LW0'

    run(exe, work, '--export-native-project', model_file, saved)
    assert saved.read_bytes() == raw
    obj['name'] = 'Edited history table'
    obj['x'] += 7
    obj['y'] += 9
    collection['name'] = 'History37'
    prop['readAddress'] = 'LW37'
    model_file.write_text(json.dumps(model, ensure_ascii=False), encoding='utf-8')
    run(exe, work, '--export-native-project', model_file, saved)
    changed = saved.read_bytes()
    fields = layout(exe, work, saved)
    assert value(changed, fields, 'config.cc[0].head.4') == 'History37'
    assert value(changed, fields, 'config.cc[0].48.0') == 'LW37'
    assert value(changed, fields, 'config.cc[0].48.4') == '37'
    run(exe, work, '--migrate-project', saved, model_file)
    reopened = json.loads(model_file.read_bytes())
    actual, = objects(reopened)
    for key in ('name', 'x', 'y', 'width', 'height', 'historyData'):
        assert actual[key] == obj[key], key
    assert reopened['configurationNodes'] == model['configurationNodes']

    obj['width'] += 1
    model_file.write_text(json.dumps(model, ensure_ascii=False), encoding='utf-8')
    run(exe, work, '--export-native-project', model_file, saved, success=False)
    assert saved.read_bytes() == changed


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--exe', required=True, type=Path)
    parser.add_argument('--scratch', default=Path('build'), type=Path)
    args = parser.parse_args()
    with TemporaryDirectory(prefix='v122-history-source-', dir=args.scratch.resolve(strict=True)) as temp:
        verify(args.exe.resolve(strict=True), Path(temp))
    print('Default history source, local collection, move, and LW37 re-open verified.')


if __name__ == '__main__':
    main()
