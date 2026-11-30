//20261130-7 add: Restore a retained V122 recipe definition and its default read-only table.

/******************************************************************************
 * Function Name   : nativeSourceRecipeDefinitionNode
 * Description     : Locate the typed definition belonging to the retained native recipe.
 * Input Parameters: project
 * Return Value    : Definition node, or null when the project has none.
 * Date            : 2026.11.30
 ******************************************************************************/
static const HmiConfigurationNode *nativeSourceRecipeDefinitionNode(const HmiProject &project)
{
    const auto found = std::find_if(project.configurationNodes.cbegin(), project.configurationNodes.cend(),
                                    [](const HmiConfigurationNode &node) {
        return node.kind == QStringLiteral("recipe");
    });

    return found == project.configurationNodes.cend() ? nullptr : &*found;
}

/******************************************************************************
 * Function Name   : readNativeRecipeDefinition
 * Description     : Bind the witnessed one-column U16 definition and transpose its cells into the editor matrix.
 * Input Parameters: parsed project, configuration node destination, diagnostic
 * Return Value    : True for one valid local four-item recipe definition.
 * Date            : 2026.11.30
 ******************************************************************************/
static bool readNativeRecipeDefinition(const SourceDocument &document, HmiConfigurationNode *output,
                                        QString *error)
{
    const QString config = QStringLiteral("config.c8[0].");
    const auto field = [&document, &config](const char *name) { return document.value(config + QLatin1String(name)); };
    const QString name = field("head.4").toString();
    const RecipeProperties defaults;
    RecipeProperties properties = defaults;
    HmiConfigurationNode node;
    QString path;
    int row;

    if (output == nullptr || document.value(QStringLiteral("header.1")).toInt() != 122 ||
        document.value(QStringLiteral("config.c8.count")).toInt() != 1 ||
        name.trimmed().isEmpty() || name.size() > 48 || field("head.0").toInt() != 1 ||
        field("head.1").toInt() != 0 || field("head.2").toInt() != 0 || field("head.3").toInt() != 1 ||
        field("head.6").toInt() != 4 || field("head.7").toInt() != 1 || field("head.8").toInt() != 0 ||
        field("28.0").toString() != QStringLiteral("LW0") || field("40.0").toString() != QStringLiteral("LW0") ||
        field("28.1").toInt() != 0 || field("40.1").toInt() != 0 ||
        field("texts.0").toString() != QStringLiteral("RW1 - RW4") ||
        field("texts.1").toString() != QStringLiteral("RWI1 - RWI4") || field("texts.2").toString() != QStringLiteral("RWI0") ||
        field("74.count").toInt() != 1 || field("74[0].count").toInt() != 4 ||
        field("64.count").toInt() != 1 || field("68.count").toInt() != 4 ||
        field("64[0]").toString() != defaults.recipeNames.first()) {
        return fail(error, QStringLiteral("配方源当前支持 V122 单份四项 U16、原厂默认表头及关闭 PLC 读写的本地定义。"));
    }
    properties.description = field("head.5").toString();
    for (row = 0; row < 4; ++row) {
        path = SourceDocument::indexed(config + QStringLiteral("68"), row);
        if (document.value(path).toString() != defaults.itemNames.at(row)) {
            return fail(error, QStringLiteral("配方源需要默认的四个数据项名称。"));
        }
        // Native columns become rows in the KSP editor's data matrix.
        path = SourceDocument::indexed(config + QStringLiteral("74[0]"), row);
        properties.values[row][0] = document.value(path).toString();
    }
    if (!properties.validate(error)) {
        return false;
    }
    node.id = QStringLiteral("native-recipe-0");
    node.name = name;
    node.kind = QStringLiteral("recipe");
    node.implemented = true;
    node.active = true;
    node.properties = properties.toJson();
    *output = std::move(node);
    return true;
}

/******************************************************************************
 * Function Name   : sourceNativeRecipeDisplay
 * Description     : Recover the default editor table and link it to its project definition by stable ID.
 * Input Parameters: parsed source, root path, index, project, typed object destination, diagnostic
 * Return Value    : True for the witnessed 620x300 read-only display profile.
 * Date            : 2026.11.30
 ******************************************************************************/
