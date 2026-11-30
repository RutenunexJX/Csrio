#include "deskgrid_session.hpp"
#include "main_window.hpp"
#include "project_target.hpp"

#include <QApplication>
#include <QComboBox>
#include <QFileInfo>
#include <QFocusEvent>
#include <QJsonDocument>
#include <QLineEdit>
#include <QScopedValueRollback>
#include <qt_windows.h>
#include <filesystem>
#include <limits>
#include <utility>

namespace regmap::workbench {
namespace {
constexpr auto contract = "deskgrid.csrio/v1";
constexpr qsizetype maxFrame = 8192;
HWND native(WId id) { return reinterpret_cast<HWND>(id); }
DWORD owner(HWND handle)
{
    DWORD pid = 0;
    GetWindowThreadProcessId(handle, &pid);
    return pid;
}
BOOL CALLBACK collectDialogs(HWND handle, LPARAM data)
{
    if (IsWindowVisible(handle) && owner(handle) == GetCurrentProcessId())
        reinterpret_cast<QList<WId>*>(data)->append(reinterpret_cast<WId>(handle));
    return TRUE;
}

bool nodeTarget(const StartupOptions& options, ProjectTarget& target, QString& code, QString& reason)
{
    const QFileInfo project(options.projectPath);
    if (!project.isFile()) {
        code = "project_not_found";
        reason = QStringLiteral("Register project file not found: %1").arg(project.absoluteFilePath());
        return false;
    }
    target.projectPath = project.canonicalFilePath();
    if (options.deskGridLocator.trimmed().isEmpty()) return true;
    const auto json = QJsonDocument::fromJson(options.deskGridLocator.toUtf8());
    const auto locator = json.object();
    code = "invalid_locator";
    if (!json.isObject() || (!locator.isEmpty() && (locator.size() != 1 || !locator.value("uri").isString()))) {
        reason = QStringLiteral("The Csrio locator must be a JSON object with an optional string uri.");
        return false;
    }
    const auto uri = locator.value("uri").toString();
    if (uri.isEmpty()) return true;
    auto located = parseProjectResourceUri(uri, &reason);
    if (!reason.isEmpty()) return false;
    std::error_code ec;
    if (!std::filesystem::equivalent(std::filesystem::path(target.projectPath.toStdWString()),
                                     std::filesystem::path(located.projectPath.toStdWString()), ec) || ec) {
        code = "project_mismatch";
        reason = QStringLiteral("The locator's file '%1' does not identify the node's project '%2'.")
            .arg(located.projectPath, target.projectPath);
        return false;
    }
    located.projectPath = target.projectPath;
    target = std::move(located);
    return true;
}
}

DeskGridSession::DeskGridSession(MainWindow& window, StartupOptions options)
    : window_(window), options_(std::move(options)),
      originalFlags_(window.windowFlags()), originalMinimum_(window.minimumSize())
{
    QApplication::setQuitOnLastWindowClosed(false);
    socket_.setReadBufferSize(2 * maxFrame);
    connect(&socket_, &QLocalSocket::connected, this, [this] {
        send({{"event", "hello"}, {"contract", contract}, {"pid", QString::number(QCoreApplication::applicationPid())}});
        if (!options_.error.isEmpty()) fail("invalid_arguments", options_.error);
    });
    connect(&socket_, &QLocalSocket::readyRead, this, &DeskGridSession::receive);
    connect(&socket_, &QLocalSocket::disconnected, this, [this] {
        if (phase_ == Phase::waiting) fail("disconnected", tr("DeskGrid disconnected before attaching the window."));
        else if (phase_ == Phase::active || phase_ == Phase::suspended) release(true);
    });
    connect(&socket_, &QLocalSocket::errorOccurred, this, [this](QLocalSocket::LocalSocketError error) {
        if (phase_ == Phase::waiting && error != QLocalSocket::PeerClosedError)
            fail("connection_failed", socket_.errorString());
    });
    connect(&window_, &MainWindow::closeAccepted, this, [this] {
        phase_ = Phase::closed;
        send({{"event", "closed"}});
        QTimer::singleShot(0, qApp, &QCoreApplication::quit);
    });
    timeout_.setSingleShot(true);
    connect(&timeout_, &QTimer::timeout, this, [this] { fail("attach_timeout", tr("DeskGrid did not attach the Workbench.")); });
    timeout_.start(15000);
    socket_.connectToServer(options_.deskGridEndpoint);
}

DeskGridSession::~DeskGridSession()
{
    qApp->removeNativeEventFilter(this);
    qApp->removeEventFilter(this);
    socket_.disconnect(this);
    if (surface_ && window_.windowHandle() && window_.windowHandle()->parent() == surface_.get())
        window_.windowHandle()->setParent(nullptr);
}

void DeskGridSession::send(const QJsonObject& message)
{
    if (socket_.state() == QLocalSocket::ConnectedState) {
        socket_.write(QJsonDocument(message).toJson(QJsonDocument::Compact) + '\n');
        socket_.flush();
    }
}

void DeskGridSession::fail(const QString& code, const QString& reason)
{
    send({{"event", "error"}, {"code", code}, {"message", reason}});
    if (phase_ != Phase::waiting) return;
    timeout_.stop();
    phase_ = Phase::closed;
    qWarning().noquote() << reason;
    socket_.disconnectFromServer();
    QTimer::singleShot(0, qApp, [] { QCoreApplication::exit(2); });
}

void DeskGridSession::receive()
{
    while (socket_.canReadLine()) {
        const auto line = socket_.readLine(maxFrame + 1);
        const auto doc = QJsonDocument::fromJson(line);
        if (!line.endsWith('\n') || !doc.isObject()) {
            fail("invalid_message", tr("Invalid DeskGrid command frame."));
            socket_.disconnectFromServer();
            return;
        }
        // A close command may enter the application's modal save prompt.
        QTimer::singleShot(0, this, [this, command = doc.object()] { dispatch(command); });
    }
    if (socket_.bytesAvailable() > maxFrame) {
        fail("invalid_message", tr("DeskGrid command exceeds the frame limit."));
        socket_.disconnectFromServer();
    }
}

void DeskGridSession::dispatch(const QJsonObject& message)
{
    if (phase_ == Phase::closed || phase_ == Phase::released) return;
    const auto op = message.value("op").toString();
    if (op == "release") return release(false);
    if (phase_ == Phase::waiting) {
        if (op == "attach") attach(message);
        else fail("attach_required", tr("Attach the Workbench before sending window commands."));
    } else if (op == "activate") activate();
    else if (op == "suspend") suspend();
    else if (op == "layout") { if (phase_ == Phase::active) layout(); }
    else if (op == "state") sendState("state");
    else if (op == "close") closeWindow();
    else fail("unknown_command", tr("Unknown DeskGrid window command."));
}

void DeskGridSession::attach(const QJsonObject& message)
{
    const auto parentValue = message.value("parent").toString().toULongLong();
    const auto parent = reinterpret_cast<HWND>(static_cast<quintptr>(parentValue));
    const auto pid = message.value("parentPid").toString().toULongLong();
    ULONG serverPid = 0;
    if (QGuiApplication::platformName() != "windows" || !parent || !IsWindow(parent) ||
        parentValue > std::numeric_limits<quintptr>::max() || !pid || pid == GetCurrentProcessId() ||
        owner(parent) != pid || owner(GetAncestor(parent, GA_ROOT)) != pid ||
        !GetNamedPipeServerProcessId(reinterpret_cast<HANDLE>(socket_.socketDescriptor()), &serverPid) ||
        serverPid != pid) {
        fail("invalid_parent", tr("The surface HWND is not owned by the connected DeskGrid process."));
        return;
    }
    QString code, reason;
    ProjectTarget target;
    if (!nodeTarget(options_, target, code, reason)) return fail(code, reason);
    surface_.reset(QWindow::fromWinId(reinterpret_cast<WId>(parent)));
    if (!surface_) return fail("attach_failed", tr("Windows could not open the DeskGrid surface."));
    window_.setWindowFlag(Qt::FramelessWindowHint);
    window_.setMinimumSize(0, 0);
    child_ = window_.winId();
    window_.windowHandle()->setParent(surface_.get());
    if (GetParent(native(child_)) != parent || !(GetWindowLongPtrW(native(child_), GWL_STYLE) & WS_CHILD))
        return fail("attach_failed", tr("Windows did not attach the Workbench as a child window."));
    if (!window_.openDeskGridProject(target, code, reason, message.value("recoveryOwner").toString()))
        return fail(code, reason);
    timeout_.stop();
    phase_ = Phase::suspended;
    qApp->installNativeEventFilter(this);
    qApp->installEventFilter(this);
    layout();
    send({{"event", "ready"}, {"hwnd", QString::number(child_)}});
}

void DeskGridSession::layout()
{
    RECT rect{};
    if (surface_ && GetClientRect(native(surface_->winId()), &rect) && rect.right > 0 && rect.bottom > 0)
        SetWindowPos(native(child_), nullptr, 0, 0, rect.right, rect.bottom, SWP_NOZORDER | SWP_NOACTIVATE);
}

void DeskGridSession::restoreDialogs()
{
    for (auto it = dialogs_.crbegin(); it != dialogs_.crend(); ++it)
        if (owner(native(*it)) == GetCurrentProcessId()) ShowWindow(native(*it), SW_SHOWNA);
    dialogs_.clear();
}

bool DeskGridSession::nativeEventFilter(const QByteArray&, void* message, qintptr*)
{
    if (phase_ != Phase::active) return false;
    const auto* msg = static_cast<const MSG*>(message);
    switch (msg->message) {
    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN:
    case WM_MBUTTONDOWN:
    case WM_XBUTTONDOWN:
    case WM_POINTERDOWN:
        if ((msg->hwnd == native(child_) || IsChild(native(child_), msg->hwnd)) &&
            GetFocus() != msg->hwnd && !QApplication::activeModalWidget() && !QApplication::activePopupWidget())
            SetFocus(msg->hwnd);
        break;
    }
    return false;
}

bool DeskGridSession::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() != QEvent::FocusOut || (!detaching_ && phase_ != Phase::active && phase_ != Phase::suspended))
        return false;
    auto* widget = qobject_cast<QWidget*>(watched);
    if (!widget || !window_.isAncestorOf(widget) || (!qobject_cast<QLineEdit*>(widget) && !qobject_cast<QComboBox*>(widget)))
        return false;
    const auto reason = static_cast<QFocusEvent*>(event)->reason();
    if (detaching_ || phase_ == Phase::suspended ||
        (reason == Qt::ActiveWindowFocusReason && !QApplication::activeModalWidget() && !QApplication::activePopupWidget())) {
        // A native host switch must not trigger a delegate's focus-out commit or discard.
        focus_ = widget;
        return true;
    }
    return false;
}

