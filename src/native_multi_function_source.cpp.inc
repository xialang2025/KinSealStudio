//20261130-5 add: Preserve the V122 multifunction button and its local command descriptors.

/******************************************************************************
 * Function Name   : nativeMultiFunctionAddress
 * Description     : Check the local bit address convention used by the shared writer.
 * Input Parameters: model address, word/bit role
 * Return Value    : True for a canonical local LB or LW address.
 * Date            : 2026.11.30
 ******************************************************************************/
static bool nativeMultiFunctionAddress(const QString &address, bool word)
{
    bool ok;
    const u32 number = address.mid(2).toUInt(&ok, 10);
    const QString family = word ? QStringLiteral("LW") : QStringLiteral("LB");

    return ok && number <= 4095U && address == family + QString::number(number);
}

/******************************************************************************
 * Function Name   : readNativeMultiFunctionCommand
 * Description     : Read active operands using the V5.1 type-38 compiler dispatch.
 * Input Parameters: parsed source, command path, output command
 * Return Value    : True for a supported local coil or constant-write command.
 * Date            : 2026.11.30
 ******************************************************************************/
static bool readNativeMultiFunctionCommand(const SourceDocument &document, const QString &row,
                                            MultiFunctionCommand *command)
{
    const auto field = [&document, &row](const char *key) { return document.value(row + QLatin1String(key)); };
    const int kind = field(".op.0").toInt();
    const int bitOperation = field(".op.2").toInt();
    const int versionFlag = field(".flags.1").toInt();
    const double number = field(".op.6").toDouble();
    MultiFunctionCommand candidate;

    // The native mixed sample writes 0x80 on its word row. Keep that raw byte in the retained source.
    if (field(".op.10").toInt() != 0 || field(".flags.0").toInt() != 0 ||
        (versionFlag != 0 && !(kind == 2 && versionFlag == 0x80))) {
        return false;
    }
    // The branch at 0x870FBC subtracts one from the serialized bit operation.
    if (kind == 1) {
        if (bitOperation < 1 || bitOperation > 4 ||
            !sourceDataGroupAddress(document, row + QStringLiteral(".op.1"), false, candidate.address)) {
            return false;
        }
        candidate.operation = bitOperation - 1;
    } else if (kind == 2) {
        // The original word branch consumes the second address and signed-first data type index.
        if (field(".op.4").toInt() != 2 || field(".op.5").toInt() != 3 ||
            !std::isfinite(number) || number < 0 || number > 65535 || std::trunc(number) != number ||
            !sourceDataGroupAddress(document, row + QStringLiteral(".op.3"), true, candidate.address)) {
            return false;
        }
        candidate.kind = 2;
        candidate.operation = 1;
        candidate.value = QString::number(u32(number));
    } else {
        return false;
    }
    *command = candidate;
    return true;
}

/******************************************************************************
 * Function Name   : nativeMultiFunctionCommands
 * Description     : Match retained rows to edits and clone only a proven row of the same command kind.
 * Input Parameters: original and edited command lists, parsed source, list path, output updates
 * Return Value    : True with a complete counted command block and untouched inactive operands.
 * Date            : 2026.11.30
 ******************************************************************************/
