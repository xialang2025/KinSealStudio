
"""Check source identity, the archived bundle, and Modbus expected frames."""
from pathlib import Path
from hashlib import sha256
import gzip
import json
import re
import struct
import sys
import xml.etree.ElementTree as ET
from urllib.parse import unquote

ROOT = Path(__file__).resolve().parents[1]

def read_json(name):
    return json.loads((ROOT / name).read_text(encoding="utf8"))

def check_files(records):
    for row in records:
        path = ROOT / row["file"]
        assert path.is_file(), path
        with path.open("rb") as stream:
            digest = sha256()
            for block in iter(lambda: stream.read(1024 * 1024), b""):
                digest.update(block)
        assert path.stat().st_size == row["bytes"] and digest.hexdigest() == row["sha256"], path

def decode(wire_hex, ascii_mode):
    packet = bytes.fromhex(wire_hex)
    if ascii_mode:
        assert packet.startswith(b":") and packet.endswith(b"\r\n")
        binary = bytes.fromhex(packet[1:-2].decode("ascii"))
        assert len(binary) >= 3
        return binary[:-1], sum(binary) % 256 == 0
    assert len(packet) >= 4
    # Independent reference using signed-condition-free 4-bit reduction.
    table = (0, 0xCC01, 0xD801, 0x1400, 0xF001, 0x3C00, 0x2800, 0xE401,
             0xA001, 0x6C00, 0x7800, 0xB401, 0x5000, 0x9C01, 0x8801, 0x4400)
    crc = 65535
    for byte in packet:
        crc ^= byte
        crc = (crc >> 4) ^ table[crc & 15]
        crc = (crc >> 4) ^ table[crc & 15]
    return packet[:-2], crc == 0


# /******************************************************************************
#  * Function Name   : check_sequences
#  * Description     : Follow one memory image across all frames of a multi-step application operation.
#  * Input Parameters: Target vector records.
#  * Return Value    : None
#  * Date            : 2026.12.07
#  ******************************************************************************/
# 20261207-0 add
def check_sequences(rows):
    """Keep a single peer memory image through every step of each compound operation."""
    for sequence in read_json("tests/acceptance-vectors.json")["sequences"]:
        name = sequence["id"]
        steps = sorted((r for r in rows if r.get("scenario") == name), key=lambda r:r["step"])
        is_rect = name == "Rect-coil-switch"
        assert [r["step"] for r in steps] == list(range(1, 3 if is_rect else 5)), name
        memory = expand_memory({"coils[99:108]": [1,0,0,0,0,0,0,0,0]} if is_rect else
                               {"holding[100:106]": [17,0,0,0,0,51]})
        for i, row in enumerate(steps):
            req, _ = decode(row["request_hex"], False)
            resp, _ = decode(row["response_hex"], False)
            assert int.from_bytes(req[2:4], "big") == (100 if is_rect else 101 + i), name
            check_case_memory(row, req, resp, memory)
        if is_rect:
            assert [memory["coils", i] for i in range(99,108)] == [1,1,0,0,0,0,0,0,0]
        else:
            assert [memory["holding", i] for i in range(100,106)] == [17,4660,22136,43981,4951,51]


# /******************************************************************************
#  * Function Name   : check_profiles
#  * Description     : Check mode names, capability roles and family limits against the six installed XML files.
#  * Input Parameters: Archived profile dictionary.
#  * Return Value    : None
#  * Date            : 2026.12.07
#  ******************************************************************************/
# 20261207-0 add
def check_profiles(profiles):
    """Read each original XML directly and verify the published family/range pairs."""
    root = ROOT / "originals/config"
    assert {p.stem for p in root.glob("*.ini")} == set(profiles)
    for name, profile in profiles.items():
        plc = ET.parse(root / (name + ".ini")).getroot().find("PLC")
        assert plc is not None and plc.attrib["name"] == name
        original = {elem.tag:elem.text for elem in plc}
        assert original == profile["original_ini"], name
        families = original["ALL_ADDR_REG"].split(",")
        limits = original["ADDR_RANGE"].split(",")
        expected_tail = ["0~65535"] if name in ("Modbus_RTU", "Modbus_Switch") else []
        assert len(limits) >= len(families) and limits[len(families):] == expected_tail
        assert expected_tail == profile["original_unassigned_ranges"]
        assert dict(zip(families, limits)) == profile["engineering_address_ranges"]
        assert profile["role"] == ("slave" if name.endswith("_Slaver") else "master")
        assert profile["transport"] == ("ascii" if "ASCII" in name else "rtu")
        assert set(profile["pcb_coms"]) == {1,2}


