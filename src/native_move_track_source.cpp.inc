//20261130-4 add: Preserve the original V122 silver-ball mover and its constant-range draft.

/******************************************************************************
 * Function Name   : validNativeMoveTrackScalars
 * Description     : Validate the local movement parameters carried by the native constant-range record.
 * Input Parameters: typed move-track properties
 * Return Value    : True for the witnessed direction/distance bounds and ordered U16 limits.
 * Date            : 2026.11.30
 ******************************************************************************/
static bool validNativeMoveTrackScalars(const MoveTrackProperties &track) //20261130-4 add
{
    bool minimumOk, maximumOk;
    const u32 minimum = track.minimum.toUInt(&minimumOk, 10);
    const u32 maximum = track.maximum.toUInt(&maximumOk, 10);

    return !track.dynamicRange && track.distance >= 0 && track.distance <= 900 &&
           track.direction >= 0 && track.direction <= 3 && minimumOk && maximumOk &&
           minimum < maximum && maximum <= 65535U && track.minimum == QString::number(minimum) &&
           track.maximum == QString::number(maximum);
}

/******************************************************************************
 * Function Name   : sourceMoveTrackControl
 * Description     : Map the verified silver-ball mover and retain its original two-child construction.
 * Input Parameters: source document, root path, object index, typed result, diagnostic
 * Return Value    : True for the local V122 constant-range profile.
 * Date            : 2026.11.30
 ******************************************************************************/
static bool sourceMoveTrackControl(const SourceDocument &document, const QString &prefix, int index,
                                   HmiObject *output, QString *error) //20261130-4 add
{
    constexpr int width = 200;
    constexpr int height = 100;
    const QString body = prefix + QStringLiteral("private.");
    const QString rect = prefix + QStringLiteral("child[0].rectangle.");
    const QString sprite = prefix + QStringLiteral("child[1].pixmap.");
    const QString image = QStringLiteral(":/btn/images/gray.kvg");
    const QColor transparent(Qt::transparent), invisibleGray(192, 192, 192, 0);
    const auto field = [&](const QString &path, const char *key) {
        return document.value(path + QLatin1String(key));
    };
    const auto option = [&](const char *key) { return field(body, key); };
    const double x = field(sprite, "2").toDouble();
    const double y = field(sprite, "3").toDouble();
    const double rectX = field(rect, "0").toDouble(), rectY = field(rect, "1").toDouble();
    const double rectOriginX = field(rect, "9").toDouble(), rectOriginY = field(rect, "10").toDouble();
    const bool localRectangle = rectX == 0 && rectY == 0 && rectOriginX == x && rectOriginY == y;
    const bool sceneRectangle = rectX == x && rectY == y && rectOriginX == 0 && rectOriginY == 0;
    HmiObject object;
    QString dormantMinimum, dormantMaximum;

    object.moveTrack.distance = option("2").toInt();
    object.moveTrack.direction = option("3").toInt();
    object.moveTrack.minimum = option("5").toString();
    object.moveTrack.maximum = option("7").toString();
    if (!output || document.value(QStringLiteral("header.1")).toInt() != 122 ||
        field(prefix, "type").toInt() != 50 || field(prefix, "children.count").toInt() != 2 ||
        !std::isfinite(x) || !std::isfinite(y) || std::abs(x) > 32768 || std::abs(y) > 32768 ||
        std::trunc(x) != x || std::trunc(y) != y ||
        field(prefix, "common.visibility.0").toInt() != 0 || field(prefix, "common.touch.0").toInt() != 0 ||
        field(prefix, "common.58.2").toInt() != 0 || field(prefix, "common.118.1").toInt() != 0 ||
        option("4").toInt() != 0 || option("9").toInt() != 1 || option("10").toString() != image ||
        option("11").toInt() != 2 || !validNativeMoveTrackScalars(object.moveTrack) ||
        !sourceDataGroupAddress(document, body + QStringLiteral("1"), true, object.moveTrack.address) ||
        option("0").toString() != object.moveTrack.address ||
        !sourceDataGroupAddress(document, body + QStringLiteral("6"), false, dormantMinimum) ||
        !sourceDataGroupAddress(document, body + QStringLiteral("8"), false, dormantMaximum) ||
        dormantMinimum != QStringLiteral("LB0") || dormantMaximum != QStringLiteral("LB0")) {
        return fail(error, QStringLiteral("移动轨迹当前支持原厂 V122 银球、本地 LW、常量范围及关闭权限和通知。"));
    }
    // Native saves use either a translated local rectangle or an absolute rectangle with an origin of zero.
    if (field(prefix, "child[0].type").toInt() != 0x1000f || field(prefix, "child[1].type").toInt() != 13 ||
        (!localRectangle && !sceneRectangle) || field(rect, "2").toDouble() != rectX + width ||
        field(rect, "3").toDouble() != rectY + height ||
        field(rect, "4").value<QColor>() != transparent || field(rect, "6").value<QColor>() != invisibleGray ||
        field(rect, "7").value<QColor>() != transparent || field(rect, "8").toInt() != 1 ||
        field(rect, "11").toInt() != 0 || field(rect, "labels.count").toInt() != 0 ||
        field(sprite, "0").toString() != image || field(sprite, "1").toDouble() != 0 ||
        field(sprite, "4").toDouble() != width || field(sprite, "5").toDouble() != height ||
        field(sprite, "6").toDouble() != x || field(sprite, "7").toDouble() != y ||
        field(sprite, "8").toInt() != 1 || field(sprite, "labels.count").toInt() != 0 ||
        field(sprite, "1c").toInt() != 1) {
        return fail(error, QStringLiteral("移动轨迹的透明矩形和银球图元须符合原厂 200×100 预览。"));
    }
    object.id = QStringLiteral("native-move-track-%1").arg(index);
    object.type = QStringLiteral("track");
    object.name = field(prefix, "group.metadata-name").toString();
    if (object.name.isEmpty()) {
        object.name = QStringLiteral("移动轨迹%1").arg(index + 1);
    }
    object.geometry = QRect(int(x), int(y), width, height);
    *output = object;
    return true;
}

