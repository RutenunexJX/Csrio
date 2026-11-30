#include "regmap/core/project.hpp"
#include "regmap/core/workspace_store.hpp"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QProcess>
#include <QProcessEnvironment>
#include <QScreen>
#include <QTemporaryDir>
#include <QUrlQuery>
#include <QUuid>
#include <QVBoxLayout>
#include <QWindow>
#include <QWidget>
#include <QtTest>
#include <qt_windows.h>

namespace {
QString program() { return qEnvironmentVariable("CSRIO_TEST_WORKBENCH", QStringLiteral(REGMAP_GUI_EXECUTABLE)); }
HWND hwnd(WId value) { return reinterpret_cast<HWND>(value); }
DWORD pidOf(HWND handle)
{
    DWORD pid = 0;
    GetWindowThreadProcessId(handle, &pid);
    return pid;
}

QString foregroundProcess()
{
    const DWORD id = pidOf(GetForegroundWindow());
    wchar_t path[MAX_PATH]{};
    DWORD length = MAX_PATH;
    const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, id);
    const bool found = process && QueryFullProcessImageNameW(process, 0, path, &length);
    if (process) CloseHandle(process);
    return QStringLiteral("%1 (%2)").arg(found ? QFileInfo(QString::fromWCharArray(path)).fileName()
                                                : QStringLiteral("unknown")).arg(id);
}

struct Projects {
    QTemporaryDir directory;
    QString a, b;
    Projects()
    {
        QFile source(QStringLiteral(REGMAP_SOURCE_DIR "/examples/minimal/.regmap.yaml"));
        if (!source.open(QIODevice::ReadOnly)) qFatal("Fixture source missing.");
        auto bytes = source.readAll();
        bytes.replace("name: sss", "name: READY"); // Two READY fields, with different stable IDs/owners.
        const auto make = [&](const QString& folder, const QByteArray& id) {
            QDir().mkpath(directory.filePath(folder));
            QFile file(directory.filePath(folder + "/节点 project.regmap.yaml"));
            if (!file.open(QIODevice::WriteOnly)) qFatal("Cannot write isolated project.");
            file.write(QByteArray(bytes).replace("minimal-example", id));
            return file.fileName();
        };
        a = make("A", "workspace-a");
        b = make("B", "workspace-b");
    }
    ~Projects()
    {
        QDirIterator it(directory.path(), QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) QFile::setPermissions(it.next(), QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    }
};

QString locator(const QString& file, const QString& reg, const QString& field = {})
{
    QUrl uri;
    uri.setScheme("regmap");
    uri.setHost("register");
    uri.setPath("/" + reg);
    QUrlQuery query;
    query.addQueryItem("file", file);
    if (!field.isEmpty()) query.addQueryItem("field", field);
    uri.setQuery(query);
    return QString::fromUtf8(QJsonDocument(QJsonObject{{"uri", uri.toString(QUrl::FullyEncoded)}})
                             .toJson(QJsonDocument::Compact));
}

QString fieldProperty(const QString& path, const char* id, bool description = false)
{
    const auto loaded = regmap::openProject(std::filesystem::path(path.toStdWString()));
    if (!loaded.workspace) return {};
    const auto* f = regmap::findField(*loaded.workspace, id);
    return f ? QString::fromStdString(description ? f->description : f->name) : QString{};
}

QString registerName(const QString& path, const char* id)
{
    const auto loaded = regmap::openProject(std::filesystem::path(path.toStdWString()));
    const auto* reg = loaded.workspace ? regmap::findRegister(*loaded.workspace, id) : nullptr;
    return reg ? QString::fromStdString(reg->name) : QString{};
}

class Node {
public:
    QWidget host;
    QWidget surface{&host};
    QLocalServer server;
    QProcess process;
    QLocalSocket* peer{};
    HWND child{};
    QString detail;

