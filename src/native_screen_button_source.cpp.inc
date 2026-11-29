/******************************************************************************
 * Function Name   : readNativeScreenButton
 * Description     : Project a V122 jump-to-self or return button from its retained source.
 * Input Parameters: parsed document, object prefix, page, common fields, state count, output object, error
 * Return Value    : True for the verified single-page operation and display fields.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool readNativeScreenButton(const SourceDocument &document, const QString &prefix,
                                   const HmiProject &project, const BitButtonProperties &common,
                                   int states, HmiObject *object, QString *error) //20261129-12 add
{
    const QString base = prefix + QStringLiteral("screen.");
    const QString name = document.value(base + QLatin1Char('1')).toString();
    const int index = document.value(base + QLatin1Char('0')).toInt();
    const int action = document.value(base + QLatin1Char('2')).toInt();
    const int login = document.value(base + QLatin1Char('3')).toInt();
    const int levelChange = document.value(base + QLatin1Char('5')).toInt();
    const int level = document.value(base + QLatin1Char('6')).toInt();
    ScreenButtonProperties properties;

    if (states != 1 || !document.values.contains(prefix + QLatin1Char('z')) ||
        document.value(prefix + QStringLiteral("switch.248.5")).toInt() != 0 ||
        action < 0 || action > 1 || login > 1 || levelChange > 1 ||
        project.activePageNumber.value_or(0) != 0 ||
        (action == 0 && (index != 0 || name != project.pageName))) {
        return fail(error, QStringLiteral("画面按钮原厂源编辑仅支持 000 号普通画面的独立无监视自跳转或返回。"));
    }
    properties.common = common;
    // V5.1 can retain uninitialized monitor fields when no monitor is active.
    properties.common.indicator = false;
    properties.common.dualMonitor = true;
    properties.common.monitorSame = false;
    properties.common.bitIndex = 0;
    properties.action = action;
    if (index == 0 && name == project.pageName) {
        properties.screenPageId = project.activePageId;
    }
    properties.requireLogin = login != 0;
    properties.changeLevel = levelChange != 0;
    properties.newLevel = level;
    if (!properties.validate(error)) {
        return false;
    }
    object->type = QStringLiteral("screen");
    object->hasBitButtonProperties = false;
    object->screenButton = properties;
    return true;
}

/******************************************************************************
 * Function Name   : writeNativeScreenButton
 * Description     : Validate the known page-zero destination and update only its proven navigation fields.
 * Input Parameters: original object, edited object, source prefix, active project, source updates, object bytes, error
 * Return Value    : True with the unchanged body and explicitly requested navigation replacements.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool writeNativeScreenButton(const HmiObject &original, const HmiObject &current,
                                    const QString &prefix, const HmiProject &project,
                                    SourceUpdates &updates, QByteArray *body, QString *error) //20261129-12 add
{
    const ScreenButtonProperties &before = original.screenButton;
    const ScreenButtonProperties &after = current.screenButton;
    const QString base = prefix + QStringLiteral("screen.");
    const QString sourceName = updates.document.value(base + QLatin1Char('1')).toString();
    const QList<HmiPage> pages = project.allPages(); //20261129-18 add
    int targetIndex = -1;
    const qsizetype first = updates.document.values.value(prefix + QStringLiteral("type")).start;
    const qsizetype last = updates.document.values.value(prefix + QLatin1Char('z')).start;
    QJsonObject beforeObject = original.toJson();
    QJsonObject afterObject = current.toJson();

    for (const QString &key : {QStringLiteral("screenButton"), QStringLiteral("layer"), QStringLiteral("locked"),
                               QStringLiteral("group"), QStringLiteral("groupAncestors"), QStringLiteral("lockedGroups")}) {
        beforeObject.remove(key);
        afterObject.remove(key);
    }
    for (int i = 0; i < pages.size(); ++i) {
        if (pages.at(i).id == after.screenPageId) { targetIndex = i; break; }
    }
    if (original.type != current.type || !after.validate(error) || first >= last ||
        !original.group.isEmpty() || !current.group.isEmpty() ||
        beforeObject != afterObject || before.common.toJson() != after.common.toJson() ||
        after.action > 1 || !after.windowPageId.isEmpty() ||
        (pages.size() == 1 && project.activePageNumber.value_or(0) != 0) ||
        (!after.screenPageId.isEmpty() && targetIndex < 0) ||
        (after.action == 0 && targetIndex < 0) ||
        (after.action == 1 && before.screenPageId.isEmpty() != after.screenPageId.isEmpty())) {
        return fail(error, QStringLiteral("当前画面按钮 SM 只支持已保留按钮的自跳转、返回、登录和等级编辑。"));
    }

    // Return still retains its prior target in original output. A page rename must update that same mirror.
    if (targetIndex >= 0 && sourceName != pages.at(targetIndex).name) {
        updates.set(base + QLatin1Char('1'), pages.at(targetIndex).name);
    }
    if (targetIndex >= 0 && updates.document.value(base + QLatin1Char('0')).toInt() != targetIndex) {
        updates.set(base + QLatin1Char('0'), targetIndex);
    }
    if (before.action != after.action) {
        updates.set(base + QLatin1Char('2'), after.action);
    }
    if (before.requireLogin != after.requireLogin) {
        updates.set(base + QLatin1Char('3'), int(after.requireLogin));
    }
    // The original's private field 4 has no established editor semantics and remains in the retained bytes.
    if (before.changeLevel != after.changeLevel) {
        updates.set(base + QLatin1Char('5'), int(after.changeLevel));
    }
    if (before.newLevel != after.newLevel) {
        updates.set(base + QLatin1Char('6'), after.newLevel);
    }
    // The complete two-page export already renders the global update set.
    if (body == nullptr) { return updates.error.isEmpty() || fail(error, updates.error); } //20261129-18 add
    // The top-level layer double immediately follows the native object body.
    *body = updates.render(first, last);
    if (!updates.error.isEmpty()) {
        return fail(error, updates.error);
    }
    return !body->isEmpty() || fail(error, QStringLiteral("画面按钮原厂数据体为空。"));
}
