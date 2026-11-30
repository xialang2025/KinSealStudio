#include "device_package.h"
#include "bit_button_renderer.h" //20261130-5 add
#include "device_target.h" //20261122-3 add
#include "device_transfer_plan.h"
#include "native_project_codec.h"
#include "lzokay.hpp"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDataStream> //20261127-12 add
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QtEndian>
#include <algorithm> //20261129-18 add
#include <cmath> //20261129-3 add
#include <cstring> //20261128-12 add
#include <memory>

using u16 = unsigned short;
using u32 = unsigned int;
using u8 = unsigned char;

#include "native_dual_page_payload.cpp.inc" //20261129-18 add
#include "native_local_alarm_tables.cpp.inc" //20261129-22 add
#include "native_history_data_records.cpp.inc" //20261129-30 add
#include "native_data_group_records.cpp.inc" //20261129-31 add
#include "native_flow_records.cpp.inc" //20261130-1 add
#include "native_dropdown_records.cpp.inc" //20261130-2 add
#include "native_wheel_records.cpp.inc" //20261130-3 add
#include "native_move_track_records.cpp.inc" //20261130-4 add
#include "native_multi_function_records.cpp.inc" //20261130-5 add
#include "native_history_trend_records.cpp.inc" //20261130-6 add
#include "native_recipe_records.cpp.inc" //20261130-7 add
#include "native_curve_control_records.cpp.inc" //20261201-1 add

//20261113-11 add: Names are fixed by segment identity, never supplied by a manifest path.
static const char *packageNames[] = {"SysPara.dat","SheetPara.dat","AlarmPara.dat","Collect.dat","AddrPara.dat",
    "PicLenPara.dat","Curve.dat","upLoad.knr","SheetPixel.dat","Modbus_RTU_com1.bin",
    "ControlPara.dat","ControlPixel.dat","MarcoVar.dat","MarcoRun.dat"};

/******************************************************************************
 * Function Name   : packageFailure
 * Description     : Return an offline diagnostic without touching any device or published directory.
 * Input Parameters: error, message
 * Return Value    : False.
 * Date            : 2026.11.13
 ******************************************************************************/
static bool packageFailure(QString *error, const QString &message) //20261113-11 add
{
    if (error != nullptr) { *error = message; }
    return false;
}

/******************************************************************************
 * Function Name   : packageSegmentName
 * Description     : Resolve native names for each disk layout including the thirteenth message member.
 * Input Parameters: segment count, static-macro layout, index
 * Return Value    : Native file name for the specified validated position.
 * Date            : 2026.11.28
 ******************************************************************************/
static QString packageSegmentName(int count, bool staticMacros, bool localAlarm, bool localRecipe,
                                  int index) //20261130-7 change
{
    if (localRecipe && index == 11) { return QStringLiteral("Recipe.dat"); }
    if (count == 13 && index == 12) { return localAlarm ? QStringLiteral("AlarmMuti.dat") : QStringLiteral("Message.dat"); }
    return QString::fromLatin1(packageNames[index + (staticMacros && index >= 10 ? 2 : 0)]);
}

/******************************************************************************
 * Function Name   : packageSha
 * Description     : Hash the exact file bytes used for publication and re-read checks.
 * Input Parameters: bytes
 * Return Value    : Lowercase hexadecimal SHA256.
 * Date            : 2026.11.13
 ******************************************************************************/
static QString packageSha(const QByteArray &bytes) //20261113-11 add
{
    return QString::fromLatin1(QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex());
}

/******************************************************************************
 * Function Name   : packageU32
 * Description     : Read a bounded little-endian index without relying on QByteArray's empty-data specialization.
 * Input Parameters: bytes, offset
 * Return Value    : The unsigned field, or zero outside its validated containing header.
 * Date            : 2026.11.13
 ******************************************************************************/
static u32 packageU32(const QByteArray &bytes, qsizetype offset) //20261128-12 change
{
    u32 value = 0;
    int index;

    if (offset < 0 || offset > bytes.size()-4) { return 0; }
    for (index=0;index<4;++index) { value |= u32(static_cast<unsigned char>(bytes.at(offset+index))) << (index*8); }
    return value;
}

/******************************************************************************
 * Function Name   : validPackageI16ConstantLimits
 * Description     : Check two consecutive binary64 limits for the local signed integer control.
 * Input Parameters: Validated 640-byte record, offset of maximum followed by minimum.
 * Return Value    : True for representable, ordered integer limits.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool validPackageI16ConstantLimits(const QByteArray &record, qsizetype offset) //20261129-6 add
{
    const quint64 maxBits = qFromLittleEndian<quint64>(record.constData() + offset);
    const quint64 minBits = qFromLittleEndian<quint64>(record.constData() + offset + 8);
    double maximum, minimum;

    static_assert(sizeof(maximum) == sizeof(maxBits), "Device limits use IEEE binary64.");
    std::memcpy(&maximum, &maxBits, sizeof(maximum));
    std::memcpy(&minimum, &minBits, sizeof(minimum));
    return std::isfinite(maximum) && std::isfinite(minimum) && minimum >= -32768 && maximum <= 32767 &&
           minimum <= maximum && std::trunc(minimum) == minimum && std::trunc(maximum) == maximum;
}

/******************************************************************************
 * Function Name   : validateMacroSchedulePayloads
 * Description     : Validate that schedule rows address the actual macro image and have safe local trigger offsets.
 * Input Parameters: payloads, staticMacros, error
 * Return Value    : True if there is no schedule or all serialized schedule rows can be resolved.
 * Date            : 2026.11.23
 ******************************************************************************/
static bool validateMacroSchedulePayloads(const QVector<QByteArray> &payloads, bool staticMacros,
                                          QString *error) //20261123-22 add
{
    const QByteArray &system = payloads.at(0);
    const int global = u8(system.at(0x528));
    const int initial = u8(system.at(0x82c));
    const int macroVarIndex = staticMacros ? 10 : 12;
    int macroCount;
    int row;
    int trigger;
    u16 mode;
    u16 bodySize;
    qsizetype imageSize;

    if (global == 0 && initial == 0)
    {
        return true;
    }
    if (global > 64 || initial > 16 || payloads.size() != macroVarIndex + 2 ||
        payloads.last().size() <= 1024 || payloads.last().size() > 0x20000)
    {
        return packageFailure(error, QStringLiteral("调度宏行数无效或设备包缺少宏编译数据。"));
    }
    macroCount = u8(payloads.last().at(0));
    if (macroCount < 1 || macroCount > 100 || payloads.at(macroVarIndex).size() != macroCount * 904)
    {
        return packageFailure(error, QStringLiteral("调度宏数量和宏变量长度不匹配。"));
    }
    imageSize = 1024;
    for (row = 0; row < macroCount; ++row)
    {
        bodySize = qFromLittleEndian<u16>(payloads.last().constData() + 102 + row * 2);
        if (bodySize == 0)
        {
            return packageFailure(error, QStringLiteral("调度宏包包含没有机器码的宏。"));
        }
        imageSize += bodySize;
    }
    if (imageSize != payloads.last().size())
    {
        return packageFailure(error, QStringLiteral("调度宏包的机器码长度与目录不匹配。"));
    }
    for (row = 0; row < initial; ++row)
    {
        if (u8(system.at(0x844 + row)) >= macroCount)
        {
            return packageFailure(error, QStringLiteral("第%1条初始化宏的索引超出已编译宏列表。").arg(row + 1));
        }
    }
    for (row = 0; row < global; ++row)
    {
        trigger = 0x882 + row * 40;
        mode = qFromLittleEndian<u16>(system.constData() + trigger);
        if (u8(system.at(0x52c + row * 12)) >= macroCount || packageU32(system, 0x534 + row * 12) > 65535 ||
            mode > 1 || (mode == 1 && (u8(system.at(trigger + 6)) != 100 || packageU32(system, trigger + 12) > 4096)))
        {
            return packageFailure(error, QStringLiteral("第%1条全局宏的索引、次数或本地触发地址无效。").arg(row + 1));
        }
    }
    return true;
}

/******************************************************************************
 * Function Name   : packageSnapshotKind
 * Description     : Bound decompression and distinguish a valid Lite model from a fully parsed supported native source.
 * Input Parameters: compressed, kind, error
 * Return Value    : True with an honest snapshot format; no USB or native compiler is called.
 * Date            : 2026.11.13
 ******************************************************************************/
static bool packageSnapshotKind(const QByteArray &compressed, QString *kind, QString *error) //20261113-11 add
{
    QByteArray source;
    QJsonDocument json;
    HmiProject project;

    if (compressed.size() < 4 || qFromBigEndian<u32>(compressed.constData()) > 256U*1024U*1024U)
    { return packageFailure(error,QStringLiteral("源快照缺少长度或超过Lite的256MiB解压保护上限。")); }
    source = qUncompress(compressed);
    if (source.isEmpty()) { return packageFailure(error,QStringLiteral("源快照解压失败。")); }
    json = QJsonDocument::fromJson(source);
    if (json.isObject() && json.object().value(QStringLiteral("format")).toString() == QStringLiteral("KinSealStudio-Prototype"))
    {
        if (!HmiProject::fromJson(json.object(),&project,error)) { return false; }
        *kind = QStringLiteral("lite-project-json"); return true;
    }
    if (!validateNativeProjectSourceStructure(source,error)) { return false; }
    *kind = QStringLiteral("native-sm"); return true;
}

/******************************************************************************
 * Function Name   : decodePackageFrame
 * Description     : Verify one independently compressed RGB565 block against its bounded raw length.
 * Input Parameters: compressed, rawLength, optional decoded frame
 * Return Value    : True for a complete LZO frame of the declared size.
 * Date            : 2026.11.13
 ******************************************************************************/