static bool sourceNativeRecipeDisplay(const SourceDocument &document, const QString &prefix, int index,
                                      const HmiProject &project, HmiObject *output, QString *error)
{
    const HmiConfigurationNode *recipe = nativeSourceRecipeDefinitionNode(project);
    const QString body = prefix + QStringLiteral("private.");
    const QString frame = prefix + QStringLiteral("child[0].rectangle.");
    const QString header = prefix + QStringLiteral("child[1].rectangle.");
    const auto field = [&document](const QString &path, const char *name) { return document.value(path + QLatin1String(name)); };
    const double x = field(frame, "0").toDouble() + field(frame, "9").toDouble();
    const double y = field(frame, "1").toDouble() + field(frame, "10").toDouble();
    const double width = field(frame, "2").toDouble() - field(frame, "0").toDouble();
    const double height = field(frame, "3").toDouble() - field(frame, "1").toDouble();
    const int previewType = field(prefix, "group.metadata-type").toInt();
    const QColor grid(Qt::black);
    const QColor titleBackground(255, 102, 102);
    HmiObject object;
    QString child;
    int lines = 0;
    int captions = 0;
    int i;
    int type;

    if (output == nullptr || recipe == nullptr || document.value(QStringLiteral("header.1")).toInt() != 122 ||
        field(prefix, "type").toInt() != 30 || field(prefix, "children.count").toInt() != 15 ||
        (previewType != 0 && previewType != 199) || field(body, "0").toString() != recipe->name ||
        !std::isfinite(x) || !std::isfinite(y) || std::abs(x) > 32768 || std::abs(y) > 32768 ||
        std::trunc(x) != x || std::trunc(y) != y || width != 620 || height != 300 ||
        field(prefix, "common.visibility.0").toInt() != 0 || field(prefix, "common.touch.0").toInt() != 0 ||
        field(prefix, "common.58.2").toInt() != 0 || field(prefix, "common.118.1").toInt() != 0 ||
        field(body, "1").toInt() != 0 || field(body, "2").toInt() != 0 || field(body, "3").toInt() != 0 ||
        field(body, "4").toInt() != 0 || field(body, "5").toInt() != 0 ||
        !field(body, "6").toString().isEmpty() || !field(body, "7").toString().isEmpty() ||
        field(body, "8").toString() != QStringLiteral("宋体") || field(body, "9").toString() != QStringLiteral("16") ||
        field(body, "10").toInt() != 1 || field(body, "11").value<QColor>() != QColor(Qt::blue) ||
        field(body, "12").value<QColor>() != grid || field(body, "13").toInt() != 5 || field(body, "14").toInt() != 5 ||
        field(body, "15").toInt() != 1 || field(body, "16").toInt() != 1 || field(body, "17").toInt() != 0 ||
        field(body, "18").toInt() != 1 || field(body, "19").toInt() != 0 ||
        field(body, "20").value<QColor>() != titleBackground || field(body, "21").value<QColor>() != QColor(Qt::white) ||
        field(body, "22").value<QColor>() != grid || field(body, "23").value<QColor>() != grid ||
        field(body, "24").toInt() != 1 || field(body, "25").toInt() != 1) {
        return fail(error, QStringLiteral("配方显示器源当前支持绑定原厂定义的 620×300 默认只读表格。"));
    }
    if (field(prefix, "child[0].type").toInt() != 0x1000f || field(prefix, "child[1].type").toInt() != 0x1000f ||
        field(frame, "13").toString() != QStringLiteral("mFramRect") || field(header, "13").toString() != QStringLiteral("mFramRect") ||
        field(frame, "6").value<QColor>() != QColor(Qt::white) || field(header, "6").value<QColor>() != titleBackground) {
        return fail(error, QStringLiteral("配方显示器的预览矩形与原厂默认表格外观不一致。"));
    }
    for (i = 2; i < 15; ++i) {
        child = SourceDocument::indexed(prefix + QStringLiteral("child"), i) + QLatin1Char('.');
        type = field(child, "type").toInt();
        if (type == 0x10011) {
            ++lines;
        } else if (type == 0x10016) {
            ++captions;
        } else {
            return fail(error, QStringLiteral("配方显示器预览含未映射的子图元。"));
        }
    }
    if (lines != 7 || captions != 6) {
        return fail(error, QStringLiteral("配方显示器预览未保留完整的网格和表头。"));
    }
    object.type = QStringLiteral("recipe");
    object.id = QStringLiteral("native-recipe-display-%1").arg(index);
    object.name = field(prefix, "group.metadata-name").toString();
    if (object.name.isEmpty()) {
        object.name = QStringLiteral("配方显示器%1").arg(index + 1);
    }
    object.geometry = QRect(int(x), int(y), int(width), int(height));
    object.recipeDisplay.recipeId = recipe->id;
    *output = std::move(object);
    return true;
}

/******************************************************************************
 * Function Name   : patchNativeRecipeDefinition
 * Description     : Serialize permitted metadata and cell edits while retaining the native configuration envelope.
 * Input Parameters: original and edited models, source update transaction, diagnostic
 * Return Value    : True when every supported definition change can be represented.
 * Date            : 2026.11.30
 ******************************************************************************/
