//20261129-31 add: Shared record generation for the verified local constant-sample data group.

/******************************************************************************
 * Function Name   : buildNativeDataGroupRecord
 * Description     : Encode the V122 single-channel I16 control and its local operands.
 * Input Parameters: source project, ControlPara.dat destination, diagnostic
 * Return Value    : True after constructing one bounded 640-byte control record.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool buildNativeDataGroupRecord(const HmiProject &project, QByteArray *record,
                                       QString *error) //20261129-31 add
{
    constexpr int width = 241;
    constexpr int height = 161;
    constexpr u32 pointCount = 100;
    constexpr u32 lastLocalRegister = 4095;
    constexpr double upperLimit = 1000.0;
    const HmiObject *object;
    const DataGroupProperties *group;
    DataGroupProperties expected;
    const QRect screen(0, 0, 800, 480);
    QRect bounds;
    QColor curve;
    QByteArray candidate(640, char(0));
    QString diagnostic;
    quint64 upperLimitBits;
    u32 trigger, read, color;
    bool triggerOk, readOk;

    if (error == nullptr) {
        error = &diagnostic;
    }
    if (record == nullptr || project.pageCount() != 1 || project.pageWidth != screen.width() ||
        project.pageHeight != screen.height() || project.objects.size() != 1 || project.languages.size() != 1 ||
        !project.connections.isEmpty() || !project.configurationNodes.isEmpty() || !project.references.isEmpty() ||
        !project.macros.isEmpty() || !project.pictures.isEmpty() || !project.animations.isEmpty()) {
        *error = QStringLiteral("数据群组设备编译需要 800×480 单页、单语言和单个本地控件。");
        return false;
    }

    object = &project.objects.first();
    group = &object->dataGroup;
    // Native rectangle dimensions include the border's final row and column.
    bounds = QRect(object->geometry.topLeft(), QSize(width, height));
    if (object->type != QStringLiteral("datagroup") || object->geometry.size() != QSize(width - 1, height - 1) ||
        !screen.contains(bounds) || !object->subpixelOffset.isNull() || object->hasAppearanceFlip() ||
        !object->address.isEmpty() || !object->text.isEmpty() || !object->extensions.isEmpty()) {
        *error = QStringLiteral("数据群组设备编译支持位于屏幕内的原厂 240×160 整像素版式。");
        return false;
    }

    expected.backgroundColor = QStringLiteral("#f0f0f0");
    expected.xAxis.gridColor = QStringLiteral("#008000");
    expected.yAxis.gridColor = QStringLiteral("#008000");
    expected.triggerAddress = group->triggerAddress;
    expected.readAddress = group->readAddress;
    expected.channelColor = group->channelColor;
    expected.lineStyle = group->lineStyle;
    trigger = group->triggerAddress.mid(2).toUInt(&triggerOk);
    read = group->readAddress.mid(2).toUInt(&readOk);
    curve = QColor(group->channelColor);
    // Check the full read span. The firmware reads 100 successive I16 values after a trigger edge.
    if (!triggerOk || !readOk || trigger > lastLocalRegister || read > lastLocalRegister + 1 - pointCount ||
        group->triggerAddress != QStringLiteral("LB") + QString::number(trigger) ||
        group->readAddress != QStringLiteral("LW") + QString::number(read) ||
        !curve.isValid() || curve.alpha() != 255 || group->lineStyle < 0 || group->lineStyle > 4 ||
        expected.toJson() != group->toJson()) {
        *error = QStringLiteral("数据群组设备编译支持本地 LB 触发、I16 连续读取、常量 100 点和原厂默认 0 至 1000 刻度。");
        return false;
    }

    candidate[0] = 14;
    qToLittleEndian<u16>(u16(bounds.x()), candidate.data() + 4);
    qToLittleEndian<u16>(u16(bounds.y()), candidate.data() + 6);
    qToLittleEndian<u16>(width, candidate.data() + 8);
    qToLittleEndian<u16>(height, candidate.data() + 10);
    qToLittleEndian<u32>(width * height * 2, candidate.data() + 0x10);
    // The firmware positions the live polyline in the inset plot, in absolute page coordinates.
    qToLittleEndian<u32>(u32(bounds.x() + 36), candidate.data() + 0x100);
    qToLittleEndian<u32>(u32(bounds.y() + 13), candidate.data() + 0x104);
    qToLittleEndian<u32>(186, candidate.data() + 0x108);
    qToLittleEndian<u32>(122, candidate.data() + 0x10c);
    candidate[0x110] = char(group->dataType);
    qToLittleEndian<u32>(pointCount, candidate.data() + 0x118);
    qToLittleEndian<u32>(1, candidate.data() + 0x11c); // Native one-channel default.
    qToLittleEndian<u32>(1, candidate.data() + 0x120); // The original graph advances from the left plot edge.
    std::memcpy(&upperLimitBits, &upperLimit, sizeof(upperLimitBits));
    qToLittleEndian<quint64>(upperLimitBits, candidate.data() + 0x134);
    qToLittleEndian<u16>(u16(group->yAxis.fontSize), candidate.data() + 0x146);
    qToLittleEndian<u16>(u16(group->yAxis.marks), candidate.data() + 0x148);
    qToLittleEndian<u16>(u16(group->yAxis.major), candidate.data() + 0x14a);

    // Keep the default local families in all four descriptors. Only read and trigger are active here.
    candidate[0x169] = 'W';
    qToLittleEndian<u32>(read, candidate.data() + 0x170);
    candidate[0x18d] = 'B';
    qToLittleEndian<u32>(trigger, candidate.data() + 0x194);
    candidate[0x1b1] = 'W';
    candidate[0x1b3] = 1;
    qToLittleEndian<u32>(32, candidate.data() + 0x1b4);
    candidate[0x1d5] = 'B';
    qToLittleEndian<u32>(2, candidate.data() + 0x1f4);
    color = u32(curve.red()) | u32(curve.green() << 8) | u32(curve.blue() << 16);
    qToLittleEndian<u32>(color, candidate.data() + 0x1fc);
    candidate[0x200] = char(group->lineStyle + 1);
    qToLittleEndian<quint64>(upperLimitBits, candidate.data() + 0x204);

    *record = std::move(candidate);
    return true;
}