void DeskGridSession::focusContent(QWidget* preferred)
{
    if (auto* modal = QApplication::activeModalWidget()) {
        modal->raise();
        modal->activateWindow();
    } else if (!QApplication::activePopupWidget()) {
        QWidget* widget = preferred ? preferred : window_.focusWidget();
        if (!widget || !widget->isVisibleTo(&window_)) widget = window_.deskGridFocusTarget();
        if (widget) {
            const auto dest = native(widget->effectiveWinId());
            if (!GetFocus() || owner(GetForegroundWindow()) != GetCurrentProcessId())
                SetForegroundWindow(native(child_));
            if (GetFocus() != dest) SetFocus(dest);
            widget->setFocus(Qt::OtherFocusReason);
        }
    }
}

void DeskGridSession::activate()
{
    const bool resume = phase_ == Phase::suspended;
    phase_ = Phase::active;
    window_.show();
    ShowWindow(native(child_), SW_SHOWNA);
    layout();
    if (resume) restoreDialogs();
    QPointer<QWidget> preferred = resume && !focus_ ? window_.deskGridFocusTarget() : focus_.data();
    if (!resume) preferred = window_.focusWidget();
    QTimer::singleShot(0, this, [this, preferred] {
        if (phase_ != Phase::active) return;
        focusContent(preferred);
        for (const auto& [bar, value] : std::as_const(scroll_))
            if (bar) bar->setValue(value);
        scroll_.clear();
        sendState("activated");
        if (!recoveryOffered_) {
            recoveryOffered_ = true;
            QTimer::singleShot(0, this, [this] {
                if (phase_ == Phase::active) window_.offerDeskGridRecovery();
                else recoveryOffered_ = false;
            });
        }
    });
}

