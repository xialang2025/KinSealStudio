#ifndef NATIVE_PROJECT_CODEC_H
#define NATIVE_PROJECT_CODEC_H

#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QList> //20261110-5 add: Publish inspected typed spans without exposing editable parser state.

struct HmiProject;
class QImage; //20261129-11 add
class QPainter;
class QPoint; //20261129-11 add
//20261128-34 add: Paint retained V122 scale primitives only after validating the original drawing style.
bool paintNativeScaleSource(const HmiProject &project, QPainter *painter, QString *error, bool reopenedProject); //20261128-37 change

/******************************************************************************
 * Function Name   : paintNativeMeterChartFace
 * Description     : Render the fixed default meter as an isolated native device bitmap.
 * Input Parameters: page position, output RGB32 image, diagnostic, fresh drawing mode
 * Return Value    : True after drawing the complete static face.
 * Date            : 2026.11.29
 ******************************************************************************/
bool paintNativeMeterChartFace(const QPoint &pagePosition, QImage *image, QString *error,
                               bool createdDrawing); //20261129-11 add

bool paintNativeDataGroupFrame(const QByteArray &source, QByteArray *pixels, QString *error); //20261129-31 add
bool paintNativeHistoryTrendFrame(const QByteArray &source, QByteArray *pixels, QString *error); //20261130-6 add
bool paintNativeNumericCurveFrame(const QByteArray &source, QByteArray *pixels, bool xy, QString *error); //20261201-1 add
bool buildNativeRecipeCollector(const QByteArray &source, QByteArray *collect, QString *error); //20261130-7 add

using u8 = unsigned char;
using u16 = unsigned short;
using u32 = unsigned int;

//20261109-0 add: Envelope inspection does not validate the opaque native project body.
struct NativeProjectEnvelope
{
    QString signature;
    u32 version = 0;
    QString targetModel;
    qsizetype payloadOffset = 0;
    QByteArray originalBytes;
    QByteArray originalSha256;
    QStringList limitations;
};

//20261109-0 add: Preserve the four source flags without guessing their device-record meaning.
struct NativeSourceAddress
{
    QString text;
    u8 field0 = 0;
    u8 field1 = 0;
    u8 field2 = 0;
    QString numericText;
    QString registerText;
    u8 field3 = 0;
    u32 rawLength = 0;
    QString auxiliary;
};

bool normalizeNativeControlSizes(QByteArray *snapshot, QString *error); //20261125-83 add

//20261110-5 add: A span identifies verified stream boundaries, not writable semantic support.
struct NativeSourceFieldSpan
{
    QString path;
    char kind = 0;
    qsizetype start = 0;
    qsizetype end = 0;
};

/******************************************************************************
 * Function Name   : inspectNativeProjectSourceFields
 * Description     : Return ordered typed spans only after complete supported source parsing.
 * Input Parameters: data, fields, error
 * Return Value    : True after transactional replacement; unknown bodies remain archive-only.
 * Date            : 2026.11.10
 ******************************************************************************/
bool inspectNativeProjectSourceFields(const QByteArray &data, QList<NativeSourceFieldSpan> *fields,
                                      QString *error = nullptr); //20261110-5 add

/******************************************************************************
 * Function Name   : inspectNativeProjectEnvelope
 * Description     : Validate the recovered source header and retain the unparsed body verbatim.
 * Input Parameters: data, envelope, error
 * Return Value    : True for a supported header; body and controls remain unvalidated.
 * Date            : 2026.11.09
 ******************************************************************************/
bool inspectNativeProjectEnvelope(const QByteArray &data, NativeProjectEnvelope *envelope,
                                  QString *error = nullptr); //20261109-0 add

/******************************************************************************
 * Function Name   : restoreNativeProjectArchive
 * Description     : Return an unchanged native snapshot after checking its original digest.
 * Input Parameters: envelope, data, error
 * Return Value    : True after exact restoration; no semantic export is performed.
 * Date            : 2026.11.09
 ******************************************************************************/
bool restoreNativeProjectArchive(const NativeProjectEnvelope &envelope, QByteArray *data,
                                  QString *error = nullptr); //20261109-0 add

/******************************************************************************
 * Function Name   : validateNativeProjectSourceStructure
 * Description     : Traverse recovered page lists and five known control families without enabling multi-page edits.
 * Input Parameters: data, error
 * Return Value    : True only for complete typed boundaries; semantic import remains separately restricted.
 * Date            : 2026.11.09
 ******************************************************************************/
bool validateNativeProjectSourceStructure(const QByteArray &data,
                                           QString *error = nullptr); //20261109-0 add

/******************************************************************************
 * Function Name   : authenticateNativeProjectFile
 * Description     : Verify the original V5.1 file password only for active protection.
 * Input Parameters: data, password, protectedFile, passwordRequired, error
 * Return Value    : True for unprotected files or an exact password match.
 * Date            : 2026.11.23
 ******************************************************************************/
