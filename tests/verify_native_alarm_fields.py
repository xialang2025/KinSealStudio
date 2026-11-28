"""Compare SM-derived alarm fields with original Git blobs and logged V5.1 compilations."""
# 20261128-10 add
import argparse
from collections import Counter, defaultdict
from functools import lru_cache
import hashlib
import itertools
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import zipfile
import zlib

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from native_alarm_fields import (BIT_BYTES, CONDITION_BYTES, MESSAGE_BYTES, compare_alarm_fields,
                                encode_alarm, local_alarm_address, page_reference, read_fields, write_messages)

REVISION = "e3b72657"


def sha(data):
    """Return the SHA-256 identity recorded by the native compiler logger."""
    return hashlib.sha256(data).hexdigest()


def verify_writer(path):
    """Pin the installed V5.1 writer's block copies, strides and separately serialized flags."""
    import pefile
    image = path.read_bytes()
    identity = sha(image)
    if identity != "305592b4e4bc1b15a707c7bc832c31f27ca0958b97f9c79a5b50ac6df49e907c":
        raise ValueError("the selected binary differs from the original V5.1 reference")
    anchors = {
        0x91299f: "8db53444ffffb90c2600008bbd2044fffff3a5",
        0x9129b8: "05309800008db564dcffff66b9ac0889c7f3a5",
        0x9129e6: "c7442408e0ba0000", 0x9124d6: "83850c44ffff4c",
        0x91256e: "8b85f443ffffc1e0040385f443ffff8b95f443ffff8d0482c1e00289850044ffff",
        0x9127c9: "83850c44ffff1083851444ffff4083bd2444ffff04", 0x912730: "dd5b04",
        0x91b3a9: "0fb68634010000", 0x91b3c0: "0fb686fc000000",
        0x912bf9: "0fb681fc000000898560dcffff", 0x912b74: "0fb68234010000898510ffffff",
        0x912be4: "e86b8fc6ff", 0x912b59: "e8f68fc6ff",  # Both alarm blocks call the same descriptor writer.
        0x57bee3: "8a41028b5d0c884302", 0x57bf47: "ff1538c063018b5d0c894308c6430500",
        0x902569: "c744240800000000", 0x902585: "ffd785c075cd89d8", 0x902598: "bbffffffff",
    }
    with pefile.PE(data=image, fast_load=True) as pe:
        for address, expected in anchors.items():
            start = pe.get_offset_from_rva(address - pe.OPTIONAL_HEADER.ImageBase)
            value = bytes.fromhex(expected)
            if image[start:start + len(value)] != value:
                raise ValueError(f"unexpected native instruction at {address:x}")
    return {"sha256": identity, "anchors": [hex(addr) for addr in sorted(anchors)]}


def compare_fields(blob, length, fields):
    """Check the exact offset and size of each encoded range against the independent original."""
    if len(blob) != length:
        raise ValueError("wrong original length")
    previous = 0
    for offset, value in sorted(fields.items()):
        if offset < previous or offset + len(value) > length or blob[offset:offset + len(value)] != value:
            raise ValueError(f"field mismatch at {offset}")
        previous = offset + len(value)
    return sum(map(len, fields.values()))


