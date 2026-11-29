#include <QApplication>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonArray>
#include <QTextStream>

#include "native_screen_button_control.cpp.inc"

namespace
{
/******************************************************************************
 * Function Name   : encodeFixtures
 * Description     : Exercise a resolved jump, return and authorization record using the original state profile.
 * Input Parameters: test directory, projected screen-button object, editor language, error
 * Return Value    : True if the three compiled records and sprites were saved without changing a rejected output.
 * Date            : 2026.11.29
 ******************************************************************************/
bool encodeFixtures(const QDir &directory, HmiObject object, const QString &language, QString *error) //20261129-18 add
{
    const QString labels[] = {QStringLiteral("GO TO 009"), QStringLiteral("RETURN TO 000"), QStringLiteral("OFF")};
    const int targets[] = {1, 0, 0};
    BitButtonSpriteSet sprites;
    NativeBitButtonControlOptions options;
    NativeBitButtonControlOptions damaged;
    QByteArray record;
    const QByteArray sentinel = QByteArrayLiteral("unmodified");
    QFile output;
    int index;

    for (index = 0; index < 3; ++index) {
        object.screenButton.action = index == 1 ? 1 : 0;
        object.screenButton.requireLogin = index == 2;
        object.screenButton.changeLevel = index == 2;
        object.screenButton.newLevel = 1;
        object.screenButton.common.states[0].sharedText = labels[index];
        object.screenButton.common.states[0].text.languageTexts[language] = labels[index];
        if (!buildNativeScreenButtonSprites(object, language, &sprites, error)) {
            return false;
        }
        options.uncompressedPixelBytes = sprites.rawLength;
        if (!buildNativeScreenButtonControl(object, options, targets[index], &record, error)) {
            return false;
        }
        const QString prefix = QString::number(index);
        const QList<QPair<QString, QByteArray>> members = {
            {prefix + QStringLiteral("-control.dat"), record},
            {prefix + QStringLiteral("-lengths.dat"), sprites.lengthRecords},
            {prefix + QStringLiteral("-sprite.dat"), sprites.pixelData},
        };
        for (const auto &member : members) {
            output.setFileName(directory.filePath(member.first));
            if (!output.open(QIODevice::WriteOnly) || output.write(member.second) != member.second.size()) {
                return false;
            }
            output.close();
        }
    }
    record = sentinel;
    damaged = options;
    damaged.uncompressedPixelBytes += 2;
    if (buildNativeScreenButtonControl(object, damaged, 1, &record, error) ||
        buildNativeScreenButtonControl(object, options, 200, &record, error) ||
        buildNativeScreenButtonControl(object, options, -1, &record, error)) {
        return false;
    }
    damaged = options;
    damaged.languageCount = 2;
    if (buildNativeScreenButtonControl(object, damaged, 1, &record, error)) {
        return false;
    }
    object.screenButton.action = 2;
    if (buildNativeScreenButtonControl(object, options, 1, &record, error)) {
        return false;
    }
    object.screenButton.action = 0;
    object.screenButton.screenPageId.clear();
    return !buildNativeScreenButtonControl(object, options, 1, &record, error) && record == sentinel;
}
}

/******************************************************************************
 * Function Name   : main
 * Description     : Load the projected original caption profile for the standalone compiler audit.
 * Input Parameters: command line containing a KSP path and a scratch output directory
 * Return Value    : Zero when all fixture records and rejection controls pass.
 * Date            : 2026.11.29
 ******************************************************************************/
int main(int argc, char *argv[]) //20261129-18 add
{
    QApplication application(argc, argv);
    QFile input;
    QJsonObject project;
    HmiObject object;
    QString error;

    if (argc != 3) {
        return 2;
    }
    input.setFileName(QString::fromLocal8Bit(argv[1]));
    if (!input.open(QIODevice::ReadOnly)) {
        return 2;
    }
    project = QJsonDocument::fromJson(input.readAll()).object();
    if (!HmiObject::fromJson(project.value(QStringLiteral("pages")).toArray().at(0).toObject()
                                 .value(QStringLiteral("objects")).toArray().at(0).toObject(), &object, &error) ||
        !encodeFixtures(QDir(QString::fromLocal8Bit(argv[2])), object,
                        project.value(QStringLiteral("languages")).toArray().at(0).toString(), &error)) {
        QTextStream(stderr) << error << Qt::endl;
        return 1;
    }
    return 0;
}