static bool decodePackageFrame(const QByteArray &compressed, u32 rawLength,
                               QByteArray *frame = nullptr) //20261129-23 change
{
    QByteArray decoded;
    std::size_t actual = 0;

    if (compressed.isEmpty() || rawLength == 0 || rawLength > 768000 || rawLength % 2 != 0) { return false; }
    decoded.resize(rawLength);
    if (lzokay::decompress(reinterpret_cast<const unsigned char *>(compressed.constData()),std::size_t(compressed.size()),
        reinterpret_cast<unsigned char *>(decoded.data()),std::size_t(decoded.size()),actual) != lzokay::EResult::Success ||
        actual != rawLength) {
        return false;
    }
    if (frame != nullptr) { *frame = std::move(decoded); }
    return true;
}

/******************************************************************************
 * Function Name   : validLocalSliderRecord
 * Description     : Validate the known local slider contract before using its offsets or frame.
 * Input Parameters: serialized record, device package, page/control/frame counts
 * Return Value    : True for the verified one-page, one-frame profile.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool validLocalSliderRecord(const QByteArray &record, const QVector<QByteArray> &payloads,
                                    int projectPages, int count, u32 objectBytes, u32 frameBytes) //20261129-23 add
{
    const char *data = record.constData();
    const bool vertical = record.at(0x177) == 2 && record.at(0x178) == 0;
    const u16 x = qFromLittleEndian<u16>(data + 4), y = qFromLittleEndian<u16>(data + 6);

    return payloads.size() == 12 && projectPages == 1 && count == 1 && objectBytes == frameBytes &&
        record.left(4) == QByteArray("\x21\0\0\0", 4) &&
        record.mid(0x14, 0xec) == QByteArray(0xec, char(0)) &&
        qFromLittleEndian<u16>(payloads[0].constData() + 2174) == 1 &&
        payloads[4] == QByteArray(200, char(0)) &&
        qFromLittleEndian<u16>(data + 8) == (vertical ? 55 : 201) && qFromLittleEndian<u16>(data + 10) == 55 &&
        record.mid(0x100, 4) == QByteArray("\0W\0\0", 4) && qFromLittleEndian<u32>(data + 0x108) <= 4095 &&
        record.at(0x148) == 0 && record.at(0x14b) == 1 && qFromLittleEndian<u16>(data + 0x14c) == 0 &&
        qFromLittleEndian<u16>(data + 0x14e) == x + (vertical ? 22 : 5) &&
        qFromLittleEndian<u16>(data + 0x150) == y + (vertical ? 5 : 22) &&
        qFromLittleEndian<u16>(data + 0x152) == (vertical ? 44 : 10) &&
        qFromLittleEndian<u16>(data + 0x154) == (vertical ? 10 : 190) &&
        qFromLittleEndian<u32>(data + 0x158) == 0x0000ff00U &&
        qFromLittleEndian<u32>(data + 0x15c) == 0x00f0f000U &&
        qFromLittleEndian<u32>(data + 0x160) == 0x00f0f000U &&
        record.at(0x164) == 1 && qFromLittleEndian<u32>(data + 0x168) == 0x00dcd2c8U &&
        qFromLittleEndian<u32>(data + 0x16c) == 0U &&
        qFromLittleEndian<u16>(data + 0x170) == 10 && qFromLittleEndian<u16>(data + 0x172) == 50 &&
        (vertical || (record.at(0x177) == 0 && record.at(0x178) == 1)) && record.at(0x194) == 0 &&
        qFromLittleEndian<quint64>(data + 0x198) == 0 &&
        qFromLittleEndian<quint64>(data + 0x1a0) == 0x4059000000000000ULL;
}

/******************************************************************************
 * Function Name   : validLocalSliderFrame
 * Description     : Confirm the decoded one-pixel frame border and opaque fill.
 * Input Parameters: expanded RGB565 bytes, verified device width and height
 * Return Value    : True for the original frame palette and rectangle.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool validLocalSliderFrame(const QByteArray &pixels, int width, int height) //20261129-23 add
{
    const char *data = pixels.constData();
    int x, y;
    u16 expected;

    for (y = 0; y < height; ++y) {
        for (x = 0; x < width; ++x) {
            expected = (x == 0 || y == 0 || x == width - 1 || y == height - 1) ? 0 : 0xf79e;
            if (qFromLittleEndian<u16>(data + 2 * (y * width + x)) != expected) {
                return false;
            }
        }
    }
    return true;
}

/******************************************************************************
 * Function Name   : nativeControlFrameTail
 * Description     : Read the unmodified compressed-output tail before overlaying the next LZO frame at offset zero.
 * Input Parameters: workspace seeded with the compressed background, actual compressed bytes, aligned length
 * Return Value    : Exactly the native padding bytes for this frame.
 * Date            : 2026.11.28
 ******************************************************************************/
static QByteArray nativeControlFrameTail(QByteArray *workspace, QByteArrayView frame, qsizetype aligned) //20261128-12 add
{
    const qsizetype actual = frame.size();
    const qsizetype retained = qMin(workspace->size(), aligned) - actual;
    QByteArray tail(aligned - actual, char(0));

    if (retained > 0) {
        std::memcpy(tail.data(), workspace->constData() + actual, size_t(retained));
    }
    // Shorter frames leave all older bytes above their end available to later frames.
    if (workspace->size() < actual) {
        workspace->resize(actual);
    }
    std::memcpy(workspace->data(), frame.data(), size_t(actual));
    return tail;
}

/******************************************************************************
 * Function Name   : applyNativeControlPixelPadding
 * Description     : Finalize sprite frame alignment after the page background and all actual compressed lengths are known.
 * Input Parameters: compressed background, 12-byte control image records without the page header, pixels, error
 * Return Value    : True after replacing only alignment bytes; invalid indexes leave the caller's pixels intact.
 * Date            : 2026.11.28
 ******************************************************************************/
bool applyNativeControlPixelPadding(const QByteArray &background, const QByteArray &records,
                                    QByteArray *pixels, QString *error) //20261128-12 add
{
    QByteArray workspace = background;
    QByteArray result;
    QByteArray tail;
    qsizetype offset = 0;
    qsizetype index;
    u32 actual;
    u32 aligned;

    if (!pixels || records.size() % 12 != 0) {
        return packageFailure(error, QStringLiteral("控件图帧的补齐索引无效。"));
    }
    result = *pixels;
    for (index = 0; index < records.size(); index += 12) {
        aligned = packageU32(records, index + 4);
        actual = packageU32(records, index + 8);
        if (packageU32(records, index) != 0 || !actual ||
            ((quint64(actual) + 31) & ~quint64(31)) != aligned || quint64(result.size() - offset) < aligned) {
            return packageFailure(error, QStringLiteral("控件图帧长度与补齐索引不符。"));
        }
        tail = nativeControlFrameTail(&workspace, QByteArrayView(*pixels).sliced(offset, actual), aligned);
        if (!tail.isEmpty()) {
            std::memcpy(result.data() + offset + actual, tail.constData(), size_t(tail.size()));
        }
        offset += aligned;
    }
    if (offset != result.size()) {
        return packageFailure(error, QStringLiteral("控件像素段末尾存在未索引的字节。"));
    }
    *pixels = result;
    return true;
}

/******************************************************************************
 * Function Name   : validateDevicePageStructure
 * Description     : Cross-check segment counts, control raw offsets, every frame, padding, and all single-page image indexes.
 * Input Parameters: payloads, error
 * Return Value    : True when the established ten/twelve/fourteen-segment structure closes.
 * Date            : 2026.11.13
 ******************************************************************************/
