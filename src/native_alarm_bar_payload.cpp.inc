#include "native_local_alarm_tables.cpp.inc"
#include "native_alarm_table_control.cpp.inc" //20261129-25 add

/******************************************************************************
 * Function Name   : buildNativeAlarmBarFrameAndControl
 * Description     : Produce the RGB565 inset and device record for a native solid alarm bar.
 * Input Parameters: validated object, output frame and control, diagnostic
 * Return Value    : True for the verified 320x60 solid appearance.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool buildNativeAlarmBarFrameAndControl(const HmiObject &object, QByteArray *frame,
                                              QByteArray *record, QString *error) //20261129-25 add
{
    constexpr int width = 320;
    constexpr int height = 60;
    constexpr u32 frameBytes = width * height * 2U;
    const AlarmBarProperties &bar = object.alarmBar;
    const QColor edge(bar.frameColor);
    const QColor fill(bar.backgroundColor);
    const QColor fg(bar.foregroundColor);
    const QColor text(bar.textColor);
    const auto rgb565 = [](const QColor &c) -> u16 {
        return u16(((c.red() >> 3) << 11) | ((c.green() >> 2) << 5) | (c.blue() >> 3));
    };
    const auto rgb24 = [](const QColor &c) -> u32 {
        return u32(c.red()) | (u32(c.green()) << 8) | (u32(c.blue()) << 16);
    };
    const u16 edgePixels = rgb565(edge);
    const u16 interiorPixels = rgb565(fill);
    int x;
    int y;

    if (object.geometry.size() != QSize(width, height) || bar.pattern != 1 ||
        bar.visibility.visibilityEnabled || !edge.isValid() || !fill.isValid() ||
        !fg.isValid() || !text.isValid() || edge.alpha() != 255 || fill.alpha() != 255 ||
        fg.alpha() != 255 || text.alpha() != 255) {
        *error = QStringLiteral("本地报警条需要 320×60 原厂纯色外观，且不使用显现条件。");
        return false;
    }
    frame->resize(frameBytes);
    // The 320×60 native preview has an intentionally asymmetric 13/12 × 3/2 pixel inset.
    for (y = 0; y < height; ++y) {
        for (x = 0; x < width; ++x) {
            qToLittleEndian<u16>((x >= 13 && x < 308 && y >= 3 && y < 58) ? interiorPixels : edgePixels,
                                 frame->data() + 2 * (y * width + x));
        }
    }
    *record = QByteArray(640, char(0));
    (*record)[0] = 19;
    qToLittleEndian<u16>(u16(object.geometry.x()), record->data() + 4);
    qToLittleEndian<u16>(u16(object.geometry.y()), record->data() + 6);
    qToLittleEndian<u16>(width, record->data() + 8);
    qToLittleEndian<u16>(height, record->data() + 10);
    qToLittleEndian<u32>(frameBytes, record->data() + 16);
    qToLittleEndian<u32>(u32(object.geometry.x() + 13), record->data() + 0x100);
    qToLittleEndian<u32>(u32(object.geometry.y() + 2), record->data() + 0x104);
    qToLittleEndian<u32>(width - 26, record->data() + 0x108);
    qToLittleEndian<u32>(height - 5, record->data() + 0x10c);
    qToLittleEndian<u32>(rgb24(edge), record->data() + 0x114);
    qToLittleEndian<u32>(rgb24(fill), record->data() + 0x118);
    qToLittleEndian<u32>(rgb24(fg), record->data() + 0x11c);
    qToLittleEndian<u32>(rgb24(text), record->data() + 0x120);
    qToLittleEndian<u32>(u32(bar.fontSize), record->data() + 0x124);
    qToLittleEndian<u32>(u32(bar.speed), record->data() + 0x128);
    qToLittleEndian<u32>(u32(bar.direction + 1), record->data() + 0x12c);
    qToLittleEndian<u32>(u32(bar.sortOrder + 1), record->data() + 0x130);
    return true;
}

/******************************************************************************
 * Function Name   : buildNativeLocalAlarmProjectPayload
 * Description     : Compile a verified local alarm display and optional nonoverlapping local set/reset buttons.
 * Input Parameters: project, output segments, diagnostic
 * Return Value    : True after complete device package validation.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool buildNativeLocalAlarmProjectPayload(const HmiProject &project, QVector<QByteArray> *payloads,
                                                QString *error) //20261129-25 change
{
    constexpr int screenWidth = 800;
    constexpr int screenHeight = 480;
    const QRect screen(0, 0, screenWidth, screenHeight);
    QList<HmiObject> objects = project.objects;
    const auto alarm = std::find_if(objects.cbegin(), objects.cend(), [](const HmiObject &item) {
        return item.type == QStringLiteral("alarmbar") || item.type == QStringLiteral("alarmdisplay") ||
               item.type == QStringLiteral("historyalarm");
    });
    const HmiObject object = alarm != objects.cend() ? *alarm : HmiObject();
    const bool bar = object.type == QStringLiteral("alarmbar");
    const QRect alarmBounds = bar ? object.geometry : object.geometry.adjusted(-2, -2, 2, 2);
    QByteArray rawPage(screenWidth * screenHeight * 2, char(0));
    QByteArray sheet(72, char(0)), lengths(2400, char(0));
    QByteArray source, page, frame, pixels, parameters, messages, records, frames, frameLengths, alarmRecord, control;
    QVector<QByteArray> generated;
    BitButtonSpriteSet sprites;
    NativeBitButtonControlOptions options;
    QList<QRect> occupied;
    QImage background;
    QString diagnostic;
    u32 actual;
    u32 aligned;
    u32 rawOffset = 0;
    bool addressOk;
    u32 address;
    int x;
    int y;

    if (!error) { error = &diagnostic; }
    if (!project.validateSinglePageBackend(error, true, true)) { return false; }
    if (deviceTargetIdentityByte(project.targetModel) < 0 || !project.connections.isEmpty() ||
        !project.macros.isEmpty() || !project.pictures.isEmpty() || !project.animations.isEmpty() ||
        !project.references.isEmpty() || project.nativeSourceSnapshot.isEmpty() ||
        alarm == objects.cend() || project.objects.size() > 3 || !screen.contains(alarmBounds)) {
        *error = QStringLiteral("本地报警页需要已核实的单页原厂报警控件和最多两个本地位按钮。");
        return false;
    }
    if (!exportNativeProjectSource(project, &source, error) || !nativeSingleChartPage(source, sheet, error) ||
        !buildNativeLocalAlarmTables(project, source, &parameters, &messages, error) ||
        !loadPayloads(&generated, error) || !applyNativeDeviceSystemSettings(source, &generated[0], error)) {
        return false;
    }
    if (bar) {
        if (!buildNativeAlarmBarFrameAndControl(object, &frame, &alarmRecord, error)) { return false; }
    } else if (!buildNativeAlarmTableFrame(object, project.languages.first(), &frame, error) ||
               !buildNativeAlarmTableControl(object, project.languages.first(), alarmBounds, &alarmRecord, error)) {
        return false;
    }
    for (y = 1; y < screenHeight; ++y) {
        for (x = 1; x < screenWidth; ++x) {
            qToLittleEndian<u16>(0xc6ff, rawPage.data() + 2 * (y * screenWidth + x));
        }
    }
    if (!compressRgb565Frame(rawPage, &page, error) || !compressRgb565Pixels(frame, &pixels, error)) {
        return false;
    }
    actual = u32(pixels.size());
    aligned = (actual + 31U) & ~31U;
    background = QImage(reinterpret_cast<const uchar *>(rawPage.constData()), screenWidth, screenHeight,
                        screenWidth * 2, QImage::Format_RGB16);
    std::stable_sort(objects.begin(), objects.end(), [](const HmiObject &left, const HmiObject &right) {
        return left.layer < right.layer;
    });
    // The original mixed alarm export traverses the frontmost scene item first.
    std::reverse(objects.begin(), objects.end());
    // A record points to the decoded frame stream in the same layer order as the device draws it.
    for (const HmiObject &item : objects) {
        const QRect bounds = item.id == object.id ? alarmBounds : item.geometry;
        if (bounds.isEmpty() || !screen.contains(bounds) || !item.subpixelOffset.isNull() ||
            item.hasAppearanceFlip() || !item.extensions.isEmpty() ||
            std::any_of(occupied.cbegin(), occupied.cend(), [&bounds](const QRect &rect) {
                return rect.intersects(bounds);
            })) {
            *error = QStringLiteral("报警页控件须为不重叠的屏内整数矩形。");
            return false;
        }
        occupied.append(bounds);
        if (item.id == object.id) {
            qToLittleEndian<u32>(rawOffset, alarmRecord.data() + 12);
            records.append(alarmRecord);
            frames.append(pixels);
            frames.append(aligned - actual, char(0));
            const qsizetype start = frameLengths.size();
            frameLengths.append(12, char(0));
            qToLittleEndian<u32>(aligned, frameLengths.data() + start + 4);
            qToLittleEndian<u32>(actual, frameLengths.data() + start + 8);
            rawOffset += u32(frame.size());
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
                                   background.copy(item.geometry), {}, true)) { //20261129-28 change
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
