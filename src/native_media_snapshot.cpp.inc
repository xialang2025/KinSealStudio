#include <QDataStream>
#include <QColor> //20261128-46 add
#include <QMap>
#include <QRegularExpression>
#include <QSet>
#include <QtEndian>
#include <cmath> //20261128-33 add
#include <algorithm> //20261128-46 add

//20261128-22 add: The original opened path may supply both trailer fields or its directory only.
struct NativeMediaSourceLocation
{
    QString path;
    bool projectFile = false;
};

/******************************************************************************
 * Function Name   : encodeNativeMediaLocation
 * Description     : Encode an offline Windows directory and the optional actual SM filename as Qt 4 strings.
 * Input Parameters: original source location, directory and filename outputs, optional diagnostic
 * Return Value    : True for a validated absolute drive or UNC location.
 * Date            : 2026.11.28
 ******************************************************************************/
static bool encodeNativeMediaLocation(const NativeMediaSourceLocation &location, QByteArray *wire,
                                      QByteArray *filenameWire, QString *error) //20261128-22 change
{
    const QChar slash = QLatin1Char('\\');
    const QRegularExpression reserved(QStringLiteral("^(?:CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])(?:\\..*)?$"),
                                      QRegularExpression::CaseInsensitiveOption);
    QString path = location.path;
    QString rest, canonical, filename;
    QStringList parts;
    QDataStream stream(wire, QIODevice::WriteOnly);
    QDataStream filenameStream(filenameWire, QIODevice::WriteOnly);
    bool drive, unc, valid;

    path.replace(QLatin1Char('/'), slash);
    drive = path.size() >= 3 && ((path[0] >= QLatin1Char('A') && path[0] <= QLatin1Char('Z')) ||
                                 (path[0] >= QLatin1Char('a') && path[0] <= QLatin1Char('z'))) &&
            path[1] == QLatin1Char(':') && path[2] == slash;
    unc = path.startsWith(QStringLiteral("\\\\"));
    rest = path.mid(drive ? 3 : 2);
    while (rest.endsWith(slash)) { rest.chop(1); }
    if (!rest.isEmpty()) { parts = rest.split(slash, Qt::KeepEmptyParts); }
    valid = (drive || (unc && parts.size() >= (location.projectFile ? 3 : 2))) && path.size() < 32767;
    for (const QString &part : std::as_const(parts)) {
        if (part.isEmpty() || part.endsWith(QLatin1Char(' ')) || part.endsWith(QLatin1Char('.')) ||
            reserved.match(part).hasMatch()) { valid = false; }
        for (QChar c : part) {
            if (c.unicode() < 32 || QStringLiteral("<>:\"|?*").contains(c)) { valid = false; }
        }
    }
    if (location.projectFile) {
        if (parts.isEmpty() || path.endsWith(slash) || parts.last().size() <= 3 ||
            !parts.last().endsWith(QStringLiteral(".sm"), Qt::CaseInsensitive)) { valid = false; }
        if (!parts.isEmpty()) { filename = parts.takeLast(); }
    }
    // These are offline path components, including UNC shares without a running server.
    canonical = (drive ? path.left(3) : QStringLiteral("\\\\")) + parts.join(slash);
    if (!location.projectFile && (canonical.endsWith(QStringLiteral(".sm"), Qt::CaseInsensitive) ||
        canonical.endsWith(QStringLiteral(".ksp"), Qt::CaseInsensitive))) { valid = false; }

    if (!valid) {
        if (error != nullptr) { *error = QStringLiteral("原厂路径须为有效的绝对 Windows 盘符或 UNC 路径；打开的工程须含 .sm 文件名。"); }
        return false;
    }
    if (!canonical.endsWith(slash)) { canonical += slash; }
    stream.setVersion(QDataStream::Qt_4_8);
    stream << canonical;
    if (location.projectFile) {
        filenameStream.setVersion(QDataStream::Qt_4_8);
        filenameStream << filename;
    }
    return stream.status() == QDataStream::Ok && filenameStream.status() == QDataStream::Ok;
}

/******************************************************************************
 * Function Name   : pruneNativeMediaPictureGallery
 * Description     : Rebuild a picture widget's archive gallery in native resource-key order.
 * Input Parameters: original SM, validated field spans, gallery count span and mutable archive copy
 * Return Value    : None.
 * Date            : 2026.11.28
 ******************************************************************************/
