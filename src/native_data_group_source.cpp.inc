//20261129-26 add: V122 buffered data group, distinct from the trend and history collection records.

/******************************************************************************
 * Function Name   : sourceDataGroupAddress
 * Description     : Check the complete local descriptor before exposing one address to the editor.
 * Input Parameters: parsed document, descriptor path, expected word/bit role, output address
 * Return Value    : True for a canonical station-zero local register.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool sourceDataGroupAddress(const SourceDocument &document, const QString &path, bool word,
                                   QString &output)
{
    const QString family = word ? QStringLiteral("LW") : QStringLiteral("LB");
    const QString digits = document.value(path + QStringLiteral(".4")).toString();
    bool ok;
    const u32 number = digits.toUInt(&ok, 10);

    output = document.value(path + QStringLiteral(".0")).toString();
    return ok && number <= 4095U && digits == QString::number(number) && output == family + digits &&
        document.value(path + QStringLiteral(".1")).toInt() == 0 &&
        document.value(path + QStringLiteral(".2")).toInt() == int(word) &&
        document.value(path + QStringLiteral(".3")).toInt() == 0 &&
        document.value(path + QStringLiteral(".5")).toString() == family &&
        document.value(path + QStringLiteral(".6")).toInt() == int(word) &&
        document.value(path + QStringLiteral(".7")).toInt() == 1 &&
        document.value(path + QStringLiteral(".8")).toString().isEmpty();
}

/******************************************************************************
 * Function Name   : sourceDataGroupControl
 * Description     : Read the verified local single-channel V122 data group and its two axis descriptions.
 * Input Parameters: parsed document, root prefix, object index, output object, diagnostic
 * Return Value    : True for a representable object with the witnessed preview and address shapes.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool sourceDataGroupControl(const SourceDocument &document, const QString &prefix, int index,
                                   HmiObject *output, QString *error)
{
    const QString body = prefix + QStringLiteral("private.");
    const QString frame = prefix + QStringLiteral("child[0].rectangle.");
    const QString back = prefix + QStringLiteral("child[1].rectangle.");
    const QString tail = body + QStringLiteral("tail.");
    const int count = document.value(prefix + QStringLiteral("children.count")).toInt();
    const QString pen = prefix + QStringLiteral("child[%1].stroke.").arg(count - 1);
    const double x = document.value(frame + QStringLiteral("9")).toDouble();
    const double y = document.value(frame + QStringLiteral("10")).toDouble();
    const double width = document.value(frame + QStringLiteral("2")).toDouble();
    const double height = document.value(frame + QStringLiteral("3")).toDouble();
    const QColor background = document.value(body + QStringLiteral("10")).value<QColor>();
    const QColor fill = document.value(body + QStringLiteral("11")).value<QColor>();
    const QColor edge = document.value(body + QStringLiteral("12")).value<QColor>();
    const QColor channel = document.value(body + QStringLiteral("channel[0].0")).value<QColor>();
    HmiObject object;
    DataGroupProperties &group = object.dataGroup;
    QString maximum;
    QString child;
    int childIndex, childType, axisIndex, first;
    TrendAxis *axis;
    const auto axisField = [&](int offset) { return document.value(tail + QString::number(first + offset)); };

    group.dataType = document.value(body + QStringLiteral("3")).toInt();
    group.sampleMode = document.value(body + QStringLiteral("1")).toInt();
    group.rangeSource = document.value(tail + QStringLiteral("20")).toInt();
    if (!output || document.value(QStringLiteral("header.1")).toInt() != 122 ||
        document.value(prefix + QStringLiteral("type")).toInt() != 14 ||
        document.value(body + QStringLiteral("0")).toInt() != 1 ||
        document.value(body + QStringLiteral("2")).toInt() != 1 ||
        group.dataType < 0 || group.dataType > 1 || group.sampleMode < 0 || group.sampleMode > 1 ||
        group.rangeSource < 0 || group.rangeSource > 1 || count != (group.rangeSource ? 52 : 57) ||
        document.value(prefix + QStringLiteral("common.visibility.0")).toInt() ||
        document.value(prefix + QStringLiteral("common.touch.0")).toInt() ||
        document.value(prefix + QStringLiteral("common.58.2")).toInt() ||
        document.value(prefix + QStringLiteral("common.118.1")).toInt() ||
        document.value(body + QStringLiteral("8")).toInt() != 1 ||
        document.value(body + QStringLiteral("9")).toInt() != 1) {
        return fail(error, QStringLiteral("数据群组当前支持 V122 本地 I16/I32 单通道、原厂两种采样和范围来源及默认权限。"));
    }
    if (!std::isfinite(x) || !std::isfinite(y) || std::abs(x) > 32768 || std::abs(y) > 32768 ||
        width != 240 || height != 160 || document.value(frame + QStringLiteral("0")).toDouble() != 0 ||
        document.value(frame + QStringLiteral("1")).toDouble() != 0 ||
        document.value(prefix + QStringLiteral("child[0].type")).toInt() != 65551 ||
        document.value(prefix + QStringLiteral("child[1].type")).toInt() != 65551 ||
        document.value(back + QStringLiteral("13")).toString() != QStringLiteral("backRect") ||
        document.value(pen + QStringLiteral("6")).toString() != QStringLiteral("PenLine0") ||
        background != QColor(QStringLiteral("#f0f0f0")) || fill != QColor(Qt::blue) || edge != QColor(Qt::blue) ||
        document.value(frame + QStringLiteral("6")).value<QColor>() != background ||
        document.value(back + QStringLiteral("6")).value<QColor>() != fill ||
        document.value(back + QStringLiteral("4")).value<QColor>() != edge) {
        return fail(error, QStringLiteral("数据群组的原厂边框、底图颜色或单通道预览结构超出已核实范围。"));
    }
    // Restrict movement to the saved primitives whose distinct scene origins the writer can update.
    for (childIndex = 0; childIndex < count; ++childIndex) {
        child = prefix + QStringLiteral("child[%1].").arg(childIndex);
        childType = document.value(child + QStringLiteral("type")).toInt();
        if (childType != 65551 && childType != 65553 && childType != 65555 && childType != 65558) {
            return fail(error, QStringLiteral("数据群组包含尚未支持移动的预览子项。"));
        }
    }
    if (!sourceDataGroupAddress(document, body + QStringLiteral("4"), false, group.triggerAddress) ||
        !sourceDataGroupAddress(document, body + QStringLiteral("5"), true, group.readAddress) ||
        !sourceDataGroupAddress(document, body + QStringLiteral("6"), true, group.sampleAddress) ||
        !sourceDataGroupAddress(document, tail + QStringLiteral("21"), group.rangeSource == 1, maximum) ||
        (!group.rangeSource && maximum != QStringLiteral("LB0"))) {
        return fail(error, QStringLiteral("数据群组的触发、数据、采样或上限寄存器超出已核实的本地地址范围。"));
    }
    // The constant-range source stores an unused LB0 descriptor; the editor has a word-address draft.
    if (group.rangeSource) {
        group.maximumAddress = maximum;
    }
    group.samplePoints = document.value(body + QStringLiteral("7")).toInt();
    group.lineStyle = document.value(body + QStringLiteral("channel[0].1")).toInt() - 1;
    group.channelColor = channel.name();
    group.backgroundColor = background.name();
    group.bottomColor = fill.name();
    group.frameColor = edge.name();
    group.yMinimum = QString::number(document.value(tail + QStringLiteral("22")).toDouble(), 'g', 17);
    group.yMaximum = QString::number(document.value(tail + QStringLiteral("23")).toDouble(), 'g', 17);
    group.totalDigits = document.value(tail + QStringLiteral("24")).toInt();
    group.fractionalDigits = document.value(tail + QStringLiteral("25")).toInt();
    // The editor exposes a single Y range; channel-local and hidden X extrema are separate native fields.
    if (document.value(body + QStringLiteral("channel[0].2")).toDouble() != 1000 ||
        document.value(body + QStringLiteral("channel[0].3")).toDouble() != 0 ||
        document.value(tail + QStringLiteral("8")).toDouble() != 0 ||
        document.value(tail + QStringLiteral("9")).toDouble() != 1000 ||
        document.value(tail + QStringLiteral("10")).toInt() != 4 ||
        document.value(tail + QStringLiteral("11")).toInt() != 0 ||
        !std::isfinite(document.value(tail + QStringLiteral("23")).toDouble()) ||
        !channel.isValid() || channel != QColor(channel.name()) ||
        document.value(pen + QStringLiteral("2")).value<QColor>() != channel ||
        document.value(pen + QStringLiteral("7")).toInt() != group.lineStyle + 1) {
        return fail(error, QStringLiteral("数据群组的隐藏范围、轴设置或曲线预览与通道记录不一致。"));
    }
    for (axisIndex = 0; axisIndex < 2; ++axisIndex) {
        axis = axisIndex ? &group.yAxis : &group.xAxis;
        first = axisIndex * 12;
        if (axisField(0).toInt() != 1 || axisField(1).toInt() != 1 || axisField(6).toInt() != 1) {
            return fail(error, QStringLiteral("数据群组当前仅支持原厂样本的刻度、网格和标注开关。"));
        }
        axis->ticks = true;
        axis->grid = true;
        axis->marks = true;
        axis->axisColor = axisField(2).value<QColor>().name();
        axis->gridColor = axisField(3).value<QColor>().name();
        axis->major = axisField(4).toInt();
        axis->minor = axisField(5).toInt();
        axis->fontSize = axisField(7).toInt();
    }
    if (!group.validate(error) || !group.validateAddresses({}, error)) {
        return false;
    }
    object.id = QStringLiteral("native-data-group-%1").arg(index);
    object.type = QStringLiteral("datagroup");
    object.name = document.value(prefix + QStringLiteral("group.metadata-name")).toString();
    if (object.name.isEmpty()) {
        object.name = QStringLiteral("数据群组%1").arg(index + 1);
    }
    object.geometry = QRect(int(std::floor(x)), int(std::floor(y)), int(width), int(height));
    object.subpixelOffset = QPointF(x - std::floor(x), y - std::floor(y));
    *output = object;
    return true;
}

/******************************************************************************
 * Function Name   : writeSourceDataGroupControl
 * Description     : Update local register operands and move every saved preview child by its scene delta.
 * Input Parameters: original and edited object, source document and prefix, encoded body, diagnostic
 * Return Value    : True if the complete retained object can be written with consistent cached visuals.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool writeSourceDataGroupControl(const HmiObject &before, const HmiObject &after,
                                        const SourceDocument &document, const QString &prefix,
                                        QByteArray *output, QString *error)
{
    const QString root = prefix + QStringLiteral("child[");
    const QString body = prefix + QStringLiteral("private.");
    const int children = document.value(prefix + QStringLiteral("children.count")).toInt();
    const QString pen = prefix + QStringLiteral("child[%1].stroke.").arg(children - 1);
    const DataGroupProperties &actual = after.dataGroup;
    const QColor channel(actual.channelColor);
    const double x = after.geometry.x() + after.subpixelOffset.x();
    const double y = after.geometry.y() + after.subpixelOffset.y();
    const double dx = x - before.geometry.x() - before.subpixelOffset.x();
    const double dy = y - before.geometry.y() - before.subpixelOffset.y();
    DataGroupProperties writable = before.dataGroup;
    SourceUpdates updates(document);
    QString key;
    double delta;
    const QString paths[] = {body + QStringLiteral("4"), body + QStringLiteral("5"),
                             body + QStringLiteral("6"), body + QStringLiteral("tail.21")};
    const QString oldValues[] = {before.dataGroup.triggerAddress, before.dataGroup.readAddress,
                                 before.dataGroup.sampleAddress, before.dataGroup.maximumAddress};
    const QString newValues[] = {actual.triggerAddress, actual.readAddress, actual.sampleAddress, actual.maximumAddress};
    const QString families[] = {QStringLiteral("LB"), QStringLiteral("LW"), QStringLiteral("LW"), QStringLiteral("LW")};
    int index;
    u32 number;
    bool ok;

    writable.triggerAddress = actual.triggerAddress;
    writable.readAddress = actual.readAddress;
    writable.channelColor = actual.channelColor;
    writable.lineStyle = actual.lineStyle;
    if (writable.sampleMode) {
        writable.sampleAddress = actual.sampleAddress;
    }
    if (writable.rangeSource) {
        writable.maximumAddress = actual.maximumAddress;
    }
    if (!output || before.type != after.type || after.type != QStringLiteral("datagroup") ||
        before.geometry.size() != after.geometry.size() || !std::isfinite(dx) || !std::isfinite(dy) ||
        std::abs(x) > 32768 || std::abs(y) > 32768 ||
        after.hasAppearanceFlip() || !after.address.isEmpty() || !after.text.isEmpty() ||
        !after.extensions.isEmpty() || actual.toJson() != writable.toJson() || !channel.isValid() ||
        channel.alpha() != 255 || channel.name() != actual.channelColor) {
        return fail(error, QStringLiteral("数据群组的原厂源目前支持改名、移动、修改活动本地地址、曲线颜色和线型。"));
    }
    if (!actual.validate(error) || !actual.validateAddresses({}, error)) {
        return false;
    }
    // Keep dormant descriptors and their original null/empty strings byte-identical.
    for (index = 0; index < 4; ++index) {
        if (newValues[index] == oldValues[index]) {
            continue;
        }
        number = newValues[index].mid(2).toUInt(&ok, 10);
        if (!ok || number > 4095U || newValues[index] != families[index] + QString::number(number)) {
            return fail(error, QStringLiteral("数据群组仅能写回规范的本地 LB/LW 寄存器。"));
        }
        updates.address(paths[index], newValues[index]);
    }
    // Both native fixtures bind the visible PenLine0 and the channel descriptor to the same style and color.
    if (actual.lineStyle != before.dataGroup.lineStyle) {
        updates.set(body + QStringLiteral("channel[0].1"), actual.lineStyle + 1);
        updates.set(pen + QStringLiteral("7"), actual.lineStyle + 1);
    }
    if (actual.channelColor != before.dataGroup.channelColor) {
        updates.set(body + QStringLiteral("channel[0].0"), channel);
        updates.set(pen + QStringLiteral("2"), channel);
    }
    if (before.name != after.name) {
        updates.set(prefix + QStringLiteral("group.metadata-name"), after.name);
    }
    if (dx || dy) {
        for (auto it = document.values.lowerBound(root); it != document.values.end() && it.key().startsWith(root); ++it) {
            key = it.key();
            if (key.endsWith(QStringLiteral(".rectangle.9")) || key.endsWith(QStringLiteral(".text.tail.10")) ||
                key.endsWith(QStringLiteral(".stroke.3"))) {
                delta = dx;
            } else if (key.endsWith(QStringLiteral(".rectangle.10")) || key.endsWith(QStringLiteral(".text.tail.11")) ||
                       key.endsWith(QStringLiteral(".stroke.4"))) {
                delta = dy;
            } else {
                continue;
            }
            if (delta) {
                updates.set(key, it.value().value.toDouble() + delta);
            }
        }
    }
    if (!updates.error.isEmpty()) {
        return fail(error, updates.error);
    }
    *output = updates.render(document.values.value(prefix + QStringLiteral("type")).start,
                             document.values.value(prefix + QStringLiteral("z")).start);
    return !output->isEmpty() || fail(error, updates.error);
}
