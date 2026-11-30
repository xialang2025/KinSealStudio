//20261130-3 add: Retain the default V122 numeric wheel's inactive items and cached preview.

/******************************************************************************
 * Function Name   : sourceWheelControl
 * Description     : Read the default numeric wheel and its editable local word settings.
 * Input Parameters: source document, root path, object index, typed result, diagnostic
 * Return Value    : True when the numerical mode and default preview are verified.
 * Date            : 2026.11.30
 ******************************************************************************/
static bool sourceWheelControl(const SourceDocument &document, const QString &prefix, int index,
                               HmiObject *output, QString *error) //20261130-3 add
{
    constexpr int width = 200;
    constexpr int height = 100;
    constexpr int rows = 3;
    constexpr int textOffsets[] = {11, 38, 73};
    const QString body = prefix + QStringLiteral("private.");
    const QString rect = prefix + QStringLiteral("child[0].rectangle.");
    const QColor blue(85, 170, 255), white(Qt::white), black(Qt::black);
    const double x = document.value(rect + QStringLiteral("9")).toDouble();
    const double y = document.value(rect + QStringLiteral("10")).toDouble();
    HmiObject object;
    QString item, child;
    int row, textPixels, rollover;
    const auto field = [&](const QString &path, const char *key) {
        return document.value(path + QLatin1String(key));
    };
    const auto head = [&](const char *key) { return field(body + QStringLiteral("head."), key); };
    const auto tail = [&](const char *key) { return field(body + QStringLiteral("tail."), key); };

    // In numeric mode the three preview labels are independent of sensitivity and rollover.
    object.wheel.sensitivity = head("2").toInt();
    rollover = head("1").toInt();
    object.wheel.rollover = rollover != 0;
    if (!output || document.value(QStringLiteral("header.1")).toInt() != 122 ||
        field(prefix, "type").toInt() != 51 || field(prefix, "children.count").toInt() != 4 ||
        !std::isfinite(x) || !std::isfinite(y) || std::abs(x) > 32768 || std::abs(y) > 32768 ||
        std::trunc(x) != x || std::trunc(y) != y ||
        field(prefix, "common.visibility.0").toInt() != 0 || field(prefix, "common.touch.0").toInt() != 0 ||
        field(prefix, "common.58.2").toInt() != 0 || field(prefix, "common.118.1").toInt() != 0 ||
        head("0").toInt() != 1 || (rollover != 0 && rollover != 1) ||
        object.wheel.sensitivity < 1 || object.wheel.sensitivity > 99 ||
        head("3").toInt() != rows || head("4").toInt() != 3 ||
        !sourceDataGroupAddress(document, body + QStringLiteral("head.6"), true, object.wheel.address) ||
        head("5").toString() != object.wheel.address || head("7").toString() != object.wheel.maximum ||
        head("8").toString() != object.wheel.minimum || head("9").toString() != QStringLiteral("50") ||
        head("10").toString() != object.wheel.step ||
        !head("13").toString().isEmpty() || !head("21").toString().isEmpty() ||
        head("16").toString() != QStringLiteral("0+0+0") || head("23").toInt() != 255 ||
        head("25").toString() != QStringLiteral("85+170+255") || !head("26").toString().isEmpty() ||
        head("27").toString() != QStringLiteral("255+255+255") ||
        !tail("0").toString().isEmpty() || tail("5").toInt() != 1 ||
        tail("6").toInt() != object.wheel.highFontSize || tail("7").toInt() != object.wheel.lowFontSize ||
        !tail("8").toString().isEmpty() || !tail("9").toString().isEmpty() ||
        field(body, "items.count").toInt() != 6) {
        return fail(error, QStringLiteral("滚轮当前支持原厂 V122 默认三行本地数值模式、常量范围及关闭权限的预览。"));
    }
    // The six inactive item slots retain their original scalars. None selects an image or label.
    for (row = 0; row < 6; ++row) {
        item = body + QStringLiteral("items[%1].").arg(row);
        if (!field(item, "0").toString().isEmpty() || !field(item, "1").toString().isEmpty()) {
            return fail(error, QStringLiteral("滚轮项目中包含尚未验证的文本或图像。"));
        }
    }
    if (field(prefix, "child[0].type").toInt() != 0x1000f ||
        field(rect, "13").toString() != QStringLiteral("mFramRect") ||
        field(rect, "0").toDouble() != 0 || field(rect, "1").toDouble() != 0 ||
        field(rect, "2").toDouble() != width || field(rect, "3").toDouble() != height ||
        field(rect, "4").value<QColor>() != black || field(rect, "6").value<QColor>() != blue ||
        field(rect, "7").value<QColor>() != black || field(rect, "8").toInt() != 1 ||
        field(rect, "11").toInt() != 0 || field(rect, "labels.count").toInt() != 0) {
        return fail(error, QStringLiteral("滚轮的背景图元不符合原厂默认 200×100 预览。"));
    }
    for (row = 0; row < rows; ++row) {
        child = prefix + QStringLiteral("child[%1].").arg(row + 1);
        textPixels = row == 1 ? object.wheel.highFontSize : object.wheel.lowFontSize;
        if (field(child, "type").toInt() != 0x10016 ||
            field(child, "font.family").toString() != QStringLiteral("宋体") ||
            field(child, "font.tail.1").toInt() != textPixels ||
            field(child, "text.head.0").toDouble() != 0 ||
            field(child, "text.head.1").toDouble() != textOffsets[row] ||
            field(child, "text.head.2").toDouble() != width ||
            field(child, "text.head.3").toDouble() != textPixels ||
            field(child, "text.head.4").toString() != QString::number(49 + row) ||
            field(child, "text.tail.0").value<QColor>() != (row == 1 ? white : black) ||
            field(child, "text.tail.3").toInt() != 5 || field(child, "text.tail.5").toInt() != 0 ||
            field(child, "text.tail.8").toString() != QStringLiteral("Txt%1").arg(row) ||
            field(child, "text.tail.10").toDouble() != x || field(child, "text.tail.11").toDouble() != y ||
            field(child, "text.labels.count").toInt() != 0) {
            return fail(error, QStringLiteral("滚轮原厂数字预览与默认三行排布不同。"));
        }
    }
    object.id = QStringLiteral("native-wheel-%1").arg(index);
    object.type = QStringLiteral("wheel");
    object.name = field(prefix, "group.metadata-name").toString();
    if (object.name.isEmpty()) {
        object.name = QStringLiteral("滚轮%1").arg(index + 1);
    }
    object.geometry = QRect(int(x), int(y), width, height);
    *output = object;
    return true;
}