static void pruneNativeMediaPictureGallery(const QByteArray &source, const QList<NativeSourceFieldSpan> &fields,
                                         const NativeSourceFieldSpan &count, QByteArray *snapshot) //20261128-22 change
{
    HmiProject project;
    QSet<QString> used;
    QMap<QString, QByteArray> records;
    QSet<QByteArray> otherKeys;
    QString key;
    QByteArray rawKey, gallery;
    qsizetype end = count.end, start = -1;

    // The complete picture importer checks bindings, PNG records, preview children and state indices.
    if (count.kind != 'i' || count.end - count.start != 4 || qFromBigEndian<u32>(source.constData() + count.start) <= 1 ||
        !importNativeProjectSource(source, &project) || !project.animations.isEmpty() || project.objects.size() != 1 ||
        !project.objects.first().hasImageDisplayProperties) { return; }
    for (const ImageDisplayState &state : project.objects.first().imageDisplay.states) {
        if (state.picture.isEmpty() || state.picturePng.isEmpty()) { return; }
        used.insert(state.picture);
    }
    if (used.isEmpty()) { return; }
    for (const NativeSourceFieldSpan &field : fields) {
        if (!field.path.startsWith(QStringLiteral("config.284["))) { continue; }
        if (field.path.endsWith(QStringLiteral("].0"))) {
            rawKey = source.mid(field.start, field.end - field.start);
            QDataStream decoder(rawKey);
            decoder.setVersion(QDataStream::Qt_4_8);
            decoder >> key;
            start = field.start;
            if (!used.contains(key)) { otherKeys.insert(rawKey); }
        } else if (field.path.endsWith(QStringLiteral("].5"))) {
            end = field.end;
            if (used.contains(key) && start >= count.end) {
                records.insert(key, source.mid(start, end - start));
            }
        }
    }
    if (records.size() != used.size()) { return; }
    // A reference anywhere else in the source may belong to a page background or another native subsystem.
    for (const NativeSourceFieldSpan &field : fields) {
        if (field.kind == 'q' && (field.end <= count.start || field.start >= end) &&
            otherKeys.contains(source.mid(field.start, field.end - field.start))) { return; }
    }
    // The original serializer walks the QString map forward and copies the full record for each registered ID.
    gallery.resize(sizeof(u32));
    qToBigEndian<u32>(static_cast<u32>(records.size()), gallery.data());
    for (const QByteArray &record : std::as_const(records)) { gallery.append(record); }
    snapshot->replace(count.start, end - count.start, gallery);
}

/******************************************************************************
 * Function Name   : refreshReopenedNativeLamp
 * Description     : Replay V122 switch loading and the built-in SVG preview on a single-lamp media copy.
 * Input Parameters: original source bytes, validated source spans and the media working copy
 * Return Value    : None.
 * Date            : 2026.11.28
 ******************************************************************************/