    Node()
    {
        surface.setAttribute(Qt::WA_DontCreateNativeAncestors);
        surface.setAttribute(Qt::WA_NativeWindow);
        surface.setFocusPolicy(Qt::StrongFocus);
        auto* layout = new QVBoxLayout(&host);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->addWidget(&surface);
        host.resize(1100, 690);
        host.setWindowTitle("Csrio DeskGrid integration test");
        server.setSocketOptions(QLocalServer::UserAccessOption);
    }
    ~Node()
    {
        if (peer && peer->state() == QLocalSocket::ConnectedState) send({{"op","release"}});
        if (process.state() != QProcess::NotRunning && !process.waitForFinished(500)) {
            // This QProcess owns only the application launched on a temporary fixture.
            process.kill();
            process.waitForFinished(3000);
        }
    }
    bool start(const QString& project, const QString& location = {})
    {
        host.show();
        if (!QTest::qWaitForWindowExposed(&host)) return false;
        const auto endpoint = "Csrio-Test-" + QUuid::createUuid().toString(QUuid::WithoutBraces);
        if (!server.listen(endpoint)) return false;
        QStringList args{"--deskgrid-session", endpoint, project};
        if (!location.isNull()) args << "--deskgrid-locator" << location;
        args << "--profile-dir" << QFileInfo(project).absolutePath() + "/preferences";
        if (qEnvironmentVariableIsSet("CSRIO_TEST_WORKBENCH")) {
            auto environment = QProcessEnvironment::systemEnvironment();
            const auto windows = environment.value("SystemRoot");
            environment.insert("PATH", windows + "/System32;" + windows);
            environment.insert("QT_FORCE_STDERR_LOGGING", "1");
            environment.remove("QT_PLUGIN_PATH");
            environment.remove("QT_QPA_PLATFORM_PLUGIN_PATH");
            process.setProcessEnvironment(environment);
        }
        process.setProcessChannelMode(QProcess::MergedChannels);
        process.start(program(), args);
        if (!process.waitForStarted(5000) || !server.waitForNewConnection(12000)) {
            detail = process.errorString() + QString::fromUtf8(process.readAll());
            return false;
        }
        peer = server.nextPendingConnection();
        ULONG client = 0;
        if (!GetNamedPipeClientProcessId(reinterpret_cast<HANDLE>(peer->socketDescriptor()), &client) ||
            client != static_cast<ULONG>(process.processId())) return false;
        const auto hello = next("hello");
        return hello.value("contract") == "deskgrid.csrio/v1" &&
               hello.value("pid").toString() == QString::number(process.processId());
    }
    void send(QJsonObject command)
    {
        peer->write(QJsonDocument(command).toJson(QJsonDocument::Compact) + '\n');
        peer->flush();
    }
    void attach(QString parentPid = QString::number(QCoreApplication::applicationPid()),
                const QString& recoveryOwner = {})
    {
        QJsonObject message{{"op", "attach"}, {"parent", QString::number(surface.winId())}, {"parentPid", parentPid}};
        if (!recoveryOwner.isEmpty()) message.insert("recoveryOwner", recoveryOwner);
        send(message);
    }
    QJsonObject next(const QString& event, int timeout = 6000)
    {
        QElapsedTimer clock; clock.start();
        while (clock.elapsed() < timeout) {
            while (peer->canReadLine()) {
                const auto line = peer->readLine();
                const auto msg = QJsonDocument::fromJson(line).object();
                detail = QString::fromUtf8(line);
                if (msg.value("event") == event) return msg;
                if (msg.value("event") == "error") return {};
            }
            if (peer->state() == QLocalSocket::UnconnectedState) break;
            QTest::qWait(10);
        }
        detail += " awaiting " + event + ": " + QString::fromUtf8(process.readAll());
        return {};
    }
    bool ready(const QString& recoveryOwner = {})
    {
        attach(QString::number(QCoreApplication::applicationPid()), recoveryOwner);
        child = reinterpret_cast<HWND>(next("ready").value("hwnd").toString().toULongLong());
        if (!child || pidOf(child) != static_cast<DWORD>(process.processId()) ||
            GetParent(child) != hwnd(surface.winId()) || !(GetWindowLongPtrW(child, GWL_STYLE) & WS_CHILD)) return false;
        qInfo() << "attached" << process.processId() << child << "to" << hwnd(surface.winId());
        return true;
    }
    QJsonObject op(const QString& command, const QString& event)
    {
        if (command == "activate") {
            host.raise();
            const auto top = hwnd(host.winId());
            SetForegroundWindow(top);
            if (GetForegroundWindow() != top && !ownsFocus()) {
                // Windows may decline background activation from a test runner.
                // Click only this test host's title bar, after verifying the native hit.
                SetWindowPos(top, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                POINT at{100, 0}, previous{};
                ClientToScreen(top, &at);
                at.y -= 12;
                if (WindowFromPoint(at) == top && GetCursorPos(&previous) && SetCursorPos(at.x, at.y)) {
                    INPUT click[2]{};
                    click[0].type = click[1].type = INPUT_MOUSE;
                    click[0].mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
                    click[1].mi.dwFlags = MOUSEEVENTF_LEFTUP;
                    SendInput(2, click, sizeof(INPUT));
                    QTest::qWait(60);
                    SetCursorPos(previous.x, previous.y);
                }
                SetWindowPos(top, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            }
            surface.setFocus(Qt::OtherFocusReason);
            AllowSetForegroundWindow(static_cast<DWORD>(process.processId()));
            send({{"op","layout"}});
        }
        send({{"op",command}});
        const auto reply = next(event);
        if (command == "activate") {
            GUITHREADINFO info{};
            info.cbSize = sizeof(info);
            GetGUIThreadInfo(0, &info);
            qInfo() << "activate guest" << process.processId() << "host" << hwnd(host.winId())
                    << "surface" << hwnd(surface.winId()) << "parent after show" << GetParent(child)
                    << "foreground" << GetForegroundWindow() << "focus" << info.hwndFocus << "focus pid" << pidOf(info.hwndFocus) << "foreground process" << foregroundProcess();
        }
        return reply;
    }
    QJsonObject state() { return op("state", "state"); }
    bool finished() { return process.state() == QProcess::NotRunning || process.waitForFinished(5000); }
    // Scope all real keyboard input to the foreground thread of this test's guest.
    bool ownsFocus() const
    {
        GUITHREADINFO info{};
        info.cbSize = sizeof(info);
        return GetGUIThreadInfo(0, &info) && pidOf(info.hwndFocus) == static_cast<DWORD>(process.processId());
    }
    HWND standaloneWindow() const
    {
        struct Search { DWORD pid; HWND result; } search{static_cast<DWORD>(process.processId()), nullptr};
        EnumWindows([](HWND window, LPARAM data) -> BOOL {
            auto& search = *reinterpret_cast<Search*>(data);
            if (pidOf(window) == search.pid && IsWindowVisible(window) && !GetWindow(window, GW_OWNER) &&
                !(GetWindowLongPtrW(window, GWL_STYLE) & WS_CHILD) && GetWindowTextLengthW(window) > 0) {
                search.result = window;
                return FALSE;
            }
            return TRUE;
        }, reinterpret_cast<LPARAM>(&search));
        return search.result;
    }
    bool key(WORD vk, bool control = false)
    {
        if (!ownsFocus()) {
            qWarning() << "Keyboard input withheld; foreground" << foregroundProcess()
                       << "host PID" << GetCurrentProcessId() << "expected PID" << process.processId();
            return false;
        }
        QList<INPUT> events;
        const auto append = [&](WORD keyCode, DWORD flags) {
            INPUT item{}; item.type = INPUT_KEYBOARD; item.ki.wVk = keyCode; item.ki.dwFlags = flags;
            events.append(item);
        };
        if (control) append(VK_CONTROL, 0);
        append(vk, 0); append(vk, KEYEVENTF_KEYUP);
        if (control) append(VK_CONTROL, KEYEVENTF_KEYUP);
        const auto n = static_cast<UINT>(events.size());
        return SendInput(n, events.data(), sizeof(INPUT)) == n;
    }
    bool type(const QString& value)
    {
        if (!ownsFocus()) return false;
        QList<INPUT> events;
        for (QChar c : value) {
            INPUT item{}; item.type = INPUT_KEYBOARD; item.ki.wScan = c.unicode();
            item.ki.dwFlags = KEYEVENTF_UNICODE; events.append(item);
            item.ki.dwFlags |= KEYEVENTF_KEYUP; events.append(item);
        }
        const auto n = static_cast<UINT>(events.size());
        return SendInput(n, events.data(), sizeof(INPUT)) == n;
    }
};
}

class DeskGridTests : public QObject {
    Q_OBJECT
private slots:
    void executableContract()
    {
        const auto path = QDir::toNativeSeparators(program()).toStdWString();
        DWORD ignored = 0;
        QByteArray bytes(static_cast<qsizetype>(GetFileVersionInfoSizeW(path.c_str(), &ignored)), '\0');
        QVERIFY(!bytes.isEmpty());
        QVERIFY(GetFileVersionInfoW(path.c_str(), 0, static_cast<DWORD>(bytes.size()), bytes.data()));
        void* value = nullptr; UINT length = 0;
        QVERIFY(VerQueryValueW(bytes.data(), L"\\StringFileInfo\\040904b0\\DeskGridSession", &value, &length));
        QCOMPARE(QString::fromWCharArray(static_cast<const wchar_t*>(value)), "deskgrid.csrio/v1");
    }

