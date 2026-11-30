#ifndef DEVICE_TRANSFER_PLAN_H
#define DEVICE_TRANSFER_PLAN_H

#include <QByteArray>
#include <QString>
#include <QVector>

using u8 = unsigned char;

//20261109-0 add: A prepared data step contains no USB handle or device side effect.
struct HmiDownloadStep
{
    u8 command;
    QString name;
    QByteArray options;
    QByteArray bytes;
};

bool hasOfflineDisplayPayloads(const QVector<QByteArray> &payloads); //20261128-27 add
bool hasStaticMacroPayloads(const QVector<QByteArray> &payloads); //20261123-22 add
bool hasLocalAlarmPayloads(const QVector<QByteArray> &payloads); //20261129-22 add
bool hasLocalHistoryDataPayloads(const QVector<QByteArray> &payloads); //20261129-30 add
bool hasLocalDataGroupPayloads(const QVector<QByteArray> &payloads); //20261129-31 add
bool hasLocalFlowPayloads(const QVector<QByteArray> &payloads); //20261130-1 add
bool hasLocalDropdownPayloads(const QVector<QByteArray> &payloads); //20261130-2 add
bool hasLocalWheelPayloads(const QVector<QByteArray> &payloads); //20261130-3 add
bool hasLocalMoveTrackPayloads(const QVector<QByteArray> &payloads); //20261130-4 add
bool hasLocalMultiFunctionPayloads(const QVector<QByteArray> &payloads); //20261130-5 add
bool hasLocalHistoryTrendPayloads(const QVector<QByteArray> &payloads); //20261130-6 add
bool hasLocalRecipePayloads(const QVector<QByteArray> &payloads); //20261130-7 add
bool hasLocalNumericCurvePayloads(const QVector<QByteArray> &payloads); //20261201-1 add

/******************************************************************************
 * Function Name   : buildDeviceTransferPlan
 * Description     : Prepare the observed static or bit-button transfer order offline.
 * Input Parameters: payloads, steps, error
 * Return Value    : True when all commands and wire payloads were prepared.
 * Date            : 2026.11.09
 ******************************************************************************/
bool buildDeviceTransferPlan(const QVector<QByteArray> &payloads,
                             QVector<HmiDownloadStep> *steps,
                             QString *error, bool writeRecipeData = false); //20261201-2 change

#endif
