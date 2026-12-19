#include "project_controller.hpp"
#include "main_window.hpp"
#include "workbench_theme.hpp"
#include "regmap/core/project.hpp"
#include "regmap/core/serialization.hpp"
#include "regmap/core/validation.hpp"
#include "regmap/core/xlsx_export.hpp"

#include <xlsxcell.h>
#include <xlsxdocument.h>
#include <xlsxworksheet.h>
#include <xlsxzipreader_p.h>

#include <QBuffer>
#include <QAction>
#include <QDirIterator>
#include <QFile>
#include <QFontDatabase>
#include <QFontInfo>
#include <QScreen>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QPushButton>
#include <QSignalSpy>
#include <QTableView>
#include <QTemporaryDir>
#include <QUrl>
#include <QXmlStreamReader>
#include <QtTest>
#include <memory>

namespace {
using namespace regmap;
QByteArray read(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
}
struct Reply { int code; QJsonObject root; QByteArray bytes; };
Reply cli(QStringList args, const QJsonObject& input = {}, const QString& platform = {})
{
    args.prepend("--json");
    QProcess process;
    if (!platform.isEmpty()) {
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert("QT_QPA_PLATFORM", platform);
        process.setProcessEnvironment(environment);
    }
    process.start(QString::fromUtf8(REGMAP_CLI_EXECUTABLE), args);
    if (!process.waitForStarted(10000)) return {-1, {}, process.errorString().toUtf8()};
    if (!input.isEmpty()) process.write(QJsonDocument(input).toJson(QJsonDocument::Compact));
    process.closeWriteChannel();
    if (!process.waitForFinished(30000)) return {-1, {}, process.errorString().toUtf8()};
    const auto bytes = process.readAllStandardOutput();
    return {process.exitStatus() == QProcess::NormalExit ? process.exitCode() : -1,
            QJsonDocument::fromJson(bytes).object(), bytes};
}
struct Link { QString location; bool external; };
QMap<QString, Link> hyperlinks(QXlsx::Worksheet& sheet)
{
    QMap<QString, Link> result;
    QXmlStreamReader xml(sheet.saveToXmlData());
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isStartElement() && xml.name() == QLatin1String("hyperlink")) {
            const auto attrs = xml.attributes();
            result.insert(attrs.value("ref").toString(),
                {attrs.value("location").toString(),
                 attrs.hasAttribute("http://schemas.openxmlformats.org/officeDocument/2006/relationships", "id")});
        }
    }
    return result;
}
QStringList layoutDescriptions()
{
    return {QStringLiteral("短说明。"),
        QStringLiteral("长中文说明：采样通道在转换完成后更新寄存器，软件读取时应保留状态位，配置变更须等待下一采样周期生效。").repeated(8),
        QStringLiteral("Mixed 中英文：DMA buffer receives 1024 samples; sample_rate = 48 kHz，设置 ENABLE 后等待 READY。 ").repeated(8),
        QStringLiteral("第一行：初始化。\n第二行：启动采样。\n\n第四行：读取结果。\n第五行：结束。"),
        QStringLiteral("CRLF 第一行\r\n第二行\r第三行"),
        QStringLiteral("UnbrokenToken_") + QString(240, QLatin1Char('W')),
        QStringLiteral("短说明，同行由长枚举决定高度。"),
        QStringLiteral("超长说明，保留内容且不超过 Excel 单行高度限制。\n").repeated(50) + QStringLiteral("说明结束")};
}
struct Fixture {
    QTemporaryDir directory;
    QString path, xlsx;
    explicit Fixture(bool ambiguous, bool layout = false)
    {
        path = directory.filePath("project.regmap.yaml");
        xlsx = directory.filePath("out/map.xlsx");
        Workspace workspace;
        workspace.id = "workspace";
        workspace.name = "Enum link acceptance";
        workspace.manifestPath = std::filesystem::path(path.toStdWString());
        AddressSpace page;
        page.id = "page-a";
        page.name = "AI's %2 50% %20 [inputs] 中文";
        RegisterBlock block;
        block.id = "block-a";
        block.name = "AI";
        block.size = 256;
        if (layout) {
            page.description = layoutDescriptions().at(1).toStdString();
            block.description = layoutDescriptions().at(3).toStdString();
        }
        for (int registerIndex = 0; registerIndex < (ambiguous ? 2 : 1); ++registerIndex) {
            Register reg;
            reg.id = "reg-" + std::to_string(registerIndex);
            reg.name = registerIndex == 0 ? "REQUESTED_RANGES" : "OTHER_RANGES";
            reg.type = FieldType::structure;
            reg.offset = static_cast<std::uint64_t>(registerIndex) * 4;
            reg.addressFixed = true;
            reg.resetValue = UnsignedValue(0);
            if (layout) reg.description = layoutDescriptions().at(2).toStdString();
            for (unsigned i = 0; i < 8; ++i) {
                Field field;
                field.id = reg.id + "-internal-stable-field-" + std::to_string(i);
                field.name = QStringLiteral("CH%1_RANGE").arg(i + 8, 2, 10, QLatin1Char('0')).toStdString();
                field.type = FieldType::enumeration;
                field.lsb = i * (layout ? 4 : 2);
                field.msb = field.lsb + (layout ? 3 : 1);
                if (layout) field.description = layoutDescriptions().at(i).toStdString();
                for (unsigned code = 0; code < (layout ? 16U : 2U); ++code) {
                    EnumValue value;
                    value.id = field.id + "-enum-" + std::to_string(code);
                    value.name = code == 0 ? "OFF" : "ON";
                    value.value = UnsignedValue(code);
                    value.description = layout
                        ? QStringLiteral("枚举长说明：设置此档位后硬件执行范围检查，Status register 返回处理状态。保留字节不得修改。枚举条目结束。").toStdString()
                        : "Shared definition";
                    if (layout) value.name = "MODE_" + std::to_string(code) + "_WITH_FULL_RANGE_CALIBRATION_AND_STATUS_CHECK";
                    field.enumValues.push_back(value);
                }
                reg.fields.push_back(field);
            }
            block.registers.push_back(reg);
        }
        page.blocks.push_back(block);
        workspace.addressSpaces.push_back(page);
        ProjectManifest manifest;
        manifest.manifestPath = workspace.manifestPath;
        manifest.workspaceId = workspace.id;
        manifest.workspaceName = workspace.name;
        manifest.outputDirectory.declared = "out";
        manifest.outputDirectory.resolved = std::filesystem::path(directory.filePath("out").toStdWString());
        GenerationTargetConfig target;
        target.path.declared = "map.xlsx";
        target.path.resolved = manifest.outputDirectory.resolved / target.path.declared;
        manifest.targets.push_back(std::move(target));
        if (!saveProjectFile(manifest, workspace).empty())
            qFatal("Cannot create isolated enum-link fixture");
    }
    ~Fixture()
    {
        QDirIterator files(directory.path(), QDir::Files, QDirIterator::Subdirectories);
        while (files.hasNext()) QFile::setPermissions(files.next(), QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    }
    Reply setMode(const QString& mode, const QString& platform = {})
    {
        const auto revision = cli({"summary",path}).root.value("revision").toString();
        return cli({"apply",path,"-","--expect",revision,"--enum-tables",mode},
                   {{"api_version",1},{"operations",QJsonArray{}}}, platform);
    }
};
}

