"""Verify that an active local alarm bar compiles its source-bound alarm tables and USB contract."""
# 20261129-22 add

import argparse
from copy import deepcopy
import hashlib
import json
from pathlib import Path
import struct
import sys
from tempfile import TemporaryDirectory

from verify_native_drawing_drafts import ROOT, git_blob, objects, run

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
    driver, = [row for row in manifest['transferPlan'] if row['command'] == 0x11]  # 20261129-29 add
    assert driver['wireBytes'] == 0
    assert (normal / 'Modbus_RTU_com1.bin').stat().st_size > 0
    assert (normal / 'SheetPixel.dat').read_bytes()[3000:3002] == b'\0\0'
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
    manifest_path = package / 'compiler-manifest.json'
    original_manifest = manifest_path.read_text(encoding='utf-8')
    previous = json.loads(original_manifest)
    driver = previous['transferPlan'][-1]
    assert driver['command'] == 0x11
    disk_driver = (package / 'Modbus_RTU_com1.bin').read_bytes()
    driver.update(optionsHex=struct.pack('<I', len(disk_driver)).hex(), wireBytes=len(disk_driver),
                  wireSha256=sha(disk_driver))
    manifest_path.write_text(json.dumps(previous, ensure_ascii=False), encoding='utf-8')
    normalized = json.loads(run(exe, baseline, '--verify-compiled-package', package))
    assert normalized['transferPlan'] == json.loads(original_manifest)['transferPlan']
    driver['wireSha256'] = '0' * 64
    manifest_path.write_text(json.dumps(previous, ensure_ascii=False), encoding='utf-8')
    run(exe, baseline, '--verify-compiled-package', package, success=False)
    manifest_path.write_text(original_manifest, encoding='utf-8')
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


def exercise_mixed(exe, work, field_source=None):  # 20261129-24 add
    """Combine the original AMZ bar with local set/reset and verify their source-bound records."""
    source = ROOT / 'tests/fixtures/native-source/data-display/alarmbar-lb0-amz-v51.sm'
    model_path = work / 'mixed.ksp'
    run(exe, work, '--migrate-project', source, model_path)
    model = json.loads(model_path.read_bytes())
    buttons = json.loads((ROOT / 'samples/stage10/bit-lamp-local.ksp').read_bytes())
    language, = model['languages']
    bar, = objects(model)
    bar['layer'] = 2
    for index, name in enumerate(('SET LB0', 'RESET LB0')):
        button = deepcopy(next(obj for obj in objects(buttons) if obj['id'] == f'bit-{index+1}'))
        button.update(address='LB0', name=name, x=90 + index * 180, y=260, layer=1)
        properties = button['bitButton']
        properties.update(indicator=False, dualMonitor=False, monitorBitAddress='LB0')
        for state in properties['states']:
            state['sharedText'] = name
            state['text']['texts'] = {language: name}
        objects(model).append(button)
    model_path.write_text(json.dumps(model, ensure_ascii=False), encoding='utf-8')
    mixed = field_source if field_source else work / 'AMZ-ALARM-ACTIVE.sm'
    run(exe, work, '--export-native-project', model_path, mixed)
    package, transfer = compile_project(exe, work, mixed)
    baseline = work / 'baseline'
    baseline.mkdir()
    original, _ = compile_project(exe, baseline, source)
    for name in ('AlarmPara.dat', 'AlarmMuti.dat', 'AddrPara.dat', 'SheetPixel.dat'):
        assert (package / name).read_bytes() == (original / name).read_bytes(), name
    control = (package / 'ControlPara.dat').read_bytes()
    records = [control[i:i+640] for i in range(0, len(control), 640)]
    assert [item[0] for item in records] == [19, 10, 10]
    assert [struct.unpack_from('<I', item, 0x114)[0] for item in records[1:]] == [1, 0]
    assert all(item[0x118:0x11a] == b'\0B' and struct.unpack_from('<I', item, 0x120)[0] == 0 for item in records[1:])
    assert [struct.unpack_from('<I', item, 12)[0] for item in records] == [0, 38400, 38400 + 165 * 85 * 2]
    assert (package / 'SheetPara.dat').read_bytes()[2] == 3
    objects(model)[1]['x'] = bar['x']
    objects(model)[1]['y'] = bar['y']
    model_path.write_text(json.dumps(model, ensure_ascii=False), encoding='utf-8')
    run(exe, work, '--compile-project', model_path, work / 'overlap', success=False)
    return dict(source=sha(mixed.read_bytes()), controls=sha(control), unchangedAlarmTable=transfer)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--exe', type=Path, required=True)
    parser.add_argument('--scratch', type=Path, required=True)
    parser.add_argument('--receipt', type=Path)
    parser.add_argument('--field-source', type=Path)
    args = parser.parse_args()
    with TemporaryDirectory(prefix='alarm-compile-', dir=args.scratch.resolve(strict=True)) as path:
        exe = args.exe.resolve(strict=True)
        work = Path(path)
        result = exercise(exe, work)
        mixed = work / 'mixed'
        mixed.mkdir()
        result['mixedPage'] = exercise_mixed(exe, mixed, args.field_source.resolve() if args.field_source else None)
    if args.receipt:
        args.receipt.write_text(json.dumps(result, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')
    print('Original and edited alarm tables, five device members and USB payload 0x16 verified.')


if __name__ == '__main__':
    main()