static bool patchNativeRecipeDefinition(const HmiProject &before, const HmiProject &after,
                                        SourceUpdates *updates, QString *error)
{
    const HmiConfigurationNode *oldNode = nativeSourceRecipeDefinitionNode(before);
    const HmiConfigurationNode *newNode = nativeSourceRecipeDefinitionNode(after);
    const QString config = QStringLiteral("config.c8[0].");
    RecipeProperties previous;
    RecipeProperties next;
    RecipeProperties expected;
    HmiConfigurationNode expectedNode;
    QString path;
    int row;

    if (oldNode == nullptr && newNode == nullptr) {
        return true;
    }
    if (updates == nullptr || oldNode == nullptr || newNode == nullptr ||
        !RecipeProperties::fromJson(oldNode->properties, &previous, error) ||
        !RecipeProperties::fromJson(newNode->properties, &next, error) ||
        newNode->name.trimmed().isEmpty() || newNode->name.size() > 48) {
        return fail(error, QStringLiteral("配方 SM 需要已有且未更换身份的原厂定义。"));
    }
    expected = previous;
    expected.description = next.description;
    expected.values = next.values;
    expectedNode = *oldNode;
    expectedNode.name = newNode->name;
    expectedNode.properties = expected.toJson();
    if (expectedNode.toJson() != newNode->toJson() || next.values.size() != 4 ||
        next.recipeNames.size() != 1 || next.itemNames.size() != 4) {
        return fail(error, QStringLiteral("配方源定义支持修改组名、说明和现有四个 U16 单元格。"));
    }
    if (oldNode->name != newNode->name) {
        updates->set(config + QStringLiteral("head.4"), newNode->name);
    }
    if (previous.description != next.description) {
        updates->set(config + QStringLiteral("head.5"), next.description);
    }
    for (row = 0; row < 4; ++row) {
        if (previous.values[row][0] != next.values[row][0]) {
            path = SourceDocument::indexed(config + QStringLiteral("74[0]"), row);
            updates->set(path, next.values[row][0]);
        }
    }
    return updates->error.isEmpty() || fail(error, updates->error);
}

/******************************************************************************
 * Function Name   : writeNativeRecipeDisplay
 * Description     : Move the retained editor cache and synchronize its recipe name without rewriting unknown fields.
 * Input Parameters: original and edited controls, source, root path, definition name, body end, output, diagnostic
 * Return Value    : True for an updated complete native recipe-display body.
 * Date            : 2026.11.30
 ******************************************************************************/
static bool writeNativeRecipeDisplay(const HmiObject &before, const HmiObject &after,
                                     const SourceDocument &document, const QString &prefix,
                                     const QString &definitionName, qsizetype bodyEnd,
                                     QByteArray *output, QString *error)
{
    const QString children = prefix + QStringLiteral("child[");
    const qsizetype bodyStart = document.values.value(prefix + QStringLiteral("type")).start;
    const QPointF delta = QPointF(after.geometry.topLeft()) - QPointF(before.geometry.topLeft());
    const RecipeDisplayProperties &actual = after.recipeDisplay;
    SourceUpdates changes(document);
    RecipeDisplayProperties expected = before.recipeDisplay;
    QByteArray body;
    QString key;
    double shift;

    // The dialog can select dormant radios while both gates remain disabled.
    expected.visibilityBitChosen = actual.visibilityBitChosen;
    expected.touchBitChosen = actual.touchBitChosen;
    if (output == nullptr || bodyEnd <= bodyStart || before.type != QStringLiteral("recipe") || after.type != before.type ||
        before.geometry.size() != after.geometry.size() || !after.subpixelOffset.isNull() ||
        std::abs(double(after.geometry.x())) > 32768 || std::abs(double(after.geometry.y())) > 32768 ||
        after.hasAppearanceFlip() || !after.address.isEmpty() || !after.text.isEmpty() || !after.extensions.isEmpty() ||
        after.hasBitButtonProperties || after.hasStaticTextProperties || after.hasNumberDisplayProperties ||
        after.hasImageDisplayProperties || definitionName.trimmed().isEmpty() || definitionName.size() > 48 ||
        expected.toJson() != actual.toJson()) {
        return fail(error, QStringLiteral("配方显示器源当前支持改名、移动和同步已绑定的配方名称。"));
    }
    if (before.name != after.name) {
        changes.set(prefix + QStringLiteral("group.metadata-name"), after.name);
    }
    if (definitionName != document.value(prefix + QStringLiteral("private.0")).toString()) {
        changes.set(prefix + QStringLiteral("private.0"), definitionName);
    }
    if (!delta.isNull()) {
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
    body = changes.render(bodyStart, bodyEnd);
    if (body.isEmpty()) {
        return fail(error, changes.error);
    }
    *output = std::move(body);
    return true;
}
