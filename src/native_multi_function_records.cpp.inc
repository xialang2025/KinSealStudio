//20261130-5 add: V122 type-38 local commands in single-frame multifunction buttons.

/******************************************************************************
 * Function Name   : buildNativeMultiFunctionRecord
 * Description     : Encode an ordered list of local writes for the default native button appearance.
 * Input Parameters: project, output record, diagnostic
 * Return Value    : True after generating a complete 640-byte record.
 * Date            : 2026.11.30
 ******************************************************************************/
static bool buildNativeMultiFunctionRecord(const HmiProject &project, QByteArray *record,
                                           QString *error) //20261130-5 add
{
    constexpr u16 width = 200;
    constexpr u16 height = 100;
    const QRect page(0, 0, 800, 480);
    const HmiObject *object;
    const MultiFunctionButtonProperties *button;
    const BitButtonState *state;
    MultiFunctionButtonProperties expected;
    QByteArray candidate(640, char(0));
    QRect bounds;
    QString diagnostic, space;
    double constant;
    quint64 constantBits;
    u32 address, value;
    int index;
    char *slot, *descriptor;
    bool addressOk, valueOk, bit;

    if (error == nullptr) {
        error = &diagnostic;
    }
    if (record == nullptr || project.pageCount() != 1 || project.pageWidth != page.width() ||
        project.pageHeight != page.height() || project.objects.size() != 1 || project.languages.size() != 1 ||
        !project.connections.isEmpty() || !project.configurationNodes.isEmpty() || !project.references.isEmpty() ||
        !project.macros.isEmpty() || !project.pictures.isEmpty() || !project.animations.isEmpty()) {
        *error = QStringLiteral("多功能按钮设备编译需要单页、单语言及单个本地控件。");
        return false;
    }
    object = &project.objects.first();
    button = &object->multiFunctionButton;
    state = &button->common.states[0];
    bounds = object->geometry;
    expected.commands = button->commands;
    // An empty caption makes the stored font irrelevant to the single factory frame.
    expected.common.states[0].text = state->text;
    if (object->type != QStringLiteral("multifunction") || bounds.size() != QSize(width, height) ||
        !page.contains(bounds) || !object->subpixelOffset.isNull() || object->hasAppearanceFlip() ||
        !object->address.isEmpty() || !object->text.isEmpty() || !object->extensions.isEmpty() ||
        !bitButtonContent(*state, project.languages.first()).isEmpty() ||
        expected.toJson() != button->toJson() || button->commands.isEmpty() || button->commands.size() > 7) {
        *error = QStringLiteral("多功能按钮设备编译需要原厂 200×100 无文字的单态外观和一至七条命令。");
        return false;
    }

    candidate[0] = 38;
    qToLittleEndian<u16>(u16(bounds.x()), candidate.data() + 4);
    qToLittleEndian<u16>(u16(bounds.y()), candidate.data() + 6);
    qToLittleEndian<u16>(width, candidate.data() + 8);
    qToLittleEndian<u16>(height, candidate.data() + 10);
    qToLittleEndian<u32>(u32(width) * height * 2U, candidate.data() + 0x10);
    candidate[0x103] = char(button->commands.size());
    for (index = 0; index < button->commands.size(); ++index) {
        const MultiFunctionCommand &command = button->commands.at(index);
        bit = command.kind == 0;
        space = bit ? QStringLiteral("LB") : QStringLiteral("LW");
        address = command.address.mid(2).toUInt(&addressOk, 10);
        if (!addressOk || address > 4095U || command.address != space + QString::number(address) ||
            (bit && (command.operation < 0 || command.operation > 1)) ||
            (!bit && (command.kind != 2 || command.operation != 1 || command.dataType != 2))) {
            *error = QStringLiteral("多功能按钮设备编译支持本地 LB 置位、复位和本地 LW 写 16 位正整数。");
            return false;
        }
        // The source command order is the order executed by the firmware on touch.
        slot = candidate.data() + 0x108 + 0x34 * index;
        slot[0] = bit ? char(1) : char(2);
        slot[4] = char(command.operation);
        descriptor = slot + 8;
        if (!bit) {
            value = command.value.toUInt(&valueOk, 10);
            if (!valueOk || value > 65535U) {
                *error = QStringLiteral("多功能按钮的写入常量须为 0 至 65535 的整数。");
                return false;
            }
            slot[5] = char(2);
            slot[6] = char(0x80); // The V122 U16 constant source marks the word command's carrier.
            constant = double(value);
            std::memcpy(&constantBits, &constant, sizeof(constantBits));
            qToLittleEndian<quint64>(constantBits, slot + 8);
            descriptor += 8;
        }
        descriptor[1] = bit ? 'B' : 'W';
        qToLittleEndian<u32>(address, descriptor + 8);
    }
    *record = std::move(candidate);
    return true;
}