class XlsxEnumLinksTests : public QObject {
    Q_OBJECT
private slots:
    void preservesTextCells_data();
    void preservesTextCells();
    void laysOutLongContentThroughCliAndGui_data();
    void laysOutLongContentThroughCliAndGui();
    void distinguishesInternalAndExternalLinks();
    void preservesPercentInDiagramTitles();
    void distinguishesUnsupportedGlyphsInDiagrams();
    void reordersEditedFieldsBeforeLinking();
    void qualifiesNestedAndRepeatedRegisterNames();
    void separatesLiteralDotsFromNestedNames();
    void distinguishesRegisterAndBlockPathSuffixes();
    void exportsNamedLinksThroughCliAndGui_data();
    void exportsNamedLinksThroughCliAndGui();
    void comparesWindowAndOffscreenExports();
    void preservesOutputsDuringCancelledGeneration();
    void retriesInterruptedSavedWorkbook_data();
    void retriesInterruptedSavedWorkbook();
    void reportsMissingRendererAndRecovers();
    void exportsEmptyWorkspace();
    void omitsEmptyBlockExtent();
};

void XlsxEnumLinksTests::preservesTextCells_data()
{
    QTest::addColumn<QString>("content");
    QTest::newRow("formula") << QStringLiteral("=1+1");
    QTest::newRow("formula-function") << QStringLiteral("=SUM(1,2)");
    QTest::newRow("formula-multiline") << QStringLiteral("=1+1\n中文说明 & <原文>");
    QTest::newRow("numeric-text") << QStringLiteral("0010");
    QTest::newRow("literal-prefixes") << QStringLiteral("+1 -1 @name");
    QTest::newRow("unicode-whitespace") << QStringLiteral("  中文说明 & <原文> \"quoted\"  ");
    QTest::newRow("url-text") << QStringLiteral("https://example.invalid/register");
}

void XlsxEnumLinksTests::preservesTextCells()
{
    QFETCH(QString, content);
    Fixture fixture(false);
    auto project = openProject(std::filesystem::path(fixture.path.toStdWString()));
    QVERIFY(project.workspace.has_value());
    auto& workspace = *project.workspace;
    auto& page = workspace.addressSpaces.front();
    auto& reg = page.blocks.front().registers.front();
    page.description = content.toStdString();
    reg.name = content.toStdString();
    reg.description = content.toStdString();
    reg.initialValue.reset();
    reg.tags.clear();
    for (auto& field : reg.fields) {
        field.description = content.toStdString();
    }
    QVERIFY(validateWorkspace(workspace).empty());

    const auto exported = exportReadOnlyWorkbook(workspace, true);
    QVERIFY(exported.diagnostics.empty());
    QVERIFY(!exported.bytes.empty());
    const QString path = fixture.directory.filePath(QStringLiteral("literal-text.xlsx"));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    const auto byteCount = static_cast<qint64>(exported.bytes.size());
    QCOMPARE(file.write(reinterpret_cast<const char*>(exported.bytes.data()), byteCount), byteCount);
    file.close();

    // Inspect the saved archive, not XML reserialized from a loaded worksheet.
    QXlsx::ZipReader archive(path);
    QVERIFY(archive.exists());
    int worksheetCount = 0;
    for (const auto& entry : archive.filePaths()) {
        if (!entry.startsWith(QStringLiteral("xl/worksheets/")) ||
            !entry.endsWith(QStringLiteral(".xml"))) continue;
        ++worksheetCount;
        const auto bytes = archive.fileData(entry);
        QVERIFY(!bytes.isEmpty());
        QXmlStreamReader xml(bytes);
        while (!xml.atEnd()) {
            xml.readNext();
            QVERIFY2(!(xml.isStartElement() && xml.name() == QLatin1String("f")),
                     qPrintable(QStringLiteral("Unexpected formula node in %1").arg(entry)));
        }
        QVERIFY2(!xml.hasError(), qPrintable(xml.errorString()));
    }
    QXlsx::Document book(path);
    QVERIFY(book.load());
    QCOMPARE(worksheetCount, book.sheetNames().size());
    QCOMPARE(worksheetCount, 2);
    QVERIFY(book.selectSheet(book.sheetNames().at(1)));
    int registerRow = 0;
    int fieldRow = 0;
    for (int row = 1; row <= book.dimension().lastRow(); ++row) {
        if (book.read(row, 3).toString() == content) registerRow = row;
        if (book.read(row, 3).toString() == QStringLiteral("CH08_RANGE")) fieldRow = row;
    }
    QVERIFY(registerRow > 0);
    QVERIFY(fieldRow > registerRow);
    const auto checkText = [&](int row, int column) {
        const auto cell = book.cellAt(row, column);
        QVERIFY(cell);
        QCOMPARE(cell->cellType(), QXlsx::Cell::SharedStringType);
        QCOMPARE(cell->value().toString(), content);
        QVERIFY(!cell->hasFormula());
    };
    checkText(2, 6); // Page metadata writes directly through writeMeasuredRow.
    checkText(registerRow, 3);
    checkText(registerRow, 11);
    checkText(fieldRow, 11);
    const auto width = book.cellAt(registerRow, 5);
    QVERIFY(width);
    QCOMPARE(width->cellType(), QXlsx::Cell::NumberType);
    QCOMPARE(width->value().toUInt(), reg.width);
    QCOMPARE(book.read(registerRow, 1).toString(), QStringLiteral("0x00000000"));
    for (const int column : {7, 9}) { // Missing value and empty QString both remain blank.
        const auto blank = book.cellAt(registerRow, column);
        QVERIFY(blank);
        QCOMPARE(blank->cellType(), QXlsx::Cell::NumberType);
        QVERIFY(blank->value().isNull());
        QVERIFY(!blank->hasFormula());
    }
    const auto links = hyperlinks(*book.currentWorksheet());
    QCOMPARE(links.size(), 7); // Only the intentional consecutive-enum links remain.
    for (const auto& link : links) QVERIFY(!link.external);
}