static void refreshReopenedNativeLamp(const QByteArray &source, const QList<NativeSourceFieldSpan> &fields,
                                      QByteArray *snapshot) //20261128-33 add
{
    const QString prefix = QStringLiteral("object[0].");
    const QByteArray zero(4, '\0');
    const QByteArray one = QByteArray::fromHex("00000001");
    QMap<QString, NativeSourceFieldSpan> object;
    QMap<qsizetype, QPair<qsizetype, QByteArray>> edits;
    bool singleObject = false;
    QString resource, selectedText, selectedPicture;
    int state;
    double extent, cached, natural;
    QByteArray value, encoded;
    const auto wire = [&](const QString &key) {
        const NativeSourceFieldSpan field = object.value(key);
        return source.mid(field.start, field.end - field.start);
    };
    const auto replace = [&](const QString &key, const QByteArray &bytes) {
        const NativeSourceFieldSpan field = object.value(key);
        if (field.kind != 0 && !bytes.isEmpty() && wire(key) != bytes) {
            edits.insert(field.start, qMakePair(field.end - field.start, bytes));
        }
    };
    const auto number = [&](const QString &key) {
        double result = 0.0;
        QDataStream stream(wire(key));
        stream >> result;
        return result;
    };
    const auto switchSvg = [&](const QString &key) {
        QString id;
        QDataStream stream(wire(key));
        stream.setVersion(QDataStream::Qt_4_8);
        stream >> id;
        return id == QStringLiteral(":/btn/images/switch_OFF.kvg") || id == QStringLiteral(":/btn/images/switch_ON.kvg");
    };

    for (const NativeSourceFieldSpan &field : fields) {
        if (field.path == QStringLiteral("page.objects.count")) {
            singleObject = source.mid(field.start, field.end - field.start) == one;
            if (!singleObject) { return; }
        } else if (field.path.startsWith(prefix)) {
            object.insert(field.path.mid(prefix.size()), field);
        }
    }
    if (!singleObject || wire(QStringLiteral("type")) != QByteArray::fromHex("0000000a") ||
        wire(QStringLiteral("switch.mode")) != QByteArray::fromHex("00000004")) { return; }

    // V5.1 retains the constructor's access mode for values outside the two accepted enumeration cases.
    if (wire(QStringLiteral("common.58.0")) != one) { replace(QStringLiteral("common.58.0"), zero); }
    for (const QString &key : {QStringLiteral("switch.22c.0"), QStringLiteral("switch.22c.1"), QStringLiteral("switch.22c.4")}) {
        value = wire(key);
        if (value.size() == 1) { replace(key, QByteArray(1, value[0] != 0)); }
    }
    // The V122 reader replaces the saved monitor selector with bit-address flag +3 of its address structure.
    value = wire(QStringLiteral("switch.254.6"));
    if (value.size() == 1) { replace(QStringLiteral("switch.248.0"), QByteArray(1, value[0] != 0)); }

    if (switchSvg(QStringLiteral("pixmap.0"))) {
        // Qt 4 scales the integer SVG defaultSize(), then maps the bounds back through the scene transform.
        // Preserve cropped or independently transformed children and only refresh equal parent/preview extents.
        for (int axis = 0; axis < 2; ++axis) {
            resource = QStringLiteral("pixmap.%1").arg(4 + axis);
            extent = number(QStringLiteral("rectangle.%1").arg(2 + axis)) - number(QStringLiteral("rectangle.%1").arg(axis));
            cached = number(resource);
            if (extent < 1 || extent > 65535 || std::floor(extent) != extent || !qFuzzyCompare(extent, cached)) { continue; }
            natural = axis == 0 ? 123.0 : 58.0;
            encoded.clear();
            QDataStream stream(&encoded, QIODevice::WriteOnly);
            stream << ((extent / natural) * natural);
            replace(resource, encoded);
        }
        value = wire(QStringLiteral("switch.274.1"));
        state = value.size() == 4 ? qFromBigEndian<qint32>(value.constData()) : 0;
        selectedText = QStringLiteral("switch.290[%1]").arg(state);
        selectedPicture = QStringLiteral("switch.294[%1]").arg(state);
        // Reopen selects state zero. Reconstruct this preview only when both states use compatible single-language
        // text styling and built-in artwork and the existing children still match the saved editor selection.
        if (state > 0 && wire(selectedText + QStringLiteral(".count")) == one && wire(QStringLiteral("switch.290[0].count")) == one &&
            wire(selectedText + QStringLiteral("[0].0")) == wire(QStringLiteral("switch.290[0][0].0")) &&
            wire(selectedText + QStringLiteral("[0].2")) == wire(QStringLiteral("switch.290[0][0].2")) &&
            wire(selectedText + QStringLiteral("[0].3")) == wire(QStringLiteral("switch.290[0][0].3")) &&
            wire(selectedText + QStringLiteral("[0].1")) == wire(QStringLiteral("font.family")) && wire(selectedText + QStringLiteral("[0].4")) == wire(QStringLiteral("text.head.4")) &&
            wire(selectedPicture + QStringLiteral(".0")) == one && wire(QStringLiteral("switch.294[0].0")) == one &&
            wire(selectedPicture + QStringLiteral(".3")) == wire(QStringLiteral("switch.294[0].3")) &&
            wire(selectedPicture + QStringLiteral(".1")) == wire(QStringLiteral("pixmap.0")) && switchSvg(QStringLiteral("switch.294[0].1"))) {
            replace(QStringLiteral("switch.274.1"), zero);
            replace(QStringLiteral("pixmap.0"), wire(QStringLiteral("switch.294[0].1")));
            replace(QStringLiteral("font.family"), wire(QStringLiteral("switch.290[0][0].1")));
            replace(QStringLiteral("text.head.4"), wire(QStringLiteral("switch.290[0][0].4")));
        }
    }
    // The preview strings can change length, so write all spans from the end towards the header.
    for (auto it = edits.constEnd(); it != edits.constBegin();) {
        --it;
        snapshot->replace(it.key(), it.value().first, it.value().second);
    }
}

