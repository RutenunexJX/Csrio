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
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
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
#include <QTreeView>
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
        QSettings{}.setValue("ui/openProjectsInHandbook", false);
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
        auto* tree = window.findChild<QTreeView*>("hierarchyView");
        auto* add = window.findChild<QPushButton*>("hierarchyAddButton");
        auto* controller = window.findChild<ProjectController*>();
        QVERIFY(header && theme && search && doc && tree && add && controller);
        QTRY_COMPARE(doc->text(), QString("Untitled"));
        QVERIFY(add->isEnabled());
        QVERIFY(window.openProjectPath(path));
        QTRY_COMPARE(doc->text(), QString("test.regmap.yaml"));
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
        auto* openButton = window.findChild<QToolButton*>("openProjectButton");
        QVERIFY(openButton && openButton->menu() && openButton->menu()->title() == "Open Recent");
        const auto firstPage = [&] { return tree->model()->index(0, 0, tree->model()->index(0, 0)); };
        tree->expandAll();
        tree->setCurrentIndex(firstPage());
        tree->setFocus();
        QTest::qWait(80);
        QTRY_VERIFY(add->isVisible() && add->text() == "+ Block");
        QCOMPARE(add->parentWidget(), tree->viewport());
        QCOMPARE(firstPage().data(Qt::TextAlignmentRole).toInt(), int(Qt::AlignLeft | Qt::AlignVCenter));
        QVERIFY(!firstPage().data(Qt::DecorationRole).value<QIcon>().isNull());
        QTest::mouseClick(add, Qt::LeftButton);
        QTRY_COMPARE(controller->workspace()->addressSpaces.front().blocks.size(), std::size_t(1));
        QCOMPARE(controller->workspace()->addressSpaces.back().blocks.size(), std::size_t(2));
        QTRY_VERIFY(doc->text().endsWith(" *"));
        QTest::qWait(100);
        QTRY_VERIFY(tree->findChild<QLineEdit*>() && tree->findChild<QLineEdit*>()->isVisible());
        auto* editor = tree->findChild<QLineEdit*>();
        QTRY_VERIFY(!add->isVisible());
        QTest::keyClick(editor, Qt::Key_Escape);
        controller->undo();
        QTRY_COMPARE(doc->text(), QString("test.regmap.yaml"));
        QVERIFY(controller->workspace()->addressSpaces.front().blocks.empty());
        QVERIFY(controller->editWorkspace("Describe the third page", [](regmap::Workspace& workspace) {
            workspace.addressSpaces.back().description = "Peripheral register banks";
        }));
        QTRY_VERIFY(undo->isEnabled());
        tree->setFocus();
        QTest::keyClick(tree, Qt::Key_Z, Qt::ControlModifier);
        QTRY_VERIFY(controller->workspace()->addressSpaces.back().description.empty());
        QTRY_VERIFY(redo->isEnabled());
        QTest::keyClick(tree, Qt::Key_Y, Qt::ControlModifier);
        QTRY_COMPARE(controller->workspace()->addressSpaces.back().description, std::string("Peripheral register banks"));
        tree->expandAll();
        tree->setCurrentIndex(firstPage());
        for (const auto size : {QSize(1440, 900), QSize(960, 720)}) {
            window.resize(size);
            QTest::qWait(60);
            QVERIFY(brand->mapTo(header, brand->rect().topRight()).x() < search->geometry().left());
            QVERIFY(search->geometry().right() < doc->geometry().left());
            QVERIFY(qAbs(search->mapTo(&window, search->rect().center()).x() - window.width() / 2) <= 2);
            QVERIFY(doc->geometry().right() < theme->geometry().left());
            QVERIFY(header->rect().contains(theme->geometry()));
            QVERIFY(doc->isVisible() && doc->text().endsWith(" *"));
            QVERIFY(tree->visualRect(firstPage()).contains(add->geometry().center()));
            auto* create = window.findChild<QToolButton*>("newProjectButton");
            auto* open = window.findChild<QToolButton*>("openProjectButton");
            QVERIFY(create && open && !create->icon().isNull() && !open->icon().isNull());
            QVERIFY(qAbs(create->width() - open->width()) <= 1);
            const auto output = qEnvironmentVariable("REGMAP_UI_ARTIFACT_DIR");
            if (!output.isEmpty()) {
                QVERIFY(window.grab().save(output + QString("/workspace-%1.png").arg(size.width())));
                if (size.width() == 1440) QVERIFY(header->grab().save(output + "/workbench-toolbar.png"));
            }
        }
        QVERIFY(controller->editWorkspace("Add scrollable siblings", [](regmap::Workspace& workspace) {
            for (int i = 3; i < 40; ++i) {
                auto page = workspace.addressSpaces.front();
                page.id = "page-" + std::to_string(i);
                page.name = "LONG_PAGE_NAME_FOR_NAVIGATION_" + std::to_string(i);
                page.baseAddress = static_cast<std::uint64_t>(i) * 0x10000;
                workspace.addressSpaces.push_back(page);
            }
        }));
        tree->expandAll();
        tree->setCurrentIndex(firstPage());
        tree->verticalScrollBar()->setValue(tree->verticalScrollBar()->maximum());
        QTRY_VERIFY(!add->isVisible());
        const auto last = tree->model()->index(39, 0, firstPage().parent());
        tree->setCurrentIndex(last);
        QTRY_VERIFY(add->isVisible() && tree->visualRect(last).contains(add->geometry().center()));
        QTRY_COMPARE(tree->horizontalScrollBar()->maximum(), 0);
        QCOMPARE(last.data(Qt::ToolTipRole), last.data(Qt::DisplayRole));
        QTest::mouseClick(add, Qt::LeftButton);
        QTRY_COMPARE(controller->workspace()->addressSpaces.back().blocks.size(), std::size_t(1));
        QVERIFY(controller->workspace()->addressSpaces.front().blocks.empty());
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
        auto* context = window.findChild<QWidget*>("registerContextBar");
        auto* panel = window.findChild<QWidget*>("hierarchyPanel");
        auto* search = window.findChild<QWidget*>("windowSearch");
        auto* caption = window.findChild<QWidget*>("workbenchAppBar");
        QVERIFY(caption && caption->inherits("ElaAppBar"));
        auto* drawer = window.findChild<QWidget*>("resultsPanel");
        auto* results = window.findChild<QToolButton*>("resultsToggleButton");
        QVERIFY(registers && context && panel && search && drawer && results);
        for (const auto* name : {"newProjectButton", "openProjectButton"}) {
            auto* button = panel->findChild<QToolButton*>(name);
            QVERIFY2(button && button->isVisible(), name);
        }
        for (const QSize size : {QSize(1440, 900), QSize(960, 720)}) {
            window.resize(size);
            QTRY_VERIFY(context->isVisible() && registers->isVisible());
            const int gap = registers->mapTo(&window, QPoint()).y() - context->mapTo(&window, context->rect().bottomLeft()).y() - 1;
            QVERIFY(gap >= 0 && gap <= context->parentWidget()->layout()->spacing());
            QVERIFY(caption->isAncestorOf(search));
            QTRY_VERIFY(qAbs(search->mapTo(&window, search->rect().center()).x() - window.width() / 2) <= 2);
            QVERIFY(results->isVisible() && results->isEnabled());
            if (!results->isChecked()) results->click();
            QTRY_VERIFY(drawer->isVisible());
            QVERIFY(results->mapTo(&window, QPoint()).y() > drawer->mapTo(&window, drawer->rect().bottomLeft()).y());
            QVERIFY(results->mapTo(&window, QPoint()).x() < 24);
            results->click();
            QTRY_VERIFY(!drawer->isVisible());
            QVERIFY(results->isVisible());
        }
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
        QCOMPARE(back->text(), QString("Back to Registers"));
        back->click();
        QTRY_VERIFY(registers->isVisible());
        QCOMPARE(registers->currentIndex().row(), 0);
        Q_EMIT registers->clicked(registers->model()->index(0, 5));
        window.resize(1440, 900);
        QTRY_VERIFY(registers->isVisible() && fields->isVisible());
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
        auto* registers = window.findChild<QTableView*>("registerView");
        QTRY_COMPARE(registers->currentIndex().data(Qt::UserRole + 1).toString(), QString("reg-1"));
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
        auto* fields = window.findChild<QTableView*>("fieldView");
        QTRY_COMPARE(fields->currentIndex().data(Qt::UserRole + 1).toString(), QString("field-0"));
    }
    void navigatesBackWithCellAndScrollContext()
    {
        QTemporaryDir directory;
        const auto path = makeProject(directory.path());
        QVERIFY(!path.isEmpty());
        MainWindow window; QVERIFY(window.openProjectPath(path));
        window.resize(1100, 760); window.show();
        auto* registers = window.findChild<QTableView*>("registerView");
        const auto original = registers->model()->index(20, column(registers, "Description"));
        registers->setCurrentIndex(original); registers->scrollTo(original); registers->setFocus();
        QTest::qWait(50);
        const int vertical = registers->verticalScrollBar()->value();
        const int horizontal = registers->horizontalScrollBar()->value();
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
        QTRY_COMPARE(registers->currentIndex().data(Qt::UserRole + 1).toString(), QString("reg-50"));
        auto* back = window.findChild<QAction*>("navigateBackAction");
        QVERIFY(back->isEnabled()); back->trigger();
        QTRY_COMPARE(registers->currentIndex().data(Qt::UserRole + 1).toString(), QString("reg-20"));
        QCOMPARE(registers->currentIndex().column(), column(registers, "Description"));
        QCOMPARE(registers->verticalScrollBar()->value(), vertical);
        QCOMPARE(registers->horizontalScrollBar()->value(), horizontal);
        auto* forward = window.findChild<QAction*>("navigateForwardAction");
        QVERIFY(forward->isEnabled()); forward->trigger();
        QTRY_COMPARE(registers->currentIndex().data(Qt::UserRole + 1).toString(), QString("reg-50"));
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
        QCOMPARE(window.findChild<QTableView*>("registerView")->currentIndex()
                     .data(Qt::UserRole + 1).toString(), selected);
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
        auto* tree = window.findChild<QTreeView*>("hierarchyView");
        QVERIFY(tree);
        const auto root = tree->model()->index(0, 0);
        Q_EMIT tree->customContextMenuRequested(tree->visualRect(root).center());
        auto* menu = window.findChild<QMenu*>("hierarchyContextMenu");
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
