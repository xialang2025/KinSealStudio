#include "device_transfer_plan.h"

using u32 = unsigned int;

/******************************************************************************
 * Function Name   : hasStaticMacroPayloads
 * Description     : Recognize the twelve-file layout that includes macro images without control segments.
 * Input Parameters: payloads
 * Return Value    : True for the static macro layout before structural validation.
 * Date            : 2026.11.23
 ******************************************************************************/
bool hasStaticMacroPayloads(const QVector<QByteArray> &payloads) //20261123-22 add
{
    return payloads.size() == 12 && payloads.at(0).size() == 4998 &&
        payloads.at(1).size() == 72 && payloads.at(1).at(2) == 0 &&
        (payloads.at(0).at(0x528) != 0 || payloads.at(0).at(0x82c) != 0);
}

/******************************************************************************
 * Function Name   : hasLocalAlarmPayloads
 * Description     : Distinguish the verified alarm-table extension from the message-table layout.
 * Input Parameters: payloads
 * Return Value    : True for one alarm control, optional local bit records, and the alarm language segment.
 * Date            : 2026.11.29
 ******************************************************************************/
bool hasLocalAlarmPayloads(const QVector<QByteArray> &payloads) //20261129-25 change
{
    int alarmCount = 0;
    qsizetype position;
    u8 type;

    if (payloads.size() != 13) {
        return false;
    }
    const QByteArray &records = payloads.at(10);
    if (records.isEmpty() || records.size() > 1920 || records.size() % 640 != 0) {
        return false;
    }
    for (position = 0; position < records.size(); position += 640) {
        type = u8(records.at(position));
        if (type == 18 || type == 19 || type == 20) {
            ++alarmCount;
        } else if (type != 10) {
            return false;
        }
    }
    return alarmCount == 1;
}

/******************************************************************************
 * Function Name   : hasLocalHistoryDataPayloads
 * Description     : Recognize the supported single local collector table package.
 * Input Parameters: payloads
 * Return Value    : True for the twelve-part layout with one type-32 record.
 * Date            : 2026.11.29
 ******************************************************************************/
bool hasLocalHistoryDataPayloads(const QVector<QByteArray> &payloads) //20261129-30 add
{
    return payloads.size() == 12 && payloads.at(10).size() == 640 && payloads.at(10).at(0) == 32;
}

/******************************************************************************
 * Function Name   : hasLocalDataGroupPayloads
 * Description     : Recognize the single local data group package before structural validation.
 * Input Parameters: payloads
 * Return Value    : True for the twelve-member layout with one type-14 record.
 * Date            : 2026.11.29
 ******************************************************************************/
bool hasLocalDataGroupPayloads(const QVector<QByteArray> &payloads) //20261129-31 add
{
    return payloads.size() == 12 && payloads.at(10).size() == 640 && payloads.at(10).at(0) == 14;
}

/******************************************************************************
 * Function Name   : hasLocalFlowPayloads
 * Description     : Identify the verified twelve-member local flow package.
 * Input Parameters: payloads
 * Return Value    : True for a single type-21 control record.
 * Date            : 2026.11.30
 ******************************************************************************/
bool hasLocalFlowPayloads(const QVector<QByteArray> &payloads) //20261130-1 add
{
    return payloads.size() == 12 && payloads.at(10).size() == 640 && payloads.at(10).at(0) == 21;
}

/******************************************************************************
 * Function Name   : hasLocalDropdownPayloads
 * Description     : Identify the verified twelve-member local dropdown package.
 * Input Parameters: payloads
 * Return Value    : True for a single type-39 control record.
 * Date            : 2026.11.30
 ******************************************************************************/
bool hasLocalDropdownPayloads(const QVector<QByteArray> &payloads) //20261130-2 add
{
    return payloads.size() == 12 && payloads.at(10).size() == 640 && payloads.at(10).at(0) == 39;
}

/******************************************************************************
 * Function Name   : hasLocalWheelPayloads
 * Description     : Identify the verified twelve-member numeric wheel package.
 * Input Parameters: payloads
 * Return Value    : True for a single type-51 record.
 * Date            : 2026.11.30
 ******************************************************************************/
bool hasLocalWheelPayloads(const QVector<QByteArray> &payloads) //20261130-3 add
{
    return payloads.size() == 12 && payloads.at(10).size() == 640 && payloads.at(10).at(0) == 51;
}

/******************************************************************************
 * Function Name   : hasLocalMoveTrackPayloads
 * Description     : Identify the verified single local mover package.
 * Input Parameters: payloads
 * Return Value    : True for the twelve-member layout with a type-50 record.
 * Date            : 2026.11.30
 ******************************************************************************/
bool hasLocalMoveTrackPayloads(const QVector<QByteArray> &payloads) //20261130-4 add
{
    return payloads.size() == 12 && payloads.at(10).size() == 640 && payloads.at(10).at(0) == 50;
}