/******************************************************************************
 * Function Name   : refreshNativeMediaTextColors
 * Description     : Rebuild consistent V122 static brushes and their shared eight-bit opacity.
 * Input Parameters: source bytes, root-relative field map, original root offset and writable root record
 * Return Value    : None.
 * Date            : 2026.11.28
 ******************************************************************************/
static void refreshNativeMediaTextColors(const QByteArray &source, const QMap<QString, NativeSourceFieldSpan> &fields,
                                        qsizetype start, QByteArray *record) //20261128-46 add
{
    const auto raw = [&](const NativeSourceFieldSpan &span) { return source.mid(span.start, span.end - span.start); };
    NativeSourceFieldSpan rectangle, preview, configured;
    QByteArray countWire, opacityWire, encoded;
    QString colorName;
    QColor brush;
    int index, opacity, languages, language;
    const auto style = [&](int row, int column) {
        return raw(fields.value(QStringLiteral("static.194[%1].%2").arg(row).arg(column)));
    };
    const auto paint = [&](const NativeSourceFieldSpan &span) {
        QByteArray bytes = raw(span);
        if (span.kind != 'c' || bytes.size() != 11 || bytes.at(0) != QColor::Rgb) { return QByteArray(); }
        // Qt 4 RGB streams store 16-bit alpha immediately after the color specification.
        qToBigEndian<u16>(static_cast<u16>(opacity * 257), bytes.data() + 1);
        return bytes;
    };

    if (raw(fields.value(QStringLiteral("type"))) != QByteArray::fromHex("0000001c")) { return; }
    countWire = raw(fields.value(QStringLiteral("static.194.count")));
    if (countWire.size() != 4) { return; }
    languages = qFromBigEndian<qint32>(countWire.constData());
    if (languages < 1 || languages > fields.size()) { return; }
    // A multi-language editor can use either row; only refresh when every row specifies the same brushes.
    for (language = 1; language < languages; ++language) {
        for (index = 12; index <= 14; ++index) {
            if (style(language, index) != style(0, index)) { return; }
        }
    }
    opacityWire = raw(fields.value(QStringLiteral("static.head.4")));
    // The separately retained text.tail.7 can be zero even when both native opacity settings specify 255.
    if (opacityWire.size() != 4 || opacityWire != raw(fields.value(QStringLiteral("static.194[0].14")))) { return; }
    opacity = qFromBigEndian<qint32>(opacityWire.constData());
    if (opacity < 0 || opacity > 255) { return; }
    // The frame pen shares the configured opacity; the glyph ink in text.tail.0 retains its own color.
    rectangle = fields.value(QStringLiteral("rectangle.4"));
    encoded = paint(rectangle);
    if (!encoded.isEmpty()) { record->replace(rectangle.start - start, encoded.size(), encoded); }
    for (index = 0; index < 2; ++index) {
        rectangle = fields.value(QStringLiteral("rectangle.%1").arg(6 + index));
        preview = fields.value(QStringLiteral("text.tail.%1").arg(1 + index));
        configured = fields.value(QStringLiteral("static.194[0].%1").arg(12 + index));
        if (rectangle.kind != 'c' || preview.kind != 'c' || configured.kind != 'q' ||
            rectangle.end - rectangle.start != preview.end - preview.start) { continue; }
        QDataStream colorStream(raw(rectangle)), nameStream(raw(configured));
        colorStream.setVersion(QDataStream::Qt_4_8);
        nameStream.setVersion(QDataStream::Qt_4_8);
        colorStream >> brush;
        nameStream >> colorName;
        // The parent brush and its language row must agree before replacing an independently saved preview.
        encoded = paint(rectangle);
        if (colorStream.status() == QDataStream::Ok && nameStream.status() == QDataStream::Ok && !encoded.isEmpty() &&
            brush.isValid() && brush.name().compare(colorName, Qt::CaseInsensitive) == 0) {
            record->replace(rectangle.start - start, encoded.size(), encoded);
            record->replace(preview.start - start, encoded.size(), encoded);
        }
    }
}

/******************************************************************************
 * Function Name   : refreshReopenedNativeValuePreview
 * Description     : Normalize the verified single text preview in a reopened V122 value display.
 * Input Parameters: original source, root fields, root offset, and writable root record.
 * Return Value    : None.
 * Date            : 2026.11.29
 ******************************************************************************/