# /******************************************************************************
#  * Function Name   : check_original_sequences
#  * Description     : Decode independently the prepared 6x writes, Rect addresses and paired word results.
#  * Input Parameters: Original observations indexed by mode and case.
#  * Return Value    : None
#  * Date            : 2026.12.07
#  ******************************************************************************/
# 20261207-0 add
def check_original_sequences(one):
    """Independently decode original prepared frames before comparing the target policy."""
    for mode in ("RTU","Switch"):
        row = one[mode,"write_6x_four_words"]
        frames = bytes.fromhex(row["request"]) + bytes.fromhex(row["pending_bytes"])
        assert len(frames) == 32
        for i, (addr, value) in enumerate(zip((101,102,104,107),(0x1234,0x5678,0xabcd,0x1357))):
            body, valid = decode(frames[i*8:i*8+8].hex(), False)
            assert valid and body == struct.pack(">BBHH", 1, 6, addr, value)
        for case, fc in (("write_6x_register_bit",6),("write_10x_register_bit",16)):
            body, valid = decode(one[mode,case]["pending_bytes"], False)
            assert valid and body[:4] == bytes([1,fc,0,101])
    for mode in ("RTU","Switch","Rect","ASCII"):
        for family in ("D","R","c","t"):
            row = one[mode,"two_word_reply_" + family]
            body, valid = decode(row["response"], mode == "ASCII")
            assert valid and body[3:] == bytes.fromhex("12 34 ab cd")
            assert row["shared_rx_data_bytes"] == ("ab cd 12 34" if family in ("c","t") else "12 34 ab cd")
    for case, addr in (("read_coils",101),("write_coil",100),("read_coils_work_100",100)):
        body, valid = decode(one["Rect",case]["request"], False)
        assert valid and int.from_bytes(body[2:4], "big") == addr


