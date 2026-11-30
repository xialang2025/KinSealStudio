#include "native_move_track_records.cpp.inc" //20261130-4 add

/******************************************************************************
 * Function Name   : buildNativeMoveTrackParts
 * Description     : Compile the fixed gallery sprite and the editable mover record independently of USB.
 * Input Parameters: project, member map, diagnostic
 * Return Value    : True for one verified native silver sprite and ordinary page.
 * Date            : 2026.11.30
 ******************************************************************************/
static bool buildNativeMoveTrackParts(const HmiProject &project, QMap<QString, QByteArray> &parts,
                                      QString *error) //20261130-4 add
{
    QFile sprite(QStringLiteral(":/native/move-track-gray-200x100.rgb565"));
    QByteArray record, frame;

    if (!project.validateSinglePageBackend(error) || !buildNativeMoveTrackRecord(project, &record, error)) {
        return false;
    }
    // This built-in artwork retains the original version's fixed-size RGB565 rendering.
    if (sprite.open(QIODevice::ReadOnly)) {
        frame = sprite.readAll();
    }
    if (frame.size() != 40000 || QCryptographicHash::hash(frame, QCryptographicHash::Sha256).toHex() !=
            QByteArrayLiteral("4e97ec1102c34c3f8abbbf6a84836648e70c2809a39de844b5469e222c631686")) {
        *error = QStringLiteral("缺少与原厂一致的移动轨迹银球图帧。");
        return false;
    }
    return buildNativeSingleControlFrameParts(project, record, frame, parts, error);
}
