#include "native_curve_control_records.cpp.inc" //20261201-1 add

/******************************************************************************
 * Function Name   : buildNativeNumericCurveParts
 * Description     : Compile the indexed runtime trace and the saved axes into native segments.
 * Input Parameters: project, XY mode, output members, diagnostic
 * Return Value    : True for a verified trend or XY chart using local registers.
 * Date            : 2026.12.01
 ******************************************************************************/
static bool buildNativeNumericCurveParts(const HmiProject &project, bool xy, QMap<QString, QByteArray> &parts,
                                          QString *error) //20261201-1 add
{
    QByteArray record, curves, source, frame;

    if (!project.validateSinglePageBackend(error) ||
        !(xy ? buildNativeXyCurveControlRecords(project, &record, &curves, error) :
               buildNativeTrendControlRecords(project, &record, &curves, error)) ||
        !exportNativeProjectSource(project, &source, error) ||
        !paintNativeNumericCurveFrame(source, &frame, xy, error) ||
        !buildNativeSingleControlFrameParts(project, record, frame, parts, error)) {
        return false;
    }
    parts.insert(QStringLiteral("Curve.dat"), curves);
    return true;
}
