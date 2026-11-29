//20261129-23 add: Compile a single local U16 slider from the editor state.

/******************************************************************************
 * Function Name   : buildNativeSliderParts
 * Description     : Produce the frame border and fill independently and encode the firmware-drawn rail and thumb.
 * Input Parameters: project, output member table, diagnostic
 * Return Value    : True after constructing the supported one-slider device page.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool buildNativeSliderParts(const HmiProject &project, QMap<QString, QByteArray> &parts,
                                   QString *error)
{
    DeviceAddressCompiler addresses;
    SliderProperties expected;
    const HmiObject &object = project.objects.first();
    const SliderProperties &slider = object.slider;
    const bool vertical = slider.pointing == 2 && slider.direction == 0;
    const int width = object.geometry.width() + 1, height = object.geometry.height() + 1;
    const int originX = object.geometry.x(), originY = object.geometry.y();
    const QRect deviceRect(originX, originY, width, height);
    const QRect pageRect(0, 0, 800, 480);
    const u32 frameBytes = u32(width * height * 2);
    const QColor pageColor = HmiPageBackground::defaultColor();
    const u16 pageWord = u16(((pageColor.red() >> 3) << 11) | ((pageColor.green() >> 2) << 5) |
                             (pageColor.blue() >> 3));
    QByteArray page(800 * 480 * 2, char(0)), sheet(72, char(0)), lens(2412, char(0));
    QByteArray record(640, char(0)), frame, pagePixels, controlPixels, scan, address;
    QString diagnostic;
    u32 used, aligned;
    int x, y;

    if (!error) { error = &diagnostic; }
    expected.address = slider.address;
    expected.pointing = vertical ? 2 : 0;
    expected.direction = vertical ? 0 : 1;
    if (project.languages.size() != 1 || !project.connections.isEmpty() ||
        !project.configurationNodes.isEmpty() || !project.macros.isEmpty() ||
        !project.pictures.isEmpty() || !project.animations.isEmpty() ||
        !object.address.isEmpty() || !object.text.isEmpty() || !object.extensions.isEmpty() ||
        object.hasAppearanceFlip() || !object.subpixelOffset.isNull() || !pageRect.contains(deviceRect) ||
        width != (vertical ? 55 : 201) || height != 55 ||
        expected.toJson() != slider.toJson()) {
        *error = QStringLiteral("滑动开关设备编译支持单页、单语言、常量 0 至 100 和两个原厂默认矩形方向。");
        return false;
    }
    if (!nativeSingleChartPage(project.nativeSourceSnapshot, sheet, error) ||
        !addresses.prepare(project, &scan, error) ||
        !addresses.encode(slider.address, true, false, &address, error)) {
        return false;
    }
    if (!slider.address.startsWith(QStringLiteral("LW")) || scan != QByteArray(200, char(0)) ||
        address.at(0) != 0 || address.at(1) != 'W' || qFromLittleEndian<u32>(address.constData() + 8) > 4095U) {
        *error = QStringLiteral("滑动开关当前只支持 LW0 至 LW4095，不生成 PLC 扫描条目。");
        return false;
    }
    for (y = 1; y < pageRect.height(); ++y) {
        for (x = 1; x < pageRect.width(); ++x) {
            qToLittleEndian<u16>(pageWord, page.data() + 2 * (y * pageRect.width() + x));
        }
    }
    // Only the outer background belongs to the frame; the firmware paints rail, fill and thumb over it.
    frame.resize(frameBytes);
    frame.fill(char(0));
    for (y = 1; y < height - 1; ++y) {
        for (x = 1; x < width - 1; ++x) {
            qToLittleEndian<u16>(0xf79e, frame.data() + 2 * (y * width + x));
        }
    }
    if (!compressRgb565Frame(page, &pagePixels, error) ||
        !compressRgb565Pixels(frame, &controlPixels, error)) {
        return false;
    }
    used = u32(controlPixels.size());
    aligned = (used + 31U) & ~31U;
    controlPixels.append(aligned - used, char(0));
    qToLittleEndian<u32>(u32(pagePixels.size()), lens.data());
    qToLittleEndian<u32>(aligned, lens.data() + 800);
    qToLittleEndian<u32>(1, lens.data() + 1600);
    qToLittleEndian<u32>(aligned, lens.data() + 2404);
    qToLittleEndian<u32>(used, lens.data() + 2408);
    if (!applyNativeControlPixelPadding(pagePixels, lens.mid(2400), &controlPixels, error)) {
        return false;
    }
    sheet[2] = 1;
    writeNativeSheetTitle(sheet, project.pageName);
    qToLittleEndian<u16>(800, sheet.data() + 48);
    qToLittleEndian<u16>(480, sheet.data() + 50);
    std::fill_n(sheet.data() + 60, 8, char(0xff));
    qToLittleEndian<u32>(frameBytes, sheet.data() + 68);

    record[0] = 33;
    qToLittleEndian<u16>(u16(originX), record.data() + 4);
    qToLittleEndian<u16>(u16(originY), record.data() + 6);
    qToLittleEndian<u16>(u16(width), record.data() + 8);
    qToLittleEndian<u16>(u16(height), record.data() + 10);
    qToLittleEndian<u32>(frameBytes, record.data() + 16);
    // Only the local descriptor consumed by the read and write routes precedes the runtime cache at +0x10c.
    record[0x101] = 'W';
    std::memcpy(record.data() + 0x108, address.constData() + 8, 4);
    record[0x14b] = 1;
    qToLittleEndian<u16>(u16(originX + (vertical ? 22 : 5)), record.data() + 0x14e);
    qToLittleEndian<u16>(u16(originY + (vertical ? 5 : 22)), record.data() + 0x150);
    qToLittleEndian<u16>(vertical ? 44 : 10, record.data() + 0x152);
    qToLittleEndian<u16>(vertical ? 10 : 190, record.data() + 0x154);
    qToLittleEndian<u32>(0x0000ff00, record.data() + 0x158);
    qToLittleEndian<u32>(0x00f0f000, record.data() + 0x15c);
    qToLittleEndian<u32>(0x00f0f000, record.data() + 0x160);
    record[0x164] = 1;
    qToLittleEndian<u32>(0x00dcd2c8, record.data() + 0x168);
    qToLittleEndian<u16>(10, record.data() + 0x170);
    qToLittleEndian<u16>(50, record.data() + 0x172);
    record[0x177] = char(slider.pointing);
    record[0x178] = char(slider.direction);
    // The dormant scale options have the same defined values in both original records.
    qToLittleEndian<u16>(5, record.data() + 0x17a);
    qToLittleEndian<u16>(10, record.data() + 0x17c);
    qToLittleEndian<u16>(1, record.data() + 0x184);
    qToLittleEndian<u16>(5, record.data() + 0x186);
    qToLittleEndian<u16>(16, record.data() + 0x190);
    qToLittleEndian<u16>(5, record.data() + 0x192);
    qToLittleEndian<quint64>(0x4059000000000000ULL, record.data() + 0x1a0);
    parts.insert(QStringLiteral("SheetPara.dat"), sheet);
    parts.insert(QStringLiteral("SheetPixel.dat"), pagePixels);
    parts.insert(QStringLiteral("ControlPara.dat"), record);
    parts.insert(QStringLiteral("ControlPixel.dat"), controlPixels);
    parts.insert(QStringLiteral("PicLenPara.dat"), lens);
    parts.insert(QStringLiteral("AddrPara.dat"), scan);
    return true;
}
