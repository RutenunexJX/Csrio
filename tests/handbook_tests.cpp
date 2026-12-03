#include "main_window.hpp"
#include "project_controller.hpp"
#include "register_handbook.hpp"
#include "regmap/core/serialization.hpp"
#include "workbench_controls.hpp"

#include <QAbstractButton>
#include <QComboBox>
#include <QDir>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QStyleOptionComboBox>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTest>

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
    QCoreApplication::processEvents();
    QVERIFY(window.grab().save(QDir(dir).filePath(file), "PNG"));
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
    QTRY_VERIFY_WITH_TIMEOUT(visible<QAbstractButton>(window, name, property, value), 1500);
    auto* button = visible<QAbstractButton>(window, name, property, value);
    QVERIFY2(button, name);
    QVERIFY(button->isEnabled());
    QTest::mouseClick(button, Qt::LeftButton);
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
    auto* title = visible<QLabel>(*detail, "handbookFieldsTitle");
    QVERIFY(group && title);
    QCOMPARE(title->text(), QStringLiteral("Fields"));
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
    QVERIFY(fieldOrigin.x() >= owner.left() + 2 * name->fontMetrics().height());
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
        QTRY_COMPARE(visible<QPushButton>(*book,"handbookChanges")->text(),QString("2 changes"));
        click(*book,"handbookChanges");
        QCOMPARE(book->selectedObjectId(),QString("uart-ctrl-enable"));
        auto* delta=visible<QLabel>(*book,"handbookDifference");
        QVERIFY(delta && delta->text().contains("Enable this channel.") && delta->text().contains("Enable serial transmission."));
        QVERIFY(visible<QLabel>(*book,"handbookBaseline")->toolTip().contains(baseline));
        click(*book,"handbookNext");
        QCOMPARE(book->selectedObjectId(),QString("dma-ctrl-enable"));
        delta=visible<QLabel>(*book,"handbookDifference");
        QVERIFY(delta && delta->text().contains("Enable memory transfers.") && delta->text().contains("0x0 → 0x1"));
        QTRY_VERIFY(!window.findChild<QWidget*>("resultsPanel")->isVisible());
        QCoreApplication::processEvents();
        verifyReviewNumber(*book);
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
        click(window,"resultsToggleButton");
        QTRY_VERIFY(window.findChild<QWidget*>("generatedView")->isVisible());
        click(window,"resultsToggleButton");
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

    void coordinatesSessionNavigationAndWorkbenchSwitch()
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
        click(window, "switchProjectView");
        click(*book, "handbookKeepEditing");
        QCOMPARE(editor->toPlainText(), QString("Pending handbook edit"));
        click(window, "switchProjectView");
        click(*book, "handbookCancel");
        QVERIFY(!book->isVisible() && !controller->isDirty());
        click(window, "switchProjectView");
        QVERIFY(book->isVisible());
        const auto result = window.guiSession(locate);
        QVERIFY2(result.value("ok").toBool(), qPrintable(result.value("error").toString()));
        QCOMPARE(result.value("selected_id").toString(), QString("uart-ctrl-mode"));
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

        auto* controller = window.findChild<ProjectController*>();
        QVERIFY(controller);
        auto external = *controller->workspace();
        regmap::findField(external, "dma-ctrl-enable")->description = "Enable DMA requests.";
        QVERIFY(regmap::saveProjectFile(*controller->manifest(), external).empty());
        QTRY_VERIFY_WITH_TIMEOUT(visible<QPushButton>(*book, "handbookChanges")->isEnabled(), 10000);
        click(*book, "handbookChanges");
        QCOMPARE(book->selectedObjectId(), QString("dma-ctrl-enable"));
        click(*book, "handbookDone");
        QCOMPARE(book->selectedObjectId(), QString("uart-stat-mode"));
        QTRY_COMPARE(QApplication::focusWidget(), visible<QPushButton>(*book, "handbookChanges"));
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
