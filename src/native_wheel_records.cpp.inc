//20261130-3 add: Native V122 local numeric wheel record, shared with device package validation.

/******************************************************************************
 * Function Name   : buildNativeWheelRecord
 * Description     : Encode the verified three-row local U16 wheel with range 0 to 100.
 * Input Parameters: source project, output record, diagnostic
 * Return Value    : True for a complete 640-byte type-51 record.
 * Date            : 2026.11.30
 ******************************************************************************/
static bool buildNativeWheelRecord(const HmiProject &project, QByteArray *record,
                                   QString *error) //20261130-3 add
{
    constexpr u16 width = 200;
    constexpr u16 height = 100;
    const QRect page(0, 0, 800, 480);
    const HmiObject *object;
    const WheelProperties *wheel;
    WheelProperties expected;
    QByteArray candidate(640, char(0));
    const double settings[] = {100.0, 0.0, 50.0, 1.0};
    QRect bounds;
    QString diagnostic;
    quint64 bits;
    u32 address;
    int index;
    bool addressOk;

    if (error == nullptr) {
        error = &diagnostic;
    }
    if (record == nullptr || project.pageCount() != 1 || project.pageWidth != page.width() ||
        project.pageHeight != page.height() || project.objects.size() != 1 || project.languages.size() != 1 ||
        !project.connections.isEmpty() || !project.configurationNodes.isEmpty() || !project.references.isEmpty() ||
        !project.macros.isEmpty() || !project.pictures.isEmpty() || !project.animations.isEmpty()) {
        *error = QStringLiteral("滚轮设备编译需要单页、单语言及单个本地控件。");
        return false;
    }
    object = &project.objects.first();
    wheel = &object->wheel;
    bounds = object->geometry;
    expected.address = wheel->address;
    expected.rollover = wheel->rollover;
    expected.sensitivity = wheel->sensitivity;
    address = wheel->address.mid(2).toUInt(&addressOk);
    if (object->type != QStringLiteral("wheel") || bounds.size() != QSize(width, height) || !page.contains(bounds) ||
        !object->subpixelOffset.isNull() || object->hasAppearanceFlip() || !object->address.isEmpty() ||
        !object->text.isEmpty() || !object->extensions.isEmpty() || !addressOk || address > 4095U ||
        wheel->address != QStringLiteral("LW") + QString::number(address) ||
        wheel->sensitivity < 1 || wheel->sensitivity > 99 || expected.toJson() != wheel->toJson()) {
        *error = QStringLiteral("滚轮设备编译支持原厂 200×100 三行、本地数值 0 至 100 和步距 1。");
        return false;
    }
    candidate[0] = 51;
    candidate[3] = 4;
    qToLittleEndian<u16>(u16(bounds.x()), candidate.data() + 4);
    qToLittleEndian<u16>(u16(bounds.y()), candidate.data() + 6);
    qToLittleEndian<u16>(width, candidate.data() + 8);
    qToLittleEndian<u16>(height, candidate.data() + 10);
    qToLittleEndian<u32>(u32(width) * height * 2U, candidate.data() + 0x10);
    candidate[0x100] = 1;
    candidate[0x101] = char(wheel->rollover);
    candidate[0x102] = char(wheel->sensitivity);
    candidate[0x105] = char(0x82);
    qToLittleEndian<u16>(3, candidate.data() + 0x106);
    qToLittleEndian<u32>(3, candidate.data() + 0x108);
    // The first preview label gives the device's text rectangle in absolute page coordinates.
    qToLittleEndian<u16>(u16(bounds.x()), candidate.data() + 0x10c);
    qToLittleEndian<u16>(u16(bounds.y() + 11), candidate.data() + 0x10e);
    qToLittleEndian<u16>(width, candidate.data() + 0x110);
    qToLittleEndian<u16>(16, candidate.data() + 0x112);
    qToLittleEndian<u32>(0xffffff, candidate.data() + 0x118);
    for (index = 0; index < 4; ++index) {
        // Max, min, native preview value and step are separate little-endian doubles.
        std::memcpy(&bits, &settings[index], sizeof(bits));
        qToLittleEndian<quint64>(bits, candidate.data() + 0x11c + 8 * index);
    }
    candidate[0x13d] = 'W';
    candidate[0x13f] = 1;
    qToLittleEndian<u16>(50, candidate.data() + 0x140);
    qToLittleEndian<u16>(0xffff, candidate.data() + 0x142);
    qToLittleEndian<u32>(address, candidate.data() + 0x144);
    qToLittleEndian<u16>(24, candidate.data() + 0x162);
    qToLittleEndian<u16>(16, candidate.data() + 0x164);
    *record = std::move(candidate);
    return true;
}
