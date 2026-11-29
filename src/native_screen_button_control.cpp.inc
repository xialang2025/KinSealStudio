#include "bit_button_payload_compiler.h"
#include "native_bit_button_control.h"

#include <QtEndian>
#include <utility>

/******************************************************************************
 * Function Name   : prepareNativeScreenButtonAppearance
 * Description     : Validate ordinary navigation and adapt just its single enabled appearance to the shared renderer.
 * Input Parameters: screen button, temporary appearance carrier, error
 * Return Value    : True when the device profile uses one nonflashing, unmonitored state.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool prepareNativeScreenButtonAppearance(const HmiObject &object, HmiObject *carrier,
                                                QString *error) //20261129-18 add
{
    const ScreenButtonProperties &screen = object.screenButton;
    const BitButtonProperties &common = screen.common;

    if (!screen.validate(error)) {
        return false;
    }
    if (object.type != QStringLiteral("screen") || !object.address.isEmpty() ||
        object.hasBitButtonProperties || object.hasFunctionButtonProperties ||
        object.hasWordButtonProperties || object.hasLampProperties ||
        screen.action > 1 || (screen.action == 0 && screen.screenPageId.isEmpty()) ||
        common.indicator || common.states[0].flash || common.pressTimeEnabled) {
        if (error != nullptr) {
            *error = QStringLiteral("设备画面按钮只支持无监视、无闪烁或延时的普通画面跳转与返回。");
        }
        return false;
    }
    *carrier = object;
    carrier->type = QStringLiteral("switch");
    carrier->hasBitButtonProperties = true;
    carrier->bitButton = common;
    // The existing switch writer needs a valid local operating slot. Its data is replaced by the navigation union.
    carrier->address = QStringLiteral("LB0");
    carrier->bitButton.operation = 0;
    carrier->bitButton.pressTime = qMax(1, common.pressTime);
    carrier->bitButton.states[1] = common.states[0];
    return true;
}

/******************************************************************************
 * Function Name   : buildNativeScreenButtonControl
 * Description     : Encode type 10, subtype 2 with the independent ordinary-page target and authorization options.
 * Input Parameters: object, shared control options, resolved target table index, output, error
 * Return Value    : True when the verified navigation record has been published.
 * Date            : 2026.11.29
 ******************************************************************************/
[[maybe_unused]] static bool buildNativeScreenButtonControl(const HmiObject &object,
                                                             const NativeBitButtonControlOptions &options,
                                                             int targetIndex, QByteArray *control,
                                                             QString *error) //20261129-18 add
{
    HmiObject carrier;
    QByteArray record;

    if (control == nullptr || targetIndex < 0 || targetIndex >= 200 || options.languageCount != 1) {
        if (error != nullptr) {
            *error = QStringLiteral("画面按钮需要有效的画面表索引及一组设备图像。");
        }
        return false;
    }
    if (!prepareNativeScreenButtonAppearance(object, &carrier, error) ||
        !buildNativeBitButtonControl(carrier, options, &record, error)) {
        return false;
    }
    qToLittleEndian<u16>(u16(2), record.data() + 0x106);
    // Clear the reused switch operation and monitor union before placing subtype-2 fields.
    record.replace(0x10c, 0x1bc - 0x10c, QByteArray(0x1bc - 0x10c, char(0)));
    record[0x10c] = char(object.screenButton.requireLogin);
    record[0x10d] = char(object.screenButton.changeLevel);
    qToLittleEndian<u32>(u32(object.screenButton.action), record.data() + 0x118);
    qToLittleEndian<u32>(u32(targetIndex), record.data() + 0x120);
    qToLittleEndian<u32>(u32(object.screenButton.newLevel), record.data() + 0x124);
    // A disabled on-state and a disabled timer have no independent runtime values in this profile.
    record[0x10b] = char(0);
    qToLittleEndian<u16>(u16(0), record.data() + 0x1be);
    *control = std::move(record);
    return true;
}

/******************************************************************************
 * Function Name   : buildNativeScreenButtonSprites
 * Description     : Render the only active state in the established single-language RGB565 layout.
 * Input Parameters: object, selected language, sprite output, error, optional underlay and static text overlays
 * Return Value    : True when the native LZO frame and its directory entry are ready.
 * Date            : 2026.11.29
 ******************************************************************************/
[[maybe_unused]] static bool buildNativeScreenButtonSprites(const HmiObject &object, const QString &language,
                                                             BitButtonSpriteSet *sprites, QString *error,
                                                             const QImage &underlay = QImage(),
                                                             const QList<HmiObject> &overlays = {}) //20261129-18 add
{
    HmiObject carrier;

    if (!prepareNativeScreenButtonAppearance(object, &carrier, error)) {
        return false;
    }
    // V5.1 uses the same full-precision artwork and GDI caption path for these one-state buttons and lamps.
    // This temporary value selects that raster path only. The device subtype remains 2 in its own writer.
    carrier.hasLampProperties = true;
    carrier.lamp.monitorMode = 0;
    return buildBitButtonSprites(carrier, language, {0}, sprites, error, underlay, overlays);
}
