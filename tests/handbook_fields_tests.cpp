#include "handbook_fields.hpp"
#include "project_controller.hpp"
#include "workbench_controls.hpp"

#include <QAbstractButton>
#include <QApplication>
#include <QCheckBox>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTemporaryDir>
#include <QTest>

namespace {
bool loadFixture(ProjectController& controller)
{
    return controller.beginUntitled() && controller.editWorkspace("Fixture", [](regmap::Workspace& ws) {
        regmap::Field mode;
        mode.id = "mode-a";
        mode.name = "MODE";
        mode.msb = 1;
        mode.type = regmap::FieldType::enumeration;
        mode.description = "Original field";
        regmap::EnumValue off, on;
        off.id = "enum-off"; off.name = "OFF";
        on.id = "enum-on"; on.name = "ON"; on.value = regmap::UnsignedValue(2);
        mode.enumValues = {off, on};
        regmap::Field rate;
        rate.id = "rate-a"; rate.name = "RATE"; rate.lsb = 4; rate.msb = 7;
        regmap::Register reg;
        reg.id = "reg-a"; reg.name = "CTRL"; reg.type = regmap::FieldType::structure;
        reg.resetValue = regmap::UnsignedValue(0x50);
        reg.fields = {mode, rate};
        regmap::RegisterBlock block;
        block.id = "block-a"; block.name = "UART"; block.registers = {reg}; block.size = 0x100;
        regmap::AddressSpace page;
        page.id = "page-a"; page.name = "IO"; page.blocks = {block};
        ws.addressSpaces = {page};
    });
}

template<class Widget>
Widget* visible(QWidget& fields, const char* name)
{
    for (auto* item : fields.findChildren<Widget*>(QString::fromLatin1(name)))
        if (item->isVisibleTo(&fields)) return item;
    return nullptr;
}
}

class HandbookFieldsTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { WorkbenchControls::initialize(*qApp); }

    void preservesUntouchedDescription()
    {
        QTemporaryDir directory;
        ProjectController controller;
        QVERIFY(loadFixture(controller));
        const auto original = QStringLiteral("10\u00a0MHz\r\nSecond\u2028line").toStdString();
        QVERIFY(controller.editWorkspace("Set original description", [&](auto& w) {
            regmap::findField(w, "mode-a")->description = original;
        }));
        const auto path = directory.filePath("spacing.regmap.yaml");
        QVERIFY(controller.createProject(path));
        controller.finishPendingWorkbookSave();
        QVERIFY(!controller.isDirty());
        const auto depth = controller.undoDepth();
        HandbookFields fields(controller, QStringLiteral("reg-a"));
        fields.selectField(QStringLiteral("mode-a"));
        fields.show();
        const auto edit = [&] {
            auto* button = visible<QPushButton>(fields, "handbookEdit");
            QVERIFY(button);
            button->click();
        };
        edit();
        QVERIFY(fields.applyEditor());
        QCOMPARE(controller.undoDepth(), depth);
        QVERIFY(!controller.isDirty());
        edit();
        bool navigated = false;
        fields.requestNavigation([&]{navigated = true;});
        QVERIFY(navigated);
        edit();
        auto* reset = visible<QLineEdit>(fields, "handbookReset");
        QVERIFY(reset);
        reset->setText("2");
        QVERIFY(fields.applyEditor());
        QCOMPARE(controller.undoDepth(), depth + 1);
        QCOMPARE(regmap::findField(*controller.workspace(), "mode-a")->description, original);
        QCOMPARE(regmap::findRegister(*controller.workspace(), "reg-a")->resetValue->toUInt64().value(), 0x52u);
        controller.save();
        controller.finishPendingWorkbookSave();
        QVERIFY(!controller.isDirty());
        ProjectController reopened;
        QVERIFY(reopened.openProject(path));
        const auto* field = regmap::findField(*reopened.workspace(), "mode-a");
        QVERIFY(field && field->resetValue);
        QCOMPARE(field->description, original);
        QCOMPARE(field->resetValue->toUInt64().value(), 2u);
    }

    void atomicFieldEditUsesRealValidation()
    {
        ProjectController controller;
        QVERIFY(loadFixture(controller));
        QVERIFY(!controller.hasProjectErrors());
        HandbookFields fields(controller, QStringLiteral("reg-a"));
        fields.resize(750, 340);
        fields.selectField(QStringLiteral("mode-a"));
        fields.show();
        const auto undoDepth = controller.undoDepth();
        auto* edit = visible<QPushButton>(fields, "handbookEdit");
        QVERIFY(edit);
        edit->click();
        auto* reset = visible<QLineEdit>(fields, "handbookReset");
        auto* description = visible<QPlainTextEdit>(fields, "handbookDescription");
        QVERIFY(reset && description);
        reset->setText("0x4");
        description->setPlainText("Updated\nsecond line");
        QVERIFY(!fields.applyEditor());
        QCOMPARE(description->toPlainText(), QString("Updated\nsecond line"));
        reset->setText("1");
        QVERIFY(!fields.applyEditor());
        auto* error = visible<QLabel>(fields, "handbookFieldError");
        QVERIFY(error && error->text().contains("RM3043"));
        QCOMPARE(controller.undoDepth(), undoDepth);
        QCOMPARE(regmap::findField(*controller.workspace(), "mode-a")->description, std::string("Original field"));
        reset->setText("0x2");
        QVERIFY(fields.applyEditor());
        QVERIFY(!fields.editing());
        QCOMPARE(controller.undoDepth(), undoDepth+1);
        QCOMPARE(regmap::findRegister(*controller.workspace(), "reg-a")->resetValue->toUInt64().value(), 0x52u);
        QCOMPARE(regmap::findField(*controller.workspace(), "rate-a")->resetValue->toUInt64().value(), 5u);
        QCOMPARE(regmap::findField(*controller.workspace(), "mode-a")->description, std::string("Updated\nsecond line"));
        controller.undo();
        QCOMPARE(regmap::findRegister(*controller.workspace(), "reg-a")->resetValue->toUInt64().value(), 0x50u);
        QCOMPARE(regmap::findField(*controller.workspace(), "mode-a")->description, std::string("Original field"));
    }

    void guardedFieldNavigationAndRuler()
    {
        ProjectController controller;
        QVERIFY(loadFixture(controller));
        HandbookFields fields(controller, QStringLiteral("reg-a"));
        fields.resize(440, 380);
        fields.show();
        fields.selectField(QStringLiteral("mode-a"));
        auto* edit = visible<QPushButton>(fields, "handbookEdit");
        QVERIFY(edit);
        QTest::mouseClick(edit, Qt::LeftButton);
        auto* desc = visible<QPlainTextEdit>(fields, "handbookDescription");
        QVERIFY(desc);
        desc->setPlainText("Local draft");
        int visits = 0;
        const auto next = [&] { ++visits; fields.selectField(QStringLiteral("rate-a")); };
        connect(&fields, &HandbookFields::fieldRequested, &fields, [&](const QString& id) {
            QCOMPARE(id, QString("rate-a"));
            fields.requestNavigation(next);
        });
        QAbstractButton *modeBit = nullptr, *rateBit = nullptr;
        for (auto* b : fields.findChildren<QAbstractButton*>("handbookBit")) {
            if (b->property("fieldId") == "mode-a") modeBit = b;
            if (b->property("fieldId") == "rate-a") rateBit = b;
        }
        QVERIFY(rateBit && modeBit);
        QVERIFY(std::abs(rateBit->width() - 2*modeBit->width()) <= 2);
        QVERIFY(modeBit->isChecked());
        rateBit->click();
        QCOMPARE(visits, 0);
        auto* stay = visible<QPushButton>(fields,"handbookKeepEditing");
        QVERIFY(stay);
        stay->click();
        QCOMPARE(desc->toPlainText(), QString("Local draft"));
        QCOMPARE(fields.selectedField(), QString("mode-a"));
        rateBit->click();
        auto* discard = visible<QPushButton>(fields, "handbookCancel");
        QVERIFY(discard);
        discard->click();
        QCOMPARE(visits, 1);
        QCOMPARE(fields.selectedField(), QString("rate-a"));
        QCOMPARE(regmap::findField(*controller.workspace(), "mode-a")->description, std::string("Original field"));
        fields.selectField(QStringLiteral("mode-a"));
        edit->click();
        desc = visible<QPlainTextEdit>(fields, "handbookDescription");
        QVERIFY(desc);
        desc->setPlainText("Applied");
        rateBit->click();
        auto* apply = visible<QPushButton>(fields, "handbookApply");
        QVERIFY(apply);
        QTest::keyClick(apply, Qt::Key_Space);
        QCOMPARE(visits, 2);
        QVERIFY(rateBit->isChecked());
        QCOMPARE(regmap::findField(*controller.workspace(), "mode-a")->description, std::string("Applied"));
    }

    void nestedResetAndMissingRegisterReset()
    {
        ProjectController controller;
        QVERIFY(loadFixture(controller));
        QVERIFY(controller.editWorkspace("Nested fixture", [](regmap::Workspace& ws) {
            auto* owner = regmap::findRegister(ws, "reg-a");
            owner->resetValue.reset();
            auto& parent = owner->fields.back();
            parent.type = regmap::FieldType::structure;
            regmap::Field member;
            member.id = "nested-mode"; member.name = "MODE"; member.lsb = 1; member.msb = 2;
            parent.members = {member};
        }));
        HandbookFields fields(controller, QStringLiteral("reg-a"));
        fields.show();
        fields.selectField(QStringLiteral("nested-mode"));
        bool selectedBits = false;
        for (auto* b : fields.findChildren<QAbstractButton*>("handbookBit")) {
            if (b->isChecked() && b->property("fieldId") == "nested-mode") {
                QCOMPARE(b->toolTip(), QString("MODE [6:5]"));
                selectedBits = true;
            }
        }
        QVERIFY(selectedBits);
        auto* edit = visible<QPushButton>(fields, "handbookEdit");
        QVERIFY(edit && edit->accessibleName().endsWith("IO / UART / CTRL / RATE / MODE"));
        edit->click();
        auto* reset = visible<QLineEdit>(fields, "handbookReset");
        QVERIFY(reset);
        reset->setText("0x3");
        QVERIFY(!fields.applyEditor());
        auto* confirm = visible<QCheckBox>(fields, "handbookInitializeReset");
        QVERIFY(confirm);
        confirm->setChecked(true);
        QVERIFY(fields.applyEditor());
        QCOMPARE(regmap::findRegister(*controller.workspace(), "reg-a")->resetValue->toUInt64().value(), 0x60u);
        QCOMPARE(regmap::findField(*controller.workspace(), "nested-mode")->resetValue->toUInt64().value(), 3u);
        QCOMPARE(regmap::findField(*controller.workspace(), "mode-a")->resetValue->toUInt64().value(), 0u);
    }
};

QTEST_MAIN(HandbookFieldsTests)
#include "handbook_fields_tests.moc"