def run(exe, scratch):
    """Read the fixed corpus once; supply only the native SM to the field encoder."""
    tree = {}
    listing = subprocess.check_output(["git", "ls-tree", "-rz", REVISION], cwd=ROOT)
    for entry in filter(None, listing.split(b"\0")):
        info, name = entry.split(b"\t", 1)
        tree[name.decode()] = info.split()[2]
    pipe = subprocess.Popen(["git", "cat-file", "--batch"], cwd=ROOT, stdin=subprocess.PIPE, stdout=subprocess.PIPE)

    @lru_cache(maxsize=2048)
    def blob(oid):
        """Retrieve a blob by immutable Git identity from the local batch reader."""
        pipe.stdin.write(oid + b"\n")
        pipe.stdin.flush()
        length = int(pipe.stdout.readline().split()[2])
        data = pipe.stdout.read(length)
        if len(data) != length or pipe.stdout.read(1) != b"\n":
            raise ValueError("incomplete Git blob")
        return data

    @lru_cache(maxsize=512)
    def compile_source(oid):
        """Use a validated Qt field map for the source only; no comparison file enters the writer."""
        data = blob(oid)
        source = scratch / "source.sm"
        source.write_bytes(data)
        child = subprocess.run([str(exe), "--inspect-native-source", str(source)], timeout=30,
                               env=dict(os.environ, TEMP=str(scratch), TMP=str(scratch), QT_QPA_PLATFORM="offscreen"),
                               creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0), capture_output=True, check=True)
        fields = read_fields(data, json.loads(child.stdout))
        return encode_alarm(fields), fields["config.ec.0"], fields["config.124.0"]

    compiled = {}
    same_source = defaultdict(list)
    try:
        for name, oid in tree.items():
            folder, _, basename = name.rpartition("/")
            if basename == "input-native.sm" and folder + "/AlarmPara.dat" in tree:
                compiled[folder] = oid
                same_source[oid].append(folder)
        adjacent = len(compiled)
        # Stage 4's GUI logger separately records the SHA of the edited source and each compiled file.
        for path, log_oid in tree.items():
            if "/native/native-probe-" not in path or not path.endswith(".json"):
                continue
            if not any("/" + family + "/" in path for family in ("alarm-bar", "alarm-display", "history-alarm")):
                continue
            log = json.loads(blob(log_oid))
            root = path.rsplit("/", 1)[0]
            for record in log.get("nativeCompilations", []):
                files = {f["path"]: f["sha256"] for f in record.get("files", [])}
                if not {"AlarmPara.dat", "AlarmMuti.dat"} <= files.keys():
                    continue
                folder = root + "/compiled/" + record["label"]
                source = next(f for f in log["outputs"] if f["sha256"] == record["sourceSha256"])
                oid = tree[root + "/" + source["path"]]
                if sha(blob(oid)) != record["sourceSha256"] or any(
                    sha(blob(tree[folder + "/" + n])) != files[n] for n in ("AlarmPara.dat", "AlarmMuti.dat")
                ):
                    raise ValueError("native source/output identities differ from the original log")
                compiled[folder] = oid
        samples = []
        counts = Counter()
        for folder, oid in sorted(compiled.items()):
            (para, messages), bits, groups = compile_source(oid)
            original = blob(tree[folder + "/AlarmPara.dat"])
            multilingual = blob(tree[folder + "/AlarmMuti.dat"])
            known = compare_fields(original, BIT_BYTES + CONDITION_BYTES, para)
            text_known = compare_fields(multilingual, len(messages) * MESSAGE_BYTES, messages)
            if not bits:
                # This is a corpus observation, measured separately from explicit native assignments.
                counts["inactiveBitZeroPrefix"] += int(not any(original[:BIT_BYTES]))
                counts["inactiveBitTables"] += 1
            counts["completeAlarmMuti"] += int(text_known == len(multilingual))
            counts["activeBit"] += bool(bits)
            counts["activeCondition"] += bool(groups)
            if bits or groups:
                samples.append(dict(folder=folder, sourceSHA256=sha(blob(oid)), bits=bits, groups=groups,
                                    alarmBytesVerified=known, messageBytesVerified=text_known,
                                    messageLength=len(multilingual), alarmSHA256=sha(original), messageSHA256=sha(multilingual)))
        differences = []
        changed_offsets = set()
        changed_occurrences = 0
        assigned_comparisons = 0
        for oid, folders in same_source.items():
            if len(folders) < 2:
                continue
            (parameters, _), _, _ = compile_source(oid)
            assigned = {offset + index for offset, value in parameters.items() for index in range(len(value))}
            for a, b in itertools.combinations(folders, 2):
                lhs = blob(tree[a + "/AlarmPara.dat"])
                rhs = blob(tree[b + "/AlarmPara.dat"])
                positions = {i for i, (x, y) in enumerate(zip(lhs, rhs)) if x != y}
                if assigned & positions:
                    raise ValueError("same SM produced differing assigned parameter bytes")
                changed_offsets.update(positions)
                changed_occurrences += len(positions)
                assigned_comparisons += len(assigned)
                differences.append(len(positions))
        if not samples or not counts["activeCondition"] or len(compiled) <= adjacent or not min(differences):
            raise ValueError("missing original positive or same-source negative controls")
        return dict(revision=REVISION, adjacent=adjacent, logged=len(compiled)-adjacent,
                    sourceBodies=compile_source.cache_info().currsize, comparisons=len(compiled), counts=dict(counts),
                    sameSourceGroups=sum(len(v) > 1 for v in same_source.values()), sameSourcePairs=len(differences),
                    fullAlarmEqualPairs=differences.count(0), minPairChanged=min(differences), maxPairChanged=max(differences),
                    sameSourceResiduals=dict(assignedComparisons=assigned_comparisons, assignedMismatches=0,
                                             differingByteOccurrences=changed_occurrences, distinctOffsets=len(changed_offsets),
                                             offsetsInBitBlock=sum(i < BIT_BYTES for i in changed_offsets),
                                             offsetsInConditionBlock=sum(i >= BIT_BYTES for i in changed_offsets)),
                    activeSamples=samples)
    finally:
        pipe.stdin.close()
        pipe.wait()