    void rejectsWrongIdentityAndCanRetry()
    {
        Projects files;
        const auto reject = [&](const QString& path, const QString& uri, const QString& code, bool wrongParent = false) {
            Node node;
            QVERIFY2(node.start(path, uri), qPrintable(node.detail));
            node.attach(wrongParent ? QString::number(node.process.processId()) : QString::number(QCoreApplication::applicationPid()));
            const auto result = node.next("error");
            QCOMPARE(result.value("code").toString(), code);
            QVERIFY(!result.value("message").toString().isEmpty());
            qInfo().noquote() << result;
            QVERIFY(node.finished());
            QCOMPARE(node.process.exitCode(), 2);
        };
        reject(files.a, locator(files.b, "reg-status", "field-ready"), "project_mismatch");
        reject(files.a, locator(files.a, "reg-control", "field-ready"), "object_not_found");
        reject(files.a, locator(files.a, "reg-status", "READY"), "object_not_found");
        reject(files.a, locator(files.a, "missing-register"), "object_not_found");
        reject(files.a, "{\"uri\":42}", "invalid_locator");
        reject(files.a + ".missing", {}, "project_not_found");
        reject(files.a, {}, "invalid_parent", true);
        const auto duplicate = files.directory.filePath("duplicate/project.yaml");
        QVERIFY(QDir().mkpath(QFileInfo(duplicate).absolutePath()));
        QFile source(files.a), dest(duplicate);
        QVERIFY(source.open(QIODevice::ReadOnly));
        QVERIFY(dest.open(QIODevice::WriteOnly));
        QVERIFY(dest.write(source.readAll().replace("id: field-enable", "id: field-ready")) > 0);
        dest.close();
        source.close();
        reject(duplicate, locator(duplicate, "reg-status", "field-ready"), "ambiguous_identity");
        for (const auto& location : {QString{}, QStringLiteral("{}")}) {
            Node retry;
            QVERIFY(retry.start(files.a, location));
            QVERIFY2(retry.ready(), qPrintable(retry.detail));
            QCOMPARE(retry.op("activate","activated").value("workspaceId").toString(), "workspace-a");
            QVERIFY(!retry.op("close", "closed").isEmpty());
            QVERIFY(retry.finished());
        }
    }

