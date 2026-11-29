//20261129-25 add: Rasterize the verified V122 current and historical alarm table backdrop.

/******************************************************************************
 * Function Name   : nativeAlarmTableTitleMask
 * Description     : Render a 16-pixel monochrome SimSun caption with its measured advance.
 * Input Parameters: caption, output monochrome mask
 * Return Value    : True when the caption was rendered with the verified Windows font metrics.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool nativeAlarmTableTitleMask(const QString &caption, QImage *mask) //20261129-25 add
{
#ifdef Q_OS_WIN
    constexpr int cellHeight = 16;
    BITMAPINFO info = {};
    TEXTMETRICW metrics = {};
    SIZE extent = {};
    wchar_t actualFamily[LF_FACESIZE] = {};
    const wchar_t *text = reinterpret_cast<const wchar_t *>(caption.utf16());
    const int characters = int(caption.size());
    HDC dc;
    HFONT font = nullptr;
    HBITMAP bitmap = nullptr;
    HGDIOBJ previousFont = nullptr;
    HGDIOBJ previousBitmap = nullptr;
    void *bits = nullptr;
    bool ok = false;

    if (caption.isEmpty() || caption.size() > 16 || mask == nullptr)
    {
        return false;
    }
    dc = CreateCompatibleDC(nullptr);
    if (dc == nullptr)
    {
        return false;
    }
    font = CreateFontW(-cellHeight, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                       DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                       NONANTIALIASED_QUALITY, DEFAULT_PITCH, L"SimSun");
    if (font != nullptr)
    {
        previousFont = SelectObject(dc, font);
    }
    // Measure the actual glyph advance: default Chinese captions are full-width characters.
    if (previousFont != nullptr && previousFont != HGDI_ERROR &&
        GetTextFaceW(dc, LF_FACESIZE, actualFamily) &&
        (QString::fromWCharArray(actualFamily).compare(QStringLiteral("SimSun"), Qt::CaseInsensitive) == 0 ||
         QString::fromWCharArray(actualFamily) == QStringLiteral("宋体")) &&
        GetTextMetricsW(dc, &metrics) && metrics.tmHeight == cellHeight && metrics.tmAscent == 14 &&
        GetTextExtentPoint32W(dc, text, characters, &extent) && extent.cx > 0 &&
        extent.cx <= characters * cellHeight)
    {
        info.bmiHeader.biSize = sizeof(info.bmiHeader);
        info.bmiHeader.biWidth = extent.cx;
        info.bmiHeader.biHeight = -cellHeight;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (bitmap != nullptr && bits != nullptr)
        {
            previousBitmap = SelectObject(dc, bitmap);
        }
        if (previousBitmap != nullptr && previousBitmap != HGDI_ERROR &&
            PatBlt(dc, 0, 0, extent.cx, cellHeight, WHITENESS) &&
            SetBkMode(dc, TRANSPARENT) && SetTextColor(dc, RGB(0, 0, 0)) != CLR_INVALID &&
            TextOutW(dc, 0, 0, text, characters) && GdiFlush())
        {
            *mask = QImage(static_cast<const u8 *>(bits), extent.cx, cellHeight,
                           extent.cx * 4, QImage::Format_RGB32).copy();
            ok = !mask->isNull();
        }
    }
    if (previousBitmap != nullptr && previousBitmap != HGDI_ERROR)
    {
        SelectObject(dc, previousBitmap);
    }
    if (previousFont != nullptr && previousFont != HGDI_ERROR)
    {
        SelectObject(dc, previousFont);
    }
    if (bitmap != nullptr)
    {
        DeleteObject(bitmap);
    }
    if (font != nullptr)
    {
        DeleteObject(font);
    }
    DeleteDC(dc);
    return ok;
#else
    Q_UNUSED(caption);
    Q_UNUSED(mask);
    return false;
#endif
}

/******************************************************************************
 * Function Name   : buildNativeAlarmTableFrame
 * Description     : Produce the reopened native 324x164 RGB565 backdrop from the default table model.
 * Input Parameters: current or historical alarm object, language, output frame, diagnostic
 * Return Value    : True after drawing the complete backdrop and its three Chinese headings.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool buildNativeAlarmTableFrame(const HmiObject &object, const QString &language,
                                       QByteArray *frame, QString *error) //20261129-25 add
{
    constexpr int inset = 2;
    constexpr int columns = 3;
    constexpr int editorWidth = 320;
    constexpr int editorHeight = 160;
    constexpr int pixelWidth = editorWidth + 2 * inset;
    constexpr int pixelHeight = editorHeight + 2 * inset;
    constexpr int right = inset + editorWidth;
    constexpr int bottom = inset + editorHeight;
    constexpr u16 pageColor = 0xc6ff;
    constexpr u16 gridColor = 0xc618;
    constexpr u16 lineColor = 0;
    constexpr u16 headerColor = 0xffe0;
    constexpr u16 bodyColor = 0xe71c;
    const AlarmDisplayProperties &table = object.alarmDisplay;
    const AlarmDisplayCaptions title = table.captionsFor(language);
    const AlarmDisplayCaptions defaultTitle;
    const QString captions[columns] = {title.time, title.date, title.message};
    const QRect screen(1, 1, 799, 479);
    const QRect rasterGeometry = object.geometry.adjusted(-inset, -inset, inset, inset);
    const double columnWidth = double(editorWidth) / columns;
    const double rowHeight = double(editorHeight) / 6;
    const int firstGridRow = inset + qRound(rowHeight);
    QByteArray pixels;
    QImage mask;
    u16 pixel;
    int row, column, x, y, textX, textY;
    const auto writePixel = [&](int px, int py, u16 value) {
        qToLittleEndian<u16>(value, pixels.data() + 2 * (py * pixelWidth + px));
    };

    if (frame == nullptr ||
        (object.type != QStringLiteral("alarmdisplay") && object.type != QStringLiteral("historyalarm")) ||
        object.geometry.size() != QSize(editorWidth, editorHeight) || !screen.contains(rasterGeometry) ||
        !object.subpixelOffset.isNull() || object.hasAppearanceFlip() ||
        !table.showDate || !table.showTime || table.rows != 5 || table.fontSize != 16 ||
        table.visibility.visibilityEnabled || table.captions.size() != 1 || !table.captions.contains(language) ||
        title.toJson() != defaultTitle.toJson() ||
        QColor(table.frameColor) != Qt::black || QColor(table.textColor) != Qt::black ||
        QColor(table.titleColor) != Qt::black || QColor(table.titleBackground) != Qt::yellow ||
        QColor(table.backgroundColor) != QColor(224, 224, 224))
    {
        if (error != nullptr)
        {
            *error = QStringLiteral("报警表格底图需要默认 320×160 的单语言样式、16 像素宋体、5 行及日期和时间两列。");
        }
        return false;
    }
    pixels.resize(pixelWidth * pixelHeight * 2);
    for (y = 0; y < pixelHeight; ++y)
    {
        for (x = 0; x < pixelWidth; ++x)
        {
            pixel = pageColor;
            if (x >= inset && x <= right && y >= inset && y <= bottom)
            {
                if (x == inset || x == right || y == inset || y == bottom)
                {
                    pixel = lineColor;
                }
                else
                {
                    pixel = y < firstGridRow ? headerColor : bodyColor;
                }
            }
            writePixel(x, y, pixel);
        }
    }
    // The original reopened cosmetic strokes include the first endpoint and exclude the last.
    for (row = 1; row <= table.rows; ++row)
    {
        y = inset + qRound(row * rowHeight);
        for (x = inset; x < right; ++x)
        {
            writePixel(x, y, gridColor);
        }
    }
    for (column = 1; column < columns; ++column)
    {
        x = inset + qRound(column * columnWidth);
        for (y = inset; y < bottom; ++y)
        {
            writePixel(x, y, gridColor);
        }
    }
    for (column = 0; column < columns; ++column)
    {
        if (!nativeAlarmTableTitleMask(captions[column], &mask))
        {
            if (error != nullptr)
            {
                *error = QStringLiteral("当前系统无法生成原厂 16 像素宋体报警表头。");
            }
            return false;
        }
        // Round after computing the center in the original fractional column coordinates.
        textX = inset + qRound((column + 0.5) * columnWidth - mask.width() * 0.5);
        textY = inset + qRound((rowHeight - mask.height()) * 0.5);
        for (y = 0; y < mask.height(); ++y)
        {
            for (x = 0; x < mask.width(); ++x)
            {
                if (qRed(mask.pixel(x, y)) == 0)
                {
                    writePixel(textX + x, textY + y, lineColor);
                }
            }
        }
    }
    *frame = std::move(pixels);
    return true;
}