bool authenticateNativeProjectFile(const QByteArray &data, const QString &password,
                                    bool *protectedFile, bool *passwordRequired,
                                    QString *error = nullptr); //20261123-17 add

/******************************************************************************
 * Function Name   : discardNativeFilePassword
 * Description     : Clear the original protection flag and stored secret in a KSP snapshot copy.
 * Input Parameters: data, error
 * Return Value    : True when the copy can be saved unencrypted.
 * Date            : 2026.11.23
 ******************************************************************************/
bool discardNativeFilePassword(QByteArray *data, QString *error = nullptr); //20261123-17 add

/******************************************************************************
 * Function Name   : nativeProjectUsesSupportedDeviceDefaults
 * Description     : Check exact observed native system and project configuration fingerprints.
 * Input Parameters: data, error
 * Return Value    : True only for configuration bytes matching the verified device defaults.
 * Date            : 2026.11.09
 ******************************************************************************/
bool nativeProjectUsesSupportedDeviceDefaults(const QByteArray &data,
                                                QString *error = nullptr); //20261109-0 add
bool projectNativeDualPageForDevice(const QByteArray &source, int index, QByteArray *local,
                                    QString *error = nullptr); //20261129-18 add
bool applyNativeDeviceSystemSettings(const QByteArray &source, QByteArray *systemSegment,
                                     QString *error = nullptr); //20261128-10 add
void applyNativeSingleLampMonitorFields(const QByteArray &source, QByteArray *control); //20261128-16 add

/******************************************************************************
 * Function Name   : nativeProjectInitialLanguageIndex
 * Description     : Preserve the native startup language by name after editor language registration changes.
 * Input Parameters: project, index, error
 * Return Value    : True after replacing index transactionally; new projects and deleted startup languages use zero.
 * Date            : 2026.11.09
 ******************************************************************************/
bool nativeProjectInitialLanguageIndex(const HmiProject &project, u16 *index,
                                       QString *error = nullptr, bool allowRetainedConfiguration = false); //20261130-7 change

/******************************************************************************
 * Function Name   : readNativeSourceAddress
 * Description     : Decode one bounded source address using the recovered Qt stream field order.
 * Input Parameters: data, offset, address, nextOffset, error
 * Return Value    : True after replacing address and nextOffset transactionally.
 * Date            : 2026.11.09
 ******************************************************************************/
bool readNativeSourceAddress(const QByteArray &data, qsizetype offset,
                              NativeSourceAddress *address, qsizetype *nextOffset,
                              QString *error = nullptr); //20261109-0 add

/******************************************************************************
 * Function Name   : writeNativeSourceAddress
 * Description     : Encode a source address while preserving opaque flags and null QStrings.
 * Input Parameters: address, data, error
 * Return Value    : True after replacing data transactionally.
 * Date            : 2026.11.09
 ******************************************************************************/
bool writeNativeSourceAddress(const NativeSourceAddress &address, QByteArray *data,
                               QString *error = nullptr); //20261109-0 add

/******************************************************************************
 * Function Name   : importNativeProjectSource
 * Description     : Import recovered version-122 single-page bit/word/function/lamp and static-text records.
 * Input Parameters: data, project, error
 * Return Value    : True after complete supported parsing; failed imports leave project untouched.
 * Date            : 2026.11.09
 ******************************************************************************/
bool importNativeProjectSource(const QByteArray &data, HmiProject *project,
                                QString *error = nullptr); //20261109-0 add

/******************************************************************************
 * Function Name   : exportNativeProjectSource
 * Description     : Save supported native controls and languages while preserving all other original metadata bytes.
 * Input Parameters: project, data, error
 * Return Value    : True for supported snapshot edits; unsupported changes leave data untouched.
 * Date            : 2026.11.09
 ******************************************************************************/
bool exportNativeProjectSource(const HmiProject &project, QByteArray *data,
                                QString *error = nullptr); //20261109-0 add

//20261127-11 add: A native-only project retains its original stream and exposes only proven edits.
struct NativeSourceRoot
{
    QString prefix;
    QString name;
    int type = 0;
    bool movable = false;
    double layer = 0;
};
struct NativeSourcePage
{
    QString name;
    QString number;
    QList<NativeSourceRoot> roots;
};
struct NativeSourceIndex
{
    QString title;
    QString model;
    int version = 0;
    QList<NativeSourcePage> pages;
};
struct NativeSourceEdit
{
    QString prefix;
    bool movable;
    double layer;
};
bool readNativeSourceIndex(const QByteArray &data, const QString &password, NativeSourceIndex *index, QString *error);
bool editNativeSource(const QByteArray &data, const QString &password, const QString &title,
                      const QList<NativeSourceEdit> &edits, QByteArray *result, QString *error);
bool saveNativeSourceFile(const QString &path, const QByteArray &data, QString *error);

#endif
