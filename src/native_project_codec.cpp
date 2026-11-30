#include "native_project_codec.h"
#include <QDir> //20261127-14 add: Resolve historical KVG paths inside the portable gallery.
#include "control_rendering.h" //20261127-14 add: Decode bounded PNG resources from V122 image records.
#include "device_target.h" //20261122-3 add
#include "project_model.h"
#include "bit_button_renderer.h" //20261127-5 add: Native preview and the property inspector use the same typed caption.
#include "macro_schedule.h" //20261123-23 add
#include "alarm_registration_properties.h" //20261129-21 add

#include <QCryptographicHash>
#include <QBuffer> //20261128-5 add
#include <QImageReader>
#include <QDataStream>
#include <QFileInfo>
#include <QFile>
#include <QSaveFile> //20261127-11 add
#include <QFont>
#include <QMap>
#include <QRegularExpression>
#include <QSet>
#include <QUuid>
#include <QVariant>
#include <cmath>
#include <memory>
#include <algorithm> //20261110-5 add: Present source field diagnostics in stream order.

namespace {

//20261109-0 add: Resource limits bound inspection before any QString allocation.
constexpr qsizetype MaximumSourceBytes = 64 * 1024 * 1024;
constexpr u32 MaximumStringBytes = 1024 * 1024;
constexpr u32 NullQString = 0xffffffffU;
constexpr qsizetype MaximumSourceFields = 262144; //20261110-5 add: Bound metadata allocation independently of per-list lengths.

/******************************************************************************
 * Function Name   : fail
 * Description     : Report a codec failure without requiring a diagnostic destination.
 * Input Parameters: error, message
 * Return Value    : False.
 * Date            : 2026.11.09
 ******************************************************************************/
bool fail(QString *error, const QString &message) //20261109-0 add
{
    if (error != nullptr) {
        *error = message;
    }
    return false;
}

/******************************************************************************
 * Function Name   : clearError
 * Description     : Remove an obsolete diagnostic after a successful transaction.
 * Input Parameters: error
 * Return Value    : None.
 * Date            : 2026.11.09
 ******************************************************************************/
void clearError(QString *error) //20261109-0 add
{
    if (error != nullptr) {
        error->clear();
    }
}

//20261109-0 add: Native Qt4 QStrings use a big-endian byte length and UTF-16 code units.
class SourceReader
{
public:
    /******************************************************************************
     * Function Name   : SourceReader
     * Description     : Start a bounded source record reader at a caller-supplied offset.
     * Input Parameters: bytes, offset
     * Return Value    : None.
     * Date            : 2026.11.09
     ******************************************************************************/
    SourceReader(const QByteArray &bytes, qsizetype offset) //20261109-0 add
        : m_bytes(bytes), m_offset(offset)
    {
    }

    /******************************************************************************
     * Function Name   : byte
     * Description     : Read one opaque native byte without sign conversion.
     * Input Parameters: value
     * Return Value    : True when one byte was available.
     * Date            : 2026.11.09
     ******************************************************************************/
    bool byte(u8 *value) //20261109-0 add
    {
        if (m_offset < 0 || m_offset >= m_bytes.size()) {
            return false;
        }
        *value = static_cast<u8>(m_bytes.at(m_offset));
        ++m_offset;
        return true;
    }

    /******************************************************************************
     * Function Name   : word
     * Description     : Read one native big-endian 32-bit stream value.
     * Input Parameters: value
     * Return Value    : True when all four bytes were available.
     * Date            : 2026.11.09
     ******************************************************************************/
    bool word(u32 *value) //20261109-0 add
    {
        u32 result;
        int i;

        if (m_offset < 0 || m_offset > m_bytes.size() || m_bytes.size() - m_offset < 4) {
            return false;
        }
        result = 0;
        for (i = 0; i < 4; ++i) {
            result = (result << 8) | static_cast<u8>(m_bytes.at(m_offset + i));
        }
        m_offset += 4;
        *value = result;
        return true;
    }

    /******************************************************************************
     * Function Name   : string
     * Description     : Decode a bounded Qt QString while preserving null and UTF-16 units.
     * Input Parameters: value
     * Return Value    : True for a complete native QString representation.
     * Date            : 2026.11.09
     ******************************************************************************/
    bool string(QString *value) //20261109-0 add
    {
        u32 byteCount;
        u16 codeUnit;
        qsizetype i;
        QString result;

        if (!word(&byteCount)) {
            return false;
        }
        if (byteCount == NullQString) {
            *value = QString();
            return true;
        }
        if ((byteCount & 1U) != 0 || byteCount > MaximumStringBytes ||
            static_cast<qsizetype>(byteCount) > m_bytes.size() - m_offset) {
            return false;
        }
        result = QStringLiteral("");
        result.resize(static_cast<qsizetype>(byteCount / 2));
        for (i = 0; i < result.size(); ++i) {
            codeUnit = static_cast<u16>((static_cast<u8>(m_bytes.at(m_offset + 2 * i)) << 8) |
                                        static_cast<u8>(m_bytes.at(m_offset + 2 * i + 1)));
            result[i] = QChar(codeUnit);
        }
        m_offset += byteCount;
        *value = result;
        return true;
    }

    /******************************************************************************
     * Function Name   : offset
     * Description     : Return the byte boundary reached by successful typed reads.
     * Input Parameters: begin, end
     * Return Value    : Current byte offset.
     * Date            : 2026.11.09
     ******************************************************************************/
    qsizetype offset() const //20261109-0 add
    {
        return m_offset;
    }

private:
    const QByteArray &m_bytes;
    qsizetype m_offset;
};

/******************************************************************************
 * Function Name   : appendWord
 * Description     : Append a 32-bit integer using the native big-endian stream order.
 * Input Parameters: data, value
 * Return Value    : None.
 * Date            : 2026.11.09
 ******************************************************************************/
void appendWord(QByteArray *data, u32 value) //20261109-0 add
{
    int shift;

    for (shift = 24; shift >= 0; shift -= 8) {
        data->append(static_cast<char>((value >> shift) & 0xffU));
    }
}

/******************************************************************************
 * Function Name   : appendString
 * Description     : Append the exact Qt4 QString representation without normalizing its content.
 * Input Parameters: data, value
 * Return Value    : True for a string within the codec resource limit.
 * Date            : 2026.11.09
 ******************************************************************************/
bool appendString(QByteArray *data, const QString &value) //20261109-0 add
{
    qsizetype i;
    u16 codeUnit;

    if (value.isNull()) {
        appendWord(data, NullQString);
        return true;
    }
    if (value.size() > static_cast<qsizetype>(MaximumStringBytes / 2)) {
        return false;
    }
    appendWord(data, static_cast<u32>(value.size() * 2));
    for (i = 0; i < value.size(); ++i) {
        codeUnit = value.at(i).unicode();
        data->append(static_cast<char>(codeUnit >> 8));
        data->append(static_cast<char>(codeUnit & 0xffU));
    }
    return true;
}

//20261109-0 add: Every editable span is obtained by typed traversal, never by a fixed file offset.
struct SourceField
{
    qsizetype start = 0;
    qsizetype end = 0;
    char kind = 0;
    QVariant value;
};

class SourceDocument
{
public:
    QMap<QString, SourceField> values;
    QString error;
    QStringList objectPrefixes;
    QByteArray bytes;

    /******************************************************************************
     * Function Name   : SourceDocument
     * Description     : Retain an immutable native stream for typed boundary discovery.
     * Input Parameters: data
     * Return Value    : None.
     * Date            : 2026.11.09
     ******************************************************************************/
    explicit SourceDocument(const QByteArray &data) : bytes(data) //20261109-0 add
    {
    }

    /******************************************************************************
     * Function Name   : value
     * Description     : Read an already verified field by its structural path.
     * Input Parameters: name
     * Return Value    : Decoded primitive value.
     * Date            : 2026.11.09
     ******************************************************************************/
    QVariant value(const QString &name) const //20261109-0 add
    {
        return values.value(name).value;
    }

    /******************************************************************************
     * Function Name   : read
     * Description     : Decode one bounded Qt primitive and retain its precise source span.
     * Input Parameters: kind, name
     * Return Value    : Decoded value; errors latch and stop subsequent reads.
     * Date            : 2026.11.09
     ******************************************************************************/
    QVariant read(char kind, const QString &name) //20261109-0 add
    {
        SourceField field;
        SourceReader reader(bytes, m_position);
        u32 word;
        u8 byte;
        u8 low;
        QString string;
        double number;
        QColor color;
        qsizetype size;
        std::unique_ptr<QDataStream> graphicStream;

        if (!error.isEmpty()) {
            return QVariant();
        }
        if (values.size() >= MaximumSourceFields || values.contains(name)) { //20261110-5 add
            reject(name, QStringLiteral("typed 字段总数超过 Lite 读取保护或结构路径重复"));
            return QVariant();
        }
        field.start = m_position;
        field.kind = kind;
        size = kind == 'd' ? 8 : kind == 'c' ? 11 : 0;
        if (size != 0 && (m_position > bytes.size() || bytes.size() - m_position < size)) {
            reject(name, QStringLiteral("记录被截断"));
            return QVariant();
        }
        if (kind == 'q') {
            if (!reader.string(&string)) {
                reject(name, QStringLiteral("QString 长度无效或被截断"));
            }
            field.value = string;
        } else if (kind == 'i') {
            if (!reader.word(&word)) {
                reject(name, QStringLiteral("整数被截断"));
            } else {
                field.value = static_cast<int>(word);
            }
        } else if (kind == 'a' || kind == 'b' || kind == 's') {
            if (!reader.byte(&byte) || (kind == 's' && !reader.byte(&low))) {
                reject(name, QStringLiteral("字节被截断"));
            } else {
                field.value = kind == 's' ? static_cast<int>(static_cast<short>((byte << 8) | low)) : byte;
                // Native stale bool bytes are preserved; an edit writes a canonical 0 or 1.
            }
        } else if (kind == 'd' || kind == 'c') {
            graphicStream = std::make_unique<QDataStream>(bytes.mid(m_position, size));
            graphicStream->setVersion(QDataStream::Qt_4_8);
            if (kind == 'd') {
                *graphicStream >> number;
                if (!std::isfinite(number)) {
                    reject(name, QStringLiteral("非有限图形坐标"));
                }
                field.value = number;
            } else {
                *graphicStream >> color;
                field.value = color;
            }
            if (graphicStream->status() != QDataStream::Ok) {
                reject(name, QStringLiteral("Qt 图形数据无效"));
            }
        } else if (kind == 'x') {
            if (!reader.word(&word) || (word != NullQString &&
                (word > static_cast<u32>(MaximumSourceBytes) ||
                 static_cast<qsizetype>(word) > bytes.size() - reader.offset()))) {
                reject(name, QStringLiteral("QByteArray 长度无效"));
            } else if (word != NullQString) {
                field.value = bytes.mid(reader.offset(), word);
                size = 4 + word;
            } else {
                field.value = QByteArray();
                size = 4;
            }
        } else {
            reject(name, QStringLiteral("未知 Qt primitive"));
        }
        if (!error.isEmpty()) {
            return QVariant();
        }
        m_position = size == 0 ? reader.offset() : m_position + size;
        field.end = m_position;
        values.insert(name, field);
        return field.value;
    }

    /******************************************************************************
     * Function Name   : fields
     * Description     : Traverse a recovered fixed primitive sequence under one structural path.
     * Input Parameters: kinds, name
     * Return Value    : None.
     * Date            : 2026.11.09
     ******************************************************************************/
    void fields(const QByteArray &kinds, const QString &name, int firstIndex = 0) //20261109-0 add
    {
        qsizetype i;

        for (i = 0; i < kinds.size() && error.isEmpty(); ++i) {
            read(kinds.at(i), name + QStringLiteral(".") + QString::number(firstIndex + i));
        }
    }

    /******************************************************************************
     * Function Name   : count
     * Description     : Bound all native collection lengths before traversing their elements.
     * Input Parameters: name, maximum
     * Return Value    : Validated element count or zero after a latched failure.
     * Date            : 2026.11.09
     ******************************************************************************/
    int count(const QString &name, int maximum = 4096) //20261109-0 add
    {
        int result;

        result = read('i', name + QStringLiteral(".count")).toInt();
        if (result < 0 || result > maximum || result > bytes.size() - m_position) { //20261110-5 change: Every observed list element consumes at least one source byte.
            reject(name, QStringLiteral("集合长度超出 Lite 读取保护或剩余记录范围"));
            return 0;
        }
        return result;
    }

    /******************************************************************************
     * Function Name   : indexed
     * Description     : Form a unique structural path for an indexed native record.
     * Input Parameters: name, index
     * Return Value    : Structural field prefix.
     * Date            : 2026.11.09
     ******************************************************************************/
    static QString indexed(const QString &name, int index) //20261109-0 add
    {
        return name + QStringLiteral("[") + QString::number(index) + QStringLiteral("]");
    }

    /******************************************************************************
     * Function Name   : list
     * Description     : Traverse a bounded native QString list.
     * Input Parameters: name
     * Return Value    : None.
     * Date            : 2026.11.09
     ******************************************************************************/
    void list(const QString &name) //20261109-0 add
    {
        int n;
        int i;

        n = count(name);
        for (i = 0; i < n && error.isEmpty(); ++i) {
            read('q', indexed(name, i));
        }
    }

    /******************************************************************************
     * Function Name   : address
     * Description     : Traverse the complete recovered source address record.
     * Input Parameters: name
     * Return Value    : None.
     * Date            : 2026.11.09
     ******************************************************************************/
    void address(const QString &name) //20261109-0 add
    {
        fields(QByteArray("qaaaqqaiq"), name);
    }

    /******************************************************************************
     * Function Name   : macros
     * Description     : Retain the six typed fields of each native configuration macro record.
     * Input Parameters: name
     * Return Value    : None.
     * Date            : 2026.11.09
     ******************************************************************************/
    void macros(const QString &name) //20261109-0 add
    {
        int n;
        int i;

        n = count(name, 100);
        for (i = 0; i < n && error.isEmpty(); ++i) {
            fields(QByteArray("qqqiix"), indexed(name, i));
        }
    }

    /******************************************************************************
     * Function Name   : reject
     * Description     : Keep the first unsupported or malformed structural location.
     * Input Parameters: name, reason
     * Return Value    : None.
     * Date            : 2026.11.09
     ******************************************************************************/
    void reject(const QString &name, const QString &reason) //20261109-0 add
    {
        if (error.isEmpty()) {
            error = QStringLiteral("原生工程 %1（字节 %2）：%3。").arg(name).arg(m_position).arg(reason);
        }
    }

    bool parse(); //20261109-0 add
    void system();
    void configuration();
    void flatGraphic(const QString &prefix, int type); //20261127-6 add
    void page(const QString &pagePrefix); //20261110-5 change: Distinct read-only pages must not overwrite one another's structural spans.
    void control(const QString &prefix, int kind);
    void commonControl(const QString &prefix); //20261127-11 add
    void container(const QString &prefix);
    void history();

private:
    qsizetype m_position = 0;
};

static bool isImageDisplayType(int type); //20261127-14 add
static void readNativeImageDisplay(SourceDocument &source, const QString &prefix, int type);
static bool sourceNativeImageDisplay(const SourceDocument &source, const QString &prefix, int index,
                                     const QMap<QString, QByteArray> &pictures, HmiObject *object,
                                     QStringList *warnings, bool *external, QString *error);
static void readNativeDataDisplay(SourceDocument &document, const QString &prefix, int type); //20261127-13 add
static bool sourceDataDisplay(const SourceDocument &document, const QString &prefix, int index,
                              HmiObject *object, bool *external, QString *error);
static bool sourceNativeChart(const SourceDocument &, const QString &, int, HmiObject *, QString *); //20261128-32 add
static bool importSourceAlarmRegistration(const SourceDocument &, HmiProject *, QString *); //20261129-21 add
static bool sourceAlarmControl(const SourceDocument &, const QString &, int, const QStringList &, HmiObject *, QString *);
static bool sourceNativeSlider(const SourceDocument &, const QString &, int, HmiObject *, QString *); //20261129-23 add
static bool sourceDataGroupControl(const SourceDocument &, const QString &, int, HmiObject *, QString *); //20261129-26 add
static bool sourceFlowBlockControl(const SourceDocument &, const QString &, int, HmiObject *, QString *); //20261130-1 add
static bool sourceDropdownControl(const SourceDocument &, const QString &, int, HmiObject *, QString *); //20261130-2 add
static bool sourceWheelControl(const SourceDocument &, const QString &, int, HmiObject *, QString *); //20261130-3 add
static bool sourceMoveTrackControl(const SourceDocument &, const QString &, int, HmiObject *, QString *); //20261130-4 add
static bool sourceNativeMultiFunction(const SourceDocument &, const QString &, int, HmiObject *, QString *); //20261130-5 add
static bool readNativeHistoryCollection(const SourceDocument &, HmiConfigurationNode *, QString *); //20261129-27 add
static bool sourceNativeHistoryData(const SourceDocument &, const QString &, int, const HmiProject &, HmiObject *, QString *); //20261129-27 add
static bool sourceNativeHistoryTrend(const SourceDocument &, const QString &, int, const HmiProject &, HmiObject *, QString *); //20261130-6 add
static bool sourceNativeTrend(const SourceDocument &, const QString &, int, HmiObject *, QString *); //20261201-1 add
static bool sourceNativeXyCurve(const SourceDocument &, const QString &, int, HmiObject *, QString *); //20261201-1 add
static bool readNativeRecipeDefinition(const SourceDocument &, HmiConfigurationNode *, QString *); //20261130-7 add
static bool sourceNativeRecipeDisplay(const SourceDocument &, const QString &, int, const HmiProject &, HmiObject *, QString *); //20261130-7 add
static bool sourceNativeScale(const SourceDocument &, const QString &, int, HmiObject *, QString *); //20261128-28 add
static bool sourceMessageDisplay(const SourceDocument &, const QString &, int, const QStringList &,
                                 HmiObject *, QStringList *, bool *, QString *); //20261128-23 add
static void readTableFields(SourceDocument &document, const QString &prefix); //20261127-9 add
static bool sourceTable(const SourceDocument &document, const QString &prefix, int index,
                        HmiObject *output, QString *error); //20261127-9 add

/******************************************************************************
 * Function Name   : SourceDocument::system
 * Description     : Traverse model settings, serial links and nested PLC configuration tables.
 * Input Parameters: None
 * Return Value    : None.
 * Date            : 2026.11.09
 ******************************************************************************/
void SourceDocument::system() //20261109-0 add
{
    int n;
    int m;
    int i;
    int j;
    QString name;
    QString child;

    const bool legacy = value(QStringLiteral("header.1")).toInt() == 113; //20261128-1 add: V113 predates the extra link fields and the system macro registry.
    fields(QByteArray("aqqiqqqqqqqqqiiss"), QStringLiteral("system.identity"));
    list(QStringLiteral("system.164"));
    fields(QByteArray(17, 'b') + QByteArray(8, 'a') + QByteArray("ii") + QByteArray(5, 'a') +
           QByteArray("i") + QByteArray(4, 'a') + QByteArray(6, 'q'), QStringLiteral("system.flags"));
    list(QStringLiteral("system.58"));
    fields(QByteArray("qqqcc"), QStringLiteral("system.colors"));
    list(QStringLiteral("system.11c"));
    for (i = 0; i < 8; ++i) {
        fields(QByteArray("bqq") + QByteArray(8, 'b'), indexed(QStringLiteral("system.roles"), i));
    }
    n = count(QStringLiteral("system.170"), 5);
    for (i = 0; i < n && error.isEmpty(); ++i) {
        name = indexed(QStringLiteral("system.170"), i);
        fields(QByteArray("aaias") + QByteArray(6, 'a') + QByteArray("saaasss") + QByteArray(7, 'q'), name);
        list(name + QStringLiteral(".8"));
        list(name + QStringLiteral(".c"));
    }
    n = count(QStringLiteral("system.174"), 64);
    for (i = 0; i < n && error.isEmpty(); ++i) {
        fields(QByteArray("qq"), indexed(QStringLiteral("system.174"), i));
    }
    n = count(QStringLiteral("system.178"), 128);
    for (i = 0; i < n && error.isEmpty(); ++i) {
        name = indexed(QStringLiteral("system.178"), i);
        fields(QByteArray("qqibi"), name + QStringLiteral(".head"));
        address(name + QStringLiteral(".address"));
        fields(QByteArray("ii"), name + QStringLiteral(".tail"));
    }
    n = count(QStringLiteral("system.16c"), 5);
    for (i = 0; i < n && error.isEmpty(); ++i) {
        name = indexed(QStringLiteral("system.16c"), i);
        fields(QByteArray("b") + QByteArray(10, 'i') + QByteArray("qqiii"), name + QStringLiteral(".header"));
        m = count(name + QStringLiteral(".50"), 128);
        for (j = 0; j < m && error.isEmpty(); ++j) {
            child = indexed(name + QStringLiteral(".50"), j);
            fields(QByteArray("iiiii"), child + QStringLiteral(".head"));
            list(child + QStringLiteral(".40"));
            fields(QByteArray("qiiq") + QByteArray(5, 'i') + (legacy ? QByteArray("qqqiqib") : QByteArray("qqqiqibsaa")), child + QStringLiteral(".tail"));
        }
    }
    n = count(QStringLiteral("system.180"));
    for (i = 0; i < n && error.isEmpty(); ++i) {
        name = indexed(QStringLiteral("system.180"), i);
        read('q', name + QStringLiteral(".name"));
        address(name + QStringLiteral(".address"));
        read('i', name + QStringLiteral(".value"));
    }
    fields(legacy ? QByteArray("aqs") : QByteArray("aqsi"), QStringLiteral("system.tail"));
    if (legacy) { return; }
    macros(QStringLiteral("system.194"));
}

/******************************************************************************
 * Function Name   : SourceDocument::configuration
 * Description     : Traverse project configuration without interpreting or discarding native metadata.
 * Input Parameters: None
 * Return Value    : None.
 * Date            : 2026.11.09
 ******************************************************************************/
void SourceDocument::configuration() //20261109-0 add
{
    int n;
    int m;
    int i;
    int j;
    QString name;
    QString child;

    const bool legacy = value(QStringLiteral("header.1")).toInt() == 113; //20261128-1 add: V5.1 config writer tests version at 0x91978d and 0x91b461.
    fields(QByteArray("qqqbqiibbbbqqiibbbbqq"), QStringLiteral("config.head"));
    list(QStringLiteral("config.40"));
    fields(legacy ? QByteArray("q") : QByteArray("qbaaa"), QStringLiteral("config.flags"));
    fields(QByteArray("qqiqq") + QByteArray(11, 'i'), QStringLiteral("config.48"));
    fields(QByteArray("qqiqq") + QByteArray(11, 'i'), QStringLiteral("config.88"));
    n = count(QStringLiteral("config.c8"));
    for (i = 0; i < n && error.isEmpty(); ++i) {
        name = indexed(QStringLiteral("config.c8"), i);
        fields(QByteArray("bbbbqqiii"), name + QStringLiteral(".head"));
        address(name + QStringLiteral(".28"));
        address(name + QStringLiteral(".40"));
        fields(QByteArray("qqq"), name + QStringLiteral(".texts"));
        m = count(name + QStringLiteral(".74"));
        for (j = 0; j < m && error.isEmpty(); ++j) {
            list(indexed(name + QStringLiteral(".74"), j));
        }
        list(name + QStringLiteral(".64"));
        if (!legacy) { list(name + QStringLiteral(".68")); }
    }
    n = count(QStringLiteral("config.cc"));
    for (i = 0; i < n && error.isEmpty(); ++i) {
        name = indexed(QStringLiteral("config.cc"), i);
        fields(QByteArray("bbbbqiiiiii"), name + QStringLiteral(".head"));
        address(name + QStringLiteral(".30"));
        address(name + QStringLiteral(".48"));
        address(name + QStringLiteral(".60"));
        m = count(name + QStringLiteral(".78"));
        for (j = 0; j < m && error.isEmpty(); ++j) {
            fields(QByteArray("iiiibqqq"), indexed(name + QStringLiteral(".78"), j));
        }
    }
    read('i', QStringLiteral("config.d0"));
    address(QStringLiteral("config.d4"));
    fields(QByteArray("ii"), QStringLiteral("config.ec"));
    n = count(QStringLiteral("config.108"));
    for (i = 0; i < n && error.isEmpty(); ++i) {
        fields(QByteArray("bq"), indexed(QStringLiteral("config.108"), i));
    }
    address(QStringLiteral("config.10c"));
    fields(QByteArray("ii"), QStringLiteral("config.124"));
    n = count(QStringLiteral("config.138"));
    for (i = 0; i < n && error.isEmpty(); ++i) {
        for (j = 0; j < 4; ++j) {
            fields(QByteArray("ibqq"), indexed(indexed(QStringLiteral("config.138"), i), j));
        }
    }
    fields(QByteArray("bbb"), QStringLiteral("config.13c"));
    address(QStringLiteral("config.140"));
    address(QStringLiteral("config.158"));
    address(QStringLiteral("config.170"));
    fields(QByteArray("bbbb"), QStringLiteral("config.188"));
    address(QStringLiteral("config.18c"));
    address(QStringLiteral("config.1a4"));
    address(QStringLiteral("config.1bc"));
    address(QStringLiteral("config.1d4"));
    fields(QByteArray("bbb"), QStringLiteral("config.1ec"));
    fields(QByteArray("iiii"), QStringLiteral("config.1f0"));
    address(QStringLiteral("config.200"));
    address(QStringLiteral("config.218"));
    fields(QByteArray("iiii"), QStringLiteral("config.230"));
    address(QStringLiteral("config.240"));
    address(QStringLiteral("config.258"));
    fields(QByteArray("bqb"), QStringLiteral("config.270"));
    n = count(QStringLiteral("config.27c"));
    for (i = 0; i < n && error.isEmpty(); ++i) {
        fields(QByteArray("qqii"), indexed(QStringLiteral("config.27c"), i));
    }
    n = count(QStringLiteral("config.280"));
    for (i = 0; i < n && error.isEmpty(); ++i) {
        name = indexed(QStringLiteral("config.280"), i);
        fields(QByteArray("iiii"), name + QStringLiteral(".head"));
        for (j = 0; j < 3; ++j) {
            address(indexed(name + QStringLiteral(".address"), j));
        }
    }
    fields(QByteArray("ii"), QStringLiteral("config.288"));
    list(QStringLiteral("config.298"));
    fields(QByteArray("ibiiii"), QStringLiteral("config.290"));
    list(QStringLiteral("config.104"));
    list(QStringLiteral("config.100"));
    fields(QByteArray("bb"), QStringLiteral("config.134"));
    n = count(QStringLiteral("config.cc-again"));
    for (i = 0; i < n && error.isEmpty(); ++i) {
        read('b', indexed(QStringLiteral("config.cc-again"), i));
    }
    read('i', QStringLiteral("config.29c"));
    if (legacy) { return; }
    n = count(QStringLiteral("config.284"), 256); //20261127-14 change: Bound the image table independently of macros.
    for (i = 0; i < n && error.isEmpty(); ++i) {
        fields(QByteArray("qqqiix"), indexed(QStringLiteral("config.284"), i));
    }
}

#include "native_record_source.cpp.inc" //20261127-11 add
#include "native_container_source.cpp.inc" //20261127-11 add

/******************************************************************************
 * Function Name   : SourceDocument::commonControl
 * Description     : Consume the shared V122 fields following a fully parsed group.
 * Input Parameters: prefix
 * Return Value    : None
 * Date            : 2026.11.27
 ******************************************************************************/
void SourceDocument::commonControl(const QString &prefix) //20261127-11 add
{
    fields(QByteArray("bi"), prefix + QStringLiteral("common.touch"));
    address(prefix + QStringLiteral("common.40"));
    fields(QByteArray("iibi"), prefix + QStringLiteral("common.58"));
    address(prefix + QStringLiteral("common.e4"));
    fields(QByteArray("bi"), prefix + QStringLiteral("common.visibility"));
    address(prefix + QStringLiteral("common.90"));
    if (value(QStringLiteral("header.1")).toInt() == 113) { //20261128-1 add: Native ContainerItem ends after its two permission levels through V116.
        fields("ii", prefix + QStringLiteral("common.a8"));
        return;
    }
    fields(QByteArray("iii"), prefix + QStringLiteral("common.a8"));
    address(prefix + QStringLiteral("common.60"));
    fields(QByteArray("aqqi"), prefix + QStringLiteral("common.78"));
    address(prefix + QStringLiteral("common.b0"));
    fields(QByteArray("aqqii"), prefix + QStringLiteral("common.c8"));
    address(prefix + QStringLiteral("common.fc"));
    fields(QByteArray("qbi"), prefix + QStringLiteral("common.118"));
}

/******************************************************************************
 * Function Name   : SourceDocument::control
 * Description     : Traverse verified graphical children, common properties and the typed control tail.
 * Input Parameters: prefix, kind
 * Return Value    : None.
 * Date            : 2026.11.09
 ******************************************************************************/
void SourceDocument::control(const QString &prefix, int kind) //20261109-0 add
{
    int type;
    int n;
    int m;
    int i;
    int j;
    QString name;

    SourceReader preview(bytes, m_position);
    u32 children;

    if (!preview.word(&children)) { reject(prefix, QStringLiteral("预览子图元计数被截断")); return; }
    if (children != u32(kind == 10 ? 3 : 2)) { //20261127-11 add
        // Factory projects also contain switches with two children. Preserve the actual preview group.
        readNativeGroupChildren(*this, prefix, 0);
    } else {
        if (count(prefix + QStringLiteral("children"), 3) != (kind == 10 ? 3 : 2)) {
            reject(prefix, QStringLiteral("控件子图形数量与已核实类型不符"));
            return;
        }
        type = read('i', prefix + QStringLiteral("rectangle.type")).toInt();
        if (type != 0x1000f) {
            reject(prefix, QStringLiteral("未知位按钮矩形子类型"));
            return;
        }
        fields(QByteArray("ddddcicciddibqii"), prefix + QStringLiteral("rectangle"));
        list(prefix + QStringLiteral("rectangle.labels"));
        read('i', prefix + QStringLiteral("rectangle.1c"));
        if (kind == 10) {
            type = read('i', prefix + QStringLiteral("pixmap.type")).toInt();
            if (type == 13) {
                fields(QByteArray("qdddddddbi"), prefix + QStringLiteral("pixmap"));
                list(prefix + QStringLiteral("pixmap.labels"));
                if (value(QStringLiteral("header.1")).toInt() > 114) { read('i', prefix + QStringLiteral("pixmap.1c")); }
            } else if (type == 0x1000f) { //20261109-8 add: The original no-image option replaces the cached pixmap child with a filled rectangle.
                fields(QByteArray("ddddcicciddibqii"), prefix + QStringLiteral("picture-rectangle"));
                list(prefix + QStringLiteral("picture-rectangle.labels"));
                read('i', prefix + QStringLiteral("picture-rectangle.1c"));
            } else {
                reject(prefix, QStringLiteral("未知位按钮图片子类型"));
                return;
            }
        }
        type = read('i', prefix + QStringLiteral("text.type")).toInt();
        if (type != 0x10016) {
            reject(prefix, QStringLiteral("未知位按钮文字子类型"));
            return;
        }
        fields(QByteArray("ddddq"), prefix + QStringLiteral("text.head"));
        read('q', prefix + QStringLiteral("font.family"));
        fields(QByteArray("di") + QByteArray(5, 'a') + QByteArray("saii"), prefix + QStringLiteral("font.tail"));
        fields(QByteArray("ccciibciqiddbi"), prefix + QStringLiteral("text.tail"));
        list(prefix + QStringLiteral("text.labels"));
        fields(QByteArray("bd"), prefix + QStringLiteral("text.end"));
        type = read('i', prefix + QStringLiteral("group.metadata-type")).toInt();
        read('q', prefix + QStringLiteral("group.metadata-name"));
        if (type == 100 || type == 101) {
            fields(QByteArray("iiii"), prefix + QStringLiteral("group.bounds"));
        }
        read('i', prefix + QStringLiteral("group.1c"));
    }
    commonControl(prefix); //20261127-11 change
    if (kind == 28) {
        fields(QByteArray("bbssiqssqqsqqsbbbissssssi"), prefix + QStringLiteral("static.head"));
        n = count(prefix + QStringLiteral("static.194"), 32);
        for (i = 0; i < n && error.isEmpty(); ++i) {
            fields(QByteArray("bbiqiibqibqqqqiii"), indexed(prefix + QStringLiteral("static.194"), i));
        }
        fields(QByteArray("ii"), prefix + QStringLiteral("static.tail"));
        return;
    }
    type = read('i', prefix + QStringLiteral("switch.mode")).toInt();
    if (value(QStringLiteral("header.1")).toInt() == 113 && type != 0) {
        reject(prefix, QStringLiteral("未核实的 V113 开关模式 %1").arg(type));
        return;
    }
    if (type < 0 || type > 5) { //20261110-0 change: Function buttons contain their own address-free system-operation union.
        reject(prefix, QStringLiteral("未知的原厂开关控件子类型"));
        return;
    }
    if (type == 0) {
        address(prefix + QStringLiteral("switch.12c"));
        fields(QByteArray("ibbi"), prefix + QStringLiteral("switch.144"));
    } else if (type == 1) { //20261109-8 change: Subtype four goes directly to macro and monitor fields.
        address(prefix + QStringLiteral("word.150"));
        fields(QByteArray("iidbddb"), prefix + QStringLiteral("word.16c"));
        if (value(prefix + QStringLiteral("word.16c.6")).toInt() != 0) {
            address(prefix + QStringLiteral("word.198"));
        }
        fields(QByteArray("ii"), prefix + QStringLiteral("word.18c"));
    } else if (type == 2) { //20261127-11 add
        fields("iqibibi", prefix + QStringLiteral("screen"));
    } else if (type == 5) {
        fields("ib", prefix + QStringLiteral("multi.head"));
        address(prefix + QStringLiteral("multi.address0"));
        address(prefix + QStringLiteral("multi.address1"));
        read('i', prefix + QStringLiteral("multi.operation"));
        n = count(prefix + QStringLiteral("multi.values"), 65535);
        for (i = 0; i < n && error.isEmpty(); ++i) {
            read('d', indexed(prefix + QStringLiteral("multi.value"), i));
        }
    } else if (type == 3) { //20261110-0 add: The original writer stores function/type, an opaque QString and two bytes, then an i32 key and QString text.
        fields(QByteArray("iiqbbiq"), prefix + QStringLiteral("function.1c8"));
    }
    fields(QByteArray("bbqqbq"), prefix + QStringLiteral("switch.22c"));
    address(prefix + QStringLiteral("switch.254"));
    fields(QByteArray("bibiii"), prefix + QStringLiteral("switch.248"));
    n = count(prefix + QStringLiteral("switch.278"));
    for (i = 0; i < n && error.isEmpty(); ++i) {
        read('d', indexed(prefix + QStringLiteral("switch.278"), i));
    }
    fields(QByteArray("iii"), prefix + QStringLiteral("switch.274"));
    n = count(prefix + QStringLiteral("switch.290"), (type == 4 || type == 5) ? 65535 : 2); //20261109-8 change: This is an allocation guard, not a claimed native UI maximum.
    for (i = 0; i < n && error.isEmpty(); ++i) {
        name = indexed(prefix + QStringLiteral("switch.290"), i);
        m = count(name, 32);
        for (j = 0; j < m && error.isEmpty(); ++j) {
            fields(QByteArray("cqiiq"), indexed(name, j));
        }
    }
    n = count(prefix + QStringLiteral("switch.294"), (type == 4 || type == 5) ? 65535 : 2); //20261109-8 change
    for (i = 0; i < n && error.isEmpty(); ++i) {
        fields(QByteArray("iqiic"), indexed(prefix + QStringLiteral("switch.294"), i));
    }
    fields(value(QStringLiteral("header.1")).toInt() == 113 ? QByteArray("biib") : QByteArray("biibbaabb"), prefix + QStringLiteral("switch.tail"));
}

/******************************************************************************
 * Function Name   : nativeStrokeTypes
 * Description     : Map the four Qt path-based drawing tools to the type code emitted by their V5.1 writers.
 * Input Parameters: None
 * Return Value    : The bidirectional editor-name to wire-type mapping.
 * Date            : 2026.11.27
 ******************************************************************************/
static const QMap<QString, int> &nativeStrokeTypes() //20261127-6 add
{
    static const QMap<QString, int> types = {{QStringLiteral("line"), 0x10025}, {QStringLiteral("polyline"), 0x10027},
                                              {QStringLiteral("freeline"), 0x10028}, {QStringLiteral("linecurve"), 0x1002a}};
    return types;
}

/******************************************************************************
 * Function Name   : nativeClosedGraphicTypes
 * Description     : Share the editable V5.1 closed-shape wire codes between flat reader and writer.
 * Input Parameters: None
 * Return Value    : Editor graphic name to native root type
 * Date            : 2026.11.27
 ******************************************************************************/
static const QMap<QString, int> &nativeClosedGraphicTypes() //20261127-6 add
{
    static const QMap<QString, int> types = {{QStringLiteral("rect"), 0x10023}, {QStringLiteral("ellipse"), 0x10024},
        {QStringLiteral("polygon"), 0x10026}, {QStringLiteral("roundrect"), 0x1002b}, {QStringLiteral("sector"), 0x1002c}};
    return types;
}

/******************************************************************************
 * Function Name   : SourceDocument::flatGraphic
 * Description     : Read a supported root graphics record up to the page-owned layer value.
 * Input Parameters: prefix, native type
 * Return Value    : None
 * Date            : 2026.11.27
 ******************************************************************************/
void SourceDocument::flatGraphic(const QString &prefix, int type) //20261127-6 add
{
    int count;
    int index;
    objectPrefixes.append(prefix);
    if (!nativeStrokeTypes().key(type).isEmpty()) //20261127-6 change: All four native writers use the same path and stroke envelope.
    {
        count = this->count(prefix + QStringLiteral("curve.elements"), 16384);
        for (index = 0; index < count && error.isEmpty(); ++index)
        {
            fields(QByteArray("idd"), indexed(prefix + QStringLiteral("curve.element"), index));
        }
        if (count > 0) { fields(QByteArray("ii"), prefix + QStringLiteral("curve.pathTail")); }
        fields(QByteArray("iicddbqiiii"), prefix + QStringLiteral("curve.style"));
        list(prefix + QStringLiteral("curve.labels"));
        fields(QByteArray("bi"), prefix + QStringLiteral("curve.touch"));
        address(prefix + QStringLiteral("curve.touchAddress"));
        fields(QByteArray("iibi"), prefix + QStringLiteral("curve.gate"));
        address(prefix + QStringLiteral("curve.gateAddress"));
        fields(QByteArray("bi"), prefix + QStringLiteral("curve.visibility"));
        address(prefix + QStringLiteral("curve.visibilityAddress"));
        fields(QByteArray("iii"), prefix + QStringLiteral("curve.end"));
        return;
    }
    if (!nativeClosedGraphicTypes().key(type).isEmpty()) //20261127-6 add
    {
        if (type == 0x10023)
        {
            fields("dddd", prefix + QStringLiteral("box.corners")); fields("ci", prefix + QStringLiteral("box.pen"));
            fields("cc", prefix + QStringLiteral("box.brush")); read('i', prefix + QStringLiteral("box.fill"));
            fields("dd", prefix + QStringLiteral("box.position")); read('i', prefix + QStringLiteral("box.line"));
            read('b', prefix + QStringLiteral("box.visible")); read('q', prefix + QStringLiteral("box.name"));
            fields("ii", prefix + QStringLiteral("box.metadata")); list(prefix + QStringLiteral("box.labels"));
        }
        else if (type == 0x10024)
        {
            fields("ci", prefix + QStringLiteral("box.pen")); fields("dddd", prefix + QStringLiteral("box.corners"));
            read('q', prefix + QStringLiteral("box.name")); read('i', prefix + QStringLiteral("box.metadata"));
            read('i', prefix + QStringLiteral("box.fill")); read('i', prefix + QStringLiteral("box.line")); read('d', prefix + QStringLiteral("box.rotation"));
            fields("cc", prefix + QStringLiteral("box.brush")); fields("ii", prefix + QStringLiteral("box.angles")); list(prefix + QStringLiteral("box.labels"));
            fields("dd", prefix + QStringLiteral("box.position")); read('b', prefix + QStringLiteral("box.visible"));
            read('i', prefix + QStringLiteral("box.itemId")); list(prefix + QStringLiteral("box.labelsAgain")); read('d', prefix + QStringLiteral("box.fillValue"));
        }
        else if (type == 0x1002b || type == 0x1002c)
        {
            // The cached Qt drawing path precedes the editable radius or arc parameters.
            count = this->count(prefix + QStringLiteral("box.cache"), 16384);
            for (index = 0; index < count && error.isEmpty(); ++index)
            {
                fields("idd", indexed(prefix + QStringLiteral("box.element"), index));
            }
            if (count) { fields("ii", prefix + QStringLiteral("box.cacheTail")); }
            fields(type == 0x1002b ? "dddd" : "dddddd", prefix + QStringLiteral("box.profile"));
            fields("ci", prefix + QStringLiteral("box.pen")); fields("cc", prefix + QStringLiteral("box.brush"));
            read('i', prefix + QStringLiteral("box.fill")); fields("dd", prefix + QStringLiteral("box.position"));
            read('i', prefix + QStringLiteral("box.line"));
            if (type == 0x1002c) { read('i', prefix + QStringLiteral("box.alpha")); }
            read('q', prefix + QStringLiteral("box.name")); read('b', prefix + QStringLiteral("box.visible"));
            read('i', prefix + QStringLiteral("box.itemId")); list(prefix + QStringLiteral("box.labels"));
        }
        else
        {
            read('q', prefix + QStringLiteral("box.name"));
            count = this->count(prefix + QStringLiteral("box.points"), 4096);
            for (index = 0; index < count && error.isEmpty(); ++index)
            {
                fields("dd", indexed(prefix + QStringLiteral("box.point"), index));
            }
            read('i', prefix + QStringLiteral("box.alpha")); read('i', prefix + QStringLiteral("box.line"));
            read('i', prefix + QStringLiteral("box.pen.1")); read('c', prefix + QStringLiteral("box.pen.0"));
            fields("cc", prefix + QStringLiteral("box.brush")); read('i', prefix + QStringLiteral("box.fill"));
            fields("dd", prefix + QStringLiteral("box.position")); read('b', prefix + QStringLiteral("box.visible"));
            read('i', prefix + QStringLiteral("box.itemId")); list(prefix + QStringLiteral("box.labels"));
        }
        fields("bi", prefix + QStringLiteral("box.touch")); address(prefix + QStringLiteral("box.touchAddress"));
        fields("iibi", prefix + QStringLiteral("box.gate")); address(prefix + QStringLiteral("box.gateAddress"));
        fields("bi", prefix + QStringLiteral("box.visibility")); address(prefix + QStringLiteral("box.visibilityAddress"));
        fields("iii", prefix + QStringLiteral("box.end"));
        return;
    }
}

/******************************************************************************
 * Function Name   : SourceDocument::page
 * Description     : Traverse one native page and reject every unimplemented top-level control.
 * Input Parameters: pagePrefix
 * Return Value    : None.
 * Date            : 2026.11.09
 ******************************************************************************/
void SourceDocument::page(const QString &pagePrefix) //20261110-5 change
{
    int n;
    int i;
    int type;
    QString name;

    const bool legacy = value(QStringLiteral("header.1")).toInt() == 113; //20261128-1 add: Preserve stable field names across the original page-writer version branches.
    if (legacy) {
        fields("ddddcciiq", pagePrefix + QStringLiteral(".head"));
        fields("bbiiaqqb", pagePrefix + QStringLiteral(".head"), 13);
    } else {
        fields(QByteArray("ddddcciiqiiaqbbiiaqqb"), pagePrefix + QStringLiteral(".head"));
    }
    n = count(pagePrefix + QStringLiteral(".94"));
    for (i = 0; i < n && error.isEmpty(); ++i) {
        name = indexed(pagePrefix + QStringLiteral(".94"), i);
        address(name + QStringLiteral(".address"));
        fields(QByteArray("biiiqqs"), name + QStringLiteral(".tail")); //20261127-11 change: Native page writer 0xa61b86..0xa61cd4 emits three int32 fields.
    }
    fields(legacy ? QByteArray("bbiii") : QByteArray("bbiiibbbbqqqqi"), pagePrefix + QStringLiteral(".tail"));
    n = count(pagePrefix + QStringLiteral(".objects"), 1024);
    for (i = 0; i < n && error.isEmpty(); ++i) {
        name = indexed(pagePrefix == QStringLiteral("page") ? QStringLiteral("object") : pagePrefix + QStringLiteral(".object"), i) + QStringLiteral(".");
        read('b', name + QStringLiteral("movable"));
        type = read('i', name + QStringLiteral("type")).toInt();
        if (legacy && type != 10 && type != 12 && type != 28) {
            reject(name, QStringLiteral("未核实的 V113 顶层元件类型 %1").arg(type));
            return;
        }
        if (isImageDisplayType(type)) { //20261127-14 add
            objectPrefixes.append(name);
            readNativeImageDisplay(*this, name, type);
            read('d', name + QStringLiteral("z"));
            continue;
        }
        if (type == 12 || type == 16 || type == 17) { //20261127-13 add
            objectPrefixes.append(name);
            readNativeDataDisplay(*this, name, type);
            read('d', name + QStringLiteral("z"));
            continue;
        }
        if (type == 36) //20261127-9 add
        {
            objectPrefixes.append(name);
            readTableFields(*this, name);
            read('d', name + QStringLiteral("z"));
            continue;
        }
        if (!nativeStrokeTypes().key(type).isEmpty() || !nativeClosedGraphicTypes().key(type).isEmpty()) //20261127-6 change
        {
            flatGraphic(name, type);
            read('d', name + QStringLiteral("z"));
            continue;
        }
        if (retainedContainer(type)) { //20261127-11 add
            objectPrefixes.append(name);
            readRetainedRecord(*this, name, type);
            read('d', name + QStringLiteral("z"));
            continue;
        }
        if (type != 10 && type != 28) {
            reject(name, QStringLiteral("尚未恢复的原生控件类型 %1").arg(type));
            return;
        }
        objectPrefixes.append(name);
        control(name, type);
        read('d', name + QStringLiteral("z"));
    }
}

/******************************************************************************
 * Function Name   : SourceDocument::history
 * Description     : Traverse saved macro source, compiled caches and address history records.
 * Input Parameters: None
 * Return Value    : None.
 * Date            : 2026.11.09
 ******************************************************************************/
void SourceDocument::history() //20261109-0 add
{
    int n;
    int m;
    int i;
    int j;
    QString name;
    QString child;

    n = count(QStringLiteral("history.1e4"), 200);
    for (i = 0; i < n && error.isEmpty(); ++i) {
        name = indexed(QStringLiteral("history.1e4"), i);
        read('q', name + QStringLiteral(".source"));
        list(name + QStringLiteral(".8"));
        fields(QByteArray("bqb"), name + QStringLiteral(".head"));
        read('x', name + QStringLiteral(".code"));
        m = count(name + QStringLiteral(".c"));
        for (j = 0; j < m && error.isEmpty(); ++j) {
            child = indexed(name + QStringLiteral(".c"), j);
            address(child + QStringLiteral(".address"));
            fields(QByteArray("iiqi"), child + QStringLiteral(".tail"));
        }
    }
    n = count(QStringLiteral("history.1981f8"));
    for (i = 0; i < n && error.isEmpty(); ++i) {
        name = indexed(QStringLiteral("history.1981f8"), i);
        address(name + QStringLiteral(".address"));
        fields(QByteArray("iiqi"), name + QStringLiteral(".tail"));
    }
}

/******************************************************************************
 * Function Name   : SourceDocument::parse
 * Description     : Validate recovered version-122 page boundaries without enabling multi-page semantic edits.
 * Input Parameters: None
 * Return Value    : True only after every byte and supported control has been traversed.
 * Date            : 2026.11.09
 ******************************************************************************/
bool SourceDocument::parse() //20261109-0 add
{
    NativeProjectEnvelope envelope;
    int n;
    int i;

    if (!inspectNativeProjectEnvelope(bytes, &envelope, &error)) {
        return false;
    }
    fields(QByteArray("qiq"), QStringLiteral("header"));
    system();
    configuration();
    n = count(QStringLiteral("project.pages"), 200);
    if (n < 1) { //20261110-5 change: Multi-page typed inspection stays separate from semantic import capability.
        reject(QStringLiteral("project.pages"), QStringLiteral("页面集合不能为空"));
    }
    for (i = 0; i < n && error.isEmpty(); ++i) {
        page(i == 0 ? QStringLiteral("page") : indexed(QStringLiteral("page"), i));
    }
    //20261127-11 add: V5.1 writer 0x4b0378 / 0x4b05d1 selects the extra page from the saved flag and nonempty name.
    if (error.isEmpty() && value(QStringLiteral("header.1")).toInt() > 101 &&
        value(QStringLiteral("system.tail.0")).toInt() != 0 &&
        !value(QStringLiteral("system.tail.1")).toString().isEmpty()) {
        page(QStringLiteral("startup"));
    }
    history();
    read('i', QStringLiteral("trailer.param3"));
    fields(QByteArray(12, 'q') + QByteArray("cciqbbi"), QStringLiteral("trailer.settings"));
    n = count(QStringLiteral("trailer.page-map"), 200);
    for (i = 0; i < n && error.isEmpty(); ++i) {
        fields(QByteArray("ii"), indexed(QStringLiteral("trailer.page-map"), i));
    }
    if (error.isEmpty() && m_position != bytes.size()) {
        reject(QStringLiteral("file-end"), QStringLiteral("存在未解析的原生记录或尾部数据"));
    }
    return error.isEmpty();
}

/******************************************************************************
 * Function Name   : sourceNumberType
 * Description     : Translate the five recovered native numeric type codes to editor indices.
 * Input Parameters: nativeType
 * Return Value    : Editor index, or minus one for an unknown native type.
 * Date            : 2026.11.09
 ******************************************************************************/
int sourceNumberType(int nativeType) //20261109-0 add
{
    const int types[5] = {4, 5, 2, 3, 8};
    int i;

    for (i = 0; i < 5; ++i) {
        if (nativeType == types[i]) {
            return i;
        }
    }
    return -1;
}

/******************************************************************************
 * Function Name   : sourceWordNumberType
 * Description     : Translate the word-button numeric enum independently of permission conditions.
 * Input Parameters: nativeType
 * Return Value    : Editor index, or minus one for an unsupported native value.
 * Date            : 2026.11.09
 ******************************************************************************/
int sourceWordNumberType(int nativeType) //20261109-6 add
{
    // The subtype-one writer copies the UI enum directly; its width branch uses 1/3/5/6 for two words.
    return nativeType >= 0 && nativeType < 7 ? nativeType : -1;
}

/******************************************************************************
 * Function Name   : canonicalSourceAddress
 * Description     : Normalize decimal local address text while keeping original bytes in the snapshot.
 * Input Parameters: text
 * Return Value    : Canonical local text, or the original text for unsupported external syntax.
 * Date            : 2026.11.09
 ******************************************************************************/
QString canonicalSourceAddress(const QString &text) //20261109-0 add
{
    QRegularExpression expression(QStringLiteral("^(LB|LW)([0-9]+)$"));
    QRegularExpressionMatch match;
    bool ok;
    u32 number;

    match = expression.match(text);
    if (!match.hasMatch()) {
        return text;
    }
    number = match.captured(2).toUInt(&ok);
    if (!ok) {
        return text;
    }
    return match.captured(1) + QString::number(number);
}

/******************************************************************************
 * Function Name   : sourceCondition
 * Description     : Restore touch or visibility conditions from verified common-object offsets.
 * Input Parameters: document, prefix, touch, warnings
 * Return Value    : Editable access condition with native level indices translated to display levels.
 * Date            : 2026.11.09
 ******************************************************************************/
StaticTextProperties sourceCondition(const SourceDocument &document, const QString &prefix, bool touch,
                                      QStringList *warnings) //20261109-0 add
{
    StaticTextProperties result;
    QString gate;
    QString bitAddress;
    QString bitState;
    QString level;
    QString wordAddress;
    QString numeric;
    QString numberType;
    int flags;
    int raw;

    gate = prefix + (touch ? QStringLiteral("common.touch") : QStringLiteral("common.visibility"));
    bitAddress = prefix + (touch ? QStringLiteral("common.40.0") : QStringLiteral("common.90.0"));
    bitState = prefix + (touch ? QStringLiteral("common.58.0") : QStringLiteral("common.a8.0"));
    level = prefix + (touch ? QStringLiteral("common.58.1") : QStringLiteral("common.a8.1"));
    numberType = prefix + (touch ? QStringLiteral("common.a8.2") : QStringLiteral("common.78.3"));
    wordAddress = prefix + (touch ? QStringLiteral("common.60.0") : QStringLiteral("common.b0.0"));
    numeric = prefix + (touch ? QStringLiteral("common.78") : QStringLiteral("common.c8"));
    flags = document.value(gate + QStringLiteral(".1")).toInt();
    result.visibilityEnabled = document.value(gate + QStringLiteral(".0")).toInt() != 0;
    result.bitEnabled = (flags & 4) != 0;
    result.levelEnabled = (flags & 1) != 0;
    result.wordEnabled = (flags & 2) != 0;
    result.bitAddress = canonicalSourceAddress(document.value(bitAddress).toString());
    result.bitState = document.value(bitState).toInt() != 0;
    result.minimumLevel = document.value(level).toInt() + 1;
    result.wordAddress = canonicalSourceAddress(document.value(wordAddress).toString());
    result.dataType = sourceNumberType(document.value(numberType).toInt());
    if ((!result.visibilityEnabled || !result.wordEnabled) && result.dataType < 0) {
        raw = document.value(numberType).toInt();
        result.dataType = 0;
        if (raw != 0) {
            warnings->append(QStringLiteral("%1 的未启用数值类型含原厂脏值 %2；草稿显示默认类型，原始字节保留。")
                                 .arg(numeric).arg(raw));
        }
    }
    result.compareValue = document.value(numeric + QStringLiteral(".1")).toString();
    result.tolerance = document.value(numeric + QStringLiteral(".2")).toString();
    result.comparison = document.value(numeric + QStringLiteral(".0")).toInt();
    if ((!result.visibilityEnabled || !result.wordEnabled) && (result.comparison < 0 || result.comparison > 5)) {
        warnings->append(QStringLiteral("%1 的未启用比较符含原厂脏值 %2；草稿显示默认比较符，原始字节保留。")
                             .arg(gate).arg(result.comparison));
        result.comparison = 0;
    }
    if ((!result.visibilityEnabled || !result.levelEnabled) && (result.minimumLevel < 1 || result.minimumLevel > 8)) {
        warnings->append(QStringLiteral("%1 的未启用权限等级含原厂脏值 %2；草稿显示等级 1，原始字节保留。")
                             .arg(gate).arg(result.minimumLevel - 1));
        result.minimumLevel = 1;
    }
    raw = document.value(bitState).toInt();
    if (raw != 0 && raw != 1) {
        if (result.visibilityEnabled && result.bitEnabled) {
            result.comparison = -1;
        } else {
            warnings->append(QStringLiteral("%1 的未启用位状态含原厂脏值 %2；草稿显示默认状态，原始字节保留。")
                                 .arg(gate).arg(raw));
            result.bitState = true;
        }
    }
    if ((flags & ~7) != 0) {
        result.comparison = -1; // Force validation to reject unsupported condition flags instead of discarding them.
    }
    if (result.compareValue.isEmpty()) {
        result.compareValue = QStringLiteral("0");
    }
    if (result.tolerance.isEmpty()) {
        result.tolerance = QStringLiteral("0");
    }
    return result;
}

#include "native_startup_canvas.cpp.inc" //20261128-5 add

/******************************************************************************
 * Function Name   : modelSourceAddress
 * Description     : Restore local addresses or the independently observed default COM1 Modbus binding.
 * Input Parameters: document, name, text, external, error
 * Return Value    : True for a verified address-to-connection mapping.
 * Date            : 2026.11.09
 ******************************************************************************/
bool modelSourceAddress(const SourceDocument &document, const QString &name, QString *text,
                          bool *external, QString *error) //20261109-0 add
{
    QString family;
    QString numberText;
    QStringList families;
    u32 number;
    bool ok;

    if (document.value(name + QStringLiteral(".1")).toInt() == 0) {
        *text = canonicalSourceAddress(document.value(name + QStringLiteral(".0")).toString());
        return true;
    }
    family = document.value(name + QStringLiteral(".5")).toString();
    numberText = document.value(name + QStringLiteral(".4")).toString();
    families = QStringList{QStringLiteral("0x"), QStringLiteral("1x"), QStringLiteral("3x_bit"), QStringLiteral("4x_bit"),
                           QStringLiteral("6x_bit"), QStringLiteral("10x_bit"), QStringLiteral("3x"), QStringLiteral("4x"),
                           QStringLiteral("3x_dw"), QStringLiteral("4x_dw"), QStringLiteral("6x"), QStringLiteral("10x")};
    number = numberText.toUInt(&ok, 10);
    if (document.value(name + QStringLiteral(".8")).toString() == QStringLiteral("Mitsubishi_Fx3U")) { //20261128-5 add
        if (!ok || numberText != QString::number(number) || family != QStringLiteral("D") ||
            document.value(name + QStringLiteral(".0")).toString() != QStringLiteral("[Mitsubishi_Fx3U]D") + numberText ||
            document.value(name + QStringLiteral(".1")).toInt() != 1 || document.value(name + QStringLiteral(".2")).toInt() != 7 ||
            document.value(name + QStringLiteral(".3")).toInt() != 0 || document.value(name + QStringLiteral(".6")).toInt() != 1 ||
            document.value(name + QStringLiteral(".7")).toInt() != 1 || !hasFactoryFxClockConnection(document)) {
            return fail(error, QStringLiteral("FX3U D 地址与原厂连接或站号不一致：%1。").arg(name));
        }
        *text = QStringLiteral("@com1:D") + numberText;
        *external = true;
        return true;
    }
    if (document.value(name + QStringLiteral(".1")).toInt() != 1 ||
        document.value(name + QStringLiteral(".8")).toString() != QStringLiteral("Modbus_RTU") ||
        !families.contains(family) || !ok || !nativeProjectUsesSupportedDeviceDefaults(document.bytes, error)) {
        return fail(error, QStringLiteral("尚未核实原生源外部地址的协议连接绑定：%1。").arg(name));
    }
    *text = QStringLiteral("@com1:") + family + QString::number(number);
    *external = true;
    return true;
}

/******************************************************************************
 * Function Name   : sourceLineCurve
 * Description     : Decode independent native line/cubic subpaths and preserve editor handle roles.
 * Input Parameters: document, object prefix, index, output object, error
 * Return Value    : True for a path producible by the native drawing tool.
 * Date            : 2026.11.25
 ******************************************************************************/
static bool sourceLineCurve(const SourceDocument &document, const QString &prefix, int index,
                            HmiObject *output, QString *error) //20261125-85 add
{
    HmiObject object;
    const QString style = prefix + QStringLiteral("curve.style.");
    const int count = document.value(prefix + QStringLiteral("curve.elements.count")).toInt();
    const QPointF offset(document.value(style + QStringLiteral("3")).toDouble(), document.value(style + QStringLiteral("4")).toDouble());
    QVector<QPointF> vertices;
    QVector<QPointF> elements;
    QVector<int> tags;
    int element;
    QString field;
    QRect bounds;
    double left, top, right, bottom;
    QColor color = document.value(style + QStringLiteral("2")).value<QColor>();

    object.type = nativeStrokeTypes().key(document.value(prefix + QStringLiteral("type")).toInt()); //20261127-6 change
    object.id = QStringLiteral("native-%1-%2").arg(object.type).arg(index);
    object.name = document.value(style + QStringLiteral("6")).toString();
    if (object.name.isEmpty()) { object.name = graphicName(object.type) + QString::number(index + 1); }
    object.graphic.alpha = document.value(style + QStringLiteral("0")).toInt();
    object.graphic.lineWidth = qMax(1, document.value(style + QStringLiteral("1")).toInt());
    object.graphic.lineStyle = document.value(style + QStringLiteral("7")).toInt();
    object.graphic.endArrow = document.value(style + QStringLiteral("8")).toInt();
    object.graphic.endCap = document.value(style + QStringLiteral("9")).toInt();
    if (color.alpha() != object.graphic.alpha || !document.value(style + QStringLiteral("5")).toBool() ||
        document.value(prefix + QStringLiteral("curve.touch.0")).toBool() || document.value(prefix + QStringLiteral("curve.gate.2")).toBool() ||
        document.value(prefix + QStringLiteral("curve.visibility.0")).toBool())
    {
        return fail(error, QStringLiteral("曲线含未支持的显示条件或颜色数据。"));
    }
    color.setAlpha(255);
    object.graphic.lineColor = color;
    for (element = 0; element < count; ++element)
    {
        field = SourceDocument::indexed(prefix + QStringLiteral("curve.element"), element) + QStringLiteral(".");
        tags.append(document.value(field + QStringLiteral("0")).toInt());
        elements.append(QPointF(document.value(field + QStringLiteral("1")).toDouble(), document.value(field + QStringLiteral("2")).toDouble()) + offset);
    }
    if (object.graphic.endArrow != 0)
    {
        // Qt serializes the arrow as a final independent decoration after the editable path.
        element = tags.lastIndexOf(0);
        if (element <= 0) { return fail(error, QStringLiteral("曲线末端形状缺少独立路径。")); }
        tags.resize(element);
        elements.resize(element);
    }
    if (count == 0 && (object.type == QStringLiteral("freeline") || object.type == QStringLiteral("polyline"))) //20261128-4 add
    {
        // The unfinished native path has no vertex. Keep the item offset as its editable anchor.
        if (!std::isfinite(offset.x()) || !std::isfinite(offset.y()) || std::abs(offset.x()) > 32768 || std::abs(offset.y()) > 32768)
        { return fail(error, QStringLiteral("空绘图路径的坐标超出可编辑范围。")); }
        object.geometry = QRect(int(std::floor(offset.x())), int(std::floor(offset.y())), 1, 1);
        object.subpixelOffset = offset - QPointF(object.geometry.topLeft());
        object.graphic.points.clear();
        object.graphic.nativeDrawingDraft = true;
        if (!object.graphic.validate(object.type, error)) { return false; }

        *output = object;
        return true;
    }
    if (object.type != QStringLiteral("linecurve")) //20261127-6 add: Native polylines have a single MoveTo followed by consecutive LineTo vertices.
    {
        if (tags.isEmpty() || tags.first() != 0 ||
            !std::all_of(tags.cbegin() + 1, tags.cend(), [](int tag) { return tag == 1; }))
        { return fail(error, QStringLiteral("线图元含多个子路径、空路径或未知顶点。")); }
        vertices = elements;
    }
    // V5.1 can flatten a cubic on reopen to one MoveTo followed by a continuous run of LineTo samples.
    // Keep those actual vertices and retain the serialized cache when the geometry has not been edited.
    else if (tags.size() > 1 && tags.first() == 0 && object.graphic.endArrow == 0 &&
             std::all_of(tags.cbegin() + 1, tags.cend(), [](int tag) { return tag == 1; })) //20261128-38 add
    {
        vertices = elements;
    }
    for (element = vertices.isEmpty() ? 0 : tags.size(); object.type == QStringLiteral("linecurve") && element < tags.size();)
    {
        if (tags[element] != 0 || element + 1 >= tags.size() || (!vertices.isEmpty() && vertices.last() != elements[element]))
        { return fail(error, QStringLiteral("曲线含非连续或未识别的路径子段。")); }
        if (vertices.isEmpty()) { vertices.append(elements[element]); }
        ++element;
        if (tags[element] == 1) { vertices.append(elements[element++]); }
        else if (tags[element] == 2 && element + 2 < tags.size() && tags[element + 1] == 3 && tags[element + 2] == 3 &&
                 elements[element] == vertices.last())
        {
            object.graphic.curveControls.append(vertices.size());
            vertices.append(elements[element + 1]);
            vertices.append(elements[element + 2]);
            element += 3;
        }
        else { return fail(error, QStringLiteral("曲线控制点序列不符合原厂绘图工具。")); }
    }
    if (vertices.size() < 2 || vertices.size() > 4096) { return fail(error, QStringLiteral("曲线顶点数量无效。")); }
    left = right = vertices.first().x(); top = bottom = vertices.first().y();
    for (const QPointF &point : vertices)
    {
        if (!std::isfinite(point.x()) || !std::isfinite(point.y()) || std::abs(point.x()) > 32768 || std::abs(point.y()) > 32768)
        { return fail(error, QStringLiteral("曲线超出可编辑坐标范围。")); }
        left = qMin(left, point.x()); right = qMax(right, point.x());
        top = qMin(top, point.y()); bottom = qMax(bottom, point.y());
    }
    bounds = QRect(int(std::floor(left)), int(std::floor(top)), qMax(1, int(std::ceil(right) - std::floor(left))),
                   qMax(1, int(std::ceil(bottom) - std::floor(top))));
    object.geometry = bounds;
    object.graphic.points.clear();
    for (const QPointF &point : vertices)
    { object.graphic.points.append(QPointF((point.x() - bounds.x()) / bounds.width(), (point.y() - bounds.y()) / bounds.height())); }
    if (!object.graphic.validate(object.type, error)) { return false; }
    object.layer = document.value(prefix + QStringLiteral("z")).toDouble();
    *output = object;
    return true;
}

/******************************************************************************
 * Function Name   : sourceProfileGeometry
 * Description     : Check the stored Qt path against the editable rounded rectangle or fixed-angle circular sector.
 * Input Parameters: document, box field prefix, destination object, error
 * Return Value    : True when the editor can reproduce the native path.
 * Date            : 2026.11.27
 ******************************************************************************/
static bool sourceProfileGeometry(const SourceDocument &document, const QString &box, HmiObject *object, QString *error) //20261127-6 add
{
    const bool rounded = object->type == QStringLiteral("roundrect");
    const auto parameter = [&](int i) { return document.value(box + QStringLiteral("profile.") + QString::number(i)).toDouble(); };
    const QRectF rect = rounded ? QRectF(0, 0, parameter(0), parameter(1)) : QRectF(parameter(0), parameter(1), parameter(2), parameter(3));
    const QPointF origin = rect.topLeft() + QPointF(document.value(box + QStringLiteral("position.0")).toDouble(),
                                                   document.value(box + QStringLiteral("position.1")).toDouble());
    const int count = document.value(box + QStringLiteral("cache.count")).toInt();
    QPainterPath expected;
    QString field;
    double x, y;
    int i;

    if (!std::isfinite(origin.x()) || !std::isfinite(origin.y()) || std::abs(origin.x()) > 32768 || std::abs(origin.y()) > 32768 ||
        !std::isfinite(rect.width()) || !std::isfinite(rect.height()) || rect.width() < 0.99999999 || rect.height() < 0.99999999 ||
        rect.width() > 32768 || rect.height() > 32768 ||
        std::abs(rect.width() - std::round(rect.width())) > 1e-8 || std::abs(rect.height() - std::round(rect.height())) > 1e-8)
    {
        return fail(error, QStringLiteral("圆角矩形或扇形的原厂尺寸无法映射到整像素编辑范围。"));
    }
    if (rounded)
    {
        if (!(parameter(2) >= 0 && parameter(2) <= 99 && parameter(3) >= 0 && parameter(3) <= 99) ||
            std::trunc(parameter(2)) != parameter(2) || std::trunc(parameter(3)) != parameter(3))
        { return fail(error, QStringLiteral("原厂圆角半径超出可编辑范围。")); }
        object->graphic.radiusX = int(parameter(2)); object->graphic.radiusY = int(parameter(3));
    }
    else if (rect.width() != rect.height() || parameter(4) != 45 || parameter(5) != 90)
    {
        return fail(error, QStringLiteral("当前可编辑的原厂扇形为圆形包围框、起始角 45 度、跨度 90 度。"));
    }
    expected = graphicPath(object->type, rect, object->graphic);
    if (count != expected.elementCount() || document.value(box + QStringLiteral("cacheTail.0")).toInt() != 0 ||
        document.value(box + QStringLiteral("cacheTail.1")).toInt() != 0)
    { return fail(error, QStringLiteral("原厂缓存路径的拓扑与图形属性不一致。")); }
    for (i = 0; i < count; ++i)
    {
        const QPainterPath::Element element = expected.elementAt(i);
        field = SourceDocument::indexed(box + QStringLiteral("element"), i);
        x = document.value(field + QStringLiteral(".1")).toDouble(); y = document.value(field + QStringLiteral(".2")).toDouble();
        // Qt4 and Qt6 differ by a few double ULPs in cubic subdivision on the measured files.
        if (document.value(field + QStringLiteral(".0")).toInt() != int(element.type) || !std::isfinite(x) || !std::isfinite(y) ||
            std::abs(element.x - x) > 1e-8 || std::abs(element.y - y) > 1e-8)
        { return fail(error, QStringLiteral("原厂缓存路径和可编辑图形的顶点或曲线不一致。")); }
    }
    object->geometry = QRect(int(std::floor(origin.x())), int(std::floor(origin.y())), qRound(rect.width()), qRound(rect.height()));
    object->subpixelOffset = origin - object->geometry.topLeft();
    return true;
}

/******************************************************************************
 * Function Name   : sourceBoxGraphic
 * Description     : Decode the editable extent and matched brush/pen opacity of a V5.1 closed primitive.
 * Input Parameters: document, prefix, index, output, error
 * Return Value    : True for an editable rectangle, full ellipse or closed polygon.
 * Date            : 2026.11.27
 ******************************************************************************/
static bool sourceBoxGraphic(const SourceDocument &document, const QString &prefix, int index,
                             HmiObject *output, QString *error) //20261127-6 add
{
    HmiObject object;
    const QString box = prefix + QStringLiteral("box.");
    const int wireType = document.value(prefix + QStringLiteral("type")).toInt();
    const bool ellipse = wireType == 0x10024;
    const bool polygon = wireType == 0x10026;
    const bool profile = wireType == 0x1002b || wireType == 0x1002c;
    const double x1 = document.value(box + QStringLiteral("corners.0")).toDouble();
    const double y1 = document.value(box + QStringLiteral("corners.1")).toDouble();
    const double width = document.value(box + QStringLiteral("corners.2")).toDouble() - x1;
    const double height = document.value(box + QStringLiteral("corners.3")).toDouble() - y1;
    const double x = x1 + document.value(box + QStringLiteral("position.0")).toDouble();
    const double y = y1 + document.value(box + QStringLiteral("position.1")).toDouble();
    QColor pen = document.value(box + QStringLiteral("pen.0")).value<QColor>();
    QColor back = document.value(box + QStringLiteral("brush.0")).value<QColor>();
    QColor front = document.value(box + QStringLiteral("brush.1")).value<QColor>();

    QPointF point, offset(document.value(box + QStringLiteral("position.0")).toDouble(), document.value(box + QStringLiteral("position.1")).toDouble());
    QVector<QPointF> points;
    double left, top, right, bottom;
    QString field;
    int count = document.value(box + QStringLiteral("points.count")).toInt();
    int i;

    if (!polygon && !profile && (!std::isfinite(x) || !std::isfinite(y) || std::abs(x) > 32768 || std::abs(y) > 32768 ||
        !std::isfinite(width) || !std::isfinite(height) || width < 1 || height < 1 || width > 32768 || height > 32768 ||
        std::trunc(width) != width || std::trunc(height) != height))
    {
        return fail(error, QStringLiteral("矩形或椭圆的原厂边长、坐标超出可编辑范围。"));
    }
    if (!document.value(box + QStringLiteral("visible")).toBool() || document.value(box + QStringLiteral("touch.0")).toBool() ||
        document.value(box + QStringLiteral("gate.2")).toBool() || document.value(box + QStringLiteral("visibility.0")).toBool() ||
        (ellipse && (document.value(box + QStringLiteral("rotation")).toDouble() != 0 || document.value(box + QStringLiteral("angles.0")).toInt() != 360 ||
                     document.value(box + QStringLiteral("angles.1")).toInt() != 0)) ||
        !pen.isValid() || !back.isValid() || !front.isValid() ||
        pen.alpha() != back.alpha() || pen.alpha() != front.alpha() ||
        ((polygon || wireType == 0x1002c) && pen.alpha() != document.value(box + QStringLiteral("alpha")).toInt()))
    {
        return fail(error, QStringLiteral("原厂图形含独立透明度、旋转、局部弧段或显示条件，无法无损映射到编辑属性。"));
    }
    object.type = polygon ? QStringLiteral("polygon") : ellipse ? QStringLiteral("ellipse") : QStringLiteral("rect");
    if (profile) { object.type = wireType == 0x1002b ? QStringLiteral("roundrect") : QStringLiteral("sector"); }
    object.id = QStringLiteral("native-%1-%2").arg(object.type).arg(index);
    object.name = document.value(box + QStringLiteral("name")).toString();
    if (object.name.isEmpty()) { object.name = graphicName(object.type) + QString::number(index + 1); }
    if (profile)
    {
        if (!sourceProfileGeometry(document, box, &object, error)) { return false; }
    }
    else if (polygon)
    {
        if (count < 1) { return fail(error, QStringLiteral("多边形的原厂记录没有顶点。")); }
        object.graphic.nativeDrawingDraft = count < 3; //20261128-4 change: One point is invisible; two points retain a stroked edge.
        for (i = 0; i < count; ++i)
        {
            field = SourceDocument::indexed(box + QStringLiteral("point"), i);
            point = QPointF(document.value(field + QStringLiteral(".0")).toDouble(), document.value(field + QStringLiteral(".1")).toDouble()) + offset;
            if (!std::isfinite(point.x()) || !std::isfinite(point.y()) || std::abs(point.x()) > 32768 || std::abs(point.y()) > 32768)
            { return fail(error, QStringLiteral("多边形顶点超出可编辑坐标范围。")); }
            points.append(point);
        }
        left = right = points.first().x(); top = bottom = points.first().y();
        for (const QPointF &vertex : points)
        {
            left = qMin(left, vertex.x()); right = qMax(right, vertex.x());
            top = qMin(top, vertex.y()); bottom = qMax(bottom, vertex.y());
        }
        object.geometry = QRect(int(std::floor(left)), int(std::floor(top)), qMax(1, int(std::ceil(right - left))), qMax(1, int(std::ceil(bottom - top))));
        object.subpixelOffset = QPointF(left - object.geometry.x(), top - object.geometry.y());
        object.graphic.points.clear();
        for (const QPointF &vertex : points)
        { object.graphic.points.append(QPointF((vertex.x()-left)/object.geometry.width(), (vertex.y()-top)/object.geometry.height())); }
    }
    else
    {
        object.geometry = QRect(int(std::floor(x)), int(std::floor(y)), int(width), int(height));
        object.subpixelOffset = QPointF(x - object.geometry.x(), y - object.geometry.y());
    }
    object.graphic.lineWidth = document.value(box + QStringLiteral("pen.1")).toInt();
    if (object.graphic.lineWidth == 0) { object.graphic.lineWidth = 1; } // Qt4 uses a cosmetic pen for default width.
    object.graphic.alpha = pen.alpha(); pen.setAlpha(255); back.setAlpha(255); front.setAlpha(255);
    object.graphic.lineColor = pen; object.graphic.background = back; object.graphic.foreground = front;
    object.graphic.fillStyle = document.value(box + QStringLiteral("fill")).toInt(); object.graphic.lineStyle = document.value(box + QStringLiteral("line")).toInt();
    if (!object.graphic.validate(object.type, error)) { return false; }
    object.layer = document.value(prefix + QStringLiteral("z")).toDouble();
    *output = object;
    return true;
}

/******************************************************************************
 * Function Name   : sourceStaticText
 * Description     : Restore static-text languages only when their shared appearance is fully representable.
 * Input Parameters: document, prefix, index, languages, object, warnings, external, error
 * Return Value    : True for a representable native static-text control.
 * Date            : 2026.11.09
 ******************************************************************************/
bool sourceStaticText(const SourceDocument &document, const QString &prefix, int index, const QStringList &languages,
                        HmiObject *object, QStringList *warnings, bool *external, QString *error) //20261109-0 add
{
    HmiObject result;
    StaticTextProperties properties;
    QString row;
    double x;
    double y;
    double width;
    double height;
    int flags;
    int language;
    int field;
    int alignmentCode; //20261128-10 add
    QString other;
    const int styleFields[13] = {0, 1, 3, 5, 6, 7, 9, 12, 13, 14, 15, 16, 8};

    if (document.value(prefix + QStringLiteral("static.194.count")).toInt() != languages.size()) {
        return fail(error, QStringLiteral("原生静态文本语言记录数量与工程语言注册表不对应。"));
    }
    row = SourceDocument::indexed(prefix + QStringLiteral("static.194"), 0);
    result.id = QStringLiteral("native-text-%1").arg(index);
    result.type = QStringLiteral("text");
    result.name = document.value(prefix + QStringLiteral("group.metadata-name")).toString();
    if (result.name.isEmpty()) {
        result.name = QStringLiteral("静态文本%1").arg(index + 1);
    }
    x = document.value(prefix + QStringLiteral("rectangle.0")).toDouble() + document.value(prefix + QStringLiteral("rectangle.9")).toDouble();
    y = document.value(prefix + QStringLiteral("rectangle.1")).toDouble() + document.value(prefix + QStringLiteral("rectangle.10")).toDouble();
    width = document.value(prefix + QStringLiteral("text.head.2")).toDouble();
    height = document.value(prefix + QStringLiteral("text.head.3")).toDouble();
    if (std::abs(x) > 32768 || std::abs(y) > 32768 || width < 1 || width > 4096 || height < 1 || height > 4096) {
        return fail(error, QStringLiteral("原生静态文本几何数据无法表示。"));
    }
    result.geometry = QRect(int(x), int(y), qRound(width), qRound(height)); //20261125-83 change: Retain the native double scene position.
    result.subpixelOffset = QPointF(x - result.geometry.x(), y - result.geometry.y());
    result.layer = document.value(prefix + QStringLiteral("z")).toDouble();
    result.hasStaticTextProperties = true;
    result.text = document.value(row + QStringLiteral(".10")).toString();
    properties = sourceCondition(document, prefix, false, warnings);
    if (!modelSourceAddress(document, prefix + QStringLiteral("common.90"), &properties.bitAddress, external, error) ||
        !modelSourceAddress(document, prefix + QStringLiteral("common.b0"), &properties.wordAddress, external, error)) {
        return false;
    }
    properties.fontFamily = document.value(row + QStringLiteral(".3")).toString();
    properties.fontSize = document.value(row + QStringLiteral(".5")).toInt();
    properties.spacing = document.value(row + QStringLiteral(".16")).toInt();
    // The per-language graphic uses the native 4/5/6 left/center/right codes.
    // Older saves can retain an editor header that disagrees with the rendered row.
    alignmentCode = document.value(row + QStringLiteral(".8")).toInt(); //20261128-10 change
    properties.alignment = alignmentCode == 4 ? 1 : alignmentCode == 5 ? 0 : alignmentCode == 6 ? 2 :
                           document.value(prefix + QStringLiteral("static.head.2")).toInt();
    properties.adaptive = document.value(row + QStringLiteral(".0")).toInt() != 0;
    properties.bold = document.value(row + QStringLiteral(".1")).toInt() != 0;
    properties.italic = document.value(row + QStringLiteral(".6")).toInt() != 0;
    properties.underline = document.value(row + QStringLiteral(".9")).toInt() != 0;
    properties.textColor = QColor(document.value(row + QStringLiteral(".7")).toString());
    properties.backgroundColor = QColor(document.value(row + QStringLiteral(".12")).toString());
    properties.foregroundColor = QColor(document.value(row + QStringLiteral(".13")).toString());
    properties.opacity = document.value(row + QStringLiteral(".14")).toInt();
    properties.style = document.value(row + QStringLiteral(".15")).toInt();
    for (language = 0; language < languages.size(); ++language) {
        other = SourceDocument::indexed(prefix + QStringLiteral("static.194"), language);
        for (field = 0; field < 13; ++field) {
            if (document.value(other + QLatin1Char('.') + QString::number(styleFields[field])) !=
                document.value(row + QLatin1Char('.') + QString::number(styleFields[field]))) {
                return fail(error, QStringLiteral("原生静态文本各语言的字体或样式不同，当前共用样式模型不能无损表示。"));
            }
        }
        properties.languageTexts.insert(languages.at(language), document.value(other + QStringLiteral(".10")).toString());
    }
    flags = document.value(prefix + QStringLiteral("static.head.3")).toInt();
    if ((flags & ~11) != 0) {
        return fail(error, QStringLiteral("原生静态文本字体样式含未支持的标志位。"));
    }
    if (!properties.validate(error)) {
        return false;
    }
    result.staticText = properties;
    *object = result;
    return true;
}

/******************************************************************************
 * Function Name   : sourceLampMonitoring
 * Description     : Restore verified lamp monitoring while preserving dormant and implicit native state metadata.
 * Input Parameters: document, prefix, object, shared, stateCount, warnings, external, error
 * Return Value    : True for supported dual or sequential multi-state lamp records.
 * Date            : 2026.11.09
 ******************************************************************************/
bool sourceLampMonitoring(const SourceDocument &document, const QString &prefix, HmiObject *object,
                             BitButtonProperties *shared, int stateCount, QStringList *warnings,
                             bool *external, QString *error) //20261109-8 add
{
    int mode;
    int type;
    int count;
    int i;
    int words;
    int storedBitIndex; //20261127-5 add

    mode = document.value(prefix + QStringLiteral("switch.248.5")).toInt();
    if (mode < 1 || mode > 2 || stateCount < 1 || stateCount > 32 ||
        document.value(prefix + QStringLiteral("switch.248.3")).toInt() != stateCount) {
        return fail(error, QStringLiteral("原生指示灯监视模式或状态数量超出已核实范围。"));
    }
    if (shared->touch.visibilityEnabled || shared->pressTimeEnabled || shared->macroEnabled || shared->notice ||
        document.value(prefix + QStringLiteral("switch.tail.8")).toInt() != 0) {
        return fail(error, QStringLiteral("原生指示灯含未开放的活动宏、通知、触控、按压时间或按压效果；仅可保留原始归档，不能作为已支持指示灯导入。"));
    }
    object->hasLampProperties = true;
    object->lamp.monitorMode = mode;
    shared->indicator = mode != 0;
    shared->dualMonitor = mode == 1;
    shared->monitorSame = false;
    shared->monitorType = 0;
    shared->bitIndex = 0;
    if (mode == 1) {
        type = document.value(prefix + QStringLiteral("switch.248.0")).toInt();
        if (stateCount != 2 || (type != 0 && type != 1)) {
            return fail(error, QStringLiteral("原生双态指示灯地址类型或外观状态数无效。"));
        }
        shared->monitorType = type;
        shared->monitorSame = document.value(prefix + QStringLiteral("switch.248.2")).toInt() != 0;
        storedBitIndex = document.value(prefix + QStringLiteral("switch.248.1")).toInt();
        if (type == 1 || (storedBitIndex >= 0 && storedBitIndex <= 15)) { //20261127-5 change
            // The original bit-monitor lamp can keep a valid dormant word selector; its device record copies this value at +0x188.
            shared->bitIndex = storedBitIndex;
        }
        if (!modelSourceAddress(document, prefix + QStringLiteral("switch.254"),
                                  type == 0 ? &shared->monitorBitAddress : &shared->monitorWordAddress, external, error)) {
            return false;
        }
        if (document.value(prefix + QStringLiteral("switch.248.4")).toInt() < 0 ||
            document.value(prefix + QStringLiteral("switch.248.4")).toInt() > 1) {
            warnings->append(QStringLiteral("控件 %1 的未启用多态数值类型含原厂脏值；草稿显示默认类型，原始字节保留。")
                                 .arg(object->name));
        }
    } else if (mode == 2) {
        type = document.value(prefix + QStringLiteral("switch.248.4")).toInt();
        count = document.value(prefix + QStringLiteral("switch.278.count")).toInt();
        if (stateCount < 2 || type < 0 || type > 1 || (count != 0 && count != stateCount)) {
            return fail(error, QStringLiteral("原生多态指示灯数据类型、状态数量或状态值表无法无损映射。"));
        }
        for (i = 0; i < count; ++i) {
            if (document.value(SourceDocument::indexed(prefix + QStringLiteral("switch.278"), i)).toDouble() != i) {
                return fail(error, QStringLiteral("原生多态指示灯启用了非顺序状态值，当前按状态序号编辑模型无法无损表示。"));
            }
        }
        object->lamp.multiDataType = type;
        object->lamp.multiStateCount = stateCount;
        object->lamp.multiMonitorSame = document.value(prefix + QStringLiteral("switch.248.2")).toInt() != 0;
        if (!modelSourceAddress(document, prefix + QStringLiteral("switch.254"), &object->lamp.multiMonitorAddress, external, error)) {
            return false;
        }
        if (count == 0) {
            warnings->append(QStringLiteral("控件 %1 的原厂多态状态值表为空；草稿按状态序号显示，源保存保留原始空表，不开放状态值编辑。")
                                 .arg(object->name));
        }
    }
    words = mode == 2 ? object->lamp.transferWordCount() : 1;
    if (document.value(prefix + QStringLiteral("switch.254.7")).toInt() != words) { //20261109-8 add: The original U32 lamp source explicitly stores a two-word address width at source+268.
        return fail(error, QStringLiteral("原生指示灯监视地址字长与活动数据类型不对应，不能无损导入。"));
    }
    object->lamp.ensureStateCount(stateCount, *shared);
    return true;
}

/******************************************************************************
 * Function Name   : readSourceMacroSchedule
 * Description     : Map the observed MACRO_MAIN and local bit condition records to editable rows.
 * Input Parameters: document, initialization, rows, error
 * Return Value    : True for a supported complete schedule.
 * Date            : 2026.11.23
 ******************************************************************************/
bool readSourceMacroSchedule(const SourceDocument &document, bool initialization,
                             QList<MacroScheduleRow> *rows, QString *error) //20261123-23 add
{
    const QString path = initialization ? QStringLiteral("system.174") : QStringLiteral("system.178");
    const int count = document.value(path + QStringLiteral(".count")).toInt();
    const QRegularExpression localBit(QStringLiteral("^LB([0-9]+)$"));
    MacroScheduleRow row;
    QString prefix;
    QString head;
    QString address;
    QString text;
    QString numeric;
    QRegularExpressionMatch match;
    int number;
    int index;
    bool controlled;
    bool validNumber;

    if (count > (initialization ? 16 : 64)) {
        return fail(error, QStringLiteral("原厂宏调度表数量超出已验证范围。"));
    }
    for (index = 0; index < count; ++index) {
        row = MacroScheduleRow();
        prefix = SourceDocument::indexed(path, index);
        head = initialization ? prefix : prefix + QStringLiteral(".head");
        row.macroId = document.value(head + QStringLiteral(".0")).toString(); // Resolve the native name after loading the source registry.
        if (row.macroId.isEmpty() || document.value(head + QStringLiteral(".1")).toString() != QStringLiteral("MACRO_MAIN")) {
            return fail(error, QStringLiteral("原厂宏调度须引用有效名称及 MACRO_MAIN 入口。"));
        }
        if (!initialization) {
            row.frequency = document.value(head + QStringLiteral(".2")).toInt();
            row.count = document.value(prefix + QStringLiteral(".tail.1")).toInt();
            controlled = document.value(head + QStringLiteral(".3")).toBool();
            address = prefix + QStringLiteral(".address");
            text = document.value(address + QStringLiteral(".0")).toString();
            match = localBit.match(text);
            numeric = document.value(address + QStringLiteral(".4")).toString();
            number = match.captured(1).toInt(&validNumber);
            if (row.frequency < 1 || row.frequency > 65535 || row.count < 0 || row.count > 65535 ||
                document.value(head + QStringLiteral(".4")).toInt() != 0 ||
                document.value(prefix + QStringLiteral(".tail.0")).toInt() != int(controlled) ||
                !validNumber || number > 4096 || (!controlled && number != 0) ||
                numeric != match.captured(1) || document.value(address + QStringLiteral(".5")).toString() != QStringLiteral("LB") ||
                document.value(address + QStringLiteral(".1")).toInt() != 0 || document.value(address + QStringLiteral(".2")).toInt() != 0 ||
                document.value(address + QStringLiteral(".3")).toInt() != (controlled ? 100 : 0) ||
                document.value(address + QStringLiteral(".6")).toInt() != 0 || document.value(address + QStringLiteral(".7")).toInt() != 1 ||
                !document.value(address + QStringLiteral(".8")).toString().isEmpty()) {
                return fail(error, QStringLiteral("原厂全局宏 %1 的触发条件含尚未映射的地址或标记。").arg(row.macroId));
            }
            if (controlled) {
                row.address = QStringLiteral("LB") + QString::number(number);
            }
        }
        rows->append(row);
    }
    return true;
}

/******************************************************************************
 * Function Name   : importSourceMacroSchedules
 * Description     : Bind source names to stable identities after the macro registry has been loaded.
 * Input Parameters: document, project, error
 * Return Value    : True after both schedules have been added to the local import draft.
 * Date            : 2026.11.23
 ******************************************************************************/
bool importSourceMacroSchedules(const SourceDocument &document, HmiProject *project, QString *error) //20261123-23 add
{
    QList<MacroScheduleRow> rows;
    QString id;

    for (const bool initialization : {false, true}) {
        rows.clear();
        if (!readSourceMacroSchedule(document, initialization, &rows, error)) {
            return false;
        }
        for (MacroScheduleRow &row : rows) {
            if (!project->macros.contains(row.macroId)) {
                return fail(error, QStringLiteral("原厂宏调度引用的源码不存在：%1。").arg(row.macroId));
            }
            id = project->macroIds.value(row.macroId);
            if (id.isEmpty()) {
                id = QUuid::createUuid().toString(QUuid::WithoutBraces);
                project->macroIds.insert(row.macroId, id);
            }
            row.macroId = id;
        }
        if (!rows.isEmpty() && !replaceMacroSchedule(project, initialization, rows, error)) {
            return false;
        }
    }
    return true;
}

/******************************************************************************
 * Function Name   : retainedLocalMacroBinding
 * Description     : Recognize the second local MACRO_MAIN selector pair observed in V122 projects.
 * Input Parameters: document, prefix for a parsed switch object
 * Return Value    : True for an enabled named local entry with both selectors cleared.
 * Date            : 2026.11.27
 ******************************************************************************/
static bool retainedLocalMacroBinding(const SourceDocument &document, const QString &prefix) //20261127-10 add
{
    return document.value(prefix + QStringLiteral("switch.22c.1")).toInt() == 1 &&
           document.value(prefix + QStringLiteral("switch.22c.0")).toInt() == 0 &&
           document.value(prefix + QStringLiteral("switch.22c.4")).toInt() == 0 &&
           !document.value(prefix + QStringLiteral("switch.22c.2")).toString().isEmpty() &&
           document.value(prefix + QStringLiteral("switch.22c.3")).toString() == QStringLiteral("MACRO_MAIN") &&
           document.value(prefix + QStringLiteral("switch.22c.5")).toString().isEmpty();
}

/******************************************************************************
 * Function Name   : hasRetainedMacroAddresses
 * Description     : Detect per-macro address rows that stay in the authenticated native snapshot.
 * Input Parameters: document already parsed through the history section
 * Return Value    : True when the embedded macro address table needs verbatim preservation.
 * Date            : 2026.11.27
 ******************************************************************************/
static bool hasRetainedMacroAddresses(const SourceDocument &document) //20261127-10 add
{
    const int count = document.value(QStringLiteral("history.1e4.count")).toInt();
    QString prefix;
    int i;

    for (i = 0; i < count; ++i) {
        prefix = SourceDocument::indexed(QStringLiteral("history.1e4"), i);
        if (document.value(prefix + QStringLiteral(".c.count")).toInt() > 0) {
            return true;
        }
    }
    return false;
}

/******************************************************************************
 * Function Name   : sourcePictures
 * Description     : Restore verified inline PNG library records and reject unknown image formats or inconsistent dimensions.
 * Input Parameters: document, pictures, error
 * Return Value    : True after complete bounded PNG-pool validation.
 * Date            : 2026.11.11
 ******************************************************************************/
bool sourcePictures(const SourceDocument &document, QMap<QString, QByteArray> *pictures, QString *error,
                    QMap<QString, QByteArray> *animations = nullptr) //20261128-21 change
{
    QMap<QString, QByteArray> result;
    QMap<QString, QByteArray> frameTables;
    QSize dimensions;
    QByteArray png;
    QImage image;
    QString prefix;
    QString name;
    qsizetype bytes;
    int count;
    int i;

    count = document.value(QStringLiteral("config.284.count")).toInt();
    if (count > 256) {
        return fail(error, QStringLiteral("原生工程图片数量超过 256 项读取保护。"));
    }
    bytes = 0;
    for (i = 0; i < count; ++i) {
        prefix = SourceDocument::indexed(QStringLiteral("config.284"), i);
        name = document.value(prefix + QStringLiteral(".0")).toString();
        png = document.value(prefix + QStringLiteral(".5")).toByteArray();
        bytes += png.size();
        if (name.trimmed().isEmpty() || name.size() > 256 || result.contains(name) ||
            frameTables.contains(name) || bytes > MaximumSourceBytes) {
            return fail(error, QStringLiteral("原生工程图片名称重复、格式未恢复或资源大小超过读取保护；请保留原源归档。"));
        }
        if (document.value(prefix + QStringLiteral(".2")).toString() == QStringLiteral("GIF")) {
            if (!nativeGifPngFrames(png, nullptr, &dimensions) ||
                dimensions != QSize(document.value(prefix + QStringLiteral(".3")).toInt(),
                                    document.value(prefix + QStringLiteral(".4")).toInt())) {
                return fail(error, QStringLiteral("原厂动画的 PNG 帧表或图库尺寸无效。"));
            }
            frameTables.insert(name, png);
            continue;
        }
        if (document.value(prefix + QStringLiteral(".2")).toString() != QStringLiteral("PNG")) {
            return fail(error, QStringLiteral("原厂工程的图库资源格式尚未恢复。"));
        }
        image = decodedControlPng(png);
        if (image.isNull() || image.width() != document.value(prefix + QStringLiteral(".3")).toInt() ||
            image.height() != document.value(prefix + QStringLiteral(".4")).toInt()) {
            return fail(error, QStringLiteral("原生工程 PNG 内容无效或保存的宽高与源图片不符。"));
        }
        result.insert(name, png);
    }
    *pictures = result;
    if (animations) { *animations = frameTables; }
    return true;
}

/******************************************************************************
 * Function Name   : sourceProject
 * Description     : Convert verified native controls and retain the complete original source snapshot.
 * Input Parameters: document, project, error
 * Return Value    : True for representable source projects.
 * Date            : 2026.11.09
 ******************************************************************************/
static bool readNativeScreenButton(const SourceDocument &, const QString &, const HmiProject &,
                                   const BitButtonProperties &, int, HmiObject *, QString *); //20261129-12 add
static bool readNativeMultiStateButton(const SourceDocument &document, const QString &prefix,
                                      int stateCount, MultiStateButtonProperties *properties, QString *error); //20261129-9 add

bool sourceProject(const SourceDocument &document, HmiProject *project, QString *error) //20261109-8 change
{
    HmiProject result;
    HmiObject object;
    BitButtonProperties properties;
    QString prefix;
    QString row;
    QString picture;
    QString macro;
    QString source;
    QString languageName;
    QString languageRow;
    QString firstLanguageRow;
    QString pageNumber;
    const QRegularExpression pageNumberFormat(QStringLiteral("\\A[0-9]{3}\\z")); //20261125-4 add
    int i;
    int state;
    int stateCount;
    int flags;
    int monitorMode;
    int macroCount;
    int pictureCount;
    int language;
    int languageCount;
    int field;
    qsizetype summarizedWarnings; //20261110-5 add: Generated diagnostics must fit the bounded KSP warning carrier.
    double sceneX; //20261125-83 add: Rectangle origin and translation jointly define the scene position.
    double sceneY;
    bool external;
    bool wordButton; //20261109-6 add
    bool lamp; //20261109-8 add
    bool functionButton; //20261110-0 add
    bool screenButton; //20261129-12 add
    bool multiStateButton; //20261129-9 add
    BitButtonState *appearance;
    PlcConnection connection;

    if (document.value(QStringLiteral("header.1")).toInt() == 113) { //20261128-1 add: Retain the native page model until its canvas projection and compilation are verified.
        return fail(error, QStringLiteral("V113 工程可在原厂源工程窗口编辑工程名、层级和移动锁。"));
    }
    const bool startupArtwork = document.values.contains(QStringLiteral("startup.head.18")); //20261128-5 change
    if (startupArtwork && !hasCanvasStartupArtwork(document)) {
        return fail(error, QStringLiteral("工程含未映射的独立启动画面，请使用原厂源工程窗口保留并编辑。"));
    }
    if (document.value(QStringLiteral("project.pages.count")).toInt() != 1) { //20261110-5 add: Read-only multi-page boundary recognition is not a semantic editing contract.
        return fail(error, QStringLiteral("原生源含多个页面；当前语义互通仅支持一个普通页面，请保留整源归档，不能截取第一页导入。"));
    }
    if (!sourcePictures(document, &result.pictures, error, &result.animations)) { return false; } //20261127-14 add
    result.name = QFileInfo(document.value(QStringLiteral("trailer.settings.1")).toString()).completeBaseName();
    if (result.name.isEmpty()) {
        result.name = QStringLiteral("NativeProject");
    }
    // V5.1 can retain the original template model in the header after choosing a new screen.
    result.targetModel = document.value(QStringLiteral("system.identity.1")).toString(); //20261122-3 change
    if (deviceTargetIdentityByte(result.targetModel) < 0)
    {
        return fail(error, QStringLiteral("尚未核实原生工程的实际目标型号：%1。").arg(result.targetModel));
    }
    result.pageName = document.value(QStringLiteral("page.head.18")).toString();
    pageNumber = document.value(QStringLiteral("page.head.19")).toString();
    if (!pageNumberFormat.match(pageNumber).hasMatch())
    {
        return fail(error, QStringLiteral("原厂普通画面编号须为三位十进制数字。"));
    }
    if (pageNumber != QStringLiteral("000"))
    {
        // Legacy KSP represents page zero by omitting the optional number.
        result.activePageNumber = pageNumber.toInt();
    }
    if (document.value(QStringLiteral("config.head.4")).toString() != result.pageName ||
        document.value(QStringLiteral("config.head.11")).toString() != result.pageName ||
        document.value(QStringLiteral("trailer.settings.11")).toString() != result.pageName) { //20261110-5 add: Distinct startup/window references cannot be flattened into a one-page model.
        return fail(error, QStringLiteral("原生页面名称与工程启动/画面镜像不一致；当前单页源模型不能无损表达该配置。"));
    }
    if (document.value(QStringLiteral("page.head.2")).toDouble() != 800 ||
        document.value(QStringLiteral("page.head.3")).toDouble() != 480) {
        return fail(error, QStringLiteral("原生页面尺寸与已核实型号的 800×480 分辨率不符。"));
    }
    result.pageWidth = qRound(document.value(QStringLiteral("page.head.2")).toDouble());
    result.pageHeight = qRound(document.value(QStringLiteral("page.head.3")).toDouble());
    result.languages.clear();
    languageCount = document.value(QStringLiteral("system.164.count")).toInt();
    if (languageCount < 1 || languageCount > 8 || document.value(QStringLiteral("system.identity.15")).toInt() != languageCount ||
        document.value(QStringLiteral("system.identity.16")).toInt() < 0 ||
        document.value(QStringLiteral("system.identity.16")).toInt() >= languageCount ||
        document.value(QStringLiteral("config.290.0")).toInt() < 0 ||
        document.value(QStringLiteral("config.290.0")).toInt() >= languageCount) { //20261110-6 change: Native UI saves the dialog selection independently of the editor/compiler selection.
        return fail(error, QStringLiteral("原生工程语言数量、编辑语言、设置窗口语言或注册表无效。"));
    }
    for (language = 0; language < languageCount; ++language) {
        languageName = document.value(SourceDocument::indexed(QStringLiteral("system.164"), language)).toString();
        if (languageName.isEmpty() || languageName.size() > 64 || result.languages.contains(languageName)) {
            return fail(error, QStringLiteral("原生工程语言名称为空、重复或超出已验证长度。"));
        }
        result.languages.append(languageName);
    }
    result.activeLanguage = result.languages.at(document.value(QStringLiteral("system.identity.16")).toInt());
    result.objects.clear();
    result.nativeSourceSnapshot = document.bytes;
    if (!importSourceAlarmRegistration(document, &result, error)) { //20261129-21 add
        return false;
    }
    if (std::any_of(document.objectPrefixes.cbegin(), document.objectPrefixes.cend(), [&document](const QString &item) {
            const int type = document.value(item + QStringLiteral("type")).toInt(); //20261130-6 change
            return type == 32 || type == 47;
        })) { //20261129-27 add
        HmiConfigurationNode collection;
        if (!readNativeHistoryCollection(document, &collection, error)) {
            return false;
        }
        result.configurationNodes.append(collection);
    }
    if (std::any_of(document.objectPrefixes.cbegin(), document.objectPrefixes.cend(), [&document](const QString &item) {
            return document.value(item + QStringLiteral("type")).toInt() == 30;
        })) { //20261130-7 add
        HmiConfigurationNode recipe;

        if (!readNativeRecipeDefinition(document, &recipe, error)) {
            return false;
        }
        result.configurationNodes.append(recipe);
    }
    external = false;
    for (i = 0; i < document.objectPrefixes.size(); ++i) {
        prefix = document.objectPrefixes.at(i);
        if ((document.value(prefix + QStringLiteral("type")).toInt() == 10 ||
             document.value(prefix + QStringLiteral("type")).toInt() == 28) &&
            !document.values.contains(prefix + QStringLiteral("rectangle.type"))) {
            return fail(error, QStringLiteral("原厂控件使用独立的预览子图元组合，请使用原厂源工程窗口保留该外观。"));
        }

        const int nativeType = document.value(prefix + QStringLiteral("type")).toInt();
        if (nativeType == 11 || nativeType == 31 || nativeType == 33 || nativeType == 35) { //20261129-23 change
            if (nativeType == 11) {
                if (!sourceNativeChart(document, prefix, i, &object, error)) { return false; }
            } else if (nativeType == 31) {
                if (!sourceNativeScale(document, prefix, i, &object, error)) { return false; }
            } else if (nativeType == 33) { //20261129-23 add
                if (!sourceNativeSlider(document, prefix, i, &object, error)) { return false; }
            } else if (!sourceMessageDisplay(document, prefix, i, result.languages, &object, &result.nativeSourceWarnings,
                                             &external, error)) { return false; }
            object.layer = document.value(prefix + QStringLiteral("z")).toDouble();
            result.objects.append(object);
            continue;
        }
        if (nativeType == 18 || nativeType == 19 || nativeType == 20) { //20261129-21 add
            if (!sourceAlarmControl(document, prefix, i, result.languages, &object, error)) {
                return false;
            }
            result.objects.append(object);
            continue;
        }
        if (nativeType == 14) { //20261129-26 add
            if (!sourceDataGroupControl(document, prefix, i, &object, error)) {
                return false;
            }
            object.layer = document.value(prefix + QStringLiteral("z")).toDouble();
            result.objects.append(object);
            continue;
        }
        if (nativeType == 32) { //20261129-27 add
            if (!sourceNativeHistoryData(document, prefix, i, result, &object, error)) {
                return false;
            }
            object.layer = document.value(prefix + QStringLiteral("z")).toDouble();
            result.objects.append(object);
            continue;
        }
        if (nativeType == 47) { //20261130-6 add
            if (!sourceNativeHistoryTrend(document, prefix, i, result, &object, error)) {
                return false;
            }
            object.layer = document.value(prefix + QStringLiteral("z")).toDouble();
            result.objects.append(object);
            continue;
        }
        if (nativeType == 30) { //20261130-7 add
            if (!sourceNativeRecipeDisplay(document, prefix, i, result, &object, error)) {
                return false;
            }
            object.layer = document.value(prefix + QStringLiteral("z")).toDouble();
            result.objects.append(object);
            continue;
        }
        if (nativeType == 113 || nativeType == 40) { //20261201-1 add
            if (!(nativeType == 113 ? sourceNativeTrend(document, prefix, i, &object, error) :
                                     sourceNativeXyCurve(document, prefix, i, &object, error))) {
                return false;
            }
            object.layer = document.value(prefix + QStringLiteral("z")).toDouble();
            result.objects.append(object);
            continue;
        }
        if (nativeType == 21) { //20261130-1 add
            if (!sourceFlowBlockControl(document, prefix, i, &object, error)) {
                return false;
            }
            object.layer = document.value(prefix + QStringLiteral("z")).toDouble();
            result.objects.append(object);
            continue;
        }
        if (nativeType == 39) { //20261130-2 add
            if (!sourceDropdownControl(document, prefix, i, &object, error)) {
                return false;
            }
            object.layer = document.value(prefix + QStringLiteral("z")).toDouble();
            result.objects.append(object);
            continue;
        }
        if (nativeType == 51) { //20261130-3 add
            if (!sourceWheelControl(document, prefix, i, &object, error)) {
                return false;
            }
            object.layer = document.value(prefix + QStringLiteral("z")).toDouble();
            result.objects.append(object);
            continue;
        }
        if (nativeType == 50) { //20261130-4 add
            if (!sourceMoveTrackControl(document, prefix, i, &object, error)) {
                return false;
            }
            object.layer = document.value(prefix + QStringLiteral("z")).toDouble();
            result.objects.append(object);
            continue;
        }
        if (nativeType == 38) { //20261130-5 add
            if (!sourceNativeMultiFunction(document, prefix, i, &object, error)) {
                return false;
            }
            object.layer = document.value(prefix + QStringLiteral("z")).toDouble();
            result.objects.append(object);
            continue;
        }
        if (retainedContainer(document.value(prefix + QStringLiteral("type")).toInt())) { //20261129-12 change
            return fail(error, QStringLiteral("原厂类型 %1 的记录已解析，画布属性尚未完整映射。可用源文件编辑器保留该工程。")
                               .arg(document.value(prefix + QStringLiteral("type")).toInt()));
        }
        if (isImageDisplayType(document.value(prefix + QStringLiteral("type")).toInt())) { //20261127-14 add
            const bool gif = document.value(prefix + QStringLiteral("type")).toInt() == 34; //20261128-21 add
            if (!sourceNativeImageDisplay(document, prefix, i, gif ? result.animations : result.pictures, &object,
                                          &result.nativeSourceWarnings, &external, error)) { return false; }
            object.layer = document.value(prefix + QStringLiteral("z")).toDouble();
            result.objects.append(object);
            continue;
        }
        if (document.values.contains(prefix + QStringLiteral("display.mode"))) { //20261127-13 add
            if (!sourceDataDisplay(document, prefix, i, &object, &external, error)) { return false; }
            object.layer = document.value(prefix + QStringLiteral("z")).toDouble();
            result.objects.append(object);
            continue;
        }
        if (document.value(prefix + QStringLiteral("type")).toInt() == 36) //20261127-9 add
        {
            if (!sourceTable(document, prefix, i, &object, error)) { return false; }
            result.objects.append(object);
            continue;
        }
        if (document.values.contains(prefix + QStringLiteral("box.pen.0"))) //20261127-6 add
        {
            if (!sourceBoxGraphic(document, prefix, i, &object, error)) { return false; }
            result.objects.append(object);
            continue;
        }
        if (document.values.contains(prefix + QStringLiteral("curve.elements.count"))) //20261127-6 change
        {
            if (!sourceLineCurve(document, prefix, i, &object, error)) { return false; }
            result.objects.append(object);
            continue;
        }
        if (document.value(prefix + QStringLiteral("type")).toInt() == 28) {
            if (!sourceStaticText(document, prefix, i, result.languages, &object, &result.nativeSourceWarnings, &external, error)) {
                return false;
            }
            result.objects.append(object);
            continue;
        }
        object = HmiObject();
        properties = BitButtonProperties();
        wordButton = document.value(prefix + QStringLiteral("switch.mode")).toInt() == 1; //20261109-6 add
        lamp = document.value(prefix + QStringLiteral("switch.mode")).toInt() == 4; //20261109-8 add
        functionButton = document.value(prefix + QStringLiteral("switch.mode")).toInt() == 3; //20261110-0 add
        multiStateButton = document.value(prefix + QStringLiteral("switch.mode")).toInt() == 5; //20261129-9 add
        screenButton = document.value(prefix + QStringLiteral("switch.mode")).toInt() == 2; //20261129-12 add
        object.id = QStringLiteral("native-switch-%1").arg(i);
        object.type = multiStateButton ? QStringLiteral("multistate") : QStringLiteral("switch"); //20261129-9 change
        object.name = document.value(prefix + QStringLiteral("group.metadata-name")).toString();
        if (object.name.isEmpty()) {
            object.name = (multiStateButton ? QStringLiteral("多态按钮%1") : lamp ? QStringLiteral("指示灯%1") : functionButton ? QStringLiteral("功能按钮%1") : wordButton ? QStringLiteral("字按钮%1") : screenButton ? QStringLiteral("画面按钮%1") : QStringLiteral("位按钮%1")).arg(i + 1); //20261129-12 change
        }
        if (!multiStateButton && !lamp && !functionButton && !screenButton && !modelSourceAddress(document, prefix + (wordButton ? QStringLiteral("word.150") : QStringLiteral("switch.12c")),
                                  &object.address, &external, error)) { //20261110-0 change: Lamps and system functions have no operation address.
            return false;
        }
        if (std::abs(document.value(prefix + QStringLiteral("rectangle.0")).toDouble()) > 32768 ||
            std::abs(document.value(prefix + QStringLiteral("rectangle.1")).toDouble()) > 32768 ||
            std::abs(document.value(prefix + QStringLiteral("rectangle.9")).toDouble()) > 32768 ||
            std::abs(document.value(prefix + QStringLiteral("rectangle.10")).toDouble()) > 32768 ||
            document.value(prefix + QStringLiteral("text.head.2")).toDouble() < 1 ||
            document.value(prefix + QStringLiteral("text.head.2")).toDouble() > 4096 ||
            document.value(prefix + QStringLiteral("text.head.3")).toDouble() < 1 ||
            document.value(prefix + QStringLiteral("text.head.3")).toDouble() > 4096) {
            return fail(error, QStringLiteral("原生位按钮几何数据无法表示为当前编辑模型。"));
        }
        sceneX = document.value(prefix + QStringLiteral("rectangle.0")).toDouble() + document.value(prefix + QStringLiteral("rectangle.9")).toDouble();
        sceneY = document.value(prefix + QStringLiteral("rectangle.1")).toDouble() + document.value(prefix + QStringLiteral("rectangle.10")).toDouble();
        object.geometry = QRect(int(sceneX), int(sceneY),
                                qRound(document.value(prefix + QStringLiteral("text.head.2")).toDouble()),
                                qRound(document.value(prefix + QStringLiteral("text.head.3")).toDouble()));
        object.subpixelOffset = QPointF(sceneX - object.geometry.x(), sceneY - object.geometry.y());
        object.layer = document.value(prefix + QStringLiteral("z")).toDouble();
        object.hasBitButtonProperties = !multiStateButton; //20261129-9 change
        if (!multiStateButton && !wordButton && !lamp && !functionButton && !screenButton) { //20261129-9 change
            properties.operation = document.value(prefix + QStringLiteral("switch.144.0")).toInt();
        }
        properties.macroEnabled = document.value(prefix + QStringLiteral("switch.22c.1")).toInt() != 0;
        properties.macroName = document.value(prefix + QStringLiteral("switch.22c.2")).toString();
        if (properties.macroEnabled && !retainedLocalMacroBinding(document, prefix) && //20261127-10 change
            (document.value(prefix + QStringLiteral("switch.22c.0")).toInt() != 1 || //20261127-7 change: V5.1 can save this checkbox before a macro is selected.
             document.value(prefix + QStringLiteral("switch.22c.4")).toInt() != 1 ||
             (!document.value(prefix + QStringLiteral("switch.22c.3")).toString().isEmpty() &&
              document.value(prefix + QStringLiteral("switch.22c.3")).toString() != QStringLiteral("MACRO_MAIN")) ||
             !document.value(prefix + QStringLiteral("switch.22c.5")).toString().isEmpty())) {
            return fail(error, QStringLiteral("原生按钮宏绑定含未核实的入口、扩展标志或云端宏信息。"));
        }
        if (!multiStateButton && !wordButton && !lamp && !functionButton && !screenButton) { //20261129-9 change
            monitorMode = document.value(prefix + QStringLiteral("switch.248.5")).toInt();
            if (monitorMode < 0 || monitorMode > 2) {
                return fail(error, QStringLiteral("原生位按钮监视模式未恢复。"));
            }
            properties.indicator = monitorMode != 0;
            properties.dualMonitor = monitorMode == 1;
            properties.monitorSame = document.value(prefix + QStringLiteral("switch.248.2")).toInt() != 0;
            properties.monitorType = document.value(prefix + QStringLiteral("switch.248.0")).toInt() != 0 ? 1 : 0;
            properties.bitIndex = document.value(prefix + QStringLiteral("switch.248.1")).toInt();
            if (properties.monitorType == 0) {
                properties.monitorBitAddress = canonicalSourceAddress(document.value(prefix + QStringLiteral("switch.254.0")).toString());
            } else {
                properties.monitorWordAddress = canonicalSourceAddress(document.value(prefix + QStringLiteral("switch.254.0")).toString());
            }
        }
        properties.touch = sourceCondition(document, prefix, true, &result.nativeSourceWarnings);
        properties.visibility = sourceCondition(document, prefix, false, &result.nativeSourceWarnings);
        if (!modelSourceAddress(document, prefix + QStringLiteral("common.40"), &properties.touch.bitAddress, &external, error) ||
            !modelSourceAddress(document, prefix + QStringLiteral("common.60"), &properties.touch.wordAddress, &external, error) ||
            !modelSourceAddress(document, prefix + QStringLiteral("common.90"), &properties.visibility.bitAddress, &external, error) ||
            !modelSourceAddress(document, prefix + QStringLiteral("common.b0"), &properties.visibility.wordAddress, &external, error)) {
            return false;
        }
        properties.notice = document.value(prefix + QStringLiteral("common.58.2")).toInt() != 0;
        flags = document.value(prefix + QStringLiteral("common.c8.3")).toInt();
        properties.noticeBit = (flags & 1) != 0;
        properties.noticeWord = (flags & 2) != 0;
        properties.noticeBitValue = document.value(prefix + QStringLiteral("common.58.3")).toInt() != 0;
        properties.noticeBitAddress = canonicalSourceAddress(document.value(prefix + QStringLiteral("common.e4.0")).toString());
        properties.noticeWordAddress = canonicalSourceAddress(document.value(prefix + QStringLiteral("common.fc.0")).toString());
        if (!modelSourceAddress(document, prefix + QStringLiteral("common.e4"), &properties.noticeBitAddress, &external, error) ||
            !modelSourceAddress(document, prefix + QStringLiteral("common.fc"), &properties.noticeWordAddress, &external, error) ||
            (!multiStateButton && !wordButton && !lamp && !functionButton && !screenButton && !modelSourceAddress(document, prefix + QStringLiteral("switch.254"), //20261129-9 change
                                 properties.monitorType == 0 ? &properties.monitorBitAddress : &properties.monitorWordAddress, &external, error))) { //20261109-6 change
            return false;
        }
        properties.noticeWordType = sourceNumberType(document.value(prefix + QStringLiteral("common.c8.4")).toInt());
        if ((!properties.notice || !properties.noticeWord) && properties.noticeWordType < 0) {
            if (document.value(prefix + QStringLiteral("common.c8.4")).toInt() != 0) {
                result.nativeSourceWarnings.append(QStringLiteral("控件 %1 的未启用通知数值类型含原厂脏值 %2；草稿显示默认类型，原始字节保留。")
                                                       .arg(object.name).arg(document.value(prefix + QStringLiteral("common.c8.4")).toInt()));
            }
            properties.noticeWordType = 0;
        }
        if ((flags & ~3) != 0) {
            return fail(error, QStringLiteral("原生位按钮通知条件含未知标志位。"));
        }
        properties.noticeWordValue = document.value(prefix + QStringLiteral("common.118.0")).toString();
        if (document.value(prefix + QStringLiteral("common.58.3")).toInt() != 0 &&
            document.value(prefix + QStringLiteral("common.58.3")).toInt() != 1) {
            if (properties.notice && properties.noticeBit) {
                return fail(error, QStringLiteral("原生位按钮已启用通知的位状态不是已核实枚举。"));
            }
            properties.noticeBitValue = true;
            result.nativeSourceWarnings.append(QStringLiteral("控件 %1 的未启用通知位状态含原厂脏值；草稿显示默认状态，原始字节保留。")
                                                   .arg(object.name));
        }
        if (properties.noticeWordValue.isEmpty()) {
            properties.noticeWordValue = QStringLiteral("0");
        }
        properties.pressTimeEnabled = document.value(prefix + QStringLiteral("common.118.1")).toInt() != 0;
        properties.pressTime = document.value(prefix + QStringLiteral("common.118.2")).toInt();
        stateCount = document.value(prefix + QStringLiteral("switch.290.count")).toInt();
        pictureCount = document.value(prefix + QStringLiteral("switch.294.count")).toInt();
        if (stateCount < 1 || stateCount > (lamp || multiStateButton ? 32 : 2) || pictureCount != stateCount) { //20261129-9 change
            return fail(error, QStringLiteral("原生位按钮状态文字/图片数量不对应，不能无损映射。"));
        }
        if (lamp && !sourceLampMonitoring(document, prefix, &object, &properties, stateCount,
                                           &result.nativeSourceWarnings, &external, error)) { //20261109-8 add
            return false;
        }
        if (multiStateButton) { //20261129-9 add: The active addresses and state values belong to mode five.
            properties.indicator = false;
            properties.dualMonitor = false;
            properties.monitorSame = false;
            properties.bitIndex = 0;
            if (!readNativeMultiStateButton(document, prefix, stateCount, &object.multiStateButton, error)) {
                return false;
            }
        }
        if (functionButton) { //20261110-0 add: Unused monitor and opaque function-union integers remain in the retained source snapshot.
            object.hasFunctionButtonProperties = true;
            object.functionButton.function = document.value(prefix + QStringLiteral("function.1c8.0")).toInt();
            object.functionButton.type = FunctionButtonProperties::types(object.functionButton.function, result.languages).isEmpty() ?
                                             0 : document.value(prefix + QStringLiteral("function.1c8.1")).toInt();
            if (object.functionButton.function == 14) {
                object.functionButton.keyboardKey = document.value(prefix + QStringLiteral("function.1c8.5")).toInt();
                object.functionButton.keyboardText = document.value(prefix + QStringLiteral("function.1c8.6")).toString();
            }
            object.functionButton.pressedEffect = document.value(prefix + QStringLiteral("switch.tail.8")).toInt() != 0;
            properties.indicator = false;
            properties.dualMonitor = false;
            if (stateCount != (object.functionButton.pressedEffect ? 2 : 1) || properties.macroEnabled || (properties.noticeBit && properties.noticeWord) ||
                properties.pressTime < 0 || properties.pressTime > 255 ||
                !object.functionButton.validate(error) || (object.functionButton.function == 13 && object.functionButton.type >= languageCount)) {
                return fail(error, QStringLiteral("原生功能按钮的按下外观、禁用宏、互斥通知或系统功能字段不能无损映射。"));
            }
        }
        if (wordButton) { //20261109-6 add: Preserve dormant fields and opaque secondary-register behavior in the source snapshot.
            object.hasWordButtonProperties = true;
            properties.indicator = false;
            properties.dualMonitor = false;
            object.wordButton.resetDefaultsForDataType(sourceWordNumberType(document.value(prefix + QStringLiteral("word.16c.0")).toInt()));
            object.wordButton.dataType = sourceWordNumberType(document.value(prefix + QStringLiteral("word.16c.0")).toInt());
            object.wordButton.operation = document.value(prefix + QStringLiteral("word.16c.1")).toInt();
            if (object.wordButton.usesConstant()) {
                object.wordButton.constantValue = QString::number(document.value(prefix + QStringLiteral("word.16c.2")).toDouble(), 'g', 17);
            }
            if (object.wordButton.usesMinimum()) {
                object.wordButton.minimumValue = QString::number(document.value(prefix + QStringLiteral("word.16c.4")).toDouble(), 'g', 17);
            }
            if (object.wordButton.usesMaximum()) {
                object.wordButton.maximumValue = QString::number(document.value(prefix + QStringLiteral("word.16c.5")).toDouble(), 'g', 17);
            }
            if (object.wordButton.usesTotalDigits()) {
                object.wordButton.totalDigits = document.value(prefix + QStringLiteral("word.18c.0")).toInt();
            }
            if (object.wordButton.usesDecimalDigits()) {
                object.wordButton.decimalDigits = document.value(prefix + QStringLiteral("word.18c.1")).toInt();
            }
            object.wordButton.pressedEffect = document.value(prefix + QStringLiteral("switch.tail.8")).toInt() != 0;
            if (document.value(prefix + QStringLiteral("word.16c.3")).toInt() != 0 ||
                document.value(prefix + QStringLiteral("word.16c.6")).toInt() != 0) {
                result.nativeSourceWarnings.append(QStringLiteral("控件 %1 的原厂字操作标志为 %2/%3，第二地址记录尚未映射到编辑属性；源保存会逐字节保留，无法在此编辑其行为。")
                                                       .arg(object.name).arg(document.value(prefix + QStringLiteral("word.16c.3")).toInt())
                                                       .arg(document.value(prefix + QStringLiteral("word.16c.6")).toInt()));
            }
            if (stateCount != (object.wordButton.pressedEffect ? 2 : 1) || !object.wordButton.validate(error)) {
                return fail(error, QStringLiteral("原生字按钮数值属性或按压状态列表不能无损映射：%1。").arg(error != nullptr ? *error : QString()));
            }
        }
        for (state = 0; state < stateCount; ++state) {
            appearance = multiStateButton && state >= 2 ? object.multiStateButton.state(state) :
                         lamp ? object.lamp.state(properties, state) : &properties.states[state]; //20261129-9 change
            row = SourceDocument::indexed(prefix + QStringLiteral("switch.290"), state);
            if (document.value(row + QStringLiteral(".count")).toInt() != languageCount) {
                return fail(error, QStringLiteral("原生按钮状态语言数量与工程语言注册表不对应。"));
            }
            row = SourceDocument::indexed(row, 0);
            firstLanguageRow = row;
            picture = SourceDocument::indexed(prefix + QStringLiteral("switch.294"), state);
            appearance->sharedText = document.value(row + QStringLiteral(".4")).toString();
            appearance->text.languageTexts.clear();
            // Native null state-family fields select Song Ti; four original raster masks verify this fallback.
            appearance->text.fontFamily = QStringLiteral("宋体");
            for (language = 0; language < languageCount; ++language) {
                languageRow = SourceDocument::indexed(SourceDocument::indexed(prefix + QStringLiteral("switch.290"), state), language);
                for (field = 0; field < 4; ++field) {
                    if (document.value(languageRow + QLatin1Char('.') + QString::number(field)) !=
                        document.value(firstLanguageRow + QLatin1Char('.') + QString::number(field))) {
                        return fail(error, QStringLiteral("原生位按钮各语言的字体或样式不同，当前共用样式模型不能无损表示。"));
                    }
                }
                appearance->text.languageTexts.insert(result.languages.at(language), document.value(languageRow + QStringLiteral(".4")).toString());
            }
            if (!document.value(row + QStringLiteral(".1")).toString().isEmpty()) {
                appearance->text.fontFamily = document.value(row + QStringLiteral(".1")).toString();
            }
            appearance->text.fontSize = document.value(row + QStringLiteral(".3")).toInt();
            appearance->text.alignment = document.value(row + QStringLiteral(".2")).toInt();
            appearance->text.textColor = document.value(row + QStringLiteral(".0")).value<QColor>();
            appearance->picture = document.value(picture + QStringLiteral(".1")).toString();
            appearance->picture.remove(QStringLiteral(":/btn/images/"));
            if ((lamp || functionButton) && document.value(picture + QStringLiteral(".0")).toInt() != 1 &&
                document.value(picture + QStringLiteral(".0")).toInt() != 3) { //20261109-8 add
                return fail(error, QStringLiteral("原生按钮状态含尚未核实的图片类型；不能无损导入。")); //20261110-0 change
            }
            // V122 kind three carries the disabled control image; its retained system name may be empty.
            appearance->useImage = (lamp || functionButton) ? document.value(picture + QStringLiteral(".0")).toInt() == 1 :
                document.value(picture + QStringLiteral(".0")).toInt() != 0 && document.value(picture + QStringLiteral(".0")).toInt() != 3; //20261127-5 change
            appearance->sameLanguage = document.value(prefix + QStringLiteral("switch.tail.4")).toInt() != 0; //20261127-5 change: ExteriorWidget loads the same SwitchItem flag for every supported subtype.
            appearance->flash = document.value(picture + QStringLiteral(".2")).toInt() != 0;
            appearance->opacity = document.value(picture + QStringLiteral(".3")).toInt();
            appearance->background = document.value(picture + QStringLiteral(".4")).value<QColor>();
            appearance->effect3d = document.value(prefix + QStringLiteral("switch.tail.0")).toInt() != 0;
            appearance->transparent = document.value(prefix + QStringLiteral("switch.tail.7")).toInt() != 0;
        }
        if (stateCount == 1) {
            properties.states[1] = properties.states[0];
            result.nativeSourceWarnings.append(((wordButton || functionButton) ?
                                                QStringLiteral("控件 %1 的原厂无按压效果源仅保存一个显示状态；草稿中的第二状态由第一状态复制，隐藏按压状态不属于该源记录。") :
                                                QStringLiteral("控件 %1 的原厂无监视源仅保存一个显示状态；草稿中的第二状态由第一状态复制，隐藏 ON 状态不属于该源记录。")) //20261109-6 change
                                                   .arg(object.name));
        }
        object.text = properties.states[0].sharedText;
        if (screenButton) { //20261129-12 add
            if (!readNativeScreenButton(document, prefix, result, properties, stateCount, &object, error)) { return false; }
            result.objects.append(object);
            continue;
        }
        if (multiStateButton) { //20261129-9 add: Store the shared draft inside the independent mode-five model.
            object.multiStateButton.common = properties;
        } else {
            object.bitButton = properties;
        }
        if (!(multiStateButton ? object.multiStateButton.validate(error) : properties.validate(error, functionButton)) ||
            (lamp && !object.lamp.validate(error))) { //20261129-9 change
            return false;
        }
        result.objects.append(object);
    }
    macroCount = document.value(QStringLiteral("history.1e4.count")).toInt();
    if (document.value(QStringLiteral("history.1981f8.count")).toInt() != 0 ||
        (!startupArtwork && document.value(QStringLiteral("system.194.count")).toInt() != 0)) {
        return fail(error, QStringLiteral("原生工程包含尚未恢复到编辑模型的宏变量、启动宏或系统宏；仅可保留原始归档，不能作为普通宏工程导入。"));
    }
    if (startupArtwork) { //20261128-5 change: Keep boot artwork independent from the editable ordinary page.
        result.nativeSourceWarnings.append(QStringLiteral("已完整保留独立启动画面和内嵌背景图；画布当前编辑普通画面。"));
    }
    if (hasRetainedMacroAddresses(document)) { //20261127-10 add
        result.nativeSourceWarnings.append(QStringLiteral("已保留原厂宏地址表。可以编辑画面并保存 SM；修改宏定义或独立设备编译需要先支持这些地址记录。"));
    }
    for (i = 0; i < macroCount; ++i) {
        prefix = SourceDocument::indexed(QStringLiteral("history.1e4"), i);
        macro = document.value(prefix + QStringLiteral(".head.1")).toString();
        source = document.value(prefix + QStringLiteral(".source")).toString();
        if (macro.isEmpty() || result.macros.contains(macro)) {
            return fail(error, QStringLiteral("原生宏名称为空或重复，不能无损映射。"));
        }
        if (document.value(prefix + QStringLiteral(".8.count")).toInt() != 0 ||
            document.value(prefix + QStringLiteral(".head.2")).toInt() != 1 ||
            (document.value(prefix + QStringLiteral(".head.0")).toInt() == 0 ?
                !document.value(prefix + QStringLiteral(".code")).toByteArray().isEmpty() :
                document.value(prefix + QStringLiteral(".head.0")).toInt() != 1 ||
                document.value(prefix + QStringLiteral(".code")).toByteArray().size() != 16)) {
            return fail(error, QStringLiteral("宏 %1 含未恢复的依赖、变量、MD5或运行标志，不能导入为普通源码宏。").arg(macro));
        }
        result.macros.insert(macro, source);
        if (document.value(prefix + QStringLiteral(".head.0")).toInt() == 0) {
            result.nativeSourceWarnings.append(QStringLiteral("宏 %1 是原厂可编辑的未编译源码；原厂离线编译前须在宏编辑器编译，独立下载将重新编译源码。")
                                                   .arg(macro));
        }
    }
    for (i = 0; i < result.objects.size(); ++i) {
        if (result.objects.at(i).hasBitButtonProperties && result.objects.at(i).bitButton.macroEnabled &&
            !result.objects.at(i).bitButton.macroName.isEmpty() && !result.macros.contains(result.objects.at(i).bitButton.macroName)) { //20261127-7 change
            return fail(error, QStringLiteral("原生按钮绑定的宏在工程宏注册表中不存在：%1。").arg(result.objects.at(i).bitButton.macroName));
        }
    }
    if (external) {
        connection.id = QStringLiteral("com1");
        const bool fxClock = hasFactoryFxClockConnection(document);
        connection.profileId = fxClock ? //20261128-5 change: Match the active COM1 driver used by the native addresses.
            QStringLiteral("Link/serial_amz/MITSUBISHI/Mitsubishi_Fx3U.ini") : QStringLiteral("Link/serial_amz/MODBUS/Modbus_RTU.ini");
        connection.channel = PlcChannel::Com1;
        // The factory FX INI and both timing records select station 0. Its source address length does not identify a device node.
        connection.station = fxClock ? QStringLiteral("0") : QStringLiteral("1");
        connection.nodeKnown = !fxClock;
        connection.node = 1;
        result.connections.append(connection);
    }
    if (result.nativeSourceWarnings.size() > 128) { //20261110-5 add: Bound diagnostics explicitly while preserving every original source byte.
        summarizedWarnings = result.nativeSourceWarnings.size() - 127;
        result.nativeSourceWarnings = result.nativeSourceWarnings.mid(0, 127);
        result.nativeSourceWarnings.append(QStringLiteral("另有 %1 条休眠字段诊断未逐条展示；全部原始值仍完整保留在 nativeSourceSnapshot，可通过 typed 字段检查定位。此汇总不表示未知活动语义已支持。")
                                              .arg(summarizedWarnings));
    }
    if (!importSourceMacroSchedules(document, &result, error) || !result.validateSinglePageBackend(error, false, true)) { //20261129-21 change
        return false;
    }
    *project = result;
    clearError(error);
    return true;
}

//20261109-0 add: Changed fields are encoded independently and spliced only at parsed boundaries.
class SourceUpdates
{
public:
    const SourceDocument &document;
    QMap<QString, QByteArray> picturePool; //20261127-14 add: Native image rows reference this validated pool.
    QMap<qsizetype, QPair<qsizetype, QByteArray>> replacements;
    QString error;

    /******************************************************************************
     * Function Name   : SourceUpdates
     * Description     : Start an update transaction against one fully parsed source snapshot.
     * Input Parameters: source
     * Return Value    : None.
     * Date            : 2026.11.09
     ******************************************************************************/
    explicit SourceUpdates(const SourceDocument &source) : document(source) //20261109-0 add
    {
    }

    /******************************************************************************
     * Function Name   : set
     * Description     : Replace a known primitive span using the native Qt4 representation.
     * Input Parameters: name, value
     * Return Value    : None; the first encoding error is retained.
     * Date            : 2026.11.09
     ******************************************************************************/
    void set(const QString &name, const QVariant &value) //20261109-0 add
    {
        SourceField field;
        QByteArray data;
        QDataStream stream(&data, QIODevice::WriteOnly);

        if (!error.isEmpty()) {
            return;
        }
        if (!document.values.contains(name)) {
            error = QStringLiteral("原生源字段不存在，不能写入：%1。").arg(name);
            return;
        }
        field = document.values.value(name);
        stream.setVersion(QDataStream::Qt_4_8);
        if (field.kind == 'q') {
            if (!appendString(&data, value.toString())) {
                error = QStringLiteral("原生源 QString 长度超出范围。");
                return;
            }
        } else if (field.kind == 'i') {
            appendWord(&data, static_cast<u32>(value.toInt()));
        } else if (field.kind == 's') {
            stream << static_cast<short>(value.toInt());
        } else if (field.kind == 'a' || field.kind == 'b') {
            data.append(static_cast<char>(value.toInt()));
        } else if (field.kind == 'd') {
            stream << value.toDouble();
        } else if (field.kind == 'c') {
            stream << value.value<QColor>();
        } else if (field.kind == 'x') {
            stream << value.toByteArray();
        } else {
            error = QStringLiteral("该原生源字段尚未验证可写：%1。").arg(name);
            return;
        }
        replacements.insert(field.start, qMakePair(field.end, data));
    }

    /******************************************************************************
     * Function Name   : address
     * Description     : Update local address strings and the two verified bit/word discriminator bytes.
     * Input Parameters: name, text
     * Return Value    : None; unsupported external addresses latch a diagnostic.
     * Date            : 2026.11.09
     ******************************************************************************/
    void address(const QString &name, const QString &text) //20261109-0 add
    {
        QRegularExpression expression(QStringLiteral("^(LB|LW)([0-9]+)$"));
        QRegularExpressionMatch match;
        u32 number;
        bool ok;
        int word;

        if (document.value(name + QStringLiteral(".1")).toInt() == 1 &&
            document.value(name + QStringLiteral(".8")).toString() == QStringLiteral("Mitsubishi_Fx3U")) { //20261128-5 add
            const QString digits = text.mid(7);
            number = digits.toUInt(&ok, 10);
            if (!text.startsWith(QStringLiteral("@com1:D")) || !ok || digits != QString::number(number) ||
                !hasFactoryFxClockConnection(document) || document.value(name + QStringLiteral(".5")).toString() != QStringLiteral("D")) {
                error = QStringLiteral("原厂 FX3U D 地址只能在同一 COM1 寄存器族内修改。");
                return;
            }
            set(name + QStringLiteral(".0"), QStringLiteral("[Mitsubishi_Fx3U]D") + digits);
            set(name + QStringLiteral(".4"), digits);
            return;
        }
        match = expression.match(text);
        number = match.captured(2).toUInt(&ok);
        if (!match.hasMatch() || !ok || number > 4096) {
            error = QStringLiteral("原生源地址编辑目前仅验证 LB/LW 0..4096：%1。").arg(text);
            return;
        }
        word = match.captured(1) == QStringLiteral("LW") ? 1 : 0;
        set(name + QStringLiteral(".0"), match.captured(1) + QString::number(number));
        set(name + QStringLiteral(".1"), 0);
        set(name + QStringLiteral(".2"), word);
        set(name + QStringLiteral(".4"), QString::number(number));
        set(name + QStringLiteral(".5"), match.captured(1));
        set(name + QStringLiteral(".6"), word);
    }

    /******************************************************************************
     * Function Name   : render
     * Description     : Build a new stream while copying every untouched byte exactly once.
     * Input Parameters: begin, end
     * Return Value    : Updated source stream, empty after a transaction failure.
     * Date            : 2026.11.09
     ******************************************************************************/
    QByteArray render(qsizetype begin = 0, qsizetype end = -1) //20261109-0 add
    {
        QByteArray result;
        qsizetype position;
        QMap<qsizetype, QPair<qsizetype, QByteArray>>::const_iterator iterator;

        if (!error.isEmpty()) {
            return QByteArray();
        }
        if (end == -1) {
            end = document.bytes.size();
        }
        if (begin < 0 || end < begin || end > document.bytes.size()) {
            error = QStringLiteral("原生源更新边界无效。");
            return QByteArray();
        }
        position = begin;
        for (iterator = replacements.constBegin(); iterator != replacements.constEnd(); ++iterator) {
            if (iterator.value().first <= begin || iterator.key() >= end) {
                continue;
            }
            if (iterator.key() < position || iterator.value().first > end) {
                error = QStringLiteral("原生源更新区域重叠，已取消保存。");
                return QByteArray();
            }
            result.append(document.bytes.mid(position, iterator.key() - position));
            result.append(iterator.value().second);
            position = iterator.value().first;
        }
        result.append(document.bytes.mid(position, end - position));
        return result;
    }
};

#include "native_data_display_source.cpp.inc" //20261127-13 add

#include "native_table_source.cpp.inc" //20261127-9 add

/******************************************************************************
 * Function Name   : patchSourcePictures
 * Description     : Rebuild the verified inline PNG library while preserving untouched native descriptions and record bytes.
 * Input Parameters: document, original, current, updates, error
 * Return Value    : True when all exported state PNGs have unambiguous native resource IDs.
 * Date            : 2026.11.11
 ******************************************************************************/
bool patchSourcePictures(const SourceDocument &document, const HmiProject &original, const HmiProject &current,
                         SourceUpdates *updates, QString *error) //20261127-14 add
{
    QMap<QString, QByteArray> pictures;
    QMap<QString, QByteArray>::const_iterator picture;
    QMap<QString, int> originals;
    QByteArray block;
    QByteArray record;
    QDataStream stream(&record, QIODevice::WriteOnly);
    QImage image;
    QString prefix;
    QString name;
    SourceUpdates recordUpdates(document);
    qsizetype start;
    qsizetype end;
    qsizetype bytes;
    int count;
    int i;

    pictures = current.pictures;
    if (current.animations != original.animations) { //20261128-21 add: Retained frame archives carry their native description and exact PNG stream.
        return fail(error, QStringLiteral("原厂动画图库新增或替换资源的源记录尚未核实。"));
    }
    for (i = 0; i < current.objects.size(); ++i) {
        if (current.objects.at(i).hasImageDisplayProperties) { //20261127-14 add
            for (const ImageDisplayState &entry : current.objects.at(i).imageDisplay.states) {
                if (entry.picturePng.isEmpty()) { continue; }
                if (pictures.contains(entry.picture) && pictures.value(entry.picture) != entry.picturePng) {
                    return fail(error, QStringLiteral("同一原厂图片标识引用两份不同的 PNG。"));
                }
                pictures.insert(entry.picture, entry.picturePng);
            }
        }
    }
    if (pictures.size() > 256) {
        return fail(error, QStringLiteral("原生 PNG 图库超过 256 项写入保护。"));
    }
    bytes = 0;
    for (picture = pictures.constBegin(); picture != pictures.constEnd(); ++picture) {
        bytes += picture.value().size();
        if (picture.key().trimmed().isEmpty() || picture.key().size() > 256 ||
            picture.key().contains(QLatin1Char('/')) || picture.key().contains(QLatin1Char('\\')) ||
            bytes > MaximumSourceBytes || !validateButtonImage(picture.value())) {
            return fail(error, QStringLiteral("原生 PNG 图片名称或内容无效，或工程图片总大小超过保护范围。"));
        }
    }
    updates->picturePool = pictures;
    if (pictures == original.pictures) {
        return true;
    }
    if (!current.animations.isEmpty()) {
        return fail(error, QStringLiteral("混合原厂动画帧表与修改后的 PNG 图库尚待核实。"));
    }
    count = document.value(QStringLiteral("config.284.count")).toInt();
    for (i = 0; i < count; ++i) {
        prefix = SourceDocument::indexed(QStringLiteral("config.284"), i);
        originals.insert(document.value(prefix + QStringLiteral(".0")).toString(), i);
    }
    appendWord(&block, static_cast<u32>(pictures.size()));
    // Existing records keep their source order and descriptions; newly named PNGs follow in key order.
    for (i = 0; i < count; ++i) {
        prefix = SourceDocument::indexed(QStringLiteral("config.284"), i);
        name = document.value(prefix + QStringLiteral(".0")).toString();
        if (!pictures.contains(name)) {
            continue;
        }
        recordUpdates.replacements.clear();
        if (pictures.value(name) != original.pictures.value(name)) {
            image = decodedControlPng(pictures.value(name));
            recordUpdates.set(prefix + QStringLiteral(".3"), image.width());
            recordUpdates.set(prefix + QStringLiteral(".4"), image.height());
            recordUpdates.set(prefix + QStringLiteral(".5"), pictures.value(name));
        }
        start = document.values.value(prefix + QStringLiteral(".0")).start;
        end = document.values.value(prefix + QStringLiteral(".5")).end;
        block.append(recordUpdates.render(start, end));
        if (!recordUpdates.error.isEmpty()) {
            return fail(error, recordUpdates.error);
        }
    }
    stream.setVersion(QDataStream::Qt_4_8);
    for (picture = pictures.constBegin(); picture != pictures.constEnd(); ++picture) {
        if (originals.contains(picture.key())) {
            continue;
        }
        record.clear();
        stream.device()->seek(0);
        image = decodedControlPng(picture.value());
        stream << picture.key() << picture.key() << QStringLiteral("PNG") << image.width() << image.height() << picture.value();
        if (stream.status() != QDataStream::Ok) {
            return fail(error, QStringLiteral("原生 PNG 图库记录编码失败。"));
        }
        block.append(record);
    }
    start = document.values.value(QStringLiteral("config.284.count")).start;
    end = document.values.value(QStringLiteral("project.pages.count")).start;
    updates->replacements.insert(start, qMakePair(end, block));
    return true;
}

/******************************************************************************
 * Function Name   : patchScalar
 * Description     : Consume one supported model property and update its native field only after an edit.
 * Input Parameters: before, after, key, field, updates
 * Return Value    : None.
 * Date            : 2026.11.09
 ******************************************************************************/
void patchScalar(QJsonObject *before, QJsonObject *after, const QString &key,
                  const QString &field, SourceUpdates *updates) //20261109-0 add
{
    if (before->value(key) != after->value(key)) {
        updates->set(field, after->value(key).toVariant());
    }
    before->remove(key);
    after->remove(key);
}

/******************************************************************************
 * Function Name   : patchAddress
 * Description     : Consume one editable address while preserving unmodified native flags and spelling.
 * Input Parameters: before, after, key, field, updates
 * Return Value    : None.
 * Date            : 2026.11.09
 ******************************************************************************/
void patchAddress(QJsonObject *before, QJsonObject *after, const QString &key,
                   const QString &field, SourceUpdates *updates) //20261109-0 add
{
    if (before->value(key) != after->value(key)) {
        updates->address(field, after->value(key).toString());
    }
    before->remove(key);
    after->remove(key);
}

/******************************************************************************
 * Function Name   : patchCondition
 * Description     : Apply the recovered condition bitmask, address, level and numeric source mapping.
 * Input Parameters: before, after, prefix, touch, updates
 * Return Value    : True when all edited condition properties have a native representation.
 * Date            : 2026.11.09
 ******************************************************************************/
bool patchCondition(QJsonObject before, QJsonObject after, const QString &prefix,
                     bool touch, SourceUpdates *updates) //20261109-0 add
{
    const int nativeTypes[5] = {4, 5, 2, 3, 8};
    QString gate;
    QString numeric;
    QString numberType;
    QString key;
    QStringList flags;
    QJsonObject blankTexts;
    int bits;
    int i;
    bool activateBit;
    bool activateWord;
    bool activateLevel;

    gate = prefix + (touch ? QStringLiteral("common.touch") : QStringLiteral("common.visibility"));
    numeric = prefix + (touch ? QStringLiteral("common.78") : QStringLiteral("common.c8"));
    numberType = prefix + (touch ? QStringLiteral("common.a8.2") : QStringLiteral("common.78.3"));
    blankTexts.insert(QStringLiteral("中文"), QString());
    // Empty condition captions have no source field; both editor representations are equivalent.
    if ((before.value(QStringLiteral("texts")).toObject().isEmpty() || before.value(QStringLiteral("texts")).toObject() == blankTexts) &&
        (after.value(QStringLiteral("texts")).toObject().isEmpty() || after.value(QStringLiteral("texts")).toObject() == blankTexts)) {
        before.remove(QStringLiteral("texts"));
        after.remove(QStringLiteral("texts"));
    }
    activateBit = after.value(QStringLiteral("visibilityEnabled")).toBool() && after.value(QStringLiteral("bitEnabled")).toBool() &&
                  (!before.value(QStringLiteral("visibilityEnabled")).toBool() || !before.value(QStringLiteral("bitEnabled")).toBool());
    activateWord = after.value(QStringLiteral("visibilityEnabled")).toBool() && after.value(QStringLiteral("wordEnabled")).toBool() &&
                   (!before.value(QStringLiteral("visibilityEnabled")).toBool() || !before.value(QStringLiteral("wordEnabled")).toBool());
    activateLevel = after.value(QStringLiteral("visibilityEnabled")).toBool() && after.value(QStringLiteral("levelEnabled")).toBool() &&
                    (!before.value(QStringLiteral("visibilityEnabled")).toBool() || !before.value(QStringLiteral("levelEnabled")).toBool());
    if (activateBit) {
        updates->address(prefix + (touch ? QStringLiteral("common.40") : QStringLiteral("common.90")), after.value(QStringLiteral("bitAddress")).toString());
        updates->set(prefix + (touch ? QStringLiteral("common.58.0") : QStringLiteral("common.a8.0")), after.value(QStringLiteral("bitState")).toBool());
    }
    if (activateWord) {
        updates->address(prefix + (touch ? QStringLiteral("common.60") : QStringLiteral("common.b0")), after.value(QStringLiteral("wordAddress")).toString());
        updates->set(numberType, nativeTypes[after.value(QStringLiteral("dataType")).toInt()]);
        updates->set(numeric + QStringLiteral(".1"), after.value(QStringLiteral("compareValue")).toString());
        updates->set(numeric + QStringLiteral(".2"), after.value(QStringLiteral("tolerance")).toString());
        updates->set(numeric + QStringLiteral(".0"), after.value(QStringLiteral("comparison")).toInt());
    }
    if (activateLevel) {
        updates->set(prefix + (touch ? QStringLiteral("common.58.1") : QStringLiteral("common.a8.1")), after.value(QStringLiteral("minimumLevel")).toInt() - 1);
    }
    patchScalar(&before, &after, QStringLiteral("visibilityEnabled"), gate + QStringLiteral(".0"), updates);
    flags = QStringList{QStringLiteral("bitEnabled"), QStringLiteral("wordEnabled"), QStringLiteral("levelEnabled")};
    if (before.value(flags.at(0)) != after.value(flags.at(0)) ||
        before.value(flags.at(1)) != after.value(flags.at(1)) ||
        before.value(flags.at(2)) != after.value(flags.at(2))) {
        bits = (after.value(flags.at(0)).toBool() ? 4 : 0) |
               (after.value(flags.at(1)).toBool() ? 2 : 0) |
               (after.value(flags.at(2)).toBool() ? 1 : 0);
        updates->set(gate + QStringLiteral(".1"), bits);
    }
    for (i = 0; i < flags.size(); ++i) {
        before.remove(flags.at(i));
        after.remove(flags.at(i));
    }
    patchAddress(&before, &after, QStringLiteral("bitAddress"),
                 prefix + (touch ? QStringLiteral("common.40") : QStringLiteral("common.90")), updates);
    patchScalar(&before, &after, QStringLiteral("bitState"),
                prefix + (touch ? QStringLiteral("common.58.0") : QStringLiteral("common.a8.0")), updates);
    if (before.value(QStringLiteral("minimumLevel")) != after.value(QStringLiteral("minimumLevel"))) {
        updates->set(prefix + (touch ? QStringLiteral("common.58.1") : QStringLiteral("common.a8.1")),
                      after.value(QStringLiteral("minimumLevel")).toInt() - 1);
    }
    before.remove(QStringLiteral("minimumLevel"));
    after.remove(QStringLiteral("minimumLevel"));
    patchAddress(&before, &after, QStringLiteral("wordAddress"),
                 prefix + (touch ? QStringLiteral("common.60") : QStringLiteral("common.b0")), updates);
    if (before.value(QStringLiteral("dataType")) != after.value(QStringLiteral("dataType"))) {
        updates->set(numberType, nativeTypes[after.value(QStringLiteral("dataType")).toInt()]);
    }
    before.remove(QStringLiteral("dataType"));
    after.remove(QStringLiteral("dataType"));
    patchScalar(&before, &after, QStringLiteral("compareValue"), numeric + QStringLiteral(".1"), updates);
    patchScalar(&before, &after, QStringLiteral("tolerance"), numeric + QStringLiteral(".2"), updates);
    patchScalar(&before, &after, QStringLiteral("comparison"), numeric + QStringLiteral(".0"), updates);
    return before == after;
}

/******************************************************************************
 * Function Name   : patchState
 * Description     : Update verified native state text, font size, colors, image path and flash fields.
 * Input Parameters: before, after, prefix, state, languages, updates
 * Return Value    : True when no unimplemented visual property was changed.
 * Date            : 2026.11.09
 ******************************************************************************/
bool patchState(QJsonObject before, QJsonObject after, const QString &prefix,
                 int state, const QStringList &languages, SourceUpdates *updates) //20261109-0 add
{
    QJsonObject beforeText;
    QJsonObject afterText;
    QJsonObject beforeLanguages;
    QJsonObject afterLanguages;
    QString row;
    QString picture;
    QString text;
    QString path;
    QString list;
    QString languageName;
    QByteArray languageBytes;
    SourceUpdates rowUpdates(updates->document);
    QStringList sourceLanguages;
    QStringList keys;
    qsizetype listStart;
    qsizetype listEnd;
    int language;
    int sourceIndex;
    int i;
    bool textChanged;
    bool lamp; //20261109-8 add
    bool operationButton; //20261127-5 add
    bool sharedLanguage;
    bool previewState;

    lamp = updates->document.value(prefix + QStringLiteral("switch.mode")).toInt() == 4;
    operationButton = updates->document.value(prefix + QStringLiteral("switch.mode")).toInt() <= 1;
    sharedLanguage = after.value(QStringLiteral("sameLanguage")).toBool(); //20261127-5 change
    previewState = lamp ? updates->document.value(prefix + QStringLiteral("switch.274.1")).toInt() == state : state == 0;
    row = SourceDocument::indexed(SourceDocument::indexed(prefix + QStringLiteral("switch.290"), state), 0);
    picture = SourceDocument::indexed(prefix + QStringLiteral("switch.294"), state);
    beforeText = before.value(QStringLiteral("text")).toObject();
    afterText = after.value(QStringLiteral("text")).toObject();
    beforeLanguages = beforeText.value(QStringLiteral("texts")).toObject();
    afterLanguages = afterText.value(QStringLiteral("texts")).toObject();
    if (operationButton && sharedLanguage && afterLanguages.contains(languages.first()) &&
        afterLanguages.value(languages.first()).toString() != after.value(QStringLiteral("sharedText")).toString()) //20261127-5 add
    {
        // The first native row is the shared caption. It has no second field for a different saved first-language draft.
        updates->error = QStringLiteral("位或字按钮的共用文字与第一语言草稿不同，原厂 .sm 无法同时保存两份文字。请保留 .ksp。");
        return false;
    }
    keys = afterLanguages.keys();
    for (i = 0; i < keys.size(); ++i) {
        if (!languages.contains(keys.at(i))) {
            return false;
        }
    }
    for (i = 0; i < updates->document.value(QStringLiteral("system.164.count")).toInt(); ++i) {
        sourceLanguages.append(updates->document.value(SourceDocument::indexed(QStringLiteral("system.164"), i)).toString());
    }
    textChanged = beforeLanguages != afterLanguages || before.value(QStringLiteral("sharedText")) != after.value(QStringLiteral("sharedText")) ||
                  sourceLanguages != languages || before.value(QStringLiteral("sameLanguage")) != after.value(QStringLiteral("sameLanguage")); //20261127-5 change
    if (textChanged || beforeText.value(QStringLiteral("fontFamily")) != afterText.value(QStringLiteral("fontFamily")) ||
        beforeText.value(QStringLiteral("fontSize")) != afterText.value(QStringLiteral("fontSize")) ||
        beforeText.value(QStringLiteral("textColor")) != afterText.value(QStringLiteral("textColor"))) {
        list = SourceDocument::indexed(prefix + QStringLiteral("switch.290"), state);
        listStart = updates->document.values.value(list + QStringLiteral(".count")).start;
        listEnd = updates->document.values.value(SourceDocument::indexed(list, sourceLanguages.size() - 1) + QStringLiteral(".4")).end;
        appendWord(&languageBytes, static_cast<u32>(languages.size()));
        for (language = 0; language < languages.size(); ++language) {
            languageName = languages.at(language);
            sourceIndex = sourceLanguages.indexOf(languageName);
            row = SourceDocument::indexed(list, sourceIndex >= 0 ? sourceIndex : 0);
            text = sharedLanguage ? after.value(QStringLiteral("sharedText")).toString() : afterLanguages.value(languageName).toString(); //20261109-8 change
            if (operationButton && sharedLanguage && language > 0 && afterLanguages.contains(languageName)) //20261127-5 add
            {
                // Secondary native rows retain their own drafts even while the control displays the shared first row.
                text = afterLanguages.value(languageName).toString();
            }
            if (language == 0 && beforeLanguages == afterLanguages && before.value(QStringLiteral("sharedText")) != after.value(QStringLiteral("sharedText"))) {
                text = after.value(QStringLiteral("sharedText")).toString();
            }
            rowUpdates.replacements.clear();
            if (text != updates->document.value(row + QStringLiteral(".4")).toString()) {
                rowUpdates.set(row + QStringLiteral(".4"), text);
            }
            if (beforeText.value(QStringLiteral("fontFamily")) != afterText.value(QStringLiteral("fontFamily"))) {
                rowUpdates.set(row + QStringLiteral(".1"), afterText.value(QStringLiteral("fontFamily")).toString());
            }
            if (beforeText.value(QStringLiteral("fontSize")) != afterText.value(QStringLiteral("fontSize"))) {
                rowUpdates.set(row + QStringLiteral(".3"), afterText.value(QStringLiteral("fontSize")).toInt());
            }
            if (beforeText.value(QStringLiteral("textColor")) != afterText.value(QStringLiteral("textColor"))) {
                rowUpdates.set(row + QStringLiteral(".0"), QColor(afterText.value(QStringLiteral("textColor")).toString()));
            }
            languageBytes.append(rowUpdates.render(updates->document.values.value(row + QStringLiteral(".0")).start,
                                                    updates->document.values.value(row + QStringLiteral(".4")).end));
            if (!rowUpdates.error.isEmpty()) {
                updates->error = rowUpdates.error;
                return false;
            }
        }
        updates->replacements.insert(listStart, qMakePair(listEnd, languageBytes));
        if (previewState) {
            text = sharedLanguage ? after.value(QStringLiteral("sharedText")).toString() : afterLanguages.value(languages.first()).toString(); //20261109-8 change
            if (beforeLanguages == afterLanguages && before.value(QStringLiteral("sharedText")) != after.value(QStringLiteral("sharedText"))) {
                text = after.value(QStringLiteral("sharedText")).toString();
            }
            updates->set(prefix + QStringLiteral("text.head.4"), text);
        }
    }
    beforeText.remove(QStringLiteral("texts"));
    afterText.remove(QStringLiteral("texts"));
    before.remove(QStringLiteral("sharedText"));
    after.remove(QStringLiteral("sharedText"));
    before.remove(QStringLiteral("sameLanguage"));
    after.remove(QStringLiteral("sameLanguage"));
    if (beforeText.value(QStringLiteral("fontSize")) != afterText.value(QStringLiteral("fontSize")) &&
        std::floor(afterText.value(QStringLiteral("fontSize")).toDouble()) != afterText.value(QStringLiteral("fontSize")).toDouble()) {
        return false;
    }
    if (previewState && beforeText.value(QStringLiteral("fontSize")) != afterText.value(QStringLiteral("fontSize"))) {
        updates->set(prefix + QStringLiteral("font.tail.1"), afterText.value(QStringLiteral("fontSize")).toInt());
    }
    if (previewState && beforeText.value(QStringLiteral("fontFamily")) != afterText.value(QStringLiteral("fontFamily"))) {
        updates->set(prefix + QStringLiteral("font.family"), afterText.value(QStringLiteral("fontFamily")).toString());
    }
    beforeText.remove(QStringLiteral("fontFamily")); afterText.remove(QStringLiteral("fontFamily"));
    beforeText.remove(QStringLiteral("fontSize")); afterText.remove(QStringLiteral("fontSize"));
    if (beforeText.value(QStringLiteral("textColor")) != afterText.value(QStringLiteral("textColor"))) {
        if (previewState) {
            updates->set(prefix + QStringLiteral("text.tail.0"), QColor(afterText.value(QStringLiteral("textColor")).toString()));
        }
    }
    beforeText.remove(QStringLiteral("textColor"));
    afterText.remove(QStringLiteral("textColor"));
    if (!after.value(QStringLiteral("useImage")).toBool() && !after.value(QStringLiteral("transparent")).toBool() &&
        afterText.value(QStringLiteral("style")).toInt() == 1 &&
        (afterText.value(QStringLiteral("backgroundColor")) == after.value(QStringLiteral("background")) ||
         afterText.value(QStringLiteral("backgroundColor")) == beforeText.value(QStringLiteral("backgroundColor")))) //20261127-5 add
    {
        // Older fixtures carried the generic solid-caption style with either its default white or the shape color. The painter clears it before drawing the caption.
        afterText.insert(QStringLiteral("style"), 0);
    }
    if (beforeText != afterText) {
        return false;
    }
    before.remove(QStringLiteral("text"));
    after.remove(QStringLiteral("text"));
    patchScalar(&before, &after, QStringLiteral("flash"), picture + QStringLiteral(".2"), updates);
    patchScalar(&before, &after, QStringLiteral("opacity"), picture + QStringLiteral(".3"), updates);
    if (before.value(QStringLiteral("background")) != after.value(QStringLiteral("background"))) {
        updates->set(picture + QStringLiteral(".4"), QColor(after.value(QStringLiteral("background")).toString()));
    }
    before.remove(QStringLiteral("background"));
    after.remove(QStringLiteral("background"));
    if (before.value(QStringLiteral("picture")) != after.value(QStringLiteral("picture")) ||
        before.value(QStringLiteral("useImage")) != after.value(QStringLiteral("useImage"))) {
        path = after.value(QStringLiteral("picture")).toString();
        if (!(path.isEmpty() && !after.value(QStringLiteral("useImage")).toBool()) &&
                   !path.startsWith(QStringLiteral(":/btn/images/"))) { //20261127-5 change: Kind three does not look up a KVG; an empty dormant name is a valid Qt string.
            if (path.contains(QLatin1Char('/')) || path.contains(QLatin1Char('\\')) || !path.endsWith(QStringLiteral(".kvg"))) {
                return false;
            }
            path.prepend(QStringLiteral(":/btn/images/"));
        }
        updates->set(picture + QStringLiteral(".0"), after.value(QStringLiteral("useImage")).toBool() ? 1 : 3);
        updates->set(picture + QStringLiteral(".1"), path);
        if (previewState && updates->document.values.contains(prefix + QStringLiteral("pixmap.0"))) { //20261109-8 change
            updates->set(prefix + QStringLiteral("pixmap.0"), path);
        }
    }
    before.remove(QStringLiteral("useImage")); after.remove(QStringLiteral("useImage"));
    before.remove(QStringLiteral("picture"));
    after.remove(QStringLiteral("picture"));
    before.remove(QStringLiteral("effect3d"));
    after.remove(QStringLiteral("effect3d"));
    before.remove(QStringLiteral("transparent"));
    after.remove(QStringLiteral("transparent"));
    return before == after;
}

#include "native_message_source.cpp.inc" //20261128-23 add
#include "native_scale_source.cpp.inc" //20261128-28 add
#include "native_scale_draft.cpp.inc" //20261128-35 add
#include "native_chart_source.cpp.inc" //20261128-32 add
#include "native_slider_source.cpp.inc" //20261129-23 add
#include "native_alarm_source.cpp.inc" //20261129-21 add
#include "native_data_group_source.cpp.inc" //20261129-26 add
#include "native_trend_source.cpp.inc" //20261201-1 add
#include "native_xy_curve_source.cpp.inc" //20261201-1 add
#include "native_flow_source.cpp.inc" //20261130-1 add
#include "native_dropdown_source.cpp.inc" //20261130-2 add
#include "native_wheel_source.cpp.inc" //20261130-3 add
#include "native_move_track_source.cpp.inc" //20261130-4 add
#include "native_multi_function_source.cpp.inc" //20261130-5 add
#include "native_history_data_source.cpp.inc" //20261129-27 add
#include "native_history_trend_source.cpp.inc" //20261130-6 add
#include "native_recipe_source.cpp.inc" //20261130-7 add
#include "native_image_display_source.cpp.inc" //20261127-14 add

/******************************************************************************
 * Function Name   : patchStaticText
 * Description     : Update native static titles, verified typography, colors, geometry and visibility conditions.
 * Input Parameters: original, current, prefix, languages, updates
 * Return Value    : True when every model difference has a supported native representation.
 * Date            : 2026.11.09
 ******************************************************************************/
bool patchStaticText(const HmiObject &original, const HmiObject &current, const QString &prefix, const QStringList &languages,
                       SourceUpdates *updates) //20261109-0 add
{
    StaticTextProperties properties;
    QJsonObject before;
    QJsonObject after;
    QJsonObject condition;
    QJsonObject beforeObject;
    QJsonObject afterObject;
    QStringList conditionKeys;
    QStringList colorKeys;
    QStringList fontKeys;
    QString key;
    QString row;
    QString text;
    QByteArray fontBytes;
    QByteArray languageBytes;
    QDataStream fontStream(&fontBytes, QIODevice::WriteOnly);
    QFont font;
    bool fontChanged;
    int i;
    int flags;
    int language;
    int sourceIndex;
    QStringList sourceLanguages;
    QStringList keys;
    QString languageRow;
    QString firstRow;
    QString fieldName;
    QString firstFieldName;
    QString primaryText;
    SourceUpdates rowUpdates(updates->document);
    SourceField sourceField;
    qsizetype listStart;
    qsizetype listEnd;
    QMap<qsizetype, QPair<qsizetype, QByteArray>>::iterator replacement;
    const int languageFields[] = {0, 1, 5, 6, 7, 8, 9, 10, 12, 13, 14, 15, 16, 3}; //20261128-10 change
    const int graphicAlignment[] = {5, 4, 6};
    qsizetype fontStart;
    qsizetype fontEnd;

    properties = current.staticText;
    if (!properties.validate(&updates->error) || !current.hasStaticTextProperties ||
        std::floor(properties.fontSize) != properties.fontSize ||
        std::floor(properties.spacing) != properties.spacing ||
        properties.fontFamily != original.staticText.fontFamily) {
        return false;
    }
    keys = properties.languageTexts.keys();
    for (i = 0; i < keys.size(); ++i) {
        if (!languages.contains(keys.at(i))) {
            return false;
        }
    }
    before = original.staticText.toJson();
    after = properties.toJson();
    condition = before;
    conditionKeys = QStringList{QStringLiteral("visibilityEnabled"), QStringLiteral("bitEnabled"), QStringLiteral("bitAddress"),
                                QStringLiteral("bitState"), QStringLiteral("levelEnabled"), QStringLiteral("minimumLevel"),
                                QStringLiteral("wordEnabled"), QStringLiteral("wordAddress"), QStringLiteral("dataType"),
                                QStringLiteral("comparison"), QStringLiteral("compareValue"), QStringLiteral("tolerance")};
    for (i = 0; i < conditionKeys.size(); ++i) {
        condition.insert(conditionKeys.at(i), after.value(conditionKeys.at(i)));
    }
    if (!patchCondition(before, condition, prefix, false, updates)) {
        return false;
    }
    for (i = 0; i < conditionKeys.size(); ++i) {
        before.remove(conditionKeys.at(i));
        after.remove(conditionKeys.at(i));
    }
    row = SourceDocument::indexed(prefix + QStringLiteral("static.194"), 0);
    text = properties.languageTexts.value(languages.first());
    if (text == original.staticText.languageTexts.value(languages.first()) && current.text != original.text) {
        text = current.text;
    } else if (current.text != original.text && current.text != text) {
        return false;
    }
    primaryText = text;
    if (text != original.text) {
        updates->set(row + QStringLiteral(".10"), text);
        updates->set(prefix + QStringLiteral("static.head.5"), text);
        updates->set(prefix + QStringLiteral("text.head.4"), text);
    }
    before.remove(QStringLiteral("texts"));
    after.remove(QStringLiteral("texts"));
    fontKeys = QStringList{QStringLiteral("fontSize"), QStringLiteral("spacing"), QStringLiteral("bold"),
                           QStringLiteral("italic"), QStringLiteral("underline")};
    fontChanged = false;
    for (i = 0; i < fontKeys.size(); ++i) {
        fontChanged = fontChanged || before.value(fontKeys.at(i)) != after.value(fontKeys.at(i));
    }
    if (fontChanged) {
        font.setFamily(properties.fontFamily);
        font.setPixelSize(qRound(properties.fontSize));
        font.setBold(properties.bold);
        font.setItalic(properties.italic);
        font.setUnderline(properties.underline);
        font.setLetterSpacing(QFont::AbsoluteSpacing, properties.spacing);
        fontStream.setVersion(QDataStream::Qt_4_8);
        fontStream << font;
        fontStart = updates->document.values.value(prefix + QStringLiteral("font.family")).start;
        fontEnd = updates->document.values.value(prefix + QStringLiteral("font.tail.10")).end;
        updates->replacements.insert(fontStart, qMakePair(fontEnd, fontBytes));
        updates->set(row + QStringLiteral(".5"), qRound(properties.fontSize));
        updates->set(prefix + QStringLiteral("static.head.7"), qRound(properties.fontSize));
        updates->set(row + QStringLiteral(".16"), qRound(properties.spacing));
        updates->set(prefix + QStringLiteral("static.head.24"), qRound(properties.spacing));
        updates->set(row + QStringLiteral(".1"), properties.bold);
        updates->set(row + QStringLiteral(".6"), properties.italic);
        updates->set(row + QStringLiteral(".9"), properties.underline);
        updates->set(prefix + QStringLiteral("static.head.14"), properties.bold);
        updates->set(prefix + QStringLiteral("static.head.15"), properties.italic);
        updates->set(prefix + QStringLiteral("static.head.16"), properties.underline);
        flags = (properties.bold ? 1 : 0) | (properties.italic ? 2 : 0) | (properties.underline ? 8 : 0);
        updates->set(prefix + QStringLiteral("static.head.3"), flags);
    }
    for (i = 0; i < fontKeys.size(); ++i) {
        before.remove(fontKeys.at(i));
        after.remove(fontKeys.at(i));
    }
    patchScalar(&before, &after, QStringLiteral("adaptive"), row + QStringLiteral(".0"), updates);
    if (properties.adaptive != original.staticText.adaptive) {
        updates->set(prefix + QStringLiteral("static.head.0"), properties.adaptive);
    }
    patchScalar(&before, &after, QStringLiteral("alignment"), prefix + QStringLiteral("static.head.2"), updates);
    if (properties.alignment != original.staticText.alignment) {
        // The cached text child and every language row store a graphics code rather than the combo index.
        updates->set(prefix + QStringLiteral("text.tail.3"), graphicAlignment[properties.alignment]); //20261128-10 change
        updates->set(row + QStringLiteral(".8"), graphicAlignment[properties.alignment]);
    }
    colorKeys = QStringList{QStringLiteral("textColor"), QStringLiteral("backgroundColor"), QStringLiteral("foregroundColor")};
    for (i = 0; i < colorKeys.size(); ++i) {
        key = colorKeys.at(i);
        if (before.value(key) != after.value(key)) {
            if (QColor(after.value(key).toString()).alpha() != 255) {
                return false;
            }
            updates->set(row + (i == 0 ? QStringLiteral(".7") : i == 1 ? QStringLiteral(".12") : QStringLiteral(".13")),
                           QColor(after.value(key).toString()).name(QColor::HexRgb));
            updates->set(prefix + QStringLiteral("text.tail.") + QString::number(i), QColor(after.value(key).toString()));
            if (i == 0) {
                updates->set(prefix + QStringLiteral("static.head.8"), QColor(after.value(key).toString()).name(QColor::HexRgb));
            } else {
                updates->set(prefix + QStringLiteral("rectangle.") + QString::number(i == 1 ? 6 : 7), QColor(after.value(key).toString()));
                updates->set(prefix + (i == 1 ? QStringLiteral("static.head.12") : QStringLiteral("static.head.11")),
                               QStringLiteral("%1+%2+%3").arg(QColor(after.value(key).toString()).red())
                                   .arg(QColor(after.value(key).toString()).green()).arg(QColor(after.value(key).toString()).blue()));
            }
        }
        before.remove(key);
        after.remove(key);
    }
    patchScalar(&before, &after, QStringLiteral("style"), row + QStringLiteral(".15"), updates);
    if (properties.style != original.staticText.style) {
        updates->set(prefix + QStringLiteral("static.head.10"), properties.style);
        updates->set(prefix + QStringLiteral("text.tail.4"), properties.style); //20261128-10 change
        updates->set(prefix + QStringLiteral("rectangle.8"), properties.style);
    }
    patchScalar(&before, &after, QStringLiteral("opacity"), row + QStringLiteral(".14"), updates);
    if (properties.opacity != original.staticText.opacity) {
        updates->set(prefix + QStringLiteral("static.head.4"), properties.opacity);
        updates->set(prefix + QStringLiteral("text.tail.7"), properties.opacity);
    }
    if (before != after) {
        return false;
    }
    for (i = 0; i < updates->document.value(QStringLiteral("system.164.count")).toInt(); ++i) {
        sourceLanguages.append(updates->document.value(SourceDocument::indexed(QStringLiteral("system.164"), i)).toString());
    }
    firstRow = SourceDocument::indexed(prefix + QStringLiteral("static.194"), 0);
    listStart = updates->document.values.value(prefix + QStringLiteral("static.194.count")).start;
    listEnd = updates->document.values.value(SourceDocument::indexed(prefix + QStringLiteral("static.194"), sourceLanguages.size() - 1) + QStringLiteral(".16")).end;
    appendWord(&languageBytes, static_cast<u32>(languages.size()));
    for (language = 0; language < languages.size(); ++language) {
        sourceIndex = sourceLanguages.indexOf(languages.at(language));
        languageRow = SourceDocument::indexed(prefix + QStringLiteral("static.194"), sourceIndex >= 0 ? sourceIndex : 0);
        rowUpdates.replacements = updates->replacements;
        for (int styleField : languageFields) {
            firstFieldName = firstRow + QLatin1Char('.') + QString::number(styleField);
            fieldName = languageRow + QLatin1Char('.') + QString::number(styleField);
            sourceField = updates->document.values.value(firstFieldName);
            if (styleField != 10 && updates->replacements.contains(sourceField.start)) {
                sourceField = updates->document.values.value(fieldName);
                rowUpdates.replacements.insert(sourceField.start, qMakePair(sourceField.end,
                    updates->replacements.value(updates->document.values.value(firstFieldName).start).second));
            }
        }
        text = language == 0 ? primaryText : properties.languageTexts.value(languages.at(language));
        if (text != updates->document.value(languageRow + QStringLiteral(".10")).toString()) {
            rowUpdates.set(languageRow + QStringLiteral(".10"), text);
        }
        languageBytes.append(rowUpdates.render(updates->document.values.value(languageRow + QStringLiteral(".0")).start,
                                                updates->document.values.value(languageRow + QStringLiteral(".16")).end));
        if (!rowUpdates.error.isEmpty()) {
            updates->error = rowUpdates.error;
            return false;
        }
    }
    replacement = updates->replacements.lowerBound(listStart);
    while (replacement != updates->replacements.end() && replacement.key() < listEnd) {
        replacement = updates->replacements.erase(replacement);
    }
    updates->replacements.insert(listStart, qMakePair(listEnd, languageBytes));
    beforeObject = original.toJson();
    afterObject = current.toJson();
    beforeObject.remove(QStringLiteral("staticText"));
    afterObject.remove(QStringLiteral("staticText"));
    beforeObject.remove(QStringLiteral("text"));
    afterObject.remove(QStringLiteral("text"));
    patchScalar(&beforeObject, &afterObject, QStringLiteral("name"), prefix + QStringLiteral("group.metadata-name"), updates);
    patchScalar(&beforeObject, &afterObject, QStringLiteral("layer"), prefix + QStringLiteral("z"), updates);
    if (current.geometry != original.geometry || current.subpixelOffset != original.subpixelOffset) { //20261125-83 change
        if (current.geometry.width() < 1 || current.geometry.height() < 1 ||
            current.geometry.width() > 4096 || current.geometry.height() > 4096) {
            return false;
        }
        updates->set(prefix + QStringLiteral("rectangle.0"), 0.0);
        updates->set(prefix + QStringLiteral("rectangle.1"), 0.0);
        updates->set(prefix + QStringLiteral("rectangle.2"), current.geometry.width());
        updates->set(prefix + QStringLiteral("rectangle.3"), current.geometry.height());
        updates->set(prefix + QStringLiteral("rectangle.9"), current.geometry.x() + current.subpixelOffset.x());
        updates->set(prefix + QStringLiteral("rectangle.10"), current.geometry.y() + current.subpixelOffset.y());
        updates->set(prefix + QStringLiteral("text.head.0"), 0.0);
        updates->set(prefix + QStringLiteral("text.head.1"), 0.0);
        updates->set(prefix + QStringLiteral("text.head.2"), current.geometry.width());
        updates->set(prefix + QStringLiteral("text.head.3"), current.geometry.height());
        updates->set(prefix + QStringLiteral("text.tail.10"), current.geometry.x() + current.subpixelOffset.x());
        updates->set(prefix + QStringLiteral("text.tail.11"), current.geometry.y() + current.subpixelOffset.y());
    }
    beforeObject.remove(QStringLiteral("x")); afterObject.remove(QStringLiteral("x"));
    beforeObject.remove(QStringLiteral("y")); afterObject.remove(QStringLiteral("y"));
    beforeObject.remove(QStringLiteral("subpixelX")); afterObject.remove(QStringLiteral("subpixelX"));
    beforeObject.remove(QStringLiteral("subpixelY")); afterObject.remove(QStringLiteral("subpixelY"));
    beforeObject.remove(QStringLiteral("width")); afterObject.remove(QStringLiteral("width"));
    beforeObject.remove(QStringLiteral("height")); afterObject.remove(QStringLiteral("height"));
    return beforeObject == afterObject;
}

/******************************************************************************
 * Function Name   : patchButton
 * Description     : Apply supported bit-button edits and reject every unconsumed model difference.
 * Input Parameters: original, current, prefix, languages, updates
 * Return Value    : True for a fully represented native source update.
 * Date            : 2026.11.09
 ******************************************************************************/
bool patchButton(const HmiObject &original, const HmiObject &current, const QString &prefix, const QStringList &languages,
                   SourceUpdates *updates) //20261109-0 add
{
    const int nativeTypes[5] = {4, 5, 2, 3, 8};
    QJsonObject before;
    QJsonObject after;
    QJsonObject beforeObject;
    QJsonObject afterObject;
    BitButtonProperties oldProperties;
    BitButtonProperties properties;
    QString currentMonitor;
    QString oldMonitor;
    int flags;
    int stateCount;
    int state;
    bool effect3d;
    bool transparent;

    oldProperties = original.bitButton;
    properties = current.bitButton;
    before = oldProperties.toJson();
    after = properties.toJson();
    if (properties.macroEnabled != oldProperties.macroEnabled) {
        updates->set(prefix + QStringLiteral("switch.22c.1"), properties.macroEnabled);
    }
    if (properties.macroName != oldProperties.macroName || (properties.macroEnabled && !oldProperties.macroEnabled)) {
        updates->set(prefix + QStringLiteral("switch.22c.0"), 1);
        updates->set(prefix + QStringLiteral("switch.22c.2"), properties.macroName);
        updates->set(prefix + QStringLiteral("switch.22c.3"), properties.macroName.isEmpty() ? QString() : QStringLiteral("MACRO_MAIN"));
        updates->set(prefix + QStringLiteral("switch.22c.4"), 1);
    }
    before.remove(QStringLiteral("macroEnabled")); after.remove(QStringLiteral("macroEnabled"));
    before.remove(QStringLiteral("macroName")); after.remove(QStringLiteral("macroName"));
    if (properties.operation != oldProperties.operation) {
        updates->set(prefix + QStringLiteral("switch.144.0"), properties.operation);
        updates->set(prefix + QStringLiteral("switch.144.1"), properties.operation == 0 ? 255 : 0);
        updates->set(prefix + QStringLiteral("switch.144.2"), properties.operation == 0 ? 255 : 0);
        updates->set(prefix + QStringLiteral("switch.144.3"), properties.operation == 0 ? -1 : 0);
    }
    before.remove(QStringLiteral("operation"));
    after.remove(QStringLiteral("operation"));
    if (properties.indicator != oldProperties.indicator || properties.dualMonitor != oldProperties.dualMonitor) {
        stateCount = updates->document.value(prefix + QStringLiteral("switch.290.count")).toInt();
        if ((properties.indicator ? 2 : 1) != stateCount) {
            return false;
        }
        updates->set(prefix + QStringLiteral("switch.248.5"), properties.indicator ? (properties.dualMonitor ? 1 : 2) : 0);
    }
    before.remove(QStringLiteral("indicator"));
    after.remove(QStringLiteral("indicator"));
    before.remove(QStringLiteral("dualMonitor"));
    after.remove(QStringLiteral("dualMonitor"));
    patchScalar(&before, &after, QStringLiteral("monitorSame"), prefix + QStringLiteral("switch.248.2"), updates);
    patchScalar(&before, &after, QStringLiteral("monitorType"), prefix + QStringLiteral("switch.248.0"), updates);
    patchScalar(&before, &after, QStringLiteral("bitIndex"), prefix + QStringLiteral("switch.248.1"), updates);
    currentMonitor = properties.monitorType == 0 ? properties.monitorBitAddress : properties.monitorWordAddress;
    oldMonitor = oldProperties.monitorType == 0 ? oldProperties.monitorBitAddress : oldProperties.monitorWordAddress;
    if (currentMonitor != oldMonitor || properties.monitorType != oldProperties.monitorType) {
        updates->address(prefix + QStringLiteral("switch.254"), currentMonitor);
    }
    if (properties.monitorType == 0 && properties.monitorWordAddress != oldProperties.monitorWordAddress) {
        return false;
    }
    if (properties.monitorType == 1 && properties.monitorBitAddress != oldProperties.monitorBitAddress) {
        return false;
    }
    before.remove(QStringLiteral("monitorBitAddress"));
    after.remove(QStringLiteral("monitorBitAddress"));
    before.remove(QStringLiteral("monitorWordAddress"));
    after.remove(QStringLiteral("monitorWordAddress"));
    patchScalar(&before, &after, QStringLiteral("notice"), prefix + QStringLiteral("common.58.2"), updates);
    if (properties.notice && properties.noticeBit && (!oldProperties.notice || !oldProperties.noticeBit)) {
        updates->address(prefix + QStringLiteral("common.e4"), properties.noticeBitAddress);
        updates->set(prefix + QStringLiteral("common.58.3"), properties.noticeBitValue);
    }
    if (properties.notice && properties.noticeWord && (!oldProperties.notice || !oldProperties.noticeWord)) {
        updates->address(prefix + QStringLiteral("common.fc"), properties.noticeWordAddress);
        updates->set(prefix + QStringLiteral("common.c8.4"), nativeTypes[properties.noticeWordType]);
        updates->set(prefix + QStringLiteral("common.118.0"), properties.noticeWordValue);
    }
    if (properties.noticeBit != oldProperties.noticeBit || properties.noticeWord != oldProperties.noticeWord) {
        flags = (properties.noticeBit ? 1 : 0) | (properties.noticeWord ? 2 : 0);
        updates->set(prefix + QStringLiteral("common.c8.3"), flags);
    }
    before.remove(QStringLiteral("noticeBit"));
    after.remove(QStringLiteral("noticeBit"));
    before.remove(QStringLiteral("noticeWord"));
    after.remove(QStringLiteral("noticeWord"));
    patchAddress(&before, &after, QStringLiteral("noticeBitAddress"), prefix + QStringLiteral("common.e4"), updates);
    patchAddress(&before, &after, QStringLiteral("noticeWordAddress"), prefix + QStringLiteral("common.fc"), updates);
    patchScalar(&before, &after, QStringLiteral("noticeBitValue"), prefix + QStringLiteral("common.58.3"), updates);
    if (properties.noticeWordType != oldProperties.noticeWordType) {
        updates->set(prefix + QStringLiteral("common.c8.4"), nativeTypes[properties.noticeWordType]);
    }
    before.remove(QStringLiteral("noticeWordType"));
    after.remove(QStringLiteral("noticeWordType"));
    patchScalar(&before, &after, QStringLiteral("noticeWordValue"), prefix + QStringLiteral("common.118.0"), updates);
    patchScalar(&before, &after, QStringLiteral("pressTimeEnabled"), prefix + QStringLiteral("common.118.1"), updates);
    patchScalar(&before, &after, QStringLiteral("pressTime"), prefix + QStringLiteral("common.118.2"), updates);
    if (!patchCondition(before.value(QStringLiteral("touch")).toObject(), after.value(QStringLiteral("touch")).toObject(), prefix, true, updates) ||
        !patchCondition(before.value(QStringLiteral("visibility")).toObject(), after.value(QStringLiteral("visibility")).toObject(), prefix, false, updates)) {
        return false;
    }
    before.remove(QStringLiteral("touch"));
    after.remove(QStringLiteral("touch"));
    before.remove(QStringLiteral("visibility"));
    after.remove(QStringLiteral("visibility"));
    effect3d = properties.states[0].effect3d;
    transparent = properties.states[0].transparent;
    if (properties.states[1].effect3d != effect3d || properties.states[1].transparent != transparent) {
        return false;
    }
    if (effect3d != oldProperties.states[0].effect3d) {
        updates->set(prefix + QStringLiteral("switch.tail.0"), effect3d);
    }
    if (transparent != oldProperties.states[0].transparent) {
        updates->set(prefix + QStringLiteral("switch.tail.7"), transparent);
    }
    stateCount = updates->document.value(prefix + QStringLiteral("switch.290.count")).toInt();
    if (updates->document.value(prefix + QStringLiteral("switch.mode")).toInt() <= 1) //20261127-5 add
    {
        // V122 writes SwitchItem +0x22f once for all states. Historical KSPs may request two incompatible per-state flags.
        if (stateCount == 2 && properties.states[0].sameLanguage != properties.states[1].sameLanguage)
        {
            updates->error = QStringLiteral("位或字按钮的两个状态使用了不同的同文开关，原厂 .sm 只保存一个，请统一设置或保存为 .ksp。");
            return false;
        }
        if (properties.states[0].sameLanguage != oldProperties.states[0].sameLanguage)
        {
            updates->set(prefix + QStringLiteral("switch.tail.4"), properties.states[0].sameLanguage);
        }
    }
    if (updates->document.value(prefix + QStringLiteral("switch.mode")).toInt() == 4 ||
        updates->document.value(prefix + QStringLiteral("switch.mode")).toInt() == 5) { //20261129-9 change: Independent models own the remaining state rows.
        stateCount = qMin(stateCount, 2);
    }
    for (state = 0; state < stateCount; ++state) {
        if (!patchState(oldProperties.states[state].toJson(), properties.states[state].toJson(), prefix, state, languages, updates)) {
            return false;
        }
    }
    before.remove(QStringLiteral("states"));
    after.remove(QStringLiteral("states"));
    if (before != after) {
        return false;
    }
    beforeObject = original.toJson();
    afterObject = current.toJson();
    beforeObject.remove(QStringLiteral("bitButton"));
    afterObject.remove(QStringLiteral("bitButton"));
    patchAddress(&beforeObject, &afterObject, QStringLiteral("address"), prefix + QStringLiteral("switch.12c"), updates);
    if (properties.monitorSame && current.address != original.address) {
        updates->address(prefix + QStringLiteral("switch.254"), current.address);
    }
    patchScalar(&beforeObject, &afterObject, QStringLiteral("name"), prefix + QStringLiteral("group.metadata-name"), updates);
    patchScalar(&beforeObject, &afterObject, QStringLiteral("layer"), prefix + QStringLiteral("z"), updates);
    if (current.geometry != original.geometry || current.subpixelOffset != original.subpixelOffset) { //20261125-83 change
        if (current.geometry.width() < 1 || current.geometry.height() < 1 ||
            current.geometry.width() > 4096 || current.geometry.height() > 4096) {
            return false;
        }
        updates->set(prefix + QStringLiteral("rectangle.9"), current.geometry.x() + current.subpixelOffset.x());
        updates->set(prefix + QStringLiteral("rectangle.10"), current.geometry.y() + current.subpixelOffset.y());
        updates->set(prefix + QStringLiteral("rectangle.0"), 0.0);
        updates->set(prefix + QStringLiteral("rectangle.1"), 0.0);
        updates->set(prefix + QStringLiteral("rectangle.2"), current.geometry.width());
        updates->set(prefix + QStringLiteral("rectangle.3"), current.geometry.height());
        if (updates->document.value(prefix + QStringLiteral("pixmap.type")).toInt() == 13) { //20261109-8 change
            updates->set(prefix + QStringLiteral("pixmap.2"), current.geometry.x() + current.subpixelOffset.x());
            updates->set(prefix + QStringLiteral("pixmap.3"), current.geometry.y() + current.subpixelOffset.y());
            updates->set(prefix + QStringLiteral("pixmap.4"), current.geometry.width());
            updates->set(prefix + QStringLiteral("pixmap.5"), current.geometry.height());
            updates->set(prefix + QStringLiteral("pixmap.6"), current.geometry.x() + current.subpixelOffset.x());
            updates->set(prefix + QStringLiteral("pixmap.7"), current.geometry.y() + current.subpixelOffset.y());
        } else {
            updates->set(prefix + QStringLiteral("picture-rectangle.2"), current.geometry.width());
            updates->set(prefix + QStringLiteral("picture-rectangle.3"), current.geometry.height());
            updates->set(prefix + QStringLiteral("picture-rectangle.9"), current.geometry.x() + current.subpixelOffset.x());
            updates->set(prefix + QStringLiteral("picture-rectangle.10"), current.geometry.y() + current.subpixelOffset.y());
        }
        updates->set(prefix + QStringLiteral("text.head.2"), current.geometry.width());
        updates->set(prefix + QStringLiteral("text.head.3"), current.geometry.height());
        updates->set(prefix + QStringLiteral("text.head.0"), 0.0);
        updates->set(prefix + QStringLiteral("text.head.1"), 0.0);
        updates->set(prefix + QStringLiteral("text.tail.10"), current.geometry.x() + current.subpixelOffset.x());
        updates->set(prefix + QStringLiteral("text.tail.11"), current.geometry.y() + current.subpixelOffset.y());
        if (updates->document.values.contains(prefix + QStringLiteral("group.bounds.0"))) {
            updates->set(prefix + QStringLiteral("group.bounds.0"), current.geometry.x());
            updates->set(prefix + QStringLiteral("group.bounds.1"), current.geometry.y());
            updates->set(prefix + QStringLiteral("group.bounds.2"), current.geometry.right());
            updates->set(prefix + QStringLiteral("group.bounds.3"), current.geometry.bottom());
        }
    }
    beforeObject.remove(QStringLiteral("x")); afterObject.remove(QStringLiteral("x"));
    beforeObject.remove(QStringLiteral("y")); afterObject.remove(QStringLiteral("y"));
    beforeObject.remove(QStringLiteral("subpixelX")); afterObject.remove(QStringLiteral("subpixelX"));
    beforeObject.remove(QStringLiteral("subpixelY")); afterObject.remove(QStringLiteral("subpixelY"));
    beforeObject.remove(QStringLiteral("width")); afterObject.remove(QStringLiteral("width"));
    beforeObject.remove(QStringLiteral("height")); afterObject.remove(QStringLiteral("height"));
    if (current.text != original.text && current.text != bitButtonContent(properties.states[0], languages.first())) { //20261127-5 change
        return false;
    }
    beforeObject.remove(QStringLiteral("text"));
    afterObject.remove(QStringLiteral("text"));
    return beforeObject == afterObject;
}

/******************************************************************************
 * Function Name   : patchWordButton
 * Description     : Save typed word operations and reuse the verified shared button appearance and access updates.
 * Input Parameters: original, current, prefix, languages, updates
 * Return Value    : True when every changed word and shared property is represented.
 * Date            : 2026.11.09
 ******************************************************************************/
bool patchWordButton(const HmiObject &original, const HmiObject &current, const QString &prefix,
                       const QStringList &languages, SourceUpdates *updates) //20261109-6 add
{
    const QStringList hiddenBitFields = {QStringLiteral("operation"), QStringLiteral("indicator"), QStringLiteral("dualMonitor"),
                                        QStringLiteral("monitorSame"), QStringLiteral("monitorType"), QStringLiteral("monitorBitAddress"),
                                        QStringLiteral("monitorWordAddress"), QStringLiteral("bitIndex")};
    const QStringList numericFields = {QStringLiteral("constantValue"), QStringLiteral("minimumValue"), QStringLiteral("maximumValue")};
    const QStringList nativeFields = {QStringLiteral("word.16c.2"), QStringLiteral("word.16c.4"), QStringLiteral("word.16c.5")};
    HmiObject beforeShared;
    HmiObject afterShared;
    QJsonObject before;
    QJsonObject after;
    QJsonObject beforeBit;
    QJsonObject afterBit;
    QString field;
    double value;
    bool valid;
    bool newOperation;
    bool active;
    int i;

    if (!original.hasWordButtonProperties || !current.hasWordButtonProperties || !current.wordButton.validate(nullptr)) {
        return false;
    }
    beforeBit = original.bitButton.toJson();
    afterBit = current.bitButton.toJson();
    for (i = 0; i < hiddenBitFields.size(); ++i) {
        field = hiddenBitFields.at(i);
        if (beforeBit.value(field) != afterBit.value(field)) {
            return false;
        }
    }
    before = original.wordButton.toJson();
    after = current.wordButton.toJson();
    newOperation = original.wordButton.operation != current.wordButton.operation || original.wordButton.dataType != current.wordButton.dataType;
    if (original.wordButton.dataType != current.wordButton.dataType) {
        updates->set(prefix + QStringLiteral("word.16c.0"), current.wordButton.dataType);
    }
    before.remove(QStringLiteral("dataType"));
    after.remove(QStringLiteral("dataType"));
    patchScalar(&before, &after, QStringLiteral("operation"), prefix + QStringLiteral("word.16c.1"), updates);
    for (i = 0; i < numericFields.size(); ++i) {
        field = numericFields.at(i);
        active = i == 0 ? current.wordButton.usesConstant() : i == 1 ? current.wordButton.usesMinimum() : current.wordButton.usesMaximum();
        if (before.value(field) != after.value(field) || (newOperation && active)) { // Restore newly activated fields even when their display defaults match the old draft.
            value = after.value(field).toString().toDouble(&valid);
            if (!valid || !std::isfinite(value)) {
                return false;
            }
            updates->set(prefix + nativeFields.at(i), value);
        }
        before.remove(field);
        after.remove(field);
    }
    patchScalar(&before, &after, QStringLiteral("totalDigits"), prefix + QStringLiteral("word.18c.0"), updates);
    patchScalar(&before, &after, QStringLiteral("decimalDigits"), prefix + QStringLiteral("word.18c.1"), updates);
    if (newOperation && current.wordButton.usesTotalDigits()) {
        updates->set(prefix + QStringLiteral("word.18c.0"), current.wordButton.totalDigits);
    }
    if (newOperation && current.wordButton.usesDecimalDigits()) {
        updates->set(prefix + QStringLiteral("word.18c.1"), current.wordButton.decimalDigits);
    }
    patchScalar(&before, &after, QStringLiteral("pressedEffect"), prefix + QStringLiteral("switch.tail.8"), updates);
    if (before != after) {
        return false;
    }
    if (original.address != current.address) {
        updates->address(prefix + QStringLiteral("word.150"), current.address);
    }
    beforeShared = original;
    afterShared = current;
    beforeShared.hasWordButtonProperties = false;
    afterShared.hasWordButtonProperties = false;
    afterShared.address = beforeShared.address; // Keep the bit-only address updater outside the word operation record.
    return patchButton(beforeShared, afterShared, prefix, languages, updates);
}

/******************************************************************************
 * Function Name   : patchControlPreview
 * Description     : Keep a lamp or function button's normal cached graphical child consistent with its image selection.
 * Input Parameters: original, current, prefix, updates
 * Return Value    : True after preserving or rebuilding the bounded preview child.
 * Date            : 2026.11.10
 ******************************************************************************/
bool patchControlPreview(const HmiObject &original, const HmiObject &current, const QString &prefix,
                            SourceUpdates *updates) //20261110-0 change
{
    const BitButtonState *appearance;
    const BitButtonState *before;
    QByteArray bytes;
    QDataStream stream(&bytes, QIODevice::WriteOnly);
    QMap<qsizetype, QPair<qsizetype, QByteArray>>::iterator iterator;
    QString path;
    qsizetype begin;
    qsizetype end;
    double x;
    double y;
    double width;
    double height;
    int selected;
    int kind;

    selected = current.hasLampProperties ? updates->document.value(prefix + QStringLiteral("switch.274.1")).toInt() : 0;
    appearance = current.hasLampProperties ? current.lamp.state(current.bitButton, selected) : &current.bitButton.states[0];
    before = original.hasLampProperties ? original.lamp.state(original.bitButton, selected) : &original.bitButton.states[0];
    if (selected < 0 || (current.hasLampProperties && selected >= current.lamp.stateCount()) || appearance == nullptr || before == nullptr) {
        return false;
    }
    kind = updates->document.value(prefix + QStringLiteral("pixmap.type")).toInt();
    if ((appearance->useImage && kind == 13) || (!appearance->useImage && kind == 0x1000f)) {
        if (!appearance->useImage && appearance->background != before->background) {
            updates->set(prefix + QStringLiteral("picture-rectangle.4"), appearance->background);
            updates->set(prefix + QStringLiteral("picture-rectangle.6"), appearance->background);
        }
        return true;
    }
    x = current.geometry.x() + current.subpixelOffset.x(); //20261125-83 change: Retain fractional placement when the image kind changes.
    y = current.geometry.y() + current.subpixelOffset.y();
    width = current.geometry.width();
    height = current.geometry.height();
    if (current.geometry == original.geometry && current.subpixelOffset == original.subpixelOffset) {
        x = updates->document.value(prefix + QStringLiteral("rectangle.0")).toDouble() + updates->document.value(prefix + QStringLiteral("rectangle.9")).toDouble();
        y = updates->document.value(prefix + QStringLiteral("rectangle.1")).toDouble() + updates->document.value(prefix + QStringLiteral("rectangle.10")).toDouble();
        width = updates->document.value(prefix + QStringLiteral("text.head.2")).toDouble();
        height = updates->document.value(prefix + QStringLiteral("text.head.3")).toDouble();
    }
    stream.setVersion(QDataStream::Qt_4_8);
    if (appearance->useImage) {
        path = appearance->picture;
        if (!path.startsWith(QStringLiteral(":/btn/images/"))) {
            if (path.contains(QLatin1Char('/')) || path.contains(QLatin1Char('\\')) || !path.endsWith(QStringLiteral(".kvg"))) {
                return false;
            }
            path.prepend(QStringLiteral(":/btn/images/"));
        }
        stream << 13 << path << 0.0 << x << y << width << height << x << y << true << 0 << QStringList{} << 0;
    } else {
        // The original state-two no-image oracle supplies this exact filled-rectangle primitive sequence.
        stream << 0x1000f << 0.0 << 0.0 << width << height << appearance->background << 0 << appearance->background
               << QColor(Qt::black) << 1 << x << y << 1 << true << QStringLiteral("1000") << 0 << 0 << QStringList{} << 0;
    }
    if (stream.status() != QDataStream::Ok) {
        return false;
    }
    begin = updates->document.values.value(prefix + QStringLiteral("pixmap.type")).start;
    end = updates->document.values.value(prefix + QStringLiteral("text.type")).start;
    iterator = updates->replacements.begin();
    while (iterator != updates->replacements.end()) {
        if (iterator.key() >= begin && iterator.value().first <= end) {
            iterator = updates->replacements.erase(iterator);
        } else {
            ++iterator;
        }
    }
    updates->replacements.insert(begin, qMakePair(end, bytes));
    return true;
}

#include "native_multistate_button_source.cpp.inc" //20261129-9 add
#include "native_screen_button_source.cpp.inc" //20261129-12 add

/******************************************************************************
 * Function Name   : patchFunctionButton
 * Description     : Save verified system selections and pressed appearances while retaining opaque function-union and inactive monitor bytes.
 * Input Parameters: original, current, prefix, languages, updates
 * Return Value    : True when the active function properties have a native source representation.
 * Date            : 2026.11.10
 ******************************************************************************/
bool patchFunctionButton(const HmiObject &original, const HmiObject &current, const QString &prefix,
                            const QStringList &languages, SourceUpdates *updates) //20261110-0 add
{
    HmiObject beforeShared;
    HmiObject afterShared;
    bool functionChanged;
    int nativeType;

    if (!original.hasFunctionButtonProperties || !current.hasFunctionButtonProperties || current.hasWordButtonProperties ||
        current.hasLampProperties || !current.functionButton.validate(nullptr) || !current.address.isEmpty() ||
        current.bitButton.indicator || current.bitButton.dualMonitor || current.bitButton.macroEnabled ||
        current.bitButton.pressTime < 0 || current.bitButton.pressTime > 255 ||
        (current.bitButton.noticeBit && current.bitButton.noticeWord) ||
        (current.functionButton.pressedEffect && current.bitButton.states[1].sameLanguage != current.bitButton.states[0].sameLanguage) ||
        (current.functionButton.function == 13 && current.functionButton.type >= languages.size()) ||
        updates->document.value(prefix + QStringLiteral("switch.290.count")).toInt() != (current.functionButton.pressedEffect ? 2 : 1)) {
        return false;
    }
    functionChanged = current.functionButton.function != original.functionButton.function;
    if (functionChanged) {
        updates->set(prefix + QStringLiteral("function.1c8.0"), current.functionButton.function);
    }
    nativeType = FunctionButtonProperties::types(current.functionButton.function, languages).isEmpty() ? -1 : current.functionButton.type;
    if (functionChanged || current.functionButton.type != original.functionButton.type) {
        updates->set(prefix + QStringLiteral("function.1c8.1"), nativeType);
    }
    if (current.functionButton.function == 14) {
        if (functionChanged || current.functionButton.keyboardKey != original.functionButton.keyboardKey) {
            updates->set(prefix + QStringLiteral("function.1c8.5"), current.functionButton.keyboardKey);
        }
        if (functionChanged || current.functionButton.keyboardText != original.functionButton.keyboardText) {
            updates->set(prefix + QStringLiteral("function.1c8.6"), current.functionButton.keyboardText);
        }
    }
    if (current.functionButton.pressedEffect != original.functionButton.pressedEffect) {
        updates->set(prefix + QStringLiteral("switch.tail.8"), current.functionButton.pressedEffect);
    }
    if (current.bitButton.states[0].sameLanguage != original.bitButton.states[0].sameLanguage) {
        updates->set(prefix + QStringLiteral("switch.tail.4"), current.bitButton.states[0].sameLanguage);
    }
    beforeShared = original;
    afterShared = current;
    beforeShared.hasFunctionButtonProperties = false;
    afterShared.hasFunctionButtonProperties = false;
    // The function dialog has no monitor page; these editor drafts cannot replace source metadata.
    afterShared.bitButton.operation = beforeShared.bitButton.operation;
    afterShared.bitButton.monitorSame = beforeShared.bitButton.monitorSame;
    afterShared.bitButton.monitorType = beforeShared.bitButton.monitorType;
    afterShared.bitButton.monitorBitAddress = beforeShared.bitButton.monitorBitAddress;
    afterShared.bitButton.monitorWordAddress = beforeShared.bitButton.monitorWordAddress;
    afterShared.bitButton.bitIndex = beforeShared.bitButton.bitIndex;
    if (!current.functionButton.pressedEffect) {
        beforeShared.bitButton.states[1] = beforeShared.bitButton.states[0];
        afterShared.bitButton.states[1] = afterShared.bitButton.states[0];
    }
    afterShared.bitButton.macroName = beforeShared.bitButton.macroName;
    if (!afterShared.bitButton.touch.visibilityEnabled) {
        afterShared.bitButton.touch = beforeShared.bitButton.touch;
        afterShared.bitButton.touch.visibilityEnabled = false;
    }
    if (!afterShared.bitButton.visibility.visibilityEnabled) {
        afterShared.bitButton.visibility = beforeShared.bitButton.visibility;
        afterShared.bitButton.visibility.visibilityEnabled = false;
    }
    if (!afterShared.bitButton.notice || !afterShared.bitButton.noticeBit) {
        afterShared.bitButton.noticeBitAddress = beforeShared.bitButton.noticeBitAddress;
        afterShared.bitButton.noticeBitValue = beforeShared.bitButton.noticeBitValue;
    }
    if (!afterShared.bitButton.notice || !afterShared.bitButton.noticeWord) {
        afterShared.bitButton.noticeWordAddress = beforeShared.bitButton.noticeWordAddress;
        afterShared.bitButton.noticeWordType = beforeShared.bitButton.noticeWordType;
        afterShared.bitButton.noticeWordValue = beforeShared.bitButton.noticeWordValue;
    }
    if (!afterShared.bitButton.pressTimeEnabled) {
        afterShared.bitButton.pressTime = beforeShared.bitButton.pressTime;
    }
    afterShared.text = beforeShared.text; // The shared state's real caption updates its native preview; this field is only the canvas cache.
    if (!patchButton(beforeShared, afterShared, prefix, languages, updates)) {
        return false;
    }
    return patchControlPreview(original, current, prefix, updates);
}

/******************************************************************************
 * Function Name   : patchLamp
 * Description     : Save verified read-only monitoring and every active appearance without creating a touch-operation payload.
 * Input Parameters: original, current, prefix, languages, updates
 * Return Value    : True after every supported lamp difference is represented.
 * Date            : 2026.11.09
 ******************************************************************************/
bool patchLamp(const HmiObject &original, const HmiObject &current, const QString &prefix,
                  const QStringList &languages, SourceUpdates *updates) //20261109-8 add
{
    HmiObject beforeShared;
    HmiObject afterShared;
    QJsonObject before;
    QJsonObject after;
    QByteArray mapping;
    QDataStream stream(&mapping, QIODevice::Append);
    const BitButtonState *beforeState;
    const BitButtonState *afterState;
    QString monitor;
    QString oldMonitor;
    qsizetype start;
    qsizetype end;
    int count;
    int state;
    bool changedMode;
    bool sameLanguage;

    if (!original.hasLampProperties || !current.hasLampProperties || current.hasWordButtonProperties ||
        !current.lamp.validate(nullptr) || current.lamp.monitorMode == 0 || current.address != original.address ||
        current.bitButton.operation != original.bitButton.operation ||
        current.bitButton.touch.visibilityEnabled || //20261109-8 change: Lamp has no touch page; inactive editor drafts must not replace opaque source defaults.
        current.bitButton.pressTimeEnabled || current.bitButton.macroEnabled || current.bitButton.notice ||
        current.bitButton.pressTime != original.bitButton.pressTime) {
        return false;
    }
    count = current.lamp.stateCount();
    sameLanguage = current.bitButton.states[0].sameLanguage;
    for (state = 0; state < count; ++state) { //20261109-8 add: The original same-language checkbox is global across all active states.
        afterState = current.lamp.state(current.bitButton, state);
        if (afterState == nullptr || afterState->sameLanguage != sameLanguage) {
            return false;
        }
    }
    if (sameLanguage != original.bitButton.states[0].sameLanguage) {
        updates->set(prefix + QStringLiteral("switch.tail.4"), sameLanguage);
    }
    changedMode = current.lamp.monitorMode != original.lamp.monitorMode;
    if (updates->document.value(prefix + QStringLiteral("switch.290.count")).toInt() != count ||
        current.bitButton.indicator != true || current.bitButton.dualMonitor != (current.lamp.monitorMode == 1)) {
        return false;
    }
    before = original.lamp.toJson();
    after = current.lamp.toJson();
    updates->set(prefix + QStringLiteral("switch.248.5"), current.lamp.monitorMode);
    if (current.lamp.monitorMode == 1) {
        monitor = current.bitButton.monitorType == 0 ? current.bitButton.monitorBitAddress : current.bitButton.monitorWordAddress;
        oldMonitor = original.bitButton.monitorType == 0 ? original.bitButton.monitorBitAddress : original.bitButton.monitorWordAddress;
        if (changedMode || current.bitButton.monitorType != original.bitButton.monitorType) {
            updates->set(prefix + QStringLiteral("switch.248.0"), current.bitButton.monitorType);
        }
        if (changedMode || current.bitButton.bitIndex != original.bitButton.bitIndex) {
            updates->set(prefix + QStringLiteral("switch.248.1"), current.bitButton.bitIndex);
        }
        if (current.bitButton.monitorSame != original.bitButton.monitorSame) {
            return false; // The native Lamp dialog disables this operation-address coupling control.
        }
        if (changedMode) {
            updates->set(prefix + QStringLiteral("switch.248.2"), current.bitButton.monitorSame);
        }
        if (changedMode || monitor != oldMonitor || current.bitButton.monitorType != original.bitButton.monitorType) {
            updates->address(prefix + QStringLiteral("switch.254"), monitor);
            updates->set(prefix + QStringLiteral("switch.254.7"), 1);
        }
    } else {
        if (current.lamp.multiMonitorSame != original.lamp.multiMonitorSame) {
            return false;
        }
        if (changedMode || current.lamp.multiDataType != original.lamp.multiDataType) {
            updates->set(prefix + QStringLiteral("switch.248.4"), current.lamp.multiDataType);
        }
        if (changedMode) {
            updates->set(prefix + QStringLiteral("switch.248.2"), current.lamp.multiMonitorSame);
        }
        if (changedMode || current.lamp.multiMonitorAddress != original.lamp.multiMonitorAddress) {
            updates->address(prefix + QStringLiteral("switch.254"), current.lamp.multiMonitorAddress);
        }
        if (changedMode || current.lamp.multiDataType != original.lamp.multiDataType ||
            current.lamp.multiMonitorAddress != original.lamp.multiMonitorAddress) {
            updates->set(prefix + QStringLiteral("switch.254.7"), current.lamp.transferWordCount());
        }
        if (changedMode || current.lamp.multiStateCount != original.lamp.multiStateCount) {
            stream.setVersion(QDataStream::Qt_4_8);
            stream << count;
            for (state = 0; state < count; ++state) {
                stream << static_cast<double>(state);
            }
            start = updates->document.values.value(prefix + QStringLiteral("switch.278.count")).start;
            end = updates->document.values.value(prefix + QStringLiteral("switch.274.0")).start;
            updates->replacements.insert(start, qMakePair(end, mapping));
        }
    }
    for (state = 2; state < count; ++state) {
        beforeState = original.lamp.state(original.bitButton, state);
        afterState = current.lamp.state(current.bitButton, state);
        if (beforeState == nullptr || afterState == nullptr ||
            afterState->effect3d != current.bitButton.states[0].effect3d ||
            afterState->transparent != current.bitButton.states[0].transparent ||
            !patchState(beforeState->toJson(), afterState->toJson(), prefix, state, languages, updates)) {
            return false;
        }
    }
    before.remove(QStringLiteral("monitorMode")); after.remove(QStringLiteral("monitorMode"));
    before.remove(QStringLiteral("multiDataType")); after.remove(QStringLiteral("multiDataType"));
    before.remove(QStringLiteral("multiStateCount")); after.remove(QStringLiteral("multiStateCount"));
    before.remove(QStringLiteral("multiMonitorSame")); after.remove(QStringLiteral("multiMonitorSame"));
    before.remove(QStringLiteral("multiMonitorAddress")); after.remove(QStringLiteral("multiMonitorAddress"));
    before.remove(QStringLiteral("extraStates")); after.remove(QStringLiteral("extraStates"));
    if (before != after) {
        return false;
    }
    beforeShared = original;
    afterShared = current;
    beforeShared.hasLampProperties = false;
    afterShared.hasLampProperties = false;
    afterShared.bitButton.operation = beforeShared.bitButton.operation;
    afterShared.bitButton.indicator = beforeShared.bitButton.indicator;
    afterShared.bitButton.dualMonitor = beforeShared.bitButton.dualMonitor;
    afterShared.bitButton.monitorSame = beforeShared.bitButton.monitorSame;
    afterShared.bitButton.monitorType = beforeShared.bitButton.monitorType;
    afterShared.bitButton.monitorBitAddress = beforeShared.bitButton.monitorBitAddress;
    afterShared.bitButton.monitorWordAddress = beforeShared.bitButton.monitorWordAddress;
    afterShared.bitButton.bitIndex = beforeShared.bitButton.bitIndex;
    afterShared.bitButton.touch = beforeShared.bitButton.touch; //20261109-8 add: Preserve the original disabled touch block while retaining KSP-only drafts.
    if (!patchButton(beforeShared, afterShared, prefix, languages, updates)) { //20261109-8 change
        return false;
    }
    return patchControlPreview(original, current, prefix, updates);
}

/******************************************************************************
 * Function Name   : resizeButtonSourceStates
 * Description     : Rebuild the two typed visual lists when native monitor mode changes the number of saved states.
 * Input Parameters: document, prefix, count, data, error
 * Return Value    : True after a complete source snapshot contains the supported requested appearance count.
 * Date            : 2026.11.09
 ******************************************************************************/
bool resizeButtonSourceStates(const SourceDocument &document, const QString &prefix, int count,
                                QByteArray *data, QString *error, int lampMode = -1) //20261109-8 change
{
    SourceUpdates updates(document);
    QByteArray texts;
    QByteArray pictures;
    QByteArray result;
    QByteArray mapping; //20261109-8 add
    QDataStream stream(&mapping, QIODevice::WriteOnly);
    QString row;
    int originalCount;
    int languages;
    int state;
    int sourceState;
    int selected; //20261109-8 add
    qsizetype start;
    qsizetype end;
    bool lamp;

    lamp = document.value(prefix + QStringLiteral("switch.mode")).toInt() == 4; //20261109-8 add
    originalCount = document.value(prefix + QStringLiteral("switch.290.count")).toInt();
    if (data == nullptr || count < 1 || count > (lamp ? 32 : 2) || originalCount < 1 || originalCount > (lamp ? 32 : 2)) { //20261109-8 change
        return fail(error, QStringLiteral("原生按钮显示状态数量无效。"));
    }
    appendWord(&texts, static_cast<u32>(count));
    appendWord(&pictures, static_cast<u32>(count));
    for (state = 0; state < count; ++state) {
        sourceState = qMin(state, originalCount - 1);
        row = SourceDocument::indexed(prefix + QStringLiteral("switch.290"), sourceState);
        languages = document.value(row + QStringLiteral(".count")).toInt();
        if (languages < 1 || languages > 8) {
            return fail(error, QStringLiteral("原生按钮状态语言记录数量无效。"));
        }
        start = document.values.value(row + QStringLiteral(".count")).start;
        end = document.values.value(SourceDocument::indexed(row, languages - 1) + QStringLiteral(".4")).end;
        texts.append(document.bytes.mid(start, end - start));
        row = SourceDocument::indexed(prefix + QStringLiteral("switch.294"), sourceState);
        start = document.values.value(row + QStringLiteral(".0")).start;
        end = document.values.value(row + QStringLiteral(".4")).end;
        pictures.append(document.bytes.mid(start, end - start));
    }
    updates.set(prefix + QStringLiteral("switch.248.3"), count);
    if (lamp) { //20261109-8 add: Keep the active monitor mode consistent during the intermediate typed reparse.
        if (lampMode < 1 || lampMode > 2 || (lampMode == 1 && count != 2)) {
            return fail(error, QStringLiteral("原生指示灯状态重建需要已验证的双态或多态模式。"));
        }
        updates.set(prefix + QStringLiteral("switch.248.5"), lampMode);
        updates.set(prefix + QStringLiteral("switch.254.7"), 1); // Match the intermediate U16/dual record before reparsing; patchLamp restores the final width.
        selected = qBound(0, document.value(prefix + QStringLiteral("switch.274.1")).toInt(), count - 1);
        if (selected != document.value(prefix + QStringLiteral("switch.274.1")).toInt()) { // Clamp the saved preview when its old state was deleted.
            updates.set(prefix + QStringLiteral("switch.274.1"), selected);
            row = SourceDocument::indexed(SourceDocument::indexed(prefix + QStringLiteral("switch.290"), qMin(selected, originalCount - 1)), 0);
            updates.set(prefix + QStringLiteral("text.head.4"), document.value(row + QStringLiteral(".4")));
            updates.set(prefix + QStringLiteral("font.family"), document.value(row + QStringLiteral(".1")));
            updates.set(prefix + QStringLiteral("font.tail.1"), document.value(row + QStringLiteral(".3")));
            updates.set(prefix + QStringLiteral("text.tail.0"), document.value(row + QStringLiteral(".0")));
        }
        if (lampMode == 2) {
            updates.set(prefix + QStringLiteral("switch.248.4"), 0);
            stream.setVersion(QDataStream::Qt_4_8);
            stream << count;
            for (state = 0; state < count; ++state) {
                stream << static_cast<double>(state);
            }
            start = document.values.value(prefix + QStringLiteral("switch.278.count")).start;
            end = document.values.value(prefix + QStringLiteral("switch.274.0")).start;
            updates.replacements.insert(start, qMakePair(end, mapping));
        }
    }
    if (document.value(prefix + QStringLiteral("switch.mode")).toInt() == 1 ||
        document.value(prefix + QStringLiteral("switch.mode")).toInt() == 3) { //20261110-0 change
        updates.set(prefix + QStringLiteral("switch.tail.8"), count == 2);
    }
    start = document.values.value(prefix + QStringLiteral("switch.290.count")).start;
    end = document.values.value(prefix + QStringLiteral("switch.294.count")).start;
    updates.replacements.insert(start, qMakePair(end, texts));
    start = end;
    end = document.values.value(prefix + QStringLiteral("switch.tail.0")).start;
    updates.replacements.insert(start, qMakePair(end, pictures));
    result = updates.render();
    if (!updates.error.isEmpty()) {
        return fail(error, updates.error);
    }
    *data = result;
    clearError(error);
    return true;
}

/******************************************************************************
 * Function Name   : patchSourceMacros
 * Description     : Save changed macro sources in the verified native uncompiled state while retaining untouched original records.
 * Input Parameters: document, original, current, updates, error
 * Return Value    : True for source-only macro edits without unsupported startup, dependency or variable metadata.
 * Date            : 2026.11.09
 ******************************************************************************/
bool patchSourceMacros(const SourceDocument &document, const HmiProject &original, const HmiProject &current,
                         SourceUpdates *updates, QString *error) //20261109-0 add
{
    SourceUpdates macroUpdates(document);
    QByteArray block;
    QByteArray record;
    QString prefix;
    QString name;
    QRegularExpression identifier(QStringLiteral("^[A-Za-z_][A-Za-z0-9_]{0,63}$"));
    QMap<QString, QString>::const_iterator macro;
    qsizetype start;
    qsizetype end;
    int count;
    int i;

    if (current.macros == original.macros) {
        return true;
    }
    if (hasRetainedMacroAddresses(document)) { //20261127-10 add
        // The retained rows can refer to other definitions. Preserve the entire macro registry together.
        return fail(error, QStringLiteral("原厂宏地址表仍由源快照保留，无法在保全引用的同时改写宏定义。"));
    }
    if (current.macros.size() > 100 || document.value(QStringLiteral("history.1981f8.count")).toInt() != 0 ||
        document.value(QStringLiteral("system.194.count")).toInt() != 0) {
        return fail(error, QStringLiteral("原生宏源编辑仅支持最多100项普通宏；启动宏、全局变量或其它宏类型元数据尚未核实。"));
    }
    for (macro = current.macros.constBegin(); macro != current.macros.constEnd(); ++macro) {
        if (!identifier.match(macro.key()).hasMatch() || macro.value().size() > static_cast<int>(MaximumStringBytes / 2)) {
            return fail(error, QStringLiteral("原生宏名称须为 1..64 位 ASCII 标识符，源码须在原生 QString 长度范围内。"));
        }
    }
    appendWord(&block, static_cast<u32>(current.macros.size()));
    count = document.value(QStringLiteral("history.1e4.count")).toInt();
    for (i = 0; i < count; ++i) {
        prefix = SourceDocument::indexed(QStringLiteral("history.1e4"), i);
        name = document.value(prefix + QStringLiteral(".head.1")).toString();
        if ((!current.macros.contains(name) || current.macros.value(name) != original.macros.value(name)) &&
            (document.value(prefix + QStringLiteral(".8.count")).toInt() != 0 ||
             document.value(prefix + QStringLiteral(".c.count")).toInt() != 0 ||
             document.value(prefix + QStringLiteral(".head.2")).toInt() != 1 ||
             (document.value(prefix + QStringLiteral(".code")).toByteArray().size() != 0 &&
              document.value(prefix + QStringLiteral(".code")).toByteArray().size() != 16))) {
            return fail(error, QStringLiteral("宏 %1 含未恢复的依赖、变量、校验或运行标志，不能改写或删除其源码元数据。").arg(name));
        }
        if (!current.macros.contains(name)) {
            continue;
        }
        start = document.values.value(prefix + QStringLiteral(".source")).start;
        end = i + 1 < count ? document.values.value(SourceDocument::indexed(QStringLiteral("history.1e4"), i + 1) + QStringLiteral(".source")).start :
                             document.values.value(QStringLiteral("history.1981f8.count")).start;
        if (current.macros.value(name) == original.macros.value(name)) {
            block.append(document.bytes.mid(start, end - start));
            continue;
        }
        macroUpdates.replacements.clear();
        macroUpdates.set(prefix + QStringLiteral(".source"), current.macros.value(name));
        macroUpdates.set(prefix + QStringLiteral(".head.0"), false);
        macroUpdates.set(prefix + QStringLiteral(".code"), QByteArray());
        record = macroUpdates.render(start, end);
        if (!macroUpdates.error.isEmpty()) {
            return fail(error, macroUpdates.error);
        }
        block.append(record);
    }
    for (macro = current.macros.constBegin(); macro != current.macros.constEnd(); ++macro) {
        if (original.macros.contains(macro.key())) {
            continue;
        }
        appendString(&block, macro.value());
        appendWord(&block, 0); // No unverified macro dependency list is manufactured.
        block.append(char(0)); // Saving source invalidates the previous binary MD5 and compile-success flag.
        appendString(&block, macro.key());
        block.append(char(1)); // Original editor's ordinary macro record flag.
        appendWord(&block, NullQString);
        appendWord(&block, 0); // Variables remain empty until the original macro editor compiles the source.
    }
    start = document.values.value(QStringLiteral("history.1e4.count")).start;
    end = document.values.value(QStringLiteral("history.1981f8.count")).start;
    updates->replacements.insert(start, qMakePair(end, block));
    return true;
}

/******************************************************************************
 * Function Name   : sameSourceMacroSchedule
 * Description     : Compare the names, order and settings carried by SM; KSP identities stay local.
 * Input Parameters: left, right, initialization
 * Return Value    : True when both schedules represent the same source records.
 * Date            : 2026.11.23
 ******************************************************************************/
bool sameSourceMacroSchedule(const HmiProject &left, const HmiProject &right, bool initialization) //20261123-23 add
{
    const QList<MacroScheduleRow> first = macroScheduleRows(left, initialization);
    const QList<MacroScheduleRow> second = macroScheduleRows(right, initialization);

    return std::equal(first.cbegin(), first.cend(), second.cbegin(), second.cend(),
                      [&](const MacroScheduleRow &a, const MacroScheduleRow &b) {
        return left.macroIds.key(a.macroId) == right.macroIds.key(b.macroId) &&
            a.frequency == b.frequency && a.count == b.count && a.address == b.address;
    });
}

/******************************************************************************
 * Function Name   : patchSourceMacroSchedules
 * Description     : Replace the two typed system lists while preserving the surrounding source bytes.
 * Input Parameters: document, original, current, updates, error
 * Return Value    : True if all edited rows have a verified source encoding.
 * Date            : 2026.11.23
 ******************************************************************************/
bool patchSourceMacroSchedules(const SourceDocument &document, const HmiProject &original,
                               const HmiProject &current, SourceUpdates *updates, QString *error) //20261123-23 add
{
    const QRegularExpression localBit(QStringLiteral("^LB([0-9]+)$"));
    QList<MacroScheduleRow> rows;
    QByteArray block;
    QByteArray encodedAddress;
    NativeSourceAddress address;
    QRegularExpressionMatch match;
    QString path;
    QString next;
    int number;
    bool validNumber;
    bool controlled;
    qsizetype start;
    qsizetype end;

    for (const bool initialization : {false, true}) {
        if (sameSourceMacroSchedule(original, current, initialization)) {
            continue;
        }
        rows = macroScheduleRows(current, initialization);
        block.clear();
        appendWord(&block, u32(rows.size()));
        for (const MacroScheduleRow &row : std::as_const(rows)) {
            if (!appendString(&block, current.macroIds.key(row.macroId))) {
                return fail(error, QStringLiteral("原厂宏调度的宏名称超过 QString 长度。"));
            }
            appendString(&block, QStringLiteral("MACRO_MAIN"));
            if (initialization) {
                continue;
            }
            controlled = !row.address.isEmpty();
            match = localBit.match(controlled ? row.address : QStringLiteral("LB0"));
            number = match.captured(1).toInt(&validNumber);
            if (!validNumber || number > 4096 || match.captured(1) != QString::number(number)) {
                return fail(error, QStringLiteral("原厂全局宏源目前仅支持 LB0 至 LB4096 触发。"));
            }
            appendWord(&block, u32(row.frequency));
            block.append(char(controlled));
            appendWord(&block, 0);
            address.text = QStringLiteral("LB") + QString::number(number);
            address.numericText = QString::number(number);
            address.registerText = QStringLiteral("LB");
            address.auxiliary = QStringLiteral("");
            address.field2 = controlled ? 100 : 0;
            address.rawLength = 1;
            if (!writeNativeSourceAddress(address, &encodedAddress, error)) {
                return false;
            }
            block.append(encodedAddress);
            appendWord(&block, u32(controlled));
            appendWord(&block, u32(row.count));
        }
        path = initialization ? QStringLiteral("system.174.count") : QStringLiteral("system.178.count");
        next = initialization ? QStringLiteral("system.178.count") : QStringLiteral("system.16c.count");
        start = document.values.value(path).start;
        end = document.values.value(next).start;
        updates->replacements.insert(start, qMakePair(end, block));
    }
    return true;
}

}

/******************************************************************************
 * Function Name   : inspectNativeProjectEnvelope
 * Description     : Recognize only the observed version and model, retaining all opaque bytes.
 * Input Parameters: data, envelope, error
 * Return Value    : True for a verified header, with explicit body validation limitations.
 * Date            : 2026.11.09
 ******************************************************************************/
bool inspectNativeProjectEnvelope(const QByteArray &data, NativeProjectEnvelope *envelope,
                                  QString *error) //20261109-0 add
{
    NativeProjectEnvelope result;
    SourceReader reader(data, 0);

    if (envelope == nullptr) {
        return fail(error, QStringLiteral("原生工程结构输出为空。"));
    }
    if (data.size() > MaximumSourceBytes) {
        return fail(error, QStringLiteral("原生工程超过 64 MiB 结构检查上限。"));
    }
    if (!reader.string(&result.signature)) {
        return fail(error, QStringLiteral("原生工程签名被截断或 QString 长度无效。"));
    }
    if (result.signature != QStringLiteral("KinSealStudio-V1.0.2")) {
        return fail(error, QStringLiteral("不支持的原生工程签名；文件必须是 KinSeal Qt 原生流。"));
    }
    if (!reader.word(&result.version)) {
        return fail(error, QStringLiteral("原生工程缺少版本号。"));
    }
    if (result.version != 122 && result.version != 113) {
        return fail(error, QStringLiteral("不支持的原生工程版本 %1；目前核实版本 113 和 122 的文件头。")
                               .arg(result.version));
    }
    if (!reader.string(&result.targetModel)) {
        return fail(error, QStringLiteral("原生工程型号 QString 被截断或长度无效。"));
    }
    if (result.version == 113 && result.targetModel != QStringLiteral("KNS035") && result.targetModel != QStringLiteral("KNS043")) {
        return fail(error, QStringLiteral("尚未核实该 V113 工程头型号：%1。").arg(result.targetModel));
    }
    if (result.version == 122 && deviceTargetIdentityByte(result.targetModel) < 0 && result.targetModel != QStringLiteral("KNS043") &&
        result.targetModel != QStringLiteral("AMZ043W01")) { //20261127-11 change
        return fail(error, QStringLiteral("尚未核实该型号的原生工程结构：%1。")
                               .arg(result.targetModel));
    }
    if (reader.offset() == data.size()) {
        return fail(error, QStringLiteral("原生工程只有文件头，缺少工程主体。"));
    }
    result.payloadOffset = reader.offset();
    result.originalBytes = data;
    result.originalSha256 = QCryptographicHash::hash(data, QCryptographicHash::Sha256);
    result.limitations.append(QStringLiteral("仅验证文件头；系统配置、页面、控件和尾部记录尚未解析，主体完整性未知。"));
    result.limitations.append(QStringLiteral("快照可逐字节恢复；不支持语义导入、编辑后原生保存或生成新 .sm 工程。"));
    *envelope = result;
    clearError(error);
    return true;
}

/******************************************************************************
 * Function Name   : restoreNativeProjectArchive
 * Description     : Reject changed snapshots before restoring the original source stream.
 * Input Parameters: envelope, data, error
 * Return Value    : True after lossless snapshot restoration.
 * Date            : 2026.11.09
 ******************************************************************************/
bool restoreNativeProjectArchive(const NativeProjectEnvelope &envelope, QByteArray *data,
                                  QString *error) //20261109-0 add
{
    NativeProjectEnvelope checked;

    if (data == nullptr) {
        return fail(error, QStringLiteral("原生工程快照输出为空。"));
    }
    if (envelope.originalSha256.size() != 32 ||
        QCryptographicHash::hash(envelope.originalBytes, QCryptographicHash::Sha256) !=
            envelope.originalSha256) {
        return fail(error, QStringLiteral("原生工程快照已改变，不能按无损归档恢复。"));
    }
    if (!inspectNativeProjectEnvelope(envelope.originalBytes, &checked, error)) {
        return false;
    }
    if (envelope.signature != checked.signature || envelope.version != checked.version ||
        envelope.targetModel != checked.targetModel || envelope.payloadOffset != checked.payloadOffset) {
        return fail(error, QStringLiteral("原生工程快照的文件头元数据与原始字节不一致。"));
    }
    *data = envelope.originalBytes;
    clearError(error);
    return true;
}

/******************************************************************************
 * Function Name   : validateNativeProjectSourceStructure
 * Description     : Validate the entire recovered source grammar without changing editable state.
 * Input Parameters: data, error
 * Return Value    : True for a complete supported source stream.
 * Date            : 2026.11.09
 ******************************************************************************/
bool validateNativeProjectSourceStructure(const QByteArray &data, QString *error) //20261109-0 add
{
    SourceDocument document(data);

    if (!document.parse()) {
        return fail(error, document.error);
    }
    clearError(error);
    return true;
}

/******************************************************************************
 * Function Name   : inspectNativeProjectSourceFields
 * Description     : Publish typed paths and source spans after full parsing and EOF validation.
 * Input Parameters: data, fields, error
 * Return Value    : True after atomic replacement of the caller span list.
 * Date            : 2026.11.10
 ******************************************************************************/
bool inspectNativeProjectSourceFields(const QByteArray &data, QList<NativeSourceFieldSpan> *fields,
                                      QString *error) //20261110-5 add
{
    SourceDocument document(data);
    QList<NativeSourceFieldSpan> result;
    NativeSourceFieldSpan span;
    QMap<QString, SourceField>::const_iterator iterator;

    if (fields == nullptr) {
        return fail(error, QStringLiteral("原生 typed 字段输出为空。"));
    }
    if (!document.parse()) {
        return fail(error, document.error);
    }
    result.reserve(document.values.size());
    for (iterator = document.values.cbegin(); iterator != document.values.cend(); ++iterator) {
        span.path = iterator.key();
        span.kind = iterator.value().kind;
        span.start = iterator.value().start;
        span.end = iterator.value().end;
        result.append(span);
    }
    std::sort(result.begin(), result.end(), [](const NativeSourceFieldSpan &left, const NativeSourceFieldSpan &right) {
        return left.start < right.start;
    });
    *fields = result;
    clearError(error);
    return true;
}

/******************************************************************************
 * Function Name   : normalizeNativeControlSizes
 * Description     : Normalize fractional source sizes which the integer editor would otherwise re-export unchanged.
 * Input Parameters: snapshot, error
 * Return Value    : True after all verified size carriers have been updated atomically.
 * Date            : 2026.11.25
 ******************************************************************************/
bool normalizeNativeControlSizes(QByteArray *snapshot, QString *error) //20261125-83 add
{
    SourceDocument document(*snapshot);
    SourceUpdates updates(document);
    QByteArray bytes;

    if (snapshot->isEmpty()) { return true; }
    if (!document.parse()) { return fail(error, document.error); }
    for (const QString &prefix : document.objectPrefixes)
    {
        // The native text and switch composites repeat the logical dimensions in child records.
        for (int axis = 0; axis < 2; ++axis)
        {
            const QString key = QString::number(2 + axis);
            const QString textSize = prefix + QStringLiteral("text.head.") + key;
            if (!document.values.contains(textSize)) { continue; }
            const double extent = document.value(textSize).toDouble();
            if (!std::isfinite(extent) || extent < 1 || extent > 4096) { continue; }
            const int pixels = int(extent + 0.5);
            if (extent == pixels) { continue; }
            for (const QString &field : {textSize, prefix + QStringLiteral("rectangle.") + key,
                prefix + QStringLiteral("picture-rectangle.") + key, prefix + QStringLiteral("pixmap.") + QString::number(4 + axis)})
            {
                if (document.values.contains(field) && document.value(field).toDouble() == extent)
                {
                    updates.set(field, pixels);
                }
            }
        }
    }
    if (!updates.error.isEmpty()) { return fail(error, updates.error); }
    if (updates.replacements.isEmpty()) { return true; }
    bytes = updates.render();
    if (bytes.isEmpty()) { return fail(error, updates.error); }
    *snapshot = bytes;
    return true;
}

/******************************************************************************
 * Function Name   : supportsUnassignedSerialDefaults
 * Description     : Admit the second native COM1/COM2 default fingerprint only on purely drawn pages.
 * Input Parameters: document, normalizedConfigHash
 * Return Value    : True for the observed empty serial profile without any register or macro consumers.
 * Date            : 2026.11.28
 ******************************************************************************/
static bool supportsUnassignedSerialDefaults(const SourceDocument &document,
                                            const QByteArray &normalizedConfigHash) //20261127-12 add
{
    if (normalizedConfigHash != QByteArrayLiteral("d44eb75f7476affc81162f95f805302932771ed3b716b225c0ae3c39fd692ae9") ||
        document.value(QStringLiteral("system.174.count")).toInt() != 0 ||
        document.value(QStringLiteral("system.178.count")).toInt() != 0) {
        return false;
    }
    // The two descriptor strings and all other settings are covered by the hash above.
    // A line, box or static grid has no PLC address that can activate an unassigned port.
    for (const QString &prefix : document.objectPrefixes) {
        if (!document.values.contains(prefix + QStringLiteral("box.pen.0")) &&
            !document.values.contains(prefix + QStringLiteral("curve.elements.count")) &&
            document.value(prefix + QStringLiteral("type")).toInt() != 36) {
            return false;
        }
    }
    return true;
}

#include "native_system_settings.cpp.inc" //20261128-10 add

/******************************************************************************
 * Function Name   : supportsNativeLocalNavigationProfile
 * Description     : Verify the observed local serial profile for one AMZ screen button.
 * Input Parameters: verified source fields, normalized configuration digest
 * Return Value    : True for an ungated local jump or return with no external consumers.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool supportsNativeLocalNavigationProfile(const SourceDocument &document, const QByteArray &digest) //20261129-18 add
{
    QString prefix;
    int action;

    if (digest != QByteArrayLiteral("d44eb75f7476affc81162f95f805302932771ed3b716b225c0ae3c39fd692ae9") ||
        !isAmz070Target(document.value(QStringLiteral("system.identity.1")).toString()) ||
        document.objectPrefixes.size() != 1 || !hasLocalStaticSystemPage(document, {10})) {
        return false;
    }
    prefix = document.objectPrefixes.first();
    action = document.value(prefix + QStringLiteral("screen.2")).toInt();
    return document.value(prefix + QStringLiteral("switch.mode")).toInt() == 2 && action >= 0 && action <= 1 &&
           document.value(prefix + QStringLiteral("switch.22c.1")).toInt() == 0 &&
           document.value(prefix + QStringLiteral("switch.248.5")).toInt() == 0 &&
           document.value(prefix + QStringLiteral("switch.254.1")).toInt() == 0 &&
           document.value(prefix + QStringLiteral("common.58.2")).toInt() == 0 &&
           document.value(prefix + QStringLiteral("common.118.1")).toInt() == 0;
}

/******************************************************************************
 * Function Name   : supportsNativeLocalAlarmProfile
 * Description     : Accept the witnessed unassigned COM profile after masking only the validated local alarm spans.
 * Input Parameters: parsed native source, language names, existing normalization and configuration boundaries
 * Return Value    : True for the local alarm profile with every other configuration byte accounted for.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool supportsNativeLocalAlarmProfile(const SourceDocument &document, const QStringList &languages,
                                            const SourceUpdates &base, qsizetype begin, qsizetype end) //20261129-21 add
{
    HmiProject registrationSource;
    HmiObject alarm;
    SourceUpdates normalized = base;
    QString prefix;
    qsizetype messageBegin;
    qsizetype messageEnd;
    qsizetype pageReferenceBegin;
    qsizetype pageReferenceEnd;
    int type;

    if (document.value(QStringLiteral("header.1")).toInt() != 122 ||
        document.objectPrefixes.isEmpty() || document.objectPrefixes.size() > 3 ||
        !hasLocalStaticSystemPage(document, {10, 18, 19, 20}) || //20261129-25 change
        document.value(QStringLiteral("history.1e4.count")).toInt() != 0) {
        return false;
    }
    for (const QString &item : document.objectPrefixes) {
        type = document.value(item + QStringLiteral("type")).toInt();
        if ((type == 18 || type == 19 || type == 20) && prefix.isEmpty()) { //20261129-25 change
            prefix = item;
        } else if (type != 10 || document.value(item + QStringLiteral("switch.mode")).toInt() != 0) {
            return false;
        }
    }
    registrationSource.languages = languages;
    if (prefix.isEmpty() || document.value(prefix + QStringLiteral("common.118.1")).toInt() ||
        !sourceAlarmControl(document, prefix, 0, languages, &alarm, nullptr) ||
        !importSourceAlarmRegistration(document, &registrationSource, nullptr) ||
        registrationSource.configurationNodes.size() != 1) {
        return false;
    }
    // A separate compiler owns the active alarm bytes. This transaction only computes the other configuration fingerprint.
    normalized.set(QStringLiteral("config.ec.0"), 0);
    if (document.value(QStringLiteral("config.d4.4")).toString() != QStringLiteral("0")) {
        normalized.set(QStringLiteral("config.d4.0"), QStringLiteral("LB0"));
        normalized.set(QStringLiteral("config.d4.4"), QStringLiteral("0"));
    }
    messageBegin = document.values.value(QStringLiteral("config.108.count")).start;
    messageEnd = document.values.value(QStringLiteral("config.10c.0")).start;
    pageReferenceBegin = document.values.value(QStringLiteral("config.104.count")).start;
    pageReferenceEnd = document.values.value(QStringLiteral("config.134.0")).start;
    normalized.replacements.insert(messageBegin, qMakePair(messageEnd, QByteArray(4, char(0))));
    normalized.replacements.insert(pageReferenceBegin, qMakePair(pageReferenceEnd, QByteArray(8, char(0))));
    return normalized.error.isEmpty() &&
        QCryptographicHash::hash(normalized.render(begin, end), QCryptographicHash::Sha256).toHex() ==
            QByteArrayLiteral("d44eb75f7476affc81162f95f805302932771ed3b716b225c0ae3c39fd692ae9");
}

/******************************************************************************
 * Function Name   : supportsNativeLocalSliderProfile
 * Description     : Bind the two original slider sources to their unassigned serial profile.
 * Input Parameters: parsed source and normalized configuration digest
 * Return Value    : True when the only consumer is the verified local slider.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool supportsNativeLocalSliderProfile(const SourceDocument &document,
                                             const QByteArray &digest) //20261129-23 add
{
    HmiObject slider;
    QString prefix;

    if (digest != QByteArrayLiteral("d44eb75f7476affc81162f95f805302932771ed3b716b225c0ae3c39fd692ae9") ||
        document.objectPrefixes.size() != 1 || !hasLocalStaticSystemPage(document, {33})) {
        return false;
    }
    prefix = document.objectPrefixes.first();
    return sourceNativeSlider(document, prefix, 0, &slider, nullptr);
}

/******************************************************************************
 * Function Name   : supportsNativeHistoryDataProfile
 * Description     : Match default device settings after excluding the verified local collector.
 * Input Parameters: parsed source, existing settings normalization, configuration boundaries
 * Return Value    : True if the remaining settings match the witnessed serial defaults.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool supportsNativeHistoryDataProfile(const SourceDocument &document, const SourceUpdates &base,
                                             qsizetype begin, qsizetype end) //20261129-30 add
{
    HmiConfigurationNode collector;
    SourceUpdates normalized = base;
    qsizetype groupBegin, groupEnd, flagsBegin, flagsEnd;

    if (document.objectPrefixes.size() != 1 ||
        (!hasLocalStaticSystemPage(document, {32}) && !hasLocalStaticSystemPage(document, {47})) || //20261130-6 change
        !readNativeHistoryCollection(document, &collector, nullptr)) {
        return false;
    }
    groupBegin = document.values.value(QStringLiteral("config.cc.count")).start;
    groupEnd = document.values.value(QStringLiteral("config.d0")).start;
    flagsBegin = document.values.value(QStringLiteral("config.cc-again.count")).start;
    flagsEnd = document.values.value(QStringLiteral("config.29c")).start;
    normalized.replacements.insert(groupBegin, qMakePair(groupEnd, QByteArray(4, char(0))));
    normalized.replacements.insert(flagsBegin, qMakePair(flagsEnd, QByteArray(4, char(0))));
    return normalized.error.isEmpty() &&
        QCryptographicHash::hash(normalized.render(begin, end), QCryptographicHash::Sha256).toHex() ==
            QByteArrayLiteral("d44eb75f7476affc81162f95f805302932771ed3b716b225c0ae3c39fd692ae9");
}

/******************************************************************************
 * Function Name   : supportsNativeRecipeProfile
 * Description     : Admit the verified recipe and optional collector without relaxing other settings.
 * Input Parameters: parsed source, normalized system updates, configuration start and end
 * Return Value    : True for the validated configuration with its two local tables removed.
 * Date            : 2026.11.30
 ******************************************************************************/
static bool supportsNativeRecipeProfile(const SourceDocument &document, const SourceUpdates &base,
                                        qsizetype begin, qsizetype end) //20261130-7 add
{
    HmiConfigurationNode recipe;
    SourceUpdates normalized = base;
    QByteArray collector, digest;
    qsizetype recipeStart, collectorEnd, flagsStart, flagsEnd;

    if (document.objectPrefixes.size() != 1 || !hasLocalStaticSystemPage(document, {30}) ||
        !readNativeRecipeDefinition(document, &recipe, nullptr) ||
        !buildNativeRecipeCollector(document.bytes, &collector, nullptr)) {
        return false;
    }
    recipeStart = document.values.value(QStringLiteral("config.c8.count")).start;
    collectorEnd = document.values.value(QStringLiteral("config.d0")).start;
    flagsStart = document.values.value(QStringLiteral("config.cc-again.count")).start;
    flagsEnd = document.values.value(QStringLiteral("config.29c")).start;
    // Replace both counted tables with empty counts while checking all unrelated settings.
    normalized.replacements.insert(recipeStart, qMakePair(collectorEnd, QByteArray(8, char(0))));
    normalized.replacements.insert(flagsStart, qMakePair(flagsEnd, QByteArray(4, char(0))));
    digest = QCryptographicHash::hash(normalized.render(begin, end), QCryptographicHash::Sha256).toHex();
    return normalized.error.isEmpty() &&
        (digest == QByteArrayLiteral("ca3da07ec299bf5bedab28b73682a1b8ea0ee4867413dfc1a1ca4e91fda3c6ba") ||
         digest == QByteArrayLiteral("d44eb75f7476affc81162f95f805302932771ed3b716b225c0ae3c39fd692ae9"));
}

/******************************************************************************
 * Function Name   : validateNativeDeviceSystem
 * Description     : Restrict device compilation to independently verified native configuration bytes.
 * Input Parameters: parsed native document, optional output system segment, error
 * Return Value    : True for the observed system and project configuration fingerprints.
 * Date            : 2026.11.09
 ******************************************************************************/
static bool validateNativeDeviceSystem(const SourceDocument &document, QByteArray *systemSegment, QString *error) //20261129-18 change
{
    qsizetype systemStart;
    qsizetype configStart;
    qsizetype configEnd;
    QByteArray systemHash;
    QByteArray configHash;
    QByteArray languages;
    QByteArray normalizedSystem;
    QByteArray normalizedConfig;
    QByteArray emptySchedules; //20261123-23 add
    QList<MacroScheduleRow> schedule;
    SourceUpdates updates(document);
    QStringList languageNames;
    QStringList presets;
    QStringList nativePresets; //20261110-6 add: Keep both observed encodings of inactive native labels explicit.
    QString name;
    qsizetype registryStart;
    qsizetype registryEnd;
    int count;
    int current;
    int i;
    int screensaver;
    int flicker;
    int sound;
    int userLevel;
    int hexAddress;

    screensaver = document.value(QStringLiteral("config.head.5")).toInt();
    flicker = document.value(QStringLiteral("config.head.6")).toInt();
    sound = document.value(QStringLiteral("config.head.8")).toInt();
    userLevel = document.value(QStringLiteral("config.head.14")).toInt();
    hexAddress = document.value(QStringLiteral("config.flags.1")).toInt();
    if (screensaver < 0 || screensaver > 60 || flicker < 1 || flicker > 50 || userLevel < 1 || userLevel > 8 ||
        (sound != 0 && sound != 1) || (hexAddress != 0 && hexAddress != 1)) {
        return fail(error, QStringLiteral("原生系统参数超出屏保、闪烁、声音、用户等级或地址显示的有效范围。"));
    }
    if (hasRetainedMacroAddresses(document)) { //20261127-10 add
        return fail(error, QStringLiteral("工程包含原厂宏地址表，独立设备编译器尚不能生成对应变量记录。"));
    }
    for (const QString &prefix : document.objectPrefixes) {
        if (retainedLocalMacroBinding(document, prefix)) {
            return fail(error, QStringLiteral("原厂按钮使用另一组本地宏选择标志，独立设备绑定尚待核对。"));
        }
        if (document.value(prefix + QStringLiteral("type")).toInt() == 15) { //20261128-21 add
            const int selected = document.value(prefix + QStringLiteral("image.head.0")).toInt();
            const QString rows = prefix + QStringLiteral("image.row");
            // A native timed project was saved on state 1 with the same PNG in both rows.
            if (selected != 0 && document.value(SourceDocument::indexed(rows, selected) + QStringLiteral(".1")) !=
                                 document.value(SourceDocument::indexed(rows, 0) + QStringLiteral(".1"))) {
                return fail(error, QStringLiteral("图片显示的非零预览状态使用不同图像，设备首帧尚待原厂对照。"));
            }
        }
    }
    if (document.values.contains(QStringLiteral("startup.head.0"))) { //20261128-5 add
        return fail(error, QStringLiteral("独立启动画面的设备编译尚待原厂包对照。"));
    }
    if (document.value(QStringLiteral("project.pages.count")).toInt() != 1) { //20261110-5 add: Read-only page traversal does not widen the one-page device configuration contract.
        return fail(error, QStringLiteral("多页原生源仅支持结构检查或整源归档，不能按单页设备默认配置编译。"));
    }
    if (document.value(QStringLiteral("page.head.19")).toString() != QStringLiteral("000")) //20261125-4 add
    {
        return fail(error, QStringLiteral("当前设备后端仅支持普通画面编号 000。"));
    }
    // V5.1 resolves these names to page list indices. A matching sole page always resolves to zero.
    name = document.value(QStringLiteral("page.head.18")).toString(); //20261128-10 change
    if (name.isEmpty() || document.value(QStringLiteral("config.head.4")).toString() != name ||
        document.value(QStringLiteral("config.head.11")).toString() != name ||
        document.value(QStringLiteral("trailer.settings.11")).toString() != name)
    {
        return fail(error, QStringLiteral("原生启动或屏保画面引用与唯一普通画面的名称不符。"));
    }
    updates.set(QStringLiteral("config.head.4"), QStringLiteral("画面1"));
    updates.set(QStringLiteral("config.head.11"), QStringLiteral("画面1"));
    systemStart = document.values.value(QStringLiteral("system.identity.0")).start;
    configStart = document.values.value(QStringLiteral("config.head.0")).start;
    configEnd = document.values.value(QStringLiteral("project.pages.count")).start;
    count = document.value(QStringLiteral("system.164.count")).toInt();
    current = document.value(QStringLiteral("system.identity.16")).toInt();
    if (count < 1 || count > 8 || document.value(QStringLiteral("system.identity.15")).toInt() != count ||
        current < 0 || current >= count) {
        return fail(error, QStringLiteral("原生工程语言数量、初始语言序号或注册表不对应。"));
    }
    for (i = 0; i < count; ++i) {
        name = document.value(SourceDocument::indexed(QStringLiteral("system.164"), i)).toString();
        if (name.isEmpty() || name.size() > 64 || languageNames.contains(name)) {
            return fail(error, QStringLiteral("原生工程语言名称为空、重复或超过已验证长度。"));
        }
        languageNames.append(name);
    }
    // Normalize the AMZ selector and observed language fields while still hashing the remaining settings.
    if (isAmz070Target(document.value(QStringLiteral("system.identity.1")).toString())) //20261122-3 add
    {
        updates.set(QStringLiteral("system.identity.1"), QStringLiteral("AMT070W124-L800X480R"));
        // Both descriptive strings are read from the AMZ panel catalog; all communication and configuration bytes stay in the hash.
        if (document.value(QStringLiteral("system.identity.6")).toString() == QStringLiteral("768000 Colors 7 TFT LCD") &&
            document.value(QStringLiteral("system.identity.7")).toString() == QStringLiteral("32M")) //20261127-5 add
        {
            updates.set(QStringLiteral("system.identity.6"), QStringLiteral("1667M Colors 7 TFT LCD"));
            updates.set(QStringLiteral("system.identity.7"), QStringLiteral("8M"));
        }
    }
    updates.set(QStringLiteral("system.identity.15"), 1);
    updates.set(QStringLiteral("system.identity.16"), 0);
    if (document.value(QStringLiteral("config.290.0")).toInt() < 0 ||
        document.value(QStringLiteral("config.290.0")).toInt() >= count) { //20261110-6 change: Check both independent indices without requiring equality.
        return fail(error, QStringLiteral("原生语言设置窗口保存的语言序号越界。"));
    }
    updates.set(QStringLiteral("config.290.0"), 0);
    appendWord(&languages, 1);
    appendString(&languages, QStringLiteral("中文"));
    registryStart = document.values.value(QStringLiteral("system.164.count")).start;
    registryEnd = document.values.value(QStringLiteral("system.flags.0")).start;
    updates.replacements.insert(registryStart, qMakePair(registryEnd, languages));
    // The independent device compiler rebuilds both schedules from the model. Keep every other system byte in the hash.
    if (!readSourceMacroSchedule(document, true, &schedule, error) ||
        !readSourceMacroSchedule(document, false, &schedule, error)) { //20261123-23 add
        return false;
    }
    emptySchedules = QByteArray(8, char(0));
    registryStart = document.values.value(QStringLiteral("system.174.count")).start;
    registryEnd = document.values.value(QStringLiteral("system.16c.count")).start;
    updates.replacements.insert(registryStart, qMakePair(registryEnd, emptySchedules));
    presets = QStringList{QStringLiteral("中文"), QStringLiteral("English"), QStringLiteral("德语"),
                          QStringLiteral("韩语"), QStringLiteral("日语"), QStringLiteral("法语")};
    nativePresets = QStringList{QStringLiteral("中文"), QStringLiteral("English"), QStringLiteral("µÂÓï"),
                                QStringLiteral("º«Óï"), QStringLiteral("ÈÕÓï"), QStringLiteral("·¨Óï")}; //20261110-6 add
    if (document.value(QStringLiteral("config.298.count")).toInt() != 0) {
        if (document.value(QStringLiteral("config.298.count")).toInt() != presets.size() || count > presets.size()) { //20261110-6 change
            return fail(error, QStringLiteral("原生工程含尚未核实的语言预设注册表。"));
        }
        for (i = 0; i < presets.size(); ++i) {
            name = document.value(SourceDocument::indexed(QStringLiteral("config.298"), i)).toString();
            if (i < count ? name != languageNames.at(i) : (name != presets.at(i) && name != nativePresets.at(i))) { //20261110-6 change: Active labels mirror the registry; unused slots retain an observed default.
                return fail(error, QStringLiteral("原生工程语言预设与原厂已核实列表不同。"));
            }
        }
        if (document.value(QStringLiteral("config.288.1")).toInt() != count - 1 || //20261110-6 change: The native count combo stores its zero-based selection.
            document.value(QStringLiteral("config.290.1")).toInt() != 1) {
            return fail(error, QStringLiteral("原生工程语言设置保存标志组合尚未核实。"));
        }
        updates.set(QStringLiteral("config.288.1"), 0);
        updates.set(QStringLiteral("config.290.1"), 0);
        languages.clear();
        appendWord(&languages, 0);
        registryStart = document.values.value(QStringLiteral("config.298.count")).start;
        registryEnd = document.values.value(QStringLiteral("config.290.0")).start;
        updates.replacements.insert(registryStart, qMakePair(registryEnd, languages));
    }
    //20261128-21 add: Check every gallery record before excluding its bytes from the independent device settings fingerprint.
    QMap<QString, QByteArray> verifiedPictures;
    if (!sourcePictures(document, &verifiedPictures, error)) { return false; }
    languages.clear();
    appendWord(&languages, 0);
    registryStart = document.values.value(QStringLiteral("config.284.count")).start;
    registryEnd = document.values.value(QStringLiteral("project.pages.count")).start;
    updates.replacements.insert(registryStart, qMakePair(registryEnd, languages));
    normalizedSystem = updates.render(systemStart, configStart);
    // Only the five typed, bounded fields are removed from the fingerprint. The wire image keeps their original values.
    updates.set(QStringLiteral("config.head.5"), 1);
    updates.set(QStringLiteral("config.head.6"), 10);
    updates.set(QStringLiteral("config.head.8"), 1);
    updates.set(QStringLiteral("config.head.14"), 1);
    updates.set(QStringLiteral("config.flags.1"), 0);
    normalizedConfig = updates.render(configStart, configEnd);
    if (!updates.error.isEmpty()) {
        return fail(error, updates.error);
    }
    systemHash = QCryptographicHash::hash(normalizedSystem, QCryptographicHash::Sha256).toHex();
    configHash = QCryptographicHash::hash(normalizedConfig, QCryptographicHash::Sha256).toHex();
    if (systemHash != QByteArray("61a579ec33b23d2872dc3d31f9900a72b24f6e56b1826bcd40b73dd7fbbc14a6") ||
        (configHash != QByteArray("ca3da07ec299bf5bedab28b73682a1b8ea0ee4867413dfc1a1ca4e91fda3c6ba") &&
         !supportsUnassignedSerialDefaults(document, configHash) &&
         !supportsNativeSystemDialogProfile(document, configHash) &&
         !supportsNativeLocalNavigationProfile(document, configHash) && //20261129-18 add
         !supportsNativeLocalAlarmProfile(document, languageNames, updates, configStart, configEnd) && //20261129-21 add
         !supportsNativeLocalSliderProfile(document, configHash) && //20261129-23 add
         !supportsNativeHistoryDataProfile(document, updates, configStart, configEnd) && //20261129-30 add
         !supportsNativeRecipeProfile(document, updates, configStart, configEnd) && //20261130-7 add
         !supportsReopenedStaticDrawing(document, updates, configStart, configEnd) && //20261128-40 add
         !applyNativeLocalPageIoProfile(document, updates, configStart, configEnd, systemSegment))) { //20261128-17 change
        return fail(error, QStringLiteral("该原生工程的系统、通信、语言或工程配置与已验证设备默认配置不同；可保留原始快照，但不能用默认系统段覆盖后下载。"));
    }
    if (systemSegment != nullptr) {
        // Offsets 3, 4, 8 and 22 are byte stores. The original writer inverts its source sound flag.
        (*systemSegment)[3] = char(screensaver);
        (*systemSegment)[4] = char(flicker);
        (*systemSegment)[8] = char(sound ^ 1);
        (*systemSegment)[22] = char(userLevel);
    }
    clearError(error);
    return true;
}

/******************************************************************************
 * Function Name   : applyNativeDeviceSystemSettings
 * Description     : Transfer supported source system options to a prepared V122 device segment.
 * Input Parameters: source snapshot, system segment, error
 * Return Value    : True on success, including projects that use the original template defaults.
 * Date            : 2026.11.28
 ******************************************************************************/
bool applyNativeDeviceSystemSettings(const QByteArray &source, QByteArray *systemSegment, QString *error) //20261128-10 add
{
    SourceDocument document(source); //20261129-18 add

    if (source.isEmpty()) {
        return true;
    }
    if (systemSegment == nullptr || systemSegment->size() != 4998) {
        return fail(error, QStringLiteral("原厂系统参数段长度必须为 4998 字节。"));
    }
    if (!document.parse()) {
        return fail(error, document.error);
    }
    return validateNativeDeviceSystem(document, systemSegment, error); //20261129-18 change
}

/******************************************************************************
 * Function Name   : authenticatedSource
 * Description     : Check the active file password on an already validated source stream.
 * Input Parameters: document, submitted password, optional authentication state, error
 * Return Value    : True when the active access condition is satisfied.
 * Date            : 2026.11.27
 ******************************************************************************/
static bool authenticatedSource(const SourceDocument &document, const QString &password,
                                bool *protectedFile, bool *passwordRequired, QString *error) //20261127-11 add
{
    int enabled;
    QString expected;

    if (passwordRequired) { *passwordRequired = false; }
    if (protectedFile) { *protectedFile = false; }
    enabled = document.value(QStringLiteral("config.270.0")).toInt();
    if (enabled == 0)
    {
        // Disabled files may still carry a dormant password. The original open dialog only checks active protection.
        clearError(error);
        return true;
    }
    expected = document.value(QStringLiteral("config.270.1")).toString();
    if (enabled != 1 || expected.isEmpty() || expected.size() > 11 || !expected.isValidUtf16())
    {
        return fail(error, QStringLiteral("原厂工程文件保护记录无效。"));
    }
    if (password != expected)
    {
        if (passwordRequired != nullptr)
        {
            *passwordRequired = true;
        }
        return fail(error, password.isEmpty() ? QStringLiteral("该文件有密码保护") :
            QStringLiteral("请输入正确的文件密码！"));
    }
    if (protectedFile != nullptr)
    {
        *protectedFile = true;
    }
    clearError(error);
    return true;
}

/******************************************************************************
 * Function Name   : authenticateNativeProjectFile
 * Description     : Validate the recovered protection flag and compare the original Qt string without returning it.
 * Input Parameters: data, password, protectedFile, passwordRequired, error
 * Return Value    : True after structural and optional password checks pass.
 * Date            : 2026.11.23
 ******************************************************************************/
bool authenticateNativeProjectFile(const QByteArray &data, const QString &password,
                                    bool *protectedFile, bool *passwordRequired,
                                    QString *error) //20261123-17 add
{
    SourceDocument document(data);

    if (passwordRequired != nullptr)
    {
        *passwordRequired = false;
    }
    if (protectedFile != nullptr)
    {
        *protectedFile = false;
    }
    if (!document.parse())
    {
        return fail(error, document.error);
    }

    return authenticatedSource(document, password, protectedFile, passwordRequired, error);
}

/******************************************************************************
 * Function Name   : discardNativeFilePassword
 * Description     : Remove the confirmed legacy file password fields before a snapshot enters unencrypted KSP JSON.
 * Input Parameters: data, error
 * Return Value    : True after validating the sanitized snapshot.
 * Date            : 2026.11.23
 ******************************************************************************/
bool discardNativeFilePassword(QByteArray *data, QString *error) //20261123-17 add
{
    SourceField enabled;
    SourceField password;
    QByteArray replacement(1, char(0));
    QByteArray clean;

    if (data == nullptr)
    {
        return fail(error, QStringLiteral("原厂工程快照输出为空。"));
    }
    SourceDocument document(*data);
    if (!document.parse())
    {
        return fail(error, document.error);
    }
    enabled = document.values.value(QStringLiteral("config.270.0"));
    password = document.values.value(QStringLiteral("config.270.1"));
    if (enabled.kind != 'b' || password.kind != 'q' || enabled.end != password.start)
    {
        return fail(error, QStringLiteral("无法识别原厂文件密码记录。"));
    }
    if (enabled.value.toInt() == 0 && password.value.toString().isEmpty())
    {
        clearError(error);
        return true;
    }

    // Keep the original project bytes in memory. Alter only the legacy flag and QString in the KSP copy.
    appendWord(&replacement, NullQString);
    clean = *data;
    clean.replace(enabled.start, password.end - enabled.start, replacement);
    if (!validateNativeProjectSourceStructure(clean, error))
    {
        return false;
    }
    *data = clean;
    return true;
}

/******************************************************************************
 * Function Name   : nativeProjectInitialLanguageIndex
 * Description     : Resolve the original startup language by name without confusing transient editor selection with firmware settings.
 * Input Parameters: project, index, error
 * Return Value    : True after replacing index; malformed snapshots leave the output unchanged.
 * Date            : 2026.11.09
 ******************************************************************************/
bool nativeProjectInitialLanguageIndex(const HmiProject &project, u16 *index,
                                       QString *error, bool allowRetainedConfiguration) //20261130-7 change
{
    SourceDocument document(project.nativeSourceSnapshot);
    QStringList names;
    QString name;
    int count;
    int initial;
    int mapped;
    int i;

    if (index == nullptr) {
        return fail(error, QStringLiteral("原生初始语言序号输出为空。"));
    }
    if (!project.validateSinglePageBackend(error, true, allowRetainedConfiguration)) { //20261130-7 change
        return false;
    }
    if (project.nativeSourceSnapshot.isEmpty()) {
        *index = static_cast<u16>(project.startupLanguage.isEmpty() ? 0 : project.languages.indexOf(project.startupLanguage)); //20261110-5 change
        clearError(error);
        return true;
    }
    if (!document.parse()) {
        return fail(error, document.error);
    }
    if (document.value(QStringLiteral("project.pages.count")).toInt() != 1) { //20261110-5 add: A multi-page snapshot cannot supply startup settings for a flattened single-page model.
        return fail(error, QStringLiteral("原生快照含多个页面，不能为单页活动模型派生启动语言。"));
    }
    if (document.value(QStringLiteral("page.head.19")).toString() != QStringLiteral("000")) //20261125-4 add
    {
        return fail(error, QStringLiteral("当前设备后端仅支持普通画面编号 000。"));
    }
    if (deviceTargetIdentityByte(document.value(QStringLiteral("system.identity.1")).toString()) !=
        deviceTargetIdentityByte(project.targetModel)) //20261122-3 add
    {
        return fail(error, QStringLiteral("原生快照的目标型号与当前工程不符。"));
    }
    count = document.value(QStringLiteral("system.164.count")).toInt();
    initial = document.value(QStringLiteral("system.identity.16")).toInt();
    if (count < 1 || count > 8 || document.value(QStringLiteral("system.identity.15")).toInt() != count ||
        initial < 0 || initial >= count || project.languages.isEmpty() || project.languages.size() > 8 ||
        document.value(QStringLiteral("config.290.0")).toInt() < 0 ||
        document.value(QStringLiteral("config.290.0")).toInt() >= count) { //20261110-6 change: The persisted dialog index does not supply the compiled system index.
        return fail(error, QStringLiteral("原生语言数量、初始语言序号或当前注册表无效。"));
    }
    for (i = 0; i < count; ++i) {
        name = document.value(SourceDocument::indexed(QStringLiteral("system.164"), i)).toString();
        if (name.isEmpty() || name.size() > 64 || names.contains(name)) {
            return fail(error, QStringLiteral("原生语言注册表存在空名称、重复名称或超长名称。"));
        }
        names.append(name);
    }
    for (i = 0; i < project.languages.size(); ++i) {
        if (project.languages.at(i).isEmpty() || project.languages.at(i).size() > 64 || project.languages.indexOf(project.languages.at(i)) != i) {
            return fail(error, QStringLiteral("当前语言注册表存在空名称、重复名称或超长名称。"));
        }
    }
    mapped = project.languages.indexOf(project.startupLanguage.isEmpty() ? names.at(initial) : project.startupLanguage); //20261110-5 change
    *index = static_cast<u16>(mapped >= 0 ? mapped : 0);
    clearError(error);
    return true;
}

/******************************************************************************
 * Function Name   : readNativeSourceAddress
 * Description     : Decode FUN_00574860 field order without converting it to a device address.
 * Input Parameters: data, offset, address, nextOffset, error
 * Return Value    : True for a complete source address record.
 * Date            : 2026.11.09
 ******************************************************************************/
bool readNativeSourceAddress(const QByteArray &data, qsizetype offset,
                              NativeSourceAddress *address, qsizetype *nextOffset,
                              QString *error) //20261109-0 add
{
    NativeSourceAddress result;
    SourceReader reader(data, offset);

    if (address == nullptr || nextOffset == nullptr) {
        return fail(error, QStringLiteral("原生源地址输出为空。"));
    }
    if (data.size() > MaximumSourceBytes || offset < 0 || offset >= data.size()) {
        return fail(error, QStringLiteral("原生源地址读取范围无效。"));
    }
    if (!reader.string(&result.text) || !reader.byte(&result.field0) ||
        !reader.byte(&result.field1) || !reader.byte(&result.field2) ||
        !reader.string(&result.numericText) || !reader.string(&result.registerText) ||
        !reader.byte(&result.field3) || !reader.word(&result.rawLength) ||
        !reader.string(&result.auxiliary)) {
        return fail(error, QStringLiteral("原生源地址记录被截断或 QString 长度无效。"));
    }
    *address = result;
    *nextOffset = reader.offset();
    clearError(error);
    return true;
}

/******************************************************************************
 * Function Name   : writeNativeSourceAddress
 * Description     : Reproduce source address strings, four opaque bytes and raw length exactly.
 * Input Parameters: address, data, error
 * Return Value    : True after a complete source record has been encoded.
 * Date            : 2026.11.09
 ******************************************************************************/
bool writeNativeSourceAddress(const NativeSourceAddress &address, QByteArray *data,
                               QString *error) //20261109-0 add
{
    QByteArray result;

    if (data == nullptr) {
        return fail(error, QStringLiteral("原生源地址编码输出为空。"));
    }
    if (!appendString(&result, address.text)) {
        return fail(error, QStringLiteral("原生源地址文本超过 QString 长度上限。"));
    }
    result.append(static_cast<char>(address.field0));
    result.append(static_cast<char>(address.field1));
    result.append(static_cast<char>(address.field2));
    if (!appendString(&result, address.numericText) || !appendString(&result, address.registerText)) {
        return fail(error, QStringLiteral("原生源地址寄存器文本超过 QString 长度上限。"));
    }
    result.append(static_cast<char>(address.field3));
    appendWord(&result, address.rawLength);
    if (!appendString(&result, address.auxiliary)) {
        return fail(error, QStringLiteral("原生源地址辅助文本超过 QString 长度上限。"));
    }
    *data = result;
    clearError(error);
    return true;
}

#include "native_multipage_source.cpp.inc" //20261127-8 add

/******************************************************************************
 * Function Name   : validateNativeDualPageSource
 * Description     : Require the whole retained AMZ project to satisfy the supported dual-page topology.
 * Input Parameters: parsed source document, diagnostic
 * Return Value    : True only for two eligible ordinary navigation pages.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool validateNativeDualPageSource(const SourceDocument &document, QString *error) //20261129-18 add
{
    HmiProject complete;

    if (document.values.contains(QStringLiteral("startup.head.0")) || !isNativeDualScreenTopology(document)) {
        return fail(error, QStringLiteral("设备配置投影只接收两张已核实的 AMZ 普通画面。"));
    }
    return importOrdinaryPages(document, &complete, error);
}

/******************************************************************************
 * Function Name   : validatedNativeDeviceProjection
 * Description     : Check the observed system settings before publishing a temporary page snapshot.
 * Input Parameters: full source document, page list index, optional output bytes, diagnostic
 * Return Value    : True after full system validation of the page.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool validatedNativeDeviceProjection(const SourceDocument &original, int index, QByteArray *local,
                                            QString *error) //20261129-18 add
{
    HmiProject projected;

    if (!nativePageProjection(original, index, &projected, error, true)) {
        return false;
    }
    SourceDocument document(projected.nativeSourceSnapshot);
    if (!document.parse()) {
        return fail(error, document.error);
    }
    if (!validateNativeDeviceSystem(document, nullptr, error)) {
        return false;
    }
    if (local != nullptr) {
        *local = projected.nativeSourceSnapshot;
    }
    return true;
}

/******************************************************************************
 * Function Name   : projectNativeDualPageForDevice
 * Description     : Obtain the validated temporary snapshot for one page in a complete AMZ device build.
 * Input Parameters: retained two-page source, page list index, output bytes, diagnostic
 * Return Value    : True with a single-page projection for device system settings.
 * Date            : 2026.11.29
 ******************************************************************************/
bool projectNativeDualPageForDevice(const QByteArray &source, int index, QByteArray *local,
                                    QString *error) //20261129-18 add
{
    SourceDocument document(source);

    if (local == nullptr || index < 0 || index > 1) {
        return fail(error, QStringLiteral("双页设备配置投影的页索引或输出无效。"));
    }
    if (!document.parse()) {
        return fail(error, document.error);
    }
    return validateNativeDualPageSource(document, error) && validatedNativeDeviceProjection(document, index, local, error);
}

/******************************************************************************
 * Function Name   : nativeProjectUsesSupportedDeviceDefaults
 * Description     : Validate one page or both members of a supported complete AMZ navigation project.
 * Input Parameters: retained source bytes, diagnostic
 * Return Value    : True for supported system settings on every page.
 * Date            : 2026.11.29
 ******************************************************************************/
bool nativeProjectUsesSupportedDeviceDefaults(const QByteArray &data, QString *error) //20261129-18 change
{
    SourceDocument document(data);

    if (!document.parse()) {
        return fail(error, document.error);
    }
    if (isNativeDualScreenTopology(document)) {
        return validateNativeDualPageSource(document, error) &&
               validatedNativeDeviceProjection(document, 0, nullptr, error) &&
               validatedNativeDeviceProjection(document, 1, nullptr, error);
    }
    return validateNativeDeviceSystem(document, nullptr, error);
}

/******************************************************************************
 * Function Name   : importNativeProjectSource
 * Description     : Import recovered single-page switch-family and static-text source records transactionally.
 * Input Parameters: data, project, error
 * Return Value    : True after complete parsing and supported semantic conversion.
 * Date            : 2026.11.09
 ******************************************************************************/
bool importNativeProjectSource(const QByteArray &data, HmiProject *project,
                                QString *error) //20261109-0 add
{
    SourceDocument document(data);

    if (project == nullptr) {
        return fail(error, QStringLiteral("原生工程导入目标为空。"));
    }
    if (!document.parse()) {
        return fail(error, document.error);
    }
    if (document.values.contains(QStringLiteral("startup.head.18"))) { //20261128-5 change
        return sourceProject(document, project, error);
    }
    if (document.value(QStringLiteral("project.pages.count")).toInt() > 1) //20261127-8 add
    {
        return importOrdinaryPages(document, project, error);
    }
    return sourceProject(document, project, error);
}

/******************************************************************************
 * Function Name   : writeSourceLineCurve
 * Description     : Serialize the editable path and stroke ahead of the original shared metadata.
 * Input Parameters: object, optional original object and its document prefix, output bytes, error
 * Return Value    : True after writing one complete native child record including its type.
 * Date            : 2026.11.25
 ******************************************************************************/
static bool writeSourceLineCurve(const HmiObject &object, const HmiObject *original,
                                 const SourceDocument &document, const QString &prefix,
                                 QByteArray *bytes, QString *error) //20261125-85 add
{
    QByteArray body;
    QDataStream stream(&body, QIODevice::WriteOnly);
    QPainterPath path = graphicPath(object.type, QRectF(object.geometry).translated(object.subpixelOffset), object.graphic);
    QColor stroke = object.graphic.lineColor;
    const bool retained = original != nullptr;
    const bool samePath = retained && object.graphic.points == original->graphic.points &&
                          object.graphic.curveControls == original->graphic.curveControls &&
                          object.geometry.size() == original->geometry.size() && object.graphic.endArrow == original->graphic.endArrow &&
                          (object.graphic.endArrow == 0 || object.graphic.lineWidth == original->graphic.lineWidth); //20261127-6 change
    const QString style = prefix + QStringLiteral("curve.style.");
    QString name = object.name;
    int width = object.graphic.lineWidth;
    qsizetype start, end;
    QPointF position;
    QByteArray address;
    NativeSourceAddress lb;

    if (!object.graphic.validate(object.type, error)) { return false; }
    if (object.graphic.endArrow && !samePath)
    {
        return fail(error, QStringLiteral("带末端箭头的曲线路径尚未核对原厂缓存，当前可保存为 .ksp。"));
    }
    stream.setVersion(QDataStream::Qt_4_8);
    stream << nativeStrokeTypes().value(object.type); //20261127-6 change
    if (samePath)
    {
        start = document.values.value(prefix + QStringLiteral("curve.elements.count")).start;
        end = document.values.value(style + QStringLiteral("0")).start;
        stream.writeRawData(document.bytes.constData() + start, end - start);
        position = QPointF(document.value(style + QStringLiteral("3")).toDouble(), document.value(style + QStringLiteral("4")).toDouble());
        position += QPointF(object.geometry.topLeft() - original->geometry.topLeft()) +
                    object.subpixelOffset - original->subpixelOffset; //20261127-6 add: A translation retains the exact vendor arrow geometry.
    }
    else
    {
        stream << path;
        if (object.graphic.nativeDrawingDraft) { position = QPointF(object.geometry.topLeft()) + object.subpixelOffset; }
    } //20261128-4 change: A newly copied empty path has no coordinates of its own to carry the anchor.
    if (retained && original->name == name) { name = document.value(style + QStringLiteral("6")).toString(); }
    if (retained && width == original->graphic.lineWidth) { width = document.value(style + QStringLiteral("1")).toInt(); }
    if (!retained && width == 1 && (object.type == QStringLiteral("line") || object.type == QStringLiteral("linecurve")))
    { width = 0; } //20261127-6 change: V5.1's plain/curve defaults are cosmetic, while polyline/free-line write width one.
    stroke.setAlpha(object.graphic.alpha);
    stream << object.graphic.alpha << width << stroke << position << true << name
           << object.graphic.lineStyle << object.graphic.endArrow << object.graphic.endCap;
    if (retained)
    {
        start = document.values.value(style + QStringLiteral("10")).start;
        end = document.values.value(prefix + QStringLiteral("z")).start;
        stream.writeRawData(document.bytes.constData() + start, end - start);
    }
    else
    {
        // Native static curves initialize three dormant conditions to LB0. Write defined defaults for inactive fields.
        lb.text = QStringLiteral("LB0"); lb.numericText = QStringLiteral("0"); lb.registerText = QStringLiteral("LB");
        lb.rawLength = 1; lb.auxiliary = QStringLiteral("");
        if (!writeNativeSourceAddress(lb, &address, error)) { return false; }
        stream << 0 << 0 << false << 0;
        stream.writeRawData(address.constData(), address.size());
        stream << 0 << 0 << false << 0; //20261128-22 change: V5.1 only loads 0/1 for the inactive notification enum.
        stream.writeRawData(address.constData(), address.size());
        stream << false << 0;
        stream.writeRawData(address.constData(), address.size());
        stream << 0 << 0 << 0;
    }
    if (stream.status() != QDataStream::Ok) { return fail(error, QStringLiteral("曲线记录写入失败。")); }
    *bytes = body;
    return true;
}

/******************************************************************************
 * Function Name   : writeProfileGeometry
 * Description     : Retain the native path on translations and style changes; regenerate it when its defining parameters change.
 * Input Parameters: object, original or null, source, box prefix, pending updates, error
 * Return Value    : True for a writable rounded rectangle or circular default-angle sector.
 * Date            : 2026.11.27
 ******************************************************************************/
static bool writeProfileGeometry(const HmiObject &object, const HmiObject *original, const SourceDocument &source,
                                 const QString &box, SourceUpdates *updates, QString *error) //20261127-6 add
{
    const bool rounded = object.type == QStringLiteral("roundrect");
    const int dimension = rounded ? 0 : 2;
    const auto profileKey = [&](int i) { return box + QStringLiteral("profile.") + QString::number(i); };
    const QRectF rect(rounded ? 0 : source.value(profileKey(0)).toDouble(), rounded ? 0 : source.value(profileKey(1)).toDouble(),
                      object.geometry.width(), object.geometry.height());
    const QPointF position = object.geometry.topLeft() + object.subpixelOffset - rect.topLeft();
    const auto change = [&](const QString &key, const QVariant &value) { if (source.value(key) != value) { updates->set(key, value); } };
    const bool resized = original ? original->geometry.size() != object.geometry.size() :
                         rect.width() != source.value(profileKey(dimension)).toDouble() || rect.height() != source.value(profileKey(dimension + 1)).toDouble();
    const bool radiiChanged = rounded && (source.value(profileKey(2)).toDouble() != object.graphic.radiusX ||
                                          source.value(profileKey(3)).toDouble() != object.graphic.radiusY);
    QByteArray path;
    QDataStream stream(&path, QIODevice::WriteOnly);
    qsizetype start, end;

    if (!rounded && rect.width() != rect.height()) { return fail(error, QStringLiteral("当前原厂扇形 SM 写入要求正方形包围框。")); }
    if (!original || original->geometry.topLeft() != object.geometry.topLeft() || original->subpixelOffset != object.subpixelOffset)
    {
        change(box + QStringLiteral("position.0"), position.x()); change(box + QStringLiteral("position.1"), position.y());
    }
    if (resized || radiiChanged)
    {
        stream.setVersion(QDataStream::Qt_4_8); stream << graphicPath(object.type, rect, object.graphic);
        if (stream.status() != QDataStream::Ok) { return fail(error, QStringLiteral("写入原厂图形缓存路径失败。")); }
        start = source.values.value(box + QStringLiteral("cache.count")).start; end = source.values.value(profileKey(0)).start;
        updates->replacements.insert(start, qMakePair(end, path));
        change(profileKey(dimension), rect.width()); change(profileKey(dimension + 1), rect.height());
        if (rounded) { change(profileKey(2), double(object.graphic.radiusX)); change(profileKey(3), double(object.graphic.radiusY)); }
    }
    return true;
}

/******************************************************************************
 * Function Name   : writeSourceBoxGraphic
 * Description     : Patch editable closed primitives while retaining labels and dormant vendor metadata.
 * Input Parameters: object, original object or null, source document, source prefix, bytes, error
 * Return Value    : True when a full nested or root control body has been encoded.
 * Date            : 2026.11.27
 ******************************************************************************/
static bool writeSourceBoxGraphic(const HmiObject &object, const HmiObject *original, const SourceDocument &document,
                                  QString prefix, QByteArray *bytes, QString *error) //20261127-6 add
{
    SourceDocument seed(QByteArray{});
    const SourceDocument *source = &document;
    QFile sample(QStringLiteral(":/native/graphics/%1.sm").arg(object.type));
    const GraphicProperties &graphic = object.graphic;
    const bool polygon = object.type == QStringLiteral("polygon");
    const bool profile = object.type == QStringLiteral("roundrect") || object.type == QStringLiteral("sector");
    const double x = object.geometry.x() + object.subpixelOffset.x();
    const double y = object.geometry.y() + object.subpixelOffset.y();
    QString box;
    double localX, localY;
    QByteArray pointBytes;
    QDataStream pointStream(&pointBytes, QIODevice::WriteOnly);
    qsizetype pointStart, pointEnd;
    QColor pen = graphic.lineColor, front = graphic.foreground, back = graphic.background;

    if (!graphic.validate(object.type, error)) { return false; }
    if (!object.geometry.isValid() || !std::isfinite(x) || !std::isfinite(y) || std::abs(x) > 32768 || std::abs(y) > 32768 ||
        object.geometry.width() > 32768 || object.geometry.height() > 32768)
    {
        return fail(error, QStringLiteral("闭合图形的坐标及尺寸超出可编辑范围。"));
    }
    if (!original)
    {
        if (!sample.open(QIODevice::ReadOnly)) { return fail(error, QStringLiteral("无法读取原厂图形记录种子。")); }
        seed.bytes = sample.readAll();
        if (!seed.parse() || seed.objectPrefixes.isEmpty()) { return fail(error, QStringLiteral("原厂图形记录边界无效。")); }
        source = &seed; prefix = seed.objectPrefixes.first();
    }
    box = prefix + QStringLiteral("box.");
    SourceUpdates updates(*source);
    if (!original) { //20261128-22 add: A new item must supply values accepted by V5.1's enum reader.
        static constexpr std::pair<const char *, int> fields[] = {
            {"touch.1", 3}, {"gate.0", 1}, {"gate.3", 1}, {"visibility.1", 3}, {"end.0", 1}
        };
        for (const auto &[field, maximum] : fields) {
            const QString key = box + QLatin1String(field);
            const int value = source->value(key).toInt();
            if (value < 0 || value > maximum) { updates.set(key, 0); }
        }
    }
    // Compare decoded values first. The original 11-byte QColor or dormant bit pattern may differ even for equal editor values.
    const auto setChanged = [&](const QString &key, const QVariant &value) {
        if (source->value(box + key) != value) { updates.set(box + key, value); }
    };
    if (profile)
    {
        if (!writeProfileGeometry(object, original, *source, box, &updates, error)) { return false; }
    }
    else if (!original || object.geometry != original->geometry || object.subpixelOffset != original->subpixelOffset ||
             (polygon && original->graphic.points != graphic.points))
    {
        localX = x - source->value(box + QStringLiteral("position.0")).toDouble();
        localY = y - source->value(box + QStringLiteral("position.1")).toDouble();
        if (polygon && original && original->geometry.size() == object.geometry.size() &&
            original->graphic.points == graphic.points)
        {
            // Translate the scene offset so fractional vertex coordinates keep their original wire representation.
            setChanged(QStringLiteral("position.0"), source->value(box + QStringLiteral("position.0")).toDouble() +
                       (x - original->geometry.x() - original->subpixelOffset.x()));
            setChanged(QStringLiteral("position.1"), source->value(box + QStringLiteral("position.1")).toDouble() +
                       (y - original->geometry.y() - original->subpixelOffset.y()));
        }
        else if (polygon)
        {
            pointStream.setVersion(QDataStream::Qt_4_8);
            pointStream << int(graphic.points.size());
            for (const QPointF &point : graphic.points)
            {
                pointStream << QPointF(localX + point.x() * object.geometry.width(), localY + point.y() * object.geometry.height());
            }
            if (pointStream.status() != QDataStream::Ok) { return fail(error, QStringLiteral("多边形顶点表写入失败。")); }
            pointStart = source->values.value(box + QStringLiteral("points.count")).start;
            pointEnd = source->values.value(box + QStringLiteral("alpha")).start;
            updates.replacements.insert(pointStart, qMakePair(pointEnd, pointBytes));
        }
        else
        {
            setChanged(QStringLiteral("corners.0"), localX); setChanged(QStringLiteral("corners.1"), localY);
            setChanged(QStringLiteral("corners.2"), localX + object.geometry.width());
            setChanged(QStringLiteral("corners.3"), localY + object.geometry.height());
        }
    }
    if (!original || original->name != object.name) { setChanged(QStringLiteral("name"), object.name); }
    if (!original || original->graphic.lineWidth != graphic.lineWidth)
    {
        setChanged(QStringLiteral("pen.1"), graphic.lineWidth == 1 && !polygon ? 0 : graphic.lineWidth);
    }
    if (polygon || object.type == QStringLiteral("sector")) { setChanged(QStringLiteral("alpha"), graphic.alpha); }
    pen.setAlpha(graphic.alpha); front.setAlpha(graphic.alpha); back.setAlpha(graphic.alpha);
    setChanged(QStringLiteral("pen.0"), pen); setChanged(QStringLiteral("brush.0"), back);
    setChanged(QStringLiteral("brush.1"), front); setChanged(QStringLiteral("line"), graphic.lineStyle);
    setChanged(QStringLiteral("fill"), graphic.fillStyle);
    *bytes = updates.render(source->values.value(prefix + QStringLiteral("type")).start, source->values.value(prefix + QStringLiteral("z")).start);
    if (!updates.error.isEmpty()) { return fail(error, updates.error); }
    return true;
}

/******************************************************************************
 * Function Name   : exportNativeProjectSource
 * Description     : Preserve native metadata while replacing only supported parsed fields.
 * Input Parameters: project, data, error
 * Return Value    : True after a complete supported stream has been rebuilt and validated.
 * Date            : 2026.11.09
 ******************************************************************************/
bool exportNativeProjectSource(const HmiProject &project, QByteArray *data,
                                QString *error) //20261109-0 add
{
    SourceDocument document(project.nativeSourceSnapshot);
    SourceDocument verifiedDocument(QByteArray{}); //20261110-5 add: Validate semantic readability before publishing replacement bytes.
    SourceDocument seed(QByteArray{});
    SourceDocument textSeed(QByteArray{});
    SourceDocument wordSeed(QByteArray{}); //20261109-6 add
    SourceDocument lampSeed(QByteArray{}); //20261109-8 add
    SourceDocument functionSeed(QByteArray{}); //20261110-0 add
    SourceDocument multiStateSeed(QByteArray{}); //20261129-9 add
    SourceUpdates updates(document);
    HmiProject original;
    HmiProject verifiedProject; //20261110-5 add
    HmiProject seedProject;
    HmiProject textSeedProject;
    HmiProject wordSeedProject; //20261109-6 add
    HmiProject lampSeedProject; //20261109-8 add
    HmiProject functionSeedProject; //20261110-0 add
    HmiProject resizedProject;
    HmiObject originalObject;
    HmiObject sourceObject; //20261127-5 add
    HmiObject multiStateSeedObject; //20261129-9 add
    QJsonObject before;
    QJsonObject after;
    QByteArray result;
    QByteArray objectBytes;
    QByteArray objectBlock;
    QByteArray languageBlock;
    QByteArray settingsLanguageBlock; //20261110-6 add: Preserve unused native dialog slots while updating active language labels.
    QByteArray resizedBytes;
    QFile seedFile(QStringLiteral(":/native/bit-button-default.sm"));
    QFile textSeedFile(QStringLiteral(":/samples/native_text.sm"));
    QFile wordSeedFile(QStringLiteral(":/native/word-button-default.sm")); //20261109-6 add
    QFile lampSeedFile(QStringLiteral(":/native/lamp-default.sm")); //20261109-8 add
    QFile functionSeedFile(QStringLiteral(":/native/function-button-default.sm")); //20261110-0 add
    QMap<QString, int> originalIndices;
    QSet<QString> ids;
    const SourceDocument *objectDocument;
    std::unique_ptr<SourceUpdates> objectUpdates;
    std::unique_ptr<SourceDocument> resizedDocument;
    QString prefix;
    QString languageName;
    qsizetype objectStart;
    qsizetype objectEnd;
    qsizetype listStart;
    qsizetype listEnd;
    bool newProject;
    bool isText;
    bool isWord; //20261109-6 add
    bool isLamp; //20261109-8 add
    bool isFunction; //20261110-0 add
    int originalIndex;
    int desiredStates;
    int objectIndex;
    int i;
    int settingsIndex; //20261110-6 add: Remap the independent native dialog selection by its original registered name.
    int settingsCount;
    u16 startupIndex; //20261110-5 add

    if (data == nullptr) {
        return fail(error, QStringLiteral("原生工程编码输出为空。"));
    }
    if (project.pageCount() > 1) //20261127-8 add
    {
        bool hasScreenButtons = false; //20261129-18 add
        for (const HmiPage &page : project.allPages()) {
            for (const HmiObject &object : page.objects) {
                hasScreenButtons = hasScreenButtons || object.type == QStringLiteral("screen");
            }
        }
        if (project.nativeSourceSnapshot.isEmpty() && !hasScreenButtons) { return extendOrdinaryPageSource(project, 1, data, error); }
        if (project.nativeSourceSnapshot.isEmpty() || !document.parse()) { return fail(error, document.error.isEmpty()
            ? QStringLiteral("双页画面按钮需要已核实的原厂 SM。") : document.error); }
        if (hasScreenButtons && (project.pageCount() != 2 || !isNativeDualScreenTopology(document))) {
            return fail(error, QStringLiteral("目前仅支持保留 000、009 两个普通页的画面按钮源工程。"));
        }
        if (project.pageCount() > document.value(QStringLiteral("project.pages.count")).toInt())
        {
            return extendOrdinaryPageSource(project, document.value(QStringLiteral("project.pages.count")).toInt(), data, error);
        }
        if (document.value(QStringLiteral("project.pages.count")).toInt() > 1) { return exportOrdinaryPages(project, document, data, error); }
    }
    if (!project.validateSinglePageBackend(error, false, true)) { //20261129-21 change: Export a numbered page without flattening any topology.
        return false;
    }
    Q_FOREACH (originalObject, project.objects) //20261124-15 add: Native SM has no recovered appearance flip field.
    {
        if (originalObject.hasAppearanceFlip())
        {
            return fail(error, QStringLiteral("控件 %1 的翻转无法写入原厂 .sm，请保存为 .ksp。").arg(originalObject.name));
        }
    }
    if (!project.activePageExtensions.isEmpty()) { //20261110-5 add: Page extensions have no recovered source carrier; stripping the pages JSON must not silently discard them.
        return fail(error, QStringLiteral("当前画面扩展元数据尚无已恢复的原生源映射，已取消保存以避免丢失。"));
    }
    newProject = project.nativeSourceSnapshot.isEmpty();
    if (newProject) {
        if (!seedFile.open(QIODevice::ReadOnly)) {
            return fail(error, QStringLiteral("未嵌入已核实原生seed资源 :/native/bit-button-default.sm，不能生成新工程。"));
        }
        document.bytes = seedFile.readAll();
        seedFile.close();
    }
    if (!document.parse()) {
        return fail(error, document.error);
    }
    if (document.value(QStringLiteral("config.270.0")).toInt() != 0) //20261127-5 add
    {
        // A protected SM can only be re-emitted with the same authenticated session password and original protection fields.
        if (!authenticateNativeProjectFile(document.bytes, project.filePassword, nullptr, nullptr, error)) { return false; }
    }
    else if (!project.filePassword.isEmpty())
    {
        return fail(error, QStringLiteral("当前文件密码无法保留到这份原厂 .sm；请保存为受保护的 .ksp。"));
    }
    if (!sourceProject(document, &original, error)) {
        return false;
    }
    if (!newProject && deviceTargetIdentityByte(original.targetModel) != deviceTargetIdentityByte(project.targetModel)) //20261127-5 add
    {
        return fail(error, QStringLiteral("原厂快照与当前工程的屏型号不符，无法保留原机型配置。"));
    }
    if (newProject && isAmz070Target(project.targetModel)) //20261127-5 add
    {
        // V122 retains its template ID in header.2 and system.flags.42. The two model selectors and panel description come from the AMZ SM and model.dat.
        updates.set(QStringLiteral("system.identity.1"), QStringLiteral("AMZ070W01"));
        updates.set(QStringLiteral("system.identity.6"), QStringLiteral("768000 Colors 7 TFT LCD"));
        updates.set(QStringLiteral("system.identity.7"), QStringLiteral("32M"));
        updates.set(QStringLiteral("trailer.settings.2"), QStringLiteral("AMZ070W01"));
        updates.set(QStringLiteral("trailer.settings.0"), QStringLiteral(""));
    }
    if (project.objects.size() > 1024) {
        return fail(error, QStringLiteral("原生单页控件数量超过已验证的 1024 输入保护范围。"));
    }
    if (project.languages.isEmpty() || project.languages.size() > 8 || !project.languages.contains(project.activeLanguage)) {
        return fail(error, QStringLiteral("原生源语言数量须为 1..8 且当前语言须存在于注册表中。"));
    }
    for (i = 0; i < project.languages.size(); ++i) {
        languageName = project.languages.at(i);
        if (languageName.isEmpty() || languageName.size() > 64 || project.languages.indexOf(languageName) != i) {
            return fail(error, QStringLiteral("原生源语言名称为空、重复或超出已验证长度。"));
        }
    }
    before = original.toJson();
    after = project.toJson();
    // The profile is checked against the retained source above. Both KSP spellings select the same native AMZ model.
    before.remove(QStringLiteral("targetModel")); after.remove(QStringLiteral("targetModel")); //20261127-5 add
    before.remove(QStringLiteral("projectName")); after.remove(QStringLiteral("projectName"));
    before.remove(QStringLiteral("resolution")); after.remove(QStringLiteral("resolution"));
    before.remove(QStringLiteral("pages")); after.remove(QStringLiteral("pages"));
    before.remove(QStringLiteral("nativeSourceSnapshot")); after.remove(QStringLiteral("nativeSourceSnapshot"));
    before.remove(QStringLiteral("nativeSourceWarnings")); after.remove(QStringLiteral("nativeSourceWarnings"));
    before.remove(QStringLiteral("schemaVersion")); after.remove(QStringLiteral("schemaVersion"));
    before.remove(QStringLiteral("languages")); after.remove(QStringLiteral("languages"));
    before.remove(QStringLiteral("activeLanguage")); after.remove(QStringLiteral("activeLanguage"));
    before.remove(QStringLiteral("activePageId")); after.remove(QStringLiteral("activePageId")); //20261110-5 add: These IDs belong to KSP editing, not a recovered native ID mapping.
    before.remove(QStringLiteral("startupPageId")); after.remove(QStringLiteral("startupPageId"));
    before.remove(QStringLiteral("pageOrder")); after.remove(QStringLiteral("pageOrder"));
    before.remove(QStringLiteral("startupLanguage")); after.remove(QStringLiteral("startupLanguage"));
    before.remove(QStringLiteral("projectId")); after.remove(QStringLiteral("projectId"));
    before.remove(QStringLiteral("macroIds")); after.remove(QStringLiteral("macroIds"));
    before.remove(QStringLiteral("configurationNodes")); after.remove(QStringLiteral("configurationNodes")); //20261123-23 change: Only project macro schedules pass the topology gate.
    before.remove(QStringLiteral("references")); after.remove(QStringLiteral("references"));
    if (!patchSourcePictures(document, original, project, &updates, error)) { return false; } //20261127-14 change
    if (!patchSourceMacros(document, original, project, &updates, error) ||
        !patchSourceMacroSchedules(document, original, project, &updates, error) ||
        !patchSourceAlarmRegistration(original, project, &updates, error) ||
        !patchNativeHistoryCollection(original, project, &updates, error) ||
        !patchNativeRecipeDefinition(original, project, &updates, error)) { //20261130-7 change
        return false;
    }
    before.remove(QStringLiteral("macros")); after.remove(QStringLiteral("macros"));
    before.remove(QStringLiteral("pictures")); after.remove(QStringLiteral("pictures"));
    //20261125-85 add: Schema 12 emits an empty animation library for new graphics; the V122 seed omits it.
    for (QJsonObject *root : {&before, &after})
    {
        const QString key = QStringLiteral("animations");
        if (root->value(key).isObject() && root->value(key).toObject().isEmpty()) { root->remove(key); }
    }
    if (before != after) {
        return fail(error, QStringLiteral("原生源保存尚不支持本次系统、通信、语言、图片库或宏配置编辑；已取消保存以保留原始元数据。"));
    }
    if (project.name != original.name) {
        updates.set(QStringLiteral("trailer.settings.1"), project.name + QStringLiteral(".sm"));
    }
    if (project.pageName != original.pageName) {
        updates.set(QStringLiteral("page.head.18"), project.pageName);
        updates.set(QStringLiteral("config.head.4"), project.pageName);
        updates.set(QStringLiteral("config.head.11"), project.pageName);
        updates.set(QStringLiteral("trailer.settings.11"), project.pageName);
    }
    if (project.activePageNumber.value_or(0) != original.activePageNumber.value_or(0)) //20261125-4 add
    {
        updates.set(QStringLiteral("page.head.19"), QStringLiteral("%1").arg(project.activePageNumber.value_or(0), 3, 10, QLatin1Char('0')));
    }
    if (project.pageWidth != original.pageWidth || project.pageHeight != original.pageHeight) {
        return fail(error, QStringLiteral("原生型号分辨率绑定尚未验证可写，不能改变页面尺寸。"));
    }
    if (project.languages != original.languages) {
        updates.set(QStringLiteral("system.identity.15"), project.languages.size());
        // The editor's current language is transient; preserve the original startup language when it still exists.
        updates.set(QStringLiteral("system.identity.16"), qMax(0, project.languages.indexOf(original.activeLanguage)));
        settingsIndex = document.value(QStringLiteral("config.290.0")).toInt(); //20261110-6 change
        updates.set(QStringLiteral("config.290.0"), qMax(0, project.languages.indexOf(original.languages.at(settingsIndex))));
        appendWord(&languageBlock, static_cast<u32>(project.languages.size()));
        for (i = 0; i < project.languages.size(); ++i) {
            if (!appendString(&languageBlock, project.languages.at(i))) {
                return fail(error, QStringLiteral("原生源语言名称编码失败。"));
            }
        }
        listStart = document.values.value(QStringLiteral("system.164.count")).start;
        listEnd = document.values.value(QStringLiteral("system.flags.0")).start;
        updates.replacements.insert(listStart, qMakePair(listEnd, languageBlock));
        settingsCount = document.value(QStringLiteral("config.298.count")).toInt(); //20261110-6 add
        if (settingsCount > 0) {
            if (settingsCount != document.value(QStringLiteral("config.288.0")).toInt() ||
                original.languages.size() > settingsCount ||
                document.value(QStringLiteral("config.288.1")).toInt() != original.languages.size() - 1 ||
                document.value(QStringLiteral("config.290.1")).toInt() != 1) {
                return fail(error, QStringLiteral("原生语言设置窗口的保存组合尚未恢复，不能重排或改写语言表。"));
            }
            for (i = 0; i < original.languages.size(); ++i) {
                if (document.value(SourceDocument::indexed(QStringLiteral("config.298"), i)).toString() != original.languages.at(i)) {
                    return fail(error, QStringLiteral("原生语言设置槽与活动语言表不同，不能用当前注册表覆盖未知配置。"));
                }
            }
            if (project.languages.size() > settingsCount) {
                return fail(error, QStringLiteral("当前语言数量超过原生设置窗口已保存的语言槽，源文件未修改。"));
            }
            appendWord(&settingsLanguageBlock, static_cast<u32>(settingsCount));
            for (i = 0; i < settingsCount; ++i) {
                languageName = i < project.languages.size() ? project.languages.at(i) :
                    document.value(SourceDocument::indexed(QStringLiteral("config.298"), i)).toString();
                if (!appendString(&settingsLanguageBlock, languageName)) {
                    return fail(error, QStringLiteral("原生语言设置窗口名称编码失败。"));
                }
            }
            updates.set(QStringLiteral("config.288.1"), project.languages.size() - 1);
            listStart = document.values.value(QStringLiteral("config.298.count")).start;
            listEnd = document.values.value(QStringLiteral("config.290.0")).start;
            updates.replacements.insert(listStart, qMakePair(listEnd, settingsLanguageBlock));
        }
    }
    if (!project.startupLanguage.isEmpty()) { //20261110-6 change: Native compilation uses the system selection; preserve the separate dialog value.
        if (!nativeProjectInitialLanguageIndex(project, &startupIndex, error)) {
            return false;
        }
        updates.set(QStringLiteral("system.identity.16"), startupIndex);
    }
    for (i = 0; i < original.objects.size(); ++i) {
        originalIndices.insert(original.objects.at(i).id, i);
    }
    for (i = 0; i < project.objects.size(); ++i) {
        if (sourceAlarmObjectType(project.objects.at(i).type)) { //20261129-21 add
            const HmiObject &item = project.objects.at(i);
            QByteArray record;
            QDataStream stream(&record, QIODevice::WriteOnly);

            originalIndex = newProject ? -1 : originalIndices.value(item.id, -1);
            if (originalIndex < 0 || !item.group.isEmpty() || ids.contains(item.id)) {
                return fail(error, QStringLiteral("报警控件原厂保存须保留原控件记录和唯一编号。"));
            }
            ids.insert(item.id);
            prefix = document.objectPrefixes.at(originalIndex);
            if (!writeSourceAlarmControl(original.objects.at(originalIndex), item, document, prefix, &objectBytes, error)) {
                return false;
            }
            stream.setVersion(QDataStream::Qt_4_8);
            stream << u8(document.value(prefix + QStringLiteral("movable")).toInt());
            stream.writeRawData(objectBytes.constData(), objectBytes.size());
            stream << item.layer;
            if (stream.status() != QDataStream::Ok) {
                return fail(error, QStringLiteral("报警控件层级编码失败。"));
            }
            objectBlock.append(record);
            continue;
        }
        if (project.objects.at(i).type == QStringLiteral("slider")) { //20261129-23 add
            const HmiObject &item = project.objects.at(i);
            QByteArray record;
            QDataStream stream(&record, QIODevice::WriteOnly);
            originalIndex = newProject ? -1 : originalIndices.value(item.id, -1);
            if (item.id.isEmpty() || ids.contains(item.id) || originalIndex < 0 ||
                original.objects.at(originalIndex).type != item.type) {
                return fail(error, QStringLiteral("滑动开关 SM 导出需要已有且未更换类型的原厂记录。"));
            }
            ids.insert(item.id);
            prefix = document.objectPrefixes.at(originalIndex);
            if (!writeNativeSlider(original.objects.at(originalIndex), item, document,
                                   prefix, &objectBytes, error)) {
                return false;
            }
            // This branch carries the outside Qt fields explicitly on the standalone source writer.
            stream.setVersion(QDataStream::Qt_4_8); //20261129-23 change
            stream << u8(document.value(prefix + QStringLiteral("movable")).toInt());
            stream.writeRawData(objectBytes.constData(), objectBytes.size());
            stream << item.layer;
            if (stream.status() != QDataStream::Ok) {
                return fail(error, QStringLiteral("滑动开关层级编码失败。"));
            }
            objectBlock.append(record);
            continue;
        }
        if (project.objects.at(i).type == QStringLiteral("track")) { //20261130-4 add
            const HmiObject &item = project.objects.at(i);
            QByteArray record;
            QDataStream stream(&record, QIODevice::WriteOnly);

            originalIndex = newProject ? -1 : originalIndices.value(item.id, -1);
            if (originalIndex < 0 || item.id.isEmpty() || !item.group.isEmpty() || ids.contains(item.id)) {
                return fail(error, QStringLiteral("移动轨迹 SM 导出需要保留原控件记录和唯一编号。"));
            }
            ids.insert(item.id);
            if (!writeSourceMoveTrackControl(original.objects.at(originalIndex), item, document,
                                              document.objectPrefixes.at(originalIndex), &objectBytes, error)) {
                return false;
            }
            prefix = document.objectPrefixes.at(originalIndex);
            // Preserve the native Qt mover flag and layer around the move-track body.
            stream.setVersion(QDataStream::Qt_4_8);
            stream << u8(document.value(prefix + QStringLiteral("movable")).toInt());
            stream.writeRawData(objectBytes.constData(), objectBytes.size());
            stream << double(item.layer);
            if (stream.status() != QDataStream::Ok) {
                return fail(error, QStringLiteral("移动轨迹层级编码失败。"));
            }
            objectBlock.append(record);
            continue;
        }
        if (project.objects.at(i).type == QStringLiteral("multifunction")) { //20261130-5 add
            const HmiObject &item = project.objects.at(i);
            QByteArray record;
            QDataStream stream(&record, QIODevice::WriteOnly);

            originalIndex = newProject ? -1 : originalIndices.value(item.id, -1);
            if (originalIndex < 0 || item.id.isEmpty() || !item.group.isEmpty() || ids.contains(item.id)) {
                return fail(error, QStringLiteral("多功能按钮 SM 导出需要保留原控件记录和唯一编号。"));
            }
            ids.insert(item.id);
            prefix = document.objectPrefixes.at(originalIndex);
            if (!writeNativeMultiFunction(original.objects.at(originalIndex), item, document,
                                              prefix, document.values.value(prefix + QStringLiteral("z")).start,
                                          &objectBytes, error)) {
                return false;
            }
            // Preserve the native Qt button flag and layer around the multifunction body.
            stream.setVersion(QDataStream::Qt_4_8);
            stream << u8(document.value(prefix + QStringLiteral("movable")).toInt());
            stream.writeRawData(objectBytes.constData(), objectBytes.size());
            stream << double(item.layer);
            if (stream.status() != QDataStream::Ok) {
                return fail(error, QStringLiteral("多功能按钮层级编码失败。"));
            }
            objectBlock.append(record);
            continue;
        }
        if (project.objects.at(i).type == QStringLiteral("wheel")) { //20261130-3 add
            const HmiObject &item = project.objects.at(i);
            QByteArray record;
            QDataStream stream(&record, QIODevice::WriteOnly);

            originalIndex = newProject ? -1 : originalIndices.value(item.id, -1);
            if (originalIndex < 0 || item.id.isEmpty() || !item.group.isEmpty() || ids.contains(item.id)) {
                return fail(error, QStringLiteral("滚轮 SM 导出需要保留原控件记录和唯一编号。"));
            }
            ids.insert(item.id);
            if (!writeSourceWheelControl(original.objects.at(originalIndex), item, document,
                                           document.objectPrefixes.at(originalIndex), &objectBytes, error)) {
                return false;
            }
            prefix = document.objectPrefixes.at(originalIndex);
            // Preserve the native Qt root mover flag and layer around the wheel body.
            stream.setVersion(QDataStream::Qt_4_8);
            stream << u8(document.value(prefix + QStringLiteral("movable")).toInt());
            stream.writeRawData(objectBytes.constData(), objectBytes.size());
            stream << double(item.layer);
            if (stream.status() != QDataStream::Ok) {
                return fail(error, QStringLiteral("滚轮层级编码失败。"));
            }
            objectBlock.append(record);
            continue;
        }
        if (project.objects.at(i).type == QStringLiteral("dropdown")) { //20261130-2 add
            const HmiObject &item = project.objects.at(i);
            QByteArray record;
            QDataStream stream(&record, QIODevice::WriteOnly);

            originalIndex = newProject ? -1 : originalIndices.value(item.id, -1);
            if (originalIndex < 0 || item.id.isEmpty() || !item.group.isEmpty() || ids.contains(item.id)) {
                return fail(error, QStringLiteral("下拉框 SM 导出需要保留原控件记录和唯一编号。"));
            }
            ids.insert(item.id);
            if (!writeSourceDropdownControl(original.objects.at(originalIndex), item, document,
                                              document.objectPrefixes.at(originalIndex), &objectBytes, error)) {
                return false;
            }
            prefix = document.objectPrefixes.at(originalIndex);
            // Preserve the native Qt mover flag and layer around the dropdown body.
            stream.setVersion(QDataStream::Qt_4_8);
            stream << u8(document.value(prefix + QStringLiteral("movable")).toInt());
            stream.writeRawData(objectBytes.constData(), objectBytes.size());
            stream << double(item.layer);
            if (stream.status() != QDataStream::Ok) {
                return fail(error, QStringLiteral("下拉框层级编码失败。"));
            }
            objectBlock.append(record);
            continue;
        }
        if (project.objects.at(i).type == QStringLiteral("flow")) { //20261130-1 add
            const HmiObject &item = project.objects.at(i);
            QByteArray record;
            QDataStream stream(&record, QIODevice::WriteOnly);

            originalIndex = newProject ? -1 : originalIndices.value(item.id, -1);
            if (originalIndex < 0 || item.id.isEmpty() || !item.group.isEmpty() || ids.contains(item.id)) {
                return fail(error, QStringLiteral("流动块 SM 导出需要保留原控件记录和唯一编号。"));
            }
            ids.insert(item.id);
            if (!writeSourceFlowBlockControl(original.objects.at(originalIndex), item, document,
                                             document.objectPrefixes.at(originalIndex), &objectBytes, error)) {
                return false;
            }
            prefix = document.objectPrefixes.at(originalIndex);
            // Serialize the Qt root's retained flags around the written object body.
            stream.setVersion(QDataStream::Qt_4_8);
            stream << u8(document.value(prefix + QStringLiteral("movable")).toInt());
            stream.writeRawData(objectBytes.constData(), objectBytes.size());
            stream << double(item.layer);
            if (stream.status() != QDataStream::Ok) {
                return fail(error, QStringLiteral("流动块层级编码失败。"));
            }
            objectBlock.append(record);
            continue;
        }
        if (project.objects.at(i).type == QStringLiteral("historytrend")) { //20261130-6 add
            const HmiObject &item = project.objects.at(i);
            const HmiConfigurationNode *collection = nativeSourceHistoryCollectionNode(project);
            QByteArray record;
            QDataStream stream(&record, QIODevice::WriteOnly);

            originalIndex = newProject ? -1 : originalIndices.value(item.id, -1);
            if (originalIndex < 0 || item.id.isEmpty() || !item.group.isEmpty() || ids.contains(item.id) || collection == nullptr ||
                collection->id != item.historyTrend.collectionId) {
                return fail(error, QStringLiteral("历史趋势 SM 导出需要保留原控件记录和有效的原厂采集组。"));
            }
            ids.insert(item.id);
            prefix = document.objectPrefixes.at(originalIndex);
            if (!writeNativeHistoryTrend(original.objects.at(originalIndex), item, document, prefix, collection->name,
                                         document.values.value(prefix + QStringLiteral("z")).start, &objectBytes, error)) {
                return false;
            }
            // Preserve the original movement flag and layer alongside the history-trend body.
            stream.setVersion(QDataStream::Qt_4_8);
            stream << u8(document.value(prefix + QStringLiteral("movable")).toInt());
            stream.writeRawData(objectBytes.constData(), objectBytes.size());
            stream << double(item.layer);
            if (stream.status() != QDataStream::Ok) {
                return fail(error, QStringLiteral("历史趋势层级编码失败。"));
            }
            objectBlock.append(record);
            continue;
        }
        if (project.objects.at(i).type == QStringLiteral("recipe")) { //20261130-7 add
            const HmiObject &item = project.objects.at(i);
            const HmiConfigurationNode *recipe = nativeSourceRecipeDefinitionNode(project);
            QByteArray record;
            QDataStream stream(&record, QIODevice::WriteOnly);

            originalIndex = newProject ? -1 : originalIndices.value(item.id, -1);
            if (originalIndex < 0 || item.id.isEmpty() || !item.group.isEmpty() || ids.contains(item.id) || recipe == nullptr ||
                recipe->id != item.recipeDisplay.recipeId) {
                return fail(error, QStringLiteral("配方显示器 SM 导出需要保留原控件记录和有效的配方定义。"));
            }
            ids.insert(item.id);
            prefix = document.objectPrefixes.at(originalIndex);
            if (!writeNativeRecipeDisplay(original.objects.at(originalIndex), item, document, prefix, recipe->name,
                                          document.values.value(prefix + QStringLiteral("z")).start, &objectBytes, error)) {
                return false;
            }
            // Preserve the native Qt movement flag and layer alongside the recipe body.
            stream.setVersion(QDataStream::Qt_4_8);
            stream << u8(document.value(prefix + QStringLiteral("movable")).toInt());
            stream.writeRawData(objectBytes.constData(), objectBytes.size());
            stream << double(item.layer);
            if (stream.status() != QDataStream::Ok) {
                return fail(error, QStringLiteral("配方显示器层级编码失败。"));
            }
            objectBlock.append(record);
            continue;
        }
        if (project.objects.at(i).type == QStringLiteral("datagroup") ||
            project.objects.at(i).type == QStringLiteral("historydata")) { //20261129-27 change
            const HmiObject &item = project.objects.at(i);
            QByteArray record;
            QDataStream stream(&record, QIODevice::WriteOnly);

            originalIndex = newProject ? -1 : originalIndices.value(item.id, -1);
            if (originalIndex < 0 || item.id.isEmpty() || !item.group.isEmpty() || ids.contains(item.id)) {
                return fail(error, QStringLiteral("采样或历史控件 SM 导出需要保留原控件记录和唯一编号。"));
            }
            ids.insert(item.id);
            prefix = document.objectPrefixes.at(originalIndex);
            if (!(item.type == QStringLiteral("historydata")
                    ? writeNativeHistoryData(original.objects.at(originalIndex), item, document, prefix, &objectBytes, error)
                    : writeSourceDataGroupControl(original.objects.at(originalIndex), item, document, prefix, &objectBytes, error))) {
                return false;
            }
            // Preserve the root Qt fields that surround the saved object body.
            stream.setVersion(QDataStream::Qt_4_8);
            stream << u8(document.value(prefix + QStringLiteral("movable")).toInt());
            stream.writeRawData(objectBytes.constData(), objectBytes.size());
            stream << double(item.layer);
            if (stream.status() != QDataStream::Ok) {
                return fail(error, QStringLiteral("采样或历史控件层级编码失败。"));
            }
            objectBlock.append(record);
            continue;
        }
        if (project.objects.at(i).type == QStringLiteral("trend") ||
            project.objects.at(i).type == QStringLiteral("xycurve")) { //20261201-1 add
            const HmiObject &item = project.objects.at(i);
            qsizetype end;
            QByteArray record;
            QDataStream stream(&record, QIODevice::WriteOnly);

            originalIndex = newProject ? -1 : originalIndices.value(item.id, -1);
            if (originalIndex < 0 || item.id.isEmpty() || !item.group.isEmpty() || ids.contains(item.id)) {
                return fail(error, QStringLiteral("趋势图和 X-Y 曲线 SM 导出需要保留原厂记录和唯一编号。"));
            }
            ids.insert(item.id);
            prefix = document.objectPrefixes.at(originalIndex);
            end = document.values.value(prefix + QStringLiteral("z")).start;
            if (!(item.type == QStringLiteral("trend")
                    ? writeNativeTrend(original.objects.at(originalIndex), item, document, prefix, end, &objectBytes, error)
                    : writeNativeXyCurve(original.objects.at(originalIndex), item, document, prefix, end, &objectBytes, error))) {
                return false;
            }
            // Keep the original Qt movement flag and layer around the curve body.
            stream.setVersion(QDataStream::Qt_4_8);
            stream << u8(document.value(prefix + QStringLiteral("movable")).toInt());
            stream.writeRawData(objectBytes.constData(), objectBytes.size());
            stream << double(item.layer);
            if (stream.status() != QDataStream::Ok) {
                return fail(error, QStringLiteral("曲线控件层级编码失败。"));
            }
            objectBlock.append(record);
            continue;
        }
        if (project.objects.at(i).type == QStringLiteral("message") || project.objects.at(i).type == QStringLiteral("scale") ||
            project.objects.at(i).type == QStringLiteral("chart")) { //20261128-32 change
            const HmiObject &item = project.objects.at(i);
            originalIndex = newProject ? -1 : originalIndices.value(item.id, -1);
            if (item.id.isEmpty() || ids.contains(item.id) ||
                (originalIndex >= 0 && original.objects.at(originalIndex).type != item.type)) {
                return fail(error, QStringLiteral("显示控件的编号重复、为空或与原厂类型不符。"));
            }
            ids.insert(item.id);
            prefix = originalIndex < 0 ? QString() : document.objectPrefixes.at(originalIndex);
            if (item.type == QStringLiteral("chart")) { //20261128-32 add
                if (!writeNativeChart(item, originalIndex < 0 ? nullptr : &original.objects.at(originalIndex),
                                      document, prefix, &objectBytes, error)) { return false; }
            } else if (item.type == QStringLiteral("scale")) {
                if (originalIndex < 0) { //20261128-35 add
                    if (!writeNewNativeScale(item, &objectBytes, error)) { return false; }
                } else if (!writeNativeScale(item, original.objects.at(originalIndex), document, prefix, &objectBytes, error)) { return false; }
            } else if (!writeNativeMessage(item, originalIndex < 0 ? nullptr : &original.objects.at(originalIndex),
                                    document, prefix, original.languages, project.languages, &objectBytes, error)) { return false; }
            QByteArray record;
            QDataStream stream(&record, QIODevice::WriteOnly);
            stream.setVersion(QDataStream::Qt_4_8);
            stream << (originalIndex < 0 || document.value(prefix + QStringLiteral("movable")).toBool());
            stream.writeRawData(objectBytes.constData(), objectBytes.size());
            stream << item.layer;
            if (stream.status() != QDataStream::Ok) { return fail(error, QStringLiteral("消息对象层级编码失败。")); }
            objectBlock.append(record);
            continue;
        }
        if (project.objects.at(i).type == QStringLiteral("image") || project.objects.at(i).type == QStringLiteral("qrcode") ||
            project.objects.at(i).type == QStringLiteral("gif")) { //20261128-21 change
            const HmiObject &display = project.objects.at(i);
            if (!display.group.isEmpty() || display.id.isEmpty() || ids.contains(display.id)) { return fail(error, QStringLiteral("图片或二维码的分组尚未映射，或控件编号为空或重复。")); }
            ids.insert(display.id);
            originalIndex = newProject ? -1 : originalIndices.value(display.id, -1);
            if (originalIndex >= 0 && original.objects.at(originalIndex).type != display.type) {
                return fail(error, QStringLiteral("已有原厂控件不能改换成图片显示类型。"));
            }
            prefix = originalIndex < 0 ? QString() : document.objectPrefixes.at(originalIndex);
            if (!writeNativeImageDisplay(display, originalIndex < 0 ? nullptr : &original.objects.at(originalIndex),
                                         document, prefix, updates.picturePool, &objectBytes, error)) { return false; }
            QByteArray record;
            QDataStream stream(&record, QIODevice::WriteOnly);
            stream.setVersion(QDataStream::Qt_4_8);
            stream << (originalIndex < 0 || document.value(prefix + QStringLiteral("movable")).toBool());
            stream.writeRawData(objectBytes.constData(), objectBytes.size());
            stream << display.layer;
            if (stream.status() != QDataStream::Ok) { return fail(error, QStringLiteral("图片对象层级编码失败。")); }
            objectBlock.append(record);
            continue;
        }
        if (project.objects.at(i).type == QStringLiteral("number") || project.objects.at(i).type == QStringLiteral("ascii") ||
            project.objects.at(i).type == QStringLiteral("time")) { //20261127-13 add
            const HmiObject &display = project.objects.at(i);
            if (display.id.isEmpty() || ids.contains(display.id)) { return fail(error, QStringLiteral("显示器编号为空或重复。")); }
            ids.insert(display.id);
            originalIndex = newProject ? -1 : originalIndices.value(display.id, -1);
            if (originalIndex >= 0 && original.objects.at(originalIndex).type != display.type) {
                return fail(error, QStringLiteral("原厂源已有控件不能改换显示器类型。"));
            }
            prefix = originalIndex < 0 ? QString() : document.objectPrefixes.at(originalIndex);
            if (!writeNativeDataDisplay(display, originalIndex < 0 ? nullptr : &original.objects.at(originalIndex),
                                        document, prefix, &objectBytes, error)) { return false; }
            QByteArray record;
            QDataStream stream(&record, QIODevice::WriteOnly);
            stream.setVersion(QDataStream::Qt_4_8);
            stream << (originalIndex < 0 || document.value(prefix + QStringLiteral("movable")).toBool());
            stream.writeRawData(objectBytes.constData(), objectBytes.size());
            stream << display.layer;
            if (stream.status() != QDataStream::Ok) { return fail(error, QStringLiteral("显示器写入失败。")); }
            objectBlock.append(record);
            continue;
        }
        if (project.objects.at(i).type == QStringLiteral("table")) //20261127-9 add
        {
            const HmiObject &table = project.objects.at(i);
            if (table.id.isEmpty() || ids.contains(table.id)) { return fail(error, QStringLiteral("表格对象编号为空或重复。")); }
            ids.insert(table.id);
            originalIndex = newProject ? -1 : originalIndices.value(table.id, -1);
            if (originalIndex >= 0 && original.objects.at(originalIndex).type != table.type)
            { return fail(error, QStringLiteral("原厂源已有控件不能改换为表格。")); }
            prefix = originalIndex < 0 ? QString() : document.objectPrefixes.at(originalIndex);
            if (!writeNativeTable(table, originalIndex < 0 ? nullptr : &original.objects.at(originalIndex),
                                  document, prefix, &objectBytes, error)) { return false; }
            QByteArray record;
            QDataStream stream(&record, QIODevice::WriteOnly);
            stream.setVersion(QDataStream::Qt_4_8);
            stream << (originalIndex < 0 || document.value(prefix + QStringLiteral("movable")).toBool());
            stream.writeRawData(objectBytes.constData(), objectBytes.size());
            stream << table.layer;
            if (stream.status() != QDataStream::Ok) { return fail(error, QStringLiteral("写入表格对象失败。")); }
            objectBlock.append(record);
            continue;
        }
        if (nativeStrokeTypes().contains(project.objects.at(i).type) || nativeClosedGraphicTypes().contains(project.objects.at(i).type)) //20261127-6 change
        {
            const HmiObject &shape = project.objects.at(i);
            if (!shape.group.isEmpty() || shape.id.isEmpty() || ids.contains(shape.id)) { return fail(error, QStringLiteral("图形对象标识为空或重复。")); }
            ids.insert(shape.id);
            originalIndex = newProject ? -1 : originalIndices.value(shape.id, -1);
            if (originalIndex >= 0 && original.objects.at(originalIndex).type != shape.type)
            { return fail(error, QStringLiteral("原生源已有控件不能更换图形类型。")); }
            prefix = originalIndex >= 0 ? document.objectPrefixes.at(originalIndex) : QString();
            const HmiObject *retained = originalIndex >= 0 ? &original.objects.at(originalIndex) : nullptr;
            if (nativeStrokeTypes().contains(shape.type))
            {
                if (!writeSourceLineCurve(shape, retained, document, prefix, &objectBytes, error)) { return false; }
            }
            else if (!writeSourceBoxGraphic(shape, retained, document, prefix, &objectBytes, error)) { return false; }
            QByteArray record;
            QDataStream stream(&record, QIODevice::WriteOnly);
            stream.setVersion(QDataStream::Qt_4_8);
            stream << (originalIndex < 0 || document.value(prefix + QStringLiteral("movable")).toBool());
            stream.writeRawData(objectBytes.constData(), objectBytes.size());
            stream << shape.layer;
            if (stream.status() != QDataStream::Ok) { return fail(error, QStringLiteral("写入图形对象失败。")); }
            objectBlock.append(record);
            continue;
        }
        if (project.objects.at(i).hasBitButtonProperties && project.objects.at(i).bitButton.macroEnabled &&
            !project.macros.contains(project.objects.at(i).bitButton.macroName) &&
            (!project.objects.at(i).bitButton.macroName.isEmpty() || project.nativeSourceSnapshot.isEmpty())) { //20261127-7 change
            return fail(error, QStringLiteral("控件绑定的宏不在当前工程注册表中：%1。").arg(project.objects.at(i).bitButton.macroName));
        }
        if (project.objects.at(i).type == QStringLiteral("multistate")) { //20261129-9 add
            const HmiObject &multi = project.objects.at(i);
            originalIndex = newProject ? -1 : originalIndices.value(multi.id, -1);
            if (multi.id.isEmpty() || ids.contains(multi.id)) {
                return fail(error, QStringLiteral("原厂多态按钮需要唯一控件编号。"));
            }
            ids.insert(multi.id);
            sourceObject = multi;
            if (originalIndex >= 0) {
                objectDocument = &document;
                prefix = document.objectPrefixes.at(originalIndex);
                originalObject = original.objects.at(originalIndex);
            } else {
                if (multiStateSeed.bytes.isEmpty() &&
                    !loadNativeMultiStateButtonSeed(&multiStateSeed, &multiStateSeedObject, error)) { return false; }
                objectDocument = &multiStateSeed;
                prefix = multiStateSeed.objectPrefixes.first();
                originalObject = multiStateSeedObject;
                originalObject.id = multi.id;
                sourceObject.text = bitButtonContent(multi.multiStateButton.common.states[0], project.languages.first());
            }
            objectUpdates = std::make_unique<SourceUpdates>(*objectDocument);
            objectUpdates->picturePool = updates.picturePool;
            if (!writeNativeMultiStateButton(originalObject, sourceObject, prefix, project.languages,
                                             *objectUpdates, &objectBytes, error)) { return false; }
            QByteArray record;
            QDataStream stream(&record, QIODevice::WriteOnly);
            stream.setVersion(QDataStream::Qt_4_8);
            stream << (originalIndex < 0 || document.value(prefix + QStringLiteral("movable")).toBool());
            stream.writeRawData(objectBytes.constData(), objectBytes.size());
            stream << multi.layer;
            if (stream.status() != QDataStream::Ok) {
                return fail(error, QStringLiteral("写入原厂多态按钮对象失败。"));
            }
            objectBlock.append(record);
            continue;
        }
        if (project.objects.at(i).type == QStringLiteral("screen")) { //20261129-12 add
            const HmiObject &screen = project.objects.at(i);
            QByteArray record;
            QDataStream stream(&record, QIODevice::WriteOnly);

            originalIndex = newProject ? -1 : originalIndices.value(screen.id, -1);
            if (screen.id.isEmpty() || ids.contains(screen.id) || originalIndex < 0) {
                return fail(error, QStringLiteral("当前 SM 只支持编辑已有原厂画面按钮。"));
            }
            ids.insert(screen.id);
            prefix = document.objectPrefixes.at(originalIndex);
            SourceUpdates screenUpdates(document);
            if (!writeNativeScreenButton(original.objects.at(originalIndex), screen, prefix, project,
                                         screenUpdates, &objectBytes, error)) { return false; }
            stream.setVersion(QDataStream::Qt_4_8);
            // Retain the raw movable byte and write the root layer after the dedicated body.
            stream << u8(document.value(prefix + QStringLiteral("movable")).toInt());
            stream.writeRawData(objectBytes.constData(), objectBytes.size());
            stream << screen.layer;
            if (stream.status() != QDataStream::Ok) {
                return fail(error, QStringLiteral("写入原厂画面按钮对象失败。"));
            }
            objectBlock.append(record);
            continue;
        }
        isText = project.objects.at(i).type == QStringLiteral("text"); //20261127-7 change
        isWord = project.objects.at(i).hasWordButtonProperties; //20261109-6 add
        isLamp = project.objects.at(i).hasLampProperties; //20261109-8 add
        isFunction = project.objects.at(i).hasFunctionButtonProperties; //20261110-0 add
        if ((!isText && (project.objects.at(i).type != QStringLiteral("switch") || !project.objects.at(i).hasBitButtonProperties)) ||
            project.objects.at(i).id.isEmpty() || !project.objects.at(i).group.isEmpty() || ids.contains(project.objects.at(i).id)) {
            return fail(error, QStringLiteral("原生源生成仅支持独立、唯一编号且带完整属性的已验证位按钮、字按钮、指示灯、功能按钮和静态文本控件。")); //20261110-0 change
        }
        ids.insert(project.objects.at(i).id);
        if (!(isText ? project.objects.at(i).staticText.validate(error) : project.objects.at(i).bitButton.validate(error, isFunction))) { //20261110-0 change
            return false;
        }
        if (isWord && (isText || !project.objects.at(i).wordButton.validate(error))) { //20261109-6 add
            return false;
        }
        if (isLamp && (isText || isWord || !project.objects.at(i).lamp.validate(error))) { //20261109-8 add
            return false;
        }
        if (isFunction && (isText || isWord || isLamp || !project.objects.at(i).functionButton.validate(error))) { //20261110-0 add
            return false;
        }
        if (isLamp && project.objects.at(i).lamp.monitorMode == 0) { //20261109-8 add: The original Lamp dialog saves both unchecked groups as multi-state, and its reader rewrites mode zero.
            return fail(error, QStringLiteral("原厂指示灯尚未证实可持久保存无监视模式；请使用双态或多态监视，源文件未写入。"));
        }
        originalIndex = newProject ? -1 : originalIndices.value(project.objects.at(i).id, -1);
        if (originalIndex >= 0) {
            objectDocument = &document;
            originalObject = original.objects.at(originalIndex);
            prefix = document.objectPrefixes.at(originalIndex);
            if (originalObject.type != project.objects.at(i).type || originalObject.hasWordButtonProperties != isWord ||
                originalObject.hasLampProperties != isLamp || originalObject.hasFunctionButtonProperties != isFunction) { //20261110-0 change
                return fail(error, QStringLiteral("原生源已有控件不能直接改换控件种类：%1。").arg(project.objects.at(i).name));
            }
        } else if (isText) {
            if (textSeed.bytes.isEmpty()) {
                if (!textSeedFile.open(QIODevice::ReadOnly)) {
                    return fail(error, QStringLiteral("新增原生静态文本需要已核实seed资源 :/samples/native_text.sm。"));
                }
                textSeed.bytes = textSeedFile.readAll();
                textSeedFile.close();
                if (!textSeed.parse() || !sourceProject(textSeed, &textSeedProject, error) || textSeedProject.objects.size() != 1 ||
                    textSeedProject.objects.first().type != QStringLiteral("text")) {
                    return fail(error, QStringLiteral("嵌入的原生静态文本seed结构无效：%1").arg(textSeed.error));
                }
            }
            objectDocument = &textSeed;
            originalObject = textSeedProject.objects.first();
            originalObject.id = project.objects.at(i).id;
            prefix = textSeed.objectPrefixes.first();
        } else if (isFunction) { //20261110-0 add: System functions require the true subtype-three seed, including its opaque dormant union.
            if (functionSeed.bytes.isEmpty()) {
                if (!functionSeedFile.open(QIODevice::ReadOnly)) {
                    return fail(error, QStringLiteral("新增原生功能按钮需要已核实seed资源 :/native/function-button-default.sm。"));
                }
                functionSeed.bytes = functionSeedFile.readAll();
                functionSeedFile.close();
                if (!functionSeed.parse() || !sourceProject(functionSeed, &functionSeedProject, error) || functionSeedProject.objects.size() != 1 ||
                    !functionSeedProject.objects.first().hasFunctionButtonProperties) {
                    return fail(error, QStringLiteral("嵌入的原生功能按钮seed结构无效：%1").arg(functionSeed.error));
                }
            }
            objectDocument = &functionSeed;
            originalObject = functionSeedProject.objects.first();
            originalObject.id = project.objects.at(i).id;
            prefix = functionSeed.objectPrefixes.first();
        } else if (isLamp) { //20261109-8 add: Lamps require their own original subtype-four source record.
            if (lampSeed.bytes.isEmpty()) {
                if (!lampSeedFile.open(QIODevice::ReadOnly)) {
                    return fail(error, QStringLiteral("新增原生指示灯需要已核实seed资源 :/native/lamp-default.sm。"));
                }
                lampSeed.bytes = lampSeedFile.readAll();
                lampSeedFile.close();
                if (!lampSeed.parse() || !sourceProject(lampSeed, &lampSeedProject, error) || lampSeedProject.objects.size() != 1 ||
                    !lampSeedProject.objects.first().hasLampProperties) {
                    return fail(error, QStringLiteral("嵌入的原生指示灯seed结构无效：%1").arg(lampSeed.error));
                }
            }
            objectDocument = &lampSeed;
            originalObject = lampSeedProject.objects.first();
            originalObject.id = project.objects.at(i).id;
            prefix = lampSeed.objectPrefixes.first();
        } else if (isWord) {
            if (wordSeed.bytes.isEmpty()) {
                if (!wordSeedFile.open(QIODevice::ReadOnly)) {
                    return fail(error, QStringLiteral("新增原生字按钮需要已核实seed资源 :/native/word-button-default.sm。"));
                }
                wordSeed.bytes = wordSeedFile.readAll();
                wordSeedFile.close();
                if (!wordSeed.parse() || !sourceProject(wordSeed, &wordSeedProject, error) || wordSeedProject.objects.size() != 1 ||
                    !wordSeedProject.objects.first().hasWordButtonProperties) {
                    return fail(error, QStringLiteral("嵌入的原生字按钮seed结构无效：%1").arg(wordSeed.error));
                }
            }
            objectDocument = &wordSeed;
            originalObject = wordSeedProject.objects.first();
            originalObject.id = project.objects.at(i).id;
            prefix = wordSeed.objectPrefixes.first();
        } else {
            if (seed.bytes.isEmpty()) {
                if (!seedFile.open(QIODevice::ReadOnly)) {
                    return fail(error, QStringLiteral("新增原生位按钮需要已核实seed资源 :/native/bit-button-default.sm。"));
                }
                seed.bytes = seedFile.readAll();
                seedFile.close();
                if (!seed.parse() || !sourceProject(seed, &seedProject, error) || seedProject.objects.size() != 1) {
                    return fail(error, QStringLiteral("嵌入的原生位按钮seed结构无效：%1").arg(seed.error));
                }
            }
            objectDocument = &seed;
            originalObject = seedProject.objects.first();
            originalObject.id = project.objects.at(i).id; // Source object IDs are editor metadata and are regenerated on import.
            prefix = seed.objectPrefixes.first();
        }
        if (!isText) {
            desiredStates = isFunction ? (project.objects.at(i).functionButton.pressedEffect ? 2 : 1) : isLamp ? project.objects.at(i).lamp.stateCount() : //20261110-0 change
                            (isWord ? project.objects.at(i).wordButton.pressedEffect : project.objects.at(i).bitButton.indicator) ? 2 : 1; //20261109-8 change
            if (objectDocument->value(prefix + QStringLiteral("switch.290.count")).toInt() != desiredStates) {
                if (!resizeButtonSourceStates(*objectDocument, prefix, desiredStates, &resizedBytes, error,
                                                 isLamp ? project.objects.at(i).lamp.monitorMode : -1)) { //20261109-8 change
                    return false;
                }
                objectIndex = originalIndex >= 0 ? originalIndex : 0;
                resizedDocument = std::make_unique<SourceDocument>(resizedBytes);
                if (!resizedDocument->parse() || !sourceProject(*resizedDocument, &resizedProject, error)) {
                    return fail(error, QStringLiteral("重建按钮状态后原生源无法完整解析：%1").arg(resizedDocument->error));
                }
                objectDocument = resizedDocument.get();
                originalObject = resizedProject.objects.at(objectIndex);
                originalObject.id = project.objects.at(i).id;
                prefix = objectDocument->objectPrefixes.at(objectIndex);
            }
        }
        objectUpdates = std::make_unique<SourceUpdates>(*objectDocument);
        sourceObject = project.objects.at(i);
        if (isText && !sourceObject.hasStaticTextProperties) //20261127-7 add
        {
            // Schema 1 stores one language-independent text string at the object root.
            // A draft operation address has no native static-text field and must remain in KSP.
            if (!sourceObject.address.isEmpty())
            { return fail(error, QStringLiteral("静态文本 %1 的草稿地址 %2 无法存入原厂 SM，请另存为 KSP。").arg(sourceObject.name, sourceObject.address)); }
            sourceObject.hasStaticTextProperties = true;
            sourceObject.staticText.fontSize = 16;
            for (const QString &lang : project.languages)
            { sourceObject.staticText.languageTexts.insert(lang, sourceObject.text); }
        }
        if (originalIndex < 0 && !isText) //20261127-5 add
        {
            // A new native preview is built from the state table. Legacy KSPs can still carry an old sidebar label in the generic text cache.
            sourceObject.text = bitButtonContent(sourceObject.bitButton.states[0], project.languages.first());
        }
        if (!(isText ? patchStaticText(originalObject, sourceObject, prefix, project.languages, objectUpdates.get()) :
              isFunction ? patchFunctionButton(originalObject, sourceObject, prefix, project.languages, objectUpdates.get()) :
              isLamp ? patchLamp(originalObject, sourceObject, prefix, project.languages, objectUpdates.get()) :
              isWord ? patchWordButton(originalObject, sourceObject, prefix, project.languages, objectUpdates.get()) :
                       patchButton(originalObject, sourceObject, prefix, project.languages, objectUpdates.get()))) { //20261127-5 change
            if (!objectUpdates->error.isEmpty()) { return fail(error, objectUpdates->error); } //20261127-5 add
            return fail(error, QStringLiteral("控件 %1 含尚未验证可无损保存的原生属性编辑；已取消保存。")
                                   .arg(project.objects.at(i).name));
        }
        if (!isText && !isLamp && !isFunction &&
            !patchControlPreview(originalObject, sourceObject, prefix, objectUpdates.get())) { //20261127-5 add: A no-image state uses a filled rectangle in the native graphical child.
            return fail(error, QStringLiteral("控件 %1 的原厂显示状态缓存无法写回。").arg(sourceObject.name));
        }
        objectStart = objectDocument->values.value(prefix + QStringLiteral("movable")).start;
        objectEnd = objectDocument->values.value(prefix + QStringLiteral("z")).end;
        objectBytes = objectUpdates->render(objectStart, objectEnd);
        if (!objectUpdates->error.isEmpty()) {
            return fail(error, objectUpdates->error);
        }
        objectBlock.append(objectBytes);
    }
    listStart = document.values.value(QStringLiteral("page.objects.count")).end;
    listEnd = document.values.value(document.values.contains(QStringLiteral("startup.head.0")) ?
                                    QStringLiteral("startup.head.0") : QStringLiteral("history.1e4.count")).start; //20261128-5 change
    updates.set(QStringLiteral("page.objects.count"), project.objects.size());
    updates.replacements.insert(listStart, qMakePair(listEnd, objectBlock));
    if (!updates.error.isEmpty()) {
        return fail(error, updates.error);
    }
    result = updates.render();
    if (!updates.error.isEmpty()) {
        return fail(error, updates.error);
    }
    verifiedDocument.bytes = result; //20261110-5 change: Structured output must also remain representable by the supported semantic importer.
    if (!verifiedDocument.parse()) {
        return fail(error, verifiedDocument.error);
    }
    if (!sourceProject(verifiedDocument, &verifiedProject, error)) {
        return false;
    }
    if (deviceTargetIdentityByte(verifiedProject.targetModel) != deviceTargetIdentityByte(project.targetModel)) //20261127-5 add
    {
        return fail(error, QStringLiteral("原厂源输出型号与当前工程不符，已取消保存。"));
    }
    if (verifiedProject.activePageNumber.value_or(0) != project.activePageNumber.value_or(0)) //20261125-4 add
    {
        return fail(error, QStringLiteral("原厂画面编号写回后与当前工程不一致，已取消保存。"));
    }
    if (!project.startupLanguage.isEmpty() && verifiedProject.activeLanguage != project.startupLanguage) {
        return fail(error, QStringLiteral("原生源启动语言写回后与当前工程请求不一致，已取消保存。"));
    }
    if (verifiedProject.objects.size() != project.objects.size()) {
        return fail(error, QStringLiteral("原生源输出控件数与活动工程不一致，已取消保存。"));
    }
    if (!sourceAlarmModelMatches(project, verifiedProject)) { //20261129-21 add
        return fail(error, QStringLiteral("报警登录写回后与当前工程不一致，已取消保存。"));
    }
    if (!sameSourceMacroSchedule(project, verifiedProject, false) ||
        !sameSourceMacroSchedule(project, verifiedProject, true)) { //20261123-23 add
        return fail(error, QStringLiteral("原厂宏调度写回后与当前工程不一致，已取消保存。"));
    }
    *data = result;
    clearError(error);
    return true;
}

#include "native_load_metadata.cpp.inc" //20261128-0 add
#include "native_source_edits.cpp.inc" //20261127-11 add

#include "native_scale_raster.cpp.inc"
#include "native_meter_chart_raster.cpp.inc" //20261129-11 add //20261128-34 add
#include "native_data_group_raster.cpp.inc" //20261129-31 add
#include "native_recipe_collector.cpp.inc" //20261130-7 add
#include "native_lamp_source_monitor.cpp.inc" //20261128-16 add
