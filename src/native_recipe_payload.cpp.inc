#include "native_recipe_records.cpp.inc" //20261130-7 add

/******************************************************************************
 * Function Name   : buildNativeRecipePayload
 * Description     : Compile a firmware-drawn recipe table and its editable source and value table.
 * Input Parameters: project, segment destination, diagnostic
 * Return Value    : True for a validated twelve-file recipe project.
 * Date            : 2026.11.30
 ******************************************************************************/
static bool buildNativeRecipePayload(const HmiProject &project, QVector<QByteArray> *payloads,
                                     QString *error) //20261130-7 add
{
    constexpr int width = 800;
    constexpr int height = 480;
    QByteArray sheet(72, char(0)), lengths(2400, char(0)), rawPage(width * height * 2, char(0));
    QByteArray source, page, collect, recipe, control;
    QVector<QByteArray> generated;
    u16 language;
    int x, y;

    if (!project.validateSinglePageBackend(error, true, true) ||
        !buildNativeRecipeRecords(project, &recipe, &control, error) ||
        !exportNativeProjectSource(project, &source, error) ||
        !buildNativeRecipeCollector(source, &collect, error) ||
        !nativeSingleChartPage(source, sheet, error) ||
        !loadPayloads(&generated, error) ||
        !applyNativeDeviceSystemSettings(source, &generated[0], error) ||
        !nativeProjectInitialLanguageIndex(project, &language, error, true)) {
        return false;
    }
    for (y = 1; y < height; ++y) {
        for (x = 1; x < width; ++x) {
            qToLittleEndian<u16>(0xc6ff, rawPage.data() + 2 * (y * width + x));
        }
    }
    if (!compressRgb565Frame(rawPage, &page, error)) {
        return false;
    }
    // The table is drawn by the firmware. The page has one control record and no indexed sprites.
    qToLittleEndian<u32>(u32(page.size()), lengths.data());
    sheet[2] = 1;
    writeNativeSheetTitle(sheet, project.pageName);
    qToLittleEndian<u16>(width, sheet.data() + 48);
    qToLittleEndian<u16>(height, sheet.data() + 50);
    std::fill_n(sheet.data() + 60, 8, char(0xff));
    qToLittleEndian<u16>(language, generated[0].data() + 2172);
    qToLittleEndian<u16>(u16(project.languages.size()), generated[0].data() + 2174);
    generated[1] = sheet;
    generated[3] = collect;
    generated[4] = QByteArray(200, char(0));
    generated[5] = lengths;
    generated[7] = qCompress(source, 9);
    generated[8] = page;
    generated.append(control);
    generated.append(recipe);
    if (!validateDevicePayloadStructure(generated, error)) {
        return false;
    }
    *payloads = std::move(generated);
    return true;
}