static bool nativeMultiFunctionCommands(const QVector<MultiFunctionCommand> &before,
                                        const QVector<MultiFunctionCommand> &after,
                                        const QString &list, SourceUpdates *updates)
{
    const SourceDocument &document = updates->document;
    const QString countField = list + QStringLiteral(".count");
    SourceUpdates rowUpdates(document);
    QByteArray block;
    QByteArray rowBytes;
    QSet<int> used;
    QVector<int> matches;
    MultiFunctionCommand command;
    MultiFunctionCommand expected;
    QString row;
    int source;
    int i;
    int slot;
    bool ok;
    u32 number;

    if (before.isEmpty() || after.isEmpty() || after.size() > 7) {
        return false;
    }
    matches.fill(-1, after.size());
    // Reserve all exact matches first so a changed row cannot consume another row's opaque bytes.
    for (slot = 0; slot < after.size(); ++slot) {
        for (i = 0; i < before.size(); ++i) {
            if (!used.contains(i) && before.at(i).toJson() == after.at(slot).toJson()) {
                matches[slot] = i;
                used.insert(i);
                break;
            }
        }
    }
    appendWord(&block, u32(after.size()));
    for (slot = 0; slot < after.size(); ++slot) {
        command = after.at(slot);
        expected.kind = command.kind;
        expected.operation = command.operation;
        expected.address = command.address;
        expected.value = QStringLiteral("1");
        if (command.kind == 2) {
            number = command.value.toUInt(&ok, 10);
            if (command.operation != 1 || !ok || number > 65535U) {
                return false;
            }
            expected.value = command.value;
        } else if (command.kind != 0 || command.operation < 0 || command.operation > 3) {
            return false;
        }
        if (command.toJson() != expected.toJson() || !nativeMultiFunctionAddress(command.address, command.kind == 2)) {
            return false;
        }

        source = matches.at(slot);
        if (source < 0) {
            // New or edited commands inherit a row of the same kind, preferring an unclaimed one.
            for (i = 0; i < before.size(); ++i) {
                if (before.at(i).kind != command.kind) {
                    continue;
                }
                if (source < 0 || !used.contains(i)) {
                    source = i;
                }
                if (!used.contains(i)) {
                    break;
                }
            }
        }
        if (source < 0) {
            return false;
        }
        used.insert(source);
        row = SourceDocument::indexed(list, source);
        rowUpdates.replacements.clear();
        if (command.address != before.at(source).address) {
            rowUpdates.address(row + (command.kind == 0 ? QStringLiteral(".op.1") : QStringLiteral(".op.3")), command.address);
        }
        if (command.kind == 0 && command.operation != before.at(source).operation) {
            rowUpdates.set(row + QStringLiteral(".op.2"), command.operation + 1);
        }
        if (command.kind == 2 && command.value.toDouble() != before.at(source).value.toDouble()) {
            rowUpdates.set(row + QStringLiteral(".op.6"), command.value.toDouble());
        }
        rowBytes = rowUpdates.render(document.values.value(row + QStringLiteral(".op.0")).start,
                                     document.values.value(row + QStringLiteral(".flags.1")).end);
        if (rowBytes.isEmpty()) {
            return false;
        }
        block.append(rowBytes);
    }
    row = SourceDocument::indexed(list, before.size() - 1);
    updates->replacements.insert(document.values.value(countField).start,
                                 qMakePair(document.values.value(row + QStringLiteral(".flags.1")).end, block));
    return true;
}

/******************************************************************************
 * Function Name   : sourceNativeMultiFunction
 * Description     : Restore a V122 button with the original system image, caption, and ordered local commands.
 * Input Parameters: source document, root path, object index, output object, diagnostic
 * Return Value    : True when the verified type-38 fields are fully represented.
 * Date            : 2026.11.30
 ******************************************************************************/
