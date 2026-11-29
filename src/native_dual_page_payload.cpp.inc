#include <QByteArray>
#include <QByteArrayView>
#include <QString>
#include <QVector>
#include <QtEndian>
#include <utility>

/******************************************************************************
 * Function Name   : nativeDualPageFailure
 * Description     : Report the segment invariant that prevented preparation.
 * Input Parameters: error, diagnostic
 * Return Value    : False.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool nativeDualPageFailure(QString *error, const QString &diagnostic) //20261129-18 add
{
    if (error != nullptr) {
        *error = diagnostic;
    }
    return false;
}

namespace NativeDualPage
{
constexpr int System = 0;
constexpr int Sheet = 1;
constexpr int Alarm = 2;
constexpr int Collect = 3;
constexpr int Address = 4;
constexpr int Lengths = 5;
constexpr int Curve = 6;
constexpr int Archive = 7;
constexpr int Backgrounds = 8;
constexpr int Driver = 9;
constexpr int Controls = 10;
constexpr int Sprites = 11;
constexpr int StaticMembers = 10;
constexpr int DynamicMembers = 12;
constexpr int Startup = 2;
constexpr int PageCount = 0x14;
constexpr int SheetStride = 72;
constexpr int ControlStride = 640;
constexpr int DirectoryStride = 800;
constexpr int DirectorySize = 2400;
constexpr int FrameStride = 12;
constexpr qsizetype TransferLimit = 0x7fffffff;
constexpr int SharedMembers[] = {Alarm, Collect, Address, Curve, Driver};

struct Index
{
    u32 background;
    u32 sprites;
    u32 frames;
};
}

/******************************************************************************
 * Function Name   : nativeDualReadIndex
 * Description     : Read a page column from the three fixed image directory arrays.
 * Input Parameters: lengths (validated full directory header), page index
 * Return Value    : Compressed background bytes, padded sprite bytes, and sprite frame count.
 * Date            : 2026.11.29
 ******************************************************************************/
static NativeDualPage::Index nativeDualReadIndex(QByteArrayView lengths, int index) //20261129-18 add
{
    const char *column;

    column = lengths.data() + index * sizeof(u32);
    return {
        qFromLittleEndian<u32>(column),
        qFromLittleEndian<u32>(column + NativeDualPage::DirectoryStride),
        qFromLittleEndian<u32>(column + 2 * NativeDualPage::DirectoryStride),
    };
}

