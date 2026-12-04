"""Replay the FX3U machine-code fixtures from the package on an isolated memory bus.

#20261204-0 add. Requires pefile and Unicorn. All inputs are bundled fixtures.
"""
import argparse
import json
from pathlib import Path
import struct

import pefile
from unicorn import Uc, UC_ARCH_ARM, UC_ARCH_X86, UC_HOOK_CODE, UC_MODE_ARM, UC_MODE_32
from unicorn.arm_const import UC_ARM_REG_PC, UC_ARM_REG_SP
from unicorn.x86_const import UC_X86_REG_EAX, UC_X86_REG_EIP, UC_X86_REG_ESP

ROOT = Path(__file__).resolve().parents[1]
ORIGINALS = ROOT / "originals"
STOP_ARM = 0x805E0000
STOP_X86 = 0x37E000
CALLBACK = 0x37F000
U16 = struct.Struct("<H")
U32 = struct.Struct("<I")


# ****************************************************************************
# Function Name   : open_arm
# Description     : Map an original AMZ port image and install its firmware return pointer.
# Input Parameters: port
# Return Value    : Emulator, descriptor address, TX/RX addresses, bulk buffer and dispatch callback.
# Date            : 2026.12.04
# ****************************************************************************
def open_arm(port):
    """Map an original AMZ port image and install its firmware return pointer."""
    base, tx, work, ret_slot = (
        (0x80480000, 0x804A0000, 0x804A3000, 0x80500000),
        (0x80490000, 0x804A4000, 0x804A7000, 0x804F0000),
    )[port - 1]
    cpu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    cpu.mem_map(0x80400000, 0x200000)
    cpu.mem_write(base, (ORIGINALS / f"Mitsubishi_Fx3U_com{port}.bin").read_bytes())
    cpu.mem_write(ret_slot, U32.pack(STOP_ARM))

    # ****************************************************************************
    # Function Name   : dispatch
    # Description     : Run this mapped guest entry with a fresh stack.
    # Input Parameters: None
    # Return Value    : None. Raises an error if the guest does not return.
    # Date            : 2026.12.04
    # ****************************************************************************
    def dispatch():
        cpu.reg_write(UC_ARM_REG_SP, 0x805D0000)
        cpu.emu_start(base, STOP_ARM, count=1200000)
        if cpu.reg_read(UC_ARM_REG_PC) != STOP_ARM:
            raise RuntimeError("ARM driver did not return to its host")

    return cpu, work, tx, tx + 0x1000, 0x804C5C00, dispatch


# ****************************************************************************
# Function Name   : open_pc
# Description     : Pass the seven host buffers through the DLL's actual public callback.
# Input Parameters: pe
# Return Value    : Emulator and mapped host ABI fields with the DllFun dispatcher.
# Date            : 2026.12.04
# ****************************************************************************
def open_pc(pe):
    """Pass the seven host buffers through the DLL's actual public callback."""
    cpu = Uc(UC_ARCH_X86, UC_MODE_32)
    base = pe.OPTIONAL_HEADER.ImageBase
    export = next(s.address for s in pe.DIRECTORY_ENTRY_EXPORT.symbols if s.name == b"DllFun")
    cpu.mem_map(base, 0x60000)
    cpu.mem_write(base, pe.get_memory_mapped_image())
    cpu.mem_map(0x300000, 0x80000)
    buffers = [0x310000 + i * 0x3000 for i in range(7)]
    cpu.mem_write(CALLBACK, b"\xc3")

    # ****************************************************************************
    # Function Name   : provide_buffers
    # Description     : Resolve all guest buffer pointers through the simulated host callback.
    # Input Parameters: machine, address, size, user_data
    # Return Value    : None. Stores the host buffers through the callback slots.
    # Date            : 2026.12.04
    # ****************************************************************************
    def provide_buffers(machine, address, size, user_data):
        stack = machine.reg_read(UC_X86_REG_ESP)
        slots = struct.unpack("<7I", machine.mem_read(stack + 4, 28))
        for slot, buffer in zip(slots, buffers):
            machine.mem_write(slot, U32.pack(buffer))

    cpu.hook_add(UC_HOOK_CODE, provide_buffers, begin=CALLBACK, end=CALLBACK)

    # ****************************************************************************
    # Function Name   : dispatch
    # Description     : Run this mapped guest entry with a fresh stack.
    # Input Parameters: None
    # Return Value    : None. Raises an error if the guest does not return.
    # Date            : 2026.12.04
    # ****************************************************************************
    def dispatch():
        stack = 0x37D000
        cpu.mem_write(stack, struct.pack("<II", STOP_X86, CALLBACK))
        cpu.reg_write(UC_X86_REG_ESP, stack)
        cpu.emu_start(base + export, STOP_X86, count=1200000)
        if cpu.reg_read(UC_X86_REG_EIP) != STOP_X86 or cpu.reg_read(UC_X86_REG_EAX) != 0:
            raise RuntimeError("DllFun did not return successfully")

    return cpu, buffers[1], buffers[0], buffers[2], buffers[3], dispatch