void XlsxEnumLinksTests::distinguishesInternalAndExternalLinks()
{
    QXlsx::Document document;
    auto* sheet = document.currentWorksheet();
    QVERIFY(sheet);
    QUrl internal;
    internal.setFragment("'Sheet1'!$J$8");
    QVERIFY(sheet->writeHyperlink(1, 1, internal, {}, QStringLiteral("枚举定义同 CH08_RANGE")));
    QVERIFY(sheet->writeHyperlink(2, 1, QUrl("https://example.com/spec#enum"), {}, "External reference"));
    QByteArray bytes;
    QBuffer output(&bytes);
    QVERIFY(output.open(QIODevice::WriteOnly));
    QVERIFY(document.saveAs(&output));
    output.close();
    QBuffer input(&bytes);
    QVERIFY(input.open(QIODevice::ReadOnly));
    QXlsx::Document reopened(&input);
    const auto links = hyperlinks(*reopened.currentWorksheet());
    QCOMPARE(links.size(), 2);
    QVERIFY(!links.value("A1").external);
    QCOMPARE(links.value("A1").location, "'Sheet1'!$J$8");
    QVERIFY(links.value("A2").external);
    QCOMPARE(links.value("A2").location, "enum");
    QCOMPARE(reopened.read(1, 1).toString(), QStringLiteral("枚举定义同 CH08_RANGE"));
}

void XlsxEnumLinksTests::qualifiesNestedAndRepeatedRegisterNames()
{
    for (bool duplicateRegister : {false, true}) {
        Fixture fixture(duplicateRegister);
        auto model = openProject(std::filesystem::path(fixture.path.toStdWString()));
        QVERIFY(model.workspace && model.manifest);
        auto& blocks = model.workspace->addressSpaces[0].blocks;
        auto& regs = blocks.front().registers;
        regs.front().name = "CTRL";
        if (duplicateRegister) {
            RegisterBlock second;
            second.id = "second"; second.name = "Status"; second.baseAddress = 0x100; second.size = 0x100;
            regs.back().name = "CTRL";
            second.registers.push_back(std::move(regs.back()));
            regs.pop_back();
            blocks.push_back(std::move(second));
        } else {
            auto& fields = regs.front().fields;
            fields[0].name = "ENABLE";
            Field group;
            group.id = "group"; group.name = "GROUP1"; group.type = FieldType::structure;
            group.lsb = 2; group.msb = 5;
            group.members = {fields[1],fields[2]};
            for (auto& member : group.members) {
                member.lsb -= 2; member.msb -= 2;
                std::swap(member.enumValues[0].name, member.enumValues[1].name);
            }
            group.members[0].name = "ENABLE";
            group.members[1].name = "RUN_1";
            fields.resize(1);
            fields.push_back(std::move(group));
        }
        QVERIFY(saveProjectFile(*model.manifest,*model.workspace).empty());
        const auto generated = fixture.setMode("consecutive");
        QVERIFY2(generated.code == 0, generated.bytes.constData());
        QXlsx::Document book(fixture.xlsx);
        QVERIFY(book.selectSheet(book.sheetNames().at(1)));
        const auto links = hyperlinks(*book.currentWorksheet());
        if (duplicateRegister) {
            QCOMPARE(links.size(),14);
            QCOMPARE(book.read(9,10).toString(),QStringLiteral("枚举定义同 AI.CTRL.CH08_RANGE"));
            QCOMPARE(book.read(20,10).toString(),QStringLiteral("枚举定义同 Status.CTRL.CH08_RANGE"));
            QVERIFY(links.value("J20").location.endsWith("!$J$19"));
        } else {
            QCOMPARE(links.size(),1);
            QVERIFY(book.read(8,10).toString().contains("ON=0x1"));
            QVERIFY(book.read(10,10).toString().contains("ON=0x0"));
            QCOMPARE(book.read(11,10).toString(),QStringLiteral("枚举定义同 CTRL.GROUP1.ENABLE"));
            QVERIFY(links.value("J11").location.endsWith("!$J$10"));
        }
    }
}

void XlsxEnumLinksTests::distinguishesRegisterAndBlockPathSuffixes()
{
    Fixture fixture(true);
    auto model = openProject(std::filesystem::path(fixture.path.toStdWString()));
    QVERIFY(model.workspace && model.manifest);
    auto& page = model.workspace->addressSpaces[0];
    page.name = "Main";
    auto& clock = page.blocks[0];
    clock.name = "Clock";
    auto& regs = clock.registers;
    regs[0].name = "Control";
    regs[1].name = "CH1";
    for (auto& reg : regs) {
        reg.fields.resize(2);
        reg.fields[0].name = "ENABLE";
        reg.fields[1].name = "MODE";
    }
    Field group;
    group.id = "group";
    group.name = "CH1";
    group.type = FieldType::structure;
    group.msb = 3;
    group.members = std::move(regs[0].fields);
    for (auto& field : group.members)
        std::swap(field.enumValues[0].name, field.enumValues[1].name);
    regs[0].fields = {group};
    RegisterBlock other;
    other.name = "Control"; other.id = "other"; other.baseAddress = 0x100; other.size = 0x100;
    other.registers.push_back(std::move(regs[1]));
    Register duplicate;
    duplicate.id = "duplicate"; duplicate.name = "CH1"; duplicate.offset = 4;
    regs[1] = duplicate;
    page.blocks.push_back(std::move(other));
    QVERIFY(saveProjectFile(*model.manifest, *model.workspace).empty());
    const auto generated = fixture.setMode("consecutive");
    QVERIFY2(generated.code == 0, generated.bytes.constData());
    QXlsx::Document book(fixture.xlsx);
    QVERIFY(book.selectSheet(book.sheetNames().at(1)));
    const auto links = hyperlinks(*book.currentWorksheet());
    QCOMPARE(links.size(), 2);
    QCOMPARE(book.read(10,10).toString(), QStringLiteral("枚举定义同 Clock.Control.CH1.ENABLE"));
    QCOMPARE(book.read(16,10).toString(), QStringLiteral("枚举定义同 Main.Control.CH1.ENABLE"));
    QVERIFY(links.value("J10").location.endsWith("!$J$9"));
    QVERIFY(links.value("J16").location.endsWith("!$J$15"));
}