/******************************************************************************
 * Function Name   : nativeDualMemberLayout
 * Description     : Check the framing and supported shared-member layout before reading any indexed part.
 * Input Parameters: members, expected page count, error
 * Return Value    : True for an ordinary static or dynamic member layout.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool nativeDualMemberLayout(const QVector<QByteArray> &members, int pages, QString *error) //20261129-18 add
{
    using namespace NativeDualPage;
    QByteArrayView system;

    if (members.size() != StaticMembers && members.size() != DynamicMembers) {
        return nativeDualPageFailure(error, QStringLiteral("双画面仅支持普通静态或动态设备段。"));
    }
    for (const QByteArray &member : members) {
        if (member.isEmpty() || member.size() > TransferLimit) {
            return nativeDualPageFailure(error, QStringLiteral("双画面设备段为空或超过传输长度。"));
        }
    }
    system = members.at(System);
    if (system.size() != 4998 || u8(system.at(PageCount)) != pages ||
        u8(system.at(Startup)) >= pages ||
        members.at(Sheet).size() != pages * SheetStride ||
        members.at(Lengths).size() < DirectorySize ||
        (members.at(Lengths).size() - DirectorySize) % FrameStride != 0) {
        return nativeDualPageFailure(error, QStringLiteral("双画面系统表、画面记录或图像目录长度不一致。"));
    }
    // Schedule counters distinguish a static macro package from an ordinary dynamic layout.
    if (system.at(0x528) != 0 || system.at(0x82c) != 0) {
        return nativeDualPageFailure(error, QStringLiteral("双画面设备段暂不支持项目宏调度。"));
    }
    return true;
}

/******************************************************************************
 * Function Name   : nativeDualCheckPage
 * Description     : Check one ordinary page's relative control offsets and bounded frame directory.
 * Input Parameters: sheet, page's control records, page's frame rows, page index lengths, error
 * Return Value    : True when the records occupy exactly this page's raw and padded spans.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool nativeDualCheckPage(QByteArrayView sheet, QByteArrayView controls, QByteArrayView frameRows,
                                const NativeDualPage::Index &lengths, QString *error) //20261129-18 add
{
    using namespace NativeDualPage;
    const char *record;
    const char *row;
    quint64 rawBytes = 0;
    quint64 frameCount = 0;
    quint64 paddedBytes = 0;
    u32 raw;
    u32 size;
    u32 width;
    u32 height;
    quint64 frameBytes;
    u32 padded;
    u32 actual;
    qsizetype position;

    if (sheet.at(0) != 0 || controls.size() != u8(sheet.at(2)) * ControlStride ||
        quint64(frameRows.size()) != quint64(lengths.frames) * FrameStride || lengths.background == 0) {
        return nativeDualPageFailure(error, QStringLiteral("双画面包含非普通画面或页内控制和图像长度不一致。"));
    }
    for (position = 0; position < controls.size(); position += ControlStride) {
        record = controls.data() + position;
        width = qFromLittleEndian<u16>(record + 8);
        height = qFromLittleEndian<u16>(record + 10);
        frameBytes = quint64(width) * height * 2U;
        raw = qFromLittleEndian<u32>(record + 0x0c);
        size = qFromLittleEndian<u32>(record + 0x10);
        if (raw != rawBytes || frameBytes == 0 || frameBytes > 768000 ||
            size == 0 || size % frameBytes != 0) {
            return nativeDualPageFailure(error, QStringLiteral("双画面控件的原始像素偏移或帧尺寸不合法。"));
        }
        rawBytes += size;
        frameCount += size / frameBytes;
    }
    if (rawBytes != qFromLittleEndian<u32>(sheet.data() + 68) || frameCount != lengths.frames) {
        return nativeDualPageFailure(error, QStringLiteral("双画面控件的页内像素总量或帧计数不一致。"));
    }
    for (position = 0; position < frameRows.size(); position += FrameStride) {
        row = frameRows.data() + position;
        padded = qFromLittleEndian<u32>(row + 4);
        actual = qFromLittleEndian<u32>(row + 8);
        // The padding rounds the original compressed byte count up to 32 without signed overflow.
        if (qFromLittleEndian<u32>(row) != 0 || actual == 0 ||
            padded != ((quint64(actual) + 31U) & ~quint64(31U))) {
            return nativeDualPageFailure(error, QStringLiteral("双画面控件图块的长度或32字节补齐不合法。"));
        }
        paddedBytes += padded;
    }
    if (paddedBytes != lengths.sprites) {
        return nativeDualPageFailure(error, QStringLiteral("双画面控件图块没有占满当前画面压缩段。"));
    }
    return true;
}

/******************************************************************************
 * Function Name   : nativeDualCheckColumns
 * Description     : Reject hidden data in directory columns beyond the verified page count.
 * Input Parameters: lengths (validated full directory header), page count, error
 * Return Value    : True when unused columns in each directory are zero.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool nativeDualCheckColumns(QByteArrayView lengths, int pages, QString *error) //20261129-18 add
{
    NativeDualPage::Index entry;
    int page;

    for (page = pages; page < 200; ++page) {
        entry = nativeDualReadIndex(lengths, page);
        if (entry.background != 0 || entry.sprites != 0 || entry.frames != 0) {
            return nativeDualPageFailure(error, QStringLiteral("双画面图像目录包含未声明的画面。"));
        }
    }
    return true;
}

/******************************************************************************
 * Function Name   : nativeDualSinglePage
 * Description     : Confirm that a projected page carries one self-contained image and control layout.
 * Input Parameters: page members, destination for image lengths, error
 * Return Value    : True when the page can be concatenated without altering its records.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool nativeDualSinglePage(const QVector<QByteArray> &members, NativeDualPage::Index *entry,
                                 QString *error) //20261129-18 add
{
    using namespace NativeDualPage;
    QByteArrayView lengths;
    QByteArrayView controls;
    qsizetype spriteBytes = 0;

    if (!nativeDualMemberLayout(members, 1, error)) {
        return false;
    }
    lengths = members.at(Lengths);
    *entry = nativeDualReadIndex(lengths, 0);
    if (members.size() == DynamicMembers) {
        controls = members.at(Controls);
        spriteBytes = members.at(Sprites).size();
    }
    if (members.at(Backgrounds).size() != entry->background || spriteBytes != entry->sprites) {
        return nativeDualPageFailure(error, QStringLiteral("子页图像数据长度和图像目录不一致。"));
    }
    return nativeDualCheckColumns(lengths, 1, error) &&
           nativeDualCheckPage(members.at(Sheet), controls, lengths.sliced(DirectorySize), *entry, error);
}

/******************************************************************************
 * Function Name   : mergeNativeDualPagePayload
 * Description     : Concatenate two verified projected pages and write whole-project topology.
 * Input Parameters: first and second page members, their user numbers, startup index, compressed whole-project archive, payloads, error
 * Return Value    : True after atomic publication of a complete ordinary two-page member array.
 * Date            : 2026.11.29
 ******************************************************************************/