static void refreshReopenedNativeValuePreview(const QByteArray &source, const QMap<QString, NativeSourceFieldSpan> &fields,
                                              qsizetype start, QByteArray *record) //20261129-4 add
{
    const auto wire = [&](const char *key) {
        const NativeSourceFieldSpan span = fields.value(QString::fromLatin1(key));
        return source.mid(span.start, span.end - span.start);
    };
    const QByteArray type = wire("type");
    const NativeSourceFieldSpan preview = fields.value(QStringLiteral("child[0].text.end.1"));

    if ((type != QByteArray::fromHex("0000000c") && type != QByteArray::fromHex("00000010") &&
         type != QByteArray::fromHex("00000011")) || wire("children.count") != QByteArray::fromHex("00000001") ||
        wire("child[0].type") != QByteArray::fromHex("00010016") ||
        wire("child[0].text.end.0") != QByteArray(1, '\0') || preview.kind != 'd' ||
        wire("child[0].text.end.1") != QByteArray::fromHex("4008000000000000")) {
        return;
    }
    // The original editor rebuilds this cache after reopening these display roots.
    // Other text previews keep their own value, including the static text and scale cases.
    record->replace(preview.start - start, preview.end - preview.start, QByteArray::fromHex("3ff0000000000000"));
}

/******************************************************************************
 * Function Name   : refreshReopenedNativeScene
 * Description     : Reserialize complete page roots in the V5.1 descending scene stacking order after a file open.
 * Input Parameters: validated V122 source, field spans and the independent media snapshot
 * Return Value    : None.
 * Date            : 2026.11.28
 ******************************************************************************/
static void refreshReopenedNativeScene(const QByteArray &source, const QList<NativeSourceFieldSpan> &fields,
                                       QByteArray *snapshot) //20261128-46 add
{
    struct Root { qsizetype start; double z; QByteArray record; };
    QList<Root> roots;
    QMap<QString, NativeSourceFieldSpan> textFields;
    QString prefix = QStringLiteral("object[0].");
    QString key;
    QByteArray record, ordered;
    qsizetype start = -1, end = -1;
    int count = -1;
    double layer;

    for (const NativeSourceFieldSpan &field : fields) {
        if (field.path == QStringLiteral("page.objects.count") && field.end - field.start == 4) {
            count = qFromBigEndian<qint32>(source.constData() + field.start);
        }
        if (!field.path.startsWith(prefix)) { continue; }
        key = field.path.mid(prefix.size());
        if (key == QStringLiteral("movable")) {
            if (start != -1 || (end != -1 && field.start != end)) { return; }
            start = field.start;
        } else if (key == QStringLiteral("type") || key == QStringLiteral("children.count") ||
                   key == QStringLiteral("child[0].type") || key.startsWith(QStringLiteral("child[0].text.end.")) ||
                   key.startsWith(QStringLiteral("rectangle.")) || //20261129-4 change: Track the exact single-preview shape.
                   key.startsWith(QStringLiteral("text.tail.")) || key == QStringLiteral("static.head.4") ||
                   key == QStringLiteral("static.194.count") ||
                   (key.startsWith(QStringLiteral("static.194[")) && (key.endsWith(QStringLiteral("].12")) ||
                    key.endsWith(QStringLiteral("].13")) || key.endsWith(QStringLiteral("].14"))))) {
            textFields.insert(key, field);
        } else if (key == QStringLiteral("z")) {
            if (start < 0 || field.kind != 'd' || field.end - field.start != 8) { return; }
            QDataStream zStream(source.mid(field.start, 8));
            zStream >> layer;
            if (zStream.status() != QDataStream::Ok || !std::isfinite(layer)) { return; }
            end = field.end;
            record = source.mid(start, end - start);
            refreshNativeMediaTextColors(source, textFields, start, &record);
            if (count == 1) {
                refreshReopenedNativeValuePreview(source, textFields, start, &record); //20261129-4 add
            }
            roots.append({start, layer, record});
            start = -1;
            textFields.clear();
            prefix = QStringLiteral("object[%1].").arg(roots.size());
        }
    }
    if (roots.isEmpty() || roots.size() != count || start != -1) { return; }
    start = roots.first().start;
    // QGraphicsScene enumerates the highest root first. Newer insertions win ties at equal depth.
    std::sort(roots.begin(), roots.end(), [](const Root &a, const Root &b) {
        return a.z != b.z ? a.z > b.z : a.start > b.start;
    });
    ordered.reserve(end - start);
    for (const Root &root : std::as_const(roots)) { ordered.append(root.record); }
    snapshot->replace(start, end - start, ordered);
}

