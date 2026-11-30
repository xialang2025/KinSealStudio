#include "project_capabilities.h"
#include "device_target.h" //20261122-3 add
#include "device_compile_plan.h" //20261113-11 add
#include "independent_downloader.h" //20261129-18 add
#include "project_model.h"
#include "native_project_codec.h"
#include "device_address_compiler.h" //20261110-5 add

#include <QJsonArray>
#include <algorithm> //20261129-24 add

/******************************************************************************
 * Function Name   : describeProjectCapabilities
 * Description     : Report structural eligibility without claiming export, USB acceptance or firmware execution.
 * Input Parameters: project
 * Return Value    : Model, native source and AMT backend gates with their independent limitations.
 * Date            : 2026.11.10
 ******************************************************************************/
QJsonObject describeProjectCapabilities(const HmiProject &project) //20261110-5 add
{
    DeviceCompilePlan compilePlan; //20261113-11 add
    QJsonObject compileIssue;
    QJsonObject result;
    QJsonObject target;
    QJsonObject model;
    QJsonObject native;
    QJsonObject device;
    QJsonArray limits;
    QString modelError;
    QString backendError;
    QString defaultsError;
    QString deviceError;
    DeviceAddressCompiler addressCompiler;
    QByteArray scan;
    bool deviceAllowed;
    bool modelAllowed;
    bool backendAllowed;
    bool targetAllowed;
    bool defaultsAllowed;
    QByteArray nativeBytes;
    QVector<QByteArray> wholeProjectPayloads; //20261129-22 change

    modelAllowed = project.validateModel(&modelError);
    backendAllowed = modelAllowed && exportNativeProjectSource(project, &nativeBytes, &backendError); //20261127-7 change
    targetAllowed = deviceTargetIdentityByte(project.targetModel) >= 0 && //20261122-3 change
                    project.pageWidth == 800 && project.pageHeight == 480;
    if (project.pageCount() > 1 ||
        std::any_of(project.objects.cbegin(), project.objects.cend(), [](const HmiObject &item) {
            return item.type == QStringLiteral("alarmbar") || item.type == QStringLiteral("alarmdisplay") ||
                   item.type == QStringLiteral("historyalarm") || item.type == QStringLiteral("historydata") ||
                   item.type == QStringLiteral("historytrend") || item.type == QStringLiteral("recipe") || //20261130-7 change
                   item.type == QStringLiteral("trend") || item.type == QStringLiteral("xycurve") || //20261201-1 add
                   item.type == QStringLiteral("datagroup") || item.type == QStringLiteral("flow") ||
                   item.type == QStringLiteral("dropdown") || item.type == QStringLiteral("wheel") ||
                   item.type == QStringLiteral("track") || item.type == QStringLiteral("multifunction"); //20261130-5 change
        })) { //20261129-25 change
        // Use the same whole-project gate for layouts with their own payload builder.
        deviceAllowed = buildProjectPayload(project, &wholeProjectPayloads, &deviceError, &compileIssue);
    } else {
        deviceAllowed = prepareDeviceCompilePlan(project, &compilePlan, &deviceError, &compileIssue);
        defaultsAllowed = project.nativeSourceSnapshot.isEmpty() ||
                          nativeProjectUsesSupportedDeviceDefaults(project.nativeSourceSnapshot, &defaultsError);
        if (deviceAllowed && !defaultsAllowed) {
            deviceAllowed = false;
            deviceError = defaultsError;
        }
        if (deviceAllowed && !addressCompiler.prepare(project, &scan, &deviceError)) {
            deviceAllowed = false;
        }
    }
    target.insert(QStringLiteral("model"), project.targetModel);
    target.insert(QStringLiteral("knownBackend"), targetAllowed ? project.targetModel +
                  (project.pageCount() == 2 && deviceAllowed ? QStringLiteral("-two-page") : QStringLiteral("-single-page"))
                  : QString()); //20261129-18 change
    target.insert(QStringLiteral("firmwareVersionConfirmed"), false);
    target.insert(QStringLiteral("sourceVersion"), 122);
    result.insert(QStringLiteral("target"), target);
    result.insert(QStringLiteral("pageCount"), project.pageCount());
    result.insert(QStringLiteral("activePageId"), project.activePageId);
    result.insert(QStringLiteral("startupPageId"), project.startupPageId);
    result.insert(QStringLiteral("startupLanguage"), project.startupLanguage);
    model.insert(QStringLiteral("allowed"), modelAllowed);
    model.insert(QStringLiteral("reason"), modelError);
    model.insert(QStringLiteral("format"), QStringLiteral("KSP-schema1-to9-and11-to12")); //20261112-0 change
    result.insert(QStringLiteral("modelPersistence"), model);
    native.insert(QStringLiteral("status"), backendAllowed ? QStringLiteral("candidate") : QStringLiteral("blocked"));
    native.insert(QStringLiteral("reason"), !modelAllowed ? modelError : backendError);
    native.insert(QStringLiteral("actualExportRequired"), true);
    native.insert(QStringLiteral("opaqueBodyEditable"), false);
    result.insert(QStringLiteral("nativeSource"), native);
    device.insert(QStringLiteral("status"), deviceAllowed ? QStringLiteral("candidate") : QStringLiteral("blocked"));
    device.insert(QStringLiteral("reason"), deviceError);
    device.insert(QStringLiteral("issue"),compileIssue); //20261113-11 add
    device.insert(QStringLiteral("offlineCompileRequired"), true);
    device.insert(QStringLiteral("usbAccessed"), false);
    result.insert(QStringLiteral("deviceCompile"), device);
    limits.append(QStringLiteral("Eligibility does not establish all field semantics, original rendering or physical touch acceptance."));
    limits.append(QStringLiteral("Multi-page device support is limited to the verified AMZ two-page navigation layout.")); //20261129-18 change
    limits.append(QStringLiteral("Object/language limits describe this Lite backend, not original firmware maxima."));
    result.insert(QStringLiteral("limits"), limits);
    return result;
}