[[maybe_unused]] static bool mergeNativeDualPagePayload(const QVector<QByteArray> &first,
                                                        const QVector<QByteArray> &second,
                                                        int firstNumber, int secondNumber, int startupIndex,
                                                        const QByteArray &archive,
                                                        QVector<QByteArray> *payloads, QString *error) //20261129-18 add
{
    using namespace NativeDualPage;
    QVector<QByteArray> merged;
    Index entries[2];
    QByteArrayView head;
    QByteArrayView nextHead;
    qsizetype firstControlSize = 0;
    qsizetype secondControlSize = 0;
    int page;

    if (payloads == nullptr || firstNumber < 0 || firstNumber > 255 || secondNumber < 0 ||
        secondNumber > 255 || firstNumber == secondNumber || startupIndex < 0 || startupIndex >= 2) {
        return nativeDualPageFailure(error, QStringLiteral("双画面必须使用不同的 0–255 画面编号和有效启动索引。"));
    }
    if (archive.size() <= 4 || archive.size() > TransferLimit ||
        qFromBigEndian<u32>(archive.constData()) == 0 ||
        qFromBigEndian<u32>(archive.constData()) > 256U * 1024U * 1024U) {
        return nativeDualPageFailure(error, QStringLiteral("双画面缺少有效长度的整工程归档。"));
    }
    if (!nativeDualSinglePage(first, &entries[0], error) || !nativeDualSinglePage(second, &entries[1], error)) {
        return false;
    }
    head = first.at(System);
    nextHead = second.at(System);
    if (head != nextHead) {
        return nativeDualPageFailure(error, QStringLiteral("双画面子页的全局系统配置不一致。"));
    }
    for (int member : SharedMembers) {
        if (first.at(member) != second.at(member)) {
            return nativeDualPageFailure(error, QStringLiteral("双画面子页的报警、采集、地址、曲线或驱动段不一致。"));
        }
    }
    if (first.size() == DynamicMembers) {
        firstControlSize = first.at(Controls).size();
    }
    if (second.size() == DynamicMembers) {
        secondControlSize = second.at(Controls).size();
    }
    if (quint64(firstControlSize) + secondControlSize > TransferLimit ||
        quint64(entries[0].background) + entries[1].background > TransferLimit ||
        quint64(entries[0].sprites) + entries[1].sprites > TransferLimit ||
        DirectorySize + (quint64(entries[0].frames) + entries[1].frames) * FrameStride > TransferLimit) {
        return nativeDualPageFailure(error, QStringLiteral("双画面合并段超过传输长度。"));
    }
    merged = first;
    merged[System][Startup] = char(startupIndex);
    merged[System][PageCount] = char(2);
    merged[Sheet].append(second.at(Sheet));
    merged[Sheet][4] = char(firstNumber);
    merged[Sheet][SheetStride + 4] = char(secondNumber);
    merged[Lengths].append(QByteArrayView(second.at(Lengths)).sliced(DirectorySize));
    for (page = 0; page < 2; ++page) {
        qToLittleEndian<u32>(entries[page].background, merged[Lengths].data() + page * sizeof(u32));
        qToLittleEndian<u32>(entries[page].sprites, merged[Lengths].data() + DirectoryStride + page * sizeof(u32));
        qToLittleEndian<u32>(entries[page].frames, merged[Lengths].data() + 2 * DirectoryStride + page * sizeof(u32));
    }
    merged[Archive] = archive;
    merged[Backgrounds].append(second.at(Backgrounds));
    // A static page contributes no control records or sprite bytes; page-local raw offsets are unchanged.
    if (second.size() == DynamicMembers) {
        merged.resize(DynamicMembers);
        merged[Controls].append(second.at(Controls));
        merged[Sprites].append(second.at(Sprites));
    }
    *payloads = std::move(merged);
    return true;
}

