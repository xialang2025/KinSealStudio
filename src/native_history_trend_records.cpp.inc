//20261130-6 add: Single-collector V122 history trend device layout.

/******************************************************************************
 * Function Name   : writeNativeHistoryTrendLimit
 * Description     : Store an IEEE-754 chart limit in the native little-endian layout.
 * Input Parameters: destination and finite limit
 * Return Value    : None.
 * Date            : 2026.11.30
 ******************************************************************************/
static void writeNativeHistoryTrendLimit(char *destination, double value)
{
    quint64 bits;

    std::memcpy(&bits, &value, sizeof(bits));
    qToLittleEndian<quint64>(bits, destination);
}

/******************************************************************************
 * Function Name   : buildNativeHistoryTrendRecords
 * Description     : Encode the verified local collector, history trend control and curve index table.
 * Input Parameters: source project, output collector, control and curve bytes, diagnostic
 * Return Value    : True after proving the compiled records match the local source model.
 * Date            : 2026.11.30
 ******************************************************************************/
static bool buildNativeHistoryTrendRecords(const HmiProject &project, QByteArray *collect,
                                           QByteArray *control, QByteArray *curves,
                                           QString *error) //20261130-6 add
{
    const QRect screen(1, 1, 799, 479);
    const QSize frameSize(241, 161);
    DataCollectionProperties collection;
    QByteArray group, record(640, char(0)), index(501, char(0));
    QString diagnostic;
    QRect bounds;
    QColor curveColor, axisColor;
    char *bytes;

    if (error == nullptr) {
        error = &diagnostic;
    }
    if (project.objects.size() != 1) {
        *error = QStringLiteral("历史趋势设备编译需要单个历史趋势控件。");
        return false;
    }
    const HmiObject &object = project.objects.first();
    const HistoryTrendProperties &trend = object.historyTrend;
    const HistoryTrendCurve &curve = trend.curves[0];
    if (!buildNativeLocalHistoryCollector(project, trend.collectionId, &collection, &group, error)) {
        return false;
    }
    bounds = QRect(object.geometry.topLeft(), frameSize);
    curveColor = QColor(curve.color);
    axisColor = QColor(trend.xAxis.axisColor);
    if (object.type != QStringLiteral("historytrend") || object.geometry.size() != QSize(240, 160) ||
        !screen.contains(bounds) || !object.subpixelOffset.isNull() || object.hasAppearanceFlip() ||
        !object.address.isEmpty() || !object.text.isEmpty() || !object.extensions.isEmpty() ||
        trend.curveCount != 1 || trend.currentCurve != 0 || trend.timeFormat != 0 || trend.totalDigits != 4 ||
        trend.fractionalDigits != 0 || trend.visibility.visibilityEnabled ||
        curve.sourceItemId != collection.items.first().id || !trend.validate(error) ||
        !trend.validateCollection(collection, error) || curveColor.alpha() != 255 || axisColor.alpha() != 255) {
        *error = QStringLiteral("历史趋势设备编译支持默认时标、整像素单曲线和一个本地 U16 数据项。");
        return false;
    }

    bytes = record.data();
    bytes[0] = 47;
    bytes[3] = 1;
    qToLittleEndian<u16>(u16(bounds.x()), bytes + 4);
    qToLittleEndian<u16>(u16(bounds.y()), bytes + 6);
    qToLittleEndian<u16>(u16(bounds.width()), bytes + 8);
    qToLittleEndian<u16>(u16(bounds.height()), bytes + 10);
    qToLittleEndian<u32>(u32(bounds.width() * bounds.height() * 2), bytes + 0x10);
    bytes[0x100] = char(trend.xAxis.marks);
    qToLittleEndian<u16>(u16(trend.hours), bytes + 0x102);
    qToLittleEndian<u16>(u16(trend.minutes), bytes + 0x104);
    qToLittleEndian<u16>(u16(trend.seconds), bytes + 0x106);
    qToLittleEndian<u16>(u16(trend.xAxis.fontSize), bytes + 0x108);
    qToLittleEndian<u16>(u16(trend.timeFormat), bytes + 0x10a);
    qToLittleEndian<u16>(u16(trend.xAxis.major), bytes + 0x10c);
    qToLittleEndian<u32>(u32(axisColor.red() | (axisColor.green() << 8) | (axisColor.blue() << 16)), bytes + 0x110);
    // The native writer rounds the inner plot's origin and extent independently.
    qToLittleEndian<u32>(u32(bounds.x() + 36), bytes + 0x114);
    qToLittleEndian<u32>(u32(bounds.y() + 13), bytes + 0x118);
    qToLittleEndian<u32>(186U, bytes + 0x11c);
    qToLittleEndian<u32>(122U, bytes + 0x120);
    qToLittleEndian<u32>(u32(trend.curveCount), bytes + 0x124);
    qToLittleEndian<u16>(u16(trend.fractionalDigits), bytes + 0x128);
    writeNativeHistoryTrendLimit(bytes + 0x12c, trend.yMinimum.toDouble());
    writeNativeHistoryTrendLimit(bytes + 0x134, trend.yMaximum.toDouble());
    qToLittleEndian<u32>(u32(curveColor.red() | (curveColor.green() << 8) | (curveColor.blue() << 16)), bytes + 0x13c);
    qToLittleEndian<u32>(u32(curve.lineStyle + 1), bytes + 0x140);
    // The sole channel binds to the collector's first data item, so its sampled column index is zero.
    writeNativeHistoryTrendLimit(bytes + 0x148, curve.maximum.toDouble());
    writeNativeHistoryTrendLimit(bytes + 0x150, curve.minimum.toDouble());

    index[0] = 1;
    index[3] = char(trend.curveCount);
    index[7] = 47;
    index[8] = 1;
    *collect = std::move(group);
    *control = std::move(record);
    *curves = std::move(index);
    return true;
}
