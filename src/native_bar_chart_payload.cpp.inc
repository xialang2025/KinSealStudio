//20261129-8 add: V122 single local I16 solid bar device record and frames.

/******************************************************************************
 * Function Name   : nativeSingleChartPage
 * Description     : Check snapshot page fields against the original ordinary single-chart context.
 * Input Parameters: source snapshot, output page header, diagnostic.
 * Return Value    : True on a validated single page or a source-free default page.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool nativeSingleChartPage(const QByteArray &source, QByteArray &sheet, QString *error) //20261129-11 change
{
    QFile seed(QStringLiteral(":/native/chart-bar.sm"));
    QList<NativeSourceFieldSpan> fields, baselineFields;
    QMap<QString, QByteArray> settings, defaults;
    QByteArray baseline;
    const auto pageSettings = [](const QByteArray &raw, const QList<NativeSourceFieldSpan> &spans,
                                 QMap<QString, QByteArray> &out) {
        for (const NativeSourceFieldSpan &field : spans) {
            if ((field.path.startsWith(QStringLiteral("page.head.")) ||
                 field.path.startsWith(QStringLiteral("page.tail."))) &&
                field.path != QStringLiteral("page.head.18")) {
                out.insert(field.path, raw.mid(field.start, field.end - field.start));
            }
        }
    };

    // The default no-action ordinary page has row flag 1 and timeout 50.
    sheet[1] = 1;
    qToLittleEndian<u16>(50, sheet.data() + 56);
    if (source.isEmpty()) {
        return true;
    }
    if (!inspectNativeProjectSourceFields(source, &fields, error) ||
        !nativeProjectUsesSupportedDeviceDefaults(source, error)) {
        return false;
    }
    if (!seed.open(QIODevice::ReadOnly)) {
        *error = QStringLiteral("缺少原厂柱状图页面基准。");
        return false;
    }
    baseline = seed.readAll();
    if (!inspectNativeProjectSourceFields(baseline, &baselineFields, error)) {
        return false;
    }
    pageSettings(source, fields, settings);
    pageSettings(baseline, baselineFields, defaults);
    // Both witnessed page flags yield the same device page row and background.
    if (settings.value(QStringLiteral("page.head.14")) == QByteArray(1, char(1)) &&
        defaults.value(QStringLiteral("page.head.14")) == QByteArray(1, char(0))) {
        settings.insert(QStringLiteral("page.head.14"), defaults.value(QStringLiteral("page.head.14")));
    }
    if (settings != defaults) {
        *error = QStringLiteral("图表的页面动作、背景或页尾设置超出已核实的普通画面。");
        return false;
    }
    return true;
}

/******************************************************************************
 * Function Name   : buildNativeBarChartParts
 * Description     : Compile one verified local bar chart, with independently generated record and RGB565 frames.
 * Input Parameters: single-page project, output member map, diagnostic.
 * Return Value    : True after preparing the page, record, frames and empty local scan table.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool buildNativeBarChartParts(const HmiProject &project, QMap<QString, QByteArray> &parts, QString *error)
{
    const QRect screen(0, 0, 800, 480);
    DeviceAddressCompiler addresses;
    ChartProperties expected;
    QString diagnostic;
    QByteArray page(800 * 480 * 2, char(0)), packedPage, scan, monitor, inactiveAddress;
    QByteArray record(640, char(0)), pixels, lens(2400, char(0)), sheet(72, char(0)), raw, packed;
    const HmiObject *object;
    const ChartBarProperties *bar;
    QColor back, fill, pageColor;
    QDataStream scalars(&record, QIODevice::ReadWrite);
    int x, y, pos;
    u16 word;
    u32 frameBytes, aligned;
    const auto rgb565 = [](const QColor &color) {
        return u16(((color.red() >> 3) << 11) | ((color.green() >> 2) << 5) | (color.blue() >> 3));
    };

    if (error == nullptr) {
        error = &diagnostic;
    }
    if (!project.validateSinglePageBackend(error)) {
        return false;
    }
    if (project.objects.size() != 1 || project.languages.size() != 1 || !project.connections.isEmpty() ||
        !project.configurationNodes.isEmpty() || !project.macros.isEmpty() ||
        !project.pictures.isEmpty() || !project.animations.isEmpty()) {
        *error = QStringLiteral("柱状图设备编译需要单页、单语言和单个本地对象。");
        return false;
    }
    object = &project.objects.first();
    bar = &object->chart.bar;
    if (object->type != QStringLiteral("chart") || object->chart.shape != 0 || object->geometry.isEmpty() ||
        !screen.contains(object->geometry) || !object->subpixelOffset.isNull() || object->hasAppearanceFlip() ||
        !object->address.isEmpty() || !object->text.isEmpty() || !object->extensions.isEmpty()) {
        *error = QStringLiteral("设备编译仅核实了画面内整像素位置、未翻转的柱状图。");
        return false;
    }
    expected.bar.address = bar->address;
    expected.bar.background = bar->background;
    expected.bar.foreground = bar->foreground;
    back = QColor(bar->background);
    fill = QColor(bar->foreground);
    if (!bar->address.startsWith(QStringLiteral("LW")) || !back.isValid() || !fill.isValid() ||
        back.alpha() != 255 || fill.alpha() != 255 || expected.toJson() != object->chart.toJson()) {
        *error = QStringLiteral("柱状图只支持本地 I16、向上纯色、常量 0..100、无两极和显现的配置。");
        return false;
    }
    if (!nativeSingleChartPage(project.nativeSourceSnapshot, sheet, error) ||
        !addresses.prepare(project, &scan, error) ||
        !addresses.encode(bar->address, true, false, &monitor, error) ||
        !addresses.encode(QStringLiteral("LB0"), false, false, &inactiveAddress, error)) {
        return false;
    }
    if (scan != QByteArray(200, char(0)) || monitor.at(0) != 0 || monitor.at(1) != 'W' ||
        qFromLittleEndian<u32>(monitor.constData() + 8) > 4095U) {
        *error = QStringLiteral("柱状图只允许 LW0..LW4095 的本地监视，不生成 PLC 扫描条目。");
        return false;
    }

    // The board's native background and the previous frame's padding share a compression workspace.
    pageColor = HmiPageBackground::defaultColor();
    word = rgb565(pageColor);
    for (y = 1; y < screen.height(); ++y) {
        for (x = 1; x < screen.width(); ++x) {
            qToLittleEndian<u16>(word, page.data() + 2 * (y * screen.width() + x));
        }
    }
    if (!compressRgb565Frame(page, &packedPage, error)) {
        return false;
    }
    frameBytes = u32(object->geometry.width() * object->geometry.height() * 2);
    raw.resize(frameBytes);
    for (const QColor &color : {back, fill}) {
        word = rgb565(color);
        for (pos = 0; pos < raw.size(); pos += 2) {
            qToLittleEndian<u16>(word, raw.data() + pos);
        }
        if (!compressRgb565Pixels(raw, &packed, error)) {
            return false;
        }
        aligned = (u32(packed.size()) + 31U) & ~31U;
        pos = lens.size();
        lens.append(12, char(0));
        qToLittleEndian<u32>(aligned, lens.data() + pos + 4);
        qToLittleEndian<u32>(u32(packed.size()), lens.data() + pos + 8);
        pixels.append(packed);
        pixels.append(aligned - u32(packed.size()), char(0));
    }
    if (!applyNativeControlPixelPadding(packedPage, lens.mid(2400), &pixels, error)) {
        return false;
    }
    qToLittleEndian<u32>(u32(packedPage.size()), lens.data());
    qToLittleEndian<u32>(u32(pixels.size()), lens.data() + 800);
    qToLittleEndian<u32>(2, lens.data() + 1600);
    sheet[2] = 1;
    writeNativeSheetTitle(sheet, project.pageName);
    qToLittleEndian<u16>(u16(screen.width()), sheet.data() + 48);
    qToLittleEndian<u16>(u16(screen.height()), sheet.data() + 50);
    std::fill_n(sheet.data() + 60, 8, char(0xff));
    qToLittleEndian<u32>(frameBytes * 2U, sheet.data() + 68);

    record[0] = 11;
    record[3] = 0x0e;
    qToLittleEndian<u16>(u16(object->geometry.x()), record.data() + 4);
    qToLittleEndian<u16>(u16(object->geometry.y()), record.data() + 6);
    qToLittleEndian<u16>(u16(object->geometry.width()), record.data() + 8);
    qToLittleEndian<u16>(u16(object->geometry.height()), record.data() + 10);
    qToLittleEndian<u32>(frameBytes * 2U, record.data() + 16);
    qToLittleEndian<u16>(2, record.data() + 0x106); // Original signed 16-bit source type.
    qToLittleEndian<u16>(5, record.data() + 0x10a); // Original up direction.
    // The original descriptor's fourth byte differs between two same-source builds.
    // Preserve only the verified local type/register fields and keep the dormant limit slots local.
    record.replace(0x124, monitor.size(), monitor);
    record.replace(0x148, inactiveAddress.size(), inactiveAddress);
    record.replace(0x16c, inactiveAddress.size(), inactiveAddress);
    // The copy stops at 0x190 in the firmware. Never copy its unused addresses, flags or runtime-cache residues from captured DATs.
    scalars.setByteOrder(QDataStream::LittleEndian);
    if (!scalars.device()->seek(0x10c)) {
        *error = QStringLiteral("柱状图常量字段定位失败。");
        return false;
    }
    scalars << 0.0 << bar->minimum.toDouble() << bar->maximum.toDouble(); // Midpoint, lower bound, upper bound.
    if (scalars.status() != QDataStream::Ok) {
        *error = QStringLiteral("柱状图常量字段写入失败。");
        return false;
    }
    parts.insert(QStringLiteral("SheetPara.dat"), sheet);
    parts.insert(QStringLiteral("SheetPixel.dat"), packedPage);
    parts.insert(QStringLiteral("ControlPara.dat"), record);
    parts.insert(QStringLiteral("ControlPixel.dat"), pixels);
    parts.insert(QStringLiteral("PicLenPara.dat"), lens);
    parts.insert(QStringLiteral("AddrPara.dat"), scan);
    return true;
}
