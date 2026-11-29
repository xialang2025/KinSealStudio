#include "native_history_data_records.cpp.inc" //20261129-30 add

/******************************************************************************
 * Function Name   : buildNativeHistoryDataPayload
 * Description     : Compile the default local collector table into a complete native device package.
 * Input Parameters: source project, device payload destination, diagnostic
 * Return Value    : True when all twelve members pass structural and archived-source verification.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool buildNativeHistoryDataPayload(const HmiProject &project, QVector<QByteArray> *payloads,
                                          QString *error) //20261129-30 add
{
    constexpr int width = 800;
    constexpr int height = 480;
    const QString captions[] = {QStringLiteral("时间"), QStringLiteral("日期"), QStringLiteral("data_0")};
    QByteArray sheet(72, char(0)), lengths(2412, char(0)), rawPage(width * height * 2, char(0));
    QByteArray source, page, frame, packed, collect, control;
    QVector<QByteArray> generated;
    QString diagnostic;
    u32 actual, aligned;
    int x, y;

    if (error == nullptr) {
        error = &diagnostic;
    }
    if (!project.validateSinglePageBackend(error, true, true) ||
        !buildNativeHistoryDataRecords(project, &collect, &control, error)) {
        return false;
    }
    if (deviceTargetIdentityByte(project.targetModel) < 0 || project.nativeSourceSnapshot.isEmpty()) {
        *error = QStringLiteral("历史数据显示需要已核实的 800×480 原厂工程。");
        return false;
    }
    if (!exportNativeProjectSource(project, &source, error) || !nativeSingleChartPage(source, sheet, error) ||
        !loadPayloads(&generated, error) || !applyNativeDeviceSystemSettings(source, &generated[0], error) ||
        !buildNativeTableFrame(project.objects.first().geometry, 0x0600, true, captions, &frame, error)) {
        return false;
    }
    for (y = 1; y < height; ++y) {
        for (x = 1; x < width; ++x) {
            qToLittleEndian<u16>(0xc6ff, rawPage.data() + 2 * (y * width + x));
        }
    }
    if (!compressRgb565Frame(rawPage, &page, error) || !compressRgb565Pixels(frame, &packed, error)) {
        return false;
    }
    actual = u32(packed.size());
    aligned = (actual + 31U) & ~31U;
    packed.append(aligned - actual, char(0));
    qToLittleEndian<u32>(u32(page.size()), lengths.data());
    qToLittleEndian<u32>(aligned, lengths.data() + 800);
    qToLittleEndian<u32>(1, lengths.data() + 1600);
    qToLittleEndian<u32>(aligned, lengths.data() + 2404);
    qToLittleEndian<u32>(actual, lengths.data() + 2408);
    if (!applyNativeControlPixelPadding(page, lengths.mid(2400), &packed, error)) {
        return false;
    }
    sheet[2] = 1;
    writeNativeSheetTitle(sheet, project.pageName);
    qToLittleEndian<u16>(width, sheet.data() + 48);
    qToLittleEndian<u16>(height, sheet.data() + 50);
    std::fill_n(sheet.data() + 60, 8, char(0xff));
    qToLittleEndian<u32>(u32(frame.size()), sheet.data() + 68);
    qToLittleEndian<u16>(0, generated[0].data() + 2172);
    qToLittleEndian<u16>(1, generated[0].data() + 2174);
    generated[1] = sheet;
    generated[3] = collect;
    generated[4] = QByteArray(200, char(0));
    generated[5] = lengths;
    generated[7] = qCompress(source, 9);
    generated[8] = page;
    generated.append(control);
    generated.append(packed);
    if (!validateDevicePayloadStructure(generated, error)) {
        return false;
    }
    *payloads = std::move(generated);
    return true;
}
