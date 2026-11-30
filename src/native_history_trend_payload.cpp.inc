#include "native_history_trend_records.cpp.inc" //20261130-6 add

/******************************************************************************
 * Function Name   : buildNativeHistoryTrendParts
 * Description     : Compose the native history trend backdrop, chart record, index and live collector.
 * Input Parameters: project, compiled member map, diagnostic
 * Return Value    : True for one verified locally sampled history trend.
 * Date            : 2026.11.30
 ******************************************************************************/
static bool buildNativeHistoryTrendParts(const HmiProject &project, QMap<QString, QByteArray> &parts,
                                         QString *error) //20261130-6 add
{
    QByteArray collect, control, curves, source, frame;

    if (!project.validateSinglePageBackend(error, true, true) ||
        !buildNativeHistoryTrendRecords(project, &collect, &control, &curves, error) ||
        !exportNativeProjectSource(project, &source, error) ||
        !paintNativeHistoryTrendFrame(source, &frame, error) ||
        !buildNativeSingleControlFrameParts(project, control, frame, parts, error)) {
        return false;
    }
    parts.insert(QStringLiteral("Collect.dat"), collect);
    parts.insert(QStringLiteral("Curve.dat"), curves);
    return true;
}