/******************************************************************************
 * Function Name   : hasLocalMultiFunctionPayloads
 * Description     : Recognize the short local package containing one multifunction button.
 * Input Parameters: payloads
 * Return Value    : True for the twelve-member layout with a type-38 record.
 * Date            : 2026.11.30
 ******************************************************************************/
bool hasLocalMultiFunctionPayloads(const QVector<QByteArray> &payloads) //20261130-5 add
{
    return payloads.size() == 12 && payloads.at(10).size() == 640 && payloads.at(10).at(0) == 38;
}

/******************************************************************************
 * Function Name   : hasLocalHistoryTrendPayloads
 * Description     : Recognize a single local history-trend record for the short USB layout.
 * Input Parameters: payloads
 * Return Value    : True for the twelve-member layout with one type-47 record.
 * Date            : 2026.11.30
 ******************************************************************************/
bool hasLocalHistoryTrendPayloads(const QVector<QByteArray> &payloads) //20261130-6 add
{
    return payloads.size() == 12 && payloads.at(10).size() == 640 && payloads.at(10).at(0) == 47;
}

/******************************************************************************
 * Function Name   : hasLocalRecipePayloads
 * Description     : Identify the verified recipe project that carries data instead of a control sprite.
 * Input Parameters: payloads
 * Return Value    : True for one recipe control and its 212104-byte configuration member.
 * Date            : 2026.11.30
 ******************************************************************************/
bool hasLocalRecipePayloads(const QVector<QByteArray> &payloads) //20261130-7 add
{
    return payloads.size() == 12 && payloads.at(10).size() == 640 && payloads.at(10).at(0) == 30 &&
        payloads.at(11).size() == 212104;
}

/******************************************************************************
 * Function Name   : hasLocalNumericCurvePayloads
 * Description     : Identify the single trend or XY curve using the original short USB layout.
 * Input Parameters: payloads
 * Return Value    : True for twelve members with one type-113 or type-40 record.
 * Date            : 2026.12.01
 ******************************************************************************/
bool hasLocalNumericCurvePayloads(const QVector<QByteArray> &payloads) //20261201-1 add
{
    return payloads.size() == 12 && payloads.at(10).size() == 640 &&
        (payloads.at(10).at(0) == 113 || payloads.at(10).at(0) == 40);
}

/******************************************************************************
 * Function Name   : hasOfflineDisplayPayloads
 * Description     : Detect disk-only display layouts before constructing any USB commands.
 * Input Parameters: generated or reloaded package segments
 * Return Value    : True for the message-table layout or a control table containing a QR display.
 * Date            : 2026.11.28
 ******************************************************************************/
bool hasOfflineDisplayPayloads(const QVector<QByteArray> &payloads) //20261128-27 add
{
    if (payloads.size() == 13) { return !hasLocalAlarmPayloads(payloads); } //20261129-22 change
    if (payloads.size() != 12 && payloads.size() != 14) { return false; }
    if (hasStaticMacroPayloads(payloads)) { return false; }
    const QByteArray &records = payloads.at(10);
    for (qsizetype pos = 0; pos < records.size(); pos += 640) {
        if (u8(records.at(pos)) == 35 || u8(records.at(pos)) == 52) { return true; }
    }
    return false;
}

/******************************************************************************
 * Function Name   : buildDeviceTransferPlan
 * Description     : Frame the source snapshot and insert only observed control segments.
 * Input Parameters: payloads, steps, error
 * Return Value    : True for ten static blocks or twelve dynamic blocks.
 * Date            : 2026.11.09
 ******************************************************************************/
