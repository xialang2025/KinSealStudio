//20261130-7 add: Preserve the local collector stored alongside the V122 recipe display.

/******************************************************************************
 * Function Name   : buildNativeRecipeCollector
 * Description     : Encode the original recipe project's local C30Multi collector.
 * Input Parameters: validated native source snapshot, output segment, diagnostic
 * Return Value    : True after publishing an empty or verified C30Multi Collect.dat segment.
 * Date            : 2026.11.30
 ******************************************************************************/
bool buildNativeRecipeCollector(const QByteArray &source, QByteArray *collect,
                                 QString *error) //20261130-7 add
{
    constexpr qsizetype itemStride = 0x28;
    const QByteArray emptyCount(4, char(0));
    QList<NativeSourceFieldSpan> fields;
    QMap<QString, qsizetype> boundaries;
    NativeSourceFieldSpan field;
    QByteArray group, flags, result(1424, char(0));
    qsizetype groupStart, groupEnd, flagsStart, flagsEnd;
    int index;

    if (collect == nullptr || !inspectNativeProjectSourceFields(source, &fields, error)) {
        return false;
    }
    Q_FOREACH (field, fields) {
        if (field.path == QStringLiteral("config.cc.count") || field.path == QStringLiteral("config.d0") ||
            field.path == QStringLiteral("config.cc-again.count") || field.path == QStringLiteral("config.29c")) {
            boundaries.insert(field.path, field.start);
        }
    }
    groupStart = boundaries.value(QStringLiteral("config.cc.count"), -1);
    groupEnd = boundaries.value(QStringLiteral("config.d0"), -1);
    flagsStart = boundaries.value(QStringLiteral("config.cc-again.count"), -1);
    flagsEnd = boundaries.value(QStringLiteral("config.29c"), -1);
    if (groupStart < 0 || groupEnd <= groupStart || flagsStart < groupEnd || flagsEnd <= flagsStart ||
        flagsEnd > source.size()) {
        if (error != nullptr) {
            *error = QStringLiteral("配方工程中的采集段边界无效。");
        }
        return false;
    }

    group = source.mid(groupStart, groupEnd - groupStart);
    flags = source.mid(flagsStart, flagsEnd - flagsStart);
    if (group == emptyCount && flags == emptyCount) {
        *collect = std::move(result);
        return true;
    }
    // The full original profile fixes the local address, storage mode and all three item descriptors.
    if (group.size() != 287 || flags != QByteArrayLiteral("\0\0\0\1\0") ||
        QCryptographicHash::hash(group, QCryptographicHash::Sha256).toHex() !=
            QByteArrayLiteral("ac555fb1b4f2e940a4da2555249369cbf3ba312e66cee4e0fea1e66e2bd5ca96")) {
        if (error != nullptr) {
            *error = QStringLiteral("配方工程的采集组超出已核验的 C30Multi 三项本地周期采样范围。");
        }
        return false;
    }

    result[0x02] = 3;    // Acquire three adjacent U16 words, starting at LW0.
    result[0x06] = 1;    // Enable collection. The zero trigger selector at +0x03 selects periodic sampling.
    result[0x0c] = 1;    // Collect at one-second intervals.
    result[0x0e] = 1;    // Native inactive minute interval.
    result[0x10] = 90;   // Native inactive notification threshold.
    qToLittleEndian<u32>(100U, result.data() + 0x14); // Retain 100 samples in the ring.
    result[0x21] = 'B';  // Inactive local trigger descriptor.
    result[0x45] = 'W';  // Active local read descriptor. Zero ordinal selects LW0.
    result[0x69] = 'B';  // Inactive local notification descriptor.
    for (index = 0; index < 3; ++index) {
        result[0x8d + itemStride * index] = 4; // Decimal display size of data_0 through data_2.
        result.replace(0xa0 + itemStride * index, 6, QByteArrayLiteral("data_") + QByteArray::number(index));
    }
    *collect = std::move(result);
    return true;
}
