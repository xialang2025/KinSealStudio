"""Verify AMZ USB recipe updates, read-back, and table layout in the stock ARM runtime."""
# 20261130-7 add

import argparse
import json
from pathlib import Path
import struct

from unicorn import UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R7

from verify_amz_local_alarm_commit import COMMAND, READBACK, RECEIVED, RECEIVE_COUNT
from verify_native_ascii_default_input import KEYBOARDS, validate
from verify_native_ascii_read_runtime import RECORD_BUFFER, digest
from verify_native_drawing_drafts import ROOT
from verify_native_local_split_input import setup


REFERENCE = ROOT / 'build/recipe-20261130/native-amz/compile'
RECIPE_SIZE = 212104
BOOT_READ_SIZE = 0x37008
RECIPE_BLOCK, RECIPE_META = 0x3C1, 0x8027F8E8
USB_DISPATCH, CHOSEN_BLOCK = 0x8003E894, 0x801582B8
RECIPE_LOAD, RECIPE_SELECT = 0x80070E24, 0x80072620
NAND_WRITE, NAND_READ, NAND_ERASE = 0x8002B818, 0x8002B6A8, 0x8002B64C
MATRIX, RECIPE_NAME, ITEM_NAMES = 0x1008, 0x68, 0x33008
SELECTED_INDEX, SELECTED_VALUES, SELECTED_NAME = 0x80338126, 0x80338128, 0x80339896
MIRRORED_RECIPE_LIST = 0x803398AA
CONTROL_COPY_SIZE = 0x128
SYSTEM_SIZE = 4998
RECIPE_TABLE_DRAW, RECIPE_TABLE_COLUMN_TEST = 0x800784A8, 0x80078764  # 20261201-2 add
RECIPE_TABLE_DRAW_END = 0x80078C10
RECIPE_TABLE_WARNING, RECIPE_TABLE_WIDTH_MESSAGE = 0x800482B4, 0x800789E8
RECIPE_TABLE_GRAPHICS = (
    0x80085D38, 0x8004A4E8, 0x80049180, 0x8004A5CC, 0x8004A528, 0x80070104, 0x80091E38,
    0x8002A248, 0x8002A1D8, 0x8002A320, 0x8002A2AC, 0x8002A2EC, 0x8002A0AC,
)


def name_at(data, offset, width):
    """Read one bounded NUL-terminated recipe name."""
    return data[offset:offset + width].split(b'\0', 1)[0]


def check_parts(parts):
    """Find a native single-recipe U16 project and bound all emulated inputs."""
    recipe = (parts / 'Recipe.dat').read_bytes()
    control = (parts / 'ControlPara.dat').read_bytes()
    system = (parts / 'SysPara.dat').read_bytes()
    sheet = (parts / 'SheetPixel.dat').read_bytes()
    validate(len(recipe) == RECIPE_SIZE and recipe[:4] == b'\x01\0\x01\0' and
             struct.unpack_from('<H', recipe, 8)[0] == 4 and
             name_at(recipe, RECIPE_NAME, 20), 'expected one active four-item U16 recipe')
    validate(len(control) == 640 and control[0] == 30 and
             struct.unpack_from('<4HII', control, 4)[2:] == (620, 300, 0, 0),
             'expected one 620 by 300 firmware-drawn recipe table with no pixel payload')
    validate(len(system) == SYSTEM_SIZE and 3002 <= len(sheet) <= BOOT_READ_SIZE,
             'expected the ordinary system and compressed sheet members')
    return recipe, control, system, sheet


def observe_table(cpu, invoke, stub, expected_items, expected_columns):  # 20261201-2 add
    """Run the stock table layout and observe its width warning or draw completion."""
    columns, warnings, draws = [], [], []

    def observe_layout(machine, routine, _size, _context):
        if routine == RECIPE_TABLE_COLUMN_TEST:
            columns.append(machine.reg_read(UC_ARM_REG_R7))
        elif routine == RECIPE_TABLE_WARNING:
            warnings.append(machine.reg_read(UC_ARM_REG_R0))
            machine.reg_write(UC_ARM_REG_PC, machine.reg_read(UC_ARM_REG_LR))
        else:
            draws.append(routine)

    for address in RECIPE_TABLE_GRAPHICS:
        stub(address)
    for address in (RECIPE_TABLE_COLUMN_TEST, RECIPE_TABLE_WARNING, RECIPE_TABLE_DRAW_END):
        cpu.hook_add(UC_HOOK_CODE, observe_layout, begin=address, end=address)

    item_count = struct.unpack('<H', cpu.mem_read(RECIPE_META + 8, 2))[0]
    validate(item_count == expected_items, f'expected {expected_items} stored items, found {item_count}')
    invoke(RECIPE_TABLE_DRAW, 0, 0)
    validate(len(columns) == 1, f'expected one stock column decision, found {columns}')
    # Read the column count as a signed ARM integer, as the stock conditional branch does.
    signed_columns = struct.unpack('<i', struct.pack('<I', columns[0]))[0]
    width_warning = expected_columns == 0
    if width_warning:
        validate(signed_columns <= 0 and warnings == [RECIPE_TABLE_WIDTH_MESSAGE] and not draws,
                 f'expected stock width warning, found columns={signed_columns}, warnings={warnings}, draws={draws}')
    else:
        validate(columns == [expected_columns] and not warnings and draws == [RECIPE_TABLE_DRAW_END],
                 f'expected the stock table to draw {expected_columns} columns, '
                 f'found {columns}, warnings={warnings}, draws={draws}')
    return dict(storedItemCount=item_count, layoutColumnResult=signed_columns,
                visibleColumnCount=max(0, signed_columns), widthWarning=bool(warnings), completedDraw=bool(draws))


