//20261130-2 add: Map the witnessed V122 two-row local word dropdown and preserve its preview geometry.

/******************************************************************************
 * Function Name   : validNativeDropdownRows
 * Description     : Check the two saved U16 rows represented by the native defaults.
 * Input Parameters: ordered dropdown entries
 * Return Value    : True for canonical U16 text and a label accepted by the native editor.
 * Date            : 2026.11.30
 ******************************************************************************/
static bool validNativeDropdownRows(const QVector<DropdownEntry> &entries) //20261130-2 add
{
    DropdownEntry entry;
    u32 number;
    bool ok;

    if (entries.size() != 2) {
        return false;
    }
    Q_FOREACH (entry, entries) {
        number = entry.value.toUInt(&ok, 10);
        if (!ok || number > 65535U || entry.value != QString::number(number) ||
            entry.label.size() > 15 || entry.label.contains(QChar(u'\0'))) {
            return false;
        }
    }
    return true;
}

/******************************************************************************
 * Function Name   : sourceDropdownControl
 * Description     : Read the default native construction and its two local U16 choice rows.
 * Input Parameters: source document, root path, object index, typed result, diagnostic
 * Return Value    : True after validating the retained source and populating the editable object.
 * Date            : 2026.11.30
 ******************************************************************************/
static bool sourceDropdownControl(const SourceDocument &document, const QString &prefix, int index,
                                  HmiObject *output, QString *error) //20261130-2 add
{
    constexpr int width = 200;
    constexpr int height = 100;
    constexpr int rowCount = 2;
    constexpr double tolerance = 1e-9;
    constexpr int edges[][4] = {{0, 0, width, 0}, {0, 0, 0, height},
                                {width, 0, width, height}, {0, height, width, height}};
    constexpr double arrowX[] = {157.40740740740742, 177.77777777777777, 198.14814814814815,
                                 157.40740740740742};
    constexpr double arrowY[] = {100.0 / 9.0, 50.0, 100.0 / 9.0, 100.0 / 9.0};
    const QString body = prefix + QStringLiteral("private.");
    const QString frame = prefix + QStringLiteral("child[4].rectangle.");
    const QString back = prefix + QStringLiteral("child[5].rectangle.");
    const QString arrow = prefix + QStringLiteral("child[6].");
    const QColor outline(127, 157, 185), fill(100, 100, 100), arrowFill(204, 204, 204);
    const QColor white(Qt::white), black(Qt::black);
    const double x = document.value(frame + QStringLiteral("9")).toDouble();
    const double y = document.value(frame + QStringLiteral("10")).toDouble();
    HmiObject object;
    QString row, edge, point;
    int slot;
    const auto field = [&](const char *name) { return document.value(body + QLatin1String(name)); };
    const auto scalar = [&](const QString &path, const char *key) {
        return document.value(path + QLatin1String(key));
    };

    // The private options describe one local U16 word carrier and a downward default popup.
    if (!output || document.value(QStringLiteral("header.1")).toInt() != 122 ||
        scalar(prefix, "type").toInt() != 39 || scalar(prefix, "children.count").toInt() != 7 ||
        !std::isfinite(x) || !std::isfinite(y) || std::abs(x) > 32768 || std::abs(y) > 32768 ||
        std::trunc(x) != x || std::trunc(y) != y ||
        scalar(prefix, "common.visibility.0").toInt() != 0 || scalar(prefix, "common.touch.0").toInt() != 0 ||
        scalar(prefix, "common.58.2").toInt() != 0 || scalar(prefix, "common.118.1").toInt() != 0 ||
        field("0").toInt() != rowCount || field("1").toInt() != 0 ||
        field("3").value<QColor>() != fill || field("4").value<QColor>() != white ||
        field("5").toInt() != 0 || field("6").toInt() != 0 || field("7").toInt() != 0 ||
        !field("8").toString().isEmpty() || field("9").toInt() != 1 ||
        field("10").toInt() != 2 || field("11").toInt() != 16 ||
        field("12").value<QColor>() != white || field("items.count").toInt() != rowCount ||
        !sourceDataGroupAddress(document, body + QStringLiteral("2"), true, object.dropdown.address)) {
        return fail(error, QStringLiteral("下拉框当前支持原厂 V122 默认外观、向下展开、两个项目及无活动权限的本地 U16 字地址。"));
    }
    for (slot = 0; slot < 4; ++slot) {
        edge = prefix + QStringLiteral("child[%1].").arg(slot);
        if (scalar(edge, "type").toInt() != 0x10011 || scalar(edge, "path.count").toInt() != 2 ||
            scalar(edge, "element[0].0").toInt() != 0 || scalar(edge, "element[1].0").toInt() != 1 ||
            scalar(edge, "element[0].1").toDouble() != edges[slot][0] ||
            scalar(edge, "element[0].2").toDouble() != edges[slot][1] ||
            scalar(edge, "element[1].1").toDouble() != edges[slot][2] ||
            scalar(edge, "element[1].2").toDouble() != edges[slot][3] ||
            scalar(edge, "stroke.2").value<QColor>() != outline ||
            scalar(edge, "stroke.3").toDouble() != x || scalar(edge, "stroke.4").toDouble() != y ||
            scalar(edge, "stroke.7").toInt() != 1 || scalar(edge, "stroke.labels.count").toInt() != 0) {
            return fail(error, QStringLiteral("下拉框的边框线与原厂默认 200×100 预览不同。"));
        }
    }
    // The rectangle positions and polygon position all share the device control's top-left.
    if (scalar(prefix, "child[4].type").toInt() != 0x1000f ||
        scalar(prefix, "child[5].type").toInt() != 0x1000f || scalar(arrow, "type").toInt() != 0x10012 ||
        scalar(frame, "13").toString() != QStringLiteral("mFrameRect") ||
        scalar(back, "13").toString() != QStringLiteral("mBackRect") ||
        scalar(arrow, "polygon.name").toString() != QStringLiteral("mLine") ||
        scalar(frame, "0").toDouble() != 0 || scalar(frame, "1").toDouble() != 0 ||
        scalar(frame, "2").toDouble() != width || scalar(frame, "3").toDouble() != height ||
        scalar(frame, "4").value<QColor>() != outline || scalar(frame, "6").value<QColor>() != fill ||
        scalar(frame, "8").toInt() != 1 || scalar(frame, "11").toInt() != 1 ||
        !(std::abs(scalar(back, "0").toDouble() - 7.0 * width / 9.0) < tolerance) ||
        scalar(back, "1").toDouble() != 0 || scalar(back, "2").toDouble() != width ||
        scalar(back, "3").toDouble() != height || scalar(back, "4").value<QColor>() != black ||
        scalar(back, "6").value<QColor>() != arrowFill || scalar(back, "8").toInt() != 1 ||
        scalar(back, "9").toDouble() != x || scalar(back, "10").toDouble() != y ||
        scalar(back, "11").toInt() != 0 || scalar(frame, "labels.count").toInt() != 0 ||
        scalar(back, "labels.count").toInt() != 0 || scalar(arrow, "polygon.points.count").toInt() != 4 ||
        scalar(arrow, "polygon.style.3").value<QColor>() != black ||
        scalar(arrow, "polygon.style.4").value<QColor>() != black ||
        scalar(arrow, "polygon.style.5").value<QColor>() != white ||
        scalar(arrow, "polygon.style.6").toInt() != 1 ||
        scalar(arrow, "polygon.style.7").toDouble() != x || scalar(arrow, "polygon.style.8").toDouble() != y ||
        scalar(arrow, "polygon.labels.count").toInt() != 0) {
        return fail(error, QStringLiteral("下拉框填充或箭头图元不符合原厂默认预览。"));
    }
    for (slot = 0; slot < 4; ++slot) {
        point = arrow + QStringLiteral("point[%1].").arg(slot);
        if (!(std::abs(scalar(point, "0").toDouble() - arrowX[slot]) < tolerance) ||
            !(std::abs(scalar(point, "1").toDouble() - arrowY[slot]) < tolerance)) {
            return fail(error, QStringLiteral("下拉框箭头坐标不符合原厂默认比例。"));
        }
    }

    object.dropdown.entries.clear();
    for (slot = 0; slot < rowCount; ++slot) {
        row = QStringLiteral("items[%1].").arg(slot);
        if (document.value(body + row + QLatin1Char('0')).toInt() != slot) {
            return fail(error, QStringLiteral("下拉框项目 ID 与项目顺序不一致。"));
        }
        object.dropdown.entries.append({document.value(body + row + QLatin1Char('1')).toString(),
                                        document.value(body + row + QLatin1Char('2')).toString()});
    }
    if (!validNativeDropdownRows(object.dropdown.entries)) {
        return fail(error, QStringLiteral("下拉框原厂项目数据或文字超出已核实的格式。"));
    }
    object.id = QStringLiteral("native-dropdown-%1").arg(index);
    object.type = QStringLiteral("dropdown");
    object.name = scalar(prefix, "group.metadata-name").toString();
    if (object.name.isEmpty()) {
        object.name = QStringLiteral("下拉框%1").arg(index + 1);
    }
    object.geometry = QRect(int(x), int(y), width, height);
    *output = object;
    return true;
}

