"""Verify that an active local alarm bar compiles its source-bound alarm tables and USB contract."""
# 20261129-22 add

import argparse
import hashlib
import json
from pathlib import Path
import struct
import sys
from tempfile import TemporaryDirectory

from verify_native_drawing_drafts import ROOT, git_blob, run

sys.path.insert(0, str(ROOT / 'tools'))
from native_alarm_fields import compare_alarm_fields, encode_alarm, read_fields


REFERENCE = 'docs/stage4-evidence/alarm-bar/physical/alarm-bar-lifecycle-r1/compiled/physical-native-reference'
FIXED_CONTROL = ((0, 1), (4, 20), (0x100, 0x110), (0x114, 0x134))
FRAME_MEMBERS = ('SheetPara.dat', 'SheetPixel.dat', 'ControlPixel.dat', 'PicLenPara.dat', 'AddrPara.dat')


def sha(raw):
    return hashlib.sha256(raw).hexdigest()


def source_fields(exe, work, source):
    """Use the independent prior Python field encoder on the actual saved source."""
    result = work / 'layout.json'
    run(exe, work, '--inspect-native-source', source, result)
    return read_fields(source.read_bytes(), json.loads(result.read_bytes()))


def compare_tables(exe, work, source, package):
    """Compare every assigned byte and both complete deterministic message slots."""
    parameters, messages = encode_alarm(source_fields(exe, work, source))
    data = (package / 'AlarmPara.dat').read_bytes()
    labels = (package / 'AlarmMuti.dat').read_bytes()
    summary = {
        'parameters': compare_alarm_fields(data, 47840, parameters),
        'messages': compare_alarm_fields(labels, len(messages) * 50, messages),
    }
    assert all(row['changedAssignedBytes'] == 0 for row in summary.values())
    assert all(labels[start:start + 50] == value.ljust(50, b'\0') for start, value in messages.items())
    return summary


def compile_project(exe, work, source):
    """Publish both supported directory representations and validate the actual USB plan."""
    normal, media, contract = (work / n for n in ('normal', 'media', 'contract.json'))
    run(exe, work, '--compile-project', source, normal)
    run(exe, work, '--compile-native-media-parts', source, media)
    manifest = json.loads(run(exe, work, '--verify-compiled-package', normal))
    assert manifest['complete'] and not manifest.get('offlineOnly')
    assert len(manifest['files']) == 13 and 'AlarmMuti.dat' in manifest['files']
    assert 'Message.dat' not in manifest['files'] and 'MarcoVar.dat' not in manifest['files']
    run(exe, work, '--transfer-contract', source, contract)
    transfer, = [row for row in manifest['transferPlan'] if row['command'] == 0x16]
    labels = (normal / 'AlarmMuti.dat').read_bytes()
    assert transfer['name'] == 'AlarmMuti.dat' and transfer['wireBytes'] == len(labels)
    assert transfer['wireSha256'] == sha(labels)
    assert (media / 'AlarmMuti.dat').read_bytes() == labels
    assert (media / 'AlarmPara.dat').read_bytes() == (normal / 'AlarmPara.dat').read_bytes()
    return normal, transfer


def exercise(exe, work):
    """Compare the historical original and exercise one edited source without external addresses."""
    source = work / 'alarm.sm'
    source.write_bytes(git_blob(REFERENCE, 'input-native.sm'))
    baseline = work / 'baseline'
    baseline.mkdir()
    package, transfer = compile_project(exe, baseline, source)
    original_control = git_blob(REFERENCE, 'ControlPara.dat')
    control = (package / 'ControlPara.dat').read_bytes()
    assert all(control[a:b] == original_control[a:b] for a, b in FIXED_CONTROL)
    exact = {name: sha((package / name).read_bytes()) for name in FRAME_MEMBERS
             if (package / name).read_bytes() == git_blob(REFERENCE, name)}
    assert set(exact) == set(FRAME_MEMBERS), exact
    for name in ('AlarmPara.dat', 'AlarmMuti.dat'):
        spans = encode_alarm(source_fields(exe, baseline, source))
        index = (name == 'AlarmMuti.dat')
        candidate = (package / name).read_bytes()
        original = git_blob(REFERENCE, name)
        assert not compare_alarm_fields(original, len(candidate), spans[index])['changedAssignedBytes']
    first = compare_tables(exe, baseline, source, package)

    edit = work / 'edited'
    edit.mkdir()
    project, changed = edit / 'input.ksp', edit / 'changed.sm'
    run(exe, edit, '--migrate-project', source, project)
    model = json.loads(project.read_bytes())
    alarm, = [n['properties'] for n in model['configurationNodes'] if n['kind'] == 'alarm']
    alarm['readAddress'] = 'LB37'
    language, = model['languages']
    alarm['rows'][0]['messages'][language] = '告警37'
    alarm['rows'][1]['used'] = False
    project.write_text(json.dumps(model, ensure_ascii=False), encoding='utf-8')
    run(exe, edit, '--export-native-project', project, changed)
    changed_package, _ = compile_project(exe, edit, changed)
    second = compare_tables(exe, edit, changed, changed_package)
    params = (changed_package / 'AlarmPara.dat').read_bytes()
    assert struct.unpack_from('<I', params, 16)[0] == 37 and params[120] == 0
    assert (changed_package / 'AlarmMuti.dat').read_bytes().startswith('告警37'.encode('cp936') + b'\0')
    return dict(executable=sha(exe.read_bytes()), originalSource=sha(source.read_bytes()),
                identicalMembers=exact, checkedControlBytes=sum(b-a for a, b in FIXED_CONTROL),
                originalRegistration=first, editedRegistration=second, transfer=transfer)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--exe', type=Path, required=True)
    parser.add_argument('--scratch', type=Path, required=True)
    parser.add_argument('--receipt', type=Path)
    args = parser.parse_args()
    with TemporaryDirectory(prefix='alarm-compile-', dir=args.scratch.resolve(strict=True)) as path:
        result = exercise(args.exe.resolve(strict=True), Path(path))
    if args.receipt:
        args.receipt.write_text(json.dumps(result, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')
    print('Original and edited alarm tables, five device members and USB payload 0x16 verified.')


if __name__ == '__main__':
    main()
