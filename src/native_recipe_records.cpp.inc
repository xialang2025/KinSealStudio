#include "recipe_csv.h" //20261130-7 add

/******************************************************************************
 * Function Name   : buildNativeRecipeRecords
 * Description     : Encode a V122 local U16 recipe and its firmware-rendered read-only table.
 * Input Parameters: project, destination recipe table, destination control, diagnostic
 * Return Value    : True after producing both complete native records.
 * Date            : 2026.11.30
 ******************************************************************************/
static bool buildNativeRecipeRecords(const HmiProject &project, QByteArray *recipe,
                                     QByteArray *control, QString *error) //20261130-7 add
{
    constexpr u16 width = 620;
    constexpr u16 height = 300;
    constexpr int definitionNameOffset = 0x0a;
    constexpr int definitionNameSize = 20;
    constexpr int recipeNameOffset = 0x68;
    constexpr int valueOffset = 0x1008;
    constexpr int itemNameOffset = 0x33008;
    constexpr int itemNameStride = 16;
    const QRect page(0, 0, 800, 480);
    const HmiConfigurationNode *node = nullptr;
    const HmiObject *object;
    const RecipeDisplayProperties *display;
    RecipeDisplayProperties expectedDisplay;
    RecipeProperties definition, expectedDefinition;
    QString diagnostic;
    QByteArray definitionName, label;
    QByteArray table(212104, char(0)), record(640, char(0));
    QRect bounds;
    int row;

    if (error == nullptr) {
        error = &diagnostic;
    }
    if (recipe == nullptr || control == nullptr || recipe == control || project.pageCount() != 1 ||
        project.pageWidth != page.width() || project.pageHeight != page.height() || project.objects.size() != 1 ||
        !project.connections.isEmpty()) {
        *error = QStringLiteral("配方设备编译需要一张 800×480 画面和一个本地配方显示器。");
        return false;
    }
    for (const HmiConfigurationNode &configuration : project.configurationNodes) {
        if (configuration.kind == QStringLiteral("recipe")) {
            if (node != nullptr) {
                *error = QStringLiteral("配方设备编译只支持一份工程配方定义。");
                return false;
            }
            node = &configuration;
        }
    }
    object = &project.objects.first();
    display = &object->recipeDisplay;
    bounds = object->geometry;
    expectedDisplay.recipeId = display->recipeId;
    expectedDisplay.visibilityBitChosen = display->visibilityBitChosen;
    expectedDisplay.touchBitChosen = display->touchBitChosen;
    if (node == nullptr || !node->active || !node->implemented || !node->ownerPageId.isEmpty() ||
        !node->extensions.isEmpty() || node->id.isEmpty() || node->id != display->recipeId) {
        *error = QStringLiteral("配方显示器需要绑定唯一活动的工程配方定义。");
        return false;
    }
    if (object->type != QStringLiteral("recipe") || bounds.size() != QSize(width, height) || !page.contains(bounds) ||
        !object->subpixelOffset.isNull() || object->hasAppearanceFlip() || !object->text.isEmpty() ||
        !object->address.isEmpty() || !object->extensions.isEmpty() ||
        expectedDisplay.toJson() != display->toJson()) {
        *error = QStringLiteral("配方设备编译支持原厂 620×300 默认只读表格。");
        return false;
    }
    if (!RecipeProperties::fromJson(node->properties, &definition, error)) {
        *error = QStringLiteral("配方定义或单元格值无效。");
        return false;
    }
    expectedDefinition.description = definition.description;
    expectedDefinition.values = definition.values;
    if (expectedDefinition.toJson() != definition.toJson()) {
        *error = QStringLiteral("配方设备编译支持单份四项 U16、默认表头和关闭 PLC 读写的定义。");
        return false;
    }
    if (node->name.trimmed().isEmpty() || node->name.contains(QChar(0)) ||
        !encodeNativeCp936(node->name, &definitionName) || definitionName.size() > definitionNameSize) {
        *error = QStringLiteral("配方定义名须可无损编码为最多 20 个 CP936 字节。");
        return false;
    }

    // The recipe definition has fixed name, matrix and item slots separated by reserved storage.
    table[0] = 1;
    table[2] = char(definition.count);
    table[3] = char(definition.dataType);
    table[6] = char(definition.sameReadWrite);
    qToLittleEndian<u16>(u16(definition.length), table.data() + 8);
    table.replace(definitionNameOffset, definitionName.size(), definitionName);
    label = definition.recipeNames.first().toLatin1();
    table.replace(recipeNameOffset, label.size(), label);
    for (row = 0; row < definition.length; ++row) {
        // RecipeProperties validates the four Unicode decimal cells against the unsigned word range.
        qToLittleEndian<u16>(u16(definition.values.at(row).first().toLongLong()), table.data() + valueOffset + 2 * row);
        label = definition.itemNames.at(row).toLatin1();
        table.replace(itemNameOffset + itemNameStride * row, label.size(), label);
    }

    // The firmware draws this table from Recipe.dat, so both bitmap fields remain zero.
    record[0] = 30;
    qToLittleEndian<u16>(u16(bounds.x()), record.data() + 4);
    qToLittleEndian<u16>(u16(bounds.y()), record.data() + 6);
    qToLittleEndian<u16>(width, record.data() + 8);
    qToLittleEndian<u16>(height, record.data() + 10);
    qToLittleEndian<u16>(u16(display->fontSize), record.data() + 0x104);
    qToLittleEndian<u16>(0xffff, record.data() + 0x10a); // No custom keyboard page.
    record[0x10c] = char(display->alignment);
    qToLittleEndian<u32>(0x00ff0000U, record.data() + 0x114); // Blue title text, R-G-B byte order.
    record[0x118] = char(display->showGrid);
    qToLittleEndian<u32>(0x006666ffU, record.data() + 0x11c); // Pink title background.
    qToLittleEndian<u32>(0x00ffffffU, record.data() + 0x120); // White cells.
    *recipe = std::move(table);
    *control = std::move(record);
    return true;
}