# ****************************************************************************
# Function Name   : snapshot
# Description     : Read descriptor-indexed frames, including the second D-bit operation.
# Input Parameters: machine, work, tx
# Return Value    : Ordered list of frame descriptors.
# Date            : 2026.12.04
# ****************************************************************************
def snapshot(machine, work, tx):
    """Read descriptor-indexed frames, including the second D-bit operation."""
    # ****************************************************************************
    # Function Name   : half
    # Description     : Read one entry from the descriptor table.
    # Input Parameters: offset
    # Return Value    : Little-endian 16-bit descriptor field.
    # Date            : 2026.12.04
    # ****************************************************************************
    def half(offset):
        return U16.unpack(machine.mem_read(work + offset, 2))[0]

    result = []
    count = half(0x204)
    if count > 100:
        raise ValueError("unexpected frame count")
    for i in range(count):
        size = half(0x0E + i * 2)
        offset = half(0xD6 + i * 2)
        # A pending RMW slot can have a descriptor before data has been built.
        data = bytes(machine.mem_read(tx + offset, size))
        result.append({"tx": data.hex().upper(), "rx_size": half(0x206 + i * 2)})
    return result


# ****************************************************************************
# Function Name   : run_case
# Description     : Set up a fresh legacy work item, then optionally inject a valid reply.
# Input Parameters: context, fields
# Return Value    : Original output descriptors and optional validated receive data.
# Date            : 2026.12.04
# ****************************************************************************
def run_case(context, fields):
    """Set up a fresh legacy work item, then optionally inject a valid reply."""
    machine, work, tx, rx, bulk, dispatch = context
    machine.mem_write(work, fields["code"].encode("ascii"))
    machine.mem_write(work + 4, struct.pack("<IH", fields["index"], fields["q"]))
    machine.mem_write(work + 13, bytes([fields["op"]]))
    machine.mem_write(work + 0x470, struct.pack("<d", fields.get("value", 1)))
    payload = bytes.fromhex(fields.get("payload", "34127856" * 32))
    machine.mem_write(work + 0x479, payload)
    if fields["op"] in (5, 6):
        desc = bytearray(9)
        desc[:2] = fields["q"].to_bytes(2, "big")
        desc[3] = ord(fields["code"])
        desc[5:9] = fields["index"].to_bytes(4, "big")
        machine.mem_write(bulk, bytes(desc) + payload)
    dispatch()
    result = {"initial": snapshot(machine, work, tx)}
    if "reply" in fields:
        wire = bytes.fromhex(fields["reply"])
        machine.mem_write(rx, wire)
        machine.mem_write(work + 13, b"\x02")
        machine.mem_write(work + 0x467, b"\x01")
        machine.mem_write(work + 0x464, U16.pack(len(wire)))
        dispatch()
        result["after"] = snapshot(machine, work, tx)
        result["accepted_data"] = machine.mem_read(work + 0x478, 1)[0]
        size = fields.get("decoded_bytes", 0)
        result["decoded"] = bytes(machine.mem_read(rx, size)).hex().upper()
    return result


# ****************************************************************************
# Function Name   : main
# Description     : Compare all recorded driver outputs without opening a real serial port.
# Input Parameters: None
# Return Value    : None. The process fails on the first verification error.
# Date            : 2026.12.04
# ****************************************************************************
def main():
    """Compare all recorded driver outputs without opening a real serial port."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--only", help="run one vector by id")
    args = parser.parse_args()
    cases = json.loads((ROOT / "tests" / "original_vectors.json").read_text(encoding="utf8"))
    checked = 0
    with pefile.PE(str(ORIGINALS / "Mitsubishi_Fx3U.dll")) as pe:
        for item in cases:
            if args.only and item["id"] != args.only:
                continue
            fields = item["input"]
            for profile in ("arm1", "arm2", "pc"):
                context = open_pc(pe) if profile == "pc" else open_arm(int(profile[-1]))
                if run_case(context, fields) != item[profile]:
                    raise SystemExit(f'{item["id"]} {profile}: mismatch')
                checked += 1
            if "pc_equivalent_q" in item:
                adjusted = dict(fields, q=item["pc_equivalent_q"])
                if run_case(open_pc(pe), adjusted) != item["arm1"]:
                    raise SystemExit(f'{item["id"]}: normalized quantity mismatch')
    if not checked:
        raise SystemExit("no matching case")
    print(f"PASS {checked} original driver runs")


if __name__ == "__main__":
    main()