static bool validateDevicePageStructure(const QVector<QByteArray> &payloads, int projectPages,
                                        QString *error) //20261129-18 change
{
    const bool staticMacros = hasStaticMacroPayloads(payloads); //20261123-22 add
    const bool localAlarm = hasLocalAlarmPayloads(payloads); //20261129-22 add
    const bool localRecipe = hasLocalRecipePayloads(payloads); //20261130-7 add
    QVector<HmiDownloadStep> steps;
    QByteArray record;
    QByteArray chunk, sliderFrame; //20261129-23 change
    const QByteArray *lengths;
    u32 pictureCount;
    u32 pictureIndex = 0;
    u32 compressedOffset = 0;
    u32 rawOffset = 0;
    u32 frameBytes;
    u32 objectBytes;
    u32 padded;
    u32 actual;
    u32 frame;
    u32 type;
    u16 subtype;
    int index;
    int count;
    int slot;
    QString snapshotKind;
    QByteArray spriteWorkspace; //20261128-12 add
    QByteArray observedTail;
    QByteArray nativeTail;
    bool allNativeTails = true;
    bool allZeroTails = true;

    if (!staticMacros && !hasOfflineDisplayPayloads(payloads) && !buildDeviceTransferPlan(payloads,&steps,error)) { return false; } //20261123-22 change
    if (staticMacros || hasOfflineDisplayPayloads(payloads))
    {
        // The native files establish an offline shape. The live planner still requires its known segment combinations.
        for (const QByteArray &bytes : payloads)
        {
            if (bytes.isEmpty() || bytes.size() > 0x7fffffff)
            {
                return packageFailure(error, QStringLiteral("离线设备包包含空段或超长段。"));
            }
        }
    }
    if (!packageSnapshotKind(payloads[7],&snapshotKind,error)) { return false; }
    if (payloads[0].size() != 4998 || payloads[0].at(0x14) != 1 || payloads[1].size() != 72 ||
        payloads[5].size() < 2400 || (payloads[5].size()-2400)%12 != 0) //20261129-18 change
    { return packageFailure(error,QStringLiteral("设备段头长度或图像索引长度错误。")); }
    if (!validateMacroSchedulePayloads(payloads, staticMacros, error)) { return false; } //20261123-22 add
    if (!decodePackageFrame(payloads[8],768000)) { return packageFailure(error,QStringLiteral("页面背景LZO解压长度错误。")); }
    lengths = &payloads[5];
    pictureCount = packageU32(*lengths,0x640);
    if (pictureCount != u32((lengths->size()-2400)/12) || packageU32(*lengths,0) != u32(payloads[8].size()))
    { return packageFailure(error,QStringLiteral("页面图像计数或背景长度不一致。")); }
    for (index=1;index<200;++index)
    {
        for (slot=0;slot<3;++slot)
        {
            if (packageU32(*lengths,slot*800+index*4) != 0)
            { return packageFailure(error,QStringLiteral("单页设备包包含未支持的其它页面索引。")); }
        }
    }
    count = static_cast<unsigned char>(payloads[1][2]);
    if (localRecipe) { //20261130-7 add
        if (projectPages != 1 || count != 1 || pictureCount != 0 || packageU32(*lengths, 0x320) != 0 ||
            packageU32(payloads[10], 0x10) != 0 || packageU32(payloads[1], 0x44) != 0) {
            return packageFailure(error, QStringLiteral("配方表需要一张普通画面和无图帧的控件记录。"));
        }
        return true;
    }
    if (payloads.size() == 10 || staticMacros) //20261123-22 change
    {
        if (count != 0 || pictureCount != 0 || packageU32(*lengths,0x320) != 0 || qFromLittleEndian<u32>(payloads[1].constData()+0x44) != 0)
        { return packageFailure(error,QStringLiteral("静态包残留动态控件或图片索引。")); }
        return true;
    }
    if (count == 0 || payloads[10].size() != count*640 || packageU32(*lengths,0x320) != u32(payloads[11].size()))
    { return packageFailure(error,QStringLiteral("控制记录数量或控制像素长度不一致。")); }
    spriteWorkspace = payloads[8]; //20261128-12 add: The original compressor writes the page immediately before the first control frame.
    for (index=0;index<count;++index)
    {
        record = payloads[10].mid(index*640,640);
        type = static_cast<unsigned char>(record.at(0)); subtype = qFromLittleEndian<u16>(record.constData()+0x106); // The following byte is a macro flag, not the high byte of a u32 type.
        if ((type != 10 && type != 11 && type != 12 && type != 14 && type != 15 && type != 16 && type != 17 && //20261129-31 change
             type != 18 && type != 19 && type != 20 && type != 21 && type != 28 && type != 32 && type != 33 && type != 34 &&
             type != 35 && type != 38 && type != 39 && type != 40 && type != 47 && type != 50 && type != 51 &&
             type != 52 && type != 113) || //20261201-1 change
            (type == 10 && subtype > 5) || //20261129-18 change
            u32(qFromLittleEndian<u16>(record.constData()+4))+qFromLittleEndian<u16>(record.constData()+8) > 800 ||
            u32(qFromLittleEndian<u16>(record.constData()+6))+qFromLittleEndian<u16>(record.constData()+10) > 480)
        { return packageFailure(error,QStringLiteral("控制记录type/subtype或屏内几何尚未支持。")); }
        frameBytes = u32(qFromLittleEndian<u16>(record.constData()+8))*qFromLittleEndian<u16>(record.constData()+10)*2U;
        objectBytes = qFromLittleEndian<u32>(record.constData()+0x10);
        if (frameBytes == 0 || frameBytes > 768000 || objectBytes == 0 || objectBytes%frameBytes != 0 || qFromLittleEndian<u32>(record.constData()+0x0c) != rawOffset || quint64(rawOffset)+objectBytes > 0xffffffffULL)
        { return packageFailure(error,QStringLiteral("控件%1的rawOffset/rawBytes或帧尺寸错误。").arg(index)); }
        // A type-35 record and its language-major text table must be present together.
        if ((type == 35) != (payloads.size() == 13 && !localAlarm) ||
            ((type == 35 || type == 52) && (count != 1 || objectBytes != frameBytes))) { //20261129-22 change
            return packageFailure(error, QStringLiteral("消息或二维码记录与专用文件布局或单帧尺寸不符。"));
        }
        if (type == 32 && (projectPages != 1 || count != 1 || !hasLocalHistoryDataPayloads(payloads) ||
                           objectBytes != frameBytes)) { //20261129-30 add
            return packageFailure(error, QStringLiteral("本地历史数据显示包需要一页、一条控件记录和一帧底图。"));
        }
        if (type == 14 && (projectPages != 1 || count != 1 || !hasLocalDataGroupPayloads(payloads) ||
                           objectBytes != frameBytes || frameBytes != 241U * 161U * 2U)) { //20261129-31 add
            return packageFailure(error, QStringLiteral("本地数据群组包需要一页、一条控件记录和一帧底图。"));
        }
        if (type == 21 && (projectPages != 1 || count != 1 || !hasLocalFlowPayloads(payloads) ||
                           frameBytes != 201U * 101U * 2U || objectBytes != 3U * frameBytes)) { //20261130-1 add
            return packageFailure(error, QStringLiteral("本地流动块包需要一页、一条控件记录和三帧底图。"));
        }
        if (type == 39 && (projectPages != 1 || count != 1 || !hasLocalDropdownPayloads(payloads) ||
                           frameBytes != 200U * 100U * 2U || objectBytes != frameBytes)) { //20261130-2 add
            return packageFailure(error, QStringLiteral("本地下拉框包需要一页、一条控件记录和一帧底图。"));
        }
        if (type == 51 && (projectPages != 1 || count != 1 || !hasLocalWheelPayloads(payloads) ||
                           frameBytes != 200U * 100U * 2U || objectBytes != frameBytes)) { //20261130-3 add
            return packageFailure(error, QStringLiteral("本地滚轮包需要一页、一条控件记录和一帧底图。"));
        }
        if (type == 50 && (projectPages != 1 || count != 1 || !hasLocalMoveTrackPayloads(payloads) ||
                           frameBytes != 200U * 100U * 2U || objectBytes != frameBytes)) { //20261130-4 add
            return packageFailure(error, QStringLiteral("本地移动轨迹包需要一页、一条控件记录和一帧银球图片。"));
        }
        if (type == 38 && (projectPages != 1 || count != 1 || !hasLocalMultiFunctionPayloads(payloads) ||
                           frameBytes != 200U * 100U * 2U || objectBytes != frameBytes)) { //20261130-5 add
            return packageFailure(error, QStringLiteral("本地多功能按钮包需要一页、一条控件记录和一帧按钮图片。"));
        }
        if (type == 47 && (projectPages != 1 || count != 1 || !hasLocalHistoryTrendPayloads(payloads) ||
                           frameBytes != 241U * 161U * 2U || objectBytes != frameBytes)) { //20261130-6 add
            return packageFailure(error, QStringLiteral("本地历史趋势包需要一页、一条控件记录和一帧底图。"));
        }
        if ((type == 113 || type == 40) && (projectPages != 1 || count != 1 || !hasLocalNumericCurvePayloads(payloads) ||
                                            frameBytes != 241U * 161U * 2U || objectBytes != frameBytes)) { //20261201-1 add
            return packageFailure(error, QStringLiteral("趋势图和 X-Y 曲线包需要一页、一条控件记录和一帧底图。"));
        }
        if (type == 19 && (!localAlarm || projectPages != 1 || count > 3 || objectBytes != frameBytes || //20261129-24 change
            qFromLittleEndian<u16>(record.constData() + 8) != 320 || qFromLittleEndian<u16>(record.constData() + 10) != 60 ||
            record.mid(0x14, 0x100 - 0x14).count(char(0)) != 0x100 - 0x14 ||
            packageU32(record, 0x100) != u32(qFromLittleEndian<u16>(record.constData() + 4)) + 13 ||
            packageU32(record, 0x104) != u32(qFromLittleEndian<u16>(record.constData() + 6)) + 2 ||
            packageU32(record, 0x108) != 294 || packageU32(record, 0x10c) != 55 ||
            packageU32(record, 0x128) > 30 || packageU32(record, 0x12c) < 1 || packageU32(record, 0x12c) > 2 ||
            packageU32(record, 0x130) < 1 || packageU32(record, 0x130) > 2)) { //20261129-22 add
            return packageFailure(error, QStringLiteral("本地报警条记录的帧、文字矩形或滚动参数无效。"));
        }
        if ((type == 18 || type == 20) && //20261129-25 add
            (!localAlarm || projectPages != 1 || count > 3 || objectBytes != frameBytes ||
             qFromLittleEndian<u16>(record.constData() + 8) != 324 || qFromLittleEndian<u16>(record.constData() + 10) != 164 ||
             packageU32(record, 0x100) != qFromLittleEndian<u16>(record.constData() + 4) ||
             packageU32(record, 0x104) != u32(qFromLittleEndian<u16>(record.constData() + 6)) + 27 ||
             packageU32(record, 0x108) != 324 || packageU32(record, 0x10c) != 137 ||
             record.at(0x110) != 1 || record.at(0x111) != 1 || record.at(0x15) != 0 ||
             packageU32(record, 0x118) != 16 || packageU32(record, 0x120) != 5)) {
            return packageFailure(error, QStringLiteral("本地报警表记录的帧、数据区或行列无效。"));
        }
        if (type == 33 && !validLocalSliderRecord(record, payloads, projectPages, count, objectBytes, frameBytes)) { //20261129-23 add
            return packageFailure(error, QStringLiteral("滑动开关记录必须为已核实的本地 U16 单帧和固定范围。"));
        }
        if (type == 10 && subtype == 2) { //20261129-18 add
            if (payloads.size() != 12 || objectBytes != frameBytes || record.at(1) != 0 ||
                record.at(0x14) != 0 || record.at(0x15) != 0 || record.at(0x16) != 0 ||
                record.at(0x103) != 0 || record.at(0x10a) != 0 || record.at(0x10b) != 0 ||
                u8(record.at(0x10c)) > 1 || u8(record.at(0x10d)) > 1 || record.at(0x1bd) != 0 ||
                packageU32(record, 0x118) > 1 || packageU32(record, 0x120) >= u32(projectPages) ||
                packageU32(record, 0x124) < 1 || packageU32(record, 0x124) > 8 ||
                qFromLittleEndian<u16>(payloads[0].constData() + 2174) != 1) {
                return packageFailure(error, QStringLiteral("画面按钮的图像、权限、跳转目标或操作超出已验证范围。"));
            }
        }
        if (type == 10 && subtype == 5) { //20261129-9 add
            const u8 linked = u8(record.at(0x10c));
            const u32 monitor = packageU32(record, 0x124);
            const u32 write = packageU32(record, 0x148);
            if (payloads.size() != 12 || count != 1 || objectBytes / frameBytes != 3 || linked > 1 ||
                qFromLittleEndian<u16>(payloads[0].constData() + 2174) != 1 ||
                packageU32(record, 0x110) != 3 || packageU32(record, 0x114) > 5 || packageU32(record, 0x118) != 0 ||
                record.at(0x11c) != 0 || record.at(0x11d) != 'W' || record.at(0x11f) != 1 || monitor > 4095 ||
                record.at(0x140) != 0 || record.at(0x141) != 'W' || record.at(0x143) != 1 || write > 4095 ||
                (linked == 1 && monitor != write)) {
                return packageFailure(error, QStringLiteral("多态按钮需要单语言、本地 U16 和三个独立状态帧。"));
            }
        }
        if (type == 11) { //20261129-8 add
            const QByteArray commonGates = record.mid(0x14, 0x104 - 0x14);
            const u32 mode = packageU32(record, 0x100); //20261129-11 add
            if (payloads.size() != 12 || count != 1 || record.at(3) != 0x0e ||
                record.mid(0x14, 0x100 - 0x14).count(char(0)) != 0x100 - 0x14 || (mode != 0 && mode != 2 && mode != 3)) { //20261129-20 change
                return packageFailure(error, QStringLiteral("图表设备包需要单页单个已核实的本地控件。"));
            }
            if (mode == 0 && (objectBytes / frameBytes != 2 || commonGates.count(char(0)) != commonGates.size() ||
                record.at(0x104) != 0 || subtype != 2 ||
                qFromLittleEndian<u16>(record.constData() + 0x108) != 0 ||
                qFromLittleEndian<u16>(record.constData() + 0x10a) != 5 ||
                qFromLittleEndian<quint64>(record.constData() + 0x10c) != 0 ||
                qFromLittleEndian<quint64>(record.constData() + 0x114) != 0 ||
                qFromLittleEndian<quint64>(record.constData() + 0x11c) != 0x4059000000000000ULL ||
                record.at(0x124) != 0 || record.at(0x125) != 'W' || packageU32(record, 0x12c) > 4095 ||
                record.at(0x148) != 0 || record.at(0x149) != 'B' || packageU32(record, 0x150) != 0 ||
                record.at(0x16c) != 0 || record.at(0x16d) != 'B' || packageU32(record, 0x174) != 0)) {
                return packageFailure(error, QStringLiteral("柱状图要求单个本地 I16、向上双帧和常量 0 至 100。"));
            }
            if (mode == 2) { //20261129-11 add
                const double pivotX = qFromLittleEndian<u16>(record.constData() + 4) + 100.0;
                const double pivotY = qFromLittleEndian<u16>(record.constData() + 6) + 100.0;
                quint64 xBits, yBits;
                std::memcpy(&xBits, &pivotX, sizeof(xBits));
                std::memcpy(&yBits, &pivotY, sizeof(yBits));
                if (objectBytes != frameBytes || qFromLittleEndian<u16>(record.constData() + 8) != 200 ||
                    qFromLittleEndian<u16>(record.constData() + 10) != 200 ||
                    qFromLittleEndian<u16>(record.constData() + 0x104) != 2 || packageU32(record, 0x108) != 8 ||
                    packageU32(record, 0x10c) != 0xff || packageU32(record, 0x110) != 0xffff00 ||
                    packageU32(record, 0x114) != 0xff || packageU32(record, 0x118) != 1 || packageU32(record, 0x11c) != 1 ||
                    qFromLittleEndian<quint64>(record.constData() + 0x120) != 0 ||
                    qFromLittleEndian<quint64>(record.constData() + 0x128) != 0x4059000000000000ULL ||
                    qFromLittleEndian<quint64>(record.constData() + 0x130) != 0x404ac92492492493ULL ||
                    qFromLittleEndian<quint64>(record.constData() + 0x138) != xBits ||
                    qFromLittleEndian<quint64>(record.constData() + 0x140) != yBits ||
                    record.at(0x148) != 0 || record.at(0x149) != 'W' || packageU32(record, 0x150) > 4095) {
                    return packageFailure(error, QStringLiteral("仪表盘需要默认 200×200 单帧、本地 I16 和常量 0 至 100。"));
                }
            }
            if (mode == 3) { //20261129-20 add
                const u16 spriteX = qFromLittleEndian<u16>(record.constData() + 4);
                const u16 spriteY = qFromLittleEndian<u16>(record.constData() + 6);
                const double centerX = spriteX + 101.0;
                const double centerY = spriteY + 101.0;
                quint64 xBits, yBits;

                std::memcpy(&xBits, &centerX, sizeof(xBits));
                std::memcpy(&yBits, &centerY, sizeof(yBits));
                if (objectBytes != frameBytes || spriteX == 0 || spriteY == 0 ||
                    qFromLittleEndian<u16>(record.constData() + 8) != 202 ||
                    qFromLittleEndian<u16>(record.constData() + 10) != 202 ||
                    qFromLittleEndian<u16>(payloads[0].constData() + 2174) != 1 ||
                    packageU32(record, 0x104) != 0 || packageU32(record, 0x108) != 0xff ||
                    packageU32(record, 0x10c) != 0 || packageU32(record, 0x110) != 1 ||
                    packageU32(record, 0x114) != 0 || packageU32(record, 0x118) != 360 ||
                    packageU32(record, 0x11c) != 0xff || packageU32(record, 0x120) != 0 ||
                    packageU32(record, 0x124) != 1 ||
                    qFromLittleEndian<quint64>(record.constData() + 0x128) != 0 ||
                    qFromLittleEndian<quint64>(record.constData() + 0x130) != 0x4059000000000000ULL ||
                    qFromLittleEndian<quint64>(record.constData() + 0x138) != 0x4059000000000000ULL ||
                    qFromLittleEndian<quint64>(record.constData() + 0x140) != xBits ||
                    qFromLittleEndian<quint64>(record.constData() + 0x148) != yBits ||
                    record.at(0x150) != 0 || record.at(0x151) != 'W' || record.at(0x152) != 0 ||
                    packageU32(record, 0x158) > 4095) {
                    return packageFailure(error, QStringLiteral("圆环需要默认不透明红色整圆、本地 U16 和单个 202×202 设备帧。"));
                }
            }
        }
        if (type == 35) { //20261128-24 add
            const u16 states = qFromLittleEndian<u16>(record.constData() + 0x102);
            const u16 languages = qFromLittleEndian<u16>(payloads[0].constData() + 2174);
            const QByteArray &messages = payloads.at(12);
            if (record.at(0x101) != 0 || u8(record.at(0x100)) > 1 || record.at(0x120) != 0 ||
                record.at(0x121) != 'W' || quint64(packageU32(record, 0x128)) + 1U + u8(record.at(0x100)) > PlcAddressContext().localAddressCount ||
                states < 1 || states > 128 || languages < 1 || languages > 6 || messages.size() > 65535 ||
                messages.size() != int(states) * languages * 104) {
                return packageFailure(error, QStringLiteral("消息控件的状态、语言和 Message.dat 记录数不一致。"));
            }
            for (qsizetype start = 4; start < messages.size(); start += 104) {
                const QByteArray slot = messages.mid(start, 100);
                const qsizetype end = slot.indexOf(char(0));
                if (messages.at(start - 1) != 0 || (end >= 0 && slot.mid(end).count(char(0)) != 100 - end)) {
                    return packageFailure(error, QStringLiteral("消息颜色保留字节或未填满的文字槽尾部无效。"));
                }
            }
        }
        if (type == 52) { //20261128-26 add: The monitor uses one local word slot and a bounded CP936 description.
            const QByteArray description = record.mid(0x128, 256);
            const qsizetype end = description.indexOf(char(0));
            if (payloads.size() != 12 || record.at(0x104) != 0 || record.at(0x105) != 'W' || record.at(0x107) != 1 ||
                packageU32(record, 0x228) > 255 ||
                quint64(packageU32(record, 0x10c)) + QrCodeProperties::monitorAddressSpan(int(packageU32(record, 0x228))) > PlcAddressContext().localAddressCount ||
                u8(record.at(0x22c)) > 1 || u8(record.at(0x22d)) > 1 ||
                end < 0 || description.mid(end).count(char(0)) != 256 - end) {
                return packageFailure(error, QStringLiteral("二维码的本地字、文字容量、编码或说明字段无效。"));
            }
        }
        if (type == 15) { //20261128-21 add: Firmware uses the count at 0x106 when indexing type 15 frames.
            const u16 mode = qFromLittleEndian<u16>(record.constData() + 0x100);
            const u16 condition = qFromLittleEndian<u16>(record.constData() + 0x102);
            if (mode > 1 || condition > 2 || subtype != objectBytes / frameBytes ||
                subtype < 1 || subtype > 128 || (mode == 0 && subtype != 1) ||
                (mode == 1 && (subtype < 2 || (condition == 1 && subtype != 2)))) {
                return packageFailure(error, QStringLiteral("图片显示的模式、状态数和图帧长度不一致。"));
            }
        }
        if (type == 34 && (qFromLittleEndian<u16>(record.constData() + 0x100) != objectBytes / frameBytes ||
            objectBytes / frameBytes > 512 || qFromLittleEndian<u16>(record.constData() + 0x108) > 1)) {
            return packageFailure(error, QStringLiteral("动画帧数或播放门控与数据长度不符。"));
        }
        if (type == 17) { //20261129-0 add
            const QByteArray inactive = record.mid(0x14, 0x108 - 0x14);
            if (payloads.size() != 12 || count != 1 || objectBytes != frameBytes ||
                record.at(3) != 0x0e || record.at(0x10b) != 1 || inactive.count(char(0)) != inactive.size() ||
                u8(record.at(0x108)) > 1 || u8(record.at(0x109)) > 1 || u8(record.at(0x10a)) > 1 ||
                (record.at(0x108) == 0 && record.at(0x109) == 0 && record.at(0x10a) == 0) ||
                record.mid(4, 8) != record.mid(0x10e, 8) ||
                qFromLittleEndian<u16>(record.constData() + 0x10c) > 2 ||
                qFromLittleEndian<u16>(record.constData() + 0x118) > 6 ||
                qFromLittleEndian<u16>(record.constData() + 0x11a) > 8 ||
                qFromLittleEndian<u16>(record.constData() + 0x11c) > 3) {
                return packageFailure(error, QStringLiteral("时间控件的本地模式、图帧、格式或绘图矩形无效。"));
            }
        }
        if (type == 12 || type == 16) { //20261129-1 add
            const bool numeric = type == 12;
            const int monitor = numeric ? 0x178 : 0x138;
            const int input = numeric ? 0x250 : 0x1a4;
            const u8 linked = u8(record.at(numeric ? 0x10d : 0x10c)); //20261129-7 add
            const int digits = qFromLittleEndian<u16>(record.constData() + 0x12a);
            const unsigned words = numeric ? 1U : (digits + 1U) / 2U;
            const QByteArray inactive = record.mid(0x14, 0x108 - 0x14);
            if (payloads.size() != 12 || count != 1 || objectBytes / frameBytes != (numeric ? 3U : 1U) ||
                record.at(3) != 0x0e || inactive.count(char(0)) != inactive.size() ||
                u8(record.at(0x10a)) > 1 || record.at(monitor) != 0 || record.at(monitor + 1) != 'W' || //20261129-6 change
                record.at(input + 5) != 1 || quint64(packageU32(record, monitor + 8)) + words > 65536U ||
                record.mid(4, 8) != record.mid(numeric ? 0x11e : 0x11c, 8) ||
                qFromLittleEndian<u16>(record.constData() + 0x128) > 7 || digits < 1 ||
                (numeric ? (digits > NumberDisplayProperties::maximumDigits(0) || u8(record.at(0x10c)) > 1 ||
                            qFromLittleEndian<u16>(record.constData() + 0x12e) != 0) :
                           (digits > 256 || u8(record.at(0x10d)) > 1))) {
                return packageFailure(error, QStringLiteral("数值或 ASCII 控件的模式、LW 范围或图帧无效。"));
            }
            if (numeric && record.at(0x10c) == 1 && //20261129-6 change
                (qFromLittleEndian<u16>(record.constData() + 0x132) != 0 ||
                 !validPackageI16ConstantLimits(record, 0x158))) {
                return packageFailure(error, QStringLiteral("数值显示范围必须使用有效的常量 I16 上下限。"));
            }
            if (record.at(0x10a) == 1 && //20261129-7 add
                (linked > 1 || record.at(input) != 0 || record.at(input + 1) != 'W' ||
                 quint64(packageU32(record, input + 8)) + words > 65536U ||
                 (linked == 1 && packageU32(record, input + 8) != packageU32(record, monitor + 8)))) {
                return packageFailure(error, QStringLiteral("输入 LW 地址超限或与同址输入模式不一致。"));
            }
            if (numeric && record.at(0x10a) == 1) { //20261129-6 add
                if (record.at(0x10b) != 0 || record.at(0x10e) != 0 || //20261129-7 change
                    record.at(0x112) != 0 || record.at(0x11a) != 0 || record.at(0x274) != 0 ||
                    qFromLittleEndian<u16>(record.constData() + 0x11c) != 0xffff ||
                    qFromLittleEndian<u16>(record.constData() + 0x12c) != 0 ||
                    qFromLittleEndian<u16>(record.constData() + 0x134) != 0 ||
                    !validPackageI16ConstantLimits(record, 0x168)) {
                    return packageFailure(error, QStringLiteral("数值输入需要内置键盘和有效的常量 I16 上下限。"));
                }
            }
            if (!numeric && record.at(0x10a) == 1) { //20261129-5 add
                if (record.at(0x110) != 0 || record.at(0x111) != 0 || //20261129-7 change
                    record.at(0x118) != 0 || qFromLittleEndian<u16>(record.constData() + 0x11a) != 0xffff ||
                    qFromLittleEndian<u16>(record.constData() + 0x12c) != 0 || record.at(0x274) != 0) {
                    return packageFailure(error, QStringLiteral("ASCII 输入需要内置键盘及默认的本地写入模式。"));
                }
            }
        }
        for (frame=0;frame<objectBytes/frameBytes;++frame)
        {
            if (pictureIndex >= pictureCount) { return packageFailure(error,QStringLiteral("控件帧数量超过图片长度表。")); }
            slot = 2400+int(pictureIndex)*12;
            padded = packageU32(*lengths,slot+4);
            actual = packageU32(*lengths,slot+8);
            if (packageU32(*lengths,slot) != 0 || actual == 0 || padded%32 != 0 || padded != ((quint64(actual)+31)&~quint64(31)) || quint64(compressedOffset)+padded > quint64(payloads[11].size()))
            { return packageFailure(error,QStringLiteral("控件图块长度、编码或32字节补齐错误。")); }
            chunk = payloads[11].mid(compressedOffset,actual);
            if (!decodePackageFrame(chunk, frameBytes, type == 33 ? &sliderFrame : nullptr)) { //20261129-23 change
                return packageFailure(error,QStringLiteral("控件图块解压失败。"));
            }
            if (type == 33 && !validLocalSliderFrame(sliderFrame, qFromLittleEndian<u16>(record.constData() + 8),
                                                               qFromLittleEndian<u16>(record.constData() + 10))) { //20261129-23 add
                return packageFailure(error, QStringLiteral("滑动开关图块的边框或填充颜色无效。"));
            }
            observedTail = payloads[11].mid(compressedOffset + actual, padded - actual); //20261128-12 change
            nativeTail = nativeControlFrameTail(&spriteWorkspace, chunk, padded);
            allNativeTails = allNativeTails && observedTail == nativeTail;
            allZeroTails = allZeroTails && observedTail.count(char(0)) == observedTail.size();
            // One encoding must explain the entire payload, including every frame of every control.
            if (!allNativeTails && !allZeroTails) {
                return packageFailure(error, QStringLiteral("控件图块的补齐字节不符合整包编码。"));
            }
            compressedOffset += padded; ++pictureIndex;
        }
        rawOffset += objectBytes;
    }
    if (pictureIndex != pictureCount || compressedOffset != u32(payloads[11].size()) || rawOffset != qFromLittleEndian<u32>(payloads[1].constData()+0x44))
    { return packageFailure(error,QStringLiteral("图帧累计数量、压缩偏移或页面raw总量不一致。")); }
    return true;
}

