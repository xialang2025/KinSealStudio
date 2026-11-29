"""Verify original V122 screen-button fields and firmware-decoded state images."""
# 20261129-18 add
import argparse
import json
import os
from pathlib import Path
import struct
from tempfile import TemporaryDirectory
from zipfile import ZipFile

from verify_amz_dual_page_payload import FIRMWARE_SHA, ROOT, digest
from verify_amz_firmware_page_images import firmware_frame
from verify_native_drawing_drafts import run_on_private_desktop


DEFINED = (
    (0x00, 0x03), (0x04, 0x20), (0x21, 0x4C), (0x106, 0x10E), (0x118, 0x11C),
    (0x120, 0x128), (0x1BC, 0x1BE), (0x1C0, 0x280),
)


def compare(firmware, vendor, generated_dir, page, generated_index, identity, sprite_offset):
    """Compare only defined record spans and the complete encoded and decoded frame."""
    record = vendor.read("ControlPara.dat")[page*640:(page+1)*640]
    frame_row = vendor.read("PicLenPara.dat")[2400+page*12:2412+page*12]
    assert len(record) == 640 and len(frame_row) == 12
    encoded = (generated_dir / f"{generated_index}-control.dat").read_bytes()
    directory = (generated_dir / f"{generated_index}-lengths.dat").read_bytes()
    sprite = (generated_dir / f"{generated_index}-sprite.dat").read_bytes()
    assert directory == frame_row and len(encoded) == len(record)
    for start, end in DEFINED:
        assert record[start:end] == encoded[start:end], (identity, page, start, end)
    assert len(sprite) == struct.unpack_from("<I", directory, 4)[0]
    length = struct.unpack_from("<I", directory, 8)[0]
    original = vendor.read("ControlPixel.dat")[sprite_offset:sprite_offset+length]
    assert sprite[:length] == original, (identity, page, "LZO")
    rgb = firmware_frame(firmware, sprite[:length], 40000)
    assert rgb == firmware_frame(firmware, original, 40000)
    return dict(archive=identity, page=page, encodedControlSHA256=digest(encoded),
                definedControlSHA256=digest(b"".join(encoded[start:end] for start, end in DEFINED)),
                spriteDirectory=directory.hex(), compressedSHA256=digest(original), rgb565SHA256=digest(rgb),
                requireLogin=bool(encoded[0x10C]), changeLevel=bool(encoded[0x10D]),
                action=struct.unpack_from("<I", encoded, 0x118)[0],
                targetIndex=struct.unpack_from("<I", encoded, 0x120)[0],
                newLevel=struct.unpack_from("<I", encoded, 0x124)[0])


def main():
    """Run only the standalone preparation code on a private Windows desktop."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--runner", required=True, type=Path)
    parser.add_argument("--style", required=True, type=Path)
    parser.add_argument("--start-0", required=True, type=Path)
    parser.add_argument("--start-1", required=True, type=Path)
    parser.add_argument("--authorization", required=True, type=Path)
    parser.add_argument("--scratch", required=True, type=Path)
    parser.add_argument("--receipt", type=Path)
    args = parser.parse_args()
    firmware = (ROOT / "bin/AMZ070W01.bin").read_bytes()
    assert digest(firmware) == FIRMWARE_SHA
    evidence = []
    with TemporaryDirectory(dir=args.scratch.resolve()) as tmp:
        work = Path(tmp)
        environment = dict(os.environ, QT_QPA_PLATFORM="windows", TEMP=str(work), TMP=str(work), TMPDIR=str(work))
        run = run_on_private_desktop([str(args.runner.resolve()), str(args.style.resolve()), str(work)],
                                     work, environment, 30)
        assert run.returncode == 0, (run.returncode, run.stderr.decode("gbk", "replace"))
        for archive in (args.start_0, args.start_1):
            with ZipFile(archive) as vendor:
                assert vendor.testzip() is None
                for page, offset in ((0, 0), (1, 6528)):
                    row = compare(firmware, vendor, work, page, page, digest(archive.read_bytes()), offset)
                    assert (row["action"], row["targetIndex"]) == (page, 1-page)
                    assert not row["requireLogin"] and not row["changeLevel"]
                    evidence.append(row)
        with ZipFile(args.authorization) as vendor:
            assert vendor.testzip() is None
            row = compare(firmware, vendor, work, 0, 2, digest(args.authorization.read_bytes()), 0)
            assert row["requireLogin"] and row["changeLevel"] and row["newLevel"] == 1
            evidence.append(row)
    if args.receipt:
        args.receipt.write_text(json.dumps(dict(firmwareSHA256=FIRMWARE_SHA, definedFields=DEFINED, cases=evidence),
                                           indent=2) + "\n", encoding="utf-8")
    print("Five original subtype-2 records, LZO frame streams, index rows and ARM-decoded state images passed.")


if __name__ == "__main__":
    main()
