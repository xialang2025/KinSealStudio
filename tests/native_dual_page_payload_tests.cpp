#include <QDir>
#include <QFile>
#include <QTextStream>

using u8 = unsigned char;
using u16 = unsigned short;
using u32 = unsigned int;

#include "native_dual_page_payload.cpp.inc"

namespace
{
using namespace NativeDualPage;

const QStringList kMemberFiles = {
    QStringLiteral("SysPara.dat"), QStringLiteral("SheetPara.dat"), QStringLiteral("AlarmPara.dat"),
    QStringLiteral("Collect.dat"), QStringLiteral("AddrPara.dat"), QStringLiteral("PicLenPara.dat"),
    QStringLiteral("Curve.dat"), QStringLiteral("upLoad.knr"), QStringLiteral("SheetPixel.dat"),
    QStringLiteral("Modbus_RTU_com1.bin"), QStringLiteral("ControlPara.dat"), QStringLiteral("ControlPixel.dat"),
};

/******************************************************************************
 * Function Name   : makeLocalPage
 * Description     : Construct a page with minimal independent image and record layout values.
 * Input Parameters: control count, fixture byte unique to each page
 * Return Value    : A synthetically framed ordinary single-page payload.
 * Date            : 2026.11.29
 ******************************************************************************/
QVector<QByteArray> makeLocalPage(int count, char stamp) //20261129-18 add
{
    QVector<QByteArray> page(count == 0 ? StaticMembers : DynamicMembers, QByteArray(1, 'x'));
    int spriteSize = count * 32;
    char *record;
    char *row;
    int index;

    page[System] = QByteArray(4998, char(0));
    page[System][PageCount] = char(1);
    page[System][2174] = char(1);
    page[Sheet] = QByteArray(SheetStride, char(0));
    page[Sheet][2] = char(count);
    page[Sheet][7] = stamp;
    qToLittleEndian<u32>(u32(count) * 2, page[Sheet].data() + 68);
    page[Lengths] = QByteArray(DirectorySize + count * FrameStride, char(0));
    page[Backgrounds] = QByteArray(7 + int(stamp % 3), stamp);
    qToLittleEndian<u32>(u32(page.at(Backgrounds).size()), page[Lengths].data());
    qToLittleEndian<u32>(u32(spriteSize), page[Lengths].data() + DirectoryStride);
    qToLittleEndian<u32>(u32(count), page[Lengths].data() + 2 * DirectoryStride);
    if (count > 0) {
        page[Controls] = QByteArray(ControlStride * count, char(0));
        page[Sprites] = QByteArray(spriteSize, stamp);
    }
    for (index = 0; index < count; ++index) {
        record = page[Controls].data() + index * ControlStride;
        row = page[Lengths].data() + DirectorySize + index * FrameStride;
        record[0] = char(10);
        qToLittleEndian<u16>(1, record + 8);
        qToLittleEndian<u16>(1, record + 10);
        qToLittleEndian<u32>(u32(index) * 2, record + 12);
        qToLittleEndian<u32>(2, record + 16);
        qToLittleEndian<u32>(32, row + 4);
        qToLittleEndian<u32>(4 + u32(index), row + 8);
    }
    return page;
}

/******************************************************************************
 * Function Name   : runSynthetic
 * Description     : Exercise all static and dynamic pairings and rejection without partial output.
 * Input Parameters: error
 * Return Value    : True if each accepted view and rejected payload is correct.
 * Date            : 2026.11.29
 ******************************************************************************/
bool runSynthetic(QString *error) //20261129-18 add
{
    QVector<QByteArray> first;
    QVector<QByteArray> second;
    QVector<QByteArray> merged;
    QVector<QByteArray> damaged;
    QVector<QByteArray> views[2];
    const QVector<QByteArray> sentinel{QByteArrayLiteral("unchanged")};
    const QByteArray archive = qCompress(QByteArrayLiteral("complete editable project"), 9);
    int firstCount;
    int secondCount;
    const int firstCounts[] = {0, 2};
    const int secondCounts[] = {0, 3};

    for (const int currentFirst : firstCounts) {
        for (const int currentSecond : secondCounts) {
            firstCount = currentFirst;
            secondCount = currentSecond;
            first = makeLocalPage(firstCount, 'A');
            second = makeLocalPage(secondCount, 'B');
            if (!mergeNativeDualPagePayload(first, second, 9, 255, 1, archive, &merged, error) ||
                merged.size() != (firstCount + secondCount == 0 ? StaticMembers : DynamicMembers) ||
                merged.at(System).at(Startup) != 1 || merged.at(System).at(PageCount) != 2 ||
                u8(merged.at(Sheet).at(4)) != 9 || u8(merged.at(Sheet).at(SheetStride + 4)) != 255 ||
                merged.at(Archive) != archive ||
                merged.at(Backgrounds) != first.at(Backgrounds) + second.at(Backgrounds) ||
                !splitNativeDualPagePayload(merged, &views[0], &views[1], error)) {
                return false;
            }
            first[Archive] = archive;
            second[Archive] = archive;
            if (views[0] != first || views[1] != second) {
                *error = QStringLiteral("Synthetic split changed a local page");
                return false;
            }
        }
    }
    damaged = second;
    damaged[Collect][0] = 'y';
    merged = sentinel;
    if (mergeNativeDualPagePayload(first, damaged, 0, 9, 0, archive, &merged, error) ||
        mergeNativeDualPagePayload(first, second, 9, 9, 0, archive, &merged, error) ||
        mergeNativeDualPagePayload(first, second, 0, 9, 2, archive, &merged, error) ||
        mergeNativeDualPagePayload(first, second, 0, 256, 0, archive, &merged, error) ||
        merged != sentinel ||
        !mergeNativeDualPagePayload(first, second, 0, 9, 0, archive, &merged, error)) {
        return false;
    }
    views[0] = sentinel;
    views[1] = sentinel;
    damaged = merged;
    damaged[Lengths][8] = char(1);
    if (splitNativeDualPagePayload(damaged, &views[0], &views[1], error)) {
        return false;
    }
    damaged = merged;
    damaged[Lengths].chop(1);
    if (splitNativeDualPagePayload(damaged, &views[0], &views[1], error)) {
        return false;
    }
    damaged = merged;
    damaged[Controls][firstCount * ControlStride + 12] = char(2);
    if (splitNativeDualPagePayload(damaged, &views[0], &views[1], error)) {
        return false;
    }
    damaged = merged;
    damaged[System][Startup] = char(2);
    if (splitNativeDualPagePayload(damaged, &views[0], &views[1], error)) {
        return false;
    }
    damaged = merged;
    damaged[Sprites].append('x');
    if (splitNativeDualPagePayload(damaged, &views[0], &views[1], error)) {
        return false;
    }
    damaged = merged;
    damaged[Sheet][SheetStride] = char(1);
    if (splitNativeDualPagePayload(damaged, &views[0], &views[1], error) ||
        splitNativeDualPagePayload(merged, &views[0], &views[0], error)) {
        return false;
    }
    return views[0] == sentinel && views[1] == sentinel;
}

/******************************************************************************
 * Function Name   : readMembers
 * Description     : Load independently split original members from the test work directory.
 * Input Parameters: directory, payload
 * Return Value    : True if the dynamic page fixture's twelve members are readable.
 * Date            : 2026.11.29
 ******************************************************************************/
bool readMembers(const QDir &directory, QVector<QByteArray> *payload) //20261129-18 add
{
    QFile member;

    for (const QString &name : kMemberFiles) {
        member.setFileName(directory.filePath(name));
        if (!member.open(QIODevice::ReadOnly)) {
            return false;
        }
        payload->append(member.readAll());
        member.close();
    }
    return true;
}

/******************************************************************************
 * Function Name   : runOriginal
 * Description     : Rejoin independently projected vendor pages and verify every reconstructed member.
 * Input Parameters: folder, startup page index, error
 * Return Value    : True if merge and revalidation agree on all input member boundaries.
 * Date            : 2026.11.29
 ******************************************************************************/
bool runOriginal(const QDir &folder, int startup, QString *error) //20261129-18 add
{
    QVector<QByteArray> first;
    QVector<QByteArray> second;
    QVector<QByteArray> merged;
    QVector<QByteArray> views[2];
    QFile archive(folder.filePath(QStringLiteral("whole.knr")));
    QFile output;
    QByteArray snapshot;
    int index;

    if (!readMembers(QDir(folder.filePath(QStringLiteral("first"))), &first) ||
        !readMembers(QDir(folder.filePath(QStringLiteral("second"))), &second) ||
        !archive.open(QIODevice::ReadOnly)) {
        *error = QStringLiteral("Original fixture members could not be read");
        return false;
    }
    snapshot = archive.readAll();
    if (!mergeNativeDualPagePayload(first, second, 0, 9, startup, snapshot, &merged, error) ||
        !splitNativeDualPagePayload(merged, &views[0], &views[1], error) ||
        views[0] != first || views[1] != second || !folder.mkdir(QStringLiteral("merged"))) {
        return false;
    }
    for (index = 0; index < merged.size(); ++index) {
        output.setFileName(folder.filePath(QStringLiteral("merged/") + kMemberFiles.at(index)));
        if (!output.open(QIODevice::WriteOnly) || output.write(merged.at(index)) != merged.at(index).size()) {
            return false;
        }
        output.close();
    }
    return true;
}
}

/******************************************************************************
 * Function Name   : main
 * Description     : Run isolated layout cases and produce the original-page reconstruction for byte and ARM comparisons.
 * Input Parameters: working directory with two original cases
 * Return Value    : Zero if all merges and splits pass.
 * Date            : 2026.11.29
 ******************************************************************************/
int main(int argc, char *argv[]) //20261129-18 add
{
    QString error;
    QDir folder;

    if (argc != 2) {
        return 2;
    }
    folder.setPath(QString::fromLocal8Bit(argv[1]));
    if (!runSynthetic(&error) ||
        !runOriginal(QDir(folder.filePath(QStringLiteral("start-0"))), 0, &error) ||
        !runOriginal(QDir(folder.filePath(QStringLiteral("start-1"))), 1, &error)) {
        QTextStream(stderr) << error << Qt::endl;
        return 1;
    }
    return 0;
}