bool buildDeviceTransferPlan(const QVector<QByteArray> &payloads,
                             QVector<HmiDownloadStep> *steps,
                             QString *error, bool writeRecipeData) //20261201-2 change
{
    struct StepSpec
    {
        u8 command;
        int payloadIndex;
        const char *name;
    };
    static const StepSpec specs[] = {
        {0x0a, 0, "SysPara.dat"}, {0x0b, 10, "ControlPara.dat"},
        {0x0c, 1, "SheetPara.dat"}, {0x36, 12, "MarcoVar.dat"},
        {0x1d, 13, "MarcoRun.dat"}, {0x0e, 2, "AlarmPara.dat"},
        {0x16, -1, "0x16"}, {0x15, 3, "Collect.dat"},
        {0x19, -1, "0x19"}, {0x12, 4, "AddrPara.dat"},
        {0x14, 5, "PicLenPara.dat"}, {0x0d, 6, "Curve.dat"},
        {0x1e, 7, "upLoad.knr"}, {0x10, 11, "ControlPixel.dat"},
        {0x0f, 8, "SheetPixel.dat"}, {0x11, 9, "Modbus_RTU_com1.bin"}
    };
    QVector<HmiDownloadStep> prepared;
    HmiDownloadStep step;
    u32 length;
    int index;
    int byteIndex;
    const bool localAlarm = hasLocalAlarmPayloads(payloads); //20261129-22 add
    const bool localRecipe = hasLocalRecipePayloads(payloads); //20261130-7 add
    const bool shortLocalPlan = hasLocalHistoryDataPayloads(payloads) || hasLocalDataGroupPayloads(payloads) ||
        hasLocalFlowPayloads(payloads) || hasLocalDropdownPayloads(payloads) ||
        hasLocalWheelPayloads(payloads) || hasLocalMoveTrackPayloads(payloads) ||
        hasLocalMultiFunctionPayloads(payloads) || hasLocalHistoryTrendPayloads(payloads) ||
        localRecipe || hasLocalNumericCurvePayloads(payloads); //20261201-1 change
    const bool emptyCom1 = localAlarm || shortLocalPlan;

    if (writeRecipeData && !localRecipe) { //20261201-2 add
        if (error != nullptr) {
            *error = QStringLiteral("更新配方数据需要一份已验证的原厂配方工程。");
        }
        return false;
    }
    if (hasOfflineDisplayPayloads(payloads)) { //20261128-27 add
        if (error) { *error = QStringLiteral("该显示控件包已支持离线编译，直连下载仍待现场验证。"); }
        return false;
    }
    if (steps == nullptr || (!localAlarm && payloads.size() != 10 && payloads.size() != 12 && payloads.size() != 14)) //20261129-22 change
    {
        if (error != nullptr)
        {
            *error = QStringLiteral("下载数据段数量不完整，未生成传输计划。");
        }
        return false;
    }
    if (hasStaticMacroPayloads(payloads)) //20261123-22 add: Never interpret macro files as unverified control transfer segments.
    {
        if (error != nullptr)
        {
            *error = QStringLiteral("静态调度宏包已编译，可离线导出。该段组合的直连下载尚未验证。");
        }
        return false;
    }
    //20261109-0 add: Reject a missing segment before opening a device or sending erase commands.
    for (index = 0; index < payloads.size(); ++index)
    {
        if (payloads.at(index).isEmpty() || payloads.at(index).size() > 0x7fffffff)
        {
            if (error != nullptr)
            {
                *error = QStringLiteral("下载数据段为空或超出传输长度范围。");
            }
            return false;
        }
    }
    if (emptyCom1 && (payloads.at(4) != QByteArray(200, char(0)) || payloads.at(8).size() < 3002 ||
                      payloads.at(8).at(3000) != 0 || payloads.at(8).at(3001) != 0)) { //20261129-29 add
        if (error != nullptr) {
            *error = QStringLiteral("本地报警或采集包需要空地址扫描表和已核实的默认画面数据，未生成USB传输计划。");
        }
        return false;
    }
    for (index = 0; index < int(sizeof(specs) / sizeof(specs[0])); ++index)
    {
        if (localAlarm && (specs[index].command == 0x36 || specs[index].command == 0x1d)) { continue; } //20261129-22 add
        if (shortLocalPlan && specs[index].command == 0x19 && !writeRecipeData) { continue; } //20261201-2 change
        if (localRecipe && specs[index].command == 0x10) { continue; } //20261130-7 add: Native preserve mode sends no recipe data or sprite.
        if (specs[index].payloadIndex >= payloads.size())
        {
            continue;
        }
        step = HmiDownloadStep();
        step.command = specs[index].command;
        step.name = QString::fromLatin1(specs[index].name);
        if (specs[index].payloadIndex >= 0)
        {
            step.bytes = payloads.at(specs[index].payloadIndex);
        }
        if (localAlarm && step.command == 0x16) { //20261129-22 add
            // The original sends the complete message slots after the standard segment acknowledgement.
            step.name = QStringLiteral("AlarmMuti.dat");
            step.bytes = payloads.at(12);
        }
        if (writeRecipeData && step.command == 0x19) { //20261201-2 add
            // This opt-in transfers the verified matrix without changing the standard start flags.
            step.name = QStringLiteral("Recipe.dat");
            step.bytes = payloads.at(11);
        }
        if (step.command == 0x1e)
        {
            length = u32(step.bytes.size());
            step.bytes.prepend(QByteArray(4, char(0)));
            for (byteIndex = 0; byteIndex < 4; ++byteIndex)
            {
                step.bytes[byteIndex] = char((length >> ((3 - byteIndex) * 8)) & 0xff);
            }
        }
        if (step.command == 0x11)
        {
            if (emptyCom1) { //20261129-30 change
                // With no PLC consumer, match the observed zero-length native driver slot.
                // Leave the verified sheet readback in the receive workspace through commit.
                step.bytes.clear();
            }
            length = u32(step.bytes.size());
            for (byteIndex = 0; byteIndex < 4; ++byteIndex)
            {
                step.options.append(char((length >> (byteIndex * 8)) & 0xff));
            }
        }
        prepared.append(step);
    }
    *steps = prepared;
    return true;
}
