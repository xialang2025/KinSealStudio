//20261130-6 add: Restore the V122 single-collector history trend and its retained chart primitives.

/******************************************************************************
 * Function Name   : sourceNativeHistoryTrend
 * Description     : Bind the saved group and curve names to the shared typed collector and read the one-curve chart.
 * Input Parameters: parsed source, root path and index, project with collector, object output, diagnostic
 * Return Value    : True for the verified V122 single-language and single-channel profile.
 * Date            : 2026.11.30
 ******************************************************************************/
static bool sourceNativeHistoryTrend(const SourceDocument &document, const QString &prefix, int index,
                                     const HmiProject &project, HmiObject *output, QString *error)
{
    const HmiConfigurationNode *collector = nativeSourceHistoryCollectionNode(project);
    const QString body = prefix + QStringLiteral("private.");
    const QString frame = prefix + QStringLiteral("child[0].rectangle.");
    const QString plot = prefix + QStringLiteral("child[1].rectangle.");
    const QString trace = prefix + QStringLiteral("child[44].stroke.");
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
    const QColor background = field(body, "0").value<QColor>();
    const QColor fill = field(body, "1").value<QColor>();
    const QColor color = field(channel, "0").value<QColor>();
    DataCollectionProperties collection;
    HmiObject object;
    HistoryTrendProperties &trend = object.historyTrend;
    QString child;
    TrendAxis *axis;
    int labelCount = 0;
    int lineCount = 0;
    int i;
    int type;

    if (output == nullptr || collector == nullptr || document.value(QStringLiteral("header.1")).toInt() != 122 ||
        field(prefix, "type").toInt() != 47 || field(prefix, "children.count").toInt() != 45 ||
        project.languages.size() != 1 || !DataCollectionProperties::fromJson(collector->properties, &collection, error) ||
        collection.items.size() != 1 || field(body, "2").toString() != collector->name ||
        field(body, "3").toInt() != 1 || field(body, "4").toInt() != 1 || field(body, "5").toInt() != 1 ||
        field(channel, "4").toString() != collection.items.first().name ||
        field(prefix, "common.visibility.0").toInt() != 0 || field(prefix, "common.touch.0").toInt() != 0 ||
        field(prefix, "common.58.2").toInt() != 0 || field(prefix, "common.118.1").toInt() != 0 ||
        !std::isfinite(x) || !std::isfinite(y) || std::abs(x) > 32768 || std::abs(y) > 32768 ||
        std::trunc(x) != x || std::trunc(y) != y || width != 240 || height != 160 ||
        !qFuzzyCompare(plotX, 36.0) || !qFuzzyCompare(plotY, 12.8) ||
        !qFuzzyCompare(plotWidth, 186.0) || !qFuzzyCompare(plotHeight, 121.6)) {
        return fail(error, QStringLiteral("历史趋势图当前支持单语言 V122、单个本地采集数据项、240×160 整像素外形及默认权限。"));
    }
    if (field(prefix, "child[0].type").toInt() != 0x1000f || field(prefix, "child[1].type").toInt() != 0x1000f ||
        field(prefix, "child[44].type").toInt() != 0x10013 ||
        field(frame, "13").toString() != QStringLiteral("mBackRect") ||
        field(plot, "13").toString() != QStringLiteral("mBGRect") ||
        field(frame, "6").value<QColor>() != background || field(plot, "6").value<QColor>() != fill ||
        background != QColor(background.name()) || fill != QColor(fill.name()) || color != QColor(color.name()) ||
        field(trace, "2").value<QColor>() != color || field(trace, "7").toInt() != field(channel, "1").toInt()) {
        return fail(error, QStringLiteral("历史趋势图源的背景或示意曲线与私有属性不一致。"));
    }
    for (i = 2; i < 44; ++i) {
        child = SourceDocument::indexed(prefix + QStringLiteral("child"), i) + QLatin1Char('.');
        type = field(child, "type").toInt();
        if (type == 0x10011) {
            ++lineCount;
        } else if (type == 0x10016) {
            ++labelCount;
        } else {
            return fail(error, QStringLiteral("历史趋势图的轴区包含未核实的子图元。"));
        }
    }
    if (lineCount != 32 || labelCount != 10 || field(body, "tail.6").toInt() != 1 ||
        field(body, "tail.8").toDouble() != 0 || field(body, "tail.9").toDouble() != 1000 ||
        field(body, "tail.10").toInt() != 4 || field(body, "tail.11").toInt() != 0 ||
        field(body, "tail.12").toInt() != 1 || field(body, "tail.13").toInt() != 0) {
        return fail(error, QStringLiteral("历史趋势图源需保留完整的默认轴区和 HH:MM 标注布局。"));
    }

    object.type = QStringLiteral("historytrend");
    object.id = QStringLiteral("native-history-trend-%1").arg(index);
    object.name = field(prefix, "group.metadata-name").toString();
    if (object.name.isEmpty()) {
        object.name = QStringLiteral("历史趋势图%1").arg(index + 1);
    }
    object.geometry = QRect(int(x), int(y), int(width), int(height));
    trend.collectionId = collector->id;
    trend.curves[0].sourceItemId = collection.items.first().id;
    trend.curves[0].minimum = QString::number(field(channel, "3").toDouble(), 'g', 17);
    trend.curves[0].maximum = QString::number(field(channel, "2").toDouble(), 'g', 17);
    trend.curves[0].lineStyle = field(channel, "1").toInt() - 1;
    trend.curves[0].color = color.name();
    trend.backgroundColor = background.name();
    trend.bottomColor = fill.name();
    trend.hours = field(body, "tail.14").toInt();
    trend.minutes = field(body, "tail.15").toInt();
    trend.seconds = field(body, "tail.16").toInt();
    trend.yMinimum = QString::number(field(body, "tail.25").toDouble(), 'g', 17);
    trend.yMaximum = QString::number(field(body, "tail.26").toDouble(), 'g', 17);
    trend.totalDigits = field(body, "tail.27").toInt();
    trend.fractionalDigits = field(body, "tail.28").toInt();
    // The general axes are serialized in two blocks separated by the history time-range fields.
    for (i = 0; i < 2; ++i) {
        const int first = i ? 17 : 0;
        const auto axisField = [&](int offset) { return document.value(tail + QString::number(first + offset)); };
        axis = i ? &trend.yAxis : &trend.xAxis;
        if (axisField(0).toInt() != 1 || axisField(1).toInt() != 1 || axisField(6).toInt() != 1 ||
            axisField(4).toInt() != 4 || axisField(5).toInt() != 2 || axisField(7).toInt() != 16) {
            return fail(error, QStringLiteral("历史趋势图需要已核实的四主刻度、两次刻度和 16 像素标注。"));
        }
        axis->axisColor = axisField(2).value<QColor>().name();
        axis->gridColor = axisField(3).value<QColor>().name();
    }
    if (!trend.validate(error) || !trend.validateCollection(collection, error)) {
        return false;
    }
    *output = object;
    return true;
}