void XlsxEnumLinksTests::separatesLiteralDotsFromNestedNames()
{
    Fixture fixture(true);
    auto model = openProject(std::filesystem::path(fixture.path.toStdWString()));
    QVERIFY(model.workspace && model.manifest);
    auto& regs = model.workspace->addressSpaces[0].blocks[0].registers;
    regs[0].name = "CTRL.GROUP1";
    regs[1].name = "CTRL";
    for (auto& reg : regs) {
        reg.fields.resize(2);
        reg.fields[0].name = "ENABLE";
        reg.fields[1].name = "MODE";
    }
    Field group;
    group.id = "group";
    group.name = "GROUP1";
    group.type = FieldType::structure;
    group.msb = 3;
    group.members = std::move(regs[1].fields);
    for (auto& field : group.members)
        std::swap(field.enumValues[0].name, field.enumValues[1].name);
    regs[1].fields = {group};
    QVERIFY(saveProjectFile(*model.manifest, *model.workspace).empty());
    const auto generated = fixture.setMode("consecutive");
    QVERIFY2(generated.code == 0, generated.bytes.constData());
    QXlsx::Document book(fixture.xlsx);
    QVERIFY(book.selectSheet(book.sheetNames().at(1)));
    const auto links = hyperlinks(*book.currentWorksheet());
    QCOMPARE(links.size(), 2);
    QVERIFY(book.read(8,10).toString().contains("ON=0x1"));
    QVERIFY(book.read(13,10).toString().contains("ON=0x0"));
    QCOMPARE(book.read(9,10).toString(), QStringLiteral("枚举定义同 \"CTRL.GROUP1\".ENABLE"));
    QCOMPARE(book.read(14,10).toString(), QStringLiteral("枚举定义同 CTRL.GROUP1.ENABLE"));
    QVERIFY(links.value("J9").location.endsWith("!$J$8"));
    QVERIFY(links.value("J14").location.endsWith("!$J$13"));
}

void XlsxEnumLinksTests::reordersEditedFieldsBeforeLinking()
{
    for (bool batch : {false,true}) {
        Fixture fixture(false);
        const auto id = "reg-0-internal-stable-field-0";
        const auto op = batch
            ? QJsonObject{{"op","set-many"},{"select",QJsonObject{{"kind","field"},{"ids",QJsonArray{id}}}},
                          {"expect_count",1},{"values",QJsonObject{{"lsb",16}}}}
            : QJsonObject{{"op","set"},{"id",id},{"property","lsb"},{"value",16}};
        const auto revision = cli({"summary",fixture.path}).root.value("revision").toString();
        const auto reply = cli({"apply",fixture.path,"-","--expect",revision,"--enum-tables","consecutive"},
                               {{"api_version",1},{"operations",QJsonArray{op}}});
        QVERIFY2(reply.code == 0, reply.bytes.constData());
        const auto fields = cli({"get",fixture.path,"reg-0"}).root.value("result").toObject().value("fields").toArray();
        QCOMPARE(fields.size(),8);
        QXlsx::Document book(fixture.xlsx);
        QVERIFY(book.selectSheet(book.sheetNames().at(1)));
        const auto links = hyperlinks(*book.currentWorksheet());
        QCOMPARE(links.size(),7);
        for (int i=0; i<8; ++i) {
            const auto field = fields.at(i).toObject();
            QCOMPARE(field.value("lsb").toInt(),2*(i+1));
            QCOMPARE(book.read(8+i,3).toString(),field.value("name").toString());
            if (i == 0) QVERIFY(book.read(8,10).toString().contains("OFF=0x0"));
            else {
                QCOMPARE(book.read(8+i,10).toString(),QStringLiteral("枚举定义同 CH09_RANGE"));
                QVERIFY(links.value("J"+QString::number(8+i)).location.endsWith("!$J$8"));
            }
        }
    }
}

void XlsxEnumLinksTests::distinguishesUnsupportedGlyphsInDiagrams()
{
    QList<QImage> diagrams;
    for (bool reverse : {false, true}) {
        Fixture fixture(false);
        auto project = openProject(std::filesystem::path(fixture.path.toStdWString()));
        QVERIFY(project.workspace && project.manifest);
        auto& reg = project.workspace->addressSpaces[0].blocks[0].registers[0];
        reg.name = reverse ? "温度₂" : "温度₁";
        reg.fields.resize(2);
        reg.fields[0].name = reverse ? "T₂" : "T₁";
        reg.fields[1].name = reverse ? "T₁" : "T₂";
        reg.fields[0].msb = 3;
        reg.fields[1].lsb = 4;
        reg.fields[1].msb = 7;
        QVERIFY(saveProjectFile(*project.manifest, *project.workspace).empty());
        const auto generated = cli({"generate",fixture.path});
        QVERIFY2(generated.code == 0, generated.bytes.constData());
        QXlsx::Document book(fixture.xlsx);
        QVERIFY(book.selectSheet(book.sheetNames().at(1)));
        QCOMPARE(book.read(8,3).toString(), QString::fromStdString(reg.fields[0].name));
        QCOMPARE(book.read(9,3).toString(), QString::fromStdString(reg.fields[1].name));
        QImage diagram;
        QVERIFY(book.getImage(6,2,diagram));
        diagrams.append(diagram);
    }
    for (const auto& area : {QRect(0,0,1240,26), QRect(0,42,1240,38), QRect(0,94,1240,22)})
        QVERIFY(diagrams[0].copy(area) != diagrams[1].copy(area));
}