/******************************************************************************
 * Function Name   : validateDualScreenTargets
 * Description     : Check each emitted navigation control against the editable source order and target page ID.
 * Input Parameters: ordinary page source, canonical project order, validated page members, error
 * Return Value    : True when every source screen button has a matching device action.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool validateDualScreenTargets(const HmiPage &page, const QStringList &order,
                                      const QVector<QByteArray> &members, QString *error) //20261129-18 add
{
    QList<const HmiObject *> buttons;
    QByteArrayView records;
    const char *record;
    const ScreenButtonProperties *screen;
    int expected = 0;
    int target;
    qsizetype offset;

    for (const HmiObject &object : page.objects) {
        if (object.type == QStringLiteral("screen")) { buttons.append(&object); }
    }
    std::stable_sort(buttons.begin(), buttons.end(), [](const HmiObject *left, const HmiObject *right) {
        return left->layer < right->layer;
    });
    if (members.size() == NativeDualPage::DynamicMembers) {
        records = members.at(NativeDualPage::Controls);
    }
    for (offset = 0; offset < records.size(); offset += NativeDualPage::ControlStride) {
        record = records.data() + offset;
        if (record[0] != 10 || qFromLittleEndian<u16>(record + 0x106) != 2) { continue; }
        if (expected >= buttons.size()) {
            return packageFailure(error, QStringLiteral("双画面设备表含源工程中没有的画面按钮。"));
        }
        screen = &buttons.at(expected++)->screenButton;
        target = screen->screenPageId.isEmpty() ? 0 : order.indexOf(screen->screenPageId);
        if (target < 0 || qFromLittleEndian<u32>(record + 0x120) != u32(target) ||
            qFromLittleEndian<u32>(record + 0x118) != u32(screen->action) ||
            qFromLittleEndian<u32>(record + 0x124) != u32(screen->newLevel) ||
            record[0x10c] != char(screen->requireLogin) || record[0x10d] != char(screen->changeLevel)) {
            return packageFailure(error, QStringLiteral("双画面设备表中的跳转索引或权限与源按钮不一致。"));
        }
    }
    if (expected != buttons.size()) {
        return packageFailure(error, QStringLiteral("双画面设备表缺少源工程中的画面按钮。"));
    }
    return true;
}

/******************************************************************************
 * Function Name   : validateDevicePayloadStructure
 * Description     : Validate every page within one complete device package.
 * Input Parameters: complete member array, error
 * Return Value    : True only for a complete single or verified dual-page topology.
 * Date            : 2026.11.29
 ******************************************************************************/