    void reopensCrashedNodeDraft_data()
    {
        QTest::addColumn<bool>("identified");
        QTest::newRow("stable-node-id") << true;
        QTest::newRow("legacy-host-target") << false;
    }

    void reopensCrashedNodeDraft()
    {
        QFETCH(bool, identified);
        Projects files;
        const auto location = locator(files.a, "reg-status", "field-ready");
        const QString owner = identified ? QStringLiteral("map/node-A") : QString{};
        {
            Node writer;
            QVERIFY2(writer.start(files.a, location), qPrintable(writer.detail));
            QVERIFY2(writer.ready(owner), qPrintable(writer.detail));
            QVERIFY(!writer.op("activate", "activated").isEmpty());
            QTRY_VERIFY(writer.ownsFocus());
            QVERIFY(writer.key(VK_DOWN));
            QTRY_COMPARE(writer.state().value("selectedId").toString(), QStringLiteral("field-error"));
            QVERIFY(writer.key(VK_UP));
            QTRY_COMPARE(writer.state().value("selectedId").toString(), QStringLiteral("field-ready"));
            QVERIFY(writer.key(VK_END));
            QVERIFY(writer.key(VK_F2));
            QTRY_VERIFY(writer.state().value("activeEditor").toBool());
            QVERIFY(writer.key('A', true));
            QVERIFY(writer.type("RECOVER_NODE"));
            QVERIFY(writer.state().value("activeEditor").toBool());
            QVERIFY(writer.key(VK_RETURN));
            QTRY_VERIFY(writer.state().value("dirty").toBool());
            const QDir drafts(QFileInfo(files.a).absoluteDir().filePath(".regmap-workbench"));
            QTRY_COMPARE_WITH_TIMEOUT(drafts.entryList({"*.meta.json"}, QDir::Files).size(), 1, 6000);
            writer.process.kill();
            QVERIFY(writer.finished());
        }
        {
            Node other;
            const auto otherLocation = identified ? location : locator(files.a, "reg-control");
            QVERIFY2(other.start(files.a, otherLocation), qPrintable(other.detail));
            QVERIFY2(other.ready(identified ? QStringLiteral("map/node-B") : QString{}), qPrintable(other.detail));
            QVERIFY(!other.op("activate", "activated").isEmpty());
            QVERIFY2(!other.op("close", "closed").isEmpty(), qPrintable(other.detail));
            QVERIFY(other.finished());
        }
        Node reopened;
        QVERIFY2(reopened.start(files.a, location), qPrintable(reopened.detail));
        QVERIFY2(reopened.ready(owner), qPrintable(reopened.detail));
        QVERIFY(!reopened.op("activate", "activated").isEmpty());
        QTRY_COMPARE(reopened.state().value("modal").toString(), QStringLiteral("Recovery Draft Found"));
        QVERIFY(reopened.key(VK_ESCAPE));
        QTRY_VERIFY(reopened.state().value("modal").toString().isEmpty());
        QVERIFY(!reopened.op("close", "closed").isEmpty());
        QVERIFY(reopened.finished());
    }