def slot_boundaries(scratch):
    """Check the complete-writer boundary, code-page truncation and retention of a previous output."""
    path = scratch / "AlarmMuti.dat"
    values = {"config.ec.0": 1, "config.124.0": 0, "config.ec.1": 300, "config.d0": 0, "config.134.1": 1,
              "config.100.count": 1, "config.104.count": 1, "config.108.count": 1, "config.108[0].0": 1,
              "config.100[0]": "未使用", "config.104[0]": "未使用", "system.164.count": 1, "system.identity.15": 1,
              "project.pages.count": 1, "page.head.18": "画面1"}
    for text in ("A"*49, "A"*48 + "中", "A"*49 + "中", "A"*60):
        values["config.108[0].1"] = text
        para, slots = encode_alarm(values)
        write_messages(path, slots)
        expected = (text.encode("cp936") + b"\0")[:50]
        if (path.read_bytes() != expected or para[68] != expected
                or para[1] != bytes([44]) or para[BIT_BYTES-4] != b"\1\0\0\0"):
            raise ValueError("wrong complete message slot")
    before = path.read_bytes()
    values["config.108[0].1"] = "短"
    _, slots = encode_alarm(values)
    try:
        write_messages(path, slots)
    except ValueError:
        if path.read_bytes() != before:
            raise ValueError("rejected short message changed output")
    else:
        raise ValueError("unverified trailing bytes were accepted")
    write_messages(path, {})
    if path.read_bytes():
        raise ValueError("empty table did not compile exactly")


def inspect_alarm_source(exe, source, scratch):
    """Inspect a saved source without reading the candidate DAT and without a GUI or hardware connection."""
    path = scratch / "verified-alarm.sm"
    path.write_bytes(source)
    result = subprocess.run([str(exe), "--inspect-native-source", str(path)], capture_output=True, check=True,
                            timeout=30, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
                            env=dict(os.environ, TMP=str(scratch), TEMP=str(scratch), QT_QPA_PLATFORM="offscreen"))
    layout = json.loads(result.stdout)
    return layout, read_fields(source, layout)


