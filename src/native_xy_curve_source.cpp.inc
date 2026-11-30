//20261201-1 add: Preserve the V122 local X-Y curve and its cached chart items.

/******************************************************************************
 * Function Name   : sourceNativeXyCurve
 * Description     : Restore the single-channel I16 X-Y control with its three local address descriptors.
 * Input Parameters: parsed source, control path, object index, output object, diagnostic
 * Return Value    : True for the witnessed V122 fixed chart and default axes.
 * Date            : 2026.12.01
 ******************************************************************************/
static bool sourceNativeXyCurve(const SourceDocument &document, const QString &prefix, int index,
                                 HmiObject *output, QString *error)
{
    const QString body = prefix + QStringLiteral("private.");
    const QString frame = prefix + QStringLiteral("child[0].rectangle.");
    const QString plot = prefix + QStringLiteral("child[1].rectangle.");
    const QString trace = prefix + QStringLiteral("child[56].stroke.");
    const QString channel = body + QStringLiteral("channel[0].");
    const QString tail = body + QStringLiteral("tail.");
    const auto field = [&document](const QString &path, const char *name) {
        return document.value(path + QLatin1String(name));
    };
    const double x = field(frame, "0").toDouble() + field(frame, "9").toDouble();
    const double y = field(frame, "1").toDouble() + field(frame, "10").toDouble();
    const double width = field(frame, "2").toDouble() - field(frame, "0").toDouble();
    const double height = field(frame, "3").toDouble() - field(frame, "1").toDouble();
    const double plotX = field(plot, "0").toDouble() + field(plot, "9").toDouble() - x;
    const double plotY = field(plot, "1").toDouble() + field(plot, "10").toDouble() - y;
    const double plotWidth = field(plot, "2").toDouble() - field(plot, "0").toDouble();
    const double plotHeight = field(plot, "3").toDouble() - field(plot, "1").toDouble();
    const QColor background = field(body, "10").value<QColor>();
    const QColor edge = field(body, "11").value<QColor>();
    const QColor fill = field(body, "12").value<QColor>();
    const QColor color = field(channel, "0").value<QColor>();
    HmiObject object;
    XyCurveProperties &curve = object.xyCurve;
    QString child;
    TrendAxis *axis;
    int childType, childIndex, axisIndex;
    int lineCount = 0;
    int labelCount = 0;

    if (output == nullptr || document.value(QStringLiteral("header.1")).toInt() != 122 ||
        field(prefix, "type").toInt() != 40 || field(prefix, "children.count").toInt() != 57 ||
        field(body, "1").toInt() != 1 || field(body, "2").toInt() != 0 ||
        field(body, "6").toInt() != 1 || field(body, "9").toInt() != 1 ||
        field(prefix, "common.visibility.0").toInt() != 0 || field(prefix, "common.touch.0").toInt() != 0 ||
        field(prefix, "common.58.2").toInt() != 0 || field(prefix, "common.118.1").toInt() != 0 ||
        !std::isfinite(x) || !std::isfinite(y) || std::abs(x) > 32768 || std::abs(y) > 32768 ||
        std::trunc(x) != x || std::trunc(y) != y || width != 240 || height != 160 ||
        !qFuzzyCompare(plotX, 36.0) || !qFuzzyCompare(plotY, 12.8) ||
        !qFuzzyCompare(plotWidth, 186.0) || !qFuzzyCompare(plotHeight, 121.6)) {
        return fail(error, QStringLiteral("X-Y 曲线源需要 V122 本地 I16 单通道、240×160 原厂布局和默认权限。"));
    }
    if (field(prefix, "child[0].type").toInt() != 0x1000f || field(prefix, "child[1].type").toInt() != 0x1000f ||
        field(prefix, "child[56].type").toInt() != 0x10013 || field(trace, "6").toString() != QStringLiteral("PenLine0") ||
        field(frame, "13").toString() != QStringLiteral("#f0f0f0") || field(plot, "13").toString() != QStringLiteral("backRect") ||
        background != QColor(QStringLiteral("#f0f0f0")) || edge != QColor(QStringLiteral("#c0c0c0")) ||
        fill != QColor(Qt::yellow) || field(frame, "6").value<QColor>() != background ||
        field(frame, "4").value<QColor>() != QColor(Qt::black) || field(plot, "6").value<QColor>() != fill ||
        field(plot, "4").value<QColor>() != edge || !color.isValid() || color.alpha() != 255 ||
        field(trace, "2").value<QColor>() != color || field(trace, "7").toInt() != field(channel, "1").toInt()) {
        return fail(error, QStringLiteral("X-Y 曲线原厂边框、填充或通道预览与已核实范围不符。"));
    }
    for (childIndex = 2; childIndex < 56; ++childIndex) {
        child = SourceDocument::indexed(prefix + QStringLiteral("child"), childIndex) + QLatin1Char('.');
        childType = field(child, "type").toInt();
        if (childType == 0x10011) {
            ++lineCount;
        } else if (childType == 0x10016) {
            ++labelCount;
        } else {
            return fail(error, QStringLiteral("X-Y 曲线包含未识别的原厂坐标轴图元。"));
        }
    }
    if (lineCount != 44 || labelCount != 10 ||
        !sourceDataGroupAddress(document, body + QStringLiteral("3"), false, curve.triggerAddress) ||
        !sourceDataGroupAddress(document, body + QStringLiteral("4"), true, curve.readAddress) ||
        !sourceDataGroupAddress(document, body + QStringLiteral("5"), false, curve.clearAddress) ||
        curve.readAddress.mid(2).toUInt() > 4094U) {
        return fail(error, QStringLiteral("X-Y 曲线需要完整坐标轴和连续的两个本地 LW 读取地址。"));
    }

    object.type = QStringLiteral("xycurve");
    object.id = QStringLiteral("native-xy-curve-%1").arg(index);
    object.name = field(prefix, "group.metadata-name").toString();
    if (object.name.isEmpty()) {
        object.name = QStringLiteral("X-Y 曲线%1").arg(index + 1);
    }
    object.geometry = QRect(int(x), int(y), int(width), int(height));
    curve.samplePoints = field(body, "7").toInt();
    curve.sampleTime = field(body, "8").toInt();
    curve.backgroundColor = background.name();
    curve.frameColor = edge.name();
    curve.bottomColor = fill.name();
    curve.channels[0].color = color.name();
    curve.channels[0].lineStyle = field(channel, "1").toInt() - 1;
    curve.channels[0].minimum = QString::number(field(channel, "3").toDouble(), 'g', 17);
    curve.channels[0].maximum = QString::number(field(channel, "2").toDouble(), 'g', 17);

    // Both numeric axes use the same twelve fields and keep their saved text children.
    for (axisIndex = 0; axisIndex < 2; ++axisIndex) {
        const int first = axisIndex * 12;
        const auto axisField = [&document, &tail, first](int offset) {
            return document.value(tail + QString::number(first + offset));
        };
        axis = axisIndex ? &curve.yAxis : &curve.xAxis;
        if (axisField(0).toInt() != 1 || axisField(1).toInt() != 1 || axisField(6).toInt() != 1 ||
            axisField(2).value<QColor>() != QColor(Qt::black) || axisField(3).value<QColor>() != QColor(Qt::darkGreen) ||
            axisField(4).toInt() != 4 || axisField(5).toInt() != 2 || axisField(7).toInt() != 16 ||
            axisField(8).toDouble() != 0.0 || axisField(9).toDouble() != 1000.0 ||
            axisField(10).toInt() != 4 || axisField(11).toInt() != 0) {
            return fail(error, QStringLiteral("X-Y 曲线源需保留原厂默认的 0–1000 两轴刻度及标识布局。"));
        }
        axis->axisColor = axisField(2).value<QColor>().name();
        axis->gridColor = axisField(3).value<QColor>().name();
    }
    if (!curve.validate(error) || !curve.validateAddresses({}, error)) {
        return false;
    }
    *output = std::move(object);
    return true;
}