/******************************************************************************
 * Function Name   : writeSourceDropdownControl
 * Description     : Patch retained position, name, local word address and row contents.
 * Input Parameters: original and edited objects, parsed source, root path, body output, diagnostic
 * Return Value    : True after writing the edited body with untouched opaque fields preserved.
 * Date            : 2026.11.30
 ******************************************************************************/
static bool writeSourceDropdownControl(const HmiObject &before, const HmiObject &after,
                                       const SourceDocument &document, const QString &prefix,
                                       QByteArray *output, QString *error) //20261130-2 add
{
    const QString body = prefix + QStringLiteral("private.");
    const QString address = after.dropdown.address;
    const int x = after.geometry.x(), y = after.geometry.y();
    DropdownProperties expected = before.dropdown;
    SourceUpdates updates(document);
    QString child, row;
    QByteArray encoded;
    u32 number;
    int slot;
    bool ok;

    number = address.mid(2).toUInt(&ok, 10);
    expected.address = address;
    expected.entries = after.dropdown.entries;
    if (!output || before.type != QStringLiteral("dropdown") || after.type != before.type ||
        before.geometry.size() != after.geometry.size() || !after.subpixelOffset.isNull() ||
        x < -32768 || x > 32768 || y < -32768 || y > 32768 || after.hasAppearanceFlip() ||
        !after.address.isEmpty() || !after.text.isEmpty() || !after.extensions.isEmpty() ||
        !ok || number > 4095U || address != QStringLiteral("LW") + QString::number(number) ||
        before.dropdown.entries.size() != after.dropdown.entries.size() ||
        !validNativeDropdownRows(after.dropdown.entries) || expected.toJson() != after.dropdown.toJson()) {
        return fail(error, QStringLiteral("下拉框 SM 当前支持改名、整数位置、本地 LW 地址及两个 U16 项目的值与文字。"));
    }
    if (before.dropdown.address != address) {
        updates.address(body + QStringLiteral("2"), address);
    }
    if (before.name != after.name) {
        updates.set(prefix + QStringLiteral("group.metadata-name"), after.name);
    }
    for (slot = 0; slot < after.dropdown.entries.size(); ++slot) {
        row = body + QStringLiteral("items[%1].").arg(slot);
        if (before.dropdown.entries.at(slot).value != after.dropdown.entries.at(slot).value) {
            updates.set(row + QLatin1Char('1'), after.dropdown.entries.at(slot).value);
        }
        if (before.dropdown.entries.at(slot).label != after.dropdown.entries.at(slot).label) {
            updates.set(row + QLatin1Char('2'), after.dropdown.entries.at(slot).label);
        }
    }
    if (before.geometry.topLeft() != after.geometry.topLeft()) {
        for (slot = 0; slot < 4; ++slot) {
            child = prefix + QStringLiteral("child[%1].stroke.").arg(slot);
            updates.set(child + QLatin1Char('3'), double(x));
            updates.set(child + QLatin1Char('4'), double(y));
        }
        for (slot = 4; slot < 6; ++slot) {
            child = prefix + QStringLiteral("child[%1].rectangle.").arg(slot);
            updates.set(child + QLatin1Char('9'), double(x));
            updates.set(child + QStringLiteral("10"), double(y));
        }
        child = prefix + QStringLiteral("child[6].polygon.style.");
        updates.set(child + QLatin1Char('7'), double(x));
        updates.set(child + QLatin1Char('8'), double(y));
    }
    encoded = updates.render(document.values.value(prefix + QStringLiteral("type")).start,
                             document.values.value(prefix + QStringLiteral("z")).start);
    if (encoded.isEmpty()) {
        return fail(error, updates.error);
    }
    *output = std::move(encoded);
    return true;
}
