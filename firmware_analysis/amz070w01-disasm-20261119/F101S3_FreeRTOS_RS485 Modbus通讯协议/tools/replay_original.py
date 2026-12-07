
"""Exercise original AMZ COM1 and COM2 code using isolated memory and no peripherals."""
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[1]
BASE = 0x80480000
PORT = 1
MEM = 0x81000000
WORK = MEM
TX = MEM + 0x2000
RX = MEM + 0x3000
STACK = MEM + 0xE000
STOP = MEM + 0xF000

def crc16(data):
    crc = 0xFFFF
    for byte in data:
        crc ^= byte
        for _ in range(8):
            crc = (crc >> 1) ^ (0xA001 if crc & 1 else 0)
    return crc

def frame(body, ascii_mode):
    if ascii_mode:
        payload = body + bytes([(-sum(body)) & 0xFF])
        return b":" + payload.hex().upper().encode("ascii") + b"\r\n"
    return body + struct.pack("<H", crc16(body))

def blob_for(mode):
    return (ROOT / "originals/arm" / f"Modbus_{mode}_com{PORT}.bin").read_bytes()

def emulator(mode):
    from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM
    from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_SP
    cpu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    cpu.mem_map(BASE, 0x10000)
    cpu.mem_map(MEM, 0x10000)
    cpu.mem_write(BASE, blob_for(mode))
    cpu.reg_write(UC_ARM_REG_SP, STACK)
    cpu.reg_write(UC_ARM_REG_LR, STOP)
    return cpu

MASTER = {
    "RTU": (0x30A4, 0x30A8, 0x30B0, 0x2748, 0x12B4, 0x24F4, 0x171C, 0x1F6C),
    "Switch": (0x30A4, 0x30A8, 0x30B0, 0x2748, 0x12B4, 0x24F4, 0x171C, 0x1F6C),
    "Rect": (0x2620, 0x2624, 0x262C, 0x1E9C, 0xF44, 0x1C44, 0x1300, 0x1868),
    "ASCII": (0x2C04, 0x2C08, 0x2C10, 0x2414, 0x1270, 0x2068, 0x16F0, 0),
}

# /******************************************************************************
#  * Function Name   : master
#  * Description     : Execute an original master builder and optionally complete one reply in mapped RAM.
#  * Input Parameters: Driver profile, family, address, count, entry selector, station and optional reply.
#  * Return Value    : Prepared packet plus pending frames, or packet, ready flag and decoded bytes.
#  * Date            : 2026.12.07
#  ******************************************************************************/
# 20261207-0 change
def master(mode, family, address, count, task, station=1, reply=None):
    from unicorn.arm_const import UC_ARM_REG_PC, UC_ARM_REG_LR
    cpu = emulator(mode)
    ctx_ptr, tx_ptr, rx_ptr, *entries = MASTER[mode]
    for ptr, value in ((ctx_ptr, WORK), (tx_ptr, TX), (rx_ptr, RX)):
        cpu.mem_write(BASE + ptr, struct.pack("<I", value))
    area = bytearray(0x600)
    struct.pack_into("<BB2xIH", area, 0, ord(family), station, address, count)
    struct.pack_into("<d", area, 0x470, 1.0)
    struct.pack_into("<4H", area, 0x479, 0x1234, 0x5678, 0xABCD, 0x1357)
    cpu.mem_write(WORK, bytes(area))
    cpu.emu_start(BASE + entries[task], STOP, count=40000)
    assert cpu.reg_read(UC_ARM_REG_PC) == STOP
    length = struct.unpack("<H", cpu.mem_read(WORK + 14, 2))[0]
    tx = bytes(cpu.mem_read(TX, 256))
    if mode == "ASCII":
        end = tx.find(b"\r\n")
        if end >= 0:
            length = end + 2
    packet = tx[:length]
    alternate = bytes()
    #20261207-0 change: Keep complete pending frames, including a zero high CRC byte.
    if family == "e" and task == 3 and mode != "ASCII":
        alternate = tx[length:8 * min(count, 32)]
    elif task == 4 and mode != "ASCII":
        fc = tx[length + 1]
        assert fc in (6, 16), (mode, family, fc)
        pending_length = 8 if fc == 6 else 9 + tx[length + 6]
        alternate = tx[length:length + pending_length]
    if reply is not None:
        if mode == "ASCII":
            parse_entry, app_ptr = 0x6D4, 0x2C14
        elif mode == "Rect":
            parse_entry, app_ptr = 0x638, 0x2630
        else:
            parse_entry, app_ptr = 0x6B8, 0x30B4
        cpu.mem_write(BASE + app_ptr, struct.pack("<I", MEM+0x4000))
        cpu.mem_write(RX, reply)
        cpu.mem_write(WORK+0x467, bytes([1]))
        cpu.reg_write(UC_ARM_REG_LR, STOP)
        cpu.emu_start(BASE+parse_entry, STOP, count=40000)
        assert cpu.reg_read(UC_ARM_REG_PC) == STOP
        return packet, cpu.mem_read(WORK+0x478,1)[0], bytes(cpu.mem_read(RX,2 * count))
    return packet, alternate

