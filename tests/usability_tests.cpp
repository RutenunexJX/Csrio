#include "main_window.hpp"
#include "project_controller.hpp"
#include "regmap/core/serialization.hpp"
#include "workbench_theme.hpp"
#include "workspace_inspection.hpp"
#include <QAbstractAnimation>
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QCryptographicHash>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QPushButton>
#include <QScrollBar>
#include <QSettings>
#include <QSplitter>
#include <QTabWidget>
#include <QTableView>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include "register_handbook.hpp"
#include <QAbstractButton>
#include <algorithm>
#include <array>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace {
QString makeProject(const QString& directory)
{
    const QString path = directory + "/project.regmap.yaml";
    ProjectController creator;
    if (!creator.createProject(path)) return {};
    if (!creator.editWorkspace("Fixture", [](regmap::Workspace& workspace) {
            workspace.name = "Usability fixture";
            regmap::AddressSpace page;
            page.id = "page"; page.name = "Main"; page.addressWidth = 32;
            for (int b = 0; b < 2; ++b) {
                regmap::RegisterBlock block;
                block.id = "block-" + std::to_string(b);
                block.name = "Block_" + std::to_string(b);
                block.baseAddress = static_cast<std::uint64_t>(b) * 0x1000;
                block.size = 0x1000;
                for (int i = 0; i < 30; ++i) {
                    const int number = b * 30 + i;
                    regmap::Register reg;
                    reg.id = "reg-" + std::to_string(number);
                    reg.name = "REG_" + std::to_string(number);
                    reg.offset = static_cast<std::uint64_t>(i) * 4;
                    reg.width = 32;
                    reg.type = i == 0 ? regmap::FieldType::structure : regmap::FieldType::unsignedInteger;
                    reg.description = "Saved description";
                    reg.resetValue = regmap::UnsignedValue(0);
                    if (i == 0) {
                        regmap::Field field;
                        field.id = "field-" + std::to_string(number); field.name = "ENABLE";
                        field.type = regmap::FieldType::boolean;
                        reg.fields.push_back(field);
                    }
                    block.registers.push_back(reg);
                }
                page.blocks.push_back(block);
            }
            workspace.addressSpaces = {page};
        })) return {};
    creator.save();
    return creator.isDirty() || creator.hasProjectErrors() ? QString{} : path;
}
QByteArray bytes(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    return file.readAll();
}
int column(QTableView* table, const QString& name)
{
    for (int i = 0; i < table->model()->columnCount(); ++i)
        if (table->model()->headerData(i, Qt::Horizontal).toString() == name) return i;
    return -1;
}
}

class UsabilityTests : public QObject {
    Q_OBJECT
    QTemporaryDir settings_;
private slots:
    void initTestCase()
    {
        QVERIFY(settings_.isValid());
        QCoreApplication::setOrganizationName("RegMapUsabilityTests");
        QCoreApplication::setApplicationName("RegMapUsabilityTests");
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings_.path());
        WorkbenchTheme::apply(*qApp, WorkbenchTheme::Mode::light);
    }
    void init() {
        QSettings{}.clear();
    }
    void recoversInsertionsBetweenReorderedPages_data()
    {
        QTest::addColumn<QByteArray>("base");
        QTest::addColumn<QByteArray>("draft");
        QTest::addColumn<QByteArray>("disk");
        QTest::addColumn<QByteArray>("expected");
        QTest::addColumn<bool>("preferDisk");
        const auto scenario = [](const char* label, QByteArray base, QByteArray draft,
                                 QByteArray disk, QByteArray expected) {
            for (const bool preferDisk : {false, true})
                QTest::addRow("%s-%s", label, preferDisk ? "disk" : "draft")
                    << base << draft << disk << expected << preferDisk;
        };
        scenario("single", "ABC", "CAB", "AXBC", "CAXB");
        scenario("reversed", "ABC", "AXBC", "CAB", "CAXB");
        scenario("run", "ABC", "CAB", "AXYBC", "CAXYB");
        scenario("two-gaps", "ABCD", "CDAB", "AXBCYD", "CYDAXB");
        scenario("later-gap", "ABCD", "CDAB", "ABCYD", "CYDAB");
        scenario("no-reorder", "ABCD", "ABCD", "AXBCYD", "AXBCYD");
    }

    void recoversInsertionsBetweenReorderedPages()
    {
        QFETCH(QByteArray, base);
        QFETCH(QByteArray, draft);
        QFETCH(QByteArray, disk);
        QFETCH(QByteArray, expected);
        QFETCH(bool, preferDisk);
        const auto setPages = [&](auto& workspace, const QByteArray& names) {
            workspace.addressSpaces.clear();
            for (const char name : names) {
                regmap::AddressSpace page;
                page.id = preferDisk && name == 'A' ? 'Z' : name;
                page.name = name;
                page.baseAddress = static_cast<std::uint64_t>(name - 'A') * 0x1000;
                workspace.addressSpaces.push_back(page);
            }
        };
        QTemporaryDir directory;
        const auto path = directory.filePath("pages.regmap.yaml");
        {
            ProjectController author;
            QVERIFY(author.createProject(path));
            QVERIFY(author.editWorkspace("Base", [&](auto& ws) { setPages(ws, base); }));
            author.save();
            author.finishPendingWorkbookSave();
            QVERIFY(!author.isDirty());
            auto external = *author.workspace();
            QVERIFY(author.editWorkspace("Draft", [&](auto& ws) {
                setPages(ws, draft);
                ws.addressSpaces.front().description = "From draft";
            }));
            QVERIFY(QMetaObject::invokeMethod(&author, "writeRecoveryDraft", Qt::DirectConnection));
            setPages(external, disk);
            QVERIFY(regmap::saveProjectFile(*author.manifest(), external).empty());
        }
        const auto original = bytes(path);
        ProjectController reader;
        QVERIFY(reader.openProject(path));
        const auto names = [&] {
            QByteArray result;
            for (const auto& page : reader.workspace()->addressSpaces)
                result += QByteArray::fromStdString(page.name);
            return result;
        };
        const auto preview = reader.recoveryDraftInfo(true);
        QVERIFY(preview && preview->mergeBaseAvailable && !preview->mergeBlocked);
        QCOMPARE(preview->conflictCount, std::size_t{0});
        const auto choice = preferDisk ? regmap::MergePreference::disk : regmap::MergePreference::workbench;
        QVERIFY(reader.restoreRecoveryDraft(choice, preview->revision));
        QCOMPARE(names(), expected);
        const auto edited = expected.indexOf(draft.front());
        QVERIFY(edited >= 0);
        QCOMPARE(reader.workspace()->addressSpaces[static_cast<std::size_t>(edited)].description,
                 std::string("From draft"));
        QVERIFY(reader.isDirty() && reader.canUndo());
        reader.undo();
        QCOMPARE(names(), disk);
        QCOMPARE(bytes(path), original);
    }

    void verifiesWorkspaceChrome()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("test.regmap.yaml");
        ProjectController creator;
        QVERIFY(creator.createProject(path));
        QVERIFY(creator.editWorkspace("Populate navigation", [](regmap::Workspace& workspace) {
            workspace.name = "test";
            constexpr std::array names{"MAIN", "NEW_PAGE", "NEW_PAGE_2"};
            for (std::size_t i = 0; i < names.size(); ++i) {
                regmap::AddressSpace page;
                page.id = "page-" + std::to_string(i);
                page.name = names[i];
                page.baseAddress = static_cast<std::uint64_t>(i) * 0x10000;
                page.addressWidth = 32;
                if (i == 2) {
                    for (int b = 0; b < 2; ++b) {
                        regmap::RegisterBlock block;
                        block.id = "block-" + std::to_string(b);
                        block.name = b ? "NEW_BLOCK_2" : "NEW_BLOCK";
                        block.baseAddress = static_cast<std::uint64_t>(b) * 0x1000;
                        block.size = 0x1000;
                        page.blocks.push_back(block);
                    }
                }
                workspace.addressSpaces.push_back(page);
            }
        }));
        creator.save();
        QVERIFY(!creator.isDirty());
        MainWindow window;
        window.resize(1440, 900);
        window.show();
        auto* header = window.findChild<QWidget*>("workspaceHeader");
        auto* theme = header ? header->findChild<QToolButton*>("themeButton") : nullptr;
        auto* search = window.findChild<QWidget*>("windowSearch");
        auto* doc = window.findChild<QLabel*>("workspaceDocument");
        auto* book = window.findChild<RegisterHandbook*>();
        auto* controller = window.findChild<ProjectController*>();
        QVERIFY(header && theme && search && doc && book && controller);
        QTRY_COMPARE(doc->accessibleName(), QString("Untitled"));
        QVERIFY(window.openProjectPath(path));
        QTRY_COMPARE(doc->accessibleName(), QString("test"));
        QCOMPARE(QFileInfo(doc->toolTip()), QFileInfo(path));
        QVERIFY(window.findChildren<QMenuBar*>().isEmpty());
        auto* brand = header->findChild<QLabel*>("workspaceBrand");
        auto* undo = window.findChild<QAction*>("undoAction");
        auto* redo = window.findChild<QAction*>("redoAction");
        QVERIFY(brand && undo && redo);
        QVERIFY(!header->findChild<QToolBar*>("workbenchHistoryToolBar"));
        for (auto* button : header->findChildren<QToolButton*>()) {
            QVERIFY(button->defaultAction() != undo && button->defaultAction() != redo);
        }
        QCOMPARE(undo->shortcut(), QKeySequence(Qt::CTRL | Qt::Key_Z));
        QCOMPARE(redo->shortcut(), QKeySequence(Qt::CTRL | Qt::Key_Y));
        QVERIFY(!undo->isEnabled() && !redo->isEnabled());
        QVERIFY(!theme->icon().isNull());
        QCOMPARE(theme->toolTip(), QString("Switch to dark theme"));
        QTest::mouseClick(theme, Qt::LeftButton);
        QCOMPARE(WorkbenchTheme::currentMode(), WorkbenchTheme::Mode::dark);
        QCOMPARE(theme->toolTip(), QString("Switch to light theme"));
        QTest::mouseClick(theme, Qt::LeftButton);
        QCOMPARE(WorkbenchTheme::currentMode(), WorkbenchTheme::Mode::light);