    void editsAndResumesIndependentNodes()
    {
        Projects files;
        Node a, b;
        QVERIFY2(a.start(files.a, locator(files.a, "reg-status", "field-ready")), qPrintable(a.detail));
        QVERIFY2(a.ready(), qPrintable(a.detail));
        QVERIFY2(b.start(files.b, locator(files.b, "reg-control")), qPrintable(b.detail));
        QVERIFY2(b.ready(), qPrintable(b.detail));
        QVERIFY(a.process.processId() != b.process.processId());
        const auto first = a.op("activate","activated");
        QCOMPARE(first.value("selectedId").toString(), "field-ready");
        QCOMPARE(first.value("workspaceId").toString(), "workspace-a");
        QTRY_VERIFY(a.ownsFocus());
        QVERIFY(a.key(VK_DOWN));
        QTRY_COMPARE(a.state().value("selectedId").toString(), "field-error");
        QVERIFY(a.key(VK_UP));
        QTRY_COMPARE(a.state().value("selectedId").toString(), "field-ready");
        // End selects the actual field Description cell and F2 opens its delegate.
        QVERIFY(a.key(VK_END));
        QVERIFY(a.key(VK_F2));
        QTRY_VERIFY(a.state().value("activeEditor").toBool());
        QVERIFY(a.key('A', true));
        QVERIFY(a.type("pending field 属性"));
        QTest::qWait(50);
        const auto before = a.state();
        qInfo() << "field draft before suspend" << before;
        QVERIFY(!before.value("dirty").toBool());
#ifdef REGMAP_CLI_EXECUTABLE
        QProcess cli;
        cli.start(QStringLiteral(REGMAP_CLI_EXECUTABLE),
                  {"--json", "gui", files.a, "--session", QString::number(a.process.processId())});
        QVERIFY(cli.waitForFinished(5000));
        const auto reply = QJsonDocument::fromJson(cli.readAllStandardOutput()).object();
        QVERIFY2(reply.value("ok").toBool(), qPrintable(QString::fromUtf8(QJsonDocument(reply).toJson())));
        QVERIFY(reply.value("result").toObject().value("active_editor").toBool());
#endif
        const auto hidden = a.op("suspend", "suspended");
        QVERIFY(!IsWindowVisible(a.child));
        QCOMPARE(hidden.value("selectedId"), first.value("selectedId"));
        const auto other = b.op("activate", "activated");
        QCOMPARE(other.value("selectedId").toString(), "reg-control");
        QCOMPARE(other.value("workspaceId").toString(), "workspace-b");
        QVERIFY(!other.value("dirty").toBool());
        QVERIFY(b.key(VK_HOME));
        QVERIFY(b.key(VK_F2));
        QTRY_VERIFY(b.state().value("activeEditor").toBool());
        QVERIFY(b.key('A', true));
        QVERIFY(b.type("CONTROL_B"));
        QVERIFY(b.key(VK_RETURN));
        QTRY_VERIFY(b.state().value("dirty").toBool());
        QVERIFY(b.key('S', true));
        QTRY_COMPARE(registerName(files.b, "reg-control"), "CONTROL_B");
        QCOMPARE(registerName(files.a, "reg-control"), "CONTROL");
        b.op("suspend","suspended");
        const auto resumed = a.op("activate","activated");
        qInfo() << "resumed field draft" << resumed;
        QCOMPARE(resumed.value("selectedId"), first.value("selectedId"));
        QCOMPARE(resumed.value("scroll"), before.value("scroll"));
        QVERIFY(resumed.value("activeEditor").toBool());
        QVERIFY(!resumed.value("dirty").toBool());
        QTRY_VERIFY(a.ownsFocus());
        QVERIFY(a.key(VK_RETURN));
        QTRY_VERIFY(a.state().value("dirty").toBool());
        QCOMPARE(fieldProperty(files.a, "field-ready", true), "Hardware is ready.");
        QVERIFY(a.key('Z', true));
        QTRY_VERIFY(!a.state().value("dirty").toBool());
        QVERIFY(a.key('Y', true));
        QTRY_VERIFY(a.state().value("dirty").toBool());
        a.send({{"op","close"}});
        QTRY_VERIFY(!a.state().value("modal").toString().isEmpty());
        const auto hiddenDialog = a.op("suspend", "suspended").value("modal");
        QVERIFY(!hiddenDialog.toString().isEmpty());
        QCOMPARE(a.op("activate", "activated").value("modal"), hiddenDialog);
        QTRY_VERIFY(a.ownsFocus());
        QVERIFY(a.key(VK_ESCAPE));
        QVERIFY2(!a.next("closeCanceled").isEmpty(), qPrintable(a.detail));
        QVERIFY(a.state().value("dirty").toBool());
        QVERIFY(a.key('S', true));
        QTRY_COMPARE(fieldProperty(files.a, "field-ready", true), "pending field 属性");
        QCOMPARE(fieldProperty(files.a, "field-enable"), "READY");
        QCOMPARE(fieldProperty(files.a, "field-enable", true), "Enables the block.");
        QCOMPARE(fieldProperty(files.b, "field-ready", true), "Hardware is ready.");
        QVERIFY(!b.state().value("dirty").toBool());
        a.host.resize(870, 570);
        QTest::qWait(50);
        a.send({{"op","layout"}});
        const auto fits = [&] {
            RECT parent{}, child{};
            return GetClientRect(hwnd(a.surface.winId()), &parent) && GetWindowRect(a.child, &child) &&
                parent.right == child.right-child.left && parent.bottom == child.bottom-child.top;
        };
        QTRY_VERIFY(fits());
        if (const auto evidence = qEnvironmentVariable("CSRIO_TEST_EVIDENCE"); !evidence.isEmpty()) {
            QDir().mkpath(evidence);
            QVERIFY(a.surface.screen()->grabWindow(a.surface.winId()).save(evidence + "/attached-workbench.png"));
            QVERIFY(QFile::copy(files.a, evidence + "/edited-project.yaml"));
        }
        QVERIFY(!b.op("release","released").isEmpty());
        QVERIFY(b.finished());
        QVERIFY(!a.op("close","closed").isEmpty());
        QVERIFY(a.finished());
    }