bool validateDevicePayloadStructure(const QVector<QByteArray> &payloads, QString *error) //20261129-18 change
{
    QVector<QByteArray> first;
    QVector<QByteArray> second;
    QByteArray source;
    QJsonDocument json;
    HmiProject project;
    QList<HmiPage> pages;
    QMap<QString, int> numbers;
    int index;

    if (payloads.size() >= 2 && payloads.at(1).size() == 144) {
        if (!splitNativeDualPagePayload(payloads, &first, &second, error) ||
            !validateDevicePageStructure(first, 2, error) || !validateDevicePageStructure(second, 2, error)) {
            return false;
        }
        // Both views independently validate frame bytes. The whole editable archive proves their original numbers and startup selection.
        source = qUncompress(payloads.at(NativeDualPage::Archive));
        json = QJsonDocument::fromJson(source);
        if (json.isObject() && json.object().value(QStringLiteral("format")).toString() == QStringLiteral("KinSealStudio-Prototype")) {
            if (!HmiProject::fromJson(json.object(), &project, error)) { return false; }
        } else if (!importNativeProjectSource(source, &project, error)) {
            return false;
        }
        pages = project.allPages();
        if (!isAmz070Target(project.targetModel) || pages.size() != 2 ||
            pages.at(u8(payloads.at(0).at(2))).id != project.startupPageId) {
            return packageFailure(error, QStringLiteral("双画面归档的型号、画面数或启动画面与设备表不一致。"));
        }
        numbers = project.screenAndWindowNumbers();
        for (index = 0; index < pages.size(); ++index) {
            if (pages.at(index).kind != QStringLiteral("normal") ||
                numbers.value(pages.at(index).id, -1) != u8(payloads.at(1).at(index * 72 + 4))) {
                return packageFailure(error, QStringLiteral("双画面归档的画面类型或编号与设备表不一致。"));
            }
        }
        return validateDualScreenTargets(pages.at(0), project.pageOrder, first, error) &&
               validateDualScreenTargets(pages.at(1), project.pageOrder, second, error);
    }
    if (!validateDevicePageStructure(payloads, 1, error)) { return false; }
    if (hasLocalNumericCurvePayloads(payloads)) { //20261201-1 add
        QByteArray control, curves;
        const bool xy = payloads.at(10).at(0) == 40;

        source = qUncompress(payloads.at(NativeDualPage::Archive));
        if (!nativeProjectUsesSupportedDeviceDefaults(source, error) ||
            !importNativeProjectSource(source, &project, error) ||
            !project.validateSinglePageBackend(error) ||
            !(xy ? buildNativeXyCurveControlRecords(project, &control, &curves, error) :
                   buildNativeTrendControlRecords(project, &control, &curves, error))) {
            return false;
        }
        if (control != payloads.at(10) || curves != payloads.at(6) || payloads.at(3) != QByteArray(1424, char(0)) ||
            qFromLittleEndian<u16>(payloads.at(0).constData() + 2174) != 1) {
            return packageFailure(error, QStringLiteral("曲线索引、采样地址或控制记录与归档源工程不相符。"));
        }
    }
    if (hasLocalRecipePayloads(payloads)) { //20261130-7 add
        QByteArray collect, control, recipe;
        u16 language;

        source = qUncompress(payloads.at(NativeDualPage::Archive));
        if (!nativeProjectUsesSupportedDeviceDefaults(source, error) ||
            !importNativeProjectSource(source, &project, error) ||
            !project.validateSinglePageBackend(error, true, true) ||
            !nativeProjectInitialLanguageIndex(project, &language, error, true) ||
            !buildNativeRecipeCollector(source, &collect, error) ||
            !buildNativeRecipeRecords(project, &recipe, &control, error)) {
            return false;
        }
        if (collect != payloads.at(3) || control != payloads.at(10) || recipe != payloads.at(11) ||
            payloads.at(6) != QByteArray(501, char(0)) ||
            qFromLittleEndian<u16>(payloads.at(0).constData() + 2172) != language ||
            qFromLittleEndian<u16>(payloads.at(0).constData() + 2174) != project.languages.size()) {
            return packageFailure(error, QStringLiteral("配方定义、采集或显示记录与归档源工程不相符。"));
        }
    }
    if (hasLocalMultiFunctionPayloads(payloads)) { //20261130-5 add
        QByteArray control;

        // Build the active commands again from the editable archive before accepting a download.
        source = qUncompress(payloads.at(NativeDualPage::Archive));
        if (!nativeProjectUsesSupportedDeviceDefaults(source, error) ||
            !importNativeProjectSource(source, &project, error) ||
            !project.validateSinglePageBackend(error) ||
            !buildNativeMultiFunctionRecord(project, &control, error)) {
            return false;
        }
        if (control != payloads.at(10) || payloads.at(3) != QByteArray(1424, char(0)) ||
            payloads.at(6) != QByteArray(501, char(0)) ||
            qFromLittleEndian<u16>(payloads.at(0).constData() + 2174) != 1) {
            return packageFailure(error, QStringLiteral("多功能按钮命令、系统字段或空采集段与本地源工程不相符。"));
        }
    }
    if (hasLocalMoveTrackPayloads(payloads)) { //20261130-4 add
        QByteArray control;

        source = qUncompress(payloads.at(NativeDualPage::Archive));
        if (!nativeProjectUsesSupportedDeviceDefaults(source, error) ||
            !importNativeProjectSource(source, &project, error) ||
            !project.validateSinglePageBackend(error) ||
            !buildNativeMoveTrackRecord(project, &control, error)) {
            return false;
        }
        if (control != payloads.at(10) || payloads.at(3) != QByteArray(1424, char(0)) ||
            payloads.at(6) != QByteArray(501, char(0)) ||
            qFromLittleEndian<u16>(payloads.at(0).constData() + 2174) != 1) {
            return packageFailure(error, QStringLiteral("移动轨迹控件、系统字段或空采集段与本地源工程不相符。"));
        }
    }
    if (hasLocalWheelPayloads(payloads)) { //20261130-3 add
        QByteArray control;

        source = qUncompress(payloads.at(NativeDualPage::Archive));
        if (!nativeProjectUsesSupportedDeviceDefaults(source, error) ||
            !importNativeProjectSource(source, &project, error) ||
            !project.validateSinglePageBackend(error) ||
            !buildNativeWheelRecord(project, &control, error)) {
            return false;
        }
        if (control != payloads.at(10) || payloads.at(3) != QByteArray(1424, char(0)) ||
            payloads.at(6) != QByteArray(501, char(0)) ||
            qFromLittleEndian<u16>(payloads.at(0).constData() + 2174) != 1) {
            return packageFailure(error, QStringLiteral("滚轮控件、系统字段或空采集段与本地源工程不相符。"));
        }
    }
    if (hasLocalDropdownPayloads(payloads)) { //20261130-2 add
        QByteArray control;

        source = qUncompress(payloads.at(NativeDualPage::Archive));
        if (!nativeProjectUsesSupportedDeviceDefaults(source, error) ||
            !importNativeProjectSource(source, &project, error) ||
            !project.validateSinglePageBackend(error) ||
            !buildNativeDropdownRecord(project, &control, error)) {
            return false;
        }
        if (control != payloads.at(10) || payloads.at(3) != QByteArray(1424, char(0)) ||
            payloads.at(6) != QByteArray(501, char(0)) ||
            qFromLittleEndian<u16>(payloads.at(0).constData() + 2174) != 1) {
            return packageFailure(error, QStringLiteral("下拉框控件、系统字段或空采集段与本地源工程不相符。"));
        }
    }
    if (hasLocalFlowPayloads(payloads)) { //20261130-1 add
        QByteArray control;

        source = qUncompress(payloads.at(NativeDualPage::Archive));
        if (!nativeProjectUsesSupportedDeviceDefaults(source, error) ||
            !importNativeProjectSource(source, &project, error) ||
            !project.validateSinglePageBackend(error) ||
            !buildNativeFlowRecord(project, &control, error)) {
            return false;
        }
        if (control != payloads.at(10) || payloads.at(3) != QByteArray(1424, char(0)) ||
            payloads.at(6) != QByteArray(501, char(0)) ||
            qFromLittleEndian<u16>(payloads.at(0).constData() + 2174) != 1) {
            return packageFailure(error, QStringLiteral("流动块控件、系统字段或采集及曲线段与本地源工程不相符。"));
        }
    }
    if (hasLocalDataGroupPayloads(payloads)) { //20261129-31 add
        QByteArray control;

        source = qUncompress(payloads.at(NativeDualPage::Archive));
        if (!nativeProjectUsesSupportedDeviceDefaults(source, error) ||
            !importNativeProjectSource(source, &project, error) ||
            !project.validateSinglePageBackend(error) ||
            !buildNativeDataGroupRecord(project, &control, error)) {
            return false;
        }
        if (control != payloads.at(10) || payloads.at(3) != QByteArray(1424, char(0)) ||
            payloads.at(6) != QByteArray(501, char(0)) ||
            qFromLittleEndian<u16>(payloads.at(0).constData() + 2174) != 1) {
            return packageFailure(error, QStringLiteral("数据群组控件、系统字段或采集及曲线段与本地源工程不相符。"));
        }
    }
    if (hasLocalHistoryTrendPayloads(payloads)) { //20261130-6 add
        QByteArray collect, control, curves;

        source = qUncompress(payloads.at(NativeDualPage::Archive));
        if (!nativeProjectUsesSupportedDeviceDefaults(source, error) ||
            !importNativeProjectSource(source, &project, error) ||
            !project.validateSinglePageBackend(error, true, true) ||
            !buildNativeHistoryTrendRecords(project, &collect, &control, &curves, error)) {
            return false;
        }
        // Compare the source-bound collector, chart and index before allowing the USB transfer.
        if (collect != payloads.at(3) || curves != payloads.at(6) || control != payloads.at(10) ||
            qFromLittleEndian<u16>(payloads.at(0).constData() + 2174) != 1 ||
            payloads.at(2).size() != 47840 || payloads.at(2).at(0) != 0 || payloads.at(2).at(38960) != 0) {
            return packageFailure(error, QStringLiteral("历史趋势、采集段或曲线索引与本地源工程不相符。"));
        }
    }
    if (hasLocalHistoryDataPayloads(payloads)) { //20261129-30 add
        QByteArray collect, control;

        source = qUncompress(payloads.at(NativeDualPage::Archive));
        if (!nativeProjectUsesSupportedDeviceDefaults(source, error) ||
            !importNativeProjectSource(source, &project, error) ||
            !project.validateSinglePageBackend(error, true, true) ||
            !buildNativeHistoryDataRecords(project, &collect, &control, error)) {
            return false;
        }
        if (collect != payloads.at(3) || control != payloads.at(10) ||
            qFromLittleEndian<u16>(payloads.at(0).constData() + 2174) != 1 ||
            payloads.at(2).size() != 47840 || payloads.at(2).at(0) != 0 || payloads.at(2).at(38960) != 0) {
            return packageFailure(error, QStringLiteral("历史数据表、采集段或报警配置与本地源工程不相符。"));
        }
    }
    if (hasLocalAlarmPayloads(payloads)) { //20261129-22 add
        QByteArray parameters;
        QByteArray messages;
        QByteArrayView record;
        QRect geometry;
        QRect expected;
        int alarmType;
        int alarmCount = 0;

        source = qUncompress(payloads.at(NativeDualPage::Archive));
        if (!nativeProjectUsesSupportedDeviceDefaults(source, error) ||
            !importNativeProjectSource(source, &project, error) ||
            !buildNativeLocalAlarmTables(project, source, &parameters, &messages, error)) {
            return false;
        }
        if (parameters != payloads.at(2) || messages != payloads.at(12) ||
            qFromLittleEndian<u16>(payloads.at(0).constData() + 2174) != 1) {
            return packageFailure(error, QStringLiteral("设备报警参数或语言表与完整原厂工程不一致。"));
        }
        if (project.objects.size() < 1 || project.objects.size() > 3 ||
            payloads.at(10).size() != project.objects.size() * 640) {
            return packageFailure(error, QStringLiteral("报警页控制记录数量与原厂工程不一致。"));
        }
        std::stable_sort(project.objects.begin(), project.objects.end(), [](const HmiObject &a, const HmiObject &b) {
            return a.layer < b.layer;
        });
        std::reverse(project.objects.begin(), project.objects.end());
        for (index = 0; index < project.objects.size(); ++index) { //20261129-24 add
            const HmiObject &object = project.objects.at(index);
            record = QByteArrayView(payloads.at(10)).sliced(index * 640, 640);
            geometry = QRect(qFromLittleEndian<u16>(record.data() + 4), qFromLittleEndian<u16>(record.data() + 6),
                             qFromLittleEndian<u16>(record.data() + 8), qFromLittleEndian<u16>(record.data() + 10));
            alarmType = object.type == QStringLiteral("alarmdisplay") ? 18 :
                        object.type == QStringLiteral("historyalarm") ? 20 :
                        object.type == QStringLiteral("alarmbar") ? 19 : 0;
            expected = alarmType == 18 || alarmType == 20 ? object.geometry.adjusted(-2, -2, 2, 2) : object.geometry;
            if (!object.subpixelOffset.isNull() || expected != geometry) {
                return packageFailure(error, QStringLiteral("报警页控件坐标与原厂工程不一致。"));
            }
            if (alarmType != 0 && record.at(0) == alarmType) { //20261129-25 change
                ++alarmCount;
                continue;
            }
            if (object.type != QStringLiteral("switch") || !object.hasBitButtonProperties ||
                object.hasLampProperties || object.hasWordButtonProperties || object.hasFunctionButtonProperties ||
                record.at(0) != 10 || record.at(1) != 0 || qFromLittleEndian<u16>(record.data() + 0x106) != 0 ||
                qFromLittleEndian<u32>(record.data() + 0x10) != u32(geometry.width() * geometry.height() * 2) ||
                object.bitButton.operation < 0 || object.bitButton.operation > 1 ||
                qFromLittleEndian<u32>(record.data() + 0x114) != u32(object.bitButton.operation) ||
                record.at(0x118) != 0 || record.at(0x119) != 'B' || qFromLittleEndian<u32>(record.data() + 0x120) >= 4096 ||
                QStringLiteral("LB") + QString::number(qFromLittleEndian<u32>(record.data() + 0x120)) != object.address) {
                return packageFailure(error, QStringLiteral("报警页按钮的本地地址或操作与原厂工程不一致。"));
            }
        }
        if (alarmCount != 1) {
            return packageFailure(error, QStringLiteral("报警页必须包含一个报警控件记录。"));
        }
    }
    return true;
}

