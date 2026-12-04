"""Verify a complete FX3U handoff package or a host-built implementation.

#20261204-0 add. Uses Python 3.9+ standard library only.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
RECORD = re.compile(r"^([0-9A-Fa-f]{6,8})\s+[0-9A-Fa-f]{8}\s+\S+\s+([0-9a-fA-F]+)(?:\s|$)")
IMAGES = {
    "disasm/Mitsubishi_Fx3U_com1.asm": "Mitsubishi_Fx3U_com1.bin",
    "disasm/Mitsubishi_Fx3U_com2.asm": "Mitsubishi_Fx3U_com2.bin",
    "disasm/Mitsubishi_Fx3U.dll.asm": "Mitsubishi_Fx3U.dll",
    "main_firmware/full_disassembly.asm": "AMZ070W01.bin",
}


# ****************************************************************************
# Function Name   : require
# Description     : Report validation failures even if Python optimization is enabled.
# Input Parameters: condition, message
# Return Value    : None. Raises ValueError on a failing condition.
# Date            : 2026.12.04
# ****************************************************************************
def require(condition, message):
    """Report validation failures even if Python optimization is enabled."""
    if not condition:
        raise ValueError(message)


# ****************************************************************************
# Function Name   : read_json
# Description     : Load a UTF-8 file relative to this package.
# Input Parameters: relative
# Return Value    : Decoded JSON data.
# Date            : 2026.12.04
# ****************************************************************************
def read_json(relative):
    """Load a UTF-8 file relative to this package."""
    return json.loads((ROOT / relative).read_text(encoding="utf8"))


# ****************************************************************************
# Function Name   : verify_archive
# Description     : Verify file identities and independently reconstruct every full listing.
# Input Parameters: None
# Return Value    : Number of verified files.
# Date            : 2026.12.04
# ****************************************************************************
def verify_archive():
    """Verify file identities and independently reconstruct every full listing."""
    manifest = read_json("manifest.json")
    for entry in manifest["files"]:
        path = ROOT / entry["path"]
        require(path.is_file(), f"missing file: {path}")
        content = path.read_bytes()
        require(len(content) == entry["bytes"], f"size mismatch: {path}")
        require(hashlib.sha256(content).hexdigest() == entry["sha256"], f"hash mismatch: {path}")
    for listing, image in IMAGES.items():
        original = (ROOT / "originals" / image).read_bytes()
        position = 0
        with (ROOT / listing).open(encoding="utf-8-sig") as stream:
            for line in stream:
                match = RECORD.match(line)
                if match is None:
                    continue
                offset = int(match[1], 16)
                require(offset == position, f"{listing}: offset {offset:#x}, expected {position:#x}")
                chunk = bytes.fromhex(match[2])
                require(chunk == original[offset:offset + len(chunk)], f"{listing}: byte mismatch at {offset:#x}")
                position += len(chunk)
        require(position == len(original), f"{listing}: incomplete coverage")
    return len(manifest["files"])


# ****************************************************************************
# Function Name   : check_tx
# Description     : Independently check request grammar, payload count and ASCII checksum.
# Input Parameters: wire, case_id
# Return Value    : Expected full response size in serial characters.
# Date            : 2026.12.04
# ****************************************************************************
def check_tx(wire, case_id):
    """Independently check request grammar, payload count and ASCII checksum."""
    data = bytes.fromhex(wire)
    require(len(data) >= 10 and data[0] == 2 and data[-3] == 3, f"{case_id}: envelope")
    bcc = f"{sum(data[1:-2]) & 255:02X}".encode("ascii")
    require(data[-2:] == bcc, f"{case_id}: BCC")
    body = data[1:-3]
    require(re.fullmatch(b"[0-9A-F]+", body) is not None, f"{case_id}: ASCII")
    if body[:2] in (b"E7", b"E8"):
        require(len(body) == 6, f"{case_id}: bit command")
        return 1
    command = body[:3]
    require(command in (b"E00", b"E06", b"E10", b"E16") and len(body) >= 9, f"{case_id}: command")
    size = int(body[7:9], 16)
    require(size > 0, f"{case_id}: zero-length read/write")
    if command in (b"E00", b"E06"):
        require(len(body) == 9, f"{case_id}: read body")
        return 4 + 2 * size
    require(len(body) == 9 + size * 2, f"{case_id}: payload count")
    return 1


# ****************************************************************************
# Function Name   : check_vectors
# Description     : Check golden frames independently of either guest instruction set.
# Input Parameters: legacy, functional
# Return Value    : None. Raises ValueError if any frame or event order is inconsistent.
# Date            : 2026.12.04
# ****************************************************************************
def check_vectors(legacy, functional):
    """Check golden frames independently of either guest instruction set."""
    for row in legacy:
        require(row["arm1"] == row["arm2"], f'{row["id"]}: ARM ports disagree')
        for profile in ("arm1", "arm2", "pc"):
            for stage in ("initial", "after"):
                for desc in row[profile].get(stage, []):
                    require(check_tx(desc["tx"], row["id"]) == desc["rx_size"], f'{row["id"]}: response size')
    for row in functional:
        result = row["expected"]
        sequence = result["tx_at"]
        require(len(sequence) == len(result["tx"]), f'{row["id"]}: TX event count')
        require(sequence == sorted(sequence) and all(0 <= i <= len(row["input"]["events"]) for i in sequence),
                f'{row["id"]}: TX event order')
        for wire in result["tx"]:
            check_tx(wire, row["id"])
    require(len({row["id"] for row in functional}) == len(functional), "duplicate functional test id")


# ****************************************************************************
# Function Name   : compare
# Description     : Send only inputs using JSON Lines and require one distinct result per case.
# Input Parameters: command, cases, timeout
# Return Value    : None. Raises ValueError on adapter failure or a mismatched observation.
# Date            : 2026.12.04
# ****************************************************************************
def compare(command, cases, timeout):
    """Send only inputs using JSON Lines and require one distinct result per case."""
    requests = [{"id": row["id"], **row["input"]} for row in cases]
    content = "".join(json.dumps(row, ensure_ascii=False) + "\n" for row in requests)
    process = subprocess.run(command, input=content, encoding="utf8", capture_output=True, timeout=timeout)
    require(process.returncode == 0, f"adapter exit {process.returncode}: {process.stderr[-1200:]}")
    results = {}
    for line in process.stdout.splitlines():
        data = json.loads(line)
        key = data.pop("id")
        require(key not in results, f"duplicate result {key}")
        results[key] = data
    require(set(results) == {row["id"] for row in cases}, "missing or unexpected result ids")
    for row in cases:
        actual = results[row["id"]]
        expected = row["expected"]
        # Strict JSON equality distinguishes true/false from PLC integer values.
        if json.dumps(actual, sort_keys=True) != json.dumps(expected, sort_keys=True):
            raise ValueError(f'{row["id"]}: expected {expected}, observed {actual}')


# ****************************************************************************
# Function Name   : main
# Description     : Default to archive checks and run a candidate only when explicitly passed.
# Input Parameters: None
# Return Value    : None. The process fails on the first verification error.
# Date            : 2026.12.04
# ****************************************************************************
def main():
    """Default to archive checks and run a candidate only when explicitly passed."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--only", help="select a functional vector for the candidate")
    parser.add_argument("--timeout", type=int, default=60, help="seconds for a candidate test run")
    parser.add_argument("--candidate", nargs=argparse.REMAINDER, help="command and arguments for a JSONL adapter")
    args = parser.parse_args()
    count = verify_archive()
    legacy = read_json("tests/original_vectors.json")
    functional = read_json("tests/functional_vectors.json")
    check_vectors(legacy, functional)
    print(f"PASS archive={count}, reversible listings={len(IMAGES)}, legacy={len(legacy)}, functional={len(functional)}")
    if args.candidate is not None:
        require(bool(args.candidate), "provide the candidate executable after --candidate")
        cases = [row for row in functional if not args.only or row["id"] == args.only]
        require(bool(cases), "no matching case")
        compare(args.candidate, cases, args.timeout)
        print(f"PASS candidate={len(cases)}")
    elif args.only:
        raise ValueError("--only requires --candidate")


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError, KeyError, TypeError, subprocess.TimeoutExpired) as error:
        print(f"FAIL: {error}", file=sys.stderr)
        sys.exit(1)