static bool sourceNativeMultiFunction(const SourceDocument &document, const QString &prefix, int index,
                                      HmiObject *output, QString *error)
{
    const QString body = prefix + QStringLiteral("private.");
    const QString rect = prefix + QStringLiteral("child[0].rectangle.");
    const QString pixmap = prefix + QStringLiteral("child[1].pixmap.");
    const QString caption = prefix + QStringLiteral("child[2].");
    const QString captionRow = body + QStringLiteral("text[0][0].");
    const QString art = body + QStringLiteral("image[0].");
    const QString artwork = QStringLiteral(":/btn/images/switch_ON.kvg");
    const auto field = [&document](const QString &path, const char *key) {
        return document.value(path + QLatin1String(key));
    };
    const double x = field(pixmap, "2").toDouble(), y = field(pixmap, "3").toDouble();
    const double width = field(pixmap, "4").toDouble(), height = field(pixmap, "5").toDouble();
    const double rectX = field(rect, "0").toDouble(), rectY = field(rect, "1").toDouble();
    const double rectOriginX = field(rect, "9").toDouble(), rectOriginY = field(rect, "10").toDouble();
    const bool localRectangle = rectX == 0 && rectY == 0 && rectOriginX == x && rectOriginY == y;
    const bool sceneRectangle = rectX == x && rectY == y && rectOriginX == 0 && rectOriginY == 0;
    const double textX = field(caption, "text.head.0").toDouble(), textY = field(caption, "text.head.1").toDouble();
    const double textOriginX = field(caption, "text.tail.10").toDouble(), textOriginY = field(caption, "text.tail.11").toDouble();
    const bool localCaption = textX == 0 && textY == 0 && textOriginX == x && textOriginY == y;
    const bool sceneCaption = textX == x && textY == y && textOriginX == 0 && textOriginY == 0;
    const int count = field(body, "command.count").toInt();
    const QString language = document.value(QStringLiteral("system.164[0]")).toString();
    const QColor textColor = field(captionRow, "0").value<QColor>();
    const QString fontFamily = field(captionRow, "1").toString();
    const int fontSize = field(captionRow, "3").toInt();
    const QString text = field(captionRow, "4").toString();
    const QColor background = field(art, "4").value<QColor>();
    const int opacity = field(art, "3").toInt();
    HmiObject object;
    BitButtonState &state = object.multiFunctionButton.common.states[0];
    MultiFunctionCommand command;
    QString row;
    int slot;

    if (output == nullptr || document.value(QStringLiteral("header.1")).toInt() != 122 ||
        field(prefix, "type").toInt() != 38 || field(prefix, "children.count").toInt() != 3 ||
        document.value(QStringLiteral("system.164.count")).toInt() != 1 || language.isEmpty() ||
        !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(width) || !std::isfinite(height) ||
        std::abs(x) > 32768 || std::abs(y) > 32768 || width < 1 || height < 1 || width > 800 || height > 480 ||
        std::trunc(x) != x || std::trunc(y) != y || std::trunc(width) != width || std::trunc(height) != height ||
        field(prefix, "common.visibility.0").toInt() != 0 || field(prefix, "common.touch.0").toInt() != 0 ||
        field(prefix, "common.58.2").toInt() != 0 || field(prefix, "common.118.1").toInt() != 0 ||
        field(body, "head.0").toInt() != 0 || !field(body, "head.1").toString().isEmpty() ||
        !field(body, "head.2").toString().isEmpty() || field(body, "head.3").toInt() != 0 ||
        field(body, "text.count").toInt() != 1 || field(body, "text[0].count").toInt() != 1 ||
        field(body, "image.count").toInt() != 1 || field(art, "0").toInt() != 1 ||
        field(art, "1").toString() != artwork || field(art, "2").toInt() != 0 ||
        field(captionRow, "2").toInt() != 0 || !textColor.isValid() || !background.isValid() ||
        opacity < 0 || opacity > 255 || fontSize < 1 || fontSize > 128 ||
        field(body, "tail.1").toInt() != 0 || field(body, "tail.2").toInt() != 0 ||
        field(body, "tail.3").toInt() != 0 || field(body, "tail.4").toInt() != 0 ||
        field(body, "tail.5").toInt() != 0 || field(body, "tail.6").toInt() != 0 ||
        field(body, "values.count").toInt() != 0 || field(body, "end.0").toInt() != 0 ||
        field(body, "end.1").toInt() != 0 || field(body, "end.2").toInt() != 0 ||
        field(body, "end.3").toInt() != 0 || field(body, "end.4").toInt() != 1 ||
        field(body, "end.5").toInt() != 0 || field(body, "end.6").toInt() != 0 ||
        field(body, "end.7").toInt() != 0 || count < 1 || count > 7) {
        return fail(error, QStringLiteral("多功能按钮当前支持 V122 单语言、单态系统图和无活动权限的本地命令。"));
    }

    // Resaving in V5.1 can flatten the rectangle and text translations into their local coordinates.
    if (field(prefix, "child[0].type").toInt() != 0x1000f || field(prefix, "child[1].type").toInt() != 13 ||
        field(prefix, "child[2].type").toInt() != 0x10016 || (!localRectangle && !sceneRectangle) ||
        field(rect, "2").toDouble() != rectX + width || field(rect, "3").toDouble() != rectY + height ||
        field(rect, "labels.count").toInt() != 0 || field(pixmap, "labels.count").toInt() != 0 ||
        field(caption, "text.labels.count").toInt() != 0 || field(pixmap, "0").toString() != artwork ||
        field(pixmap, "1").toDouble() != 0 || field(pixmap, "6").toDouble() != x ||
        field(pixmap, "7").toDouble() != y || (!localCaption && !sceneCaption) ||
        field(caption, "text.head.2").toDouble() != width ||
        field(caption, "text.head.3").toDouble() != height || field(caption, "text.head.4").toString() != text ||
        field(caption, "font.family").toString() != fontFamily || field(caption, "font.tail.1").toInt() != fontSize ||
        field(caption, "text.tail.0").value<QColor>() != textColor) {
        return fail(error, QStringLiteral("多功能按钮的矩形、系统图或文字预览与私有字段不一致。"));
    }

    object.multiFunctionButton.commands.clear();
    for (slot = 0; slot < count; ++slot) {
        row = SourceDocument::indexed(body + QStringLiteral("command"), slot);
        if (!readNativeMultiFunctionCommand(document, row, &command)) {
            return fail(error, QStringLiteral("多功能按钮支持本地线圈操作及本地 U16 常量写入。第 %1 条命令无法无损映射。")
                                   .arg(slot + 1));
        }
        object.multiFunctionButton.commands.append(command);
    }

    object.id = QStringLiteral("native-multi-function-%1").arg(index);
    object.type = QStringLiteral("multifunction");
    object.name = field(prefix, "group.metadata-name").toString();
    if (object.name.isEmpty()) {
        object.name = QStringLiteral("多功能按钮%1").arg(index + 1);
    }
    object.geometry = QRect(int(x), int(y), int(width), int(height));
    state.text.fontFamily = fontFamily.isEmpty() ? QStringLiteral("宋体") : fontFamily;
    state.text.fontSize = fontSize;
    state.text.textColor = textColor;
    state.text.languageTexts.insert(language, text);
    state.sharedText = text;
    state.background = background;
    state.opacity = opacity;
    object.text = text;
    if (!object.multiFunctionButton.validate(error)) {
        return false;
    }
    *output = object;
    return true;
}

