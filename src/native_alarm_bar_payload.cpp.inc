#include "native_local_alarm_tables.cpp.inc"

/******************************************************************************
 * Function Name   : buildNativeAlarmBarProjectPayload
 * Description     : Compile the verified local-bit alarm bar without importing any vendor compiled asset.
 * Input Parameters: project, output segments, diagnostic
 * Return Value    : True after complete device package validation.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool buildNativeAlarmBarProjectPayload(const HmiProject &project, QVector<QByteArray> *payloads,
                                              QString *error) //20261129-22 add
{
    constexpr int screenWidth = 800;
    constexpr int screenHeight = 480;
    constexpr int width = 320;
    constexpr int height = 60;
    constexpr u32 frameBytes = width * height * 2U;
    const QRect screen(0, 0, screenWidth, screenHeight);
    const HmiObject &object = project.objects.first();
    const AlarmBarProperties &bar = object.alarmBar;
    QColor edge(bar.frameColor);
    QColor fill(bar.backgroundColor);
    QColor fg(bar.foregroundColor);
    QColor text(bar.textColor);
    QByteArray rawPage(screenWidth * screenHeight * 2, char(0));
    QByteArray frame(frameBytes, char(0)), sheet(72, char(0)), lengths(2412, char(0)), control(640, char(0));
    QByteArray source, page, pixels, parameters, messages;
    QVector<QByteArray> generated;
    QString diagnostic;
    u32 actual;
    u32 aligned;
    u16 edgePixels;
    u16 interiorPixels;
    int x;
    int y;

    if (!error) { error = &diagnostic; }
    if (!project.validateModel(error)) { return false; }
    if (project.pageCount() != 1 || project.activePageKind != QStringLiteral("normal") ||
        project.activePageId != project.startupPageId || project.activePageNumber.value_or(0) != 0 ||
        QSize(project.pageWidth, project.pageHeight) != screen.size() || !project.activePageBackground.isDefault() ||
        deviceTargetIdentityByte(project.targetModel) < 0 || !project.connections.isEmpty() ||
        !project.macros.isEmpty() || !project.pictures.isEmpty() || !project.animations.isEmpty() ||
        !project.references.isEmpty() || project.nativeSourceSnapshot.isEmpty() ||
        object.geometry.size() != QSize(width, height) || !screen.contains(object.geometry) ||
        !object.subpixelOffset.isNull() || object.hasAppearanceFlip() || !object.extensions.isEmpty() ||
        bar.pattern != 1 || bar.visibility.visibilityEnabled || !edge.isValid() || !fill.isValid() ||
        !fg.isValid() || !text.isValid() || edge.alpha() != 255 || fill.alpha() != 255 ||
        fg.alpha() != 255 || text.alpha() != 255) {
        *error = QStringLiteral("当前仅支持已验证的单页本地报警条、320×60 原厂纯色外观和无活动显现条件。");
        return false;
    }
    if (!exportNativeProjectSource(project, &source, error) || !nativeSingleChartPage(source, sheet, error) ||
        !buildNativeLocalAlarmTables(project, source, &parameters, &messages, error) ||
        !loadPayloads(&generated, error) || !applyNativeDeviceSystemSettings(source, &generated[0], error)) {
        return false;
    }

    for (y = 1; y < screenHeight; ++y) {
        for (x = 1; x < screenWidth; ++x) {
            qToLittleEndian<u16>(0xc6ff, rawPage.data() + 2 * (y * screenWidth + x));
        }
    }
    const auto rgb565 = [](const QColor &c) -> u16 {
        return u16(((c.red() >> 3) << 11) | ((c.green() >> 2) << 5) | (c.blue() >> 3));
    };
    const auto rgb24 = [](const QColor &c) -> u32 {
        return u32(c.red()) | (u32(c.green()) << 8) | (u32(c.blue()) << 16);
    };
    edgePixels = rgb565(edge);
    interiorPixels = rgb565(fill);
    // The 320×60 native preview has an intentionally asymmetric 13/12 × 3/2 pixel inset.
    for (y = 0; y < height; ++y) {
        for (x = 0; x < width; ++x) {
            qToLittleEndian<u16>((x >= 13 && x < 308 && y >= 3 && y < 58) ? interiorPixels : edgePixels,
                                 frame.data() + 2 * (y * width + x));
        }
    }
    if (!compressRgb565Frame(rawPage, &page, error) || !compressRgb565Pixels(frame, &pixels, error)) {
        return false;
    }
    actual = u32(pixels.size());
    aligned = (actual + 31U) & ~31U;
    pixels.append(aligned - actual, char(0));
    qToLittleEndian<u32>(u32(page.size()), lengths.data());
    qToLittleEndian<u32>(aligned, lengths.data() + 800);
    qToLittleEndian<u32>(1, lengths.data() + 1600);
    qToLittleEndian<u32>(aligned, lengths.data() + 2404);
    qToLittleEndian<u32>(actual, lengths.data() + 2408);
    if (!applyNativeControlPixelPadding(page, lengths.mid(2400), &pixels, error)) { return false; }
    sheet[2] = 1;
    writeNativeSheetTitle(sheet, project.pageName);
    qToLittleEndian<u16>(screenWidth, sheet.data() + 48);
    qToLittleEndian<u16>(screenHeight, sheet.data() + 50);
    std::fill_n(sheet.data() + 60, 8, char(0xff));
    qToLittleEndian<u32>(frameBytes, sheet.data() + 68);

    control[0] = 19;
    qToLittleEndian<u16>(u16(object.geometry.x()), control.data() + 4);
    qToLittleEndian<u16>(u16(object.geometry.y()), control.data() + 6);
    qToLittleEndian<u16>(width, control.data() + 8);
    qToLittleEndian<u16>(height, control.data() + 10);
    qToLittleEndian<u32>(frameBytes, control.data() + 16);
    qToLittleEndian<u32>(u32(object.geometry.x() + 13), control.data() + 0x100);
    qToLittleEndian<u32>(u32(object.geometry.y() + 2), control.data() + 0x104);
    qToLittleEndian<u32>(width - 26, control.data() + 0x108);
    qToLittleEndian<u32>(height - 5, control.data() + 0x10c);
    qToLittleEndian<u32>(rgb24(edge), control.data() + 0x114);
    qToLittleEndian<u32>(rgb24(fill), control.data() + 0x118);
    qToLittleEndian<u32>(rgb24(fg), control.data() + 0x11c);
    qToLittleEndian<u32>(rgb24(text), control.data() + 0x120);
    qToLittleEndian<u32>(u32(bar.fontSize), control.data() + 0x124);
    qToLittleEndian<u32>(u32(bar.speed), control.data() + 0x128);
    qToLittleEndian<u32>(u32(bar.direction + 1), control.data() + 0x12c);
    qToLittleEndian<u32>(u32(bar.sortOrder + 1), control.data() + 0x130);
    qToLittleEndian<u16>(0, generated[0].data() + 2172); // The scoped alarm package has a single language.
    qToLittleEndian<u16>(1, generated[0].data() + 2174);
    generated[1] = sheet;
    generated[2] = parameters;
    generated[5] = lengths;
    generated[7] = qCompress(source, 9);
    generated[8] = page;
    generated.append(control);
    generated.append(pixels);
    generated.append(messages);
    if (!validateDevicePayloadStructure(generated, error)) { return false; }
    *payloads = std::move(generated);
    return true;
}