def field_controls(exe, scratch):
    """Edit valid V122 source spans and check address selectors, local station, destination names and exclusions."""
    root = "docs/stage4-evidence/alarm-bar/native"
    source = subprocess.check_output(["git", "show", REVISION + ":" + root + "/alarm-condition.sm"], cwd=ROOT)
    layout, _ = inspect_alarm_source(exe, source, scratch)
    values = {"config.d4.0": "LB321", "config.d4.3": 100, "config.d4.4": "321",
              "config.10c.0": "LW789", "config.10c.3": 100, "config.10c.4": "789", "page.head.18": "Pump甲",
              "config.100[0]": "pUMp甲", "config.104[1]": "absent"}
    edited = bytearray(source)
    for field in reversed(layout["fields"]):
        if field["path"] not in values:
            continue
        val = values.pop(field["path"])
        if isinstance(val, str):
            encoded = val.encode("utf-16-be")
            encoded = len(encoded).to_bytes(4, "big") + encoded
        else:
            encoded = bytes([val])
        edited[field["start"]:field["end"]] = encoded
    if values:
        raise ValueError("source fixture lacks necessary control inputs")
    _, values = inspect_alarm_source(exe, bytes(edited), scratch)
    para, _ = encode_alarm(values)
    if (para[8] != b"\x00Bd" or para[13] != b"\x00" or para[16] != bytes.fromhex("41010000")
            or para[BIT_BYTES+8] != b"\x00Wd" or para[BIT_BYTES+13] != b"\x00"
            or para[BIT_BYTES+16] != bytes.fromhex("15030000") or para[46] != b"\x00\x00"
            or para[120+4] != b"\xff\xff"):
        raise ValueError("controlled source-to-alarm encoding mismatch")
    if page_reference("PUMP", ["初始页", "Pump", "PUMP"]) != 1 or page_reference("ffi", ["ﬃ"]) is not None:
        raise ValueError("page matching lost first-ordinal or Unicode uncertainty")
    negative = (("config.d4.1", 1), ("config.d4.4", "12.3"), ("config.d4.0", "LB11"), ("config.d4.6", 1))
    for field, value in negative:
        if local_alarm_address(dict(values, **{field: value}), "config.d4", "LB", 8):
            raise ValueError("unsupported descriptor was assigned bytes")
    # Independently compiled original system records use the same space, W selector, station and index layout.
    for title, offset, n in (("hmi-lw321", 356, 321), ("plc-lw789", 756, 789)):
        for repeat in ("r1", "r2"):
            filename = f"docs/stage2-system-io-evidence/steady-{title}-{repeat}-SysPara.dat"
            original = subprocess.check_output(["git", "show", REVISION + ":" + filename], cwd=ROOT)
            descriptor = original[offset:offset+36]
            if descriptor[:3] != b"\x00Wd" or int.from_bytes(descriptor[8:12], "little") != n:
                raise ValueError("shared original address format mismatch")
    original_folder = root + "/compiled/alarm-condition-r6/"
    compare_dir = scratch / "compare-fields"
    compare_dir.mkdir()
    original_path = compare_dir / "AlarmPara.dat"
    for member in ("AlarmPara.dat", "AlarmMuti.dat"):
        datum = subprocess.check_output(["git", "show", REVISION + ":" + original_folder + member], cwd=ROOT)
        (compare_dir / member).write_bytes(datum)
    source_path = scratch / "verified-alarm.sm"
    source_path.write_bytes(source)
    map_path = scratch / "source-map.json"
    map_path.write_text(json.dumps(layout), encoding="utf8")
    command = [sys.executable, "-B", str(ROOT / "tools/native_alarm_fields.py"), str(source_path),
               str(map_path), "--compare-directory", str(compare_dir)]
    # A one-byte mutation outside the assignments keeps their projection equal; an active change must fail.
    altered = bytearray(original_path.read_bytes())
    altered[11] ^= 1
    original_path.write_bytes(altered)
    before = json.loads(subprocess.check_output(command))
    if before["AlarmPara.dat"]["changedAssignedBytes"] or not before["AlarmPara.dat"]["uncheckedBytes"]:
        raise ValueError("unassigned byte counted as a field mismatch")
    altered[8] ^= 1
    original_path.write_bytes(altered)
    change = subprocess.run(command, capture_output=True)
    if change.returncode != 1 or json.loads(change.stdout)["AlarmPara.dat"]["firstChangedOffset"] != 8:
        raise ValueError("active alarm change not reported by the comparison command")
    return dict(editedSourceSha256=sha(edited), baseBit="LB321", baseWord="LW789", station=100,
                firstCaseInsensitivePageOrdinal=0, absentPageOrdinal=65535,
                originalNonzeroWordControls=4, unknownDescriptorsExcluded=len(negative),
                cliDetectedActiveChange=True, cliKeptUnassignedByteUnchecked=True)