void DeskGridSession::suspend()
{
    if (phase_ == Phase::active) {
        phase_ = Phase::suspended;
        if (auto* focused = window_.focusWidget()) focus_ = focused;
        scroll_.clear();
        for (auto* bar : window_.findChildren<QScrollBar*>())
            if (bar->isVisibleTo(&window_)) scroll_.append({bar, bar->value()});
        // Native visibility keeps Qt's models, editors and modal event loop alive.
        EnumWindows(collectDialogs, reinterpret_cast<LPARAM>(&dialogs_));
        for (auto id : std::as_const(dialogs_)) ShowWindow(native(id), SW_HIDE);
        ShowWindow(native(child_), SW_HIDE);
    }
    sendState("suspended");
}

void DeskGridSession::sendState(const QString& event)
{
    auto state = window_.deskGridState();
    state.insert("event", event);
    const auto* modal = QApplication::activeModalWidget();
    state.insert("modal", modal ? modal->windowTitle() : QString{});
    send(state);
}

void DeskGridSession::closeWindow()
{
    if (closing_ || QApplication::activeModalWidget()) {
        send({{"event", "closeCanceled"}, {"message", tr("Finish the open Workbench dialog first.")}});
        return;
    }
    if (phase_ == Phase::suspended) activate();
    const QScopedValueRollback guard(closing_, true);
    if (!window_.close()) {
        QTimer::singleShot(0, this, [this] {
            if (phase_ == Phase::active) focusContent();
            send({{"event", "closeCanceled"}});
        });
    }
}

