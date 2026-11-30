#include "native_wheel_records.cpp.inc" //20261130-3 add

/******************************************************************************
 * Function Name   : buildNativeWheelParts
 * Description     : Generate the default wheel background and its single indexed control.
 * Input Parameters: project, output member map, diagnostic
 * Return Value    : True for the complete validated native wheel.
 * Date            : 2026.11.30
 ******************************************************************************/
static bool buildNativeWheelParts(const HmiProject &project, QMap<QString, QByteArray> &parts,
                                  QString *error) //20261130-3 add
{
    QByteArray record, frame(200 * 100 * 2, char(0));
    qsizetype offset;

    if (!project.validateSinglePageBackend(error) || !buildNativeWheelRecord(project, &record, error)) {
        return false;
    }
    // The device supplies live digits, so the saved preview numbers do not enter the frame.
    for (offset = 0; offset < frame.size(); offset += 2) {
        qToLittleEndian<u16>(0x555f, frame.data() + offset);
    }
    return buildNativeSingleControlFrameParts(project, record, frame, parts, error);
}