/******************************************************************************
 * Function Name   : writeNativeXyCurve
 * Description     : Write verified X-Y edits into the original body while retaining inactive fields and chart caches.
 * Input Parameters: original and edited objects, parsed source, root path, body end, output bytes, diagnostic
 * Return Value    : True after producing a complete retained type-40 body.
 * Date            : 2026.12.01
 ******************************************************************************/
static bool writeNativeXyCurve(const HmiObject &before, const HmiObject &after,
                                const SourceDocument &document, const QString &prefix, qsizetype bodyEnd,
                                QByteArray *output, QString *error)
{
    const QString children = prefix + QStringLiteral("child[");
    const QString body = prefix + QStringLiteral("private.");
    const QString trace = prefix + QStringLiteral("child[56].stroke.");
    const QString channel = body + QStringLiteral("channel[0].");
    const qsizetype bodyStart = document.values.value(prefix + QStringLiteral("type")).start;
    const QPointF movement = QPointF(after.geometry.topLeft()) - QPointF(before.geometry.topLeft());
    const XyCurveProperties &actual = after.xyCurve;
    const XyCurveProperties &original = before.xyCurve;
    const QColor color(actual.channels[0].color);
    const QString oldAddresses[] = {original.triggerAddress, original.readAddress, original.clearAddress};
    const QString newAddresses[] = {actual.triggerAddress, actual.readAddress, actual.clearAddress};
    XyCurveProperties permitted = original;
    SourceUpdates updates(document);
    QByteArray encoded;
    QString key, digits, family;
    double shift;
    u32 number;
    bool valid;
    int index;

    permitted.triggerAddress = actual.triggerAddress;
    permitted.readAddress = actual.readAddress;
    permitted.clearAddress = actual.clearAddress;
    permitted.samplePoints = actual.samplePoints;
    permitted.sampleTime = actual.sampleTime;
    permitted.channels[0].color = actual.channels[0].color;
    permitted.channels[0].lineStyle = actual.channels[0].lineStyle;
    // The checkbox draft can change while the original's visibility condition remains disabled.
    permitted.visibilityBitChosen = actual.visibilityBitChosen;
    if (output == nullptr || bodyEnd <= bodyStart || before.type != QStringLiteral("xycurve") ||
        after.type != before.type || after.geometry.size() != before.geometry.size() ||
        !after.subpixelOffset.isNull() || std::abs(double(after.geometry.x())) > 32768 ||
        std::abs(double(after.geometry.y())) > 32768 || after.hasAppearanceFlip() ||
        !after.address.isEmpty() || !after.text.isEmpty() || !after.extensions.isEmpty() ||
        after.hasBitButtonProperties || after.hasStaticTextProperties || after.hasNumberDisplayProperties ||
        after.hasImageDisplayProperties || !color.isValid() || color.alpha() != 255 ||
        color.name() != actual.channels[0].color || permitted.toJson() != actual.toJson()) {
        return fail(error, QStringLiteral("X-Y 曲线源支持移动、改名、修改本地地址和采样，以及单通道颜色和线型。"));
    }
    if (!actual.validate(error) || !actual.validateAddresses({}, error)) {
        return false;
    }
    for (index = 0; index < 3; ++index) {
        if (oldAddresses[index] == newAddresses[index]) {
            continue;
        }
        // The I16 source consumes two consecutive LW values for each pair.
        family = index == 1 ? QStringLiteral("LW") : QStringLiteral("LB");
        digits = newAddresses[index].mid(2);
        number = digits.toUInt(&valid, 10);
        if (!valid || number > (index == 1 ? 4094U : 4095U) ||
            newAddresses[index] != family + QString::number(number)) {
            return fail(error, QStringLiteral("X-Y 曲线只支持本地 LB 和未跨界的 I16 双字地址。"));
        }
        updates.address(body + QString::number(3 + index), newAddresses[index]);
    }
    if (before.name != after.name) {
        updates.set(prefix + QStringLiteral("group.metadata-name"), after.name);
    }
    if (original.samplePoints != actual.samplePoints) {
        updates.set(body + QStringLiteral("7"), actual.samplePoints);
    }
    if (original.sampleTime != actual.sampleTime) {
        updates.set(body + QStringLiteral("8"), actual.sampleTime);
    }
    if (original.channels[0].color != actual.channels[0].color) {
        updates.set(channel + QStringLiteral("0"), color);
        updates.set(trace + QStringLiteral("2"), color);
    }
    if (original.channels[0].lineStyle != actual.channels[0].lineStyle) {
        updates.set(channel + QStringLiteral("1"), actual.channels[0].lineStyle + 1);
        updates.set(trace + QStringLiteral("7"), actual.channels[0].lineStyle + 1);
    }
    if (!movement.isNull()) {
        // Each cached rectangle, line and label keeps its own scene translation.
        for (auto it = document.values.lowerBound(children); it != document.values.end() && it.key().startsWith(children); ++it) {
            key = it.key();
            if (key.endsWith(QStringLiteral(".rectangle.9")) || key.endsWith(QStringLiteral(".text.tail.10")) ||
                key.endsWith(QStringLiteral(".stroke.3"))) {
                shift = movement.x();
            } else if (key.endsWith(QStringLiteral(".rectangle.10")) || key.endsWith(QStringLiteral(".text.tail.11")) ||
                       key.endsWith(QStringLiteral(".stroke.4"))) {
                shift = movement.y();
            } else {
                continue;
            }
            if (shift != 0) {
                updates.set(key, it.value().value.toDouble() + shift);
            }
        }
    }
    encoded = updates.render(bodyStart, bodyEnd);
    if (!updates.error.isEmpty() || encoded.isEmpty()) {
        return fail(error, updates.error);
    }
    *output = std::move(encoded);
    return true;
}
