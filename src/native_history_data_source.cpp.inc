//20261129-27 add: Preserve the V122 default history table and its single local collector.

/******************************************************************************
 * Function Name   : nativeSourceHistoryCollectionNode
 * Description     : Find the collection node produced by the verified single-collector import.
 * Input Parameters: project
 * Return Value    : The retained collection node, or null.
 * Date            : 2026.11.29
 ******************************************************************************/
static const HmiConfigurationNode *nativeSourceHistoryCollectionNode(const HmiProject &project) //20261129-27 add
{
    const auto found = std::find_if(project.configurationNodes.cbegin(), project.configurationNodes.cend(),
                                    [](const HmiConfigurationNode &node) {
        return node.kind == QStringLiteral("dataCollection");
    });

    return found == project.configurationNodes.cend() ? nullptr : &*found;
}

/******************************************************************************
 * Function Name   : nativeHistoryLocalLw
 * Description     : Require the canonical register spelling and range used by this local collector.
 * Input Parameters: register expression
 * Return Value    : True for LW0 through LW4095.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool nativeHistoryLocalLw(const QString &address) //20261129-27 add
{
    const QString digits = address.mid(2);
    bool valid;
    const u32 number = digits.toUInt(&valid);

    return address.startsWith(QStringLiteral("LW")) && valid && number <= 4095U &&
           digits == QString::number(number);
}

/******************************************************************************
 * Function Name   : readNativeHistoryCollection
 * Description     : Project the verified local configuration without interpreting dormant carrier bytes.
 * Input Parameters: parsed source, output collection node, diagnostic
 * Return Value    : True for one V122 periodic U16 collector with one default column.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool readNativeHistoryCollection(const SourceDocument &document, HmiConfigurationNode *output,
                                        QString *error) //20261129-27 add
{
    const QString count = QStringLiteral("config.cc.count");
    const QString collector = QStringLiteral("config.cc[0].");
    const QString nameField = collector + QStringLiteral("head.4");
    const QString addressField = collector + QStringLiteral("48.0");
    const QString digitsField = collector + QStringLiteral("48.4");
    const QString name = document.value(nameField).toString();
    const QString address = document.value(addressField).toString();
    SourceUpdates normalized(document);
    HmiConfigurationNode node;
    DataCollectionProperties properties;
    QByteArray originalProfile;
    qsizetype start, end;

    if (output == nullptr || document.value(QStringLiteral("header.1")).toInt() != 122 ||
        document.value(count).toInt() != 1 || document.value(QStringLiteral("config.cc-again.count")).toInt() != 1 ||
        document.value(QStringLiteral("config.cc-again[0]")).toInt() != 0 ||
        name.trimmed().isEmpty() || name.size() > 48 || !nativeHistoryLocalLw(address) ||
        document.value(digitsField).toString() != address.mid(2))
    {
        return fail(error, QStringLiteral("历史数据显示目前需要一组已核实的 V122 本地 LW 采集。"));
    }

    // The names and LW digits are editable. All other active and dormant bytes must match the frozen default.
    normalized.set(nameField, QStringLiteral("C24Default"));
    normalized.set(addressField, QStringLiteral("LW0"));
    normalized.set(digitsField, QStringLiteral("0"));
    start = document.values.value(count).start;
    end = document.values.value(QStringLiteral("config.d0")).start;
    originalProfile = normalized.render(start, end);
    if (!normalized.error.isEmpty() ||
        QCryptographicHash::hash(originalProfile, QCryptographicHash::Sha256).toHex() !=
            "2a0111edafd85a731a1957909d228ff124f872ec4a79d98e55c2c006eba76f7f")
    {
        return fail(error, QStringLiteral("数据采集的模式、长度、总数、通道或备用字段与默认本地采样不符。"));
    }

    node.id = QStringLiteral("native-data-collection-0");
    node.kind = QStringLiteral("dataCollection");
    node.name = name;
    node.implemented = true;
    node.active = true;
    properties.sampleLength = document.value(collector + QStringLiteral("head.5")).toInt();
    properties.sampleCount = document.value(collector + QStringLiteral("head.6")).toInt();
    properties.readAddress = address;
    properties.interval = document.value(collector + QStringLiteral("head.8")).toInt();
    properties.triggerMinute = document.value(collector + QStringLiteral("head.9")).toInt();
    properties.fullPercent = document.value(collector + QStringLiteral("head.10")).toInt();
    properties.items[0].id = node.id + QStringLiteral("-item-0");
    properties.items[0].name = document.value(collector + QStringLiteral("78[0].5")).toString();
    properties.items[0].digits = document.value(collector + QStringLiteral("78[0].2")).toInt();
    node.properties = properties.toJson();
    *output = node;
    return true;
}

/******************************************************************************
 * Function Name   : moveNativeHistoryPreview
 * Description     : Require a shared origin on all cached children and stage a consistent translation.
 * Input Parameters: parsed document and root path, old and new origins, source edits, diagnostic
 * Return Value    : True when every child belongs to the verified default drawing tree.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool moveNativeHistoryPreview(const SourceDocument &document, const QString &prefix,
                                      const QPointF &before, const QPointF &after,
                                      SourceUpdates &updates, QString *error) //20261129-27 add
{
    const QString children = prefix + QStringLiteral("child");
    QString child, xField, yField;
    int type, index;

    if (document.value(prefix + QStringLiteral("children.count")).toInt() != 19)
    {
        return fail(error, QStringLiteral("历史数据表需要完整的默认预览子图元。"));
    }
    for (index = 0; index < 19; ++index)
    {
        child = SourceDocument::indexed(children, index) + QLatin1Char('.');
        type = document.value(child + QStringLiteral("type")).toInt();
        if (type == 0x1000f)
        {
            xField = child + QStringLiteral("rectangle.9");
            yField = child + QStringLiteral("rectangle.10");
        }
        else if (type == 0x10011)
        {
            xField = child + QStringLiteral("stroke.3");
            yField = child + QStringLiteral("stroke.4");
        }
        else if (type == 0x10016)
        {
            xField = child + QStringLiteral("text.tail.10");
            yField = child + QStringLiteral("text.tail.11");
        }
        else
        {
            return fail(error, QStringLiteral("历史数据表预览包含尚未核实的子图元。"));
        }
        if (!document.values.contains(xField) || !document.values.contains(yField) ||
            document.value(xField).toDouble() != before.x() || document.value(yField).toDouble() != before.y())
        {
            return fail(error, QStringLiteral("历史数据表预览子图元与共享原点不一致。"));
        }
        if (before.x() != after.x())
        {
            updates.set(xField, after.x());
        }
        if (before.y() != after.y())
        {
            updates.set(yField, after.y());
        }
    }
    return updates.error.isEmpty() || fail(error, updates.error);
}

/******************************************************************************
 * Function Name   : sourceNativeHistoryData
 * Description     : Restore the fixed table and bind its data column to the imported collector item.
 * Input Parameters: parsed source, object path and index, project with its collector, output object, diagnostic
 * Return Value    : True for the verified single-language default table and shared preview geometry.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool sourceNativeHistoryData(const SourceDocument &document, const QString &prefix, int index,
                                    const HmiProject &project, HmiObject *output, QString *error) //20261129-27 add
{
    const HmiConfigurationNode *collector = nativeSourceHistoryCollectionNode(project);
    const QString frame = prefix + QStringLiteral("child[0].rectangle.");
    const QString body = prefix + QStringLiteral("private.");
    const QString name = prefix + QStringLiteral("group.metadata-name");
    const double x = document.value(frame + QStringLiteral("9")).toDouble();
    const double y = document.value(frame + QStringLiteral("10")).toDouble();
    const QPointF original(x, y);
    SourceUpdates normalized(document);
    DataCollectionProperties collection;
    HmiObject object;
    HistoryDataProperties &table = object.historyData;
    HistoryDataCaptions titles;
    HistoryDataColumn column;
    QString language;
    QByteArray shape, record;
    qsizetype previewStart, groupStart, nameStart, nameEnd, bodyEnd;

    if (output == nullptr || collector == nullptr || document.value(prefix + QStringLiteral("type")).toInt() != 32 ||
        project.languages.size() != 1 || !(x >= -32768 && x <= 32768 && y >= -32768 && y <= 32768) ||
        std::trunc(x) != x || std::trunc(y) != y ||
        !DataCollectionProperties::fromJson(collector->properties, &collection, error) || collection.items.size() != 1)
    {
        return fail(error, QStringLiteral("历史数据显示源需要单语言、整像素表格和单个已核实的采集通道。"));
    }
    if (!moveNativeHistoryPreview(document, prefix, original, QPointF(), normalized, error))
    {
        return false;
    }
    previewStart = document.values.value(prefix + QStringLiteral("children.count")).start;
    groupStart = document.values.value(prefix + QStringLiteral("group.metadata-type")).start;
    nameStart = document.values.value(name).start;
    nameEnd = document.values.value(name).end;
    bodyEnd = document.values.value(prefix + QStringLiteral("z")).start;
    shape = normalized.render(previewStart, groupStart);
    record = document.bytes.mid(groupStart, nameStart - groupStart) + document.bytes.mid(nameEnd, bodyEnd - nameEnd);
    // Both digests describe source fields. The sprite is independently drawn from typed properties.
    if (!normalized.error.isEmpty() ||
        QCryptographicHash::hash(shape, QCryptographicHash::Sha256).toHex() !=
            "9b40cbf8057b456c4c86ebd60855ad37907d967cf8985bfff78cd28cd10a6edb" ||
        QCryptographicHash::hash(record, QCryptographicHash::Sha256).toHex() !=
            "6c98bd359f06bb3879a6b03dd3ef32351097b2782d03e3f2325e3eb41259c765")
    {
        return fail(error, QStringLiteral("历史数据表的外观、列、行或权限与已核实的默认源记录不符。"));
    }

    language = project.languages.first();
    object.type = QStringLiteral("historydata");
    object.id = QStringLiteral("native-history-data-%1").arg(index);
    object.name = document.value(name).toString();
    if (object.name.isEmpty())
    {
        object.name = QStringLiteral("历史数据显示器%1").arg(index + 1);
    }
    object.geometry = QRect(int(x), int(y), 320, 180);
    table.collectionId = collector->id;
    table.rows = document.value(body + QStringLiteral("header.3")).toInt();
    table.fontSize = document.value(body + QStringLiteral("names[0].2")).toInt();
    table.backgroundColor = document.value(body + QStringLiteral("header.0")).value<QColor>().name();
    table.frameColor = document.value(body + QStringLiteral("header.1")).value<QColor>().name();
    table.textColor = document.value(body + QStringLiteral("header.4")).value<QColor>().name();
    table.titleBackground = document.value(body + QStringLiteral("header.7")).value<QColor>().name();
    table.titleColor = document.value(body + QStringLiteral("header.8")).value<QColor>().name();
    table.lineColor = document.value(body + QStringLiteral("style.2")).value<QColor>().name();
    // The two date/time flags and both grid flags are on in the admitted default profile.
    titles.date = document.value(body + QStringLiteral("names[0].0")).toString();
    titles.time = document.value(body + QStringLiteral("names[0].1")).toString();
    table.captions.clear();
    table.captions.insert(language, titles);
    column.sourceItemId = collection.items.first().id;
    column.shown = document.value(body + QStringLiteral("visible[0].0")).toInt() == 1;
    column.names.insert(language, document.value(body + QStringLiteral("translations[0].0[0]")).toString());
    table.columns.append(column);
    if (!table.validate(error) || !table.validateCollection(collection, error))
    {
        return false;
    }
    *output = object;
    return true;
}

/******************************************************************************
 * Function Name   : patchNativeHistoryCollection
 * Description     : Update a retained collector name and LW address while guarding all other settings.
 * Input Parameters: original and edited projects, typed source updates, diagnostic
 * Return Value    : True for an unchanged collection topology with only supported field edits.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool patchNativeHistoryCollection(const HmiProject &before, const HmiProject &after,
                                         SourceUpdates *updates, QString *error) //20261129-27 add
{
    const HmiConfigurationNode *oldNode = nativeSourceHistoryCollectionNode(before);
    const HmiConfigurationNode *newNode = nativeSourceHistoryCollectionNode(after);
    HmiConfigurationNode expected;
    const QString field = QStringLiteral("readAddress");
    QString readAddress;

    if (oldNode == nullptr && newNode == nullptr)
    {
        return true;
    }
    if (oldNode == nullptr || newNode == nullptr || updates == nullptr)
    {
        return fail(error, QStringLiteral("历史采集源目前只支持保留原厂的单个采集定义。"));
    }
    readAddress = newNode->properties.value(field).toString();
    expected = *oldNode;
    expected.name = newNode->name;
    expected.properties.insert(field, readAddress);
    if (!nativeHistoryLocalLw(readAddress) || expected.toJson() != newNode->toJson())
    {
        return fail(error, QStringLiteral("原厂历史采集目前只支持编辑名称和本地 LW 读取地址。"));
    }
    if (newNode->name != oldNode->name)
    {
        updates->set(QStringLiteral("config.cc[0].head.4"), newNode->name);
    }
    if (readAddress != oldNode->properties.value(field).toString())
    {
        updates->address(QStringLiteral("config.cc[0].48"), readAddress);
    }
    return updates->error.isEmpty() || fail(error, updates->error);
}

/******************************************************************************
 * Function Name   : writeNativeHistoryData
 * Description     : Serialize the known cache and private tail while changing only the name or integer origin.
 * Input Parameters: original and edited controls, source and root path, output bytes, diagnostic
 * Return Value    : True after a complete existing type-32 record has been rendered.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool writeNativeHistoryData(const HmiObject &before, const HmiObject &after,
                                   const SourceDocument &document, const QString &prefix,
                                   QByteArray *output, QString *error) //20261129-27 add
{
    SourceUpdates changes(document);
    QByteArray result;

    if (output == nullptr || before.type != QStringLiteral("historydata") || after.type != before.type ||
        before.geometry.size() != after.geometry.size() || !after.subpixelOffset.isNull() ||
        after.hasAppearanceFlip() || !after.address.isEmpty() || !after.text.isEmpty() || !after.extensions.isEmpty() ||
        before.historyData.toJson() != after.historyData.toJson())
    {
        return fail(error, QStringLiteral("历史数据显示表目前只支持写回名称、整像素位置和通用层级信息。"));
    }
    if (before.name != after.name)
    {
        changes.set(prefix + QStringLiteral("group.metadata-name"), after.name);
    }
    if (!moveNativeHistoryPreview(document, prefix, before.geometry.topLeft(), after.geometry.topLeft(), changes, error))
    {
        return false;
    }
    result = changes.render(document.values.value(prefix + QStringLiteral("type")).start,
                             document.values.value(prefix + QStringLiteral("z")).start);
    if (result.isEmpty())
    {
        return fail(error, changes.error.isEmpty() ? QStringLiteral("历史数据表源记录为空。") : changes.error);
    }
    *output = std::move(result);
    return true;
}
