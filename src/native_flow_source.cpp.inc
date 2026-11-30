//20261130-1 add: V122 local horizontal flow-block source projection.

/******************************************************************************
 * Function Name   : sourceFlowBlockControl
 * Description     : Restore the verified three-block flow layout and its local trigger.
 * Input Parameters: parsed source, object prefix and index, output object, diagnostic
 * Return Value    : True for the witnessed default horizontal layout and a canonical LB address.
 * Date            : 2026.11.30
 ******************************************************************************/
static bool sourceFlowBlockControl(const SourceDocument &document, const QString &prefix, int index,
                                   HmiObject *output, QString *error) //20261130-1 add
{
    constexpr int phaseCount = 3;
    constexpr int rectangleCount = 9;
    constexpr int width = 200;
    constexpr int height = 100;
    constexpr int insetY = 50;
    constexpr double tolerance = 1e-10;
    const QString body = prefix + QStringLiteral("private.");
    const QString first = prefix + QStringLiteral("child[0].rectangle.");
    const double x = document.value(first + QStringLiteral("9")).toDouble();
    const double y = document.value(first + QStringLiteral("10")).toDouble() + insetY;
    const QColor white(Qt::white), red(Qt::red), black(Qt::black);
    HmiObject object;
    QString child;
    constexpr int extraSlots[] = {0, 14, 15, 16, 17, 23, 24};
    int slotIndex, rectangleIndex;
    const auto privateField = [&](int slot) { return document.value(body + QString::number(slot)); };
    const auto rectangleField = [&](int slot) { return document.value(child + QString::number(slot)); };

    // The native middle speed uses value 4. The projection keeps the editor's middle-speed index.
    if (!output || document.value(QStringLiteral("header.1")).toInt() != 122 ||
        document.value(prefix + QStringLiteral("type")).toInt() != 21 ||
        document.value(prefix + QStringLiteral("children.count")).toInt() != rectangleCount ||
        !std::isfinite(x) || !std::isfinite(y) || std::abs(x) > 32768 || std::abs(y) > 32768 ||
        std::trunc(x) != x || std::trunc(y) != y ||
        document.value(prefix + QStringLiteral("common.visibility.0")).toInt() != 0 ||
        document.value(prefix + QStringLiteral("common.touch.0")).toInt() != 0 ||
        document.value(prefix + QStringLiteral("common.58.2")).toInt() != 0 ||
        document.value(prefix + QStringLiteral("common.118.1")).toInt() != 0 ||
        privateField(1).toInt() != 4 || privateField(2).toInt() != 0 ||
        static_cast<u32>(privateField(3).toInt()) != 0xff000000U || privateField(4).toInt() != 1 ||
        privateField(5).toInt() != 5 || privateField(12).toInt() != phaseCount ||
        privateField(20).toString() != QStringLiteral("向左") || privateField(22).toInt() != 1) {
        return fail(error, QStringLiteral("流动块当前支持 V122 默认横向向左、三块、中速、无边线及关闭权限。"));
    }
    for (slotIndex = 0; slotIndex < int(sizeof(extraSlots) / sizeof(extraSlots[0])); ++slotIndex) {
        if (privateField(extraSlots[slotIndex]).toInt() != 0) {
            return fail(error, QStringLiteral("流动块存在未核实的附加源设置。"));
        }
    }
    if (!privateField(6).toString().isEmpty() || !privateField(7).toString().isEmpty() ||
        !privateField(18).toString().isEmpty() ||
        privateField(8).toString() != QStringLiteral("255+255+255") ||
        privateField(9).toString() != QStringLiteral("255+255+255") ||
        privateField(10).toString() != QStringLiteral("255+0+0") ||
        privateField(11).toString() != QStringLiteral("255+255+255") ||
        privateField(13).toString() != QStringLiteral("0+0+0") ||
        !sourceDataGroupAddress(document, body + QStringLiteral("21"), false, object.flowBlock.triggerAddress) ||
        privateField(19).toString() != object.flowBlock.triggerAddress) {
        return fail(error, QStringLiteral("流动块的配色或本地触发位与已核实的原厂记录不符。"));
    }

    // All nine rectangles share a scene origin 50 pixels above the object's visible bounds.
    for (rectangleIndex = 0; rectangleIndex < rectangleCount; ++rectangleIndex) {
        child = prefix + QStringLiteral("child[%1].").arg(rectangleIndex);
        if (document.value(child + QStringLiteral("type")).toInt() != 0x1000f) {
            return fail(error, QStringLiteral("流动块的预览组合需要原厂矩形子图元。"));
        }
        child += QStringLiteral("rectangle.");
        if (!(std::abs(rectangleField(0).toDouble() - double(width) * rectangleIndex / rectangleCount) < tolerance) ||
            rectangleField(1).toDouble() != insetY ||
            !(std::abs(rectangleField(2).toDouble() - double(width) * (rectangleIndex + 1) / rectangleCount) < tolerance) ||
            rectangleField(3).toDouble() != insetY + height ||
            rectangleField(4).value<QColor>() != black || rectangleField(5).toInt() != 0 ||
            rectangleField(6).value<QColor>() != (rectangleIndex % phaseCount == 2 ? white : red) ||
            rectangleField(7).value<QColor>() != white || rectangleField(8).toInt() != 5 ||
            rectangleField(9).toDouble() != x || rectangleField(10).toDouble() != y - insetY ||
            rectangleField(11).toInt() != 0 || rectangleField(12).toInt() != 1 ||
            rectangleField(13).toString() != QStringLiteral("Flow%1").arg(rectangleIndex) ||
            rectangleField(14).toInt() != 0 || rectangleField(15).toInt() != 0 ||
            document.value(child + QStringLiteral("labels.count")).toInt() != 0 ||
            document.value(child + QStringLiteral("1c")).toInt() != 0) {
            return fail(error, QStringLiteral("流动块原厂子图元的几何、渐变或相位顺序不同。"));
        }
    }

    object.id = QStringLiteral("native-flow-%1").arg(index);
    object.type = QStringLiteral("flow");
    object.name = document.value(prefix + QStringLiteral("group.metadata-name")).toString();
    if (object.name.isEmpty()) {
        object.name = QStringLiteral("流动块%1").arg(index + 1);
    }
    object.geometry = QRect(int(x), int(y), width, height);
    *output = object;
    return true;
}

