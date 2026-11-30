//20261129-30 add: Shared history data record encoding for compilation and archive verification.

/******************************************************************************
 * Function Name   : buildNativeLocalHistoryCollector
 * Description     : Encode the periodic local collector shared by historical tables and trend charts.
 * Input Parameters: source project, linked collector id, decoded collector, output Collect.dat, diagnostic
 * Return Value    : True after validating the sole local collector and generating its record.
 * Date            : 2026.11.30
 ******************************************************************************/
static bool buildNativeLocalHistoryCollector(const HmiProject &project, const QString &collectionId,
                                            DataCollectionProperties *decoded, QByteArray *collect,
                                            QString *error) //20261130-6 add
{
    DataCollectionProperties collection, defaults;
    QByteArray group(1424, char(0));
    QString digits;
    u32 address;
    bool addressOk;

    if (project.objects.size() != 1 || project.languages.size() != 1 ||
        project.configurationNodes.size() != 1 || !project.connections.isEmpty() ||
        !project.macros.isEmpty() || !project.references.isEmpty() ||
        !project.pictures.isEmpty() || !project.animations.isEmpty()) {
        if (error != nullptr) {
            *error = QStringLiteral("历史数据显示设备包需要单页单控件、单语言和一个本地采集组。");
        }
        return false;
    }
    const HmiConfigurationNode &node = project.configurationNodes.first();
    if (node.kind != QStringLiteral("dataCollection") || !node.active || !node.implemented ||
        !node.ownerPageId.isEmpty() || !node.extensions.isEmpty() || collectionId != node.id ||
        !DataCollectionProperties::fromJson(node.properties, &collection, error) ||
        collection.items.size() != 1) {
        if (error != nullptr) {
            *error = QStringLiteral("历史数据显示和已核实的单个本地采集组未正确绑定。");
        }
        return false;
    }
    defaults.readAddress = collection.readAddress;
    defaults.items[0].id = collection.items.first().id;
    defaults.items[0].name = QStringLiteral("data_0");
    digits = collection.readAddress.mid(2);
    address = digits.toUInt(&addressOk);
    if (!addressOk || address > 4095 || collection.readAddress != QStringLiteral("LW") + QString::number(address) ||
        defaults.toJson() != collection.toJson()) {
        if (error != nullptr) {
            *error = QStringLiteral("历史数据显示设备编译支持默认周期、一个 U16 通道和 LW0 至 LW4095。");
        }
        return false;
    }
    // Fill only the verified source-controlled fields. Device-owned counters and scratch storage start at zero.
    group[0x02] = 1;
    group[0x06] = char(collection.sampleLength);
    group[0x0c] = char(collection.interval);
    group[0x0e] = char(collection.triggerMinute);
    group[0x10] = char(collection.fullPercent);
    group[0x14] = char(collection.items.size());
    group[0x21] = 'B';
    group[0x45] = 'W';
    group[0x69] = 'B';
    qToLittleEndian<u32>(address, group.data() + 0x4c);
    group[0x8d] = char(collection.items.first().digits);
    group.replace(0xa0, 6, QByteArrayLiteral("data_0"));
    *decoded = std::move(collection);
    *collect = std::move(group);
    return true;
}

/******************************************************************************
 * Function Name   : buildNativeHistoryDataRecords
 * Description     : Encode the default single-channel periodic collector and its table.
 * Input Parameters: source project, output Collect.dat and ControlPara.dat, diagnostic
 * Return Value    : True after validating the table's sole local collector and generating both records.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool buildNativeHistoryDataRecords(const HmiProject &project, QByteArray *collect,
                                         QByteArray *control, QString *error) //20261130-6 change
{
    const QRect screen(1, 1, 799, 479);
    const HistoryDataCaptions defaultTitle;
    DataCollectionProperties collection;
    QByteArray group, record(640, char(0));
    QRect bounds;
    QString language;
    double columnWidth, fraction;
    quint64 fractionBits;
    int column;

    if (project.objects.isEmpty()) {
        if (error != nullptr) {
            *error = QStringLiteral("历史数据显示设备包需要一个本地控件。");
        }
        return false;
    }
    const HmiObject &object = project.objects.first();
    const HistoryDataProperties &table = object.historyData;
    if (!buildNativeLocalHistoryCollector(project, table.collectionId, &collection, &group, error)) {
        return false;
    }
    bounds = object.geometry.adjusted(-2, -2, 2, 2);
    language = project.languages.first();
    if (object.type != QStringLiteral("historydata") || object.geometry.size() != QSize(320, 180) ||
        !screen.contains(bounds) || !object.subpixelOffset.isNull() ||
        object.hasAppearanceFlip() || !object.extensions.isEmpty() ||
        table.fontSize != 16 || table.rows != 5 || !table.horizontalLines || !table.verticalLines ||
        !table.showTime || !table.showDate || table.visibility.visibilityEnabled ||
        table.captions.size() != 1 || !table.captions.contains(language) ||
        table.captionsFor(language).toJson() != defaultTitle.toJson() ||
        table.columns.size() != 1 || !table.columns.first().shown ||
        table.columns.first().sourceItemId != collection.items.first().id ||
        table.columns.first().names.size() != 1 ||
        table.columns.first().names.value(language) != QStringLiteral("data_0") ||
        QColor(table.frameColor) != Qt::black || QColor(table.textColor) != Qt::black ||
        QColor(table.titleColor) != Qt::black || QColor(table.titleBackground) != Qt::yellow ||
        QColor(table.backgroundColor) != QColor(224, 224, 224) || QColor(table.lineColor) != QColor(0, 192, 0)) {
        if (error != nullptr) {
            *error = QStringLiteral("历史数据显示需要原厂默认 320×180 版式、日期、时间和 data_0 列。");
        }
        return false;
    }

    record[0] = 32;
    qToLittleEndian<u16>(u16(bounds.x()), record.data() + 4);
    qToLittleEndian<u16>(u16(bounds.y()), record.data() + 6);
    qToLittleEndian<u16>(u16(bounds.width()), record.data() + 8);
    qToLittleEndian<u16>(u16(bounds.height()), record.data() + 10);
    qToLittleEndian<u32>(u32(bounds.width() * bounds.height() * 2), record.data() + 16);
    qToLittleEndian<u32>(u32(bounds.x()), record.data() + 0x100);
    qToLittleEndian<u32>(u32(bounds.y() + 30), record.data() + 0x104);
    qToLittleEndian<u32>(324, record.data() + 0x108);
    qToLittleEndian<u32>(154, record.data() + 0x10c);
    record[0x110] = char(table.showTime);
    record[0x111] = char(table.showDate);
    qToLittleEndian<u16>(u16(table.rows), record.data() + 0x114);
    qToLittleEndian<u16>(3, record.data() + 0x116);
    record[0x120] = 1;
    columnWidth = object.geometry.width() * (1.0 / 3.0);
    for (column = 0; column < 2; ++column) {
        // Compute absolute scene coordinates first to preserve the original floating-point rounding.
        fraction = ((object.geometry.x() + (column + 1) * columnWidth) - bounds.x()) / bounds.width();
        std::memcpy(&fractionBits, &fraction, sizeof(fractionBits));
        qToLittleEndian<quint64>(fractionBits, record.data() + 0x140 + 8 * column);
    }
    *collect = std::move(group);
    *control = std::move(record);
    return true;
}