/******************************************************************************
 * Function Name   : buildNativeMediaSnapshot
 * Description     : Reproduce selected-page and optional run-directory fields on an independent V122 source copy.
 * Input Parameters: exported SM, destination archive, optional diagnostic and original editor working directory
 * Return Value    : True after the complete reconstructed archive has been compressed and verified.
 * Date            : 2026.11.28
 ******************************************************************************/
static bool buildNativeMediaSnapshot(const QByteArray &source, QByteArray *archive, QString *error,
                                     const NativeMediaSourceLocation &location) //20261128-22 change
{
    NativeProjectEnvelope envelope;
    QList<NativeSourceFieldSpan> fields;
    NativeSourceFieldSpan currentPage, pageName, pageCount, directory, filename, galleryCount;
    QByteArray snapshot = source;
    QByteArray compressed, directoryWire, filenameWire;
    bool startupPage = false;
    u32 count; //20261129-18 add

    if (archive == nullptr || !inspectNativeProjectEnvelope(source, &envelope, error) ||
        !inspectNativeProjectSourceFields(source, &fields, error)) {
        return false;
    }
    for (const NativeSourceFieldSpan &field : fields) {
        if (field.path == QStringLiteral("config.head.12")) { currentPage = field; }
        if (field.path == QStringLiteral("config.284.count")) { galleryCount = field; } //20261128-13 add
        if (field.path == QStringLiteral("page.head.18")) { pageName = field; }
        if (field.path == QStringLiteral("project.pages.count")) { pageCount = field; }
        if (field.path == QStringLiteral("trailer.settings.0")) { directory = field; }
        if (field.path == QStringLiteral("trailer.settings.1")) { filename = field; }
        if (field.path == QStringLiteral("startup.head.0")) { startupPage = true; }
    }
    if (envelope.version != 122 || startupPage || pageCount.end - pageCount.start != 4) { //20261129-18 change
        if (error != nullptr) { *error = QStringLiteral("原厂介质工程归档需要 V122 普通画面布局。"); }
        return false;
    }
    count = qFromBigEndian<u32>(source.constData() + pageCount.start);
    if (count != 1 && count != 2) {
        if (error != nullptr) { *error = QStringLiteral("原厂介质工程归档仅核定单页和受支持的双画面工程。"); }
        return false;
    }
    if (count == 2 && !nativeProjectUsesSupportedDeviceDefaults(source, error)) { return false; }
    if (currentPage.kind != 'q' || pageName.kind != 'q' || directory.kind != 'q') {
        if (error != nullptr) { *error = QStringLiteral("介质工程归档缺少原厂页面名或目录字段。"); }
        return false;
    }
    // Apply the later variable-length field first so original offsets remain valid for the selection field.
    if (!location.path.isEmpty()) {
        if (!encodeNativeMediaLocation(location, &directoryWire, &filenameWire, error)) { return false; }
        if (location.projectFile) {
            if (filename.kind != 'q' || filename.start < directory.end) {
                if (error != nullptr) { *error = QStringLiteral("归档缺少原厂打开的工程文件名字段。"); }
                return false;
            }
            snapshot.replace(filename.start, filename.end - filename.start, filenameWire);
        }
        snapshot.replace(directory.start, directory.end - directory.start, directoryWire);
    }
    if (location.projectFile) { //20261128-46 change: Only an actual open reconstructs the scene and its preview children.
        refreshReopenedNativeScene(source, fields, &snapshot);
        refreshReopenedNativeLamp(source, fields, &snapshot);
    }
    pruneNativeMediaPictureGallery(source, fields, galleryCount, &snapshot); //20261128-13 add
    if (source.mid(currentPage.start, currentPage.end - currentPage.start) == QByteArray(4, char(0xff)) &&
        pageName.end - pageName.start > 4) {
        snapshot.replace(currentPage.start, currentPage.end - currentPage.start,
                         source.mid(pageName.start, pageName.end - pageName.start));
    }
    compressed = qCompress(snapshot, 9);
    if (compressed.isEmpty() || qUncompress(compressed) != snapshot) {
        if (error != nullptr) { *error = QStringLiteral("介质可编辑工程归档压缩核验失败。"); }
        return false;
    }
    *archive = std::move(compressed);
    return true;
}