#ifdef Q_OS_WIN
        const auto verifyCaptionHit = [&window](QWidget* control, const QPoint& hit) {
            if (QApplication::platformName() != "windows") return;
            const auto handle = reinterpret_cast<HWND>(window.winId());
            const QPoint client = control->mapTo(&window, hit);
            POINT point{qRound(client.x() * window.devicePixelRatioF()), qRound(client.y() * window.devicePixelRatioF())};
            ClientToScreen(handle, &point);
            QCOMPARE(SendMessageW(handle, WM_NCHITTEST, 0, MAKELPARAM(point.x, point.y)), LRESULT(HTCLIENT));
        };
        verifyCaptionHit(theme, theme->rect().center());
#endif
        auto* options = window.findChild<QAbstractButton*>("handbookMenu");
        QVERIFY(options);
        auto* menu = options->findChild<QMenu*>();
        QVERIFY(menu && menu->actions().contains(window.findChild<QAction*>("openProjectAction")));
        auto* pages = window.findChild<QComboBox*>("handbookPage");
        QVERIFY(pages);
        const auto index = pages->findData("page-1");
        QVERIFY(index >= 0);
        Q_EMIT pages->activated(index);
        QCOMPARE(book->currentPage(), QString("page-1"));
        auto* create = window.findChild<QAbstractButton*>("handbookCreate");
        QVERIFY(create && create->isVisible());
        create->click();
        QTRY_VERIFY(book->hasActiveEditor());
        const auto& spaces = controller->workspace()->addressSpaces;
        QVERIFY(spaces[0].blocks.empty());
        QCOMPARE(spaces[1].blocks.size(), size_t(1));
        QCOMPARE(spaces[1].blocks.front().registers.size(), size_t(1));
        QCOMPARE(spaces[2].blocks.size(), size_t(2));
        QVERIFY(book->isVisible() && !window.findChild<QTableView*>("registerView")->isVisible());
        QVERIFY(book->commitEditor());
        QVERIFY(undo->isEnabled());
        undo->trigger();
        QTRY_VERIFY(controller->workspace()->addressSpaces[1].blocks.empty());
        redo->trigger();
        QTRY_COMPARE(controller->workspace()->addressSpaces[1].blocks.size(), size_t(1));
    }
    void checksSelectedAndPendingReferencesFromObjectMenu()
    {
        QTemporaryDir directory;
        const auto path = makeProject(directory.path());
        QVERIFY(!path.isEmpty());
        MainWindow window;
        QVERIFY(window.openStartupProjectPath(path, "reg-0"));
        auto* controller = window.findChild<ProjectController*>();
        QVERIFY(controller && controller->editWorkspace("Rename and delete registers", [](regmap::Workspace& workspace) {
            regmap::findRegister(workspace, "reg-3")->description = "Compare REG_0, REG_1 and REG_2.";
            regmap::findRegister(workspace, "reg-1")->name = "RENAMED";
            static_cast<void>(regmap::removeObject(workspace, "reg-2"));
        }));
        window.resize(1440, 900);
        window.show();
        window.findChild<QAction*>("editRegisterRangeAction")->trigger();
        auto* registers = window.findChild<QTableView*>("registerView");
        QVERIFY(registers);
        const auto index = registers->model()->index(0, 0);
        QCOMPARE(index.data(Qt::UserRole + 1).toString(), QString("reg-0"));
        const QPoint position = registers->visualRect(index).center();
        bool clicked = false;
        bool captured = false;
        QTimer::singleShot(300, &window, [&] {
            auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
            if (!menu) return;
            auto* action = menu->findChild<QAction*>("checkReferencesAction");
            const auto output = qEnvironmentVariable("REGMAP_UI_ARTIFACT_DIR");
            captured = output.isEmpty() || menu->grab().save(output + "/object-menu.png");
            if (!action) { menu->close(); return; }
            QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, menu->actionGeometry(action).center());
            clicked = true;
        });
        Q_EMIT registers->customContextMenuRequested(position);
        QVERIFY(clicked && captured);
        auto* dialog = window.findChild<QDialog*>("referenceChecksDialog");
        QVERIFY(dialog && !dialog->isModal());
        auto* table = dialog->findChild<QTableWidget*>("referenceChecksTable");
        QVERIFY(table);
        QStringList targets;
        for (int row = 0; row < table->rowCount(); ++row) {
            if (table->item(row, 0)->data(Qt::UserRole).toString() != "reg-3" ||
                table->item(row, 3)->text() != "description") continue;
            targets << table->item(row, 1)->text().section('\n', -1);
        }
        targets.sort();
        QCOMPARE(targets, QStringList({"reg-0", "reg-1", "reg-2"}));
        dialog->close();
    }
    void simplifiesHeaderAndCompactEditing()
    {
        QTemporaryDir directory;
        const auto path = makeProject(directory.path());
        QVERIFY(!path.isEmpty());
        MainWindow window;
        QVERIFY(window.openProjectPath(path));
        window.resize(960, 720); window.show();
        auto* registers = window.findChild<QTableView*>("registerView");
        auto* fields = window.findChild<QTableView*>("fieldView");
        for (const auto* retired : {"projectToolBar", "pageHeader", "registerToolsBar", "registerEmptyState",
                                    "openXlsxButton", "navigateBackButton", "navigateForwardButton"}) {
            QVERIFY2(!window.findChild<QWidget*>(retired), retired);
        }
        auto* book = window.findChild<RegisterHandbook*>();
        auto* drawer = window.findChild<QWidget*>("resultsPanel");
        auto* results = window.findChild<QAction*>("toggleResultsAction");
        QVERIFY(book && registers && fields && drawer && results);
        for (const auto* retired : {"registerContextBar", "hierarchyPanel", "switchProjectView"})
            QVERIFY(!window.findChild<QWidget*>(retired));
        for (const QSize size : {QSize(1440, 900), QSize(960, 720)}) {
            window.resize(size);
            QVERIFY(book->isVisible() && !registers->isVisible());
            if (!drawer->isVisible()) results->trigger();
            QTRY_VERIFY(drawer->isVisible());
            results->trigger();
            QTRY_VERIFY(!drawer->isVisible());
        }
        window.findChild<QAction*>("editRegisterRangeAction")->trigger();
        QTRY_VERIFY(registers->isVisible());
        const auto open = registers->model()->index(0, 5);
        registers->setCurrentIndex(open);
        Q_EMIT registers->clicked(open);
        QTRY_VERIFY(fields->isVisible());
        QTRY_VERIFY(!registers->isVisible());
        QTRY_VERIFY(fields->viewport()->height() >= 100);
        auto* values = window.findChild<QToolButton*>("enumValuesToggle");
        QVERIFY(values->isVisible());
        QVERIFY(!window.findChild<QTableView*>("enumView")->isVisible());
        values->click();
        QVERIFY(window.findChild<QTableView*>("enumView")->isVisible());
        auto* back = window.findChild<QPushButton*>("closeFieldsButton");
        QCOMPARE(back->text(), QString("Back to range"));
        back->click();
        QTRY_VERIFY(registers->isVisible());
        QCOMPARE(registers->currentIndex().row(), 0);
        Q_EMIT registers->clicked(registers->model()->index(0, 5));
        window.resize(1440, 900);
        QTRY_VERIFY(book->isVisible() && fields->isVisible() && !registers->isVisible());
        back->click();
        window.findChild<QPushButton*>("closeRegisterRange")->click();
        QVERIFY(book->isVisible() && !registers->isVisible() && !fields->isVisible());
    }
    void omitsGlobalFindAndProblemNavigationCommands()
    {
        MainWindow window;
        const QStringList removed{"Find", "Find Next", "Find Previous", "Next Problem", "Previous Problem"};
        const QList<QKeySequence> shortcuts{QKeySequence::Find, QKeySequence("F3"), QKeySequence("Shift+F3"),
                                            QKeySequence("F8"), QKeySequence("Shift+F8")};
        for (const auto* action : window.findChildren<QAction*>()) {
            QVERIFY2(!removed.contains(action->text()), qPrintable(action->text()));
            for (const auto& shortcut : action->shortcuts())
                QVERIFY2(!shortcuts.contains(shortcut), qPrintable(action->text()));
        }
        QVERIFY(window.findChild<QLineEdit*>("globalSearchEdit"));
        QVERIFY(window.findChild<QAction*>("allSearchResultsAction"));
    }
    void showsOnlyChangeListAndLocatesObjects()
    {
        QTemporaryDir directory;
        const auto path = makeProject(directory.path());
        QVERIFY(!path.isEmpty());
        MainWindow window; QVERIFY(window.openProjectPath(path));
        window.resize(1280, 800);
        window.show();
        auto* controller = window.findChild<ProjectController*>();
        QVERIFY(controller->editWorkspace("Describe change", [](regmap::Workspace& model) {
            regmap::findRegister(model, "reg-1")->description = "Updated description";
        }));
        auto* results = window.findChild<QToolButton*>("resultsToggleButton");
        auto* tabs = window.findChild<QTabWidget*>("resultTabs");
        auto* changes = window.findChild<QTableView*>("diffView");
        // The derived Diff model and its tab are populated on the event queue.
        QTRY_COMPARE(changes->model()->rowCount(), 1);
        QTRY_VERIFY(tabs->isTabVisible(2));
        if (!results->isChecked()) results->click();
        QTRY_VERIFY(tabs->isVisible());
        tabs->setCurrentIndex(2);
        QCOMPARE(tabs->currentWidget()->findChildren<QTableView*>(), QList<QTableView*>{changes});
        QVERIFY(tabs->currentWidget()->findChildren<QSplitter*>().isEmpty());
        QTRY_COMPARE(changes->currentIndex().row(), 0);
        QTRY_COMPARE(changes->geometry(), tabs->currentWidget()->contentsRect());
        changes->setFocus();
        QTest::keyClick(changes, Qt::Key_Return);
        auto* book = window.findChild<RegisterHandbook*>();
        QTRY_COMPARE(book->selectedObjectId(), QString("reg-1"));
        QVERIFY(controller->editWorkspace("Hardware access", [](regmap::Workspace& model) {
            regmap::findField(model, "field-0")->hardwareAccess = regmap::AccessMode::readOnly;
        }));
        const auto changedFieldRow = [changes] {
            for (int row = 0; row < changes->model()->rowCount(); ++row)
                if (changes->model()->index(row, 0).data(Qt::UserRole + 1).toString() == "field-0")
                    return row;
            return -1;
        };
        QTRY_VERIFY(changedFieldRow() >= 0);
        const auto fieldChange = changes->model()->index(changedFieldRow(), 0);
        changes->scrollTo(fieldChange);
        const auto point = changes->visualRect(fieldChange).center();
        QTest::mouseClick(changes->viewport(), Qt::LeftButton, Qt::NoModifier, point);
        const auto output = qEnvironmentVariable("REGMAP_UI_ARTIFACT_DIR");
        if (!output.isEmpty()) QVERIFY(window.grab().save(output + "/diff.png"));
        QTest::mouseDClick(changes->viewport(), Qt::LeftButton, Qt::NoModifier, point);
        QTRY_COMPARE(book->selectedObjectId(), QString("field-0"));
    }
    void navigatesBackWithCellAndScrollContext()
    {
        QTemporaryDir directory;
        const auto path = makeProject(directory.path());
        QVERIFY(!path.isEmpty());
        MainWindow window; QVERIFY(window.openProjectPath(path));
        window.resize(1100, 760); window.show();
        auto* book = window.findChild<RegisterHandbook*>();
        window.findChild<QAction*>("editRegisterRangeAction")->trigger();
        auto* registers = window.findChild<QTableView*>("registerView");
        const auto original = registers->model()->index(20, column(registers, "Description"));
        registers->setCurrentIndex(original); registers->scrollTo(original); registers->setFocus();
        QTest::qWait(50);
        const int vertical = registers->verticalScrollBar()->value();
        const int horizontal = registers->horizontalScrollBar()->value();
        window.findChild<QAbstractButton*>("handbookSearch")->click();
        auto* search = window.findChild<QLineEdit*>("globalSearchEdit");
        QVERIFY(search && search->isVisible());
#ifdef Q_OS_WIN
        if (QApplication::platformName() == "windows") {
            const auto handle = reinterpret_cast<HWND>(window.winId());
            const auto hit = [&](QPoint position) {
                POINT screen{qRound(position.x() * window.devicePixelRatioF()), qRound(position.y() * window.devicePixelRatioF())};
                ClientToScreen(handle, &screen);
                return SendMessageW(handle, WM_NCHITTEST, 0, MAKELPARAM(screen.x, screen.y));
            };
            const auto center = search->mapTo(&window, search->rect().center());
            QCOMPARE(hit(center), LRESULT(HTCLIENT));
            QCOMPARE(hit(QPoint(search->mapTo(&window, QPoint()).x() - 16, center.y())), LRESULT(HTCAPTION));
        }
#endif
        QTest::mouseClick(search, Qt::LeftButton);
        QTRY_VERIFY(search->hasFocus());
        QTest::keyClicks(search, "REG_50");
        QCOMPARE(search->text(), QString("REG_50"));
        QTest::keyClick(search, Qt::Key_Return);
        QTRY_COMPARE(book->selectedObjectId(), QString("reg-50"));
        auto* back = window.findChild<QAction*>("navigateBackAction");
        QVERIFY(back->isEnabled()); back->trigger();
        QTRY_COMPARE(registers->currentIndex().data(Qt::UserRole + 1).toString(), QString("reg-20"));
        QCOMPARE(registers->currentIndex().column(), column(registers, "Description"));
        QCOMPARE(registers->verticalScrollBar()->value(), vertical);
        QCOMPARE(registers->horizontalScrollBar()->value(), horizontal);
        auto* forward = window.findChild<QAction*>("navigateForwardAction");
        QVERIFY(forward->isEnabled()); forward->trigger();
        QTRY_COMPARE(book->selectedObjectId(), QString("reg-50"));
        QTemporaryDir another;
        const auto secondPath = makeProject(another.path());
        QVERIFY(!secondPath.isEmpty()); QVERIFY(window.openProjectPath(secondPath));
        QVERIFY(!back->isEnabled() && !forward->isEnabled());
    }
    void listsAllSearchResultsAndFiltersBlocks()
    {
        QTemporaryDir directory;
        const auto path = makeProject(directory.path());
        QVERIFY(!path.isEmpty());
        MainWindow window; QVERIFY(window.openProjectPath(path)); window.show();
        window.findChild<QAbstractButton*>("handbookSearch")->click();
        auto* search = window.findChild<QLineEdit*>("globalSearchEdit");
        QVERIFY(search);
        window.activateWindow();
        QTRY_VERIFY(window.isActiveWindow());
        search->setFocus();
        search->setText("REG_");
        bool inspected = false;
        QString selected;
        QTimer::singleShot(0, &window, [&] {
            auto* dialog = window.findChild<QDialog*>("allSearchResultsDialog");
            if (!dialog) return;
            auto* type = dialog->findChild<QComboBox*>("allResultsType");
            auto* block = dialog->findChild<QComboBox*>("allResultsBlock");
            auto* table = dialog->findChild<QTableView*>("allResultsTable");
            type->setCurrentIndex(type->findData("register"));
            if (table->model()->rowCount() != 60) { dialog->reject(); return; }
            block->setCurrentIndex(block->findData("block-1"));
            if (table->model()->rowCount() != 30) { dialog->reject(); return; }
            block->setCurrentIndex(0);
            const auto last = table->model()->index(59, 0);
            selected = last.data(Qt::UserRole + 1).toString();
            table->setCurrentIndex(last); inspected = true;
            Q_EMIT table->doubleClicked(last);
        });
        QTimer::singleShot(5000, &window, [&window] {
            if (auto* dialog = window.findChild<QDialog*>("allSearchResultsDialog")) dialog->reject();
        });
        auto* results = window.findChild<QAction*>("allSearchResultsAction");
        auto* resultsButton = window.findChild<QToolButton*>("allSearchResultsButton");
        QVERIFY(results && resultsButton && resultsButton->defaultAction() == results);
        QCOMPARE(results->shortcut(), QKeySequence("Ctrl+Shift+F"));
        QTest::keyClick(search, Qt::Key_F, Qt::ControlModifier | Qt::ShiftModifier);
        QVERIFY(inspected);
        QCOMPARE(window.findChild<RegisterHandbook*>()->selectedObjectId(), selected);
    }
    void requiresExplicitWholeDraftRecovery()
    {
        for (const bool missing : {true, false}) {
            QTemporaryDir directory;
            const auto path = makeProject(directory.path());
            const auto draft = directory.filePath(".regmap-workbench/project.regmap.yaml.autosave.yaml");
            const auto meta = directory.filePath(".regmap-workbench/project.regmap.yaml.autosave.meta.json");
            {
                ProjectController author;
                QVERIFY(author.openProject(path));
                QVERIFY(author.editWorkspace("Draft", [](auto& w) { w.name = "Draft"; }));
                QVERIFY(QMetaObject::invokeMethod(&author, "writeRecoveryDraft", Qt::DirectConnection));
            }
            QVERIFY(!bytes(meta).isEmpty());
            if (missing) QVERIFY(QFile::remove(meta));
            else {
                auto data = bytes(meta);
                data.replace("draft_sha256", "wrong_sha256");
                QFile file(meta);
                QVERIFY(file.open(QIODevice::WriteOnly));
                QCOMPARE(file.write(data), data.size());
            }
            const auto saved = bytes(path);
            const auto original = bytes(draft);
            MainWindow window;
            bool safeDefault = false;
            QTimer respond;
            connect(&respond, &QTimer::timeout, &window, [&] {
                auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
                if (!box) return;
                auto* keep = box->findChild<QPushButton*>("keepRecoveryDraftButton");
                safeDefault = keep && box->findChild<QPushButton*>("restoreLegacyRecoveryDraftButton") &&
                    box->defaultButton() == keep;
                if (keep) keep->click();
                else box->reject();
            });
            respond.start(10);
            QVERIFY(window.openProjectPath(path));
            respond.stop();
            QVERIFY(safeDefault);
            auto* c = window.findChild<ProjectController*>();
            QVERIFY(c && c->recoveryDraftDeferred());
            QVERIFY(c->editWorkspace("Pending", [](auto& w){ w.name = "CurrentUnsaved"; }));
            const auto info = c->recoveryDraftInfo(true);
            QVERIFY(info && !info->mergeBaseAvailable);
            QVERIFY(!c->restoreRecoveryDraft(regmap::MergePreference::disk, info->revision));
            QVERIFY(!c->restoreRecoveryDraft(regmap::MergePreference::workbench, info->revision));
            QCOMPARE(c->workspace()->name, std::string("CurrentUnsaved"));
            QCOMPARE(bytes(draft), original);
            QVERIFY(c->restoreRecoveryDraft(regmap::MergePreference::workbench, info->revision,
                                            ProjectController::RecoveryMode::replaceEntireDraft));
            QCOMPARE(c->workspace()->name, std::string("Draft"));
            c->undo();
            QCOMPARE(c->workspace()->name, std::string("CurrentUnsaved"));
            QCOMPARE(bytes(path), saved);
        }
    }

    void reviewsAfterCancelledExternalSave_data()
    {
        QTest::addColumn<bool>("race");
        QTest::newRow("confirm-reviewed-version") << false;
        QTest::newRow("disk-changes-during-confirmation") << true;
    }
    void reviewsAfterCancelledExternalSave()
    {
        QFETCH(bool, race);
        QTemporaryDir directory;
        const auto path = makeProject(directory.path());
        MainWindow window;
        window.show();
        QVERIFY(window.openProjectPath(path));
        auto* c = window.findChild<ProjectController*>();
        auto* save = window.findChild<QAction*>("saveSyncAction");
        auto* reject = window.findChild<QPushButton*>("rejectAllExternalButton");
        auto* resolve = window.findChild<QPushButton*>("resolveExternalSaveButton");
        QVERIFY(c && save && reject && resolve);
        QTRY_VERIFY_WITH_TIMEOUT(!c->generationPending(), 30000);
        auto disk = *c->workspace();
        QVERIFY(c->editWorkspace("Local", [](auto& w) {
            w.addressSpaces[0].blocks[0].registers[0].description = "Local change";
        }));
        disk.addressSpaces[0].blocks[0].registers[1].description = "Disk change";
        QVERIFY(regmap::saveProjectFile(*c->manifest(), disk).empty());
        const auto saved = bytes(path);
        QTRY_VERIFY_WITH_TIMEOUT(c->hasExternalProjectChange() && !c->externalChanges().empty(), 10000);
        QTimer respond;
        int prompts = 0;
        bool overwrite = false;
        bool raced = false;
        connect(&respond, &QTimer::timeout, &window, [&] {
            auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            if (!box) return;
            auto* button = box->findChild<QPushButton*>(
                overwrite ? "overwriteExternalProjectButton" : "cancelExternalProjectButton");
            if (!button || !button->isEnabled()) { box->reject(); return; }
            ++prompts;
            if (overwrite && race) {
                disk.name = "Newer revision";
                raced = regmap::saveProjectFile(*c->manifest(), disk).empty();
            }
            button->click();
        });
        respond.start(10);
        save->trigger();
        QCOMPARE(prompts, 1);
        save->trigger();
        QCOMPARE(prompts, 1);
        QVERIFY(reject->isEnabled());
        reject->click();
        QTRY_VERIFY(c->externalChanges().empty());
        QVERIFY(c->isDirty());
        QCOMPARE(bytes(path), saved);
        QTRY_VERIFY(resolve->isVisible());
        save->trigger();
        QCOMPARE(prompts, 2);
        save->trigger();
        QCOMPARE(prompts, 2);
        QVERIFY(c->isDirty());
        QCOMPARE(bytes(path), saved);
        overwrite = true;
        resolve->click();
        QCOMPARE(prompts, 3);
        if (race) {
            QVERIFY(raced);
            QVERIFY(c->isDirty());
            QVERIFY(c->hasExternalProjectChange());
            QCOMPARE(c->workspace()->addressSpaces[0].blocks[0].registers[0].description,
                     std::string("Local change"));
            QVERIFY(bytes(path).contains("Newer revision"));
            QVERIFY(bytes(path).contains("Disk change"));
            QVERIFY(!bytes(path).contains("Local change"));
        } else {
            QVERIFY(!c->isDirty());
            QVERIFY(!c->hasExternalProjectChange());
            QVERIFY(bytes(path).contains("Local change"));
            QVERIFY(!bytes(path).contains("Disk change"));
            c->finishPendingWorkbookSave();
        }
    }

    void preservesDeferredRecoveryAcrossDiscard_data()
    {
        QTest::addColumn<QString>("action");
        for (const char* action : {"close", "switch", "reload", "discard-draft"})
            QTest::newRow(action) << QString::fromLatin1(action);
    }

    void preservesDeferredRecoveryAcrossDiscard()
    {
        QFETCH(QString, action);
        QTemporaryDir directory, another;
        const auto path = makeProject(directory.path());
        const auto other = makeProject(another.path());
        const auto stem = directory.filePath(".regmap-workbench/project.regmap.yaml.autosave");
        const auto files = [&] {
            return QList<QByteArray>{bytes(stem+".yaml"), bytes(stem+".base.json"), bytes(stem+".meta.json")};
        };
        {
            ProjectController writer;
            QVERIFY(writer.openProject(path));
            QVERIFY(writer.editWorkspace("Earlier", [](auto& w) { w.name = "Earlier"; }));
            QVERIFY(QMetaObject::invokeMethod(&writer, "writeRecoveryDraft", Qt::DirectConnection));
        }
        const auto original = files();
        for (const auto& data : original) QVERIFY(!data.isEmpty());
        {
            MainWindow window;
            QTimer respond;
            QStringList pressed;
            connect(&respond, &QTimer::timeout, &window, [&] {
                auto* dialog = QApplication::activeModalWidget();
                if (!dialog) return;
                for (const auto* name : {action == "discard-draft" ? "discardRecoveryDraftButton" : "keepRecoveryDraftButton",
                                         "discardUnsavedChangesButton", "reloadExternalProjectButton"}) {
                    if (auto* button = dialog->findChild<QPushButton*>(name)) {
                        pressed << name;
                        button->click();
                        return;
                    }
                }
                dialog->close();
            });
            respond.start(10);
            QVERIFY(window.openProjectPath(path));
            auto* c = window.findChild<ProjectController*>();
            QVERIFY(c);
            if (action == "discard-draft") {
                QVERIFY(pressed.contains("discardRecoveryDraftButton"));
                for (const auto& data : files()) QVERIFY(data.isEmpty());
                QVERIFY(!c->recoveryDraftInfo(true));
                return;
            }
            QVERIFY(c->recoveryDraftDeferred());
            QVERIFY(c->editWorkspace("Current", [](auto& w) { w.addressSpaces[0].description = "Current"; }));
            if (action == "reload") {
                auto disk = *c->workspace();
                disk.addressSpaces[0].description = "Disk";
                QVERIFY(regmap::saveProjectFile(*c->manifest(), disk).empty());
                c->save();
                QVERIFY(pressed.contains("reloadExternalProjectButton"));
                QVERIFY(!c->isDirty());
                QCOMPARE(c->workspace()->addressSpaces[0].description, std::string("Disk"));
            } else {
                if (action == "switch") {
                    QMimeData data;
                    data.setUrls({QUrl::fromLocalFile(other)});
                    QDragEnterEvent enter(QPoint(12,12), Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
                    QApplication::sendEvent(&window, &enter);
                    QVERIFY(enter.isAccepted());
                    QDropEvent drop(QPointF(12,12), Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
                    QApplication::sendEvent(&window, &drop);
                    QCOMPARE(QFileInfo(QString::fromStdWString(c->manifestPath().wstring())), QFileInfo(other));
                } else QVERIFY(window.close());
                QVERIFY(pressed.contains("discardUnsavedChangesButton"));
            }
            QCOMPARE(files(), original);
        }
        ProjectController reopened;
        QVERIFY(reopened.openProject(path));
        const auto info = reopened.recoveryDraftInfo(true);
        QVERIFY(info && info->mergeBaseAvailable);
        QCOMPARE(files(), original);
    }

    void warnsWhenRecoveryMovesIntoDeletedBlock()
    {
        for (bool draftMoved : {false, true}) {
            QTemporaryDir directory;
            const auto path = makeProject(directory.path());
            const auto draft = directory.filePath(".regmap-workbench/project.regmap.yaml.autosave.yaml");
            const auto change = [](auto& workspace, bool move) {
                auto& blocks = workspace.addressSpaces[0].blocks;
                if (!move) {
                    blocks.erase(blocks.begin());
                    return;
                }
                auto& source = blocks[1].registers;
                auto reg = source.back();
                source.pop_back();
                reg.offset = 128;
                blocks[0].registers.push_back(reg);
            };
            {
                ProjectController author;
                QVERIFY(author.openProject(path));
                auto disk = *author.workspace();
                QVERIFY(author.editWorkspace("Draft", [&](auto& ws) { change(ws, draftMoved); }));
                QVERIFY(QMetaObject::invokeMethod(&author, "writeRecoveryDraft", Qt::DirectConnection));
                change(disk, !draftMoved);
                QVERIFY(regmap::saveProjectFile(*author.manifest(), disk).empty());
            }
            const auto original = bytes(path), backup = bytes(draft);
            ProjectController editor;
            QVERIFY(editor.openProject(path));
            const auto preview = editor.recoveryDraftInfo(true);
            QVERIFY(preview && preview->mergeBlocked);
            QCOMPARE(preview->conflictCount, std::size_t{1});
            QCOMPARE(preview->conflicts.front().objectId, std::string("reg-59"));
            for (auto choice : {regmap::MergePreference::disk, regmap::MergePreference::workbench}) {
                QVERIFY(!editor.restoreRecoveryDraft(choice, preview->revision));
                QCOMPARE(bytes(path), original);
                QCOMPARE(bytes(draft), backup);
                QVERIFY(!editor.isDirty() && !editor.canUndo());
            }
        }
    }

    void protectsRecoverySubtreesAndStalePreviews()
    {
        for (const auto variant : {"edit", "add", "reverse", "stale"}) {
            const bool reverse = QByteArray(variant) == "reverse";
            const bool stale = QByteArray(variant) == "stale";
            QTemporaryDir directory;
            const auto path = makeProject(directory.path());
            const auto original = bytes(path);
            const auto draft = directory.filePath(".regmap-workbench/project.regmap.yaml.autosave.yaml");
            {
                ProjectController author;
                QVERIFY(author.openProject(path));
                auto disk = *author.workspace();
                const auto change = [variant](auto& w) {
                    auto& regs = w.addressSpaces.front().blocks.front().registers;
                    if (QByteArray(variant) == "add") {
                        auto reg = regs.back();
                        reg.id = "added"; reg.name = "ADDED"; reg.offset = 128;
                        regs.push_back(reg);
                    } else regs.back().description = "Edited";
                };
                const auto removeParent = [](auto& w) {
                    auto& blocks = w.addressSpaces.front().blocks;
                    blocks.erase(blocks.begin());
                };
                QVERIFY(author.editWorkspace("Draft", [&](auto& w) {
                    if (reverse) removeParent(w); else change(w);
                }));
                QVERIFY(QMetaObject::invokeMethod(&author, "writeRecoveryDraft", Qt::DirectConnection));
                if (reverse) change(disk);
                else if (stale) disk.addressSpaces.front().blocks.front().registers.back().description = "Disk";
                else removeParent(disk);
                QVERIFY(regmap::saveProjectFile(*author.manifest(), disk).empty());
            }
            ProjectController reader;
            QVERIFY(reader.openProject(path));
            const auto saved = bytes(path);
            const auto earlier = bytes(draft);
            QVERIFY(!earlier.isEmpty());
            const auto preview = reader.recoveryDraftInfo(true);
            QVERIFY(preview && preview->mergeBaseAvailable);
            QCOMPARE(preview->conflictCount, std::size_t{1});
            if (stale) {
                QFile file(path);
                QVERIFY(file.open(QIODevice::WriteOnly));
                QCOMPARE(file.write(original), original.size());
                file.close();
                QVERIFY(!reader.restoreRecoveryDraft(regmap::MergePreference::disk, preview->revision));
                QVERIFY(reader.recoveryDraftDeferred());
                QVERIFY(!reader.isDirty() && !reader.canUndo());
                QCOMPARE(bytes(draft), earlier);
                QCOMPARE(bytes(path), original);
                continue;
            }
            QVERIFY(reader.restoreRecoveryDraft(reverse ? regmap::MergePreference::disk
                                                       : regmap::MergePreference::workbench, preview->revision));
            QCOMPARE(reader.workspace()->addressSpaces.front().blocks.size(), std::size_t{2});
            const auto& regs = reader.workspace()->addressSpaces.front().blocks.front().registers;
            const bool added = QByteArray(variant) == "add";
            QCOMPARE(regs.size(), added ? std::size_t{31} : std::size_t{30});
            if (added) QCOMPARE(regs.back().id, std::string("added"));
            else QCOMPARE(regs.back().description, std::string("Edited"));
            QCOMPARE(reader.isDirty(), !reverse);
            QCOMPARE(reader.canUndo(), !reverse);
            QCOMPARE(bytes(path), saved);
        }
    }

    void protectsWorkbookDuringFirstSave()
    {
        for (const auto variant : {"writable", "readonly", "during-render"}) {
            QTemporaryDir directory;
            const auto path = directory.filePath("Second.regmap.yaml");
            const auto output = directory.filePath("generated/register-map.xlsx");
            QVERIFY(QDir().mkpath(directory.filePath("generated")));
            ProjectController editor;
            QVERIFY(editor.beginUntitled());
            QVERIFY(editor.editWorkspace("Draft", [](auto& w){w.name = "Pending";}));
            const bool late = QByteArray(variant) == "during-render";
            if (late) QVERIFY(editor.createProject(path));
            QFile file(output);
            QVERIFY(file.open(QIODevice::WriteOnly));
            QCOMPARE(file.write("sentinel"), 8);
            file.close();
            if (QByteArray(variant) == "readonly") QVERIFY(file.setPermissions(QFile::ReadOwner));
            const auto permissions = file.permissions();
            if (late) {
                editor.finishPendingWorkbookSave();
                QVERIFY(!editor.generatedArtifactIsCurrent(0));
                QVERIFY(!editor.diagnostics().empty());
                ProjectController reopened;
                QVERIFY(reopened.openProject(path));
                QTRY_VERIFY_WITH_TIMEOUT(!reopened.generationPending(), 30000);
                QVERIFY(!reopened.generatedArtifactIsCurrent(0));
                QVERIFY(!reopened.diagnostics().empty());
            } else {
                QVERIFY(!editor.createProject(path));
                QVERIFY(editor.isUntitled() && editor.isDirty() && editor.canUndo());
                QVERIFY(!QFileInfo::exists(path));
            }
            QCOMPARE(bytes(output), QByteArray("sentinel"));
            QCOMPARE(file.permissions(), permissions);
            QVERIFY(file.setPermissions(QFile::ReadOwner | QFile::WriteOwner));
            QVERIFY(file.remove());
            if (late) editor.generateNow();
            else QVERIFY(editor.createProject(path));
            editor.finishPendingWorkbookSave();
            QVERIFY(editor.generatedArtifactIsCurrent(0));
        }
    }

    void rechecksWorkbookAfterInterruptedSave()
    {
        for (const bool replaced : {false, true}) {
            QTemporaryDir directory;
            const auto path = directory.filePath("project.regmap.yaml");
            const auto output = directory.filePath("generated/register-map.xlsx");
            const auto pending = directory.filePath(".regmap-workbench/project.regmap.yaml.xlsx.pending");
            QByteArray previous;
            {
                ProjectController writer;
                QVERIFY(writer.beginUntitled());
                QVERIFY(writer.createProject(path));
                writer.finishPendingWorkbookSave();
                QVERIFY(writer.generatedArtifactIsCurrent(0));
                previous = bytes(output);
                QVERIFY(writer.editWorkspace("Rename", [](auto& w) { w.name = "Updated"; }));
                writer.save();
                QVERIFY(writer.generationPending());
            }
            QCOMPARE(bytes(output),previous);
            QVERIFY(!bytes(pending).isEmpty());
            if (replaced) {
                QFile other(output);
                QVERIFY(other.setPermissions(QFile::ReadOwner | QFile::WriteOwner));
                QVERIFY(other.open(QIODevice::WriteOnly));
                QCOMPARE(other.write("replacement"),11);
                other.close();
            }
            ProjectController reader;
            QVERIFY(reader.openProject(path));
            QTRY_VERIFY_WITH_TIMEOUT(!reader.generationPending(),30000);
            QCOMPARE(reader.generatedArtifactIsCurrent(0), !replaced);
            if (replaced) QCOMPARE(bytes(output),QByteArray("replacement"));
            else {
                QVERIFY(bytes(output) != previous);
                QVERIFY(!QFileInfo::exists(pending));
            }
            QVERIFY(QFile::setPermissions(output, QFile::ReadOwner | QFile::WriteOwner));
        }
    }

    void openingDeferredProjectDoesNotClaimSomeoneElsesWorkbook()
    {
        for (const bool shared : {false, true}) {
            QTemporaryDir directory;
            const auto path = makeProject(directory.path());
            const auto output = directory.filePath("generated/register-map.xlsx");
            const auto original = bytes(path);
            QVERIFY(!original.isEmpty());
            const auto other = directory.filePath("other.regmap.yaml");
            QFile file(other);
            QVERIFY(file.open(QIODevice::WriteOnly));
            const auto contents = QByteArray(original).replace("Usability fixture", "Another project");
            QVERIFY(contents != original);
            QCOMPARE(file.write(contents), contents.size());
            file.close();
            if (shared) {
                ProjectController owner;
                QVERIFY(owner.openProject(path));
                QTRY_VERIFY_WITH_TIMEOUT(!owner.generationPending(), 30000);
                QVERIFY(owner.generatedArtifactIsCurrent(0));
            } else {
                QVERIFY(QDir().mkpath(directory.filePath("generated")));
                QFile independent(output);
                QVERIFY(independent.open(QIODevice::WriteOnly));
                QCOMPARE(independent.write("not owned"), 9);
            }
            const auto first = bytes(output);
            const auto permissions = QFile::permissions(output);
            QVERIFY(!first.isEmpty());
            for (int i = 0; i < 2; ++i) {
                ProjectController reader;
                QVERIFY(reader.openProject(other));
                QTRY_VERIFY_WITH_TIMEOUT(!reader.generationPending(), 30000);
                QVERIFY(!reader.generatedArtifactIsCurrent(0));
                QVERIFY(!reader.diagnostics().empty());
                QCOMPARE(bytes(output), first);
                QVERIFY(reader.editWorkspace("Rename", [](auto& w){w.name += " edited";}));
                reader.save();
                reader.finishPendingWorkbookSave();
                QVERIFY(!reader.isDirty());
                QCOMPARE(bytes(output), first);
                QCOMPARE(QFile::permissions(output), permissions);
            }
            QVERIFY(QFile::setPermissions(output, QFile::ReadOwner | QFile::WriteOwner));
        }
    }

    void reviewsDeferredRecoveryWithoutOverwritingIt()
    {
        QTemporaryDir directory;
        const auto path = makeProject(directory.path());
        QVERIFY(!path.isEmpty());
        {
            ProjectController editing; QVERIFY(editing.openProject(path));
            QVERIFY(editing.editWorkspace("Draft edit", [](regmap::Workspace& model) {
                regmap::findRegister(model, "reg-1")->description = "Draft description";
            }));
            QVERIFY(QMetaObject::invokeMethod(&editing, "writeRecoveryDraft", Qt::DirectConnection));
        }
        MainWindow window;
        bool previewed = false;
        QTimer::singleShot(0, &window, [&] {
            auto* dialog = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            if (!dialog) return;
            previewed = dialog->detailedText().contains("Draft description") &&
                        dialog->detailedText().contains("Saved description");
            dialog->findChild<QPushButton*>("keepRecoveryDraftButton")->click();
        });
        QVERIFY(window.openProjectPath(path)); QVERIFY(previewed); window.show();
        auto* controller = window.findChild<ProjectController*>();
        QVERIFY(controller->editWorkspace("Current edit", [](regmap::Workspace& model) {
            regmap::findRegister(model, "reg-1")->description = "Current description";
        }));
        QVERIFY(QMetaObject::invokeMethod(controller, "writeRecoveryDraft", Qt::DirectConnection));
        const auto info = controller->recoveryDraftInfo(true);
        QVERIFY(info.has_value()); QCOMPARE(info->conflictCount, std::size_t{1});
        QVERIFY(controller->editWorkspace("Newer current edit", [](regmap::Workspace& model) {
            regmap::findRegister(model, "reg-2")->description = "Another pending edit";
        }));
        QVERIFY(!controller->restoreRecoveryDraft(regmap::MergePreference::workbench, info->revision));
        QCOMPARE(regmap::findRegister(*controller->workspace(), "reg-1")->description,
                 std::string("Current description"));
        const auto projectBeforeRestore = bytes(path);
        bool conflictPreviewed = false;
        QTimer::singleShot(0, &window, [&] {
            auto* dialog = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            if (!dialog) return;
            conflictPreviewed = dialog->detailedText().contains("CONFLICT:") &&
                dialog->detailedText().contains("Current description") &&
                dialog->detailedText().contains("Draft description");
            dialog->findChild<QPushButton*>("restoreRecoveryKeepDraftButton")->click();
        });
        auto* options = window.findChild<QAbstractButton*>("handbookMenu");
        QVERIFY(options);
        options->click();
        auto* menu = options->findChild<QMenu*>();
        auto* recovery = window.findChild<QAction*>("recoveryDraftAction");
        QVERIFY(menu && recovery && menu->actions().contains(recovery));
        QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, menu->actionGeometry(recovery).center());
        QVERIFY(conflictPreviewed);
        QCOMPARE(regmap::findRegister(*controller->workspace(), "reg-1")->description,
                 std::string("Draft description"));
        QVERIFY(controller->isDirty()); QCOMPARE(bytes(path), projectBeforeRestore);
    }
    void handbookReviewTracksOpeningRevision()
    {
        QTemporaryDir directory;
        const auto path = makeProject(directory.path());
        QVERIFY(!path.isEmpty());
        ProjectController controller;
        QVERIFY(controller.openProject(path));
        QVERIFY(controller.editWorkspace("Arrange two pages", [](regmap::Workspace& ws) {
            regmap::AddressSpace other;
            other.id = "other-page"; other.name = "Other"; other.baseAddress = 0x10000;
            auto& blocks = ws.addressSpaces.front().blocks;
            other.blocks.push_back(std::move(blocks.back()));
            blocks.pop_back();
            ws.addressSpaces.push_back(std::move(other));
            regmap::findField(ws, "field-30")->description = "Old setting";
        }));
        controller.save();
        controller.finishPendingWorkbookSave();
        QVERIFY(controller.openProject(path));
        const QString opened = controller.adoptedRevision();
        QCOMPARE(opened, QStringLiteral("sha256:") + QString::fromLatin1(
            QCryptographicHash::hash(bytes(path), QCryptographicHash::Sha256).toHex()));
        QVERIFY(controller.handbookBaselineLabel().contains(opened));
        QVERIFY(controller.handbookChanges().empty());

        auto external = *controller.workspace();
        regmap::findField(external, "field-30")->description = "Changed by external editor";
        regmap::findRegister(external, "reg-30")->resetValue = regmap::UnsignedValue(1);
        QVERIFY(regmap::saveProjectFile(*controller.manifest(), external).empty());
        const auto disk = controller.diskRevision();
        QVERIFY(disk != opened);
        QCOMPARE(controller.adoptDiskRevision(opened, {}), QStringLiteral("revision_conflict"));
        QVERIFY(controller.handbookChanges().empty());
        QCOMPARE(controller.adoptDiskRevision(disk, {}), QString{});
        const auto changes = controller.handbookChanges();
        QCOMPARE(changes.size(), std::size_t{1});
        const auto& item = changes.front();
        QCOMPARE(item.objectId, QStringLiteral("field-30"));
        QCOMPARE(item.pageId, QStringLiteral("other-page"));
        QCOMPARE(item.blockId, QStringLiteral("block-1"));
        QCOMPARE(item.registerId, QStringLiteral("reg-30"));
        QCOMPARE(item.fieldId, item.objectId);
        QVERIFY(item.path.endsWith(QStringLiteral("Other / Block_1 / REG_30 / ENABLE")));
        const auto deltas = item.differences.join('\n');
        QVERIFY(deltas.contains("Old setting → Changed by external editor"));
        QVERIFY(deltas.contains("0x0 → 0x1"));

        QVERIFY(controller.editWorkspace("Remove field", [](regmap::Workspace& ws) {
            regmap::findRegister(ws, "reg-0")->fields.clear();
        }));
        const auto& withDeletion = controller.handbookChanges();
        QCOMPARE(withDeletion.size(), std::size_t{2});
        QCOMPARE(withDeletion.front().objectId, QStringLiteral("field-0"));
        QCOMPARE(withDeletion.front().registerId, QStringLiteral("reg-0"));
        QVERIFY(withDeletion.front().fieldId.isEmpty());
        QVERIFY(withDeletion.front().path.endsWith(QStringLiteral("Main / Block_0 / REG_0 / ENABLE")));
        controller.undo();
        QCOMPARE(controller.handbookChanges().size(), std::size_t{1});
        controller.save();
        controller.finishPendingWorkbookSave();
        QCOMPARE(controller.handbookChanges().front().objectId, item.objectId);
        QVERIFY(controller.handbookBaselineLabel().contains(opened));
        QVERIFY(controller.openProject(path));
        QVERIFY(controller.handbookChanges().empty());
        QVERIFY(controller.handbookBaselineLabel().contains(controller.diskRevision()));
    }
};
QTEST_MAIN(UsabilityTests)
#include "usability_tests.moc"
