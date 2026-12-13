#include "main_window.hpp"
#include "project_controller.hpp"
#include "register_handbook.hpp"
#include "regmap/core/serialization.hpp"
#include "workbench_controls.hpp"
#include "workspace_inspection.hpp"

#include <QAbstractButton>
#include <QComboBox>
#include <QFileDialog>
#include <QDialogButtonBox>
#include <QTimer>
#include <QDir>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QSettings>
#include <QStatusBar>
#include <QStyleOptionComboBox>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTest>
#include <cstdint>

namespace {
QString createProject(const QString& directory)
{
    const QString path = QDir(directory).filePath("bridge.regmap.yaml");
    ProjectController controller;
    if (!controller.createProject(path)) return {};
    const bool ok = controller.editWorkspace("Handbook fixture", [](regmap::Workspace& ws) {
        ws.name = "Serial bridge";
        ws.addressSpaces.clear();
        for (int p = 0; p < 2; ++p) {
            regmap::AddressSpace page;
            page.id = p ? "transfer" : "peripherals";
            page.name = p ? "Data transfer" : "Peripherals";
            page.baseAddress = p ? 0x40010000 : 0x40000000;
            for (int b = 0; b < 2; ++b) {
                regmap::RegisterBlock block;
                block.id = p ? (b ? "fifo" : "dma") : (b ? "gpio" : "uart");
                block.name = p ? (b ? "FIFO" : "DMA") : (b ? "GPIO" : "UART");
                block.baseAddress = b ? 0x200 : 0x100;
                block.size = 0x100;
                for (int r = 0; r < 3; ++r) {
                    regmap::Register reg;
                    reg.id = block.id + (r == 0 ? "-ctrl" : r == 1 ? "-stat" : "-div");
                    reg.name = r == 0 ? "CTRL" : r == 1 ? "STATUS" : "DIVIDER";
                    reg.resetValue = regmap::UnsignedValue(0);
                    reg.type = regmap::FieldType::structure;
                    reg.description = r == 0 ? "Configure the controller" : r == 1 ? "Read the current state" : "Set the clock divider";
                    reg.offset = 4u * static_cast<unsigned>(r);
                    for (int f = 0; f < 3; ++f) {
                        regmap::Field field;
                        field.id = reg.id + (f == 0 ? "-enable" : f == 1 ? "-mode" : "-count");
                        field.name = f == 0 ? "ENABLE" : f == 1 ? "MODE" : "COUNT";
                        field.lsb = f == 0 ? 0 : f == 1 ? 1 : 8;
                        field.msb = f == 0 ? 0 : f == 1 ? 3 : 15;
                        field.description = f == 0 ? "Enable this channel." : f == 1 ? "Select the operating mode." : "Number of completed transfers.";
                        if (r == 1) {
                            static constexpr const char* names[] = {"READY", "FAULT", "PENDING"};
                            static constexpr const char* descriptions[] = {
                                "The controller is ready.", "Current fault code.", "Number of pending transfers."
                            };
                            field.name = names[f];
                            field.description = descriptions[f];
                        }
                        field.type = regmap::FieldType::unsignedInteger;
                        reg.fields.push_back(field);
                    }
                    block.registers.push_back(reg);
                }
                page.blocks.push_back(block);
            }
            ws.addressSpaces.push_back(page);
        }
    });
    if (!ok || controller.hasProjectErrors()) return {};
    controller.save();
    controller.finishPendingWorkbookSave();
    return controller.isDirty() ? QString{} : path;
}

template<class T>
T* visible(QWidget& window, const char* name, const char* property = nullptr, const QString& value = {})
{
    for (auto* w : window.findChildren<T*>(QString::fromLatin1(name)))
        if (w->isVisibleTo(&window) && (!property || w->property(property).toString() == value)) return w;
    return nullptr;
}

void choose(QComboBox* combo, const QString& id)
{
    QVERIFY(combo);
    const int index = combo->findData(id);
    QVERIFY(index >= 0);
    combo->setCurrentIndex(index);
    emit combo->activated(index);
}

void capture(QWidget& window, const QString& file)
{
    const QString dir = qEnvironmentVariable("CSRIO_HANDBOOK_SCREENSHOTS");
    if (dir.isEmpty()) return;
    QVERIFY(QDir().mkpath(dir));
    QTest::qWait(80);
    const auto image = window.grab();
    qInfo().noquote() << file << window.size() << "DPR" << image.devicePixelRatio()
                      << window.fontInfo().family() << window.fontInfo().pixelSize();
    QVERIFY(image.save(QDir(dir).filePath(file), "PNG"));
}

bool containedIn(const QWidget& widget, const QWidget& owner)
{
    return owner.rect().contains(QRect(widget.mapTo(&owner, QPoint{}), widget.size()));
}

void verifyReadingLayout(RegisterHandbook& book)
{
    auto* list = visible<QTableWidget>(book, "handbookRegisterList");
    auto* address = visible<QLabel>(book, "handbookRegisterAddress");
    auto* bit = visible<QAbstractButton>(book, "handbookBit");
    QVERIFY(list && address && bit);
    QTRY_VERIFY(qAbs(list->horizontalHeader()->length() - list->viewport()->width()) <= 5);
    QTRY_VERIFY(address->height() <= address->fontMetrics().height() * 2);
    QTRY_VERIFY(bit->mapTo(&book, QPoint()).y() - address->mapTo(&book, QPoint()).y() <= 55);
}

void verifyReviewNumber(RegisterHandbook& book)
{
    auto* picker = visible<QComboBox>(book, "handbookChangePicker");
    QVERIFY(picker);
    QStyleOptionComboBox option;
    option.initFrom(picker);
    const auto label = picker->style()->subControlRect(QStyle::CC_ComboBox, &option, QStyle::SC_ComboBoxEditField, picker);
    const auto arrow = picker->style()->subControlRect(QStyle::CC_ComboBox, &option, QStyle::SC_ComboBoxArrow, picker);
    const int available = std::min(label.right() + 1, arrow.left()) - label.left();
    const auto number = QStringLiteral("%1 / %2").arg(picker->currentIndex() + 1).arg(picker->count());
    QVERIFY(available >= picker->fontMetrics().horizontalAdvance(number));
}

void click(QWidget& window, const char* name, const char* property = nullptr, const QString& value = {})
{
    const auto target = [&] { return visible<QAbstractButton>(window, name, property, value); };
    QTRY_VERIFY2_WITH_TIMEOUT(target() && !target()->size().isEmpty(), name, 1500);
    auto* button = target();
    QVERIFY2(button, name);
    QVERIFY(button->isEnabled());
    QTest::mouseClick(button, Qt::LeftButton);
}

void chooseHandbookAction(QWidget& window, const char* name)
{
    click(window, "handbookMenu");
    auto* menu = window.findChild<QAbstractButton*>("handbookMenu")->findChild<QMenu*>();
    QTRY_VERIFY(menu && menu->isVisible());
    auto* action = menu->findChild<QAction*>(name);
    QVERIFY(action && action->isEnabled());
    QTest::mouseClick(menu, Qt::LeftButton, {}, menu->actionGeometry(action).center());
    QTRY_VERIFY(!menu->isVisible());
    // The offscreen platform can leave the now hidden popup as the active
    // window. Reactivate its owner without choosing a focus widget for it.
    if (QGuiApplication::platformName() == "offscreen") {
        QCoreApplication::processEvents();
        if (QApplication::activeWindow() == menu) window.activateWindow();
    }
}

void chooseObjectAction(const char* name)
{
    auto* popup = qobject_cast<QMenu*>(QApplication::activePopupWidget());
    QVERIFY(popup);
    auto* action = popup->findChild<QAction*>(name);
    QVERIFY2(action && action->isEnabled(), name);
    popup->close();
    action->trigger();
    QCoreApplication::processEvents();
}

void toggleRegister(QTableWidget* table, const QString& id)
{
    for (int row=0; row<table->rowCount(); ++row) {
        auto* item=table->item(row,0);
        if (!item || item->data(Qt::UserRole).toString() != id) continue;
        table->scrollToItem(item);
        QTest::mouseClick(table->viewport(),Qt::LeftButton,{},table->visualItemRect(item).center());
        return;
    }
    QFAIL("Register row missing");
}

void verifyStatusFields(QTableWidget& table)
{
    QTRY_VERIFY(table.viewport()->width() >= 490 && !table.isColumnHidden(2));
    QCOMPARE(table.rowCount(), 4);
    const QStringList names{"CTRL", "STATUS", "DIVIDER"};
    const int registerRows[] = {0, 1, 3};
    for (int index = 0; index < names.size(); ++index) {
        const auto* item = table.item(registerRows[index], 0);
        QVERIFY(item);
        QCOMPARE(item->text(), names[index]);
        QCOMPARE(item->data(Qt::AccessibleTextRole).toString(), "Register " + names[index]);
        QCOMPARE(item->data(Qt::UserRole + 1).toBool(), index == 1);
    }

    auto* detail = table.cellWidget(2, 0);
    QVERIFY(detail);
    QCOMPARE(detail->accessibleName(), QStringLiteral("Fields of STATUS"));
    auto* group = visible<QWidget>(*detail, "handbookFieldGroup");
    auto* address = visible<QLabel>(*detail, "handbookRegisterAddress");
    QVERIFY(group && address);
    QCOMPARE(group->accessibleName(), detail->accessibleName());
    QVERIFY(!visible<QLabel>(*detail, "handbookFieldsTitle"));
    QCOMPARE(address->text(), QStringLiteral("Address 0x40000104    Reset 0x00000000"));
    QVERIFY(!(address->alignment() & Qt::AlignRight));
    auto* column = visible<QLabel>(*group, "handbookFieldHeading");
    QVERIFY(column && column->text() == "Field");
    auto* name = visible<QAbstractButton>(*group, "handbookFieldPick", "fieldId", "uart-stat-mode");
    QVERIFY(name);
    QVERIFY(name->accessibleName().endsWith("STATUS / FAULT"));

    const auto firstRegister = table.visualItemRect(table.item(0, 0));
    const auto owner = table.visualItemRect(table.item(1, 0));
    const auto nextRegister = table.visualItemRect(table.item(3, 0));
    const auto groupTop = group->mapTo(table.viewport(), QPoint(0, 0));
    const auto groupBottom = group->mapTo(table.viewport(), QPoint(0, group->height() - 1));
    const auto fieldOrigin = name->mapTo(table.viewport(), QPoint(0, 0));
    QVERIFY(table.viewport()->rect().contains(firstRegister.center()));
    QVERIFY(table.viewport()->rect().contains(nextRegister.center()));
    QVERIFY(groupTop.y() > owner.bottom());
    QVERIFY(groupBottom.y() < nextRegister.top());
    QVERIFY(groupTop.x() > owner.left());
    QVERIFY(groupTop.x() - owner.left() <= 30);
    QVERIFY(fieldOrigin.x() > groupTop.x() && fieldOrigin.x() - groupTop.x() <= 10);
    QVERIFY(table.rowHeight(1) <= 40);
    auto* edit = visible<QPushButton>(*group, "handbookEdit");
    QVERIFY(edit);
    QVERIFY(edit->mapTo(group, QPoint()).x() - name->mapTo(group, QPoint()).x() < name->fontMetrics().horizontalAdvance("FAULT") + 16);
}
}

