/******************************************************************************
 * Function Name   : readNativeMultiStateButton
 * Description     : Map consecutive state values and independent local word addresses.
 * Input Parameters: document, prefix, state count, properties, error
 * Return Value    : True for a mode-five source in the verified layout.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool readNativeMultiStateButton(const SourceDocument &document, const QString &prefix,
                                      int stateCount, MultiStateButtonProperties *properties,
                                      QString *error) //20261129-9 add
{
    const QString base = prefix + QStringLiteral("multi.");
    const int dataType = document.value(base + QStringLiteral("head.0")).toInt();
    const int sameAddress = document.value(base + QStringLiteral("head.1")).toInt();
    const int action = document.value(base + QStringLiteral("operation")).toInt();
    const QRegularExpression localWord(QStringLiteral("\\ALW(0|[1-9][0-9]*)\\z"));
    QString addresses[2];
    QString row;
    QString sourceAddress;
    bool valid;
    u32 number;
    int span;
    int index;
    int state;

    if (dataType < 0 || dataType > 1 || sameAddress < 0 || sameAddress > 1 || action < 0 || action > 5 ||
        stateCount < 2 || stateCount > 32 || document.value(base + QStringLiteral("values.count")).toInt() != stateCount) {
        return fail(error, QStringLiteral("原厂多态按钮仅核实了本地 16 或 32 位无符号字、2 至 32 个连续状态和六项状态操作。"));
    }
    // V5.1 compiles object +0x1E8 to the monitor descriptor and +0x200 to the write descriptor.
    for (index = 0; index < 2; ++index) {
        row = base + QStringLiteral("address%1").arg(index);
        sourceAddress = document.value(row + QStringLiteral(".0")).toString();
        number = sourceAddress.mid(2).toUInt(&valid);
        span = document.value(row + QStringLiteral(".7")).toInt();
        if (!localWord.match(sourceAddress).hasMatch() || !valid || number > 4096 ||
            document.value(row + QStringLiteral(".1")).toInt() != 0 ||
            document.value(row + QStringLiteral(".2")).toInt() != 1 ||
            document.value(row + QStringLiteral(".4")).toString() != sourceAddress.mid(2) ||
            document.value(row + QStringLiteral(".5")).toString() != QStringLiteral("LW") ||
            document.value(row + QStringLiteral(".6")).toInt() != 1 ||
            span < 1 || span > 2) {
            return fail(error, QStringLiteral("原厂多态按钮的监控和写入地址须为有效的本地 LW。"));
        }
        addresses[index] = sourceAddress;
    }
    for (state = 0; state < stateCount; ++state) {
        if (document.value(SourceDocument::indexed(base + QStringLiteral("value"), state)).toDouble() != state) {
            return fail(error, QStringLiteral("原厂多态按钮的逐态数值不等于连续状态编号。"));
        }
    }
    properties->setStateCount(stateCount);
    properties->dataType = dataType;
    properties->monitorAddress = addresses[0];
    properties->writeAddress = addresses[1];
    properties->sameAddress = sameAddress != 0;
    properties->action = action;
    return true;
}

/******************************************************************************
 * Function Name   : loadNativeMultiStateButtonSeed
 * Description     : Decode an original subtype-five object body inside the existing generic source template.
 * Input Parameters: reusable source document, original object, error
 * Return Value    : True with a validated standalone object body and its editable projection.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool loadNativeMultiStateButtonSeed(SourceDocument *seed, HmiObject *original,
                                           QString *error) //20261129-9 add
{
    QFile hostFile(QStringLiteral(":/native/bit-button-default.sm"));
    QFile bodyFile(QStringLiteral(":/native/multistate-button-default.body"));
    SourceDocument host(QByteArray{});
    HmiProject project;
    QString prefix;
    QByteArray body;
    qsizetype first;
    qsizetype last;

    if (!hostFile.open(QIODevice::ReadOnly) || !bodyFile.open(QIODevice::ReadOnly)) {
        return fail(error, QStringLiteral("缺少原厂多态按钮对象体或公共工程模板。"));
    }
    host.bytes = hostFile.readAll();
    body = bodyFile.readAll();
    if (!host.parse() || host.objectPrefixes.size() != 1 || body.isEmpty()) {
        return fail(error, QStringLiteral("原厂多态按钮的模板记录不完整。"));
    }
    prefix = host.objectPrefixes.first();
    first = host.values.value(prefix + QStringLiteral("type")).start;
    last = host.values.value(prefix + QStringLiteral("z")).start;
    if (last <= first) {
        return fail(error, QStringLiteral("原厂多态按钮模板缺少根控件层级字段。"));
    }
    // The resource contains only type through the private fields. Keep the host root and layer envelope.
    seed->bytes = host.bytes.left(first) + body + host.bytes.mid(last);
    if (!seed->parse() || seed->objectPrefixes.size() != 1 ||
        seed->values.value(seed->objectPrefixes.first() + QStringLiteral("z")).start != first + body.size()) {
        return fail(error, QStringLiteral("原厂多态按钮对象体的结束位置与 V122 结构不吻合。"));
    }
    if (!sourceProject(*seed, &project, error)) { return false; }
    if (project.objects.size() != 1 || project.objects.first().type != QStringLiteral("multistate")) {
        return fail(error, QStringLiteral("原厂多态按钮对象体未生成唯一的多态按钮。"));
    }
    *original = project.objects.first();
    return true;
}

/******************************************************************************
 * Function Name   : writeNativeMultiStateButton
 * Description     : Patch a retained mode-five object without changing the state-list layout or dormant fields.
 * Input Parameters: original and current objects, source prefix, languages, source updates, result, error
 * Return Value    : True with an updated original object body.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool writeNativeMultiStateButton(const HmiObject &original, const HmiObject &current,
                                       const QString &prefix, const QStringList &languages,
                                       SourceUpdates &updates, QByteArray *body, QString *error) //20261129-9 add
{
    const MultiStateButtonProperties &before = original.multiStateButton;
    const MultiStateButtonProperties &after = current.multiStateButton;
    const QString base = prefix + QStringLiteral("multi.");
    const BitButtonState *state;
    HmiObject beforeShared = original;
    HmiObject afterShared = current;
    BitButtonState previewBefore;
    BitButtonState previewAfter;
    const qsizetype first = updates.document.values.value(prefix + QStringLiteral("type")).start;
    const qsizetype end = updates.document.values.value(prefix + QStringLiteral("z")).start;
    int i;

    if (end <= first || original.type != current.type || !after.validate(error) ||
        after.stateCount != before.stateCount || !after.monitorAddress.startsWith(QStringLiteral("LW")) ||
        !after.writeAddress.startsWith(QStringLiteral("LW")) || after.common.operation != before.common.operation ||
        after.common.monitorSame != before.common.monitorSame || after.common.monitorType != before.common.monitorType ||
        after.common.bitIndex != before.common.bitIndex || after.common.monitorBitAddress != before.common.monitorBitAddress ||
        after.common.monitorWordAddress != before.common.monitorWordAddress || after.common.macroName != before.common.macroName) {
        return fail(error, QStringLiteral("多态按钮源保存需要固定状态数量、本地 LW 及已核实的编辑属性。"));
    }
    if (before.dataType != after.dataType) {
        updates.set(base + QStringLiteral("head.0"), after.dataType);
    }
    if (before.action != after.action) {
        updates.set(base + QStringLiteral("operation"), after.action);
    }
    if (before.sameAddress != after.sameAddress) {
        updates.set(base + QStringLiteral("head.1"), after.sameAddress);
    }
    if (before.monitorAddress != after.monitorAddress) {
        updates.address(base + QStringLiteral("address0"), after.monitorAddress);
    }
    if (before.writeAddress != after.writeAddress) {
        updates.address(base + QStringLiteral("address1"), after.writeAddress);
    }
    if (before.common.states[0].sameLanguage != after.common.states[0].sameLanguage) {
        updates.set(prefix + QStringLiteral("switch.tail.4"), after.common.states[0].sameLanguage);
    }
    for (i = 0; i < after.stateCount; ++i) {
        state = after.state(i);
        if (state->sameLanguage != after.common.states[0].sameLanguage ||
            state->effect3d != after.common.states[0].effect3d || state->transparent != after.common.states[0].transparent ||
            (i >= 2 && !patchState(before.state(i)->toJson(), state->toJson(), prefix, i, languages, &updates))) {
            return fail(error, QStringLiteral("原厂多态按钮的所有状态须共用同文、立体和透明标志，逐态外观字段须已核实。"));
        }
    }
    beforeShared.type = afterShared.type = QStringLiteral("switch");
    beforeShared.hasBitButtonProperties = afterShared.hasBitButtonProperties = true;
    beforeShared.bitButton = before.common;
    afterShared.bitButton = after.common;
    if (!patchButton(beforeShared, afterShared, prefix, languages, &updates)) {
        return fail(error, QStringLiteral("多态按钮含尚未核实可回存的公共属性。"));
    }
    previewBefore = before.common.states[0];
    previewAfter = after.common.states[0];
    if ((previewBefore.useImage != previewAfter.useImage || previewBefore.picture != previewAfter.picture ||
         previewBefore.picturePng != previewAfter.picturePng || previewBefore.background != previewAfter.background) &&
        !patchControlPreview(beforeShared, afterShared, prefix, &updates)) {
        return fail(error, QStringLiteral("多态按钮的缓存预览子图元无法无损保存。"));
    }
    *body = updates.render(first, end);
    return !body->isEmpty() && (updates.error.isEmpty() || fail(error, updates.error));
}