void XlsxEnumLinksTests::preservesPercentInDiagramTitles()
{
    QList<QImage> titles;
    for (const auto& name : {QByteArray("GAIN %2"), QByteArray("GAIN 32"), QByteArray("GAIN %1")}) {
        Fixture fixture(false);
        auto model = read(fixture.path);
        QVERIFY(model.contains("REQUESTED_RANGES"));
        model.replace("REQUESTED_RANGES", name);
        QFile file(fixture.path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(model), model.size());
        file.close();
        const auto generated = cli({"generate",fixture.path});
        QVERIFY2(generated.code == 0, generated.bytes.constData());
        QXlsx::Document book(fixture.xlsx);
        QVERIFY(book.selectSheet(book.sheetNames().at(1)));
        QVERIFY(book.read(6,3).toString().contains(QString::fromLatin1(name)));
        QImage diagram;
        QVERIFY(book.getImage(6,2,diagram));
        titles.append(diagram.copy(0,0,diagram.width(),28));
    }
    QVERIFY(titles[0] != titles[1]);
    QVERIFY(titles[2] != titles[1]);
    QVERIFY(titles[0] != titles[2]);
    // Only the digit in the name differs. The width caption must stay identical.
    QCOMPARE(titles[0].copy(110,0,220,28), titles[2].copy(110,0,220,28));
}

void XlsxEnumLinksTests::exportsNamedLinksThroughCliAndGui_data()
{
    QTest::addColumn<bool>("ambiguous");
    QTest::newRow("unique-field-names") << false;
    QTest::newRow("same-field-name-in-two-registers") << true;
}

void XlsxEnumLinksTests::exportsNamedLinksThroughCliAndGui()
{
    QFETCH(bool, ambiguous);
    Fixture fixture(ambiguous);
    const auto generated = cli({"generate",fixture.path});
    QVERIFY2(generated.code == 0, generated.bytes.constData());
    const auto fullWorkbook = read(fixture.xlsx);
    const auto originalFields = cli({"get",fixture.path,"reg-0"}).root.value("result").toObject().value("fields");
    const auto compact = fixture.setMode("consecutive");
    QVERIFY2(compact.code == 0, compact.bytes.constData());
    const auto cliWorkbook = read(fixture.xlsx);
    QVERIFY(cliWorkbook != fullWorkbook);
    QCOMPARE(cli({"get",fixture.path,"reg-0"}).root.value("result").toObject().value("fields"), originalFields);

    QXlsx::Document book(fixture.xlsx);
    const auto sheetName = book.sheetNames().at(1);
    QVERIFY(book.selectSheet(sheetName));
    QMap<QString, QMap<QString, int>> rows;
    QString currentRegister;
    for (int row = 1; row <= book.dimension().lastRow(); ++row) {
        const auto name = book.read(row, 3).toString();
        if (name == "REQUESTED_RANGES" || name == "OTHER_RANGES") currentRegister = name;
        if (name.startsWith("CH")) rows[currentRegister].insert(name, row);
    }
    QCOMPARE(rows.size(), ambiguous ? 2 : 1);
    const auto links = hyperlinks(*book.currentWorksheet());
    QCOMPARE(links.size(), (ambiguous ? 2 : 1) * 7);
    QString quotedSheet = sheetName;
    quotedSheet.replace(QLatin1Char('\''), QStringLiteral("''"));
    for (auto reg = rows.cbegin(); reg != rows.cend(); ++reg) {
        QCOMPARE(reg.value().size(), 8);
        const int firstRow = reg.value().value("CH08_RANGE");
        QVERIFY(book.read(firstRow, 10).toString().contains("OFF=0x0"));
        QVERIFY(!links.contains(QStringLiteral("J%1").arg(firstRow)));
        const auto expectedLabel = QStringLiteral("枚举定义同 ") +
            (ambiguous ? reg.key() + ".CH08_RANGE" : QStringLiteral("CH08_RANGE"));
        for (int channel = 9; channel <= 15; ++channel) {
            const int row = reg.value().value(QStringLiteral("CH%1_RANGE").arg(channel, 2, 10, QLatin1Char('0')));
            QCOMPARE(book.read(row, 10).toString(), expectedLabel);
            QVERIFY(!book.cellAt(row, 10)->hasFormula());
            const auto address = QStringLiteral("J%1").arg(row);
            QVERIFY(links.contains(address));
            QVERIFY(!links.value(address).external);
            QCOMPARE(links.value(address).location, "'" + quotedSheet + "'!$J$" + QString::number(firstRow));
        }
    }

    {
        ProjectController controller;
        QVERIFY(controller.openProject(fixture.path));
        QVERIFY(!controller.hasProjectErrors());
        QVERIFY(!controller.hasProjectErrors());
        controller.generateNow();
        QTRY_VERIFY_WITH_TIMEOUT(!controller.generationPending(), 30000);
        QVERIFY(!controller.hasProjectErrors());
        QCOMPARE(read(fixture.xlsx), cliWorkbook);
    }
    const auto restored = fixture.setMode("full");
    QVERIFY2(restored.code == 0, restored.bytes.constData());
    QCOMPARE(read(fixture.xlsx), fullWorkbook);
    QCOMPARE(cli({"get",fixture.path,"reg-0"}).root.value("result").toObject().value("fields"), originalFields);
}

void XlsxEnumLinksTests::laysOutLongContentThroughCliAndGui_data()
{
    QTest::addColumn<QString>("mode");
    QTest::newRow("full-enums") << QStringLiteral("full");
    QTest::newRow("consecutive-enum-links") << QStringLiteral("consecutive");
}