/******************************************************************************
 * Function Name   : writeNativeHistoryTrend
 * Description     : Patch the retained chart and its name mirror while preserving all unsupported fields.
 * Input Parameters: original and edited controls, parsed source, root path, collection name, body end, encoded body, diagnostic
 * Return Value    : True when the complete retained type-47 record is written.
 * Date            : 2026.11.30
 ******************************************************************************/
static bool writeNativeHistoryTrend(const HmiObject &before, const HmiObject &after,
                                    const SourceDocument &document, const QString &prefix,
                                    const QString &collectionName, qsizetype bodyEnd,
                                    QByteArray *output, QString *error)
{
    const QString children = prefix + QStringLiteral("child[");
    const QString body = prefix + QStringLiteral("private.");
    const QString trace = prefix + QStringLiteral("child[44].stroke.");
    const qsizetype bodyStart = document.values.value(prefix + QStringLiteral("type")).start;
    const QPointF delta = QPointF(after.geometry.topLeft()) - QPointF(before.geometry.topLeft());
    const HistoryTrendProperties &actual = after.historyTrend;
    const HistoryTrendProperties &original = before.historyTrend;
    const QColor color(actual.curves[0].color);
    HistoryTrendProperties expected = original;
    SourceUpdates changes(document);
    QByteArray result;
    QString key;
    double shift;

    expected.curves[0].lineStyle = actual.curves[0].lineStyle;
    expected.curves[0].color = actual.curves[0].color;
    // The property dialog resolves the dormant radio draft on acceptance even with visibility disabled.
    expected.visibilityBitChosen = actual.visibilityBitChosen;
    if (output == nullptr || bodyEnd <= bodyStart || before.type != QStringLiteral("historytrend") ||
        after.type != before.type || before.geometry.size() != after.geometry.size() || !after.subpixelOffset.isNull() ||
        std::abs(double(after.geometry.x())) > 32768 || std::abs(double(after.geometry.y())) > 32768 ||
        after.hasAppearanceFlip() || !after.address.isEmpty() || !after.text.isEmpty() || !after.extensions.isEmpty() ||
        after.hasBitButtonProperties || after.hasStaticTextProperties || after.hasNumberDisplayProperties ||
        after.hasImageDisplayProperties || collectionName.trimmed().isEmpty() || collectionName.size() > 48 ||
        expected.toJson() != actual.toJson() || !color.isValid() || color.alpha() != 255 || color.name() != actual.curves[0].color ||
        !actual.validate(error)) {
        return fail(error, QStringLiteral("历史趋势图源保存支持改名、移动、已绑定采集组改名，以及单曲线颜色和线型。"));
    }
    if (collectionName != document.value(body + QStringLiteral("2")).toString()) {
        changes.set(body + QStringLiteral("2"), collectionName);
    }
    if (before.name != after.name) {
        changes.set(prefix + QStringLiteral("group.metadata-name"), after.name);
    }
    if (actual.curves[0].lineStyle != original.curves[0].lineStyle) {
        changes.set(body + QStringLiteral("channel[0].1"), actual.curves[0].lineStyle + 1);
        changes.set(trace + QStringLiteral("7"), actual.curves[0].lineStyle + 1);
    }
    if (actual.curves[0].color != original.curves[0].color) {
        changes.set(body + QStringLiteral("channel[0].0"), color);
        changes.set(trace + QStringLiteral("2"), color);
    }
    if (!delta.isNull()) {
        // The stored local and absolute variants both translate through their respective item origins.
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
