#include "native_flow_records.cpp.inc" //20261130-1 add
#include "native_flow_raster.cpp.inc" //20261130-1 add

/******************************************************************************
 * Function Name   : buildNativeFlowParts
 * Description     : Compile one native local flow animation and its ordinary page.
 * Input Parameters: project, output device members, diagnostic
 * Return Value    : True for a complete three-frame payload.
 * Date            : 2026.11.30
 ******************************************************************************/
static bool buildNativeFlowParts(const HmiProject &project, QMap<QString, QByteArray> &parts,
                                 QString *error) //20261130-1 add
{
    constexpr int width = 800;
    constexpr int height = 480;
    constexpr int frameCount = 3;
    constexpr int lengthsStart = 2400;
    QByteArray source, record, packedPage, packedFrame, framesCombined;
    QByteArray page(width * height * 2, char(0)), sheet(72, char(0));
    QByteArray lengths(lengthsStart + 12 * frameCount, char(0));
    QVector<QByteArray> frames;
    u32 actual, aligned;
    int x, y, frameIndex;

    if (!project.validateSinglePageBackend(error) || !buildNativeFlowRecord(project, &record, error) ||
        !exportNativeProjectSource(project, &source, error) || !nativeSingleChartPage(source, sheet, error) ||
        !buildNativeFlowFrames(&frames, error)) {
        return false;
    }
    if (frames.size() != frameCount) {
        *error = QStringLiteral("流动块默认动画需要三个独立相位。");
        return false;
    }
    // Device background uses a one-pixel clear edge on the top and left of the ordinary page.
    for (y = 1; y < height; ++y) {
        for (x = 1; x < width; ++x) {
            qToLittleEndian<u16>(0xc6ff, page.data() + 2 * (y * width + x));
        }
    }
    if (!compressRgb565Frame(page, &packedPage, error)) {
        return false;
    }
    for (frameIndex = 0; frameIndex < frameCount; ++frameIndex) {
        if (!compressRgb565Pixels(frames.at(frameIndex), &packedFrame, error)) {
            return false;
        }
        actual = u32(packedFrame.size());
        aligned = (actual + 31U) & ~31U;
        packedFrame.append(aligned - actual, char(0));
        framesCombined.append(packedFrame);
        qToLittleEndian<u32>(aligned, lengths.data() + lengthsStart + 12 * frameIndex + 4);
        qToLittleEndian<u32>(actual, lengths.data() + lengthsStart + 12 * frameIndex + 8);
    }
    if (!applyNativeControlPixelPadding(packedPage, lengths.mid(lengthsStart), &framesCombined, error)) {
        return false;
    }
    qToLittleEndian<u32>(u32(packedPage.size()), lengths.data());
    qToLittleEndian<u32>(u32(framesCombined.size()), lengths.data() + 800);
    qToLittleEndian<u32>(frameCount, lengths.data() + 1600);
    sheet[2] = 1;
    writeNativeSheetTitle(sheet, project.pageName);
    qToLittleEndian<u16>(width, sheet.data() + 48);
    qToLittleEndian<u16>(height, sheet.data() + 50);
    std::fill_n(sheet.data() + 60, 8, char(0xff));
    qToLittleEndian<u32>(u32(frames.at(0).size() * frameCount), sheet.data() + 68);
    parts.insert(QStringLiteral("AddrPara.dat"), QByteArray(200, char(0)));
    parts.insert(QStringLiteral("SheetPara.dat"), sheet);
    parts.insert(QStringLiteral("PicLenPara.dat"), lengths);
    parts.insert(QStringLiteral("SheetPixel.dat"), packedPage);
    parts.insert(QStringLiteral("ControlPara.dat"), record);
    parts.insert(QStringLiteral("ControlPixel.dat"), framesCombined);
    return true;
}
