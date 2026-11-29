#include "recipe_csv.h"
#include "native_project_codec.h"
#include <QtEndian>

/******************************************************************************
 * Function Name   : buildNativeLocalAlarmTables
 * Description     : Encode a local, fixed-interval bit registration and its terminated V122 message slots.
 * Input Parameters: the validated project, saved native source, parameter output, message output, diagnostic
 * Return Value    : True after both complete tables have been assembled without external addresses.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool buildNativeLocalAlarmTables(const HmiProject &project, const QByteArray &source,
                                        QByteArray *parameters, QByteArray *messages,
                                        QString *error) //20261129-22 add
{
    constexpr int bitBlock = 38960;
    constexpr int conditionBlock = 8880;
    constexpr int slotSize = 50;
    AlarmRegistrationProperties alarm;
    QList<NativeSourceFieldSpan> spans;
    QByteArray table(bitBlock + conditionBlock, char(0));
    QByteArray labels;
    QByteArray text;
    QString diagnostic;
    QString language;
    u32 address;
    int station = -1;
    int offset;
    int index;
    bool ok;

    if (!error) { error = &diagnostic; }
    if (!parameters || !messages || project.configurationNodes.size() != 1 || project.languages.size() != 1 ||
        source.isEmpty() || !inspectNativeProjectSourceFields(source, &spans, error)) {
        if (error->isEmpty()) { *error = QStringLiteral("设备报警表需要已验证的单语言 V122 报警源。"); }
        return false;
    }
    const HmiConfigurationNode &node = project.configurationNodes.first();
    if (node.kind != QStringLiteral("alarm") || !node.active || !node.implemented ||
        !AlarmRegistrationProperties::fromJson(node.properties, &alarm, error) || alarm.family != 0 ||
        alarm.bitType != 0 || alarm.scanSeconds != 1 || alarm.count < 1 || alarm.count > 511) {
        *error = QStringLiteral("设备报警表仅支持一份 1 秒扫描的本地连续位报警登录。");
        return false;
    }
    address = alarm.readAddress.mid(2).toUInt(&ok, 10);
    if (!ok || alarm.readAddress != QStringLiteral("LB") + QString::number(address) ||
        quint64(address) + quint64(alarm.count) > 4096U) {
        *error = QStringLiteral("位报警的连续范围须在 LB0 至 LB4095 内。");
        return false;
    }
    for (const NativeSourceFieldSpan &field : spans) {
        if (field.path == QStringLiteral("config.d4.3") && field.kind == 'a' && field.end - field.start == 1) {
            station = u8(source.at(field.start));
            break;
        }
    }
    if (station != 0 && station != 100) {
        *error = QStringLiteral("位报警的本地描述符站号超出已核实范围。");
        return false;
    }
    table[0] = 1;
    table[1] = 1;
    qToLittleEndian<quint16>(quint16(alarm.count), table.data() + 4);
    table[9] = 'B';
    table[10] = char(station);
    qToLittleEndian<quint32>(address, table.data() + 16);
    language = project.languages.first();
    labels.reserve(alarm.count * slotSize);
    for (index = 0; index < alarm.count; ++index) {
        const AlarmRegistrationRow &row = alarm.rows.at(index);
        const QString message = row.messages.value(language);
        text.clear();
        if (!row.jumpPageId.isEmpty() || !row.backPageId.isEmpty() || message.contains(QChar(0)) ||
            (!message.isEmpty() && !encodeNativeCp936(message, &text)) || text.size() >= slotSize) {
            *error = QStringLiteral("设备报警行须无跳页动作，且消息须可由 CP936 编码为最多 49 字节。");
            return false;
        }
        offset = 44 + 76 * index;
        table[offset] = char(row.used);
        qToLittleEndian<quint16>(0xffffU, table.data() + offset + 2);
        qToLittleEndian<quint16>(0xffffU, table.data() + offset + 4);
        // The first-language parameter message and the language-table record are both 50-byte slots.
        text.append(slotSize - text.size(), char(0));
        table.replace(offset + 24, slotSize, text);
        labels.append(text);
    }
    *parameters = std::move(table);
    *messages = std::move(labels);
    return true;
}