void XlsxEnumLinksTests::laysOutLongContentThroughCliAndGui()
{
    QFETCH(QString, mode);
    Fixture fixture(false, true);
    const auto generated = cli({"generate", fixture.path});
    QVERIFY2(generated.code == 0, generated.bytes.constData());
    const auto fields = cli({"get",fixture.path,"reg-0"}).root.value("result").toObject().value("fields");
    const auto result = fixture.setMode(mode);
    QVERIFY2(result.code == 0, result.bytes.constData());
    const auto cliWorkbook = read(fixture.xlsx);
    QCOMPARE(cli({"get",fixture.path,"reg-0"}).root.value("result").toObject().value("fields"), fields);
    QXlsx::Document book(fixture.xlsx);
    QVERIFY(book.selectSheet(book.sheetNames().at(1)));
    auto* sheet = book.currentWorksheet();
    QVERIFY(sheet);
    QMap<QString, int> rows;
    for (int row = 1; row <= book.dimension().lastRow(); ++row) {
        const QString name = book.read(row, 3).toString();
        if (name.startsWith("CH")) rows.insert(name, row);
        QVERIFY2(book.rowHeight(row) <= 409.5, "Excel physical-row limit exceeded");
    }
    QCOMPARE(rows.size(), 8);
    const auto area = [&](int row, int column) {
        for (const auto& merged : sheet->mergedCells())
            if (merged.firstRow() == row && merged.firstColumn() == column) return merged;
        return QXlsx::CellRange(row, column, row, column);
    };
    const auto height = [&](int row, int column) {
        const auto range = area(row, column);
        double total = 0;
        for (int r = range.firstRow(); r <= range.lastRow(); ++r) total += book.rowHeight(r);
        return total;
    };
    for (int i = 0; i < 8; ++i) {
        const int row = rows.value(QStringLiteral("CH%1_RANGE").arg(i+8,2,10,QLatin1Char('0')));
        QString expected = layoutDescriptions().at(i);
        expected.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
        expected.replace(QLatin1Char('\r'), QLatin1Char('\n'));
        QCOMPARE(book.read(row, 11).toString(), expected);
        const auto format = book.cellAt(row, 11)->format();
        QCOMPARE(format.fontName(), QStringLiteral("Noto Sans SC"));
        QCOMPARE(format.fontSize(), 10);
        QVERIFY(!format.fontBold());
        QVERIFY(format.textWrap());
        QVERIFY(!format.shrinkToFit());
        QCOMPARE(format.horizontalAlignment(), QXlsx::Format::AlignLeft);
        QCOMPARE(format.verticalAlignment(), QXlsx::Format::AlignTop);
        for (int r = area(row,11).firstRow(); r <= area(row,11).lastRow(); ++r)
            QVERIFY(sheet->isRowHidden(r));
    }
    const int first = rows.value("CH08_RANGE");
    QVERIFY(book.read(first,10).toString().contains("MODE_15_WITH_FULL_RANGE_CALIBRATION_AND_STATUS_CHECK=0xF"));
    QVERIFY(height(first,10) > 409.5);
    QVERIFY(area(first,10).lastRow() > first);
    const int last = rows.value("CH15_RANGE");
    QVERIFY(height(last,11) >= 51 * 10);
    QVERIFY(area(last,11).lastRow() > last);
    QVERIFY(book.columnWidth(11) > book.columnWidth(10));
    QVERIFY(book.columnWidth(11) > 2 * book.columnWidth(6));
    if (mode == "consecutive") {
        const auto links = hyperlinks(*sheet);
        QCOMPARE(links.size(), 7);
        QVERIFY(height(rows.value("CH09_RANGE"),11) > height(rows.value("CH14_RANGE"),11));
        QVERIFY(height(rows.value("CH11_RANGE"),11) >= 5 * 10);
        for (int channel = 9; channel <= 15; ++channel) {
            const int row = rows.value(QStringLiteral("CH%1_RANGE").arg(channel,2,10,QLatin1Char('0')));
            QCOMPARE(book.read(row,10).toString(), QStringLiteral("枚举定义同 CH08_RANGE"));
            QVERIFY(links.value(QStringLiteral("J%1").arg(row)).location.endsWith(QStringLiteral("!$J$%1").arg(first)));
        }
    }
    ProjectController controller;
    QVERIFY(controller.openProject(fixture.path));
    controller.generateNow();
    QTRY_VERIFY_WITH_TIMEOUT(!controller.generationPending(), 30000);
    QVERIFY(!controller.hasProjectErrors());
    QCOMPARE(read(fixture.xlsx), cliWorkbook);
}

void XlsxEnumLinksTests::comparesWindowAndOffscreenExports()
{
    Fixture fixture(true, true);
    const auto cliPlatform = qEnvironmentVariable("REGMAP_TEST_XLSX_CLI_PLATFORM", "offscreen");
    const auto generated = fixture.setMode("consecutive", cliPlatform);
    QVERIFY2(generated.code == 0, generated.bytes.constData());
    const auto cliWorkbook = read(fixture.xlsx);
    QVERIFY(!cliWorkbook.isEmpty());
    const auto manifest = read(fixture.path);
    WorkbenchTheme::apply(*qApp);
    MainWindow window;
    window.resize(1200, 760);
    window.show();
    window.openProjectPath(fixture.path);
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto* controller = window.findChild<ProjectController*>();
    QVERIFY(controller);
    QVERIFY(!controller->hasProjectErrors());
    QVERIFY(!controller->hasProjectErrors());
    QTRY_VERIFY_WITH_TIMEOUT(!controller->generationPending(), 30000);
    // Exercise the production window action and require a newly written output.
    QVERIFY(QFile::setPermissions(fixture.xlsx, QFileDevice::ReadOwner | QFileDevice::WriteOwner));
    QVERIFY(QFile::remove(fixture.xlsx));
    auto* saveSync = window.findChild<QAction*>(QStringLiteral("saveSyncAction"));
    QVERIFY(saveSync);
    saveSync->trigger();
    QVERIFY(controller->generationPending());
    QTRY_VERIFY_WITH_TIMEOUT(!controller->generationPending(), 30000);
    QVERIFY(!controller->hasProjectErrors());
    const auto guiWorkbook = read(fixture.xlsx);
    const QString artifacts = qEnvironmentVariable("REGMAP_TEST_ARTIFACT_DIR");
    QFont font(QStringLiteral("Microsoft YaHei"), 8);
    QFontInfo info(font);
    const auto fontInfo = QStringLiteral("Parent Qt=%1 platform=%2 font=%3 resolved=%4 exact=%5 pointSize=%6 dpi=%7 families=%8 cliPlatform=%9")
        .arg(qVersion(), QGuiApplication::platformName(), font.family(), info.family())
        .arg(info.exactMatch()).arg(info.pointSizeF()).arg(QGuiApplication::primaryScreen()->logicalDotsPerInch())
        .arg(QFontDatabase::families().size()).arg(cliPlatform) +
        QStringLiteral(" scale=%1 DPR=%2; renderer=offscreen/96DPI/NotoSansSC(pinned)")
            .arg(qEnvironmentVariable("QT_SCALE_FACTOR"))
            .arg(QGuiApplication::primaryScreen()->devicePixelRatio());
    qInfo().noquote() << fontInfo;
    if (!artifacts.isEmpty()) {
        QVERIFY(QDir().mkpath(artifacts));
        const auto save = [&](const QString& name, const QByteArray& bytes) {
            QFile file(QDir(artifacts).filePath(name));
            return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
        };
        QVERIFY(save("cli.xlsx", cliWorkbook));
        QVERIFY(save("gui.xlsx", guiWorkbook));
        QVERIFY(save("input.regmap.yaml", manifest));
        QVERIFY(save("font-environment.txt", fontInfo.toUtf8()));
        QVERIFY(window.grab().save(QDir(artifacts).filePath("export-window.png")));
    }
    QCOMPARE(read(fixture.path), manifest);
    QCOMPARE(guiWorkbook, cliWorkbook);
    saveSync->trigger();
    QVERIFY(controller->generationPending());
    QTRY_VERIFY_WITH_TIMEOUT(!controller->generationPending(), 30000);
    QCOMPARE(read(fixture.xlsx), guiWorkbook);
    const auto checked = cli({"status", fixture.path, "--target", "xlsx"}, {}, cliPlatform);
    QVERIFY2(checked.code == 0, checked.bytes.constData());
    QVERIFY2(checked.root.value("result").toObject().value("outputs_current").toBool(), checked.bytes.constData());
    auto changed = *controller->workspace();
    changed.addressSpaces.front().blocks.front().registers.front().description += " changed 中文";
    const auto changedOutput = exportReadOnlyWorkbook(changed, true);
    QVERIFY(changedOutput.diagnostics.empty());
    GeneratedArtifact artifact;
    artifact.kind = GenerationTargetKind::xlsx;
    artifact.path = std::filesystem::path(fixture.xlsx.toStdWString());
    artifact.binaryContent = changedOutput.bytes;
    QCOMPARE(inspectGeneratedArtifact(artifact).state, GeneratedArtifactState::modified);
}

