//20261201-1 add: Restore the bounded V122 local trend and preserve its preview objects.

/******************************************************************************
 * Function Name   : sourceNativeTrend
 * Description     : Read the witnessed single-channel trend with three local addresses and default axes.
 * Input Parameters: parsed source, root path, object index, object destination, diagnostic
 * Return Value    : True after restoring the semantic object and confirming its cached primitives.
 * Date            : 2026.12.01
 ******************************************************************************/
static bool sourceNativeTrend(const SourceDocument &document, const QString &prefix, int index,
                               HmiObject *output, QString *error) //20261201-1 add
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
    TrendProperties &trend = object.trend;
    TrendAxis *axis;
    QString child;
    int labelCount = 0;
    int lineCount = 0;
    int i;
    int type;

    if (output == nullptr || document.value(QStringLiteral("header.1")).toInt() != 122 ||
        document.value(QStringLiteral("system.164.count")).toInt() != 1 ||
        field(prefix, "type").toInt() != 113 || field(prefix, "children.count").toInt() != 57 ||
        field(body, "0").toInt() != 1 || field(body, "1").toInt() != 1 || field(body, "2").toInt() != 0 ||
        field(body, "6").toInt() != 1 || field(body, "7").toInt() != 60 ||
        field(body, "8").toInt() != 1 || field(body, "9").toInt() != 1 ||
        field(prefix, "common.visibility.0").toInt() != 0 || field(prefix, "common.touch.0").toInt() != 0 ||
        field(prefix, "common.58.2").toInt() != 0 || field(prefix, "common.118.1").toInt() != 0 ||
        !std::isfinite(x) || !std::isfinite(y) || std::abs(x) > 32768 || std::abs(y) > 32768 ||
        std::trunc(x) != x || std::trunc(y) != y || width != 240 || height != 160 ||
        !qFuzzyCompare(plotX, 36.0) || !qFuzzyCompare(plotY, 12.8) ||
        !qFuzzyCompare(plotWidth, 186.0) || !qFuzzyCompare(plotHeight, 121.6)) {
        return fail(error, QStringLiteral("趋势图当前支持 V122 单语言、单 I16 通道、默认 60 点一秒采样及 240×160 整像素外形。"));
    }
    if (!sourceDataGroupAddress(document, body + QStringLiteral("3"), false, trend.triggerAddress) ||
        !sourceDataGroupAddress(document, body + QStringLiteral("4"), true, trend.readAddress) ||
        !sourceDataGroupAddress(document, body + QStringLiteral("5"), false, trend.clearAddress)) {
        return fail(error, QStringLiteral("趋势图的触发、读取或清除地址超出已核实的本地 LB/LW 范围。"));
    }
    if (field(prefix, "child[0].type").toInt() != 0x1000f || field(prefix, "child[1].type").toInt() != 0x1000f ||
        field(prefix, "child[56].type").toInt() != 0x10013 ||
        field(frame, "13").toString() != QStringLiteral("#f0f0f0") ||
        field(plot, "13").toString() != QStringLiteral("backRect") ||
        field(trace, "6").toString() != QStringLiteral("PenLine0") ||
        background != QColor(QStringLiteral("#f0f0f0")) || edge != QColor(QStringLiteral("#c0c0c0")) ||
        fill != QColor(Qt::yellow) || field(frame, "6").value<QColor>() != background ||
        field(plot, "4").value<QColor>() != edge || field(plot, "6").value<QColor>() != fill ||
        !color.isValid() || color != QColor(color.name()) || field(trace, "2").value<QColor>() != color ||
        field(trace, "7").toInt() != field(channel, "1").toInt()) {
        return fail(error, QStringLiteral("趋势图的原厂边框、底图颜色或单通道预览不一致。"));
    }
    for (i = 2; i < 56; ++i) {
        child = SourceDocument::indexed(prefix + QStringLiteral("child"), i) + QLatin1Char('.');
        type = field(child, "type").toInt();
        if (type == 0x10011) {
            ++lineCount;
        } else if (type == 0x10016) {
            ++labelCount;
        } else {
            return fail(error, QStringLiteral("趋势图轴区包含尚未核实的子图元。"));
        }
    }
    if (lineCount != 44 || labelCount != 10) {
        return fail(error, QStringLiteral("趋势图源需保留两轴完整的刻度、网格和标注。"));
    }
    for (i = 0; i < 2; ++i) {
        const int first = i * 12;
        const auto axisField = [&](int offset) { return document.value(tail + QString::number(first + offset)); };
        axis = i ? &trend.yAxis : &trend.xAxis;
        if (axisField(0).toInt() != 1 || axisField(1).toInt() != 1 || axisField(6).toInt() != 1 ||
            axisField(2).value<QColor>() != QColor(Qt::black) || axisField(3).value<QColor>() != QColor(Qt::darkGreen) ||
            axisField(4).toInt() != 4 || axisField(5).toInt() != 2 || axisField(7).toInt() != 16 ||
            axisField(8).toDouble() != 0 || axisField(9).toDouble() != 1000 ||
            axisField(10).toInt() != 4 || axisField(11).toInt() != 0) {
            return fail(error, QStringLiteral("趋势图需要默认轴色、四个主刻度、两个次刻度和 16 像素标注。"));
        }
        axis->axisColor = axisField(2).value<QColor>().name();
        axis->gridColor = axisField(3).value<QColor>().name();
    }

    trend.backgroundColor = background.name();
    trend.frameColor = edge.name();
    trend.bottomColor = fill.name();
    trend.channels[0].minimum = QString::number(field(channel, "3").toDouble(), 'g', 17);
    trend.channels[0].maximum = QString::number(field(channel, "2").toDouble(), 'g', 17);
    trend.channels[0].lineStyle = field(channel, "1").toInt() - 1;
    trend.channels[0].color = color.name();
    if (!trend.validate(error) || !trend.validateAddresses({}, error)) {
        return false;
    }
    object.type = QStringLiteral("trend");
    object.id = QStringLiteral("native-trend-%1").arg(index);
    object.name = field(prefix, "group.metadata-name").toString();
    if (object.name.isEmpty()) {
        object.name = QStringLiteral("趋势图%1").arg(index + 1);
    }
    object.geometry = QRect(int(x), int(y), int(width), int(height));
    *output = std::move(object);
    return true;
}

