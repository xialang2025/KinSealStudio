#include "bit_button_payload_compiler.h"
#include "native_bit_button_control.h"

#include <QRegularExpression>
#include <QtEndian>
#include <limits>

/******************************************************************************
 * Function Name   : nativeMultiStateRegisters
 * Description     : Resolve the two active local U16 addresses and the admitted three-state device profile.
 * Input Parameters: multi-state object, monitor and write indices, error
 * Return Value    : True for the original three-state local device profile.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool nativeMultiStateRegisters(const HmiObject &object, u32 *monitor, u32 *write,
                                      QString *error) //20261129-9 add
{
    const MultiStateButtonProperties &properties = object.multiStateButton;
    const BitButtonProperties &common = properties.common;
    static const QRegularExpression localWord(QStringLiteral("\\ALW(0|[1-9][0-9]*)\\z"));
    const QString writeAddress = properties.sameAddress ? properties.monitorAddress : properties.writeAddress;
    bool monitorValid;
    bool writeValid;
    int state;

    *monitor = properties.monitorAddress.mid(2).toUInt(&monitorValid);
    *write = writeAddress.mid(2).toUInt(&writeValid);
    if (object.type != QStringLiteral("multistate") || !properties.validate(error)) {
        return false;
    }
    if (properties.dataType != 0 || properties.stateCount != 3 || !monitorValid || !writeValid ||
        *monitor >= PlcAddressContext().localAddressCount || *write >= PlcAddressContext().localAddressCount ||
        !localWord.match(properties.monitorAddress).hasMatch() || !localWord.match(writeAddress).hasMatch() ||
        common.macroEnabled || common.notice || common.pressTimeEnabled || common.touch.visibilityEnabled ||
        common.visibility.visibilityEnabled || object.hasAppearanceFlip() || !object.subpixelOffset.isNull() ||
        !QRect(0, 0, 800, 480).contains(object.geometry) || object.geometry.isEmpty()) {
        if (error) { *error = QStringLiteral("多态按钮设备编译需要屏内整数坐标、三个状态和本地 U16 地址，且不含权限、通知、延时及翻转。"); }
        return false;
    }
    for (state = 0; state < properties.stateCount; ++state) {
        const BitButtonState *appearance = properties.state(state);
        if (appearance->flash || appearance->effect3d || appearance->transparent ||
            appearance->sameLanguage != common.states[0].sameLanguage) {
            if (error) { *error = QStringLiteral("多态按钮的三张状态图须统一同文，关闭闪烁、立体和透明。"); }
            return false;
        }
    }
    return true;
}

/******************************************************************************
 * Function Name   : buildNativeMultiStateButtonControl
 * Description     : Write the verified subtype-five record with clean local monitor and write descriptors.
 * Input Parameters: multi-state object, decoded pixel offsets and sizes, output, error
 * Return Value    : True with a complete 640-byte control record.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool buildNativeMultiStateButtonControl(const HmiObject &object,
                                               const NativeBitButtonControlOptions &options,
                                               QByteArray *control, QString *error) //20261129-9 add
{
    const MultiStateButtonProperties &properties = object.multiStateButton;
    HmiObject common = object;
    NativeBitButtonControlOptions commonOptions;
    QByteArray encoded;
    u32 monitor;
    u32 write;
    u32 frameBytes;
    unsigned long long pixelEnd;

    if (!control || !nativeMultiStateRegisters(object, &monitor, &write, error)) { return false; }
    frameBytes = u32(object.geometry.width()) * u32(object.geometry.height()) * 2U;
    pixelEnd = static_cast<unsigned long long>(options.uncompressedPixelOffset) + options.uncompressedPixelBytes;
    if (options.languageCount != 1 || options.uncompressedPixelBytes != frameBytes * 3U ||
        pixelEnd > std::numeric_limits<u32>::max()) {
        if (error) { *error = QStringLiteral("多态按钮需要一个语言的三张完整状态图，且解压像素偏移须有效。"); }
        return false;
    }
    // Borrow only the independently verified common geometry and disabled-access header.
    common.type = QStringLiteral("switch");
    common.hasBitButtonProperties = true;
    common.address = QStringLiteral("LB0");
    common.bitButton = properties.common;
    common.bitButton.operation = 0;
    common.bitButton.pressTime = qMax(1, common.bitButton.pressTime);
    commonOptions.uncompressedPixelBytes = frameBytes;
    if (!buildNativeBitButtonControl(common, commonOptions, &encoded, error)) { return false; }

    qToLittleEndian<u32>(options.uncompressedPixelOffset, encoded.data() + 0x0c);
    qToLittleEndian<u32>(options.uncompressedPixelBytes, encoded.data() + 0x10);
    encoded.replace(0x100, 0xc0, QByteArray(0xc0, char(0)));
    qToLittleEndian<u16>(u16(5), encoded.data() + 0x106);
    encoded[0x10c] = char(properties.sameAddress);
    qToLittleEndian<u32>(u32(properties.stateCount), encoded.data() + 0x110);
    qToLittleEndian<u32>(u32(properties.action), encoded.data() + 0x114);
    // The firmware uses descriptor zero for monitoring and descriptor one for actual writes.
    encoded[0x11d] = 'W';
    encoded[0x11f] = 1;
    qToLittleEndian<u32>(monitor, encoded.data() + 0x124);
    encoded[0x141] = 'W';
    encoded[0x143] = 1;
    qToLittleEndian<u32>(write, encoded.data() + 0x148);
    encoded[0x1bc] = char(properties.common.states[0].sameLanguage);
    qToLittleEndian<u16>(u16(properties.common.pressTime * 100), encoded.data() + 0x1be);
    *control = encoded;
    return true;
}

/******************************************************************************
 * Function Name   : buildNativeMultiStateButtonSprites
 * Description     : Reuse the native vector-to-RGB565 pipeline for the three actual state appearances.
 * Input Parameters: multi-state object, language, output frames, error, page underlay, overlays
 * Return Value    : True with independent frame entries in ascending state order.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool buildNativeMultiStateButtonSprites(const HmiObject &object, const QString &language,
                                               BitButtonSpriteSet *sprites, QString *error,
                                               const QImage &underlay, const QList<HmiObject> &overlays) //20261129-9 add
{
    HmiObject renderObject = object;
    u32 monitor;
    u32 write;

    if (!nativeMultiStateRegisters(object, &monitor, &write, error)) { return false; }
    // The existing multi-state lamp art path uses the same installed vector shapes and caption rasterizer.
    renderObject.type = QStringLiteral("switch");
    renderObject.hasBitButtonProperties = true;
    renderObject.hasLampProperties = true;
    renderObject.bitButton = object.multiStateButton.common;
    renderObject.lamp.monitorMode = 2;
    renderObject.lamp.multiStateCount = object.multiStateButton.stateCount;
    renderObject.lamp.extraStates = object.multiStateButton.extraStates;
    return buildBitButtonSprites(renderObject, language, {0, 1, 2}, sprites, error, underlay, overlays);
}