/******************************************************************************
 * Function Name   : verifyDevicePackage
 * Description     : Re-read the exact allowed segment set, hashes, target, structure and offline completion marker.
 * Input Parameters: directory, manifest, error
 * Return Value    : True with verified manifest; caller manifest survives failure.
 * Date            : 2026.11.13
 ******************************************************************************/
bool verifyDevicePackage(const QString &directory, QJsonObject *manifest, QString *error) //20261113-11 add
{
    QDir dir(directory);
    QFile file(dir.filePath(QStringLiteral("compiler-manifest.json")));
    QJsonObject candidate;
    QJsonDocument snapshot; //20261122-3 add
    QList<NativeSourceFieldSpan> nativeFields; //20261127-12 add
    QByteArray nativeSource;
    QString nativeTarget;
    QByteArray inputDigest;
    QJsonObject entries;
    QJsonObject entry;
    QVector<HmiDownloadStep> steps;
    HmiDownloadStep step;
    QJsonArray transfer;
    QJsonArray archivedTransfer; //20261129-29 add
    QJsonObject archivedDriver;
    QByteArray driverLength(4, char(0));
    QVector<QByteArray> payloads;
    QByteArray bytes;
    QStringList expected;
    QStringList actual;
    QString name;
    QString snapshotKind;
    int count;
    int index;
    bool staticMacros; //20261123-22 add
    bool localAlarm; //20261129-22 add
    bool localRecipe; //20261130-7 add

    if (!file.open(QIODevice::ReadOnly)) { return packageFailure(error,QStringLiteral("缺少设备包完成清单。")); }
    candidate = QJsonDocument::fromJson(file.readAll()).object(); entries = candidate.value(QStringLiteral("files")).toObject(); count = entries.size();
    if (candidate.value(QStringLiteral("packageFormat")).toString() != QStringLiteral("kinseal-device-package-v1") ||
        !candidate.value(QStringLiteral("complete")).isBool() || !candidate.value(QStringLiteral("complete")).toBool() ||
        deviceTargetIdentityByte(candidate.value(QStringLiteral("targetModel")).toString()) < 0 || //20261122-3 change
        !candidate.value(QStringLiteral("deviceAcknowledged")).isBool() || candidate.value(QStringLiteral("deviceAcknowledged")).toBool() ||
        !candidate.value(QStringLiteral("usbAccessed")).isBool() || candidate.value(QStringLiteral("usbAccessed")).toBool() ||
        (count != 10 && count != 12 && count != 13 && count != 14))
    { return packageFailure(error,QStringLiteral("设备包标识、目标、离线状态或段数量错误。")); }
    staticMacros = count == 12 && entries.contains(QStringLiteral("MarcoVar.dat")) && entries.contains(QStringLiteral("MarcoRun.dat"));
    localAlarm = count == 13 && entries.contains(QStringLiteral("AlarmMuti.dat")); //20261129-22 add
    localRecipe = count == 12 && entries.contains(QStringLiteral("Recipe.dat")); //20261130-7 add
    expected.append(QStringLiteral("compiler-manifest.json"));
    for (index=0;index<count;++index)
    {
        name = packageSegmentName(count, staticMacros, localAlarm, localRecipe, index); //20261130-7 change
        expected.append(name); entry = entries.value(name).toObject();
        file.close(); file.setFileName(dir.filePath(name));
        if (QFileInfo(file).isSymLink() || !file.open(QIODevice::ReadOnly)) { return packageFailure(error,QStringLiteral("设备包文件缺失或为重定向链接：%1").arg(name)); }
        bytes = file.readAll();
        if (!entry.value(QStringLiteral("length")).isDouble() || entry.value(QStringLiteral("length")).toDouble() != double(bytes.size()) || entry.value(QStringLiteral("sha256")).toString() != packageSha(bytes))
        { return packageFailure(error,QStringLiteral("设备包文件长度或SHA256错误：%1").arg(name)); }
        payloads.append(bytes);
    }
    actual = dir.entryList(QDir::AllEntries|QDir::NoDotAndDotDot|QDir::Hidden|QDir::System); expected.sort(); actual.sort();
    if (actual != expected) { return packageFailure(error,QStringLiteral("设备包包含额外旧文件或未知目录。")); }
    if (staticMacros != hasStaticMacroPayloads(payloads) || localAlarm != hasLocalAlarmPayloads(payloads) ||
        localRecipe != hasLocalRecipePayloads(payloads) || //20261130-7 change
        (candidate.value(QStringLiteral("offlineOnly")).toBool() != (staticMacros || hasOfflineDisplayPayloads(payloads)))) //20261123-22 add
    { return packageFailure(error, QStringLiteral("设备包静态调度布局、文件名或离线属性不一致。")); }
    if (!validateDevicePayloadStructure(payloads,error)) { return false; }
    if (!packageSnapshotKind(payloads[7],&snapshotKind,error) || candidate.value(QStringLiteral("sourceSnapshot")).toString() != snapshotKind)
    { return packageFailure(error,QStringLiteral("清单源快照身份与实际内容不一致。")); }
    inputDigest = candidate.value(QStringLiteral("inputProjectSha256")).toString().toLatin1();
    if (inputDigest.size() != 64 || QByteArray::fromHex(inputDigest).toHex() != inputDigest) //20261127-12 add
    {
        return packageFailure(error, QStringLiteral("输入工程 SHA256 必须为完整的小写十六进制摘要。"));
    }
    if (snapshotKind == QStringLiteral("native-sm"))
    {
        nativeSource = qUncompress(payloads[7]);
        if (!inspectNativeProjectSourceFields(nativeSource, &nativeFields, error)) {
            return false;
        }
        // V122 keeps the original template model in its envelope after a target change.
        // The system identity string selects the active hardware for USB and compilation.
        for (const NativeSourceFieldSpan &field : nativeFields) {
            if (field.path == QStringLiteral("system.identity.1")) {
                QDataStream identity(nativeSource.mid(field.start, field.end - field.start));
                identity >> nativeTarget;
                if (identity.status() != QDataStream::Ok || !identity.atEnd()) {
                    return packageFailure(error, QStringLiteral("工程实际目标型号字段不可读。"));
                }
                break;
            }
        }
        if (deviceTargetIdentityByte(nativeTarget) !=
            deviceTargetIdentityByte(candidate.value(QStringLiteral("targetModel")).toString())) {
            return packageFailure(error, QStringLiteral("原生源快照与清单目标型号不一致。"));
        }
    }
    if (snapshotKind == QStringLiteral("lite-project-json")) //20261122-3 change
    {
        snapshot = QJsonDocument::fromJson(qUncompress(payloads[7]));
        if (snapshot.object().value(QStringLiteral("targetModel")) != candidate.value(QStringLiteral("targetModel")) ||
            candidate.value(QStringLiteral("inputProjectSha256")).toString() != packageSha(snapshot.toJson(QJsonDocument::Compact)))
        {
            return packageFailure(error,QStringLiteral("源快照与清单目标型号或输入工程SHA256不一致。"));
        }
    }
    if (!staticMacros && !hasOfflineDisplayPayloads(payloads) && !buildDeviceTransferPlan(payloads,&steps,error)) { return false; } //20261123-22 change
    Q_FOREACH (step,steps) { transfer.append(QJsonObject{{QStringLiteral("command"),int(step.command)},{QStringLiteral("name"),step.name},
        {QStringLiteral("optionsHex"),QString::fromLatin1(step.options.toHex())},{QStringLiteral("wireBytes"),int(step.bytes.size())},{QStringLiteral("wireSha256"),packageSha(step.bytes)}}); }
    if (!candidate.value(QStringLiteral("transferPlan")).isArray()) {
        return packageFailure(error, QStringLiteral("清单传输计划无效。"));
    }
    archivedTransfer = candidate.value(QStringLiteral("transferPlan")).toArray();
    if (archivedTransfer != transfer) { //20261129-29 change
        // Recognize the exact previous local-alarm manifest once, then expose only the safe current plan.
        if (!localAlarm) {
            return packageFailure(error, QStringLiteral("清单传输计划与实际设备段不一致。"));
        }
        qToLittleEndian<u32>(u32(payloads.at(9).size()), driverLength.data());
        archivedDriver = transfer.last().toObject();
        archivedDriver.insert(QStringLiteral("optionsHex"), QString::fromLatin1(driverLength.toHex()));
        archivedDriver.insert(QStringLiteral("wireBytes"), int(payloads.at(9).size()));
        archivedDriver.insert(QStringLiteral("wireSha256"), packageSha(payloads.at(9)));
        if (archivedTransfer.isEmpty() || archivedTransfer.last().toObject() != archivedDriver) {
            return packageFailure(error, QStringLiteral("清单传输计划与实际设备段不一致。"));
        }
        archivedTransfer.replace(archivedTransfer.size() - 1, transfer.last());
        if (archivedTransfer != transfer) {
            return packageFailure(error, QStringLiteral("清单传输计划与实际设备段不一致。"));
        }
        candidate.insert(QStringLiteral("transferPlan"), transfer);
    }
    if (manifest != nullptr) { *manifest = candidate; }
    return true;
}

