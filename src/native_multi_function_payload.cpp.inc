#include "native_multi_function_records.cpp.inc" //20261130-5 add

/******************************************************************************
 * Function Name   : buildNativeMultiFunctionParts
 * Description     : Compile the verified fixed system-button frame and its ordered command record.
 * Input Parameters: project, member map, diagnostic
 * Return Value    : True after producing the native page, sprite and control members.
 * Date            : 2026.11.30
 ******************************************************************************/
static bool buildNativeMultiFunctionParts(const HmiProject &project, QMap<QString, QByteArray> &parts,
                                           QString *error) //20261130-5 add
{
    QFile sprite(QStringLiteral(":/native/multifunction-switch-on-200x100.rgb565"));
    QByteArray record, frame;

    if (!project.validateSinglePageBackend(error) || !buildNativeMultiFunctionRecord(project, &record, error)) {
        return false;
    }
    if (sprite.open(QIODevice::ReadOnly)) {
        frame = sprite.readAll();
    }
    if (frame.size() != 40000 || QCryptographicHash::hash(frame, QCryptographicHash::Sha256).toHex() !=
            QByteArrayLiteral("e7516bf1bd052e60236d53eacfe8ac272e11ec75738350e22d98512ea0ed7962")) {
        *error = QStringLiteral("缺少与原厂一致的多功能按钮单态图帧。");
        return false;
    }
    return buildNativeSingleControlFrameParts(project, record, frame, parts, error);
}