# /******************************************************************************
#  * Function Name   : check_vectors
#  * Description     : Compare target request fields, memory effects and the paired ARM observations.
#  * Input Parameters: None
#  * Return Value    : Target and original case counts.
#  * Date            : 2026.12.07
#  ******************************************************************************/
# 20261207-0 change
def check_vectors():
    profiles = read_json("evidence/profiles.json")
    check_profiles(profiles)
    product = read_json("tests/acceptance-vectors.json")["cases"]
    original = read_json("tests/original-arm-observations.json")
    assert len({x["id"] for x in product}) == len(product)
    assert set(x["profile"] for x in product) == set(profiles)
    for row in product:
        ascii_mode = row["profile"].startswith("Modbus_ASCII")
        request, valid_request = decode(row["request_hex"], ascii_mode)
        assert valid_request != row.get("intentional_check_error", False), row["id"]
        body = b""
        if row["response_hex"]:
            body, valid_reply = decode(row["response_hex"], ascii_mode)
            assert body[0] == request[0] and valid_reply, row["id"]
            expected_fc=request[1] | (0x80 if row["result"].startswith("exception") else 0)
            assert body[1] == expected_fc, row["id"]
            if row["result"] == "ok" and body[1] in (5, 6, 15, 16):
                assert body == request[:6], row["id"]
            if row["result"] == "ok" and body[1] in (1, 2, 3, 4):
                qty = int.from_bytes(request[4:6], "big")
                assert body[2] == len(body)-3 == ((qty+7)//8 if body[1] <= 2 else qty*2), row["id"]
        check_case_memory(row, request, body)
    check_sequences(product)
    one = {(x["mode"], x["case"]): {k:v for k,v in x.items() if k!="port"} for x in original if x["port"]==1}
    two = {(x["mode"], x["case"]): {k:v for k,v in x.items() if k!="port"} for x in original if x["port"]==2}
    assert one == two and len(original) == 2*len(one)
    check_original_sequences(one)
    for row in product:
        suffix = row["id"].rsplit("-",1)[-1]
        if row["screen_role"] != "master" or suffix not in ("word","coil"):
            continue
        key={"read-word":"read_holding","read-coil":"read_coils","write-word":"write_holding_word"}.get(row["id"].split("-",1)[1])
        if key:
            mode=row["profile"].removeprefix("Modbus_")
            if row["id"] == "Rect-read-coil":
                key = "read_coils_work_100"
            assert one[mode,key]["request"] == row["request_hex"], row["id"]
    return len(product),len(original)


# /******************************************************************************
#  * Function Name   : check_arm_listing
#  * Description     : Match the linear ARM words and omitted zero trailer against one serial driver.
#  * Input Parameters: Archived binary path.
#  * Return Value    : None
#  * Date            : 2026.12.07
#  ******************************************************************************/
# 20261207-0 add
def check_arm_listing(driver):
    """Reconstruct the raw ARM image with the load base assigned to this COM."""
    listing = ROOT / "disasm/arm" / driver.with_suffix(".asm").name
    lines = listing.read_text(encoding="utf8").splitlines()
    base = 0x80480000 if driver.stem.endswith("com1") else 0x80490000
    assert f"load VA 0x{base:08X}".lower() in lines[0].lower()
    raw = driver.read_bytes()
    reconstructed = bytearray()
    for line in lines:
        word = re.match(r"^([0-9a-f]+):\s+([0-9a-f]{8})\s", line)
        if word:
            assert int(word[1], 16) == base + len(reconstructed), driver
            reconstructed.extend(struct.pack("<I", int(word[2], 16)))
    # GNU objdump elides the all-zero trailer in these 12 images.
    assert lines[-1].strip() == "..." and len(raw) - len(reconstructed) == 12
    assert bytes(reconstructed) + bytes(12) == raw, driver


# /******************************************************************************
#  * Function Name   : check_pe_listing
#  * Description     : Validate file offsets, execution addresses and bytes of each PE executable section.
#  * Input Parameters: Archived Windows binary path.
#  * Return Value    : None
#  * Date            : 2026.12.07
#  ******************************************************************************/
# 20261207-0 add
def check_pe_listing(source):
    """Compare each disassembled row to the raw PE section and its image VA."""
    raw = source.read_bytes()
    pe = struct.unpack_from("<I", raw, 0x3c)[0]
    assert raw[pe:pe+4] == b"PE\0\0"
    count = struct.unpack_from("<H", raw, pe + 6)[0]
    image_base = struct.unpack_from("<I", raw, pe + 52)[0]
    section_table = pe + 24 + struct.unpack_from("<H", raw, pe + 20)[0]
    sections = []
    for index in range(count):
        offset = section_table + 40 * index
        va, size, file_offset = struct.unpack_from("<III", raw, offset + 12)
        if struct.unpack_from("<I", raw, offset + 36)[0] & 0x20000000:
            sections.append((file_offset, size, image_base + va))
    suffix = ".asm.gz" if source.suffix == ".exe" else ".asm"
    listing = ROOT / "disasm/windows" / (source.stem + suffix)
    opener = gzip.open if suffix.endswith(".gz") else open
    sections_seen = 0
    used = size = 0
    with opener(listing, "rt", encoding="utf8") as stream:
        assert source.name in stream.readline()
        for line in stream:
            if line.startswith("# SECTION"):
                assert used == size, source
                file_offset, size, va = sections[sections_seen]
                sections_seen += 1
                used = 0
            elif not line.startswith("#") and line.strip():
                file_hex, va_hex, data_hex, _ = line.split("\t", 3)
                data = bytes.fromhex(data_hex)
                assert data and used + len(data) <= size
                assert int(file_hex, 16) == file_offset + used and int(va_hex, 16) == va + used, listing
                assert raw[file_offset + used:file_offset + used + len(data)] == data, listing
                used += len(data)
    assert sections_seen == len(sections) and used == size

# /******************************************************************************
#  * Function Name   : check_drivers
#  * Description     : Compare paired COM operands and all ARM and PE listings to their original bytes.
#  * Input Parameters: None
#  * Return Value    : None
#  * Date            : 2026.12.07
#  ******************************************************************************/
# 20261207-0 change
def check_drivers():
    source = ROOT / "originals/arm"
    for one in sorted(source.glob("*_com1.bin")):
        two = one.with_name(one.name.replace("com1", "com2"))
        first, second = one.read_bytes(), two.read_bytes()
        assert len(first) == len(second)
        for offset in range(0,len(first),4):
            a = struct.unpack_from("<I",first,offset)[0]
            b = struct.unpack_from("<I",second,offset)[0]
            assert (a==b or offset==8 and (a,b)==(0xE3A02605,0xE3A0284F)
                    or 0x80480000<=a<0x80490000 and b-a==0x10000
                    or a in (0x804A0000,0x804A1000,0x804A3000) and b-a==0x4000), (one,offset)
        for driver in (one,two):
            check_arm_listing(driver)
    assert len(list(source.glob("*.bin")))==12
    sources = list((ROOT / "originals/windows").iterdir())
    assert len(sources) == 7
    for source in sources:
        check_pe_listing(source)


# /******************************************************************************
#  * Function Name   : check_fixture
#  * Description     : Validate the proposed configuration section independently of the board implementation.
#  * Input Parameters: Section bytes and external variable count.
#  * Return Value    : True if the section fields and relations fit the fixture contract.
#  * Date            : 2026.12.07
#  ******************************************************************************/
# 20261207-0 add
def check_fixture(data, var_count):
    """Read a proposed MBC1 sub-section without using the product loader."""
    if len(data) < 12:
        return False
    magic, total, ports, links, families = struct.unpack_from("<4sIBBH", data)
    if (magic != b"MBC1" or len(data) != total or families != var_count
            or ports > 2 or total != 12 + 10 * ports + 14 * links + families):
        return False
    port_bits = {}
    pos = 12
    for _ in range(ports):
        number, bits, parity, stop, baud, flags, reserved = struct.unpack_from("<BBBBIBB", data, pos)
        pos += 10
        if (number not in (1, 2) or number in port_bits or bits not in (7, 8)
                or parity > 2 or stop not in (1, 2) or not baud or flags & ~1 or reserved):
            return False
        port_bits[number] = bits
    seen_ids, stations, port_roles = set(), set(), {}
    for _ in range(links):
        link, port, profile, station, _, reserved, timeout, _, read, write = struct.unpack_from("<BBBBBBHHHH", data, pos)
        pos += 14
        if (not link or link in seen_ids or port not in port_bits or profile not in range(1, 7)
                or not 1 <= station <= 247 or reserved or not timeout or not read or not write):
            return False
        ascii_mode, slave = profile in (3, 4), profile in (2, 4)
        role = (ascii_mode, slave)
        if ((not ascii_mode and port_bits[port] != 8) or (port, station) in stations
                or port in port_roles and (port_roles[port] != role or slave)):
            return False
        seen_ids.add(link)
        stations.add((port, station))
        port_roles[port] = role
    return True


# /******************************************************************************
#  * Function Name   : expand_memory
#  * Description     : Expand sparse register cells and LSB-first coil fixtures for independent readback.
#  * Input Parameters: Memory slices keyed by bank and address.
#  * Return Value    : Mapping from bank and address to cell value.
#  * Date            : 2026.12.07
#  ******************************************************************************/
# 20261207-0 add
def expand_memory(fields):
    """Decode the vector's half-open memory slices to independent unit addresses."""
    cells = {}
    for key, values in fields.items():
        match = re.fullmatch(r"(\w+)\[(\d+)(?::(\d+))?\]", key)
        assert match, key
        bank, start, stop = match.groups()
        start = int(start)
        count = int(stop) - start if stop else 1
        if isinstance(values, str):
            assert bank in ("LB", "coils", "discreteInputs")
            packed = bytes.fromhex(values)
            assert len(packed) == (count + 7) // 8
            values = [(packed[i // 8] >> (i % 8)) & 1 for i in range(count)]
        elif isinstance(values, int):
            values = [values]
        assert len(values) == count
        cells.update({(bank, start + i): val for i, val in enumerate(values)})
    return cells


# /******************************************************************************
#  * Function Name   : check_case_memory
#  * Description     : Apply one valid operation to the fixture and check the expected data or exception.
#  * Input Parameters: Vector, decoded request and reply, optional shared memory.
#  * Return Value    : The resulting memory table.
#  * Date            : 2026.12.07
#  ******************************************************************************/
# 20261207-0 add
def check_case_memory(row, req, response, memory=None):
    """Apply valid operations to an independent memory table and compare response data."""
    case = row["id"]
    station, fc = req[:2]
    fields = row["request_fields"]
    assert station == fields["station"] and fc == int(fields["fc"], 16), case
    if memory is None:
        memory = expand_memory(row["initial_memory"])
    result = row["result"]
    if response and result.startswith("exception"):
        assert response == bytes([station, fc | 128, int(result.split("_")[1], 16)]), case
    if result == "write_unknown" and response:
        assert response != req[:6], case
    normal = result in ("ok", "broadcast_applied") or case.endswith("write-timeout")
    if fc in (1, 2, 3, 4, 5, 6, 15, 16):
        addr, arg = struct.unpack_from(">HH", req, 2)
        assert fields["wire_address"] == addr, case
        assert fields["wire_value" if fc in (5, 6) else "wire_quantity"] == arg, case
        assert len(req) == (7 + req[6] if fc in (15, 16) else 6), case
        if fc in (15, 16):
            assert req[6] == ((arg + 7) // 8 if fc == 15 else 2 * arg), case
        if fc == 5:
            assert arg in (0, 0xff00), case
        slave = row["screen_role"] == "slave"
        bits = "LB" if slave else "coils"
        holding = "LW" if slave else "holding"
        if normal and fc in (1,2,3,4):
            bank = {1:bits, 2:("LB" if slave else "discreteInputs"), 3:holding,
                    4:(("LW" if "ASCII" in row["profile"] else "RWI") if slave else "input")}[fc]
            values = [memory[bank, addr+i] for i in range(arg)]
            if fc <= 2:
                data = sum(value << i for i, value in enumerate(values)).to_bytes((arg+7)//8, "little")
            else:
                data = struct.pack(">"+"H"*arg, *values)
            assert response == bytes([station, fc, len(data)]) + data, case
            if "expected_display" in row:
                assert values[0] == row["expected_display"], case
            if "expected_display_bits" in row:
                assert values[:fields["logical_quantity"]] == row["expected_display_bits"], case
            if "expected_u32" in row:
                orders = ("ABCD", "BADC", "CDAB", "DCBA")
                expected_order = orders[orders.index(row.get("base_order", "ABCD")) ^ 2]
                assert row["word_order"] == expected_order, case
                ordered = bytes(data["ABCD".index(letter)] for letter in expected_order)
                assert int.from_bytes(ordered, "big") == row["expected_u32"], case
        elif normal and fc in (5,6,15,16):
            if fc == 5:
                memory[bits, addr] = int(arg != 0)
            elif fc == 6:
                memory[holding, addr] = arg
            elif fc == 15:
                for i in range(arg):
                    memory[bits, addr+i] = (req[7+i//8] >> (i%8)) & 1
            else:
                for i, val in enumerate(struct.unpack_from(">"+"H"*arg, req, 7)):
                    memory[holding, addr+i] = val
                if "input_u32" in row:
                    assert row["word_order"] == "CDAB"
                    assert memory[holding,addr] | memory[holding,addr+1] << 16 == row["input_u32"], case
    for key, expected in expand_memory(row["expected_memory"]).items():
        assert memory[key] == expected, (case, key)
    return memory

# /******************************************************************************
#  * Function Name   : check_shmi
#  * Description     : Decode both positive and negative section fixtures and the normalized address slots.
#  * Input Parameters: None
#  * Return Value    : None
#  * Date            : 2026.12.07
#  ******************************************************************************/
# 20261207-0 change
def check_shmi():
    row = read_json("tests/shmi-mbc1-vector.json")
    data = bytes.fromhex(row["section_hex"])
    magic, length, ports, links, family_count = struct.unpack_from("<4sIBBH",data)
    assert magic == b"MBC1" and length == len(data) == row["total_bytes"]
    assert length == 12+10*ports+14*links+family_count
    assert check_fixture(data, family_count) and len(row["ports"]) == ports and len(row["links"]) == links
    for fixture in row["section_fixtures"]:
        assert check_fixture(bytes.fromhex(fixture["hex"]), fixture["var_count"]) == fixture["accept"], fixture["id"]
    cursor = 12
    for expected in row["ports"]:
        number, bits, parity, stop, baud, flags, reserved = struct.unpack_from("<BBBBIBB",data,cursor)
        cursor += 10
        parity_name = "NEO"[parity]
        assert number == expected["port"] and f"{baud} {bits}{parity_name}{stop}" == expected["format"]
        assert flags == 1 and reserved == 0
    for expected in row["links"]:
        record = struct.unpack_from("<BBBBBBHHHH",data,cursor)
        cursor += 14
        assert record[:4] == tuple(expected[key] for key in ("id","port","profile_id","station"))
        assert record[4:] == (3,0,1000,20,32,32)
    assert data[cursor:] == bytes.fromhex(row["family_codes_hex"])
    variables = list(struct.iter_unpack("<BBBBH",bytes.fromhex(row["legacy_variable_records_hex"])))
    assert len(variables) == family_count
    for key, index in (("expected_word_read",0),("expected_bit_read",2)):
        expected = row[key]
        assert variables[index][0] == expected["connection"]
        assert variables[index][4] == expected["slot_register"] == expected["wire_start"] == expected["engineering_index"] - 1

# /******************************************************************************
#  * Function Name   : check_links
#  * Description     : Verify local documentation links while allowing the historical workspace references.
#  * Input Parameters: None
#  * Return Value    : None
#  * Date            : 2026.12.07
#  ******************************************************************************/
# 20261207-0 change
def check_links():
    docs = ROOT.rglob("*.md")
    for doc in docs:
        for link in re.findall(r"\]\(([^)\n]+)\)",doc.read_text(encoding="utf-8-sig")):
            if link.startswith(("http:", "https:", "#")):
                continue
            dest = (doc.parent / unquote(link.split("#",1)[0])).resolve()
            # Archived background articles also link to the vendor and adjacent workspace.
            if not dest.is_relative_to(ROOT) and doc.relative_to(ROOT).parts[0] in ("evidence", "main_firmware"):
                continue
            assert dest.is_relative_to(ROOT) and dest.exists(), (doc, link)

if __name__ == "__main__":
    originals=read_json("evidence/originals.json")
    manifest=read_json("evidence/package-manifest.json")
    if not __debug__:
        raise SystemExit("Run without -O so every check is active.")
    declared = {row["file"] for row in manifest}
    actual = {p.relative_to(ROOT).as_posix() for p in ROOT.rglob("*") if p.is_file() and "__pycache__" not in p.parts}
    assert len(declared) == len(manifest) and actual == declared | {"evidence/package-manifest.json"}, actual ^ declared
    if "--sources" in sys.argv:
        for row in originals:
            path = Path(row["source"])
            assert sha256(path.read_bytes()).hexdigest() == row["source_sha256"], path
            if "archive_transform" not in row:
                assert row["source_sha256"] == row["sha256"], path
    check_files(manifest)
    check_files(originals)
    check_drivers()
    check_shmi()
    check_links()
    targets, observations=check_vectors()
    print(f"{len(manifest)} package files, {len(originals)} imported files, "
          f"12 ARM and 7 PE byte-matched listings, {targets} target vectors, {observations} original observations and SHMI vector verified")
