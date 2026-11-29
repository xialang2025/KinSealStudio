#include "native_alarm_table_frame.cpp.inc"

/******************************************************************************
 * Function Name   : buildNativeAlarmTableControl
 * Description     : Encode the two verified table variants from their shared scene layout.
 * Input Parameters: validated object, language, padded frame geometry, output record, diagnostic
 * Return Value    : True when the complete default table record was generated.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool buildNativeAlarmTableControl(const HmiObject &object, const QString &language,
                                         const QRect &bounds, QByteArray *record,
                                         QString *error) //20261129-25 add
{
    const AlarmDisplayProperties &table = object.alarmDisplay;
    const AlarmDisplayCaptions captions = table.captionsFor(language);
    const QString titles[] = {captions.time, captions.date, captions.message};
    const bool current = object.type == QStringLiteral("alarmdisplay");
    const int headerHeight = bounds.height() / (table.rows + 1);
    const int firstColumnSlot = current ? 0x15c : 0x158;
    const double sourceColumnWidth = object.geometry.width() * (1.0 / 3.0);
    QByteArray data(640, char(0));
    QByteArray caption;
    double fraction;
    quint64 fractionBits;
    int index;

    data[0] = current ? 18 : 20;
    qToLittleEndian<u16>(u16(bounds.x()), data.data() + 4);
    qToLittleEndian<u16>(u16(bounds.y()), data.data() + 6);
    qToLittleEndian<u16>(u16(bounds.width()), data.data() + 8);
    qToLittleEndian<u16>(u16(bounds.height()), data.data() + 10);
    qToLittleEndian<u32>(u32(bounds.width() * bounds.height() * 2), data.data() + 16);
    // The runtime rows begin below the fixed-height title and include the original padded width.
    qToLittleEndian<u32>(u32(bounds.x()), data.data() + 0x100);
    qToLittleEndian<u32>(u32(bounds.y() + headerHeight), data.data() + 0x104);
    qToLittleEndian<u32>(u32(bounds.width()), data.data() + 0x108);
    qToLittleEndian<u32>(u32(bounds.height() - headerHeight), data.data() + 0x10c);
    data[0x110] = char(table.showTime);
    data[0x111] = char(table.showDate);
    qToLittleEndian<u32>(u32(table.fontSize), data.data() + 0x118);
    qToLittleEndian<u32>(u32(table.rows), data.data() + 0x120);
    qToLittleEndian<u32>(0x00ffffU, data.data() + 0x124); // Default yellow title background in native RGB24.
    for (index = 0; index < 3; ++index) {
        if (!encodeNativeCp936(titles[index], &caption) || caption.size() >= 10) {
            *error = QStringLiteral("报警表头不能编码为设备的 10 字节 CP936 槽。");
            return false;
        }
        data.replace(0x138 + 10 * index, caption.size(), caption);
    }
    for (index = 0; index < 2; ++index) {
        // Compute the scene coordinate first so the division preserves the native double rounding.
        fraction = ((object.geometry.x() + (index + 1) * sourceColumnWidth) - bounds.x()) / bounds.width();
        std::memcpy(&fractionBits, &fraction, sizeof(fractionBits));
        qToLittleEndian<quint64>(fractionBits, data.data() + firstColumnSlot + 8 * index);
    }
    *record = std::move(data);
    return true;
}