/******************************************************************************
 * Function Name   : splitNativeDualPagePayload
 * Description     : Reconstruct two local validation views using the merged page counts and directory columns.
 * Input Parameters: merged members, first and second output views, error
 * Return Value    : True after both local spans and the complete merged length are verified.
 * Date            : 2026.11.29
 ******************************************************************************/
[[maybe_unused]] static bool splitNativeDualPagePayload(const QVector<QByteArray> &members,
                                                         QVector<QByteArray> *first,
                                                         QVector<QByteArray> *second,
                                                         QString *error) //20261129-18 add
{
    using namespace NativeDualPage;
    QVector<QByteArray> views[2];
    QByteArrayView sheets;
    QByteArrayView lengths;
    QByteArrayView controls;
    QByteArrayView backgrounds;
    QByteArrayView sprites;
    QByteArrayView sheet;
    Index entries[2];
    quint64 controlEnd = 0;
    quint64 backgroundEnd = 0;
    quint64 spriteEnd = 0;
    quint64 frameEnd = DirectorySize;
    qsizetype controlSize;
    qsizetype cursorControl = 0;
    qsizetype cursorBackground = 0;
    qsizetype cursorSprite = 0;
    qsizetype cursorFrame = DirectorySize;
    int page;

    if (first == nullptr || second == nullptr || first == second) {
        return nativeDualPageFailure(error, QStringLiteral("双画面需要两个独立的校验视图。"));
    }
    if (!nativeDualMemberLayout(members, 2, error)) {
        return false;
    }
    sheets = members.at(Sheet);
    lengths = members.at(Lengths);
    backgrounds = members.at(Backgrounds);
    if (members.size() == DynamicMembers) {
        controls = members.at(Controls);
        sprites = members.at(Sprites);
    }
    if (sheets.at(4) == sheets.at(SheetStride + 4)) {
        return nativeDualPageFailure(error, QStringLiteral("双画面设备包包含重复画面编号。"));
    }
    if (!nativeDualCheckColumns(lengths, 2, error)) {
        return false;
    }
    for (page = 0; page < 2; ++page) {
        entries[page] = nativeDualReadIndex(lengths, page);
        controlEnd += u8(sheets.at(page * SheetStride + 2)) * ControlStride;
        backgroundEnd += entries[page].background;
        spriteEnd += entries[page].sprites;
        frameEnd += quint64(entries[page].frames) * FrameStride;
    }
    if (controlEnd != quint64(controls.size()) || backgroundEnd != quint64(backgrounds.size()) ||
        spriteEnd != quint64(sprites.size()) || frameEnd != quint64(lengths.size())) {
        return nativeDualPageFailure(error, QStringLiteral("双画面设备段存在跨页偏移错误或残留字节。"));
    }
    for (page = 0; page < 2; ++page) {
        QVector<QByteArray> &view = views[page];
        const Index &entry = entries[page];

        sheet = sheets.sliced(page * SheetStride, SheetStride);
        controlSize = u8(sheet.at(2)) * ControlStride;
        if (!nativeDualCheckPage(sheet, controls.sliced(cursorControl, controlSize),
                                 lengths.sliced(cursorFrame, qsizetype(entry.frames) * FrameStride),
                                 entry, error)) {
            return false;
        }
        view = members;
        view.resize(controlSize == 0 ? StaticMembers : DynamicMembers);
        view[System][Startup] = char(0);
        view[System][PageCount] = char(1);
        // The local verification view starts at slot zero. The original page number stays in the whole package.
        view[Sheet] = sheet.toByteArray();
        view[Sheet][4] = char(0);
        view[Lengths] = QByteArray(DirectorySize, char(0));
        qToLittleEndian<u32>(entry.background, view[Lengths].data());
        qToLittleEndian<u32>(entry.sprites, view[Lengths].data() + DirectoryStride);
        qToLittleEndian<u32>(entry.frames, view[Lengths].data() + 2 * DirectoryStride);
        view[Lengths].append(lengths.sliced(cursorFrame, qsizetype(entry.frames) * FrameStride));
        view[Backgrounds] = backgrounds.sliced(cursorBackground, entry.background).toByteArray();
        if (controlSize != 0) {
            view[Controls] = controls.sliced(cursorControl, controlSize).toByteArray();
            view[Sprites] = sprites.sliced(cursorSprite, entry.sprites).toByteArray();
        }
        cursorControl += controlSize;
        cursorBackground += entry.background;
        cursorSprite += entry.sprites;
        cursorFrame += qsizetype(entry.frames) * FrameStride;
    }
    *first = std::move(views[0]);
    *second = std::move(views[1]);
    return true;
}