class HandbookTests : public QObject {
    Q_OBJECT
    QTemporaryDir settings_;
private slots:
    void initTestCase()
    {
        QVERIFY(settings_.isValid());
        QCoreApplication::setOrganizationName("CsrioHandbookTests");
        QCoreApplication::setApplicationName("CsrioHandbookTests");
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,settings_.path());
        WorkbenchControls::initialize(*qApp);
        WorkbenchTheme::apply(*qApp,WorkbenchTheme::Mode::light);
    }

    void startsOnTheHandbookAndCanAuthorTheFirstRegister()
    {
        // A stale preference from earlier installations must not change the start page.
        QSettings{}.setValue("ui/openProjectsInHandbook", false);
        MainWindow window;
        window.resize(1024, 720);
        window.show();
        window.activateWindow();
        QTRY_VERIFY(visible<RegisterHandbook>(window, "registerHandbook"));
        QVERIFY(visible<QPushButton>(window, "handbookOpen"));
        QVERIFY(!visible<QWidget>(window, "hierarchyView"));
        QVERIFY(!window.statusBar()->isVisible());
        capture(window, "handbook-start.png");
        click(window, "handbookCreate");
        auto* book = visible<RegisterHandbook>(window, "registerHandbook");
        QVERIFY(book);
        QVERIFY(!window.findChild<QWidget*>("hierarchyView"));
        QVERIFY(!window.findChild<QWidget*>("switchProjectView"));
        QVERIFY(!window.findChild<QAction*>("openWorkbench"));
        QVERIFY(!visible<QWidget>(window, "registerView"));
        QVERIFY(!visible<QWidget>(window, "fieldView"));
        const auto* ws = window.findChild<ProjectController*>()->workspace();
        QVERIFY(ws && ws->addressSpaces.size() == 1);
        QCOMPARE(ws->addressSpaces.front().blocks.front().registers.size(), size_t(1));
        auto* name = visible<QLineEdit>(*book, "handbookName");
        QVERIFY(name);
        QTRY_VERIFY(name->hasFocus());
        QVERIFY(name->hasSelectedText());
        capture(window, "handbook-first-register.png");
        QTest::keyClicks(name, "CTRL");
        QTest::keyClick(name, Qt::Key_Return);
        auto* list = visible<QTableWidget>(window, "handbookRegisterList");
        QVERIFY(list);
        QCOMPARE(list->item(0, 0)->text(), QString("CTRL"));
        click(window, "handbookAddField");
        name = visible<QLineEdit>(*book, "handbookName");
        QVERIFY(name);
        QTest::keyClicks(name, "ENABLE");
        QTest::keyClick(name, Qt::Key_Return);
        auto* controller = window.findChild<ProjectController*>();
        QCOMPARE(controller->workspace()->addressSpaces.front().blocks.front().registers.front().fields.front().name,
                 std::string("ENABLE"));
        click(window, "handbookAddRegister");
        name = visible<QLineEdit>(*book, "handbookName");
        QVERIFY(name);
        QTest::keyClicks(name, "CTRL");
        QTest::keyClick(name, Qt::Key_Return);
        QVERIFY(book->hasActiveEditor());
        QTest::keyClicks(name, "STATUS");
        QTest::keyClick(name, Qt::Key_Return);
        QVERIFY(!book->hasActiveEditor());
        QCOMPARE(list->item(1, 0)->text(), QString("STATUS"));
        controller->undo();
        QTRY_VERIFY(list->item(1, 0)->text() != "STATUS");
        controller->redo();
        QTRY_COMPARE(list->item(1, 0)->text(), QString("STATUS"));
        QVERIFY(!visible<QWidget>(window, "registerView"));
    }

    void editsAndDuplicatesObjectsInTheHandbook()
    {
        QTemporaryDir temp;
        MainWindow window;
        window.resize(1200, 820);
        window.show();
        window.activateWindow();
        QVERIFY(window.openProjectPath(createProject(temp.path())));
        auto* book = window.findChild<RegisterHandbook*>();
        auto* controller = window.findChild<ProjectController*>();
        QVERIFY(book && controller);
        const auto initial = controller->undoDepth();
        bool rejected = false;
        bool applied = false;
        QTimer::singleShot(0, &window, [&] {
            auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (!dialog) return;
            auto* name = dialog->findChild<QLineEdit*>("property_name");
            auto* offset = dialog->findChild<QLineEdit*>("property_offset");
            auto* text = dialog->findChild<QPlainTextEdit*>("property_description");
            auto* buttons = dialog->findChild<QDialogButtonBox*>();
            auto* error = dialog->findChild<QLabel*>("propertyError");
            if (name && offset && text && buttons && error) {
                name->setText("COMMAND");
                text->setPlainText(QStringLiteral("Serial\u00a0port\nConfiguration"));
                offset->setText("0x4");
                buttons->button(QDialogButtonBox::Ok)->click();
                rejected = dialog->isVisible() && error->isVisible() &&
                    controller->undoDepth() == initial &&
                    regmap::findRegister(*controller->workspace(), "uart-ctrl")->name == "CTRL";
                if (rejected) {
                    offset->setText("0x10");
                    buttons->button(QDialogButtonBox::Ok)->click();
                    applied = dialog->result() == QDialog::Accepted;
                }
            }
            if (dialog->isVisible()) dialog->reject();
        });
        click(window, "handbookEditRegister");
        QVERIFY(rejected && applied);
        QCOMPARE(controller->undoDepth(), initial + 1);
        const auto* reg = regmap::findRegister(*controller->workspace(), "uart-ctrl");
        QVERIFY(reg);
        QCOMPARE(reg->offset, 16u);
        QCOMPARE(reg->name, std::string("COMMAND"));
        QCOMPARE(QString::fromStdString(reg->description), QStringLiteral("Serial\u00a0port\nConfiguration"));
        controller->undo();
        QCOMPARE(regmap::findRegister(*controller->workspace(), "uart-ctrl")->offset, 0u);
        QCOMPARE(regmap::findRegister(*controller->workspace(), "uart-ctrl")->name, std::string("CTRL"));
        controller->redo();
        QCoreApplication::processEvents();
        auto* row = visible<QWidget>(*book, "handbookFieldRow", "fieldId", "uart-ctrl-mode");
        QVERIFY(row);
        Q_EMIT row->customContextMenuRequested(row->rect().center());
        chooseObjectAction("duplicateField");
        const auto& fields = regmap::findRegister(*controller->workspace(), "uart-ctrl")->fields;
        QCOMPARE(fields.size(), size_t(4));
        QCOMPARE(fields.back().name, std::string("MODE Copy"));
        QCOMPARE(book->selectedObjectId(), QString::fromStdString(fields.back().id));
        QCOMPARE(regmap::findRegister(*controller->workspace(), "dma-ctrl")->fields.size(), size_t(3));
        QVERIFY(!visible<QWidget>(window, "fieldView"));
        click(window, "handbookRegisterMenu");
        chooseObjectAction("duplicateRegister");
        QCOMPARE(regmap::findRegisterBlock(*controller->workspace(), "uart")->registers.size(), size_t(4));
        const auto* copy = regmap::findRegister(*controller->workspace(), book->selectedObjectId().toStdString());
        QVERIFY(copy);
        QCOMPARE(copy->name, std::string("COMMAND Copy"));
        QVERIFY(!visible<QWidget>(window, "registerView"));
        capture(window, "handbook-duplicate.png");
    }

    void createsAndRemovesHierarchyFromScopeActions()
    {
        QTemporaryDir temp;
        MainWindow window;
        window.resize(1080, 760);
        window.show();
        QVERIFY(window.openProjectPath(createProject(temp.path())));
        auto* book = window.findChild<RegisterHandbook*>();
        auto* controller = window.findChild<ProjectController*>();
        QVERIFY(book && controller);
        const auto add = [&](const char* action, const QString& name) {
            click(window, "handbookScopeMenu");
            bool saved = false;
            QTimer::singleShot(0, &window, [&] {
                auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
                if (!dialog) return;
                auto* edit = dialog->findChild<QLineEdit*>("property_name");
                auto* buttons = dialog->findChild<QDialogButtonBox*>();
                if (edit && buttons) {
                    edit->setText(name);
                    buttons->button(QDialogButtonBox::Ok)->click();
                    saved = dialog->result() == QDialog::Accepted;
                }
                if (dialog->isVisible()) dialog->reject();
            });
            chooseObjectAction(action);
            QVERIFY(saved);
        };
        add("addHandbookPage", "Debug");
        QCOMPARE(controller->workspace()->addressSpaces.size(), size_t(3));
        const auto page = book->currentPage();
        QCOMPARE(controller->workspace()->addressSpaces.back().name, std::string("Debug"));
        QCOMPARE(page, QString::fromStdString(controller->workspace()->addressSpaces.back().id));
        QVERIFY(book->currentBlock().isEmpty());
        add("newBlockContextAction", "Trace");
        const auto block = book->currentBlock();
        QVERIFY(!block.isEmpty());
        QCOMPARE(regmap::findRegisterBlock(*controller->workspace(), block.toStdString())->name, std::string("Trace"));
        click(window, "handbookCreate");
        auto* editor = visible<QLineEdit>(*book, "handbookName");
        QVERIFY(editor);
        QTest::keyClicks(editor, "PROBE");
        QTest::keyClick(editor, Qt::Key_Return);
        const auto reg = book->selectedObjectId().toStdString();
        QVERIFY(regmap::findRegister(*controller->workspace(), reg));
        QCOMPARE(regmap::findRegister(*controller->workspace(), reg)->name, std::string("PROBE"));
        click(window, "handbookScopeMenu");
        bool confirmed = false;
        QTimer::singleShot(0, &window, [&] {
            if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
                if (auto* yes = box->button(QMessageBox::Yes)) {
                    confirmed = box->text().contains("Trace") && box->text().contains("Register");
                    yes->click();
                } else {
                    box->reject();
                }
            }
        });
        chooseObjectAction("deleteObject");
        QVERIFY(confirmed);
        QVERIFY(!regmap::findRegister(*controller->workspace(), reg));
        QVERIFY(!regmap::findRegisterBlock(*controller->workspace(), block.toStdString()));
        QCOMPARE(book->currentPage(), page);
        controller->undo();
        QTRY_COMPARE(book->currentBlock(), block);
        QVERIFY(regmap::findRegister(*controller->workspace(), reg));
        QVERIFY(!visible<QWidget>(window, "registerView"));
    }

    void navigationReviewAndSave()
    {
        QTemporaryDir temp;
        const QString path = createProject(temp.path());
        QVERIFY(!path.isEmpty());
        MainWindow window;
        window.resize(1240,790);
        window.show();
        window.activateWindow();
        QVERIFY(window.openProjectPath(path));
        auto* book = window.findChild<RegisterHandbook*>();
        auto* controller = window.findChild<ProjectController*>();
        QVERIFY(book && controller);
        QTRY_VERIFY(book->isVisible());
        auto* pages = visible<QComboBox>(*book,"handbookPage");
        auto* table = visible<QTableWidget>(*book,"handbookRegisterList");
        QVERIFY(pages && table);
        const QString baseline = controller->adoptedRevision();
        QVERIFY(!baseline.isEmpty());
        QTRY_COMPARE(book->selectedObjectId(),QString("uart-ctrl-enable"));
        verifyReadingLayout(*book);
        capture(window,"handbook-reading.png");
        click(*book,"handbookBit","fieldId","uart-ctrl-mode");
        QCOMPARE(book->selectedObjectId(),QString("uart-ctrl-mode"));
        click(*book,"handbookBlockButton","blockId","gpio");
        toggleRegister(table,"gpio-ctrl");
        QCOMPARE(book->selectedObjectId(),QString("gpio"));
        choose(pages,"transfer");
        QCOMPARE(book->selectedObjectId(),QString("dma-ctrl-enable"));
        click(*book,"handbookBit","fieldId","dma-ctrl-count");
        click(*book,"handbookBlockBase");
        auto* sources=visible<QLabel>(*book,"handbookAddressSources");
        QVERIFY(sources && sources->text().contains("0x40010000") && sources->text().contains("0x0100"));
        auto* addr=visible<QLabel>(*book,"handbookRegisterAddress");
        QVERIFY(addr && addr->text().contains("0x40010100"));
        choose(pages,"peripherals");
        QCOMPARE(book->selectedObjectId(),QString("gpio"));
        QVERIFY(!visible<QLabel>(*book,"handbookRegisterAddress"));
        choose(pages,"transfer");
        QCOMPARE(book->selectedObjectId(),QString("dma-ctrl-count"));
        QVERIFY(visible<QLabel>(*book,"handbookAddressSources"));
        choose(pages,"peripherals");
        click(*book,"handbookBlockButton","blockId","uart");
        QCOMPARE(book->selectedObjectId(),QString("uart-ctrl-mode"));
        click(*book,"handbookBlockButton","blockId","gpio");
        QCOMPARE(book->selectedObjectId(),QString("gpio"));

        auto external = *controller->workspace();
        regmap::findField(external,"uart-ctrl-enable")->description = "Enable serial transmission.";
        regmap::findField(external,"dma-ctrl-enable")->description = "Enable memory transfers.";
        regmap::findRegister(external,"dma-ctrl")->resetValue = regmap::UnsignedValue(1);
        QVERIFY(regmap::saveProjectFile(*controller->manifest(),external).empty());
        // MainWindow's file watcher adopts the on-disk edit while the editor is clean.
        QTRY_VERIFY_WITH_TIMEOUT(controller->adoptedRevision()!=baseline,10000);
        QTRY_COMPARE(visible<QPushButton>(window,"handbookChanges")->text(),QString("2 changes"));
        // The external edit changed only the YAML. Wait for inspection of the previous XLSX.
        QTRY_VERIFY_WITH_TIMEOUT(!controller->generationPending(), 30000);
        auto* generated = window.findChild<QTableView*>("generatedView");
        QVERIFY(generated && generated->model()->rowCount() == 1);
        QCOMPARE(generated->model()->index(0, 2).data().toString(), QString("Out of date"));
        QVERIFY(!window.findChild<QWidget*>("resultsPanel")->isVisible());
        click(window,"handbookChanges");
        QCOMPARE(book->selectedObjectId(),QString("uart-ctrl-enable"));
        auto* delta=visible<QLabel>(*book,"handbookDifference");
        QVERIFY(delta && delta->text().contains("Enable this channel.") && delta->text().contains("Enable serial transmission."));
        QVERIFY(delta->toolTip().contains(baseline));
        QVERIFY(!visible<QLabel>(*book,"handbookBaseline"));
        click(*book,"handbookNext");
        QCOMPARE(book->selectedObjectId(),QString("dma-ctrl-enable"));
        delta=visible<QLabel>(*book,"handbookDifference");
        QVERIFY(delta && delta->text().contains("Enable memory transfers.") && delta->text().contains("0x0 → 0x1"));
        QTRY_VERIFY(!window.findChild<QWidget*>("resultsPanel")->isVisible());
        QCoreApplication::processEvents();
        verifyReviewNumber(*book);
        QTRY_VERIFY(delta->height() <= delta->fontMetrics().lineSpacing() * 2 + 4);
        const int lightDetailHeight = table->rowHeight(1);
        capture(window,"handbook-wide.png");
        click(window,"themeButton");
        QTRY_VERIFY(WorkbenchTheme::currentMode() == WorkbenchTheme::Mode::dark);
        QCOMPARE(book->selectedObjectId(),QString("dma-ctrl-enable"));
        verifyReadingLayout(*book);
        verifyReviewNumber(*book);
        QTRY_VERIFY(qAbs(table->rowHeight(1) - lightDetailHeight) <= 8);
        capture(window,"handbook-dark.png");
        click(window,"themeButton");
        QTRY_VERIFY(WorkbenchTheme::currentMode() == WorkbenchTheme::Mode::light);
        click(*book,"handbookBit","fieldId","dma-ctrl-mode");
        auto* picker=visible<QComboBox>(*book,"handbookChangePicker");
        QCOMPARE(book->selectedObjectId(),QString("dma-ctrl-mode"));
        QVERIFY(picker && picker->currentData().toString()=="dma-ctrl-enable");
        click(*book,"handbookPrevious");
        QCOMPARE(book->selectedObjectId(),QString("uart-ctrl-enable"));
        choose(visible<QComboBox>(*book,"handbookChangePicker"),"dma-ctrl-enable");
        QCOMPARE(book->selectedObjectId(),QString("dma-ctrl-enable"));
        click(*book,"handbookDone");
        QCOMPARE(book->selectedObjectId(),QString("gpio"));
        QVERIFY(!visible<QLabel>(*book,"handbookRegisterAddress"));
        choose(pages,"transfer");
        QCOMPARE(book->selectedObjectId(),QString("dma-ctrl-count"));
        click(*book,"handbookBit","fieldId","dma-ctrl-enable");

        click(*book,"handbookEdit");
        auto* editor=visible<QPlainTextEdit>(*book,"handbookDescription");
        QVERIFY(editor);
        editor->setPlainText("Pending field edit");
        choose(pages,"peripherals");
        QCOMPARE(pages->currentData().toString(),QString("transfer"));
        click(*book,"handbookKeepEditing");
        QCOMPARE(editor->toPlainText(),QString("Pending field edit"));
        choose(pages,"peripherals");
        click(*book,"handbookCancel");
        QCOMPARE(book->selectedObjectId(),QString("gpio"));
        QCOMPARE(regmap::findField(*controller->workspace(),"dma-ctrl-enable")->description,std::string("Enable memory transfers."));
        choose(pages,"transfer");
        click(*book,"handbookEdit");
        editor=visible<QPlainTextEdit>(*book,"handbookDescription");
        QVERIFY(editor);
        editor->setPlainText("First applied description");
        choose(pages,"peripherals");
        click(*book,"handbookApply");
        QCOMPARE(book->selectedObjectId(),QString("gpio"));
        QCOMPARE(regmap::findField(*controller->workspace(),"dma-ctrl-enable")->description,std::string("First applied description"));
        choose(pages,"transfer");
        window.resize(550,720);
        QCoreApplication::processEvents();
        QVERIFY2(book->width()<700,qPrintable(QString::number(book->width())));
        QTRY_VERIFY(visible<QComboBox>(*book,"handbookBlock"));
        click(*book,"handbookEdit");
        editor=visible<QPlainTextEdit>(*book,"handbookDescription");
        QVERIFY(editor);
        editor->setFocus();
        editor->selectAll();
        QTest::keyClicks(editor,"Saved from handbook");
        QCOMPARE(QApplication::focusWidget(),static_cast<QWidget*>(editor));
        capture(window,"handbook-narrow-editor.png");
        QTest::keyClick(editor,Qt::Key_S,Qt::ControlModifier);
        QTRY_VERIFY(!book->hasActiveEditor() && !controller->isDirty());
        QVERIFY(regmap::findField(*controller->workspace(),"dma-ctrl-enable")->description=="Saved from handbook");
        controller->finishPendingWorkbookSave();
        window.resize(1240,790);
        verifyReadingLayout(*book);
        QVERIFY(!controller->artifacts().empty());
        QVERIFY(controller->generatedArtifactIsCurrent(0));
        QCOMPARE(generated->model()->index(0, 2).data().toString(), QString("Synchronized"));
        QVERIFY(!window.findChild<QWidget*>("resultsPanel")->isVisible());
        chooseHandbookAction(window, "handbookResults");
        QTRY_VERIFY(generated->isVisible());
        chooseHandbookAction(window, "handbookResults");
        QVERIFY(window.openProjectPath(path));
        QTRY_COMPARE(controller->handbookChanges().size(),size_t(0));
        const auto* reopened = controller->workspace();
        QCOMPARE(regmap::findField(*reopened,"dma-ctrl-enable")->description,std::string("Saved from handbook"));
        QCOMPARE(regmap::findField(*reopened,"uart-ctrl-enable")->description,std::string("Enable serial transmission."));
        book->locateObject("uart-ctrl");
        QCOMPARE(book->selectedObjectId(),QString("uart-ctrl"));
        book->locateObject("uart");
        QCOMPARE(book->selectedObjectId(),QString("uart"));
        book->locateObject("peripherals");
        QCOMPARE(book->selectedObjectId(),QString("peripherals"));
    }

    void editsLocatedObjectsFromTheKeyboard()
    {
        QTemporaryDir temp;
        const auto path = createProject(temp.path());
        MainWindow window;
        window.resize(960, 650);
        window.show();
        window.activateWindow();
        QVERIFY(window.openStartupProjectPath(path, "dma-ctrl-enable"));
        auto* book = window.findChild<RegisterHandbook*>();
        auto* controller = window.findChild<ProjectController*>();
        auto* table = visible<QTableWidget>(window, "handbookRegisterList");
        QVERIFY(book && controller && table);
        QTRY_VERIFY(table->hasFocus());
        QTest::keyClick(table, Qt::Key_Down);
        QCOMPARE(book->selectedObjectId(), QString("dma-ctrl-mode"));
        QTest::keyClick(table, Qt::Key_Up);
        QCOMPARE(book->selectedObjectId(), QString("dma-ctrl-enable"));
        QTest::keyClick(table, Qt::Key_F2);
        auto* editor = visible<QPlainTextEdit>(*book, "handbookDescription");
        QVERIFY(editor && editor->hasFocus());
        QVERIFY(editor->textCursor().hasSelection());
        QTest::keyClicks(editor, "DMA on");
        QTest::keyClick(editor, Qt::Key_Return);
        QTest::keyClicks(editor, "second line");
        QVERIFY(book->hasActiveEditor() && !controller->isDirty());
        QTest::keyClick(editor, Qt::Key_Return, Qt::ControlModifier);
        QTRY_VERIFY(!book->hasActiveEditor() && controller->isDirty());
        QTest::keyClick(window.focusWidget(), Qt::Key_Z, Qt::ControlModifier);
        QTRY_VERIFY(!controller->isDirty());
        QTest::keyClick(window.focusWidget(), Qt::Key_Y, Qt::ControlModifier);
        QTRY_VERIFY(controller->isDirty());
        book->locateObject("uart-ctrl");
        table->setFocus();
        QTest::keyClick(table, Qt::Key_F2);
        auto* name = visible<QLineEdit>(*book, "handbookName");
        QVERIFY(name && name->hasFocus());
        QTest::keyClicks(name, "PORT_CONTROL");
        QTest::keyClick(name, Qt::Key_Return);
        QTest::keyClick(table, Qt::Key_S, Qt::ControlModifier);
        QTRY_VERIFY(!controller->isDirty());
        controller->finishPendingWorkbookSave();
        QVERIFY(controller->generatedArtifactIsCurrent(0));
        ProjectController reopened;
        QVERIFY(reopened.openProject(path));
        const auto& ws = *reopened.workspace();
        QCOMPARE(regmap::findRegister(ws, "uart-ctrl")->name, std::string("PORT_CONTROL"));
        QCOMPARE(regmap::findField(ws, "dma-ctrl-enable")->description, std::string("DMA on\nsecond line"));
        QCOMPARE(regmap::findField(ws, "uart-ctrl-enable")->description, std::string("Enable this channel."));
        QVERIFY(!visible<QWidget>(window, "registerView"));
    }

    void keepsBlockIdentityWhenMovingAndCopying()
    {
        QTemporaryDir temp;
        const auto path = createProject(temp.path());
        MainWindow window;
        window.resize(1080, 760);
        window.show();
        QVERIFY(window.openProjectPath(path));
        auto* book = window.findChild<RegisterHandbook*>();
        auto* controller = window.findChild<ProjectController*>();
        QVERIFY(book && controller);
        const auto run = [&](const char* command) {
            click(window, "handbookScopeMenu");
            chooseObjectAction(command);
        };
        const auto initial = controller->undoDepth();
        run("moveBlockToPage");
        QCOMPARE(controller->undoDepth(), initial);
        QCOMPARE(book->currentPage(), QString("peripherals"));
        QCOMPARE(book->currentBlock(), QString("uart"));
        run("copyHierarchyContextAction");
        run("pasteHierarchyContextAction");
        QTRY_COMPARE(controller->undoDepth(), initial + 1);
        const QString copy = book->currentBlock();
        QVERIFY(!copy.isEmpty() && copy != "uart");
        const auto* copied = regmap::findRegisterBlock(*controller->workspace(), copy.toStdString());
        QVERIFY(copied);
        QCOMPARE(copied->registers.size(), size_t(3));
        QVERIFY(copied->registers.front().id != "uart-ctrl");
        run("moveBlockToPage");
        QTRY_COMPARE(book->currentPage(), QString("transfer"));
        QCOMPARE(book->currentBlock(), copy);
        QCOMPARE(book->selectedObjectId(), copy);
        QCOMPARE(controller->workspace()->addressSpaces.back().blocks.back().id, copy.toStdString());
        controller->undo();
        QTRY_COMPARE(book->currentPage(), QString("peripherals"));
        QCOMPARE(book->currentBlock(), copy);
        QCOMPARE(controller->workspace()->addressSpaces.back().blocks.size(), size_t(2));
        QVERIFY(!visible<QWidget>(window, "registerView"));
    }

    void coordinatesSessionNavigationAndRangeEditing()
    {
        QTemporaryDir temp;
        const QString path = createProject(temp.path());
        QVERIFY(!path.isEmpty());
        MainWindow window;
        window.show();
        QVERIFY(window.openStartupProjectPath(path, "dma-ctrl-mode"));
        auto* book = window.findChild<RegisterHandbook*>();
        auto* controller = window.findChild<ProjectController*>();
        QVERIFY(book && controller && book->isVisible());
        QCOMPARE(book->selectedObjectId(), QString("dma-ctrl-mode"));
        QJsonObject locate{{"project",path},{"expect",controller->adoptedRevision()},{"select","uart-ctrl-mode"}};
        click(*book, "handbookEdit");
        auto* editor = visible<QPlainTextEdit>(*book, "handbookDescription");
        QVERIFY(editor);
        editor->setPlainText("Pending handbook edit");
        QCOMPARE(window.guiSession(locate).value("error_code").toString(), QString("active_editor"));
        QString reason;
        QVERIFY(!window.openProjectForSuite(path, "uart-ctrl-mode", &reason));
        chooseHandbookAction(window, "editRegisterRangeAction");
        click(*book, "handbookKeepEditing");
        QCOMPARE(editor->toPlainText(), QString("Pending handbook edit"));
        chooseHandbookAction(window, "editRegisterRangeAction");
        click(*book, "handbookCancel");
        QTRY_VERIFY(visible<QWidget>(window, "registerView"));
        QVERIFY(book->isVisible() && !controller->isDirty());
        click(window, "closeRegisterRange");
        QTRY_VERIFY(!visible<QWidget>(window, "registerView"));
        QVERIFY(book->isVisible());
        const auto result = window.guiSession(locate);
        QVERIFY2(result.value("ok").toBool(), qPrintable(result.value("error").toString()));
        QCOMPARE(result.value("selected_id").toString(), QString("uart-ctrl-mode"));
    }

    void uartReferenceLayoutAndReturnFromReview()
    {
        QTemporaryDir temp;
        ProjectController fixture;
        const auto path = QDir(temp.path()).filePath("uart_bridge.regmap.yaml");
        QVERIFY(fixture.createProject(path));
        QVERIFY(fixture.editWorkspace("UART reference", [](regmap::Workspace& ws) {
            using enum regmap::AccessMode;
            ws.name = "uart_bridge";
            ws.addressSpaces.clear();
            auto& page = ws.addressSpaces.emplace_back();
            page.id = "peripherals";
            page.name = "Peripherals";
            page.baseAddress = 0x40000000;
            for (auto name : {"UART", "GPIO", "Timer"}) {
                auto& block = page.blocks.emplace_back();
                block.id = name;
                block.name = name;
                block.size = 256;
                block.baseAddress = (page.blocks.size() - 1) * 256;
            }
            auto& regs = page.blocks.front().registers;
            auto add = [](auto& regs, const char* name, const char* purpose, regmap::AccessMode access, std::uint64_t reset) -> regmap::Register& {
                auto& reg = regs.emplace_back();
                reg.id = reg.name = name;
                reg.description = purpose;
                reg.offset = (regs.size() - 1) * 4;
                reg.access = access;
                reg.resetValue = regmap::UnsignedValue(reset);
                return reg;
            };
            auto field = [](regmap::Register& reg, const char* name, std::uint32_t high, std::uint32_t low,
                            regmap::AccessMode access, const char* description) {
                reg.type = regmap::FieldType::structure;
                auto& field = reg.fields.emplace_back();
                field.id = field.name = name;
                field.msb = high;
                field.lsb = low;
                field.softwareAccess = access;
                if (access == readOnly) {
                    field.hardwareAccess = writeOnly;
                    field.writeSideEffect = regmap::WriteSideEffect::none;
                }
                field.description = description;
            };
            auto& ctrl = add(regs, "CTRL", "Configure and start the controller", readWrite, 0);
            field(ctrl, "mode", 2, 1, readWrite, "Select normal, loopback, or listen-only operation.");
            field(ctrl, "start", 0, 0, writeOnly, "Write 1 to start a transmit operation.");
            auto& status = add(regs, "STATUS", "Read transmitter and receiver state", readOnly, 2);
            field(status, "rx_valid", 2, 2, readOnly, "A received byte is available.");
            field(status, "tx_ready", 1, 1, readOnly, "The transmitter can accept a byte.");
            field(status, "busy", 0, 0, readOnly, "A transmission is in progress.");
            field(add(regs, "BAUD_DIV", "Set the baud-rate divider", readWrite, 26),
                  "divisor", 15, 0, readWrite, "Divide the input clock to set the baud rate.");
            field(add(regs, "TXDATA", "Write the next transmit byte", writeOnly, 0),
                  "txdata_byte", 7, 0, writeOnly, "Byte to enqueue for transmission.");
            field(add(regs, "RXDATA", "Read the next received byte", readOnly, 0),
                  "rxdata_byte", 7, 0, readOnly, "Oldest byte in the receive FIFO.");
            auto& transfer = ws.addressSpaces.emplace_back();
            transfer.id = "transfer";
            transfer.name = "Data transfer";
            transfer.baseAddress = 0x40010000;
            for (const auto* name : {"DMA", "FIFO"}) {
                auto& block = transfer.blocks.emplace_back();
                block.id = block.name = name;
                block.size = 256;
                block.baseAddress = transfer.blocks.size() * 256;
            }
            auto& dma = transfer.blocks.front().registers;
            auto& dmaCtrl = add(dma, "CTRL", "Enable the transfer engine", readWrite, 0);
            dmaCtrl.id = "dma-ctrl";
            field(dmaCtrl, "enable", 0, 0, readWrite, "Allow the DMA engine to service transfer requests.");
            dmaCtrl.fields.front().id = "dma-enable";
            field(dmaCtrl, "burst", 2, 1, readWrite, "Select the maximum burst length.");
            field(add(dma, "LENGTH", "Set the transfer size in bytes", readWrite, 0),
                  "bytes", 15, 0, readWrite, "Number of bytes in the next transfer.");
            auto& dmaStatus = add(dma, "STATUS", "Read transfer completion", readOnly, 0);
            dmaStatus.id = "dma-status";
            field(dmaStatus, "done", 0, 0, readOnly, "The programmed transfer has completed.");
        }));
        QVERIFY2(!fixture.hasProjectErrors(), fixture.diagnostics().empty() ? "" : fixture.diagnostics().front().message.c_str());
        fixture.save();
        fixture.finishPendingWorkbookSave();
        QVERIFY(!fixture.isDirty());

        MainWindow window;
        window.resize(1024, 720);
        window.show();
        window.activateWindow();
        QVERIFY(window.openStartupProjectPath(path, "tx_ready"));
        auto* book = visible<RegisterHandbook>(window, "registerHandbook");
        auto* controller = window.findChild<ProjectController*>();
        QVERIFY(book && controller);
        auto external = *controller->workspace();
        auto& ctrl = *regmap::findRegister(external, "CTRL");
        regmap::Field enable;
        enable.name = "enable";
        enable.id = "uart-enable";
        enable.msb = enable.lsb = 3;
        enable.description = "Enable the UART controller.";
        ctrl.fields.insert(ctrl.fields.begin(), enable);
        const auto original = regmap::ui::inspectWorkspace(*controller->workspace());
        const auto inserted = regmap::ui::inspectWorkspace(external);
        QCOMPARE(regmap::ui::inspectHandbookChanges(original, inserted).size(), std::size_t{1});
        const auto removed = regmap::ui::inspectHandbookChanges(inserted, original);
        QCOMPARE(removed.size(), std::size_t{1});
        QVERIFY(removed.front().differences.first().contains("Removed field"));
        std::swap(ctrl.fields[1], ctrl.fields[2]);
        const auto reordered = regmap::ui::inspectHandbookChanges(inserted, regmap::ui::inspectWorkspace(external));
        QCOMPARE(reordered.size(), std::size_t{2});
        QVERIFY(reordered.front().differences.first().contains("Order"));
        std::swap(ctrl.fields[1], ctrl.fields[2]);
        regmap::findRegister(external, "dma-ctrl")->resetValue = regmap::UnsignedValue(1);
        QVERIFY(regmap::saveProjectFile(*controller->manifest(),external).empty());
        auto* changes = visible<QPushButton>(window, "handbookChanges");
        QVERIFY(changes);
        QTRY_VERIFY_WITH_TIMEOUT(changes->isEnabled(), 10000);
        QCOMPARE(changes->text(), QString("2 changes"));
        QCOMPARE(book->selectedObjectId(), QString("tx_ready"));
        auto* address = visible<QLabel>(*book, "handbookRegisterAddress");
        QVERIFY(address && address->text() == "Address 0x40000004    Reset 0x00000002");
        auto* bit = visible<QAbstractButton>(*book, "handbookBit", "fieldId", "tx_ready");
        QVERIFY(bit && bit->isChecked());
        capture(window, "uart-reference.png");
        click(window, "themeButton");
        capture(window, "uart-dark.png");
        click(window, "themeButton");
        window.resize(320, 860);
        auto* table = visible<QTableWidget>(*book,"handbookRegisterList");
        QVERIFY(table);
        QTRY_VERIFY(table->isColumnHidden(2) && table->rowHeight(1) > 50);
        verifyReadingLayout(*book);
        auto* base = visible<QPushButton>(*book, "handbookBlockBase");
        auto* pages = visible<QComboBox>(*book, "handbookPage");
        auto* blocks = visible<QComboBox>(*book, "handbookBlock");
        QVERIFY(base && pages && blocks);
        QTRY_VERIFY(containedIn(*base, *book) && base->mapTo(book, QPoint{}).y() > pages->mapTo(book, QPoint(0,pages->height())).y());
        QVERIFY(containedIn(*blocks, *book));
        QVERIFY(!pages->geometry().intersects(blocks->geometry()));
        QVERIFY(!visible<QPushButton>(window, "handbookSearch"));
        capture(window, "uart-narrow.png");
        chooseHandbookAction(window, "handbookMenuSearch");
        QTRY_VERIFY(visible<QLineEdit>(window, "globalSearchEdit"));
        auto* input = visible<QLineEdit>(window, "globalSearchEdit");
        QVERIFY(input);
        QCOMPARE(window.focusWidget(), input);
        QTRY_VERIFY_WITH_TIMEOUT(input->hasFocus(), 1200);
        QTRY_VERIFY(containedIn(*input, *input->parentWidget()));
        capture(window, "uart-narrow-search.png");
        QCoreApplication::processEvents();
        QVERIFY2(input->hasFocus(), qPrintable(QApplication::focusWidget() ? QApplication::focusWidget()->objectName() : "No focus"));
        QTest::keyClick(input, Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!visible<QWidget>(window, "windowSearch"), 1500);
        click(window, "handbookChanges");
        QCOMPARE(book->selectedObjectId(), QString("uart-enable"));
        verifyReviewNumber(*book);
        auto* added = visible<QLabel>(*book, "handbookDifference");
        QVERIFY(added && added->text().contains("enable [3]"));
        auto* done = visible<QPushButton>(*book, "handbookDone");
        QVERIFY(done);
        QTRY_VERIFY(containedIn(*done, *done->parentWidget()) && done->y() >= added->geometry().bottom());
        capture(window, "uart-narrow-review.png");
        chooseHandbookAction(window, "handbookMenuTheme");
        capture(window, "uart-narrow-dark-review.png");
        chooseHandbookAction(window, "handbookMenuTheme");
        window.resize(1024, 720);
        QTRY_VERIFY(!table->isColumnHidden(2));
        QTRY_VERIFY(done->geometry().intersects(QRect(done->x(), added->y(), done->width(), added->height())));
        capture(window, "uart-review.png");
        click(*book, "handbookNext");
        QCOMPARE(book->selectedObjectId(), QString("dma-enable"));
        auto* delta = visible<QLabel>(*book, "handbookDifference");
        QVERIFY(delta && delta->text().contains("0x0 → 0x1"));
        window.resize(736, 720);
        capture(window, "uart-736-review.png");
        click(*book, "handbookPrevious");
        QCOMPARE(book->selectedObjectId(), QString("uart-enable"));
        window.resize(1024, 720);
        click(window, "handbookDone");
        QCOMPARE(book->selectedObjectId(), QString("tx_ready"));
        click(*book, "handbookBlockButton", "blockId", "Timer");
        QCOMPARE(book->selectedObjectId(), QString("Timer"));
        click(*book, "handbookBlockButton", "blockId", "UART");
        QCOMPARE(book->selectedObjectId(), QString("tx_ready"));

        window.resize(1024, 330);
        click(*book, "handbookBlockBase");
        auto* scroll = table->verticalScrollBar();
        QTRY_VERIFY(scroll->maximum() > 80);
        const int offset = table->rowHeight(0);
        scroll->setValue(offset);
        QCoreApplication::processEvents();
        QCOMPARE(scroll->value(), offset);
        capture(window, "uart-scroll-before.png");
        click(window, "handbookChanges");
        click(*book, "handbookNext");
        QCOMPARE(book->selectedObjectId(), QString("dma-enable"));
        click(*book, "handbookDone");
        QTRY_COMPARE(book->selectedObjectId(), QString("tx_ready"));
        QCOMPARE(pages->currentData().toString(), QString("peripherals"));
        QCOMPARE(blocks->currentData().toString(), QString("UART"));
        QVERIFY(visible<QLabel>(*book, "handbookAddressSources"));
        QCoreApplication::processEvents();
        QTRY_COMPARE(scroll->value(), offset);
        capture(window, "uart-scroll-done.png");
        QCOMPARE(scroll->value(), offset);

        window.resize(320, 860);
        QTRY_VERIFY(table->isColumnHidden(2));
        chooseHandbookAction(window, "handbookMenuSearch");
        QTRY_VERIFY(input->hasFocus());
        QTest::keyClicks(input, "BAUD_DIV");
        QTRY_VERIFY(containedIn(*input->parentWidget(), *input->parentWidget()->parentWidget()));
        QVERIFY(!input->parentWidget()->geometry().intersects(window.findChild<QPushButton*>("handbookSearch")->parentWidget()->geometry()));
        QTest::keyClick(input, Qt::Key_Return);
        QTRY_COMPARE_WITH_TIMEOUT(book->selectedObjectId(), QString("BAUD_DIV"), 2000);
    }

    void narrowLongNamesAndPendingNavigation()
    {
        QTemporaryDir temp;
        auto path = createProject(temp.path());
        ProjectController fixture;
        QVERIFY(fixture.openProject(path));
        QVERIFY(fixture.editWorkspace("Long names", [](regmap::Workspace& ws) {
            ws.name = "Input capture and peripheral control";
            ws.addressSpaces[0].name = "Configurable peripheral inputs";
            ws.addressSpaces[0].blocks[0].name = "UART_RECEIVER_WITH_MULTIPLE_CHANNELS";
            auto* reg = regmap::findRegister(ws,"uart-ctrl");
            reg->name = "RX_CHANNEL_INTERRUPT_ENABLE_MASK";
            reg->description = "Enable receiver interrupts for all active channels.\n"
                               "A long register description with an explicit line break.";
            reg->fields[0].name = "enable_rx_channel_interrupt";
            reg->fields[0].description = "Read RX_INTERRUPT_ENABLE_FOR_CHANNELS_0_TO_31 before updating this value.";
            auto* divider = regmap::findRegister(ws, "uart-div");
            divider->fields.resize(1);
            divider->fields.front().msb = 31;
            divider->resetValue = regmap::UnsignedValue(0xFFFFFFFFu);
        }));
        QVERIFY(!fixture.hasProjectErrors());
        fixture.save();
        fixture.finishPendingWorkbookSave();
        MainWindow window;
        window.resize(320, 900);
        window.show();
        window.activateWindow();
        QVERIFY(window.openStartupProjectPath(path, "uart-ctrl-enable"));
        auto* book = visible<RegisterHandbook>(window, "registerHandbook");
        QVERIFY(book);
        auto* table = visible<QTableWidget>(*book, "handbookRegisterList");
        auto* field = visible<QAbstractButton>(*book, "handbookFieldPick", "fieldId", "uart-ctrl-enable");
        auto* pages = visible<QComboBox>(*book, "handbookPage");
        auto* blocks = visible<QComboBox>(*book, "handbookBlock");
        QVERIFY(table && field && pages && blocks);
        QTRY_VERIFY(table->isColumnHidden(2));
        QTRY_VERIFY(table->rowHeight(0) >= 100);
        QTRY_VERIFY(containedIn(*blocks, *book) && containedIn(*pages, *book));
        QCOMPARE(blocks->toolTip(), blocks->currentText());
        QCOMPARE(pages->toolTip(), pages->currentText());
        capture(window, "long-narrow.png");
        QTRY_VERIFY(field->width() > 60 && field->height() >= field->heightForWidth(field->width()));
        click(*book, "handbookEdit");
        auto* editor = visible<QPlainTextEdit>(*book, "handbookDescription");
        QVERIFY(editor);
        editor->setPlainText("Unsaved text");
        choose(pages, "transfer");
        auto* stay = visible<QPushButton>(*book, "handbookKeepEditing");
        auto* apply = visible<QPushButton>(*book, "handbookApply");
        auto* discard = visible<QPushButton>(*book, "handbookCancel");
        QVERIFY(stay && apply && discard);
        QTRY_VERIFY(apply->hasFocus());
        capture(window, "long-narrow-guard.png");
        QVERIFY(containedIn(*blocks, *book) && !pages->geometry().intersects(blocks->geometry()));
        for (auto* button : {stay, apply, discard}) {
            QTRY_VERIFY(containedIn(*button, *button->parentWidget()));
            QVERIFY(button->width() >= button->sizeHint().width());
            QVERIFY(button->height() >= button->sizeHint().height());
        }
        QVERIFY(containedIn(*stay, *table->cellWidget(1, 0)));
        click(*book, "handbookKeepEditing");
        QCOMPARE(editor->toPlainText(), QString("Unsaved text"));
        QCOMPARE(book->selectedObjectId(), QString("uart-ctrl-enable"));
        window.resize(1024, 720);
        QTRY_VERIFY(!table->isColumnHidden(2));
        QCOMPARE(editor->toPlainText(), QString("Unsaved text"));
        choose(pages, "transfer");
        click(*book, "handbookCancel");
        QCOMPARE(book->selectedObjectId(), QString("dma-ctrl-enable"));
        choose(pages, "peripherals");
        QCOMPARE(book->selectedObjectId(), QString("uart-ctrl-enable"));
        capture(window, "long-wide.png");
        click(*book, "handbookEdit");
        auto* reset = visible<QLineEdit>(*book, "handbookReset");
        QVERIFY(reset);
        reset->setText("2");
        choose(pages, "transfer");
        click(*book, "handbookApply");
        QVERIFY(visible<QLabel>(*book, "handbookFieldError"));
        QCOMPARE(book->selectedObjectId(), QString("uart-ctrl-enable"));
        reset->setText("1");
        click(*book, "handbookApply");
        QTRY_COMPARE(book->selectedObjectId(), QString("dma-ctrl-enable"));
        QVERIFY(window.findChild<ProjectController*>()->isDirty());
        book->locateObject("uart-div-enable");
        window.resize(320, 840);
        QTRY_VERIFY(table->isColumnHidden(2));
        // A queued refresh after applying the edit can replace the detail widget.
        const auto fullResetVisible = [&] {
            auto* row = visible<QWidget>(*book, "handbookFieldRow", "fieldId", "uart-div-enable");
            if (!row) return false;
            for (auto* label : row->findChildren<QLabel*>())
                if (label->text().toUpper() == "0XFFFFFFFF")
                    return label->width() >= label->fontMetrics().horizontalAdvance(label->text());
            return false;
        };
        QTRY_VERIFY_WITH_TIMEOUT(fullResetVisible(), 2000);
        capture(window, "long-reset.png");
    }

    void visuallyGroupsFieldsUnderTheirRegister()
    {
        QTemporaryDir temp;
        const QString path = createProject(temp.path());
        QVERIFY(!path.isEmpty());
        MainWindow window;
        window.resize(1240, 790);
        window.show();
        window.activateWindow();
        QVERIFY(window.openProjectPath(path));
        auto* book = visible<RegisterHandbook>(window, "registerHandbook");
        QVERIFY(book);
        auto* table = visible<QTableWidget>(*book, "handbookRegisterList");
        QVERIFY(table);
        toggleRegister(table, "uart-stat");
        click(*book, "handbookFieldPick", "fieldId", "uart-stat-mode");
        QCOMPARE(book->selectedObjectId(), QString("uart-stat-mode"));
        QCoreApplication::processEvents();
        verifyStatusFields(*table);
        capture(window, "handbook-hierarchy.png");
        QVERIFY(!window.statusBar()->isVisible());
        QVERIFY(!visible<QLabel>(window, "handbookProject"));
        QVERIFY(!visible<QWidget>(window, "windowSearch"));
        QVERIFY(visible<QLabel>(window, "workspaceDocument")->text().contains("Serial bridge"));
        window.resize(1024, 760);
        QTRY_VERIFY(table->width() >= 940 && table->width() <= 960);
        QVERIFY(table->mapTo(&window, QPoint()).y() < 90);
        auto* base = visible<QPushButton>(window, "handbookBlockBase");
        QVERIFY(base && base->mapTo(&window, QPoint()).x() < window.width() / 2);
        capture(window, "handbook-1024.png");
        click(window, "handbookSearch");
        auto* search = visible<QLineEdit>(window, "globalSearchEdit");
        QTRY_VERIFY(search && search->hasFocus());
        QTest::keyClick(search, Qt::Key_Escape);
        QTRY_VERIFY(!visible<QWidget>(window, "windowSearch"));
        QCOMPARE(book->selectedObjectId(), QString("uart-stat-mode"));

        auto* controller = window.findChild<ProjectController*>();
        QVERIFY(controller);
        auto external = *controller->workspace();
        regmap::findField(external, "dma-ctrl-enable")->description = "Enable DMA requests.";
        QVERIFY(regmap::saveProjectFile(*controller->manifest(), external).empty());
        QTRY_VERIFY_WITH_TIMEOUT(visible<QPushButton>(window, "handbookChanges")->isEnabled(), 10000);
        click(window, "handbookChanges");
        QCOMPARE(book->selectedObjectId(), QString("dma-ctrl-enable"));
        click(*book, "handbookDone");
        QCOMPARE(book->selectedObjectId(), QString("uart-stat-mode"));
        QTRY_COMPARE(QApplication::focusWidget(), visible<QPushButton>(window, "handbookChanges"));
        window.resize(550, 720);
        QTRY_VERIFY(visible<QComboBox>(*book, "handbookBlock"));
        verifyStatusFields(*table);
        capture(window, "handbook-hierarchy-narrow.png");

        toggleRegister(table, "uart-stat");
        QTRY_COMPARE(table->rowCount(), 3);
        QVERIFY(!visible<QWidget>(*book, "handbookFieldGroup"));
        QVERIFY(!visible<QWidget>(*book, "handbookFieldPick"));
        QCOMPARE(table->currentRow(), 1);
        QCOMPARE(QApplication::focusWidget(), static_cast<QWidget*>(table));
        QTest::keyClick(table, Qt::Key_Return);
        QTRY_COMPARE(table->rowCount(), 4);
        verifyStatusFields(*table);
    }
};
QTEST_MAIN(HandbookTests)
#include "handbook_tests.moc"
