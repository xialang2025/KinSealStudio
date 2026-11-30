//20261130-4 add: V122 native constant-range mover record and local operand.

/******************************************************************************
 * Function Name   : buildNativeMoveTrackRecord
 * Description     : Encode one local U16 silver-ball mover with a fixed numerical range.
 * Input Parameters: source project, output control record, diagnostic
 * Return Value    : True after generating the complete type-50 device record.
 * Date            : 2026.11.30
 ******************************************************************************/
static bool buildNativeMoveTrackRecord(const HmiProject &project, QByteArray *record,
                                        QString *error) //20261130-4 add
{
    constexpr u16 width = 200;
    constexpr u16 height = 100;
    const QRect page(0, 0, 800, 480);
    const HmiObject *object;
    const MoveTrackProperties *track;
    MoveTrackProperties expected;
    QByteArray candidate(640, char(0));
    QRect bounds;
    QString diagnostic;
    u32 address, minimum, maximum;
    bool addressOk, minimumOk, maximumOk;

    if (error == nullptr) {
        error = &diagnostic;
    }
    if (record == nullptr || project.pageCount() != 1 || project.pageWidth != page.width() ||
        project.pageHeight != page.height() || project.objects.size() != 1 || project.languages.size() != 1 ||
        !project.connections.isEmpty() || !project.configurationNodes.isEmpty() || !project.references.isEmpty() ||
        !project.macros.isEmpty() || !project.pictures.isEmpty() || !project.animations.isEmpty()) {
        *error = QStringLiteral("移动轨迹设备编译需要单页、单语言及单个本地控件。");
        return false;
    }
    object = &project.objects.first();
    track = &object->moveTrack;
    bounds = object->geometry;
    expected.address = track->address;
    expected.minimum = track->minimum;
    expected.maximum = track->maximum;
    expected.direction = track->direction;
    expected.distance = track->distance;
    address = track->address.mid(2).toUInt(&addressOk, 10);
    minimum = track->minimum.toUInt(&minimumOk, 10);
    maximum = track->maximum.toUInt(&maximumOk, 10);
    if (object->type != QStringLiteral("track") || bounds.size() != QSize(width, height) ||
        !page.contains(bounds) || bounds.x() == 0 || bounds.y() == 0 || !object->subpixelOffset.isNull() ||
        object->hasAppearanceFlip() || !object->address.isEmpty() || !object->text.isEmpty() ||
        !object->extensions.isEmpty() || !addressOk || address > 4095U || !minimumOk || !maximumOk ||
        maximum > 65535U || minimum >= maximum || track->minimum != QString::number(minimum) ||
        track->maximum != QString::number(maximum) || track->direction < 0 || track->direction > 3 ||
        track->distance < 1 || track->distance > 900 || track->address != QStringLiteral("LW") + QString::number(address) ||
        expected.toJson() != track->toJson()) {
        *error = QStringLiteral("移动轨迹设备编译支持原厂银球 200×100、本地 LW、有序 U16 常量范围和正距离。");
        return false;
    }
    candidate[0] = 50;
    qToLittleEndian<u16>(u16(bounds.x()), candidate.data() + 4);
    qToLittleEndian<u16>(u16(bounds.y()), candidate.data() + 6);
    qToLittleEndian<u16>(width, candidate.data() + 8);
    qToLittleEndian<u16>(height, candidate.data() + 10);
    qToLittleEndian<u32>(u32(width) * height * 2U, candidate.data() + 0x10);
    qToLittleEndian<u32>(u32(track->distance), candidate.data() + 0x100);
    qToLittleEndian<u16>(u16(track->direction), candidate.data() + 0x104);
    qToLittleEndian<u32>(minimum, candidate.data() + 0x10c);
    qToLittleEndian<u32>(maximum, candidate.data() + 0x110);
    candidate[0x115] = 'W';
    qToLittleEndian<u32>(address, candidate.data() + 0x11c);
    // Retain the two local inactive bound families without copying the native allocator remnants.
    candidate[0x139] = 'B';
    candidate[0x15d] = 'B';
    candidate[0x15f] = 1;
    qToLittleEndian<u32>(32, candidate.data() + 0x160);
    *record = std::move(candidate);
    return true;
}