def slave(mode, request, initial_words, station=1):
    from unicorn.arm_const import UC_ARM_REG_PC
    cpu = emulator(mode)
    cpu.mem_map(0x804A0000, 0x30000)
    cpu.mem_write(0x804A0000, bytes([1, 0, 1, 0, 0, 1, 0, 0]))
    cpu.mem_write(0x804C5010, (0x804A0000).to_bytes(4, "little"))
    cpu.mem_write(0x804C5020, (0x804A2000).to_bytes(4, "little"))
    cpu.mem_write(0x804C5030, (0x804A5000).to_bytes(4, "little"))
    for address, value in initial_words:
        cpu.mem_write(address, struct.pack("<H", value))
    ascii_mode = mode == "ASCII_Slaver"
    if ascii_mode:
        entry, ctx_ptr, tx_ptr, rx_ptr, tmp_ptr = 0x1518, 0x15B4, 0x15B0, 0x15B8, 0x15BC
    else:
        entry, ctx_ptr, tx_ptr, rx_ptr, tmp_ptr = 0x1124, 0x11F0, 0x11EC, 0x11F4, 0x11F8
    for ptr, value in ((ctx_ptr, WORK), (tx_ptr, TX), (rx_ptr, RX), (tmp_ptr, MEM+0x4000)):
        cpu.mem_write(BASE + ptr, struct.pack("<I", value))
    cpu.mem_write(RX, request)
    cpu.mem_write(WORK+(13 if ascii_mode else 1), bytes([station]))
    cpu.mem_write(WORK+0x464, struct.pack("<H", len(request)))
    cpu.emu_start(BASE+entry, STOP, count=80000)
    assert cpu.reg_read(UC_ARM_REG_PC) == STOP
    raw = bytes(cpu.mem_read(TX, 256))
    ready = cpu.mem_read(WORK+0x478, 1)[0]
    response = b""
    if ready and ascii_mode and b"\r\n" in raw:
        response = raw.split(b"\r\n", 1)[0] + b"\r\n"
    elif ready and not ascii_mode:
        if raw[1] & 0x80:
            response = raw[:5]
        elif raw[1] in (1, 2, 3, 4):
            response = raw[:raw[2]+5]
        else:
            response = raw[:8]
    memory = [struct.unpack("<H", cpu.mem_read(address, 2))[0] for address,_ in initial_words]
    return ready, response, memory, list(cpu.mem_read(0x804A0000, 8))

def valid(packet, ascii_mode):
    if ascii_mode:
        assert packet[:1] == b":" and packet[-2:] == b"\r\n", packet
        assert sum(bytes.fromhex(packet[1:-2].decode("ascii"))) % 256 == 0, packet
    else:
        assert len(packet) >= 4 and crc16(packet) == 0, packet