def stock_roundtrip(recipe, control, system, sheet, original, mode, expected_columns=4):  # 20261201-2 change
    """Replay stock USB staging, commit, boot, recipe selection and type-30 loading."""
    keyboard = KEYBOARDS[0]
    firmware = keyboard.firmware
    cpu, invoke, stub = setup(keyboard)
    for buffer in (RECEIVED, READBACK):
        cpu.mem_map(buffer, 0x40000)
    for boundary in (0x8003CE60, 0x8003CEBC, 0x8008DF1C, 0x80071534):
        stub(boundary)

    nand = {RECIPE_BLOCK: original}
    operations = []
    phase = 'start'

    def nand_operation(machine, routine, _size, _context):
        """Supply reads and writes through an in-memory replacement for the NAND chip."""
        block, buffer, length = [machine.reg_read(reg) for reg in (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2)]
        validate(0 <= length <= 0x40000, 'native NAND operation exceeds the bounded fixture')
        if routine == NAND_WRITE:
            nand[block] = bytes(machine.mem_read(buffer, length))
            operation = 'write'
        elif routine == NAND_READ:
            machine.mem_write(buffer, nand.get(block, b'')[:length].ljust(length, b'\xff'))
            operation = 'read'
        else:
            nand.pop(block, None)
            operation = 'erase'
            length = 0
        operations.append((phase, operation, block, length))
        machine.reg_write(UC_ARM_REG_R0, 0)
        machine.reg_write(UC_ARM_REG_PC, machine.reg_read(UC_ARM_REG_LR))

    for address in (NAND_WRITE, NAND_READ, NAND_ERASE):
        cpu.hook_add(UC_HOOK_CODE, nand_operation, begin=address, end=address)

    def command(code, options=b'', payload=b''):
        """Deliver a stock engineering command and its already-received payload."""
        frame = (b'KinSealStudioKiss' + bytes([code]) + options).ljust(32, b'\0')
        cpu.mem_write(COMMAND, frame)
        invoke(USB_DISPATCH)
        if payload:
            cpu.mem_write(RECEIVED, payload)
            cpu.mem_write(RECEIVE_COUNT, struct.pack('<I', len(payload)))

    command(0x34)  # Default options retain existing device data.
    command(0x35)
    phase = 'system'
    command(0x0A, payload=system)
    command(0x35)
    if mode != 'omit':
        phase = 'recipe'
        command(0x19, payload=recipe if mode == 'write' else b'')
        validate(struct.unpack('<I', cpu.mem_read(CHOSEN_BLOCK, 4))[0] == RECIPE_BLOCK,
                 'the native recipe command selected the wrong storage block')
        command(0x35)
        if mode == 'write':
            validate(bytes(cpu.mem_read(READBACK, RECIPE_SIZE)) == recipe,
                     'USB status did not read the exact recipe data back')
    phase = 'sheet'
    command(0x0F, payload=sheet)
    command(0x35)
    phase = 'driver'
    command(0x11, bytes(4))
    command(0x35)
    phase = 'commit'
    command(0x1B)
    expected = recipe if mode == 'write' else original
    validate(nand[RECIPE_BLOCK] == expected, 'project commit changed or lost the expected recipe')

    phase = 'boot'
    invoke(RECIPE_LOAD)
    values, selected_name = (), b''
    if expected:
        values = struct.unpack_from('<4H', expected, MATRIX)
        selected_name = name_at(expected, RECIPE_NAME, 20)
        definition = name_at(expected, 0x0A, 20)
        items = [name_at(expected, ITEM_NAMES + 16 * row, 16) for row in range(4)]
        validate(bytes(cpu.mem_read(RECIPE_META, 4)) == expected[:4] and
                 name_at(bytes(cpu.mem_read(RECIPE_META + 0x0A, 20)), 0, 20) == definition and
                 bytes(cpu.mem_read(RECIPE_META + MATRIX, 8)) == struct.pack('<4H', *values) and
                 [name_at(bytes(cpu.mem_read(RECIPE_META + ITEM_NAMES + 16 * row, 16)), 0, 16)
                  for row in range(4)] == items and
                 name_at(bytes(cpu.mem_read(MIRRORED_RECIPE_LIST, 20)), 0, 20) == selected_name and
                 struct.unpack('<4H', cpu.mem_read(SELECTED_VALUES, 8)) == values,
                 'stock boot did not initialize the expected recipe definition, items and working values')

        cpu.mem_write(SELECTED_INDEX, bytes(2))
        cpu.mem_write(SELECTED_VALUES, b'\xaa' * 8)
        invoke(RECIPE_SELECT)
        validate(struct.unpack('<4H', cpu.mem_read(SELECTED_VALUES, 8)) == values and
                 name_at(bytes(cpu.mem_read(SELECTED_NAME, 20)), 0, 20) == selected_name,
                 'stock selection did not mirror the expected recipe values and name')
    cpu.mem_write(RECORD_BUFFER, control)
    invoke(firmware.loader, 0, 0, RECORD_BUFFER)
    runtime = firmware.object_base
    validate(bytes(cpu.mem_read(runtime, CONTROL_COPY_SIZE)) == control[:CONTROL_COPY_SIZE] and
             bytes(cpu.mem_read(runtime + 0x284, 1)) == b'\x1e',
             'stock control loader did not initialize the type-30 recipe table')
    table = observe_table(cpu, invoke, stub, 4 if expected else 0, expected_columns)
    width = struct.unpack_from('<H', control, 8)[0]

    expected_recipe_operations = [('boot', 'read', RECIPE_BLOCK, BOOT_READ_SIZE)]
    if mode == 'write':
        expected_recipe_operations[:0] = [('recipe', 'write', RECIPE_BLOCK, RECIPE_SIZE),
                                         ('recipe', 'read', RECIPE_BLOCK, RECIPE_SIZE)]
    recipe_operations = [row for row in operations if row[2] == RECIPE_BLOCK]
    validate(recipe_operations == expected_recipe_operations, 'unexpected recipe NAND write/read sequence')
    return dict(mode=mode, recipeBlock=hex(RECIPE_BLOCK), storedRecipeSha256=digest(expected),
                selectedValues=values, selectedName=selected_name.decode('gb18030'),
                recipeNandOperations=recipe_operations, loadedControlBytes=CONTROL_COPY_SIZE,
                recipeTable=dict(table, width=width))


