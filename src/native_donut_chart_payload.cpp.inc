//20261129-20 add: V122 local U16 full-circle record and independently constructed background.

/******************************************************************************
 * Function Name   : buildNativeDonutChartParts
 * Description     : Compile an ordinary page with one verified full-circle chart.
 * Input Parameters: project, completed DAT members, diagnostic
 * Return Value    : True after creating the circle sprite, control record and frame index.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool buildNativeDonutChartParts(const HmiProject &project, QMap<QString, QByteArray> &parts,
                                       QString *error) //20261129-20 add
{
    constexpr int width = 800;
    constexpr int height = 480;
    constexpr int circleSize = 200;
    constexpr int spriteSize = circleSize + 2;
    constexpr u32 spriteBytes = spriteSize * spriteSize * 2;
    const QRect interior(1, 1, width - 1, height - 1);
    const QColor pageColor = HmiPageBackground::defaultColor();
    const QColor red(Qt::red);
    const u16 pageWord = u16(((pageColor.red() >> 3) << 11) | ((pageColor.green() >> 2) << 5) | (pageColor.blue() >> 3));
    ChartProperties expected;
    DeviceAddressCompiler addresses;
    QString diagnostic;
    QByteArray page(width * height * 2, char(0)), packedPage, scan, monitor;
    QByteArray record(640, char(0)), lens(2412, char(0)), sheet(72, char(0)), raw(spriteBytes, char(0)), pixels;
    QDataStream scalars(&record, QIODevice::ReadWrite);
    QImage sprite(spriteSize, spriteSize, QImage::Format_RGB32);
    QRect bounds;
    const HmiObject *object;
    const QRgb *line;
    QRgb pixel;
    u32 packedSize, alignedSize;
    int x, y;

    if (error == nullptr) {
        error = &diagnostic;
    }
    if (!project.validateSinglePageBackend(error)) {
        return false;
    }
    if (project.objects.size() != 1 || project.languages.size() != 1 || !project.connections.isEmpty() ||
        !project.configurationNodes.isEmpty() || !project.macros.isEmpty() ||
        !project.pictures.isEmpty() || !project.animations.isEmpty()) {
        *error = QStringLiteral("圆环设备编译需要单页、单语言和单个本地对象。");
        return false;
    }
    object = &project.objects.first();
    // The original pen contributes a one-pixel margin on each side of the editor rectangle.
    bounds = object->geometry.adjusted(-1, -1, 1, 1);
    if (object->type != QStringLiteral("chart") || object->chart.shape != 2 ||
        object->geometry.size() != QSize(circleSize, circleSize) || !interior.contains(bounds) ||
        !object->subpixelOffset.isNull() || object->hasAppearanceFlip() || !object->address.isEmpty() ||
        !object->text.isEmpty() || !object->extensions.isEmpty()) {
        *error = QStringLiteral("圆环设备编译仅支持边缘完整位于默认画面内、整像素位置的 200×200 圆。");
        return false;
    }
    expected.shape = 2;
    expected.donut.address = object->chart.donut.address;
    if (!expected.donut.address.startsWith(QStringLiteral("LW")) || expected.toJson() != object->chart.toJson()) {
        *error = QStringLiteral("圆环只支持本地 U16、默认红色实线整圆、范围 0..100 和无显现条件。");
        return false;
    }
    if (!nativeSingleChartPage(project.nativeSourceSnapshot, sheet, error) ||
        !addresses.prepare(project, &scan, error) || !addresses.encode(expected.donut.address, true, false, &monitor, error)) {
        return false;
    }
    if (scan != QByteArray(200, char(0)) || monitor.size() != 36 || monitor.at(0) != 0 || monitor.at(1) != 'W' ||
        qFromLittleEndian<u32>(monitor.constData() + 8) > 4095U) {
        *error = QStringLiteral("圆环只允许 LW0..LW4095 的本地监视，不生成 PLC 扫描条目。");
        return false;
    }

    for (y = 1; y < height; ++y) {
        for (x = 1; x < width; ++x) {
            qToLittleEndian<u16>(pageWord, page.data() + 2 * (y * width + x));
        }
    }
    // On the ordinary page the transparent center already has the same color as the background.
    sprite.fill(pageColor);
    if (!paintDeviceOpaqueEllipse(sprite, QRectF(1, 1, circleSize, circleSize), pageColor, red, error) ||
        !compressRgb565Frame(page, &packedPage, error)) {
        return false;
    }
    for (y = 0; y < spriteSize; ++y) {
        line = reinterpret_cast<const QRgb *>(sprite.constScanLine(y));
        for (x = 0; x < spriteSize; ++x) {
            pixel = line[x];
            qToLittleEndian<u16>(u16(((qRed(pixel) >> 3) << 11) | ((qGreen(pixel) >> 2) << 5) | (qBlue(pixel) >> 3)),
                                  raw.data() + 2 * (y * spriteSize + x));
        }
    }
    if (!compressRgb565Pixels(raw, &pixels, error)) {
        return false;
    }
    packedSize = u32(pixels.size());
    alignedSize = (packedSize + 31U) & ~31U;
    pixels.append(alignedSize - packedSize, char(0));
    qToLittleEndian<u32>(alignedSize, lens.data() + 2404);
    qToLittleEndian<u32>(packedSize, lens.data() + 2408);
    if (!applyNativeControlPixelPadding(packedPage, lens.mid(2400), &pixels, error)) {
        return false;
    }
    qToLittleEndian<u32>(u32(packedPage.size()), lens.data());
    qToLittleEndian<u32>(alignedSize, lens.data() + 800);
    qToLittleEndian<u32>(1, lens.data() + 1600);
    sheet[2] = 1;
    writeNativeSheetTitle(sheet, project.pageName);
    qToLittleEndian<u16>(width, sheet.data() + 48);
    qToLittleEndian<u16>(height, sheet.data() + 50);
    std::fill_n(sheet.data() + 60, 8, char(0xff));
    qToLittleEndian<u32>(spriteBytes, sheet.data() + 68);

    record[0] = 11;
    record[3] = 0x0e;
    qToLittleEndian<u16>(u16(bounds.x()), record.data() + 4);
    qToLittleEndian<u16>(u16(bounds.y()), record.data() + 6);
    qToLittleEndian<u16>(spriteSize, record.data() + 8);
    qToLittleEndian<u16>(spriteSize, record.data() + 10);
    qToLittleEndian<u32>(spriteBytes, record.data() + 16);
    qToLittleEndian<u32>(3, record.data() + 0x100);
    scalars.setByteOrder(QDataStream::LittleEndian);
    if (!scalars.device()->seek(0x108)) {
        *error = QStringLiteral("圆环颜色和圆心字段定位失败。");
        return false;
    }
    // Foreground RGB24, solid line, default alpha argument, span, outline RGB24, start angle and circle flag.
    scalars << u32(0xff) << u32(0) << u32(1) << u32(0) << u32(360) << u32(0xff) << u32(0) << u32(1);
    scalars << 0.0 << 100.0 << (circleSize / 2.0) << (object->geometry.x() + circleSize / 2.0)
            << (object->geometry.y() + circleSize / 2.0);
    if (scalars.status() != QDataStream::Ok) {
        *error = QStringLiteral("圆环设备字段写入失败。");
        return false;
    }
    // The firmware fills the descriptor's current and previous samples during polling.
    record.replace(0x150, 12, monitor.constData(), 12);
    parts.insert(QStringLiteral("SheetPara.dat"), sheet);
    parts.insert(QStringLiteral("SheetPixel.dat"), packedPage);
    parts.insert(QStringLiteral("ControlPara.dat"), record);
    parts.insert(QStringLiteral("ControlPixel.dat"), pixels);
    parts.insert(QStringLiteral("PicLenPara.dat"), lens);
    parts.insert(QStringLiteral("AddrPara.dat"), scan);
    return true;
}