def check_live_packages(exe, scratch, packages):
    """Compare the exact embedded source and the two alarm members within each frozen original ZIP."""
    reports = []
    for path in packages:
        with zipfile.ZipFile(path) as archive:
            names = archive.namelist()
            if any(names.count(n) != 1 for n in ("upLoad.knr", "AlarmPara.dat", "AlarmMuti.dat")):
                raise ValueError("missing or ambiguous alarm ZIP member")
            knr = archive.read("upLoad.knr")
            source = zlib.decompress(knr[4:])
            if int.from_bytes(knr[:4], "big") != len(source):
                raise ValueError("incorrect embedded SM length")
            _, values = inspect_alarm_source(exe, source, scratch)
            para, messages = encode_alarm(values)
            raw = archive.read("AlarmPara.dat")
            fields = compare_alarm_fields(raw, BIT_BYTES + CONDITION_BYTES, para)
            strings = compare_alarm_fields(archive.read("AlarmMuti.dat"), len(messages)*MESSAGE_BYTES, messages)
            if fields["changedAssignedBytes"] or strings["changedAssignedBytes"]:
                raise ValueError("original package differs in known alarm fields: " + str(path))
            reports.append(dict(name=path.name, packageSHA256=sha(path.read_bytes()), embeddedSourceSHA256=sha(source),
                                bits=values["config.ec.0"], groups=values["config.124.0"], parameters=fields,
                                messages=strings, zeroBitBlock=not any(raw[:BIT_BYTES])))
    return reports


def compare_source_fields(left, right):
    """Compare the entire source by ordered field identity so resized QStrings do not hide later differences."""
    fields = []
    for source, layout in (left, right):
        spans = []
        end = 0
        for item in layout["fields"]:
            if item["start"] != end or not end < item["end"] <= len(source):
                raise ValueError("non-contiguous source map")
            spans.append((item["path"], item["kind"], source[end:item["end"]]))
            end = item["end"]
        if end != len(source):
            raise ValueError("source map leaves trailing bytes unchecked")
        fields.append(spans)
    if [row[:2] for row in fields[0]] != [row[:2] for row in fields[1]]:
        raise ValueError("source field names, types or order changed")
    changes = {}
    for (name, kind, old), (_, _, new) in zip(*fields):
        if old != new:
            changes[name] = dict(kind=kind, beforeBytes=len(old), afterBytes=len(new),
                                 before=old[4:].decode("utf-16-be") if kind == "q" else old.hex(),
                                 after=new[4:].decode("utf-16-be") if kind == "q" else new.hex())
    return changes


