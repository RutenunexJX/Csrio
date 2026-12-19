#include "application_identity.hpp"
#include "main_window.hpp"
#include "project_controller.hpp"
#include "regmap/core/project.hpp"
#include "startup_options.hpp"

#include <QAction>
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QMap>
#include <QMenu>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <algorithm>

class IdentityTests final : public QObject {
    Q_OBJECT
    QTemporaryDir profile_;

    static bool backUp(ProjectController& editor, const std::string& name)
    {
        return editor.editWorkspace("Rename workspace", [&](regmap::Workspace& workspace) {
            workspace.name = name;
        }) && QMetaObject::invokeMethod(&editor, "writeRecoveryDraft", Qt::DirectConnection);
    }

    static QMap<QString, QByteArray> recoveryContents(const QTemporaryDir& project)
    {
        QMap<QString, QByteArray> files;
        const QDir directory(project.filePath(".regmap-workbench"));
        for (const QString& name : directory.entryList({"*.yaml", "*.base.json", "*.meta.json"}, QDir::Files)) {
            QFile file(directory.filePath(name));
            if (!file.open(QIODevice::ReadOnly)) return {};
            files.insert(name, file.readAll());
        }
        return files;
    }

private slots:
    void initTestCase()
    {
        QVERIFY(profile_.isValid());
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, profile_.path());
    }

    void keepsLegacyPreferencesAndRecentProjects()
    {
        QTemporaryDir project;
        QVERIFY(project.isValid());
        const QString manifest = project.filePath("legacy.regmap.yaml");
        ProjectController creator;
        QVERIFY(creator.createProject(manifest));

        QSettings legacy(QSettings::IniFormat, QSettings::UserScope,
                         "RegMapWorkbench", "Register Map Workbench");
        legacy.setValue("projects/recent", QStringList{manifest});
        legacy.setValue("ui/v1/showAdvancedFieldColumns", true);
        legacy.setValue("ui/v2/theme", "dark");
        legacy.sync();
        QCOMPARE(legacy.status(), QSettings::NoError);

        QCoreApplication::setApplicationName("Csrio");
        regmap::workbench::configureApplicationIdentity();
        QCOMPARE(QGuiApplication::applicationDisplayName(), QString("Csrio"));
        QSettings current;
        QCOMPARE(current.fileName(), legacy.fileName());
        QCOMPARE(current.value("ui/v2/theme").toString(), QString("dark"));
        QCOMPARE(current.value("projects/recent").toStringList(), QStringList{manifest});

        {
            MainWindow window;
            QCOMPARE(window.windowTitle(), QStringLiteral("Untitled[*] — Csrio"));
            auto* advanced = window.findChild<QAction*>("showAdvancedFieldsAction");
            QVERIFY(advanced != nullptr);
            QVERIFY(advanced->isChecked());
            auto* recent = window.findChild<QMenu*>("recentProjectsMenu");
            QVERIFY(recent != nullptr);
            bool found = false;
            for (auto* action : recent->actions())
                if (action->objectName() == "recentProjectAction" && action->data().toString() == manifest)
                    found = true;
            QVERIFY(found);
            advanced->setChecked(false);
            QVERIFY(window.close());
        }
        legacy.sync();
        QVERIFY(!legacy.value("ui/v1/showAdvancedFieldColumns").toBool());
        QCOMPARE(legacy.value("projects/recent").toStringList(), QStringList{manifest});
    }

    void usesCsrioInStartupHelp()
    {
        regmap::workbench::configureApplicationIdentity();
        const auto usage = regmap::workbench::startupUsage();
        QVERIFY(usage.startsWith("Csrio\n"));
        QVERIFY(usage.contains("Csrio --project"));
        QVERIFY(!usage.contains("RegMapWorkbench"));
        QVERIFY(!usage.contains("Register Map Workbench"));
    }

    void resumesBackupsAfterDeferredDraft_data()
    {
        QTest::addColumn<bool>("keepCurrent");
        QTest::addColumn<int>("delay");
        QTest::newRow("early-discard") << false << 0;
        QTest::newRow("late-discard") << false << 1650;
        QTest::newRow("resolve-to-current") << true << 1650;
    }

    void resumesBackupsAfterDeferredDraft()
    {
        QFETCH(bool, keepCurrent);
        QFETCH(int, delay);
        QTemporaryDir project;
        QVERIFY(project.isValid());
        const auto manifest = project.filePath("resume.regmap.yaml");
        {
            ProjectController writer;
            QVERIFY(writer.createProject(manifest));
            QVERIFY(backUp(writer, "EarlierName"));
        }
        const auto earlier = recoveryContents(project);
        QCOMPARE(earlier.size(), 3);
        {
            ProjectController editor;
            QVERIFY(editor.openProject(manifest));
            editor.deferRecoveryDraft();
            QVERIFY(editor.editWorkspace("New name", [](auto& ws) { ws.name = "CurrentEdit"; }));
            QTest::qWait(delay);
            QCOMPARE(recoveryContents(project), earlier);
            const auto depth = editor.undoDepth();
            if (keepCurrent) {
                const auto info = editor.recoveryDraftInfo(true);
                QVERIFY(info && info->mergeBaseAvailable && info->conflictCount == 1);
                QVERIFY(editor.restoreRecoveryDraft(regmap::MergePreference::disk, info->revision));
            } else {
                QVERIFY(editor.discardRecoveryDraft());
            }
            QVERIFY(!editor.recoveryDraftDeferred());
            QTRY_VERIFY_WITH_TIMEOUT(recoveryContents(project).value("resume.regmap.yaml.autosave.yaml")
                .contains("CurrentEdit"), 4500);
            QCOMPARE(recoveryContents(project).size(), 3);
            QVERIFY(editor.isDirty());
            QCOMPARE(editor.undoDepth(), depth);
        }
        ProjectController reopened;
        QVERIFY(reopened.openProject(manifest));
        QVERIFY(reopened.workspace()->name != "CurrentEdit");
        const auto info = reopened.recoveryDraftInfo(true);
        QVERIFY(info && info->mergeBaseAvailable);
        QVERIFY(reopened.restoreRecoveryDraft());
        QCOMPARE(reopened.workspace()->name, std::string("CurrentEdit"));
    }

    void restoresExistingProjectLocalRecoveryDraft()
    {
        QTemporaryDir project;
        QVERIFY(project.isValid());
        const QString manifest = project.filePath("legacy.regmap.yaml");
        {
            QCoreApplication::setOrganizationName("RegMapWorkbench");
            QCoreApplication::setApplicationName("Register Map Workbench");
            ProjectController previous;
            QVERIFY(previous.createProject(manifest));
            QVERIFY(previous.editWorkspace("Legacy pending edit", [](regmap::Workspace& workspace) {
                workspace.name = "Pending legacy draft";
            }));
            QVERIFY(QMetaObject::invokeMethod(&previous, "writeRecoveryDraft", Qt::DirectConnection));
        }
        QVERIFY(QFile::exists(project.filePath(".regmap-workbench/legacy.regmap.yaml.autosave.yaml")));
        QVERIFY(QFile::exists(project.filePath(".regmap-workbench/legacy.regmap.yaml.autosave.base.json")));
        QVERIFY(QFile::exists(project.filePath(".regmap-workbench/legacy.regmap.yaml.autosave.meta.json")));
        QFile original(manifest);
        QVERIFY(original.open(QIODevice::ReadOnly));
        const QByteArray saved = original.readAll();
        original.close();

        regmap::workbench::configureApplicationIdentity();
        ProjectController current;
        QVERIFY(current.openProject(manifest));
        QVERIFY(current.recoveryDraftAvailable());
        QVERIFY(current.restoreRecoveryDraft());
        QCOMPARE(current.workspace()->name, std::string("Pending legacy draft"));
        QVERIFY(current.isDirty());
        QVERIFY(original.open(QIODevice::ReadOnly));
        QCOMPARE(original.readAll(), saved);
    }

    void isolatesDeskGridNodesFromStandaloneSaveAndDiscard()
    {
        QTemporaryDir project;
        const QString manifest = project.filePath("shared.regmap.yaml");
        const auto openNode = [&](ProjectController& node, const QString& owner) {
            return node.openProjectSnapshot(regmap::loadProjectSnapshot(manifest.toStdWString()), owner);
        };
        ProjectController standalone;
        QVERIFY(standalone.createProject(manifest));
        {
            ProjectController first, second;
            QVERIFY(openNode(first, "node:first"));
            QVERIFY(openNode(second, "node:second"));
            QVERIFY(backUp(first, "First node"));
            const auto firstFiles = recoveryContents(project);
            QCOMPARE(firstFiles.size(), 3);
            QVERIFY(backUp(second, "Second node"));
            const auto nodeFiles = recoveryContents(project);
            QCOMPARE(nodeFiles.size(), 6);
            QVERIFY(backUp(standalone, "Standalone"));
            QCOMPARE(recoveryContents(project).size(), 9);
            standalone.save();
            QVERIFY(!standalone.isDirty());
            QCOMPARE(recoveryContents(project), nodeFiles);
            QSignalSpy conflict(&first, &ProjectController::externalProjectSaveConflict);
            first.save();
            QCOMPARE(conflict.count(), 1);
            QVERIFY(first.isDirty());
            QVERIFY(second.isDirty());
            QCOMPARE(recoveryContents(project), nodeFiles);
        }
        ProjectController second, first;
        QVERIFY(openNode(second, "node:second"));
        QVERIFY(second.restoreRecoveryDraft());
        QCOMPARE(second.workspace()->name, std::string("Second node"));
        second.discardRecoveryDraft();
        QCOMPARE(recoveryContents(project).size(), 3);
        QVERIFY(openNode(first, "node:first"));
        const auto preview = first.recoveryDraftInfo(true);
        QVERIFY(preview && preview->mergeBaseAvailable && preview->projectChangedSinceDraft);
        QVERIFY(first.restoreRecoveryDraft(regmap::MergePreference::workbench, preview->revision));
        QCOMPARE(first.workspace()->name, std::string("First node"));
        QCOMPARE(regmap::openProject(manifest.toStdWString()).workspace->name, std::string("Standalone"));
        first.save();
        QVERIFY(!first.isDirty());
        QVERIFY(recoveryContents(project).isEmpty());
    }

    void protectsReplacedWorkbookUntilRetry_data()
    {
        QTest::addColumn<bool>("readOnly");
        QTest::newRow("read-only") << true;
        QTest::newRow("writable") << false;
    }

    void protectsReplacedWorkbookUntilRetry()
    {
        QFETCH(bool, readOnly);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        ProjectController editor;
        const auto manifest = dir.filePath("replace.regmap.yaml");
        QVERIFY(editor.createProject(manifest));
        QTRY_VERIFY_WITH_TIMEOUT(!editor.generationPending(), 15000);
        QVERIFY(editor.generatedArtifactIsCurrent(0));
        QFile workbook(dir.filePath("generated/register-map.xlsx"));
        QVERIFY(workbook.open(QIODevice::ReadOnly));
        const auto previous = workbook.readAll();
        workbook.close();
        QVERIFY(editor.editWorkspace("First edit", [](auto& ws) { ws.name = "FirstEdit"; }));
        editor.save();
        QTRY_VERIFY_WITH_TIMEOUT(!editor.generationPending(), 15000);
        QVERIFY(editor.generatedArtifactIsCurrent(0));
        QVERIFY(editor.editWorkspace("Second edit", [](auto& ws) { ws.name = "SecondEdit"; }));
        const auto permissions = workbook.permissions();
        QVERIFY(workbook.setPermissions(permissions | QFileDevice::WriteOwner));
        QVERIFY(workbook.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QCOMPARE(workbook.write(previous), previous.size());
        workbook.close();
        if (readOnly) QVERIFY(workbook.setPermissions(permissions));

        QSignalSpy status(&editor, &ProjectController::syncStatusChanged);
        QVERIFY(QMetaObject::invokeMethod(&editor, "refreshGeneratedFileState", Qt::DirectConnection));
        QVERIFY(!status.isEmpty());
        const auto notice = status.last().first().toString();
        QVERIFY(notice.contains("Save the project first"));
        QVERIFY(notice.contains("Retry outputs"));
        editor.save();
        QTRY_VERIFY_WITH_TIMEOUT(!editor.generationPending(), 15000);
        QVERIFY(!editor.isDirty());
        QVERIFY(!editor.generatedArtifactIsCurrent(0));
        QVERIFY(std::ranges::any_of(editor.diagnostics(), [](const auto& d) { return d.code == "RM4000"; }));
        QVERIFY(workbook.open(QIODevice::ReadOnly));
        QCOMPARE(workbook.readAll(), previous);
        workbook.close();
        const auto saved = regmap::openProject(manifest.toStdWString());
        QVERIFY(saved.workspace && saved.workspace->name == "SecondEdit");
        editor.generateNow();
        QTRY_VERIFY_WITH_TIMEOUT(!editor.generationPending(), 15000);
        QVERIFY(editor.generatedArtifactIsCurrent(0));
    }

    void distinguishesRecoveryFilesByProject_data()
    {
        QTest::addColumn<QString>("first");
        QTest::addColumn<QString>("second");
        QTest::addColumn<bool>("secondary");
        QTest::newRow("micro-mu") << QString("µs") << QString("μs") << false;
        QTest::newRow("kelvin") << QString("K") << QString("K") << false;
        QTest::newRow("sigma") << QString("σ") << QString("ς") << false;
        QTest::newRow("separate") << QString("A") << QString("B") << false;
        QTest::newRow("secondary-micro-mu") << QString("µs") << QString("μs") << true;
    }

    void distinguishesRecoveryFilesByProject()
    {
        QFETCH(QString, first);
        QFETCH(QString, second);
        QFETCH(bool, secondary);
        QTemporaryDir dir;
        const auto a = dir.filePath(first + ".regmap.yaml");
        const auto b = dir.filePath(second + ".regmap.yaml");
        QByteArray original;
        {
            ProjectController writer, primary;
            QVERIFY(writer.createProject(b));
            QFile source(b);
            QVERIFY(source.open(QIODevice::ReadOnly));
            original = source.readAll();
            source.close();
            QFile copy(a);
            QVERIFY(copy.open(QIODevice::WriteOnly | QIODevice::NewOnly));
            QCOMPARE(copy.write(original), original.size());
            copy.close();
            if (secondary) {
                QVERIFY(primary.openProject(b));
                QVERIFY(backUp(primary, "Primary"));
            }
            QVERIFY(backUp(writer, "Private changes in B"));
            if (secondary) primary.discardRecoveryDraft();
        }
        const auto draft = recoveryContents(dir);
        QCOMPARE(draft.size(), 3);
        QCOMPARE(draft.firstKey().contains(".session-"), secondary);
        {
            ProjectController other;
            QVERIFY(other.openProject(a));
            QVERIFY(!other.recoveryDraftInfo(true));
            QVERIFY(!other.restoreRecoveryDraft());
            other.discardRecoveryDraft();
            QCOMPARE(recoveryContents(dir), draft);
            QFile check(a);
            QVERIFY(check.open(QIODevice::ReadOnly));
            QCOMPARE(check.readAll(), original);
        }
        ProjectController reopened;
        QVERIFY(reopened.openProject(b));
        QVERIFY(reopened.restoreRecoveryDraft());
        QCOMPARE(reopened.workspace()->name, std::string("Private changes in B"));
        QVERIFY(reopened.isDirty());
    }

#ifdef Q_OS_WIN
    void recoversWithDifferentCaseOnTheSameVolume()
    {
        QTemporaryDir dir;
        const auto path = dir.filePath("MixedCase.regmap.yaml");
        const auto alias = dir.filePath("mixedcase.REGMAP.yaml");
        {
            ProjectController writer;
            QVERIFY(writer.createProject(path));
            if (!QFileInfo::exists(alias)) QSKIP("The temporary directory is case-sensitive");
            QVERIFY(backUp(writer, "Same file"));
        }
        ProjectController reader;
        QVERIFY(reader.openProject(alias));
        QVERIFY(reader.restoreRecoveryDraft());
        QCOMPARE(reader.workspace()->name, std::string("Same file"));
    }
#endif

    void opensDistinctProjectPaths_data()
    {
        QTest::addColumn<QString>("first");
        QTest::addColumn<QString>("second");
        QTest::newRow("micro-mu") << QString("µs") << QString("μs");
        QTest::newRow("kelvin") << QString("K") << QString("K");
        QTest::newRow("sigma") << QString("σ") << QString("ς");
        QTest::newRow("distinct") << QString("A") << QString("B");
    }

    void opensDistinctProjectPaths()
    {
        QFETCH(QString, first);
        QFETCH(QString, second);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto a = dir.filePath(first + ".regmap.yaml");
        const auto b = dir.filePath(second + ".regmap.yaml");
        {
            ProjectController writer;
            QVERIFY(writer.createProject(a));
            QFile source(a);
            QVERIFY(source.open(QIODevice::ReadOnly));
            auto bytes = source.readAll();
            bytes.replace(QByteArray::fromStdString(writer.workspace()->id), "other-workspace");
            QFile copy(b);
            QVERIFY(copy.open(QIODevice::WriteOnly | QIODevice::NewOnly));
            QCOMPARE(copy.write(bytes), bytes.size());
        }
        MainWindow window;
        QVERIFY(window.openProjectPath(a, false));
        QVERIFY(window.currentWorkspaceForSuite(a));
#ifdef Q_OS_WIN
        const auto alias = dir.filePath(first + ".REGMAP.YAML");
        if (QFile::exists(alias)) QVERIFY(window.currentWorkspaceForSuite(alias));
#endif
        QVERIFY(!window.currentWorkspaceForSuite(b));
        QVERIFY(window.openProjectForSuite(b, {}));
        QVERIFY(!window.currentWorkspaceForSuite(a));
        QVERIFY(window.currentWorkspaceForSuite(b));
        QCOMPARE(window.currentWorkspaceForSuite(b)->id, std::string("other-workspace"));
    }

    void recoversUnclaimedConcurrentDraftAfterPrimaryIsDiscarded_data()
    {
        QTest::addColumn<QString>("newer");
        QTest::newRow("no-primary-draft") << QString{};
        QTest::newRow("unchanged-primary-draft") << QStringLiteral("unchanged");
        QTest::newRow("invalid-primary-draft") << QStringLiteral("invalid");
    }

    void recoversUnclaimedConcurrentDraftAfterPrimaryIsDiscarded()
    {
        QFETCH(QString, newer);
        QTemporaryDir project;
        const QString manifest = project.filePath("shared.regmap.yaml");
        {
            ProjectController primary, secondary, observer;
            QVERIFY(primary.createProject(manifest));
            QVERIFY(secondary.openProject(manifest));
            QVERIFY(backUp(primary, "Primary editor"));
            QVERIFY(backUp(secondary, "Secondary editor"));
            const auto files = recoveryContents(project);
            QCOMPARE(files.size(), 6);
            QVERIFY(observer.openProject(manifest));
            QVERIFY(!observer.recoveryDraftAvailable());
            observer.discardRecoveryDraft();
            QCOMPARE(recoveryContents(project), files);
            QVERIFY(!primary.openProject(project.filePath("missing.regmap.yaml"), true));
            QCOMPARE(recoveryContents(project), files);
            QVERIFY(primary.createProject(project.filePath("other.regmap.yaml"), true));
            QCOMPARE(recoveryContents(project).size(), 3);
        }
        if (!newer.isEmpty()) {
            QFile original(manifest);
            QVERIFY(original.open(QIODevice::ReadOnly));
            QFile primaryDraft(project.filePath(".regmap-workbench/shared.regmap.yaml.autosave.yaml"));
            QVERIFY(primaryDraft.open(QIODevice::WriteOnly));
            const auto content = newer == "invalid" ? QByteArray("invalid: [") : original.readAll();
            QCOMPARE(primaryDraft.write(content), content.size());
            QVERIFY(primaryDraft.flush());
            QVERIFY(primaryDraft.setFileTime(QDateTime::currentDateTimeUtc().addSecs(60), QFileDevice::FileModificationTime));
        }
        ProjectController reopened;
        QVERIFY(reopened.openProject(manifest));
        QVERIFY(reopened.restoreRecoveryDraft());
        QCOMPARE(reopened.workspace()->name, std::string("Secondary editor"));
        reopened.save();
        QVERIFY(!reopened.isDirty());
        QCOMPARE(recoveryContents(project).size(), newer.isEmpty() ? 0 : 1);
    }
};

QTEST_MAIN(IdentityTests)
#include "identity_tests.moc"
