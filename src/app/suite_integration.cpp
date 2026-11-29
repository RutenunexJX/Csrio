#include "suite_integration.hpp"
#include "../common/gui_session_registry.hpp"
#include <QUuid>
#include <suiteapp/transport.h>

#include "main_window.hpp"
#include "project_target.hpp"

#include <suiteapp/protocol.h>
#include <suiteapp/provider.h>
#include <suiteapp/runtime.h>

#include <QCoreApplication>
#include <QJsonArray>

namespace regmap::workbench {

namespace {

constexpr auto kOpenAction = "regmap.project.open";
constexpr auto kWorkbenchSurface = "regmap.workbench";

} // namespace

RegMapSuiteIntegration::RegMapSuiteIntegration(MainWindow* window,
                                               QObject* parent)
    : QObject(parent)
    , window_(window)
{
}

RegMapSuiteIntegration::~RegMapSuiteIntegration()
{
    if (window_ && session_) window_->resetGuiSession();
    if (!discoveryEpoch_.isEmpty()) regmap::session::remove(discoveryEpoch_);
}

bool RegMapSuiteIntegration::startSession(QString* failureReason)
{
    if (session_ && session_->isListening()) return true;
    if (window_) window_->resetGuiSession();
    session_ = std::make_unique<SuiteApp::JsonServer>(
        QStringLiteral("csrio.session.%1").arg(QCoreApplication::applicationPid()),
        [this](const QJsonObject& request) { return processRequest(request); }, this);
    if (!session_->start(failureReason)) return false;
    discoveryEpoch_ = QUuid::createUuid().toString(QUuid::WithoutBraces);
    if (!regmap::session::publish(discoveryEpoch_) && failureReason)
        *failureReason = QStringLiteral("Session is listening but its discovery record could not be published.");
    return true;
}

bool RegMapSuiteIntegration::start(QString* failureReason)
{
    return start(SuiteApp::RuntimeStartOptions{}, failureReason);
}

bool RegMapSuiteIntegration::start(const SuiteApp::RuntimeStartOptions& options,
                                  QString* failureReason)
{
    if (provider_ && provider_->isListening())
        return true;
    const SuiteApp::RuntimeStatus runtime = SuiteApp::ensureRuntime(options);
    if (!runtime.available) {
        if (failureReason)
            *failureReason = runtime.errorMessage;
        return false;
    }
    provider_ = std::make_unique<SuiteApp::Provider>(
        appDescriptor(QCoreApplication::applicationVersion()),
        [this](const QJsonObject& request) { return processRequest(request); },
        this);
    return provider_->start(options.endpoint, failureReason);
}

bool RegMapSuiteIntegration::isRegistered() const
{
    return provider_ && provider_->isListening();
}

QJsonObject RegMapSuiteIntegration::appDescriptor(const QString& version,
                                                  const QString& endpoint)
{
    return {
        {QStringLiteral("appId"), QStringLiteral("regmap")},
        {QStringLiteral("displayName"), QStringLiteral("Csrio")},
        {QStringLiteral("version"), version.isEmpty()
             ? QStringLiteral("0.0.0") : version},
        {QStringLiteral("processId"),
         static_cast<double>(QCoreApplication::applicationPid())},
        {QStringLiteral("endpoint"), endpoint.isEmpty()
             ? SuiteApp::endpointForApp(QStringLiteral("regmap")) : endpoint},
        {QStringLiteral("protocols"),
         QJsonArray{QString::fromLatin1(SuiteApp::kProtocol)}},
        {QStringLiteral("resourceSchemes"),
         QJsonArray{QStringLiteral("regmap")}},
        {QStringLiteral("actions"),
         QJsonArray{QJsonObject{
             {QStringLiteral("id"), QString::fromLatin1(kOpenAction)},
             {QStringLiteral("resourceSchemes"),
              QJsonArray{QStringLiteral("regmap")}},
             {QStringLiteral("sideEffect"), QStringLiteral("ui")}}}},
        {QStringLiteral("surfaces"),
         QJsonArray{QJsonObject{
             {QStringLiteral("id"), QString::fromLatin1(kWorkbenchSurface)},
             {QStringLiteral("mode"), QStringLiteral("model")},
             {QStringLiteral("fallback"), QStringLiteral("external")}}}},
    };
}

QJsonObject RegMapSuiteIntegration::processRequestForTesting(
    const QJsonObject& request)
{
    return processRequest(request);
}

QJsonObject RegMapSuiteIntegration::processRequest(
    const QJsonObject& request)
{
    const QString method = request.value(QStringLiteral("method")).toString();
    const QJsonObject params = request.value(QStringLiteral("params")).toObject();
    if (method == QStringLiteral("regmap.gui")) {
        if (!window_)
            return SuiteApp::errorResponse(request, QStringLiteral("session_unavailable"), QStringLiteral("No Workbench window."));
        return SuiteApp::successResponse(request, window_->guiSession(params));
    }
    if (method == QStringLiteral("regmap.commit")) {
        if (!window_)
            return SuiteApp::errorResponse(request, QStringLiteral("session_unavailable"), QStringLiteral("No Workbench window."));
        return SuiteApp::successResponse(request, window_->guiCommit(params));
    }
    const ProjectTarget target = projectTarget(params);
    if (!target.isValid()) {
        return SuiteApp::errorResponse(
            request, QStringLiteral("invalid_resource"),
            QStringLiteral(
                "A regmap://project or regmap://register/<stable-id> URI with a project file is required"));
    }

    const QJsonObject arguments = params.value(QStringLiteral("arguments")).toObject();
    if (arguments.contains(QStringLiteral("expected_revision")) && window_ &&
        (method == QStringLiteral("action.invoke") || method == QStringLiteral("surface.open"))) {
        if ((method == QStringLiteral("action.invoke") && params.value(QStringLiteral("actionId")).toString() != QString::fromLatin1(kOpenAction)) ||
            (method == QStringLiteral("surface.open") && params.value(QStringLiteral("surfaceId")).toString() != QString::fromLatin1(kWorkbenchSurface)))
            return SuiteApp::errorResponse(request, QStringLiteral("invalid_request"), QStringLiteral("Unknown Csrio action or surface."));
        QString targetReason;
        if (resolvedProject(target, nullptr, &targetReason).isEmpty())
            return SuiteApp::errorResponse(request, QStringLiteral("resource_open_failed"), targetReason);
        const QJsonObject session = window_->guiSession({
            {QStringLiteral("project"), target.projectPath},
            {QStringLiteral("expect"), arguments.value(QStringLiteral("expected_revision"))},
            {QStringLiteral("adopt"), arguments.value(QStringLiteral("adopt")).toBool()},
            {QStringLiteral("select"), target.objectId}});
        if (!session.value(QStringLiteral("ok")).toBool())
            return SuiteApp::errorResponse(request, session.value(QStringLiteral("error_code")).toString(),
                session.value(QStringLiteral("error")).toString(), session);
        return SuiteApp::successResponse(request, {{QStringLiteral("opened"), true},
            {QStringLiteral("session"), session}, {QStringLiteral("resource"), resolvedProject(
                target, window_->currentWorkspaceForSuite(target.projectPath))}});
    }
    QString failureReason;
    const Workspace* currentWorkspace = window_ == nullptr
        ? nullptr
        : window_->currentWorkspaceForSuite(target.projectPath);
    if (currentWorkspace && window_ &&
        (method == QStringLiteral("action.invoke") || method == QStringLiteral("surface.open"))) {
        const QJsonObject session = window_->guiSession({{QStringLiteral("project"), target.projectPath}});
        if (session.value(QStringLiteral("pending")).toBool())
            return SuiteApp::errorResponse(request, QStringLiteral("revision_conflict"),
                QStringLiteral("The window has pending disk data. Explicitly adopt the expected revision before opening the same project."), session);
    }
    const QJsonObject model = resolvedProject(
        target, currentWorkspace, &failureReason);
    if (model.isEmpty()) {
        if (currentWorkspace && window_) {
            const QJsonObject session = window_->guiSession({{QStringLiteral("project"), target.projectPath}});
            if (session.value(QStringLiteral("pending")).toBool())
                return SuiteApp::errorResponse(request, QStringLiteral("revision_conflict"),
                    QStringLiteral("The window still has an earlier disk revision. Query its session, then explicitly adopt the expected revision before navigation."), session);
        }
        return SuiteApp::errorResponse(
            request, QStringLiteral("resource_open_failed"), failureReason);
    }
    if (method == QStringLiteral("resource.resolve"))
        return SuiteApp::successResponse(request, model);

    if (method == QStringLiteral("action.invoke")) {
        if (params.value(QStringLiteral("actionId")).toString()
            != QString::fromLatin1(kOpenAction)) {
            return SuiteApp::errorResponse(
                request, QStringLiteral("action_not_supported"),
                QStringLiteral("Unknown Csrio action"));
        }
        const bool opened = window_
            && window_->openProjectForSuite(target.projectPath,
                                            target.objectId, &failureReason);
        return opened
            ? SuiteApp::successResponse(
                  request, {{QStringLiteral("opened"), true},
                            {QStringLiteral("resource"), resolvedProject(
                                 target, window_->currentWorkspaceForSuite(target.projectPath))}})
            : SuiteApp::errorResponse(
                  request, QStringLiteral("project_open_failed"),
                  failureReason.isEmpty() ? QStringLiteral("Csrio could not open the project") : failureReason);
    }

    if (params.value(QStringLiteral("surfaceId")).toString()
        != QString::fromLatin1(kWorkbenchSurface)) {
        return SuiteApp::errorResponse(
            request, QStringLiteral("surface_not_supported"),
            QStringLiteral("Unknown Csrio surface"));
    }
    if (method == QStringLiteral("surface.describe")) {
        return SuiteApp::successResponse(
            request,
            {{QStringLiteral("surfaceId"),
              QString::fromLatin1(kWorkbenchSurface)},
             {QStringLiteral("mode"), QStringLiteral("model")},
             {QStringLiteral("fallback"), QStringLiteral("external")},
             {QStringLiteral("model"), model}});
    }
    if (method == QStringLiteral("surface.open")) {
        const bool opened = window_
            && window_->openProjectForSuite(target.projectPath,
                                            target.objectId, &failureReason);
        return opened
            ? SuiteApp::successResponse(
                  request, {{QStringLiteral("opened"), true}})
            : SuiteApp::errorResponse(
                  request, QStringLiteral("project_open_failed"),
                  failureReason.isEmpty() ? QStringLiteral("Csrio could not open the surface") : failureReason);
    }
    return SuiteApp::errorResponse(
        request, QStringLiteral("method_not_supported"),
        QStringLiteral("Csrio does not implement this provider method"));
}

} // namespace regmap::workbench