/******************************************************************************
 * Function Name   : writePackageFile
 * Description     : Commit one staging file; a directory is published only after all re-read checks pass.
 * Input Parameters: path, bytes, error
 * Return Value    : True after complete write and file commit.
 * Date            : 2026.11.13
 ******************************************************************************/
static bool writePackageFile(const QString &path, const QByteArray &bytes, QString *error) //20261113-11 add
{
    QSaveFile file(path);

    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit())
    { return packageFailure(error,QStringLiteral("暂存文件写入失败：%1；%2").arg(path,file.errorString())); }
    return true;
}

/******************************************************************************
 * Function Name   : publishDevicePackage
 * Description     : Stage on the destination volume, verify all bytes, then rename to a new unoccupied package path.
 * Input Parameters: project, payloads, directory, error, writer
 * Return Value    : True for a newly published package; an existing destination is never changed.
 * Date            : 2026.11.13
 ******************************************************************************/
bool publishDevicePackage(const HmiProject &project, const QVector<QByteArray> &payloads, const QString &directory,
                          QString *error, const DevicePackageWriter &writer) //20261113-11 add
{
    const bool staticMacros = hasStaticMacroPayloads(payloads); //20261123-22 add
    const bool localAlarm = hasLocalAlarmPayloads(payloads); //20261129-22 add
    const bool localRecipe = hasLocalRecipePayloads(payloads); //20261130-7 add
    QFileInfo target(directory);
    QDir parent(target.absolutePath());
    QJsonObject metadata;
    QJsonObject entries;
    QJsonObject entry;
    QJsonDocument snapshot;
    QVector<HmiDownloadStep> steps;
    QJsonArray transfer;
    HmiDownloadStep step;
    QFile program(QCoreApplication::applicationFilePath());
    DevicePackageWriter write = writer ? writer : writePackageFile;
    std::unique_ptr<QTemporaryDir> staging;
    QString name;
    int index;

    if (directory.trimmed().isEmpty() || target.exists() || target.isSymLink() || target.fileName().isEmpty())
    { return packageFailure(error,QStringLiteral("请使用尚不存在的新包目录；现有目录和有效包保持不变。")); }
    if (!validateDevicePayloadStructure(payloads,error) || (!staticMacros && !hasOfflineDisplayPayloads(payloads) && !buildDeviceTransferPlan(payloads,&steps,error))) { return false; } //20261123-22 change
    if (!parent.exists() && !QDir().mkpath(parent.absolutePath())) { return packageFailure(error,QStringLiteral("无法建立输出父目录。")); }
    staging = std::make_unique<QTemporaryDir>(parent.filePath(QStringLiteral(".kinseal-compile-XXXXXX")));
    if (!staging->isValid()) { return packageFailure(error,QStringLiteral("无法在输出所在卷建立暂存目录。")); }
    for (index=0;index<payloads.size();++index)
    {
        name = packageSegmentName(int(payloads.size()), staticMacros, localAlarm, localRecipe, index); //20261130-7 change
        if (!write(QDir(staging->path()).filePath(name),payloads[index],error)) { return false; }
        entry = {{QStringLiteral("length"),int(payloads[index].size())},{QStringLiteral("sha256"),packageSha(payloads[index])}};
        entries.insert(name,entry);
    }
    Q_FOREACH (step,steps) { transfer.append(QJsonObject{{QStringLiteral("command"),int(step.command)},{QStringLiteral("name"),step.name},
        {QStringLiteral("optionsHex"),QString::fromLatin1(step.options.toHex())},{QStringLiteral("wireBytes"),int(step.bytes.size())},{QStringLiteral("wireSha256"),packageSha(step.bytes)}}); }
    snapshot = QJsonDocument::fromJson(qUncompress(payloads[7]));
    metadata = {{QStringLiteral("packageFormat"),QStringLiteral("kinseal-device-package-v1")},{QStringLiteral("complete"),true},
        {QStringLiteral("files"),entries},{QStringLiteral("targetModel"),project.targetModel},{QStringLiteral("deviceAcknowledged"),false},
        {QStringLiteral("usbAccessed"),false},{QStringLiteral("firmwareVersionConfirmed"),false},
        {QStringLiteral("inputProjectSha256"),packageSha(QJsonDocument(project.toJson()).toJson(QJsonDocument::Compact))},
        {QStringLiteral("sourceSnapshot"),snapshot.isObject() && snapshot.object().value(QStringLiteral("format")).toString() == QStringLiteral("KinSealStudio-Prototype") ? QStringLiteral("lite-project-json") : QStringLiteral("native-sm")},
        {QStringLiteral("transferPlan"),transfer}};
    if (staticMacros || hasOfflineDisplayPayloads(payloads)) { metadata.insert(QStringLiteral("offlineOnly"), true); } //20261123-22 add
    if (program.open(QIODevice::ReadOnly)) { metadata.insert(QStringLiteral("compilerExecutableSha256"),packageSha(program.readAll())); }
    if (!write(QDir(staging->path()).filePath(QStringLiteral("compiler-manifest.json")),QJsonDocument(metadata).toJson(QJsonDocument::Indented),error) || !verifyDevicePackage(staging->path(),nullptr,error)) { return false; }
    if (QFileInfo::exists(target.absoluteFilePath()) || !parent.rename(QFileInfo(staging->path()).fileName(),target.fileName()))
    { return packageFailure(error,QStringLiteral("包发布失败或目标被占用；已有目录保持不变，暂存输出将回收。")); }
    staging->setAutoRemove(false);
    return true;
}

#include "native_media_archive.cpp.inc" //20261127-12 add