/******************************************************************************
 * Function Name   : writeSourceMoveTrackControl
 * Description     : Replace supported mover fields and synchronize original preview coordinates.
 * Input Parameters: original and edited objects, parsed source, root path, body output, diagnostic
 * Return Value    : True without modifying unrelated serialized fields.
 * Date            : 2026.11.30
 ******************************************************************************/
static bool writeSourceMoveTrackControl(const HmiObject &before, const HmiObject &after,
                                        const SourceDocument &document, const QString &prefix,
                                        QByteArray *output, QString *error) //20261130-4 add
{
    const QString body = prefix + QStringLiteral("private.");
    const QString rect = prefix + QStringLiteral("child[0].rectangle.");
    const QString sprite = prefix + QStringLiteral("child[1].pixmap.");
    const QString address = after.moveTrack.address;
    const int x = after.geometry.x(), y = after.geometry.y();
    const bool absoluteRectangle = document.value(rect + QStringLiteral("9")).toDouble() == 0 &&
                                   document.value(rect + QStringLiteral("10")).toDouble() == 0 &&
                                   (before.geometry.x() != 0 || before.geometry.y() != 0);
    MoveTrackProperties expected = before.moveTrack;
    SourceUpdates updates(document);
    QByteArray encoded;
    u32 number;
    bool ok;

    number = address.mid(2).toUInt(&ok, 10);
    expected.address = address;
    expected.distance = after.moveTrack.distance;
    expected.direction = after.moveTrack.direction;
    expected.minimum = after.moveTrack.minimum;
    expected.maximum = after.moveTrack.maximum;
    if (!output || before.type != QStringLiteral("track") || after.type != before.type ||
        before.geometry.size() != after.geometry.size() || !after.subpixelOffset.isNull() ||
        x < -32768 || x > 32768 || y < -32768 || y > 32768 || after.hasAppearanceFlip() ||
        !after.address.isEmpty() || !after.text.isEmpty() || !after.extensions.isEmpty() ||
        !ok || number > 4095U || address != QStringLiteral("LW") + QString::number(number) ||
        !validNativeMoveTrackScalars(after.moveTrack) || expected.toJson() != after.moveTrack.toJson()) {
        return fail(error, QStringLiteral("移动轨迹 SM 当前支持改名、整数移动、本地 LW、方向、距离及常量范围。"));
    }
    if (before.moveTrack.address != address) {
        updates.set(body + QStringLiteral("0"), address);
        updates.address(body + QStringLiteral("1"), address);
    }
    if (before.moveTrack.distance != expected.distance) {
        updates.set(body + QStringLiteral("2"), expected.distance);
    }
    if (before.moveTrack.direction != expected.direction) {
        updates.set(body + QStringLiteral("3"), expected.direction);
    }
    if (before.moveTrack.minimum != expected.minimum) {
        updates.set(body + QStringLiteral("5"), expected.minimum);
    }
    if (before.moveTrack.maximum != expected.maximum) {
        updates.set(body + QStringLiteral("7"), expected.maximum);
    }
    if (before.name != after.name) {
        updates.set(prefix + QStringLiteral("group.metadata-name"), after.name);
    }
    if (before.geometry.topLeft() != after.geometry.topLeft()) {
        if (absoluteRectangle) {
            updates.set(rect + QStringLiteral("0"), double(x));
            updates.set(rect + QStringLiteral("1"), double(y));
            updates.set(rect + QStringLiteral("2"), double(x + after.geometry.width()));
            updates.set(rect + QStringLiteral("3"), double(y + after.geometry.height()));
        } else {
            updates.set(rect + QStringLiteral("9"), double(x));
            updates.set(rect + QStringLiteral("10"), double(y));
        }
        updates.set(sprite + QStringLiteral("2"), double(x));
        updates.set(sprite + QStringLiteral("3"), double(y));
        updates.set(sprite + QStringLiteral("6"), double(x));
        updates.set(sprite + QStringLiteral("7"), double(y));
    }
    encoded = updates.render(document.values.value(prefix + QStringLiteral("type")).start,
                             document.values.value(prefix + QStringLiteral("z")).start);
    if (encoded.isEmpty()) {
        return fail(error, updates.error);
    }
    *output = std::move(encoded);
    return true;
}
