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
 * Function Name   : buildNativeTableFrame
 * Description     : Draw the verified three-column table grid and its measured headings.
 * Input Parameters: editor geometry, grid palette and endpoint style, captions, output frame, diagnostic
 * Return Value    : True after drawing a complete padded RGB565 frame.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool buildNativeTableFrame(const QRect &geometry, u16 gridColor, bool preserveBorder,
                                  const QString (&captions)[3], QByteArray *frame,
                                  QString *error) //20261129-30 change
{
    constexpr int inset = 2;
    constexpr int columns = 3;
    constexpr int rows = 5;
    const int editorWidth = geometry.width();
    const int editorHeight = geometry.height();
    const int pixelWidth = editorWidth + 2 * inset;
    const int pixelHeight = editorHeight + 2 * inset;
    const int right = inset + editorWidth;
    const int bottom = inset + editorHeight;
    constexpr u16 pageColor = 0xc6ff;
    constexpr u16 lineColor = 0;
    constexpr u16 headerColor = 0xffe0;
    constexpr u16 bodyColor = 0xe71c;
    const QRect screen(1, 1, 799, 479);
    const QRect rasterGeometry = geometry.adjusted(-inset, -inset, inset, inset);
    const double columnWidth = double(editorWidth) / columns;
    const double rowHeight = double(editorHeight) / (rows + 1);
    const int firstGridRow = inset + qRound(rowHeight);
    const int gridStart = inset + int(preserveBorder);
    QByteArray pixels;
    QImage mask;
    u16 pixel;
    int row, column, x, y, textX, textY;
    const auto writePixel = [&](int px, int py, u16 value) {
        qToLittleEndian<u16>(value, pixels.data() + 2 * (py * pixelWidth + px));
    };

    if (frame == nullptr || !screen.contains(rasterGeometry))
    {
        if (error != nullptr)
        {
            *error = QStringLiteral("表格外框及边距需要完整位于画面可绘制区域。");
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
    // History data draws its border last. Reopened alarm tables overwrite the first grid endpoint.
    for (row = 1; row <= rows; ++row)
    {
        y = inset + qRound(row * rowHeight);
        for (x = gridStart; x < right; ++x)
        {
            writePixel(x, y, gridColor);
        }
    }
    for (column = 1; column < columns; ++column)
    {
        x = inset + qRound(column * columnWidth);
        for (y = gridStart; y < bottom; ++y)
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
                *error = QStringLiteral("当前系统无法生成原厂 16 像素宋体表头。");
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

/******************************************************************************
 * Function Name   : buildNativeAlarmTableFrame
 * Description     : Verify the default alarm table appearance and render its native backdrop.
 * Input Parameters: alarm object, language, output frame, diagnostic
 * Return Value    : True after rendering the reopened 324x164 frame.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool buildNativeAlarmTableFrame(const HmiObject &object, const QString &language,
                                       QByteArray *frame, QString *error) //20261129-30 change
{
    const AlarmDisplayProperties &table = object.alarmDisplay;
    const AlarmDisplayCaptions title = table.captionsFor(language);
    const AlarmDisplayCaptions defaultTitle;
    const QString captions[] = {title.time, title.date, title.message};

    if ((object.type != QStringLiteral("alarmdisplay") && object.type != QStringLiteral("historyalarm")) ||
        object.geometry.size() != QSize(320, 160) || !object.subpixelOffset.isNull() || object.hasAppearanceFlip() ||
        !table.showDate || !table.showTime || table.rows != 5 || table.fontSize != 16 ||
        table.visibility.visibilityEnabled || table.captions.size() != 1 || !table.captions.contains(language) ||
        title.toJson() != defaultTitle.toJson() ||
        QColor(table.frameColor) != Qt::black || QColor(table.textColor) != Qt::black ||
        QColor(table.titleColor) != Qt::black || QColor(table.titleBackground) != Qt::yellow ||
        QColor(table.backgroundColor) != QColor(224, 224, 224)) {
        if (error != nullptr) {
            *error = QStringLiteral("报警表格底图需要默认 320×160 的单语言样式、16 像素宋体、5 行及日期和时间两列。");
        }
        return false;
    }
    return buildNativeTableFrame(object.geometry, 0xc618, false, captions, frame, error);
}