void DeskGridSession::release(bool disconnected)
{
    const QScopedValueRollback guard(detaching_, true);
    const bool attached = phase_ != Phase::waiting;
    const bool lostSurface = attached && !IsWindow(native(child_));
    const auto state = window_.deskGridState();
    const bool needsUser = state.value("dirty").toBool() || state.value("activeEditor").toBool() ||
                           QApplication::activeModalWidget() || closing_;
    if (auto* focused = window_.focusWidget()) focus_ = focused;
    phase_ = Phase::released;
    timeout_.stop();
    if (attached && window_.windowHandle()) {
        // DestroyWindow on the host can invalidate the HWND while Qt still has a platform window.
        if (lostSurface) {
            window_.hide();
            window_.windowHandle()->destroy();
        }
        window_.windowHandle()->setParent(nullptr);
        surface_.reset();
    }
    send({{"event", "released"}});
    QApplication::setQuitOnLastWindowClosed(true);
    if (needsUser) {
        window_.setWindowFlags(originalFlags_);
        window_.setMinimumSize(originalMinimum_);
        window_.leaveDeskGrid(lostSurface);
        window_.showNormal();
        restoreDialogs();
        if (auto* modal = QApplication::activeModalWidget()) {
            modal->raise();
            modal->activateWindow();
            return;
        }
        window_.activateWindow();
        if (focus_ && focus_->isVisible()) {
            SetFocus(native(window_.winId()));
            focus_->setFocus(Qt::OtherFocusReason);
        }
        if (lostSurface && !QApplication::activeWindow() && owner(GetForegroundWindow()) == GetCurrentProcessId()) {
            // Qt can still associate activation with the externally destroyed native window.
            QT_WARNING_PUSH
            QT_WARNING_DISABLE_DEPRECATED
            QApplication::setActiveWindow(&window_);
            QT_WARNING_POP
        }
        if (disconnected || closing_) return;
    }
    QTimer::singleShot(0, this, &DeskGridSession::closeWindow);
}
}