/******************************************************************************
 * Function Name   : writeSourceFlowBlockControl
 * Description     : Update the retained flow object's name, local trigger and shared child origin.
 * Input Parameters: original and edited objects, source document and prefix, encoded body, diagnostic
 * Return Value    : True after a lossless update of verified source fields.
 * Date            : 2026.11.30
 ******************************************************************************/
static bool writeSourceFlowBlockControl(const HmiObject &before, const HmiObject &after,
                                        const SourceDocument &document, const QString &prefix,
                                        QByteArray *output, QString *error) //20261130-1 add
{
    constexpr int insetY = 50;
    const QString body = prefix + QStringLiteral("private.");
    const QString address = after.flowBlock.triggerAddress;
    const int count = document.value(prefix + QStringLiteral("children.count")).toInt();
    const int x = after.geometry.x(), y = after.geometry.y();
    FlowBlockProperties expected = before.flowBlock;
    SourceUpdates updates(document);
    QString child;
    QByteArray encoded;
    u32 number;
    int index;
    bool ok;

    number = address.mid(2).toUInt(&ok, 10);
    expected.triggerAddress = address;
    if (!output || before.type != QStringLiteral("flow") || after.type != before.type ||
        before.geometry.size() != after.geometry.size() || !after.subpixelOffset.isNull() ||
        x < -32768 || x > 32768 || y < -32768 || y > 32768 || after.hasAppearanceFlip() ||
        !after.address.isEmpty() || !after.text.isEmpty() || !after.extensions.isEmpty() ||
        expected.toJson() != after.flowBlock.toJson() || !ok || number > 4095U ||
        address != QStringLiteral("LB") + QString::number(number)) {
        return fail(error, QStringLiteral("流动块 SM 当前支持保留外观并编辑名称、整数位置和本地 LB 触发位。"));
    }
    if (before.flowBlock.triggerAddress != address) {
        updates.set(body + QStringLiteral("19"), address);
        updates.address(body + QStringLiteral("21"), address);
    }
    if (before.name != after.name) {
        updates.set(prefix + QStringLiteral("group.metadata-name"), after.name);
    }
    if (before.geometry.topLeft() != after.geometry.topLeft()) {
        for (index = 0; index < count; ++index) {
            child = prefix + QStringLiteral("child[%1].rectangle.").arg(index);
            updates.set(child + QStringLiteral("9"), double(x));
            updates.set(child + QStringLiteral("10"), double(y - insetY));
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