void XlsxEnumLinksTests::preservesOutputsDuringCancelledGeneration()
{
    Fixture fixture(false, true);
    const auto generated = fixture.setMode("consecutive");
    QVERIFY2(generated.code == 0, generated.bytes.constData());
    const auto original = read(fixture.xlsx);
    auto controller = std::make_unique<ProjectController>();
    QVERIFY(controller->openProject(fixture.path));
    QTRY_VERIFY_WITH_TIMEOUT(!controller->generationPending(), 30000);
    controller->generateNow();
    QVERIFY(controller->generationPending());
    bool eventDelivered = false;
    QTimer::singleShot(0, controller.get(), [&] {
        eventDelivered = controller->editWorkspace("Edit while rendering", [](Workspace& value) {
            value.name = "Unsaved Chinese 中文 snapshot";
        });
    });
    QTRY_VERIFY(eventDelivered);
    QTRY_VERIFY_WITH_TIMEOUT(!controller->generationPending(), 30000);
    QVERIFY(controller->isDirty());
    QCOMPARE(read(fixture.xlsx), original);
    const auto manifest = read(fixture.path);
    const auto unsaved = exportReadOnlyWorkbook(*controller->workspace(), true);
    QVERIFY(unsaved.diagnostics.empty());
    QVERIFY(QByteArray(reinterpret_cast<const char*>(unsaved.bytes.data()),
        static_cast<qsizetype>(unsaved.bytes.size())) != original);
    QCOMPARE(read(fixture.path), manifest);
    QVERIFY(controller->isDirty());
    controller->generateNow();
    QVERIFY(controller->generationPending());
    controller.reset(); // Destruction cancels the worker; its callback cannot write outputs.
    QTest::qWait(350);
    QCOMPARE(read(fixture.xlsx), original);
    ProjectController recovered;
    QVERIFY(recovered.openProject(fixture.path));
    recovered.generateNow();
    QTRY_VERIFY_WITH_TIMEOUT(!recovered.generationPending(), 30000);
    QVERIFY(!recovered.hasProjectErrors());
    QVERIFY(read(fixture.xlsx) != original);
}

void XlsxEnumLinksTests::retriesInterruptedSavedWorkbook_data()
{
    QTest::addColumn<bool>("undoBeforeFinished");
    QTest::addColumn<bool>("previousWorkbook");
    QTest::newRow("first-save-undo-before-cancellation-finishes") << true << false;
    QTest::newRow("first-save-undo-after-cancellation-finishes") << false << false;
    QTest::newRow("later-save-retains-older-workbook") << false << true;
}

void XlsxEnumLinksTests::retriesInterruptedSavedWorkbook()
{
    QFETCH(bool, undoBeforeFinished);
    QFETCH(bool, previousWorkbook);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString path = directory.filePath("first.regmap.yaml");
    const QString xlsx = directory.filePath("generated/register-map.xlsx");
    MainWindow window;
    auto* controller = window.findChild<ProjectController*>();
    auto* generated = window.findChild<QTableView*>("generatedView");
    auto* retry = window.findChild<QPushButton*>("retryOutputsButton");
    QVERIFY(controller && controller->isUntitled() && generated && retry);
    if (previousWorkbook) {
        QVERIFY(controller->createProject(path));
        controller->finishPendingWorkbookSave();
        QVERIFY(controller->generatedArtifactIsCurrent(0));
    }
    const auto oldOutput = read(xlsx);
    QVERIFY(controller->editWorkspace("Name the saved model", [](Workspace& model) { model.name = "Saved map"; }));
    if (previousWorkbook) controller->save();
    else QVERIFY(controller->createProject(path));
    QVERIFY(controller->generationPending());
    const auto savedModel = read(path);
    QVERIFY(!savedModel.isEmpty());
    // Publishing runs on the event loop; edit before delivering the finished signal.
    QVERIFY(controller->editWorkspace("Interrupt generation", [](Workspace& model) { model.name = "Local edit"; }));
    if (!undoBeforeFinished) controller->finishPendingWorkbookSave();
    QSignalSpy status(controller, &ProjectController::syncStatusChanged);
    controller->undo();
    QVERIFY(!controller->isDirty());
    QCOMPARE(controller->workspace()->name, std::string("Saved map"));
    QVERIFY(!status.isEmpty());
    QVERIFY2(status.last().front().toString().contains("need regeneration"),
             qPrintable(status.last().front().toString()));
    controller->finishPendingWorkbookSave();
    QVERIFY(!controller->generationPending());
    QCOMPARE(read(path), savedModel);
    QCOMPARE(QFileInfo::exists(xlsx), previousWorkbook);
    QCOMPARE(read(xlsx), oldOutput);
    QCOMPARE(generated->model()->rowCount(), 1);
    const auto state = [&] { return generated->model()->index(0, 2).data().toString(); };
    QCOMPARE(state(), previousWorkbook ? QStringLiteral("Out of date") : QStringLiteral("Missing"));
    QVERIFY(!controller->generatedArtifactIsCurrent(0));
    QVERIFY(!retry->isHidden());

    retry->click();
    controller->finishPendingWorkbookSave();
    QVERIFY(controller->generatedArtifactIsCurrent(0));
    QCOMPARE(read(path), savedModel);
    QCOMPARE(state(), QStringLiteral("Synchronized"));
    QVERIFY(retry->isHidden());
    QXlsx::Document workbook(xlsx);
    QVERIFY(workbook.load());
    QVERIFY(workbook.read(1, 1).toString().contains("Saved map"));
    QVERIFY(QFile::setPermissions(xlsx, QFileDevice::ReadOwner | QFileDevice::WriteOwner));
}

