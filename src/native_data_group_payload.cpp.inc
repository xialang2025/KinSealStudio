#include "native_data_group_records.cpp.inc" //20261129-31 add

/******************************************************************************
 * Function Name   : buildNativeDataGroupParts
 * Description     : Generate a default ordinary page and a single local data group sprite.
 * Input Parameters: project, output member map, diagnostic
 * Return Value    : True after compiling the control, page and image index.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool buildNativeDataGroupParts(const HmiProject &project, QMap<QString, QByteArray> &parts,
                                      QString *error) //20261129-31 add
{
    constexpr int width = 800;
    constexpr int height = 480;
    QByteArray source, record, frame, packedPage, packedFrame;
    QByteArray page(width * height * 2, char(0)), sheet(72, char(0)), lengths(2412, char(0));
    u32 actual, aligned;
    int x, y;

    if (!project.validateSinglePageBackend(error) || !buildNativeDataGroupRecord(project, &record, error) ||
        !exportNativeProjectSource(project, &source, error) || !nativeSingleChartPage(source, sheet, error) ||
        !paintNativeDataGroupFrame(source, &frame, error)) {
        return false;
    }

    // The native ordinary page leaves the top row and left column clear.
    for (y = 1; y < height; ++y) {
        for (x = 1; x < width; ++x) {
            qToLittleEndian<u16>(0xc6ff, page.data() + 2 * (y * width + x));
        }
    }
    if (!compressRgb565Frame(page, &packedPage, error) || !compressRgb565Pixels(frame, &packedFrame, error)) {
        return false;
    }
    actual = u32(packedFrame.size());
    aligned = (actual + 31U) & ~31U;
    packedFrame.append(aligned - actual, char(0));
    qToLittleEndian<u32>(u32(packedPage.size()), lengths.data());
    qToLittleEndian<u32>(aligned, lengths.data() + 800);
    qToLittleEndian<u32>(1, lengths.data() + 1600);
    qToLittleEndian<u32>(aligned, lengths.data() + 2404);
    qToLittleEndian<u32>(actual, lengths.data() + 2408);
    if (!applyNativeControlPixelPadding(packedPage, lengths.mid(2400), &packedFrame, error)) {
        return false;
    }
    sheet[2] = 1;
    writeNativeSheetTitle(sheet, project.pageName);
    qToLittleEndian<u16>(width, sheet.data() + 48);
    qToLittleEndian<u16>(height, sheet.data() + 50);
    std::fill_n(sheet.data() + 60, 8, char(0xff));
    qToLittleEndian<u32>(u32(frame.size()), sheet.data() + 68);
    parts.insert(QStringLiteral("AddrPara.dat"), QByteArray(200, char(0)));
    parts.insert(QStringLiteral("SheetPara.dat"), sheet);
    parts.insert(QStringLiteral("PicLenPara.dat"), lengths);
    parts.insert(QStringLiteral("SheetPixel.dat"), packedPage);
    parts.insert(QStringLiteral("ControlPara.dat"), record);
    parts.insert(QStringLiteral("ControlPixel.dat"), packedFrame);
    return true;
}