    void preservesEditsWhenHostLeaves_data()
    {
        QTest::addColumn<bool>("explicitRelease");
        QTest::addColumn<bool>("destroySurface");
        QTest::newRow("release-and-cancel") << true << false;
        QTest::newRow("socket-disconnect") << false << false;
        QTest::newRow("host-window-destroyed") << false << true;
    }
    void preservesEditsWhenHostLeaves()
    {
        QFETCH(bool, explicitRelease);
        QFETCH(bool, destroySurface);
        Projects files;
        Node node;
        QUrl uri("regmap://project");
        QUrlQuery query;
        query.addQueryItem("file", files.a);
        query.addQueryItem("object", "field-ready");
        uri.setQuery(query);
        const auto json = QJsonDocument(QJsonObject{{"uri", uri.toString(QUrl::FullyEncoded)}}).toJson(QJsonDocument::Compact);
        QVERIFY2(node.start(files.a, QString::fromUtf8(json)), qPrintable(node.detail));
        QVERIFY2(node.ready(), qPrintable(node.detail));
        QCOMPARE(node.op("activate", "activated").value("selectedId").toString(), "field-ready");
        QTRY_VERIFY(node.ownsFocus());
        QVERIFY(node.key(VK_END));
        QVERIFY(node.key(VK_F2));
        QTRY_VERIFY(node.state().value("activeEditor").toBool());
        QVERIFY(node.key('A', true));
        QVERIFY(node.type("survives leaving DeskGrid"));
        QTest::qWait(60);
        const auto formerSurface = hwnd(node.surface.winId());
        if (explicitRelease) {
            QVERIFY(node.key(VK_RETURN));
            QTRY_VERIFY(node.state().value("dirty").toBool());
            QVERIFY(!node.op("release", "released").isEmpty());
        } else {
            QVERIFY(!node.op("suspend", "suspended").isEmpty());
            if (destroySurface) node.host.windowHandle()->destroy();
            node.peer->abort();
        }
        QTRY_VERIFY2(node.standaloneWindow(), qPrintable(QStringLiteral("process=%1 exit=%2 childAlive=%3 %4")
            .arg(node.process.state()).arg(node.process.exitCode()).arg(IsWindow(node.child))
            .arg(QString::fromUtf8(node.process.readAll()))));
        const auto detached = node.standaloneWindow();
        QVERIFY(!IsChild(formerSurface, detached));
        qInfo() << "detached editable window" << detached << "pid" << node.process.processId();
        if (explicitRelease) {
            QTRY_VERIFY(!IsWindowEnabled(detached));
            QTRY_VERIFY(node.ownsFocus());
            QVERIFY(node.key(VK_ESCAPE));
            QTRY_VERIFY(IsWindowEnabled(detached));
        }
        SetForegroundWindow(detached);
        QTRY_VERIFY(node.ownsFocus());
        QCOMPARE(fieldProperty(files.a, "field-ready", true), "Hardware is ready.");
        QVERIFY(node.key('S', true));
        QTRY_VERIFY2(fieldProperty(files.a, "field-ready", true) == "survives leaving DeskGrid",
                     qPrintable(QString::fromUtf8(node.process.readAll())));
        PostMessageW(detached, WM_CLOSE, 0, 0);
        QVERIFY(node.finished());
    }
};
QTEST_MAIN(DeskGridTests)
#include "deskgrid_session_tests.moc"