/******************************************************************************
 * Function Name   : writeSourceWheelControl
 * Description     : Update the native wheel's local address, position and verified numeric settings.
 * Input Parameters: original and edited objects, parsed source, root path, body output, diagnostic
 * Return Value    : True when all unaffected fields remain byte-identical.
 * Date            : 2026.11.30
 ******************************************************************************/
static bool writeSourceWheelControl(const HmiObject &before, const HmiObject &after,
                                    const SourceDocument &document, const QString &prefix,
                                    QByteArray *output, QString *error) //20261130-3 add
{
    const QString body = prefix + QStringLiteral("private.head.");
    const QString address = after.wheel.address;
    const int x = after.geometry.x(), y = after.geometry.y();
    WheelProperties expected = before.wheel;
    SourceUpdates updates(document);
    QString child;
    QByteArray encoded;
    u32 number;
    int row;
    bool ok;

    number = address.mid(2).toUInt(&ok, 10);
    expected.address = address;
    expected.rollover = after.wheel.rollover;
    expected.sensitivity = after.wheel.sensitivity;
    if (!output || before.type != QStringLiteral("wheel") || after.type != before.type ||
        before.geometry.size() != after.geometry.size() || !after.subpixelOffset.isNull() ||
        x < -32768 || x > 32768 || y < -32768 || y > 32768 || after.hasAppearanceFlip() ||
        !after.address.isEmpty() || !after.text.isEmpty() || !after.extensions.isEmpty() ||
        !ok || number > 4095U || address != QStringLiteral("LW") + QString::number(number) ||
        expected.sensitivity < 1 || expected.sensitivity > 99 || expected.toJson() != after.wheel.toJson()) {
        return fail(error, QStringLiteral("滚轮 SM 当前支持默认样式下的改名、整数位置、本地 LW、绕回和灵敏度。"));
    }
    if (before.wheel.address != address) {
        updates.set(body + QStringLiteral("5"), address);
        updates.address(body + QStringLiteral("6"), address);
    }
    if (before.wheel.rollover != expected.rollover) {
        updates.set(body + QStringLiteral("1"), expected.rollover ? 1 : 0);
    }
    if (before.wheel.sensitivity != expected.sensitivity) {
        updates.set(body + QStringLiteral("2"), expected.sensitivity);
    }
    if (before.name != after.name) {
        updates.set(prefix + QStringLiteral("group.metadata-name"), after.name);
    }
    if (before.geometry.topLeft() != after.geometry.topLeft()) {
        updates.set(prefix + QStringLiteral("child[0].rectangle.9"), double(x));
        updates.set(prefix + QStringLiteral("child[0].rectangle.10"), double(y));
        for (row = 1; row <= 3; ++row) {
            child = prefix + QStringLiteral("child[%1].text.tail.").arg(row);
            updates.set(child + QStringLiteral("10"), double(x));
            updates.set(child + QStringLiteral("11"), double(y));
        }
    }
    encoded = updates.render(document.values.value(prefix + QStringLiteral("type")).start,
                             document.values.value(prefix + QStringLiteral("z")).start);
    if (encoded.isEmpty()) {
        return fail(error, updates.error);
    }
    *output = std::move(encoded);
    return true;
}
