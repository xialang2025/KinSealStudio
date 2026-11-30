//20261130-1 add: Native V122 local flow records shared between the writer and package validator.

/******************************************************************************
 * Function Name   : buildNativeFlowRecord
 * Description     : Encode the verified fixed-style local three-frame flow control.
 * Input Parameters: source project, control record destination, diagnostic
 * Return Value    : True after constructing the complete type-21 record.
 * Date            : 2026.11.30
 ******************************************************************************/
static bool buildNativeFlowRecord(const HmiProject &project, QByteArray *record,
                                  QString *error) //20261130-1 add
{
    constexpr u16 width = 201;
    constexpr u16 height = 101;
    constexpr u32 frameCount = 3;
    const QRect screen(0, 0, 800, 480);
    const HmiObject *object;
    QByteArray candidate(640, char(0));
    FlowBlockProperties expected;
    QRect bounds;
    QString diagnostic;
    u32 trigger;
    bool triggerOk;

    if (error == nullptr) { error = &diagnostic; }
    if (record == nullptr || project.pageCount() != 1 || project.pageWidth != screen.width() ||
        project.pageHeight != screen.height() || project.objects.size() != 1 || project.languages.size() != 1 ||
        !project.connections.isEmpty() || !project.configurationNodes.isEmpty() || !project.references.isEmpty() ||
        !project.macros.isEmpty() || !project.pictures.isEmpty() || !project.animations.isEmpty()) {
        *error = QStringLiteral("流动块设备编译需要单页、单语言及单个本地控件。");
        return false;
    }
    object = &project.objects.first();
    bounds = QRect(object->geometry.topLeft(), QSize(width, height));
    expected.triggerAddress = object->flowBlock.triggerAddress;
    trigger = expected.triggerAddress.mid(2).toUInt(&triggerOk);
    if (object->type != QStringLiteral("flow") || object->geometry.size() != QSize(width - 1, height - 1) ||
        !screen.contains(bounds) || bounds.x() == 0 || bounds.y() == 0 ||
        !object->subpixelOffset.isNull() || object->hasAppearanceFlip() || !object->address.isEmpty() ||
        !object->text.isEmpty() || !object->extensions.isEmpty() || !triggerOk || trigger > 4095 ||
        expected.triggerAddress != QStringLiteral("LB") + QString::number(trigger) ||
        expected.toJson() != object->flowBlock.toJson()) {
        *error = QStringLiteral("流动块设备编译支持原厂 200×100 默认横向三帧样式及本地 LB 触发。");
        return false;
    }

    candidate[0] = 21;
    candidate[3] = 1;
    qToLittleEndian<u16>(u16(bounds.x()), candidate.data() + 4);
    qToLittleEndian<u16>(u16(bounds.y()), candidate.data() + 6);
    qToLittleEndian<u16>(width, candidate.data() + 8);
    qToLittleEndian<u16>(height, candidate.data() + 10);
    qToLittleEndian<u32>(u32(width) * height * 2U * frameCount, candidate.data() + 0x10);
    // Direction is zero (left). The device consumes a delay of four ticks for the medium preset.
    qToLittleEndian<u16>(1, candidate.data() + 0x100);
    qToLittleEndian<u16>(4, candidate.data() + 0x104);
    candidate[0x10d] = 'B';
    candidate[0x10f] = 1;
    qToLittleEndian<u32>(trigger, candidate.data() + 0x114);
    *record = std::move(candidate);
    return true;
}
