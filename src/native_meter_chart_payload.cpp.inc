//20261129-11 add: Native single local I16 meter device record and independently rendered face.

/******************************************************************************
 * Function Name   : buildNativeMeterChartParts
 * Description     : Compile the verified circular meter and its local monitor descriptor.
 * Input Parameters: single-page project, output members, error, fresh drawing mode
 * Return Value    : True after constructing the complete page, record and RGB565 face.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool buildNativeMeterChartParts(const HmiProject &project, QMap<QString, QByteArray> &parts,
                                       QString *error, bool createdDrawing = false) //20261129-11 add
{
    constexpr int width = 800;
    constexpr int height = 480;
    constexpr int faceSize = 200;
    constexpr u32 faceBytes = faceSize * faceSize * 2;
    const QRect screen(0, 0, width, height);
    ChartProperties expected;
    DeviceAddressCompiler addresses;
    QString diagnostic;
    QByteArray page(width * height * 2, char(0)), packedPage, scan, monitor;
    QByteArray record(640, char(0)), lens(2412, char(0)), sheet(72, char(0)), raw(faceBytes, char(0)), pixels;
    QDataStream scalars(&record, QIODevice::ReadWrite);
    QImage face, rgb565Face;
    const HmiObject *object;
    const u16 *line;
    const QColor pageColor = HmiPageBackground::defaultColor();
    const u16 pageWord = u16(((pageColor.red() >> 3) << 11) | ((pageColor.green() >> 2) << 5) | (pageColor.blue() >> 3));
    u32 packedSize, alignedSize;
    int x, y;

    if (error == nullptr)
    {
        error = &diagnostic;
    }
    if (!project.validateSinglePageBackend(error))
    {
        return false;
    }
    if (project.objects.size() != 1 || project.languages.size() != 1 || !project.connections.isEmpty() ||
        !project.configurationNodes.isEmpty() || !project.macros.isEmpty() ||
        !project.pictures.isEmpty() || !project.animations.isEmpty())
    {
        *error = QStringLiteral("仪表盘设备编译需要单页、单语言和单个本地对象。");
        return false;
    }
    object = &project.objects.first();
    if (object->type != QStringLiteral("chart") || object->chart.shape != 1 ||
        object->geometry.size() != QSize(faceSize, faceSize) || !screen.contains(object->geometry) ||
        !object->subpixelOffset.isNull() || object->hasAppearanceFlip() ||
        !object->address.isEmpty() || !object->text.isEmpty() || !object->extensions.isEmpty())
    {
        *error = QStringLiteral("仪表盘设备编译仅支持画面内 200×200、整像素位置、未翻转的表盘。");
        return false;
    }
    expected.shape = 1;
    expected.meter.address = object->chart.meter.address;
    if (!expected.meter.address.startsWith(QStringLiteral("LW")) || expected.toJson() != object->chart.toJson())
    {
        *error = QStringLiteral("仪表盘只支持本地 I16、默认圆形样式、常量 0..100 和默认刻度。");
        return false;
    }
    if (!nativeSingleChartPage(project.nativeSourceSnapshot, sheet, error) ||
        !addresses.prepare(project, &scan, error) ||
        !addresses.encode(expected.meter.address, true, false, &monitor, error))
    {
        return false;
    }
    if (scan != QByteArray(200, char(0)) || monitor.size() != 36 || monitor.at(0) != 0 || monitor.at(1) != 'W' ||
        qFromLittleEndian<u32>(monitor.constData() + 8) > 4095U)
    {
        *error = QStringLiteral("仪表盘只允许 LW0..LW4095 的本地监视，不生成 PLC 扫描条目。");
        return false;
    }

    // The unpainted top and left page borders are black in the ordinary device frame.
    for (y = 1; y < height; ++y)
    {
        for (x = 1; x < width; ++x)
        {
            qToLittleEndian<u16>(pageWord, page.data() + 2 * (y * width + x));
        }
    }
    if (!paintNativeMeterChartFace(object->geometry.topLeft(), &face, error, createdDrawing) ||
        !compressRgb565Frame(page, &packedPage, error))
    {
        return false;
    }
    rgb565Face = face.convertToFormat(QImage::Format_RGB16, Qt::AvoidDither);
    if (rgb565Face.isNull())
    {
        *error = QStringLiteral("仪表盘 RGB565 底图转换失败。");
        return false;
    }
    for (y = 0; y < faceSize; ++y)
    {
        line = reinterpret_cast<const u16 *>(rgb565Face.constScanLine(y));
        for (x = 0; x < faceSize; ++x)
        {
            qToLittleEndian<u16>(line[x], raw.data() + 2 * (y * faceSize + x));
        }
    }
    if (!compressRgb565Pixels(raw, &pixels, error))
    {
        return false;
    }
    packedSize = u32(pixels.size());
    alignedSize = (packedSize + 31U) & ~31U;
    pixels.append(alignedSize - packedSize, char(0));
    qToLittleEndian<u32>(alignedSize, lens.data() + 2404);
    qToLittleEndian<u32>(packedSize, lens.data() + 2408);
    if (!applyNativeControlPixelPadding(packedPage, lens.mid(2400), &pixels, error))
    {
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
    qToLittleEndian<u32>(faceBytes, sheet.data() + 68);

    x = object->geometry.x();
    y = object->geometry.y();
    record[0] = 11;
    record[3] = 0x0e;
    qToLittleEndian<u16>(u16(x), record.data() + 4);
    qToLittleEndian<u16>(u16(y), record.data() + 6);
    qToLittleEndian<u16>(faceSize, record.data() + 8);
    qToLittleEndian<u16>(faceSize, record.data() + 10);
    qToLittleEndian<u32>(faceBytes, record.data() + 16);
    qToLittleEndian<u32>(2, record.data() + 0x100); // Circular meter mode within device type 11.
    qToLittleEndian<u16>(2, record.data() + 0x104); // Signed 16-bit local monitor.
    scalars.setByteOrder(QDataStream::LittleEndian);
    if (!scalars.device()->seek(0x108))
    {
        *error = QStringLiteral("仪表盘刻度和针轴字段定位失败。");
        return false;
    }
    // The firmware draws the moving needle. Store only the verified colors, modes, bounds and pivot.
    scalars << u32(8) << u32(0xff) << u32(0xffff00) << u32(0xff) << u32(1) << u32(1);
    scalars << 0.0 << 100.0 << 53.57142857142858 << (x + 100.0) << (y + 100.0);
    if (scalars.status() != QDataStream::Ok)
    {
        *error = QStringLiteral("仪表盘刻度和针轴字段写入失败。");
        return false;
    }
    // Copy just the descriptor prefix. The original firmware owns the runtime value and redraw caches.
    record.replace(0x148, 12, monitor.constData(), 12);

    parts.insert(QStringLiteral("SheetPara.dat"), sheet);
    parts.insert(QStringLiteral("SheetPixel.dat"), packedPage);
    parts.insert(QStringLiteral("ControlPara.dat"), record);
    parts.insert(QStringLiteral("ControlPixel.dat"), pixels);
    parts.insert(QStringLiteral("PicLenPara.dat"), lens);
    parts.insert(QStringLiteral("AddrPara.dat"), scan);
    return true;
}