def check_controlled_package(exe, scratch, input_path, expected_path, package):
    """Verify the sealed predictions, unique edits, embedded source, unpacked files and base-fixture control."""
    # 20261128-44 add. The original input, its prediction and the independently compiled output are separate.
    source = input_path.read_bytes()
    frozen = json.loads(expected_path.read_bytes())
    if (sha(source) != frozen["sourceSHA256"] or len(source) != frozen["sourceBytes"]
            or frozen["referenceRevision"] != REVISION):
        raise ValueError("input or revision differs from the previously sealed prediction")
    fixture = subprocess.check_output(
        ["git", "show", REVISION + ":docs/stage4-evidence/alarm-bar/native/alarm-condition.sm"], cwd=ROOT)
    if sha(fixture) != frozen["referenceSHA256"]:
        raise ValueError("base fixture differs from the one used for the controlled edits")
    with zipfile.ZipFile(package) as archive:
        names = archive.namelist()
        if len(names) != 18 or len(set(names)) != len(names):
            raise ValueError("expected 18 distinct native members")
        members = {}
        for name in names:
            if Path(name).name != name:
                raise ValueError("unexpected directory in the original package")
            data = archive.read(name)
            if (package.parent / name).read_bytes() != data:
                raise ValueError("native loose file differs from package member: " + name)
            members[name] = dict(bytes=len(data), sha256=sha(data))
        knr = archive.read("upLoad.knr")
        embedded = zlib.decompress(knr[4:])
        raw = archive.read("AlarmPara.dat")
        strings = archive.read("AlarmMuti.dat")
    if len(embedded) != int.from_bytes(knr[:4], "big"):
        raise ValueError("wrong length in the source wrapper")
    source_map, inputs = inspect_alarm_source(exe, source, scratch)
    saved_map, saved_inputs = inspect_alarm_source(exe, embedded, scratch)
    _, original_inputs = inspect_alarm_source(exe, fixture, scratch)
    edits = frozen["changedFields"]
    if (not edits or any(inputs[key] != val or saved_inputs[key] != val or original_inputs[key] == val
                         for key, val in edits.items())):
        raise ValueError("an identifying controlled edit was absent or already present in the unmodified fixture")
    changes = compare_source_fields((source, source_map), (embedded, saved_map))
    if (changes.keys() != {"config.head.12", "trailer.settings.0", "trailer.settings.1"}
            or changes["config.head.12"]["after"] != frozen["page"]
            or changes["trailer.settings.1"]["after"] != frozen["source"]):
        raise ValueError("unexpected original editor save-time changes")
    parameters, messages = encode_alarm(inputs)
    if (parameters, messages) != encode_alarm(saved_inputs):
        raise ValueError("editor save-time changes affected the expected alarm fields")
    for field, spans in (("alarmParaAssigned", parameters), ("alarmMutiAssigned", messages)):
        if spans != {int(offset): bytes.fromhex(value) for offset, value in frozen[field].items()}:
            raise ValueError("source-derived bytes differ from the preserved prediction: " + field)
    parameter_result = compare_alarm_fields(raw, frozen["alarmParaBytes"], parameters)
    message_result = compare_alarm_fields(strings, frozen["alarmMutiBytes"], messages)
    if parameter_result["changedAssignedBytes"] or message_result["changedAssignedBytes"]:
        raise ValueError("original alarm package differs from a sealed field prediction")
    base_parameters, base_messages = encode_alarm(original_inputs)
    negative = dict(parameters=compare_alarm_fields(raw, len(raw), base_parameters)["changedAssignedBytes"],
                    messages=compare_alarm_fields(strings, len(strings), base_messages)["changedAssignedBytes"])
    if not all(negative.values()):
        raise ValueError("the original output failed to distinguish the controlled source from its historical base")
    slots = []
    for offset, expected in sorted(messages.items()):
        if expected[-1:] != b"\0":
            raise ValueError("expected a terminated short message in this controlled case")
        slots.append(dict(offset=offset, message=expected[:-1].decode("cp936"), hexIncludingNul=expected.hex(),
                          terminator=offset+len(expected)-1, uncheckedSuffixBytes=MESSAGE_BYTES-len(expected)))
    return dict(name=package.name, bytes=package.stat().st_size, packageSHA256=sha(package.read_bytes()),
                predictionSHA256=sha(expected_path.read_bytes()), sourceBytes=len(source), sourceSHA256=sha(source),
                embeddedBytes=len(embedded), embeddedSHA256=sha(embedded), validatedFields=len(source_map["fields"]),
                changedWhenResaved=changes, retainedControlledEdits=edits, historicalBaseChangedAssignedBytes=negative,
                bits=inputs["config.ec.0"], groups=inputs["config.124.0"], languages=inputs["system.164.count"],
                parameters=parameter_result, messages=message_result, messageSlots=slots,
                fullyCheckedParameterTextOffsets=sorted(k for k, v in parameters.items() if len(v) == MESSAGE_BYTES),
                originalMembersEqualToLooseFiles=members)


def main():
    """Run offscreen and write a compact receipt with the historical active cases."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", type=Path, required=True)
    parser.add_argument("--native-exe", type=Path, help="verify the installed original writer's static instructions")
    parser.add_argument("--scratch", type=Path, default=ROOT / "build")
    parser.add_argument("--report", type=Path)
    parser.add_argument("--original-package", type=Path, action="append", default=[])
    parser.add_argument("--controlled-input", type=Path)
    parser.add_argument("--controlled-expected", type=Path)
    parser.add_argument("--controlled-package", type=Path)
    args = parser.parse_args()
    controlled = (args.controlled_input, args.controlled_expected, args.controlled_package)
    if any(controlled) and not all(controlled):
        parser.error("supply the controlled input, sealed prediction and original package together")
    with tempfile.TemporaryDirectory(dir=args.scratch.resolve()) as temp:
        scratch = Path(temp)
        slot_boundaries(scratch)
        result = run(args.exe.resolve(), scratch)
        result["addressAndPageControls"] = field_controls(args.exe.resolve(), scratch)
        result["originalPackages"] = check_live_packages(args.exe.resolve(), scratch, args.original_package)
        if all(controlled):
            result["controlledOriginal"] = check_controlled_package(args.exe.resolve(), scratch, *controlled)
    if args.native_exe:
        result["originalWriter"] = verify_writer(args.native_exe)
    text = json.dumps(result, indent=2, ensure_ascii=False) + "\n"
    if args.report:
        args.report.write_text(text, encoding="utf8")
    print(text if not args.report else json.dumps({k:v for k,v in result.items() if k != "activeSamples"}))


if __name__ == "__main__":
    main()
