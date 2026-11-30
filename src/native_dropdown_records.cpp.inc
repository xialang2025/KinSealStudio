#include "recipe_csv.h" //20261130-2 add

/******************************************************************************
 * Function Name   : buildNativeDropdownRecord
 * Description     : Compile a V122 local word selector and its two inline option slots.
 * Input Parameters: project, destination record, diagnostic
 * Return Value    : True for a complete 640-byte control.
 * Date            : 2026.11.30
 ******************************************************************************/
static bool buildNativeDropdownRecord(const HmiProject &project, QByteArray *record,
                                      QString *error) //20261130-2 add
{
    constexpr u16 width = 200;
    constexpr u16 height = 100;
    constexpr int rows = 2;
    const QRect page(0, 0, 800, 480);
    const HmiObject *object;
    const DropdownProperties *dropdown;
    DropdownProperties expected;
    QByteArray candidate(640, char(0)), label;
    QRect bounds;
    QString diagnostic;
    u32 address, value, floatBits;
    float scalar;
    bool addressOk, valueOk;
    int index;

    if (error == nullptr) {
        error = &diagnostic;
    }
    if (record == nullptr || project.pageCount() != 1 || project.pageWidth != page.width() ||
        project.pageHeight != page.height() || project.objects.size() != 1 || project.languages.size() != 1 ||
        !project.connections.isEmpty() || !project.configurationNodes.isEmpty() || !project.references.isEmpty() ||
        !project.macros.isEmpty() || !project.pictures.isEmpty() || !project.animations.isEmpty()) {
        *error = QStringLiteral("下拉框设备编译需要单页、单语言及单个本地控件。");
        return false;
    }
    object = &project.objects.first();
    dropdown = &object->dropdown;
    bounds = object->geometry;
    expected.entries = dropdown->entries;
    expected.address = dropdown->address;
    address = dropdown->address.mid(2).toUInt(&addressOk);
    if (object->type != QStringLiteral("dropdown") || bounds.size() != QSize(width, height) ||
        !page.contains(bounds) || bounds.x() == 0 || bounds.y() == 0 || !object->subpixelOffset.isNull() ||
        object->hasAppearanceFlip() || !object->address.isEmpty() || !object->text.isEmpty() ||
        !object->extensions.isEmpty() || !addressOk || address > 4095U ||
        dropdown->address != QStringLiteral("LW") + QString::number(address) ||
        dropdown->entries.size() != rows || expected.toJson() != dropdown->toJson()) {
        *error = QStringLiteral("下拉框设备编译支持原厂 200×100 默认向下展开、本地 U16 和两项列表。");
        return false;
    }

    candidate[0] = 39;
    qToLittleEndian<u16>(u16(bounds.x()), candidate.data() + 4);
    qToLittleEndian<u16>(u16(bounds.y()), candidate.data() + 6);
    qToLittleEndian<u16>(width, candidate.data() + 8);
    qToLittleEndian<u16>(height, candidate.data() + 10);
    qToLittleEndian<u32>(u32(width) * height * 2U, candidate.data() + 0x10);
    candidate[0x105] = 'W';
    candidate[0x107] = 1;
    qToLittleEndian<u32>(address, candidate.data() + 0x10c);
    qToLittleEndian<u32>(rows, candidate.data() + 0x128);
    qToLittleEndian<u32>(0x646464, candidate.data() + 0x12c);
    qToLittleEndian<u32>(0xffffff, candidate.data() + 0x130);
    qToLittleEndian<u32>(16, candidate.data() + 0x134);
    qToLittleEndian<u32>(2, candidate.data() + 0x138);

    for (index = 0; index < rows; ++index) {
        const DropdownEntry &entry = dropdown->entries.at(index);
        value = entry.value.toUInt(&valueOk, 10);
        label.clear();
        if (!valueOk || value > 65535U || entry.value != QString::number(value) || entry.label.contains(QChar(0)) ||
            (!entry.label.isEmpty() && !encodeNativeCp936(entry.label, &label)) || label.size() > 15) {
            *error = QStringLiteral("下拉框数据须为 U16 十进制整数，项目文字最多占 15 个 CP936 字节。");
            return false;
        }
        // Every U16 value is exact in the firmware's IEEE-754 binary32 option table.
        scalar = float(value);
        std::memcpy(&floatBits, &scalar, sizeof(floatBits));
        qToLittleEndian<u32>(floatBits, candidate.data() + 0x13c + index * 4);
        if (!label.isEmpty()) {
            candidate.replace(0x17c + index * 16, label.size(), label);
        }
    }
    *record = std::move(candidate);
    return true;
}