/******************************************************************************
 * Function Name   : writeNativeTrend
 * Description     : Update supported local addresses and translate the retained trend previews.
 * Input Parameters: original and edited objects, source document, root path, body end, body destination, diagnostic
 * Return Value    : True after preserving unrelated native fields in the complete type-113 body.
 * Date            : 2026.12.01
 ******************************************************************************/
static bool writeNativeTrend(const HmiObject &before, const HmiObject &after,
                              const SourceDocument &document, const QString &prefix,
                              qsizetype bodyEnd, QByteArray *output, QString *error) //20261201-1 add
{
    const QString children = prefix + QStringLiteral("child[");
    const QString body = prefix + QStringLiteral("private.");
    const QString trace = prefix + QStringLiteral("child[56].stroke.");
    const qsizetype bodyStart = document.values.value(prefix + QStringLiteral("type")).start;
    const QPointF delta = QPointF(after.geometry.topLeft()) - QPointF(before.geometry.topLeft());
    const TrendProperties &actual = after.trend;
    const TrendProperties &original = before.trend;
    const QStringList oldValues = {original.triggerAddress, original.readAddress, original.clearAddress};
    const QStringList newValues = {actual.triggerAddress, actual.readAddress, actual.clearAddress};
    const QColor color(actual.channels[0].color);
    TrendProperties expected = original;
    SourceUpdates changes(document);
    QByteArray result;
    QString key, family, value;
    double shift;
    u32 number;
    bool ok;
    int i;

    expected.triggerAddress = actual.triggerAddress;
    expected.readAddress = actual.readAddress;
    expected.clearAddress = actual.clearAddress;
    expected.channels[0].lineStyle = actual.channels[0].lineStyle;
    expected.channels[0].color = actual.channels[0].color;
    // The dialog can select the dormant bit radio without enabling visibility.
    expected.visibilityBitChosen = actual.visibilityBitChosen;
    if (output == nullptr || bodyEnd <= bodyStart || before.type != QStringLiteral("trend") ||
        after.type != before.type || before.geometry.size() != after.geometry.size() || !after.subpixelOffset.isNull() ||
        std::abs(double(after.geometry.x())) > 32768 || std::abs(double(after.geometry.y())) > 32768 ||
        after.hasAppearanceFlip() || !after.address.isEmpty() || !after.text.isEmpty() || !after.extensions.isEmpty() ||
        after.hasBitButtonProperties || after.hasStaticTextProperties || after.hasNumberDisplayProperties ||
        after.hasImageDisplayProperties || expected.toJson() != actual.toJson() ||
        !color.isValid() || color.alpha() != 255 || color.name() != actual.channels[0].color) {
        return fail(error, QStringLiteral("趋势图源保存支持改名、移动、修改本地地址及单曲线颜色和线型。"));
    }
    if (!actual.validate(error) || !actual.validateAddresses({}, error)) {
        return false;
    }
    for (i = 0; i < 3; ++i) {
        value = newValues.at(i);
        if (value == oldValues.at(i)) {
            continue;
        }
        family = i == 1 ? QStringLiteral("LW") : QStringLiteral("LB");
        number = value.mid(2).toUInt(&ok, 10);
        if (!ok || number > 4095U || value != family + QString::number(number)) {
            return fail(error, QStringLiteral("趋势图仅能写回规范的本地 LB/LW 寄存器。"));
        }
        changes.address(body + QString::number(3 + i), value);
    }
    if (before.name != after.name) {
        changes.set(prefix + QStringLiteral("group.metadata-name"), after.name);
    }
    if (actual.channels[0].lineStyle != original.channels[0].lineStyle) {
        changes.set(body + QStringLiteral("channel[0].1"), actual.channels[0].lineStyle + 1);
        changes.set(trace + QStringLiteral("7"), actual.channels[0].lineStyle + 1);
    }
    if (actual.channels[0].color != original.channels[0].color) {
        changes.set(body + QStringLiteral("channel[0].0"), color);
        changes.set(trace + QStringLiteral("2"), color);
    }
    if (!delta.isNull()) {
        // Move every stored scene origin while leaving each primitive's local geometry untouched.
        for (auto it = document.values.lowerBound(children); it != document.values.end() && it.key().startsWith(children); ++it) {
            key = it.key();
            if (key.endsWith(QStringLiteral(".rectangle.9")) || key.endsWith(QStringLiteral(".text.tail.10")) ||
                key.endsWith(QStringLiteral(".stroke.3"))) {
                shift = delta.x();
            } else if (key.endsWith(QStringLiteral(".rectangle.10")) || key.endsWith(QStringLiteral(".text.tail.11")) ||
                       key.endsWith(QStringLiteral(".stroke.4"))) {
                shift = delta.y();
            } else {
                continue;
            }
            if (shift != 0) {
                changes.set(key, it.value().value.toDouble() + shift);
            }
        }
    }
    result = changes.render(bodyStart, bodyEnd);
    if (result.isEmpty()) {
        return fail(error, changes.error);
    }
    *output = std::move(result);
    return true;
}