# /******************************************************************************
#  * Function Name   : capture_one_port
#  * Description     : Replay the six original COM drivers and collect comparable observed frame and memory data.
#  * Input Parameters: None
#  * Return Value    : Original observations for the selected COM port.
#  * Date            : 2026.12.07
#  ******************************************************************************/
# 20261207-0 change
def capture_one_port():
    rows = []
    for mode in MASTER:
        for name, family, addr, count, task in (
            ("read_coils", "M", 101, 1, 0),
            ("read_inputs", "X", 101, 2, 0),
            ("read_holding", "D", 101, 1, 1),
            ("read_input_register", "R", 101, 2, 1),
            ("read_holding_bit", "K", 101*16+5, 1, 1),
            ("read_input_bit", "H", 101*16+5, 1, 1),
            ("write_coil", "M", 101, 1, 2),
            ("write_holding_word", "D", 101, 1, 3),
            ("write_holding_words", "D", 101, 2, 3),
            ("write_6x_words", "e", 101, 2, 3),
            ("write_6x_four_words", "e", 101, 4, 3),
            ("write_holding_dw", "c", 101, 2, 3),
            ("write_6x_register_bit", "V", 101*16+5, 1, 4),
            ("write_10x_register_bit", "L", 101*16+5, 1, 4),
            ("write_10x_word", "f", 101, 1, 3),
            ("write_holding_bit", "K", 101*16+5, 1, 4),
        ):
            if mode in ("ASCII", "Rect") and family in "efVL" or mode == "ASCII" and task == 4:
                continue
            packet, alternate = master(mode, family, addr, count, task)
            if packet:
                if not (mode == "ASCII" and name in ("read_holding_bit", "read_input_bit")):
                    valid(packet, mode == "ASCII")
            rows.append(dict(mode=mode, case=name, family=family, address=addr, count=count,
                             entry=hex(MASTER[mode][3+task]), request=packet.hex(" "),
                             pending_bytes=alternate.hex(" ")))
        if mode == "Rect":
            packet, _ = master(mode, "M", 100, 1, 0)
            valid(packet, False)
            rows.append(dict(mode=mode, case="read_coils_work_100", family="M",
                             address=100, count=1, entry=hex(MASTER[mode][3]),
                             request=packet.hex(" "), pending_bytes=""))
        #20261207-0 add: Use four distinct bytes to expose per-family word order.
        for family, fc in (("D", 3), ("R", 4), ("c", 3), ("t", 4)):
            payload = bytes.fromhex("12 34 AB CD")
            response = frame(bytes([1, fc, len(payload)]) + payload, mode == "ASCII")
            request, ready, shared = master(mode, family, 101, 2, 1, reply=response)
            expected = payload[2:] + payload[:2] if family in "ct" else payload
            assert ready == 1 and shared == expected, (mode, family, shared)
            rows.append(dict(mode=mode, case="two_word_reply_" + family, family=family,
                             address=101, count=2, request=request.hex(" "), response=response.hex(" "),
                             ready=ready, shared_rx_data_bytes=shared.hex(" ")))
        for value in (42, 0x1234):
            response = frame(bytes((1, 3, 2, value >> 8, value & 0xFF)), mode == "ASCII")
            request, ready, data = master(mode, "D", 101, 1, 1, reply=response)
            assert ready == 1 and data == value.to_bytes(2, "big"), (mode, value, ready, data)
            rows.append(dict(mode=mode,case=f"master_read_word_roundtrip_{value}",request=request.hex(" "),
                             response=response.hex(" "),ready=ready,shared_rx_data_bytes=data.hex(" ")))
    for mode in ("RTU_Slaver", "ASCII_Slaver"):
        for case, body in (
            ("read_coils","010100000008"), ("read_inputs","010200000008"),
            ("read_holding","010300010002"), ("read_input","010400010002"),
            ("write_coil","01050001ff00"), ("write_holding","010600012468"),
            ("write_coils","010f0000000801a6"), ("write_words","01100001000204abcd0102"),
            ("unsupported","010700000001"),
            ("broadcast_write","000600014321"), ("wrong_station","020600016543"),
            ("bad_check","010600012143"),
        ):
            ascii_mode=mode.startswith("ASCII")
            req=frame(bytes.fromhex(body),ascii_mode)
            if case=="bad_check":
                req=req[:-4]+b"00"+req[-2:] if ascii_mode else req[:-1]+bytes([req[-1]^1])
            initial=[(0x804A0000,1),(0x804A2002,0x1234),(0x804A2004,0xABCD),
                     (0x804A5002,0x5678),(0x804A5004,0xEF01)]
            ready, response, memory, coils=slave(mode,req,initial)
            if response:
                valid(response,ascii_mode)
            rows.append(dict(mode=mode,case=case,request=req.hex(" "),ready=ready,
                             response=response.hex(" "),local_words=memory,lb0_to_7=coils))
    return [dict(port=PORT, **row) for row in rows]

def capture():
    global BASE, PORT
    rows = []
    for PORT in (1, 2):
        BASE = 0x80480000 + (PORT - 1) * 0x10000
        rows.extend(capture_one_port())
    return rows

if __name__ == "__main__":
    if "--child" in sys.argv:
        sys.path.insert(0, sys.argv[2])
        print(json.dumps(capture(), indent=2))
    else:
        with tempfile.TemporaryDirectory() as directory:
            wheel=next((ROOT/"tools").glob("unicorn*.whl"))
            with zipfile.ZipFile(wheel) as archive:
                archive.extractall(directory)
            data=subprocess.check_output([sys.executable,__file__,"--child",directory],text=True)
        target=ROOT/"tests/original-arm-observations.json"
        if "--capture" in sys.argv:
            target.write_text(data,encoding="utf8")
        else:
            assert json.loads(data) == json.loads(target.read_text(encoding="utf8"))
            print(f"{len(json.loads(data))} original ARM driver observations match")
