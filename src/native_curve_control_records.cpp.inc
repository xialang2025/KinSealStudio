//20261201-1 add: Shared V122 live trend and X-Y curve records for compilation and package validation.

/******************************************************************************
 * Function Name   : readNativeCurveLocalIndex
 * Description     : Resolve a canonical local address and enforce the full sampled register span.
 * Input Parameters: address, local prefix, largest permitted starting index, index destination
 * Return Value    : True for the verified local address form.
 * Date            : 2026.12.01
 ******************************************************************************/
static bool readNativeCurveLocalIndex(const QString &address, const QString &prefix,
                                      u32 maximumIndex, u32 *index)
{
    bool ok;
    const u32 value = address.mid(2).toUInt(&ok, 10);

    if (!ok || value > maximumIndex || address != prefix + QString::number(value)) {
        return false;
    }
    *index = value;
    return true;
}

/******************************************************************************
 * Function Name   : buildNativeCurveControlRecords
 * Description     : Encode the local sample schedule, active control fields and single curve routing record.
 * Input Parameters: source project, X-Y layout selector, control and curve file destinations, diagnostic
 * Return Value    : True when both complete files have been generated from the source model.
 * Date            : 2026.12.01
 ******************************************************************************/
static bool buildNativeCurveControlRecords(const HmiProject &project, bool xy, QByteArray *control,
                                           QByteArray *curves, QString *error) //20261201-1 add
{
    constexpr u16 width = 241;
    constexpr u16 height = 161;
    constexpr u32 lastLocalRegister = 4095;
    const QRect screen(0, 0, 800, 480);
    const QString lb = QStringLiteral("LB");
    const QString lw = QStringLiteral("LW");
    const QString type = xy ? QStringLiteral("xycurve") : QStringLiteral("trend");
    const char nativeType = xy ? 40 : 113;
    const HmiObject *object;
    const TrendProperties *trend;
    const XyCurveProperties *curve;
    const TrendChannel *channel;
    const TrendAxis *xAxis, *yAxis;
    QByteArray record(640, char(0)), index(501, char(0));
    QString diagnostic;
    TrendAxis expectedAxis;
    QRect bounds;
    QColor color;
    char *bytes, *row;
    u32 trigger, read, clear;
    int sampleTime, samplePoints, dataType, channelCount;
    int triggerOffset, clearOffset, channelOffset;

    if (error == nullptr) {
        error = &diagnostic;
    }
    if (control == nullptr || curves == nullptr || control == curves ||
        project.pageCount() != 1 || project.pageWidth != screen.width() || project.pageHeight != screen.height() ||
        project.objects.size() != 1 || project.languages.size() != 1 || !project.connections.isEmpty() ||
        !project.configurationNodes.isEmpty() || !project.references.isEmpty() || !project.macros.isEmpty() ||
        !project.pictures.isEmpty() || !project.animations.isEmpty()) {
        *error = QStringLiteral("趋势设备编译需要 800×480 单页、单语言和单个本地曲线控件。");
        return false;
    }

    object = &project.objects.first();
    trend = &object->trend;
    curve = &object->xyCurve;
    channel = xy ? &curve->channels[0] : &trend->channels[0];
    xAxis = xy ? &curve->xAxis : &trend->xAxis;
    yAxis = xy ? &curve->yAxis : &trend->yAxis;
    sampleTime = xy ? curve->sampleTime : trend->sampleTime;
    samplePoints = xy ? curve->samplePoints : trend->samplePoints;
    dataType = xy ? curve->dataType : trend->dataType;
    channelCount = xy ? curve->channelCount : trend->channelCount;

    bounds = QRect(object->geometry.topLeft(), QSize(width, height));
    if (object->type != type || object->geometry.size() != QSize(width - 1, height - 1) ||
        !screen.contains(bounds) || !object->subpixelOffset.isNull() || object->hasAppearanceFlip() ||
        !object->address.isEmpty() || !object->text.isEmpty() || !object->extensions.isEmpty()) {
        *error = QStringLiteral("趋势设备编译支持位于屏幕内的原厂 240×160 整像素布局。");
        return false;
    }
    if (xy ? !curve->validate(error) : !trend->validate(error)) {
        return false;
    }
    expectedAxis.gridColor = QStringLiteral("#008000");
    color = QColor(channel->color);
    if (dataType != 0 || channelCount != 1 || !color.isValid() || color.alpha() != 255 ||
        xAxis->toJson() != expectedAxis.toJson() || yAxis->toJson() != expectedAxis.toJson() ||
        (xy && (curve->visibility.visibilityEnabled || curve->xTotalDigits != 4 || curve->xFractionalDigits != 0 ||
                curve->totalDigits != 4 || curve->fractionalDigits != 0 ||
                curve->xMinimum != QStringLiteral("0") || curve->xMaximum != QStringLiteral("1000") ||
                curve->yMinimum != QStringLiteral("0") || curve->yMaximum != QStringLiteral("1000"))) ||
        (!xy && (trend->visibility.visibilityEnabled || trend->rightToLeft || sampleTime != 1 || samplePoints != 60 ||
                 trend->totalDigits != 4 || trend->fractionalDigits != 0 ||
                 trend->yMinimum != QStringLiteral("0") || trend->yMaximum != QStringLiteral("1000"))) ||
        !readNativeCurveLocalIndex(xy ? curve->triggerAddress : trend->triggerAddress, lb, lastLocalRegister, &trigger) ||
        !readNativeCurveLocalIndex(xy ? curve->readAddress : trend->readAddress, lw, lastLocalRegister - u32(xy), &read) ||
        !readNativeCurveLocalIndex(xy ? curve->clearAddress : trend->clearAddress, lb, lastLocalRegister, &clear)) {
        *error = QStringLiteral("趋势设备编译需要单 I16 通道、默认坐标轴、本地 LB 触发与清除，以及连续 LW 读区。");
        return false;
    }

    bytes = record.data();
    bytes[0] = nativeType;
    qToLittleEndian<u16>(u16(bounds.x()), bytes + 4);
    qToLittleEndian<u16>(u16(bounds.y()), bytes + 6);
    qToLittleEndian<u16>(width, bytes + 8);
    qToLittleEndian<u16>(height, bytes + 10);
    qToLittleEndian<u32>(u32(width) * height * 2U, bytes + 0x10);

    // The inner plotting bounds are absolute and rounded independently of the outer frame.
    qToLittleEndian<u32>(u32(bounds.x() + 36), bytes + 0x100);
    qToLittleEndian<u32>(u32(bounds.y() + 13), bytes + 0x104);
    qToLittleEndian<u32>(186U, bytes + 0x108);
    qToLittleEndian<u32>(122U, bytes + 0x10c);
    qToLittleEndian<u32>(u32(sampleTime), bytes + 0x110);
    qToLittleEndian<u32>(u32(samplePoints), bytes + 0x114);
    qToLittleEndian<u32>(u32(channelCount), bytes + 0x118);
    if (xy) {
        qToLittleEndian<u16>(u16(curve->xFractionalDigits), bytes + 0x11c);
        qToLittleEndian<u16>(u16(curve->fractionalDigits), bytes + 0x11e);
        writeNativeHistoryTrendLimit(bytes + 0x120, curve->xMinimum.toDouble());
        writeNativeHistoryTrendLimit(bytes + 0x128, curve->xMaximum.toDouble());
        writeNativeHistoryTrendLimit(bytes + 0x130, curve->yMinimum.toDouble());
        writeNativeHistoryTrendLimit(bytes + 0x138, curve->yMaximum.toDouble());
    } else {
        bytes[0x11c] = 1; // Advance from the left in the verified trend layout.
        qToLittleEndian<u16>(u16(trend->fractionalDigits), bytes + 0x120);
        writeNativeHistoryTrendLimit(bytes + 0x124, trend->yMinimum.toDouble());
        writeNativeHistoryTrendLimit(bytes + 0x12c, trend->yMaximum.toDouble());
    }

    // The firmware binds bit readers to these two slots and writes runtime values into separate fields.
    triggerOffset = xy ? 0x148 : 0x13c;
    clearOffset = xy ? 0x16c : 0x160;
    bytes[triggerOffset + 1] = 'B';
    bytes[clearOffset + 1] = 'B';
    qToLittleEndian<u32>(trigger, bytes + triggerOffset + 8);
    qToLittleEndian<u32>(clear, bytes + clearOffset + 8);
    if (!xy) {
        bytes[clearOffset + 3] = 1;
        qToLittleEndian<u32>(32U, bytes + clearOffset + 4);
    }

    // The live renderer uses a COLORREF, one-byte pen style and two double limits per channel.
    channelOffset = xy ? 0x190 : 0x184;
    qToLittleEndian<u32>(u32(color.red() | (color.green() << 8) | (color.blue() << 16)), bytes + channelOffset);
    bytes[channelOffset + 4] = char(channel->lineStyle + 1);
    writeNativeHistoryTrendLimit(bytes + channelOffset + 8, channel->maximum.toDouble());
    writeNativeHistoryTrendLimit(bytes + channelOffset + 16, channel->minimum.toDouble());

    // One 52-byte record links the first ordinary page and control to the local I16 sampler.
    index[0] = 1;
    row = index.data() + 1;
    row[1] = char(dataType);
    row[2] = char(channelCount);
    row[6] = nativeType;
    qToLittleEndian<u32>(u32(sampleTime), row + 8);
    row[0x11] = 'W';
    qToLittleEndian<u32>(read, row + 0x18);

    *control = std::move(record);
    *curves = std::move(index);
    return true;
}

/******************************************************************************
 * Function Name   : buildNativeTrendControlRecords
 * Description     : Generate two active device records for a local single-channel live trend.
 * Input Parameters: project, control and curve file destinations, diagnostic
 * Return Value    : True for the verified type-113 native layout.
 * Date            : 2026.12.01
 ******************************************************************************/
static bool buildNativeTrendControlRecords(const HmiProject &project, QByteArray *control,
                                           QByteArray *curves, QString *error)
{
    return buildNativeCurveControlRecords(project, false, control, curves, error);
}

/******************************************************************************
 * Function Name   : buildNativeXyCurveControlRecords
 * Description     : Generate two active device records for a local single-channel paired-coordinate curve.
 * Input Parameters: project, control and curve file destinations, diagnostic
 * Return Value    : True for the verified type-40 native layout.
 * Date            : 2026.12.01
 ******************************************************************************/
static bool buildNativeXyCurveControlRecords(const HmiProject &project, QByteArray *control,
                                             QByteArray *curves, QString *error)
{
    return buildNativeCurveControlRecords(project, true, control, curves, error);
}
