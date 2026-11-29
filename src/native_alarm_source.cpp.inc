//20261129-21 add: Preserve the complete V122 alarm source while editing its verified fields.

/******************************************************************************
 * Function Name   : alarmSourceNode
 * Description     : Locate the global alarm registration in a model validated by the single-page backend.
 * Input Parameters: project
 * Return Value    : Alarm node, or null when no registration is present.
 * Date            : 2026.11.29
 ******************************************************************************/
static const HmiConfigurationNode *alarmSourceNode(const HmiProject &project)
{
    for (const HmiConfigurationNode &node : project.configurationNodes) {
        if (node.kind == QStringLiteral("alarm")) {
            return &node;
        }
    }
    return nullptr;
}

/******************************************************************************
 * Function Name   : importSourceAlarmRegistration
 * Description     : Read the canonical local bit span and its language-major fields inside each row.
 * Input Parameters: document, single-page project, diagnostic
 * Return Value    : True for no registration or one supported registration.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool importSourceAlarmRegistration(const SourceDocument &document, HmiProject *project, QString *error)
{
    const int count = document.value(QStringLiteral("config.ec.0")).toInt();
    const int languages = project->languages.size();
    const QString addressPrefix = QStringLiteral("config.d4.");
    const QString presentation = document.value(addressPrefix + QStringLiteral("0")).toString();
    const QString digits = document.value(addressPrefix + QStringLiteral("4")).toString();
    const u32 address = digits.toUInt();
    HmiConfigurationNode node;
    AlarmRegistrationProperties properties;
    AlarmRegistrationRow row;
    QString field;
    int index;
    int language;
    int used;

    if (document.value(QStringLiteral("config.124.0")).toInt() ||
        document.value(QStringLiteral("config.138.count")).toInt()) {
        return fail(error, QStringLiteral("原厂活动条件报警尚未接入可编辑 SM，源文件保持原样。"));
    }
    if (!count && !document.value(QStringLiteral("config.108.count")).toInt()) {
        return true;
    }
    if (count < 1 || count > 511 || document.value(QStringLiteral("config.ec.1")).toInt() != 1 ||
        document.value(QStringLiteral("config.d0")).toInt() || document.value(QStringLiteral("config.134.1")).toInt() ||
        document.value(QStringLiteral("config.108.count")).toInt() != count * languages ||
        document.value(QStringLiteral("config.100.count")).toInt() != count ||
        document.value(QStringLiteral("config.104.count")).toInt() != count ||
        address > 4095 || address + u32(count) > 4096 || digits != QString::number(address) ||
        presentation != QStringLiteral("LB") + digits ||
        document.value(addressPrefix + QStringLiteral("1")).toInt() || document.value(addressPrefix + QStringLiteral("2")).toInt() ||
        document.value(addressPrefix + QStringLiteral("3")).toInt() || document.value(addressPrefix + QStringLiteral("6")).toInt() ||
        document.value(addressPrefix + QStringLiteral("5")).toString() != QStringLiteral("LB") ||
        document.value(addressPrefix + QStringLiteral("7")).toInt() != 1 ||
        !document.value(addressPrefix + QStringLiteral("8")).toString().isEmpty()) {
        return fail(error, QStringLiteral("原厂报警登录超出已核实的本地 LB 位报警、1 秒扫描与多语言行范围。"));
    }
    properties.count = count;
    properties.readAddress = presentation;
    for (index = 0; index < count; ++index) {
        if (document.value(SourceDocument::indexed(QStringLiteral("config.100"), index)).toString() != QStringLiteral("未使用") ||
            document.value(SourceDocument::indexed(QStringLiteral("config.104"), index)).toString() != QStringLiteral("未使用")) {
            return fail(error, QStringLiteral("原厂报警跳转与返回画面引用尚未接入可编辑 SM。"));
        }
        row = AlarmRegistrationRow();
        field = SourceDocument::indexed(QStringLiteral("config.108"), index * languages);
        used = document.value(field + QStringLiteral(".0")).toInt();
        row.used = used == 1;
        for (language = 0; language < languages; ++language) {
            field = SourceDocument::indexed(QStringLiteral("config.108"), index * languages + language);
            if (used < 0 || used > 1 || document.value(field + QStringLiteral(".0")).toInt() != used) {
                return fail(error, QStringLiteral("原厂报警同一行的语言启用状态不同，无法无损导入。"));
            }
            row.messages.insert(project->languages.at(language), document.value(field + QStringLiteral(".1")).toString());
        }
        properties.rows.append(row);
    }
    if (!properties.validate(error)) {
        return false;
    }
    node.id = QStringLiteral("native-alarm-bit");
    node.kind = QStringLiteral("alarm");
    node.name = QStringLiteral("数位地址报警");
    node.active = true;
    node.implemented = true;
    node.properties = properties.toJson();
    project->configurationNodes.append(node);
    return true;
}

/******************************************************************************
 * Function Name   : sourceAlarmControl
 * Description     : Project verified V122 alarm properties without rebuilding the retained preview graph.
 * Input Parameters: document, object prefix and index, languages, model output, diagnostic
 * Return Value    : True for a supported alarm bar, alarm display, or history alarm display.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool sourceAlarmControl(const SourceDocument &document, const QString &prefix, int index,
                              const QStringList &languages, HmiObject *output, QString *error)
{
    const int type = document.value(prefix + QStringLiteral("type")).toInt();
    const QString body = prefix + QStringLiteral("private.");
    const QString frame = prefix + QStringLiteral("child[0].rectangle.");
    const double x = document.value(frame + QStringLiteral("9")).toDouble();
    const double y = document.value(frame + QStringLiteral("10")).toDouble();
    const double w = document.value(frame + QStringLiteral("2")).toDouble();
    const double h = document.value(frame + QStringLiteral("3")).toDouble();
    HmiObject object;
    AlarmBarProperties &bar = object.alarmBar;
    AlarmDisplayProperties &table = object.alarmDisplay;
    AlarmDisplayCaptions captions;
    QString header;
    QString field;
    QColor color;
    int language;

    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(w) || !std::isfinite(h) ||
        std::abs(x) > 65535 || std::abs(y) > 65535 || w < 1 || w > 4096 || h < 1 || h > 4096 ||
        std::abs(w - qRound(w)) > 0.000001 || std::abs(h - qRound(h)) > 0.000001 ||
        document.value(frame + QStringLiteral("0")).toDouble() != 0 ||
        document.value(frame + QStringLiteral("1")).toDouble() != 0 ||
        document.value(prefix + QStringLiteral("child[0].type")).toInt() != 65551 ||
        document.value(frame + QStringLiteral("13")).toString() != QStringLiteral("mFramRect") ||
        document.value(prefix + QStringLiteral("common.touch.0")).toInt() ||
        document.value(prefix + QStringLiteral("common.visibility.0")).toInt() ||
        document.value(prefix + QStringLiteral("common.58.2")).toInt()) {
        return fail(error, QStringLiteral("原厂报警控件的边界、显现条件或通知字段超出已核实范围。"));
    }
    object.geometry = QRect(int(std::floor(x)), int(std::floor(y)), qRound(w), qRound(h));
    object.subpixelOffset = QPointF(x - std::floor(x), y - std::floor(y));
    object.id = QStringLiteral("native-alarm-%1").arg(index);
    object.name = document.value(prefix + QStringLiteral("group.metadata-name")).toString();
    if (type == 19) {
        // The captured Solid form binds its frame and fill colors to two independent cached rectangles.
        object.type = QStringLiteral("alarmbar");
        if (document.value(prefix + QStringLiteral("children.count")).toInt() != 3 ||
            document.value(prefix + QStringLiteral("child[1].rectangle.13")).toString() != QStringLiteral("mBackRect") ||
            document.value(prefix + QStringLiteral("child[2].text.tail.8")).toString() != QStringLiteral("mText") ||
            document.value(body + QStringLiteral("0")).toInt() != 0 || document.value(body + QStringLiteral("2")).toInt() != 1 ||
            document.value(body + QStringLiteral("3")).toInt() != 1 || document.value(body + QStringLiteral("4")).toInt() != 16 ||
            document.value(body + QStringLiteral("7")).toInt() != 1 || document.value(body + QStringLiteral("8")).toInt() != 0 ||
            document.value(body + QStringLiteral("9")).toInt() != 0 || document.value(body + QStringLiteral("10")).toInt() != 1 ||
            document.value(body + QStringLiteral("11")).toInt() != 3 || document.value(body + QStringLiteral("13.count")).toInt()) {
            return fail(error, QStringLiteral("原厂动态报警条的样式、字号、移动或缓存结构超出已核实范围。"));
        }
        bar.backgroundColor = document.value(body + QStringLiteral("1")).value<QColor>().name();
        bar.frameColor = document.value(body + QStringLiteral("5")).value<QColor>().name();
        if (document.value(body + QStringLiteral("1")).value<QColor>() !=
                document.value(prefix + QStringLiteral("child[1].rectangle.6")).value<QColor>() ||
            document.value(body + QStringLiteral("5")).value<QColor>() != document.value(frame + QStringLiteral("6")).value<QColor>() ||
            document.value(body + QStringLiteral("6")).value<QColor>() != QColor(bar.foregroundColor) ||
            document.value(body + QStringLiteral("12")).value<QColor>() != QColor(bar.textColor) || !bar.validate(error)) {
            return fail(error, QStringLiteral("原厂动态报警条的私有颜色与预览副本不一致。"));
        }
    } else {
        object.type = type == 18 ? QStringLiteral("alarmdisplay") : QStringLiteral("historyalarm");
        table.showDate = document.value(body + QStringLiteral("1")).toInt() == 1;
        table.showTime = table.showDate;
        table.fontSize = document.value(body + QStringLiteral("5")).toInt();
        table.rows = document.value(body + QStringLiteral("6")).toInt();
        if (document.value(body + QStringLiteral("columns.count")).toInt() != languages.size() ||
            document.value(body + QStringLiteral("0")).toInt() != 1 ||
            document.value(body + QStringLiteral("1")).toInt() != int(table.showDate) ||
            document.value(body + QStringLiteral("3")).toInt() != int(table.showTime) ||
            document.value(body + QStringLiteral("7")).toString() != QStringLiteral("宋体") ||
            document.value(prefix + QStringLiteral("child[1].rectangle.13")).toString() != QStringLiteral("mTitleRect") ||
            (type == 18 && document.value(body + QStringLiteral("12.count")).toInt())) {
            return fail(error, QStringLiteral("原厂报警显示的字体、语言、日期时间或预览结构超出已核实范围。"));
        }
        table.frameColor = document.value(body + QStringLiteral("4")).value<QColor>().name();
        table.backgroundColor = document.value(body + QStringLiteral("8")).value<QColor>().name();
        table.textColor = document.value(body + QStringLiteral("9")).value<QColor>().name();
        table.titleBackground = document.value(body + QStringLiteral("10")).value<QColor>().name();
        table.titleColor = document.value(body + QStringLiteral("11")).value<QColor>().name();
        table.captions.clear();
        for (language = 0; language < languages.size(); ++language) {
            header = SourceDocument::indexed(body + QStringLiteral("columns"), language);
            if (document.value(header + QStringLiteral(".0")).toInt() != table.fontSize ||
                !document.value(header + QStringLiteral(".1")).toString().isEmpty() ||
                !document.value(header + QStringLiteral(".2")).toString().isEmpty() ||
                document.value(header + QStringLiteral(".4")).toString() != QStringLiteral("宋体")) {
                return fail(error, QStringLiteral("报警列标题含尚未恢复的独立字体或附加字段。"));
            }
            captions.date = document.value(header + QStringLiteral(".3")).toString();
            captions.message = document.value(header + QStringLiteral(".5")).toString();
            captions.time = document.value(header + QStringLiteral(".6")).toString();
            table.captions.insert(languages.at(language), captions);
        }
        if (!table.validate(error)) {
            return false;
        }
    }
    for (const QString &name : (type == 19 ? QStringList{QStringLiteral("1"), QStringLiteral("5")} :
                                QStringList{QStringLiteral("4"), QStringLiteral("8"), QStringLiteral("9"), QStringLiteral("10"), QStringLiteral("11")})) {
        field = body + name;
        color = document.value(field).value<QColor>();
        if (!color.isValid() || color.alpha() != 255) {
            return fail(error, QStringLiteral("原厂报警颜色含尚未恢复的透明度。"));
        }
    }
    if (object.name.isEmpty()) {
        object.name = (type == 19 ? QStringLiteral("动态报警条%1") :
                       type == 18 ? QStringLiteral("报警显示器%1") : QStringLiteral("历史报警显示器%1")).arg(index + 1);
    }
    object.layer = document.value(prefix + QStringLiteral("z")).toDouble();
    *output = object;
    return true;
}

/******************************************************************************
 * Function Name   : sourceAlarmModelMatches
 * Description     : Compare projected alarm properties independently of generated model identities.
 * Input Parameters: original model, resulting model
 * Return Value    : True when the complete alarm registration is unchanged.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool sourceAlarmModelMatches(const HmiProject &left, const HmiProject &right)
{
    const HmiConfigurationNode *a = alarmSourceNode(left);
    const HmiConfigurationNode *b = alarmSourceNode(right);

    return a && b ? a->properties == b->properties : a == b;
}

/******************************************************************************
 * Function Name   : patchSourceAlarmRegistration
 * Description     : Update a retained local bit span and its explicit row values at the original parsed positions.
 * Input Parameters: original model, edited model, typed source update, diagnostic
 * Return Value    : True when the retained registration topology accounts for the complete edit.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool patchSourceAlarmRegistration(const HmiProject &before, const HmiProject &after,
                                         SourceUpdates *updates, QString *error)
{
    const HmiConfigurationNode *oldNode = alarmSourceNode(before);
    const HmiConfigurationNode *node = alarmSourceNode(after);
    const QRegularExpression pattern(QStringLiteral("\\ALB(0|[1-9][0-9]{0,3})\\z"));
    QRegularExpressionMatch match;
    AlarmRegistrationProperties oldProperties;
    AlarmRegistrationProperties properties;
    AlarmRegistrationRow oldRow;
    AlarmRegistrationRow row;
    QString name;
    QString field;
    int index;
    int language;
    int languages;

    if (!oldNode && !node) {
        return true;
    }
    if (!oldNode || !node || before.languages != after.languages || oldNode->id != node->id ||
        oldNode->name != node->name || oldNode->extensions != node->extensions ||
        !AlarmRegistrationProperties::fromJson(oldNode->properties, &oldProperties, error) ||
        !AlarmRegistrationProperties::fromJson(node->properties, &properties, error) ||
        properties.family != 0 || properties.bitType != 0 || properties.dataType != 0 ||
        properties.count != oldProperties.count || properties.scanSeconds != oldProperties.scanSeconds) {
        return fail(error, QStringLiteral("可编辑原厂报警登录须保留原有本地位报警、行数、扫描周期和语言表。"));
    }
    match = pattern.match(properties.readAddress);
    if (!match.hasMatch() || match.captured(1).toUInt() > 4095 ||
        match.captured(1).toUInt() + u32(properties.count) > 4096) {
        return fail(error, QStringLiteral("原厂报警登录仅写入 LB0～LB4095 内的本地位范围。"));
    }
    if (properties.readAddress != oldProperties.readAddress) {
        updates->address(QStringLiteral("config.d4"), properties.readAddress);
    }
    languages = after.languages.size();
    for (index = 0; index < properties.count; ++index) {
        oldRow = oldProperties.rows.at(index);
        row = properties.rows.at(index);
        if (row.limit != oldRow.limit || !row.jumpPageId.isEmpty() || !row.backPageId.isEmpty() ||
            row.messages.keys() != oldRow.messages.keys()) {
            return fail(error, QStringLiteral("报警行的阈值、画面引用或语言成员超出可写范围。"));
        }
        for (language = 0; language < languages; ++language) {
            name = after.languages.at(language);
            field = SourceDocument::indexed(QStringLiteral("config.108"), index * languages + language);
            if (row.used != oldRow.used) {
                updates->set(field + QStringLiteral(".0"), int(row.used));
            }
            if (row.messages.value(name) != oldRow.messages.value(name)) {
                updates->set(field + QStringLiteral(".1"), row.messages.value(name));
            }
        }
    }
    return updates->error.isEmpty() || fail(error, updates->error);
}

/******************************************************************************
 * Function Name   : sourceAlarmObjectType
 * Description     : Identify the three project model alarm control types.
 * Input Parameters: model object type
 * Return Value    : True when this is an alarm display consumer.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool sourceAlarmObjectType(const QString &type)
{
    return type == QStringLiteral("alarmbar") || type == QStringLiteral("alarmdisplay") || type == QStringLiteral("historyalarm");
}

/******************************************************************************
 * Function Name   : writeSourceAlarmControl
 * Description     : Keep the full original preview while updating only its established name, position and mirrored colors.
 * Input Parameters: original and edited objects, source document and prefix, output, diagnostic
 * Return Value    : True when a complete existing record can be rendered without guessing private fields.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool writeSourceAlarmControl(const HmiObject &old, const HmiObject &object, const SourceDocument &document,
                                    const QString &prefix, QByteArray *output, QString *error)
{
    const QString root = prefix + QStringLiteral("child[");
    const QString body = prefix + QStringLiteral("private.");
    const double dx = object.geometry.x() + object.subpixelOffset.x() - old.geometry.x() - old.subpixelOffset.x();
    const double dy = object.geometry.y() + object.subpixelOffset.y() - old.geometry.y() - old.subpixelOffset.y();
    const QColor frame(object.alarmBar.frameColor);
    const QColor background(object.alarmBar.backgroundColor);
    SourceUpdates updates(document);
    AlarmBarProperties writable = old.alarmBar;
    QString key;
    double delta;

    if (old.type != object.type || old.geometry.size() != object.geometry.size() || !object.extensions.isEmpty() ||
        !std::isfinite(dx) || !std::isfinite(dy)) {
        return fail(error, QStringLiteral("原厂报警控件目前支持改名和移动，尺寸和扩展属性仍需原厂对照。"));
    }
    if (object.type == QStringLiteral("alarmbar")) {
        writable.frameColor = frame.name();
        writable.backgroundColor = background.name();
        if (!frame.isValid() || !background.isValid() || frame.alpha() != 255 || background.alpha() != 255 ||
            writable.toJson() != object.alarmBar.toJson()) {
            return fail(error, QStringLiteral("原厂报警条目前仅支持写回已核实的框色和背景色。"));
        }
        if (old.alarmBar.frameColor != object.alarmBar.frameColor) {
            updates.set(body + QStringLiteral("5"), frame);
            updates.set(prefix + QStringLiteral("child[0].rectangle.6"), frame);
        }
        if (old.alarmBar.backgroundColor != object.alarmBar.backgroundColor) {
            updates.set(body + QStringLiteral("1"), background);
            updates.set(prefix + QStringLiteral("child[1].rectangle.6"), background);
        }
    } else if (old.alarmDisplay.toJson() != object.alarmDisplay.toJson()) {
        return fail(error, QStringLiteral("报警显示表的原厂预览缓存重建尚待核实，表头和样式修改请保存到 KSP。"));
    }
    if (old.name != object.name) {
        updates.set(prefix + QStringLiteral("group.metadata-name"), object.name);
    }
    if (dx || dy) {
        // Even an unchanged table preview contains multiple items with independent scene offsets.
        for (auto it = document.values.lowerBound(root); it != document.values.end() && it.key().startsWith(root); ++it) {
            key = it.key();
            if (key.endsWith(QStringLiteral(".rectangle.9")) || key.endsWith(QStringLiteral(".text.tail.10")) ||
                key.endsWith(QStringLiteral(".stroke.3"))) {
                delta = dx;
            } else if (key.endsWith(QStringLiteral(".rectangle.10")) || key.endsWith(QStringLiteral(".text.tail.11")) ||
                       key.endsWith(QStringLiteral(".stroke.4"))) {
                delta = dy;
            } else {
                continue;
            }
            if (delta) {
                updates.set(key, it.value().value.toDouble() + delta);
            }
        }
    }
    *output = updates.render(document.values.value(prefix + QStringLiteral("type")).start,
                             document.values.value(prefix + QStringLiteral("z")).start);
    return !output->isEmpty() || fail(error, updates.error);
}