void XlsxEnumLinksTests::reportsMissingRendererAndRecovers()
{
    Fixture fixture(false);
    const auto loaded = loadWorkspaceFromProjectFile(std::filesystem::path(fixture.path.toStdWString()));
    QVERIFY(loaded.workspace);
    QTemporaryDir isolated;
    QVERIFY(isolated.isValid());
    const QString cliPath = isolated.filePath(QFileInfo(QString::fromUtf8(REGMAP_CLI_EXECUTABLE)).fileName());
    QVERIFY(QFile::copy(QString::fromUtf8(REGMAP_CLI_EXECUTABLE), cliPath));
    const auto invoke = [&] {
        QProcess process;
        process.start(cliPath, {"--json", "generate", fixture.path});
        if (!process.waitForFinished(30000)) return Reply{-1, {}, process.errorString().toUtf8()};
        const auto output = process.readAllStandardOutput();
        return Reply{process.exitCode(), QJsonDocument::fromJson(output).object(), output};
    };
    const auto missing = invoke();
    qInfo().noquote() << "Missing renderer:" << missing.bytes;
    QVERIFY2(missing.code != 0, missing.bytes.constData());
    QVERIFY(missing.bytes.contains("RM4100"));
    QVERIFY(missing.bytes.contains("locate"));
    QVERIFY(!QFileInfo::exists(fixture.xlsx));
    const QDir runtime(QCoreApplication::applicationDirPath());
#ifdef Q_OS_WIN
    const QString renderer = "regmap-xlsx-render.exe";
#else
    const QString renderer = "regmap-xlsx-render";
#endif
    QVERIFY(QFile::copy(runtime.filePath(renderer), isolated.filePath(renderer)));
    const auto missingFont = invoke();
    qInfo().noquote() << "Missing font:" << missingFont.bytes;
    QVERIFY2(missingFont.code != 0, missingFont.bytes.constData());
    QVERIFY(missingFont.bytes.contains("font"));
    QVERIFY(QDir().mkpath(isolated.filePath("resources/xlsx")));
    {
        QFile invalidFont(isolated.filePath("resources/xlsx/NotoSansSC.ttf"));
        QVERIFY(invalidFont.open(QIODevice::WriteOnly));
        QVERIFY(invalidFont.write("invalid font") > 0);
    }
    const auto corruptFont = invoke();
    qInfo().noquote() << "Corrupt font:" << corruptFont.bytes;
    QVERIFY2(corruptFont.code != 0, corruptFont.bytes.constData());
    QVERIFY(corruptFont.bytes.contains("checksum mismatch"));
    QVERIFY(QFile::remove(isolated.filePath("resources/xlsx/NotoSansSC.ttf")));
    QVERIFY(QFile::copy(runtime.filePath("resources/xlsx/NotoSansSC.ttf"), isolated.filePath("resources/xlsx/NotoSansSC.ttf")));
    const auto recovered = invoke();
    qInfo().noquote() << "Restored dependencies:" << recovered.bytes;
    QVERIFY2(recovered.code == 0, recovered.bytes.constData());
    const auto first = read(fixture.xlsx);
    QVERIFY(!first.isEmpty());
    QVERIFY(QFile::remove(isolated.filePath(renderer)));
    const auto failedAgain = invoke();
    QVERIFY(failedAgain.code != 0);
    QCOMPARE(read(fixture.xlsx), first);
}

void XlsxEnumLinksTests::omitsEmptyBlockExtent()
{
    for (const auto& mode : {QString("empty"), QString("mixed"), QString("reserved")}) {
        Fixture fixture(false);
        auto model = openProject(std::filesystem::path(fixture.path.toStdWString()));
        QVERIFY(model.workspace && model.manifest);
        auto& blocks = model.workspace->addressSpaces.front().blocks;
        if (mode != "mixed") blocks.clear();
        RegisterBlock block;
        block.name = "EMPTY"; block.id = "placeholder"; block.baseAddress = 0x400;
        if (mode == "reserved") block.size = 0x100;
        blocks.push_back(block);
        QVERIFY(saveProjectFile(*model.manifest,*model.workspace).empty());
        QCOMPARE(cli({"generate",fixture.path}).code,0);
        QXlsx::Document book(fixture.xlsx);
        QVERIFY(book.selectSheet("Overview"));
        const int row = mode == "mixed" ? 6 : 5;
        QCOMPARE(book.read(row,9).toString(),"0x00000400");
        if (mode == "reserved") {
            QCOMPARE(book.read(row,10).toString(),"0x000004FF");
            QCOMPARE(book.read(row,4).toString(),"0x00000500");
        } else {
            QCOMPARE(book.read(row,8).toString(),"Auto (0x00000000)");
            QVERIFY(book.read(row,10).toString().isEmpty());
            QCOMPARE(book.read(row,4).toString(),mode == "mixed" ? "0x00000100" : "0x00000000");
        }
    }
}

void XlsxEnumLinksTests::exportsEmptyWorkspace()
{
    Workspace workspace;
    workspace.id = "empty";
    workspace.name = "空工程 Empty";
    const auto first = exportReadOnlyWorkbook(workspace);
    QVERIFY(first.diagnostics.empty());
    QVERIFY(!first.bytes.empty());
    QCOMPARE(exportReadOnlyWorkbook(workspace).bytes, first.bytes);
}

QTEST_MAIN(XlsxEnumLinksTests)
#include "xlsx_enum_links_tests.moc"