/******************************************************************************
 * Function Name   : writeNativeMultiFunction
 * Description     : Update editable fields and synchronize the retained editor preview without replacing opaque operands.
 * Input Parameters: original and edited objects, source document, root path, recorded body end, output body, diagnostic
 * Return Value    : True with the complete object body and all unedited bytes unchanged.
 * Date            : 2026.11.30
 ******************************************************************************/
static bool writeNativeMultiFunction(const HmiObject &before, const HmiObject &after,
                                     const SourceDocument &document, const QString &prefix,
                                     qsizetype bodyEnd, QByteArray *output, QString *error)
{
    const QString body = prefix + QStringLiteral("private.");
    const QString rect = prefix + QStringLiteral("child[0].rectangle.");
    const QString pixmap = prefix + QStringLiteral("child[1].pixmap.");
    const QString caption = prefix + QStringLiteral("child[2].");
    const QString captionRow = body + QStringLiteral("text[0][0].");
    const QString art = body + QStringLiteral("image[0].");
    const QString language = document.value(QStringLiteral("system.164[0]")).toString();
    const qsizetype bodyStart = document.values.value(prefix + QStringLiteral("type")).start;
    const bool absoluteRectangle = document.value(rect + QStringLiteral("9")).toDouble() == 0 &&
                                   document.value(rect + QStringLiteral("10")).toDouble() == 0 &&
                                   !before.geometry.topLeft().isNull();
    const bool absoluteCaption = document.value(caption + QStringLiteral("text.tail.10")).toDouble() == 0 &&
                                 document.value(caption + QStringLiteral("text.tail.11")).toDouble() == 0 &&
                                 !before.geometry.topLeft().isNull();
    const int x = after.geometry.x(), y = after.geometry.y();
    const int width = after.geometry.width(), height = after.geometry.height();
    const MultiFunctionButtonProperties &oldProperties = before.multiFunctionButton;
    const MultiFunctionButtonProperties &properties = after.multiFunctionButton;
    const BitButtonState &oldState = oldProperties.common.states[0];
    const BitButtonState &state = properties.common.states[0];
    const QString text = state.text.languageTexts.value(language);
    MultiFunctionButtonProperties expected = oldProperties;
    BitButtonState &expectedState = expected.common.states[0];
    SourceUpdates updates(document);
    QByteArray encoded;

    expectedState.text.fontFamily = state.text.fontFamily;
    expectedState.text.fontSize = state.text.fontSize;
    expectedState.text.textColor = state.text.textColor;
    expectedState.text.languageTexts.insert(language, text);
    if (state.sharedText == text) {
        expectedState.sharedText = text;
    }
    expectedState.background = state.background;
    expectedState.opacity = state.opacity;
    expected.commands = properties.commands;
    if (output == nullptr || bodyEnd <= bodyStart || before.type != QStringLiteral("multifunction") || after.type != before.type ||
        !after.subpixelOffset.isNull() || after.hasAppearanceFlip() || !after.address.isEmpty() ||
        (after.text != before.text && after.text != text) || !after.extensions.isEmpty() ||
        after.hasBitButtonProperties || after.hasStaticTextProperties || after.hasNumberDisplayProperties ||
        x < -32768 || x > 32768 || y < -32768 || y > 32768 || width < 1 || height < 1 || width > 800 || height > 480 ||
        state.text.fontSize < 1 ||
        state.text.fontSize > 128 || std::trunc(state.text.fontSize) != state.text.fontSize || !properties.validate(error)) {
        return fail(error, QStringLiteral("多功能按钮源保存须使用完整的原厂单态记录和本地命令。"));
    }
    if (!nativeMultiFunctionCommands(oldProperties.commands, properties.commands, body + QStringLiteral("command"), &updates)) {
        return fail(error, QStringLiteral("多功能按钮 SM 须保留可对应的命令原厂记录，目前支持本地线圈与 U16 常量写入。"));
    }
    if (expected.toJson() != properties.toJson()) {
        return fail(error, QStringLiteral("多功能按钮包含未映射的外观、权限或监视属性修改。"));
    }

    if (before.name != after.name) {
        updates.set(prefix + QStringLiteral("group.metadata-name"), after.name);
    }
    if (oldState.text.fontFamily != state.text.fontFamily) {
        updates.set(captionRow + QStringLiteral("1"), state.text.fontFamily);
        updates.set(caption + QStringLiteral("font.family"), state.text.fontFamily);
    }
    if (oldState.text.fontSize != state.text.fontSize) {
        updates.set(captionRow + QStringLiteral("3"), int(state.text.fontSize));
        updates.set(caption + QStringLiteral("font.tail.1"), int(state.text.fontSize));
    }
    if (oldState.text.textColor != state.text.textColor) {
        updates.set(captionRow + QStringLiteral("0"), state.text.textColor);
        updates.set(caption + QStringLiteral("text.tail.0"), state.text.textColor);
    }
    if (oldState.sharedText != text) {
        updates.set(captionRow + QStringLiteral("4"), text);
        updates.set(caption + QStringLiteral("text.head.4"), text);
    }
    if (oldState.background != state.background) {
        updates.set(art + QStringLiteral("4"), state.background);
    }
    if (oldState.opacity != state.opacity) {
        updates.set(art + QStringLiteral("3"), state.opacity);
    }
    if (before.geometry.topLeft() != after.geometry.topLeft()) {
        if (absoluteRectangle) {
            updates.set(rect + QStringLiteral("0"), double(x));
            updates.set(rect + QStringLiteral("1"), double(y));
        } else {
            updates.set(rect + QStringLiteral("9"), double(x));
            updates.set(rect + QStringLiteral("10"), double(y));
        }
        updates.set(pixmap + QStringLiteral("2"), double(x));
        updates.set(pixmap + QStringLiteral("3"), double(y));
        updates.set(pixmap + QStringLiteral("6"), double(x));
        updates.set(pixmap + QStringLiteral("7"), double(y));
        if (absoluteCaption) {
            updates.set(caption + QStringLiteral("text.head.0"), double(x));
            updates.set(caption + QStringLiteral("text.head.1"), double(y));
        } else {
            updates.set(caption + QStringLiteral("text.tail.10"), double(x));
            updates.set(caption + QStringLiteral("text.tail.11"), double(y));
        }
    }
    if (before.geometry.size() != after.geometry.size() || (absoluteRectangle && before.geometry != after.geometry)) {
        updates.set(rect + QStringLiteral("2"), double(width + (absoluteRectangle ? x : 0)));
        updates.set(rect + QStringLiteral("3"), double(height + (absoluteRectangle ? y : 0)));
    }
    if (before.geometry.size() != after.geometry.size()) {
        updates.set(pixmap + QStringLiteral("4"), double(width));
        updates.set(pixmap + QStringLiteral("5"), double(height));
        updates.set(caption + QStringLiteral("text.head.2"), double(width));
        updates.set(caption + QStringLiteral("text.head.3"), double(height));
    }
    encoded = updates.render(bodyStart, bodyEnd);
    if (encoded.isEmpty()) {
        return fail(error, updates.error);
    }
    *output = std::move(encoded);
    return true;
}
