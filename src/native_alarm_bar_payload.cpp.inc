#include "native_local_alarm_tables.cpp.inc"

/******************************************************************************
 * Function Name   : buildNativeAlarmBarProjectPayload
 * Description     : Compile a local-bit alarm bar and optional nonoverlapping local set/reset buttons.
 * Input Parameters: project, output segments, diagnostic
 * Return Value    : True after complete device package validation.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool buildNativeAlarmBarProjectPayload(const HmiProject &project, QVector<QByteArray> *payloads,
                                              QString *error) //20261129-24 change
{
    constexpr int screenWidth = 800;
    constexpr int screenHeight = 480;
    constexpr int width = 320;
    constexpr int height = 60;
    constexpr u32 frameBytes = width * height * 2U;
    const QRect screen(0, 0, screenWidth, screenHeight);
    QList<HmiObject> objects = project.objects;
    const auto alarm = std::find_if(objects.cbegin(), objects.cend(), [](const HmiObject &item) {
        return item.type == QStringLiteral("alarmbar");
    });
    const HmiObject object = alarm != objects.cend() ? *alarm : HmiObject();
    const AlarmBarProperties &bar = object.alarmBar;
    QColor edge(bar.frameColor);
    QColor fill(bar.backgroundColor);
    QColor fg(bar.foregroundColor);
    QColor text(bar.textColor);
    QByteArray rawPage(screenWidth * screenHeight * 2, char(0));
    QByteArray frame(frameBytes, char(0)), sheet(72, char(0)), lengths(2400, char(0)), barRecord(640, char(0));
    QByteArray source, page, pixels, parameters, messages, records, frames, frameLengths, control;
    QVector<QByteArray> generated;
    BitButtonSpriteSet sprites;
    NativeBitButtonControlOptions options;
    QList<QRect> occupied;
    QImage background;
    QString diagnostic;
    u32 actual;
    u32 aligned;
    u32 rawOffset = 0;
    u16 edgePixels;
    u16 interiorPixels;
    bool addressOk;
    u32 address;
    int x;
    int y;

    if (!error) { error = &diagnostic; }
    if (!project.validateSinglePageBackend(error, true, true)) { return false; }
    if (project.pageCount() != 1 || project.activePageKind != QStringLiteral("normal") ||
        project.activePageId != project.startupPageId || project.activePageNumber.value_or(0) != 0 ||
        QSize(project.pageWidth, project.pageHeight) != screen.size() || !project.activePageBackground.isDefault() ||
        deviceTargetIdentityByte(project.targetModel) < 0 || !project.connections.isEmpty() ||
        !project.macros.isEmpty() || !project.pictures.isEmpty() || !project.animations.isEmpty() ||
        !project.references.isEmpty() || project.nativeSourceSnapshot.isEmpty() ||
        alarm == objects.cend() || project.objects.size() > 3 ||
        object.geometry.size() != QSize(width, height) || !screen.contains(object.geometry) ||
        !object.subpixelOffset.isNull() || object.hasAppearanceFlip() || !object.extensions.isEmpty() ||
        bar.pattern != 1 || bar.visibility.visibilityEnabled || !edge.isValid() || !fill.isValid() ||
        !fg.isValid() || !text.isValid() || edge.alpha() != 255 || fill.alpha() != 255 ||
        fg.alpha() != 255 || text.alpha() != 255) {
        *error = QStringLiteral("本地报警页需要一个 320×60 原厂纯色报警条，最多另有两个本地位按钮。");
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
    barRecord[0] = 19;
    qToLittleEndian<u16>(u16(object.geometry.x()), barRecord.data() + 4);
    qToLittleEndian<u16>(u16(object.geometry.y()), barRecord.data() + 6);
    qToLittleEndian<u16>(width, barRecord.data() + 8);
    qToLittleEndian<u16>(height, barRecord.data() + 10);
    qToLittleEndian<u32>(frameBytes, barRecord.data() + 16);
    qToLittleEndian<u32>(u32(object.geometry.x() + 13), barRecord.data() + 0x100);
    qToLittleEndian<u32>(u32(object.geometry.y() + 2), barRecord.data() + 0x104);
    qToLittleEndian<u32>(width - 26, barRecord.data() + 0x108);
    qToLittleEndian<u32>(height - 5, barRecord.data() + 0x10c);
    qToLittleEndian<u32>(rgb24(edge), barRecord.data() + 0x114);
    qToLittleEndian<u32>(rgb24(fill), barRecord.data() + 0x118);
    qToLittleEndian<u32>(rgb24(fg), barRecord.data() + 0x11c);
    qToLittleEndian<u32>(rgb24(text), barRecord.data() + 0x120);
    qToLittleEndian<u32>(u32(bar.fontSize), barRecord.data() + 0x124);
    qToLittleEndian<u32>(u32(bar.speed), barRecord.data() + 0x128);
    qToLittleEndian<u32>(u32(bar.direction + 1), barRecord.data() + 0x12c);
    qToLittleEndian<u32>(u32(bar.sortOrder + 1), barRecord.data() + 0x130);
    background = QImage(reinterpret_cast<const uchar *>(rawPage.constData()), screenWidth, screenHeight,
                        screenWidth * 2, QImage::Format_RGB16);
    std::stable_sort(objects.begin(), objects.end(), [](const HmiObject &left, const HmiObject &right) {
        return left.layer < right.layer;
    });
    // The original mixed alarm export traverses the frontmost scene item first.
    std::reverse(objects.begin(), objects.end());
    // A record points to the decoded frame stream in the same layer order as the device draws it.
    for (const HmiObject &item : objects) {
        if (item.geometry.isEmpty() || !screen.contains(item.geometry) || !item.subpixelOffset.isNull() ||
            item.hasAppearanceFlip() || !item.extensions.isEmpty() ||
            std::any_of(occupied.cbegin(), occupied.cend(), [&item](const QRect &rect) {
                return rect.intersects(item.geometry);
            })) {
            *error = QStringLiteral("报警页控件须为不重叠的屏内整数矩形。");
            return false;
        }
        occupied.append(item.geometry);
        if (item.id == object.id) {
            qToLittleEndian<u32>(rawOffset, barRecord.data() + 12);
            records.append(barRecord);
            frames.append(pixels);
            frames.append(aligned - actual, char(0));
            const qsizetype start = frameLengths.size();
            frameLengths.append(12, char(0));
            qToLittleEndian<u32>(aligned, frameLengths.data() + start + 4);
            qToLittleEndian<u32>(actual, frameLengths.data() + start + 8);
            rawOffset += frameBytes;
            continue;
        }
        const BitButtonProperties &button = item.bitButton;
        address = item.address.mid(2).toUInt(&addressOk);
        if (item.type != QStringLiteral("switch") || !item.hasBitButtonProperties ||
            item.hasFunctionButtonProperties || item.hasWordButtonProperties || item.hasLampProperties ||
            !addressOk || address >= 4096 || item.address != QStringLiteral("LB") + QString::number(address) ||
            button.operation < 0 || button.operation > 1 || button.indicator || button.macroEnabled ||
            button.notice || button.visibility.visibilityEnabled || button.touch.visibilityEnabled ||
            button.pressTimeEnabled || button.states[0].flash || button.states[1].flash) {
            *error = QStringLiteral("报警页只支持无权限、通知、监视和宏依赖的本地 LB 置位或复位按钮。");
            return false;
        }
        if (!buildBitButtonSprites(item, project.languages.first(), {0}, &sprites, error,
                                   background.copy(item.geometry))) {
            return false;
        }
        options.uncompressedPixelOffset = rawOffset;
        options.uncompressedPixelBytes = sprites.rawLength;
        if (!buildNativeBitButtonControl(item, options, &control, error)) {
            return false;
        }
        records.append(control);
        frames.append(sprites.pixelData);
        frameLengths.append(sprites.lengthRecords);
        rawOffset += sprites.rawLength;
    }
    qToLittleEndian<u32>(u32(page.size()), lengths.data());
    qToLittleEndian<u32>(u32(frames.size()), lengths.data() + 800);
    qToLittleEndian<u32>(u32(frameLengths.size() / 12), lengths.data() + 1600);
    lengths.append(frameLengths);
    if (!applyNativeControlPixelPadding(page, frameLengths, &frames, error)) { return false; }
    sheet[2] = char(objects.size());
    writeNativeSheetTitle(sheet, project.pageName);
    qToLittleEndian<u16>(screenWidth, sheet.data() + 48);
    qToLittleEndian<u16>(screenHeight, sheet.data() + 50);
    std::fill_n(sheet.data() + 60, 8, char(0xff));
    qToLittleEndian<u32>(rawOffset, sheet.data() + 68);
    qToLittleEndian<u16>(0, generated[0].data() + 2172); // The scoped alarm package has a single language.
    qToLittleEndian<u16>(1, generated[0].data() + 2174);
    generated[1] = sheet;
    generated[2] = parameters;
    generated[5] = lengths;
    generated[7] = qCompress(source, 9);
    generated[8] = page;
    generated.append(records);
    generated.append(frames);
    generated.append(messages);
    if (!validateDevicePayloadStructure(generated, error)) { return false; }
    *payloads = std::move(generated);
    return true;
}