def exercise(parts):
    """Check recipe preservation, USB replacement, and both causes of the stock width warning."""
    recipe, control, system, sheet = check_parts(parts)
    seeded = bytearray(recipe)
    struct.pack_into('<4H', seeded, MATRIX, 2, 7, 310, 999)
    stimulus = bytearray(recipe)
    struct.pack_into('<4H', stimulus, MATRIX, 17, 256, 32768, 65535)
    preserved = bytes(seeded)
    cases = [stock_roundtrip(recipe, control, system, sheet, preserved, mode)
             for mode in ('omit', 'empty', 'write')]
    cases.append(dict(stock_roundtrip(bytes(stimulus), control, system, sheet, preserved, 'write'),
                      mode='write-nonzero-fixture'))
    for mode in ('omit', 'empty', 'write'):
        expected_columns = 4 if mode == 'write' else 0
        cases.append(dict(stock_roundtrip(recipe, control, system, sheet, b'', mode, expected_columns),
                          mode=f'{mode}-erased-recipe-area'))
    narrow = bytearray(control)
    struct.pack_into('<H', narrow, 8, 160)
    cases.append(dict(stock_roundtrip(recipe, bytes(narrow), system, sheet, preserved, 'omit', 0),
                      mode='omit-narrow-control'))
    return dict(parts=str(parts), deviceAccessed=False, firmwareSha256=KEYBOARDS[0].firmware.sha256,
                recipeSha256=digest(recipe),
                controlSha256=digest(control), cases=cases)


def main():
    """Check the actual native AMZ directory and optional Lite-compiled directories."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--native-parts', type=Path, default=REFERENCE)
    parser.add_argument('--parts', type=Path, action='append', default=[], help='extra Lite parts directory')
    parser.add_argument('--receipt', type=Path)
    args = parser.parse_args()
    results = []
    for path in (args.native_parts, *args.parts):
        result = exercise(path.resolve(strict=True))
        results.append(result)
        values = result['cases'][2]['selectedValues']
        print(f'{path}: 0x19 recipe commit and boot read succeeded; input words {values}; '
              'omitted and empty recipe segments preserved previous data; drawing raised the stock width '
              'warning for erased recipe data and a narrow table, and completed with four visible columns '
              'when recipe data was present and the table was wide enough')
    if args.receipt:
        with args.receipt.open('x', encoding='utf-8', newline='\n') as output:
            json.dump(results, output, indent=2)
            output.write('\n')


if __name__ == '__main__':
    main()
