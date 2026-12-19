#include "cli_app.hpp"
#include "cli_artifacts.hpp"
#include "regmap/core/project.hpp"
#include "regmap/core/serialization.hpp"
#include "regmap/core/three_way_merge.hpp"
#include "regmap/core/workspace_store.hpp"
#include "regmap/core/document_layout.hpp"
#include <QCryptographicHash>
#include <QDirIterator>
#include <algorithm>
#include <limits>
#include <QFile>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QProcess>
#include <QTemporaryDir>
#include <QTextStream>
#include <QtTest>
#include <xlsxdocument.h>

namespace {
using namespace regmap;
struct Reply { int code; QJsonObject root; QByteArray bytes; QString error; QJsonObject result() const { return root.value("result").toObject(); } };
Reply call(QStringList args, const QJsonObject& patch = {})
{
    args.prepend("--json");
    QString input = QString::fromUtf8(QJsonDocument(patch).toJson()), out, err;
    QTextStream in(&input,QIODevice::ReadOnly), output(&out), error(&err);
    const auto code = regmap::cli::run(args,in,output,error);
    return {code,QJsonDocument::fromJson(out.toUtf8()).object(),out.toUtf8(),err};
}
QByteArray read(const QString& path) { QFile file(path); if(!file.open(QIODevice::ReadOnly)) return {}; return file.readAll(); }
bool write(const QString& path, const QByteArray& bytes) { QFile file(path); return file.open(QIODevice::WriteOnly) && file.write(bytes)==bytes.size(); }
QString revision(const QString& path) { return call({"summary",path}).root.value("revision").toString(); }
QJsonObject set(const QString& id,const QString& key,const QJsonValue& value) { return {{"op","set"},{"id",id},{"property",key},{"value",value}}; }
struct Fixture {
    QTemporaryDir directory;
    QString path, xlsx;
    Fixture() {
        path = directory.filePath("project.regmap.yaml"); xlsx = directory.filePath("out/map.xlsx");
        Workspace workspace; workspace.id="workspace"; workspace.name="CLI enhancements";
        workspace.manifestPath=std::filesystem::path(path.toStdWString());
        for (const auto* suffix : {"a","b"}) {
            AddressSpace page; page.id=std::string("page-")+suffix; page.name=std::string("Page_")+suffix;
            RegisterBlock block; block.id=std::string("block-")+suffix; block.name="Common"; block.size=256;
            Register reg; reg.id=std::string("version-")+suffix; reg.name="VERSION"; reg.type=FieldType::structure;
            reg.addressFixed=true; reg.tags={"common"}; reg.initialValue=UnsignedValue(0); reg.resetValue=UnsignedValue(0);
            for (unsigned i=0;i<6;++i) {
                Field field; field.id=std::string("field-")+suffix+"-"+std::to_string(i); field.name="F"+std::to_string(i);
                field.type=FieldType::enumeration; field.lsb=i==5?12:i*2; field.msb=field.lsb+1;
                for(unsigned code=0;code<2;++code) {
                    EnumValue value; value.id=field.id+"-e"+std::to_string(code); value.name=code?"ON":"OFF";
                    value.value=UnsignedValue(code); value.description=i==3?"different meaning":"shared meaning";
                    field.enumValues.push_back(value);
                }
                reg.fields.push_back(field);
            }
            Register status; status.id=std::string("status-")+suffix; status.name="STATUS"; status.offset=4; status.addressFixed=true;
            block.registers={reg,status}; page.blocks={block}; workspace.addressSpaces.push_back(page);
        }
        ProjectManifest manifest; manifest.manifestPath=workspace.manifestPath; manifest.workspaceId=workspace.id; manifest.workspaceName=workspace.name;
        manifest.outputDirectory.declared="out"; manifest.outputDirectory.resolved=std::filesystem::path(directory.filePath("out").toStdWString());
        GenerationTargetConfig target;
        target.path.declared = "map.xlsx";
        target.path.resolved = manifest.outputDirectory.resolved / target.path.declared;
        manifest.targets.push_back(std::move(target));
        const auto errors=saveProjectFile(manifest,workspace);
        if(!errors.empty()) qFatal("Fixture save failed");
    }
    ~Fixture() {
        QDirIterator files(directory.path(),QDir::Files,QDirIterator::Subdirectories);
        while(files.hasNext()) QFile::setPermissions(files.next(),QFileDevice::ReadOwner|QFileDevice::WriteOwner);
    }
    Reply apply(const QJsonArray& operations, QStringList options={}) {
        QStringList args{"apply",path,"-","--expect",revision(path)}; args.append(options);
        return call(args,{{"api_version",1},{"operations",operations}});
    }
    QJsonObject get(const QString& id) { return call({"get",path,id}).result(); }
};
}
class CliEnhancementsTests : public QObject {
    Q_OBJECT
private slots:
    void projectsWithoutChangingQuerySemantics();
    void projectsPublicPropertiesThroughExecutable();
    void batchesSelectExactlyAndRollback();
    void snapshotsCoupledBatchProperties();
    void summarizesSuccessAndFailureWithoutLosingReferences();
    void validatesScopedRulesAndExceptions();
    void comparesObjectOrderNumerically();
    void defersAndSelectsOutputsWithRevisionGuards();
    void reordersDocumentsAndPreservesHistory();
    void referencesOnlyConsecutiveIdenticalEnums();
    void reportsStatsForSuccessFailureAndExecutable();
    void exactFindPreservesSignificantWhitespace();
    void exposesCapabilitiesInSchemaAndHelp();
    void preflightsWithoutRejectingEarlierStateChanges();
    void preservesWorkbookOrderAndRejectsInvalidOutputOptions();
    void findsScopedReferencesAndKeepsTextAdvisory();
    void resolvesQuotedEnumPaths();
    void resolvesQualifiedReferencesAfterSentences();
    void resolvesAncestorThroughItsChildren();
    void distinguishesDuplicateKeysAndOverlappingRegisters();
    void refusesAmbiguousGenerationAndMultipleDocuments();
    void rejectsWhitespaceIdsBeforeWriting();
    void rejectsInconsistentReservedRegisters();
    void checksPartiallyRenamedQualifiedPaths();
    void checksMovedAndRenamedReferences();
    void reordersFromWorkbookOrder();
    void autoPlacementPreservesWorkbookTies();
    void movesOnlyAffectedPhysicalSlots();
    void autoPlacementKeepsDocumentOrder();
    void unchangedAutomaticBlockAndFieldKeepSiblingOrder();
    void comparesSignedLimitsNumerically();
    void diffsDerivedFieldResets();
    void filtersTypeChangesByEitherKind();
    void preflightsStaticShapes();
    void evaluatesPublicFieldProperties();
    void keepsFindQueryLiteralInDiagnostics();
    void allocatesAroundReservedAndFinalSlots();
    void emptyBlocksDoNotReserveAddresses();
    void reportsContentAndPermissionOperations();
    void previewsRenameAndReferenceFixTogether();
    void deletesWithExplicitReferenceFixWithoutMovingOtherObjects();
};

void CliEnhancementsTests::resolvesQuotedEnumPaths()
{
    Fixture f;
    auto project = openProject(std::filesystem::path(f.path.toStdWString()));
    QVERIFY(project.workspace && project.manifest);
    auto& reg = project.workspace->addressSpaces[0].blocks[0].registers[0];
    reg.name = "UART.CTRL";
    auto nested = reg.fields[1];
    nested.name = reg.fields[0].name = "CH1.\"ENABLE";
    nested.lsb = 0;
    nested.msb = 1;
    Field group;
    group.id = "group";
    group.name = "SYS.GROUP";
    group.type = FieldType::structure;
    group.lsb = 2;
    group.msb = 3;
    group.members = {nested};
    reg.fields = {reg.fields[0], group};
    reg.description = R"(枚举定义同 "UART.CTRL"."SYS.GROUP"."CH1.""ENABLE")";
    QVERIFY(saveProjectFile(*project.manifest, *project.workspace).empty());
    for (const auto& target : {"field-a-0", "field-a-1", "group"}) {
        const auto reply = call({"references", f.path, target});
        QCOMPARE(reply.code, 0);
        const auto refs = reply.result().value("references").toArray();
        QCOMPARE(std::ranges::count_if(refs, [](const auto& v) {
            const auto item = v.toObject();
            return item.value("object_id") == "version-a" && !item.value("ambiguous").toBool();
        }), QString(target) == "field-a-0" ? 0 : 1);
    }
    const auto rename = set("field-a-1", "name", "UPDATED");
    const auto stale = f.apply({rename}, {"--dry-run", "--defer-generation"});
    QCOMPARE(stale.code, 0);
    QCOMPARE(stale.result().value("remaining_reference_count").toInt(), 1);
    const auto fixed = f.apply({rename, set("version-a", "description", R"("UART.CTRL"."SYS.GROUP".UPDATED)")},
                               {"--defer-generation"});
    QCOMPARE(fixed.code, 0);
    QCOMPARE(fixed.result().value("remaining_reference_count").toInt(-1), 0);
}

void CliEnhancementsTests::findsScopedReferencesAndKeepsTextAdvisory()
{
    Fixture f;
    QCOMPARE(f.apply({set("status-a","description",QStringLiteral("读取VERSION后处理；VERSION_EXTRA不匹配。Page_b.Common.VERSION 是另一作用域。")),
        set("status-b","description","VERSION"), set("page-a","description","VERSION")}, {"--defer-generation"}).code,0);
    const auto original = read(f.path);
    const auto query = call({"references",f.path,"version-a","--expect",revision(f.path)});
    QCOMPARE(query.code,0);
    const auto findings = query.result().value("references").toArray();
    int statusMatches = 0, structured = 0;
    for (const auto& value : findings) {
        const auto item = value.toObject();
        QCOMPARE(item.value("target_id").toString(),QStringLiteral("version-a"));
        QVERIFY(!item.value("path").toString().isEmpty());
        QVERIFY(!item.value("property").toString().isEmpty());
        if (item.value("kind") == "structured") { ++structured; QCOMPARE(item.value("property").toString(),QStringLiteral("parent")); }
        if (item.value("object_id") == "status-a") { ++statusMatches; QVERIFY(!item.value("ambiguous").toBool()); }
        QVERIFY(item.value("object_id") != "status-b");
    }
    QCOMPARE(statusMatches,1); QCOMPARE(structured,6);
    const auto text = [&](QStringList args) {
        QProcess process;
        process.start(QString::fromUtf8(REGMAP_CLI_EXECUTABLE), args);
        if (!process.waitForFinished(30000) || process.exitCode() != 0 || !process.readAllStandardError().isEmpty())
            return QByteArray{};
        return process.readAllStandardOutput().replace("\r\n", "\n");
    };
    const auto rendered = text({"references", f.path, "version-a", "--expect", revision(f.path)});
    QVERIFY(rendered.startsWith("References: " + QByteArray::number(findings.size()) + "\n"));
    QVERIFY(rendered.contains("version-a\ttext\tstatus-a\t"));
    QVERIFY(rendered.contains("\tdescription\t"));
    QVERIFY(rendered.contains("version-a\tstructured\tfield-a-0\t"));
    QCOMPARE(rendered.count('\n'), findings.size() + 1);
    QCOMPARE(text({"references", f.path, "status-a"}), QByteArray("References: 0\n"));
    QCOMPARE(read(f.path),original);
    QCOMPARE(call({"references",f.path,"version-a","--expect","sha256:" + QString(64,'0')}).code,3);
    QCOMPARE(f.apply({QJsonObject{{"op","add"},{"kind","page"},{"id","page-c"},{"parent_id","workspace"},
        {"value",QJsonObject{{"name","Other"},{"description","VERSION"}}}}},{"--defer-generation"}).code,0);
    const auto ambiguous = call({"references",f.path,"version-a"}).result().value("references").toArray();
    QVERIFY(text({"references",f.path,"version-a"}).contains("\tambiguous ["));
    QVERIFY(std::ranges::any_of(ambiguous,[](const QJsonValue& value) {
        const auto item = value.toObject();
        return item.value("object_id") == "page-c" && item.value("ambiguous").toBool() && item.value("candidate_ids").toArray().size() == 2;
    }));
}

void CliEnhancementsTests::rejectsInconsistentReservedRegisters()
{
    Fixture f;
    QCOMPARE(f.apply({set("status-a","reset","0x4")}).code, 0);
    const auto project = read(f.path);
    const auto book = read(f.xlsx);
    QVERIFY(!book.isEmpty());
    const auto type = set("status-a","type","reserved");
    for (const auto& ops : {QJsonArray{type}, QJsonArray{type,set("status-a","reserved",true)}}) {
        const auto rejected = f.apply(ops);
        QVERIFY(rejected.code != 0);
        QVERIFY(rejected.bytes.contains("RM3050"));
        QCOMPARE(read(f.path),project);
        QCOMPARE(read(f.xlsx),book);
    }
    const auto accepted = f.apply({type, set("status-a","reserved",true),
        set("status-a","access","none"), set("status-a","reset","0x0")});
    QVERIFY2(accepted.code == 0, accepted.bytes.constData());
    QCOMPARE(call({"validate",f.path}).code,0);
    QVERIFY(f.get("status-a").value("reserved").toBool());
    auto yaml = read(f.path);
    QVERIFY(yaml.contains("reserved: true"));
    yaml.replace("reserved: true", "reserved: false");
    QVERIFY(write(f.path,yaml));
    QVERIFY(call({"validate", f.path}).bytes.contains("RM3050"));
}

void CliEnhancementsTests::rejectsWhitespaceIdsBeforeWriting()
{
    QTemporaryDir project;
    const auto path = project.filePath("init.regmap.yaml");
    for (const auto& id : {QString("my work"), QStringLiteral("my\u00a0work"), QString("bad\tid")}) {
        QVERIFY(call({"init", path, "--workspace-id", id}).code != 0);
        QVERIFY(!QFileInfo::exists(path));
        QVERIFY(!QFileInfo::exists(project.filePath("generated")));
    }
    QCOMPARE(call({"init", path, "--workspace-id", "my-work", "--no-generate"}).code, 0);
    QCOMPARE(call({"validate", path}).code, 0);
    Fixture f;
    const auto original = read(f.path);
    for (const auto& operation : {QJsonObject{{"op","add"},{"kind","register"},{"parent_id","block-a"},
            {"id","bad id"},{"value",QJsonObject{{"name","ADD"},{"offset","auto"}}}},
            QJsonObject{{"op","copy"},{"id","status-a"},{"new_id","bad id"},{"parent_id","block-a"},
            {"value",QJsonObject{{"name","COPY"},{"offset","auto"}}}}}) {
        const auto rejected = f.apply({operation}, {"--defer-generation"});
        QVERIFY(rejected.code != 0);
        QVERIFY(rejected.bytes.contains("whitespace"));
        QCOMPARE(read(f.path), original);
        auto valid = operation;
        valid[valid.contains("new_id") ? "new_id" : "id"] = "valid-id";
        QCOMPARE(f.apply({valid}, {"--dry-run", "--defer-generation"}).code, 0);
    }
}

void CliEnhancementsTests::checksPartiallyRenamedQualifiedPaths()
{
    for (const auto& separator : {QString("."), QString(" / ")}) {
        Fixture f;
        const auto prefix = "Page_a" + separator;
        QCOMPARE(f.apply({set("status-a","description",prefix + "Common" + separator + "VERSION"),
                          set("status-b","description","Page_b.Common.VERSION")}, {"--defer-generation"}).code, 0);
        const QJsonArray partial{set("block-a","name","NewBlock"), set("version-a","name","REVISION"),
            set("status-a","description",prefix + "NewBlock" + separator + "VERSION")};
        for (const auto& options : {QStringList{"--dry-run","--defer-generation"}, QStringList{"--defer-generation"}}) {
            const auto reply = f.apply(partial,options);
            QCOMPARE(reply.code, 0);
            const auto checks = reply.result().value("reference_checks").toArray();
            QVERIFY(std::ranges::any_of(checks, [](const auto& value) {
                auto finding = value.toObject();
                return finding.value("target_id") == "version-a" && finding.value("object_id") == "status-a" &&
                       finding.value("status") == "remaining";
            }));
            QVERIFY(!std::ranges::any_of(checks, [](const auto& value) {
                return value.toObject().value("object_id") == "status-b";
            }));
        }
    }
}

void CliEnhancementsTests::checksMovedAndRenamedReferences()
{
    for (const auto& reference : {QString("Common.VERSION"), QString("NewBlock.VERSION"), QString("NewBlock.NEW")}) {
        Fixture f;
        const QJsonObject add{{"op","add"},{"kind","block"},{"id","other"},{"parent_id","page-a"},
            {"value",QJsonObject{{"name","NewBlock"},{"base","0x100"},{"size","0x100"}}}};
        const auto initial = f.apply({add,set("version-a","fixed",false),
            set("status-a","description","Read Page_a.Common.VERSION")}, {"--defer-generation"});
        QVERIFY2(initial.code == 0, initial.bytes.constData());
        const QJsonArray patch{QJsonObject{{"op","move"},{"id","version-a"},{"parent_id","other"}},
            set("version-a","name","NEW"), set("status-a","description","Read Page_a." + reference)};
        for (const auto& options : {QStringList{"--dry-run","--defer-generation"}, QStringList{"--defer-generation"}}) {
            const auto result = f.apply(patch,options);
            QVERIFY2(result.code == 0, result.bytes.constData());
            const auto checks = result.result().value("reference_checks").toArray();
            const auto unresolved = std::ranges::count_if(checks, [](const auto& value) {
                const auto item = value.toObject();
                return item.value("target_id") == "version-a" && item.value("object_id") == "status-a" &&
                       item.value("status") == "remaining";
            });
            QCOMPARE(unresolved, reference.endsWith(".NEW") ? 0 : 1);
        }
    }
}

void CliEnhancementsTests::emptyBlocksDoNotReserveAddresses()
{
    for (int base : {0, 0x4000}) {
        for (int size : {4, 65536}) {
            for (const auto* placement : {"auto", "0"}) {
                Fixture f;
                const auto yaml = QStringLiteral(
                    "schema_version: 2\nworkspace:\n  id: w\n  name: Test\n  address_spaces:\n"
                    "    - id: p\n      name: Main\n      base: 0\n      address_width: 16\n      blocks:\n"
                    "        - {id: a, name: Future, base: %1, registers: []}\n"
                    "generation:\n  output_directory: out\n  targets:\n    - {kind: xlsx, path: map.xlsx}\n").arg(base);
                QVERIFY(write(f.path, yaml.toUtf8()));
                const auto reply = f.apply({
                    QJsonObject{{"op","add"},{"kind","block"},{"parent_id","p"},{"id","used"},
                        {"value",QJsonObject{{"name","Used"},{"base",placement},{"size",size}}}},
                    QJsonObject{{"op","add"},{"kind","register"},{"parent_id","used"},{"id","reg"},
                        {"value",QJsonObject{{"name","REG"},{"offset","auto"},{"width",32}}}}
                }, {"--defer-generation"});
                QVERIFY2(reply.code == 0,reply.bytes.constData());
                QCOMPARE(f.get("used").value("absolute_base").toString(),QString("0x0"));
                QCOMPARE(f.get("reg").value("offset").toString(),QString("0x0"));
            }
        }
    }
}

void CliEnhancementsTests::allocatesAroundReservedAndFinalSlots()
{
    for (const auto& offset : {QString("0x0"), QString("0xFFFFFFFFFFFFFFF8"), QString("0xFFFFFFFFFFFFFFFC")}) {
        Fixture f;
        const bool reserved = offset == "0x0";
        const auto yaml = QStringLiteral(
            "schema_version: 2\nworkspace:\n  id: w\n  name: Test\n  address_spaces:\n"
            "    - id: p\n      name: Main\n      base: 0\n      address_width: 64\n      blocks:\n"
            "        - id: a\n          name: A\n          base: 0\n          registers:\n"
            "            - {id: reg, name: REG, offset: %1, width: 32, access: rw, fields: []}\n%2"
            "generation:\n  output_directory: out\n  targets:\n    - {kind: xlsx, path: map.xlsx}\n")
            .arg(offset, reserved ? QStringLiteral(
                "        - id: b\n          name: B\n          base: 4\n          size: 16\n          registers:\n"
                "            - {id: end, name: END, offset: 8, width: 32, access: rw, fields: []}\n") : QString{});
        QVERIFY(write(f.path, yaml.toUtf8()));
        const auto validate = call({"validate",f.path});
        QVERIFY2(validate.code == 0,validate.bytes.constData());
        const auto add = [](QString value) {
            return QJsonObject{{"op","add"},{"kind","register"},{"id","newreg"},{"parent_id","a"},
                {"value",QJsonObject{{"name","EXTRA"},{"offset",value}}}};
        };
        if (reserved) {
            const auto blocked = f.apply({add("0x4")},{"--dry-run","--defer-generation"});
            QVERIFY(blocked.code != 0);
            QVERIFY(blocked.bytes.contains("RM3025"));
        }
        const auto reply = f.apply({add("auto")});
        QVERIFY2(reply.code == 0,reply.bytes.constData());
        const auto wanted = reserved ? "0x14" : offset.endsWith("F8") ? "0xFFFFFFFFFFFFFFFC" : "0x0";
        QCOMPARE(f.get("newreg").value("offset").toString().toUpper(), QString(wanted).toUpper());
        if (!reserved) {
            QXlsx::Document book(f.xlsx);
            QVERIFY(book.load());
            QVERIFY(book.selectSheet("Overview"));
            QCOMPARE(book.read(5,10).toString(), QString("0xFFFFFFFFFFFFFFFF"));
            QCOMPARE(book.read(5,4).toString(), QString("0x10000000000000000"));
            QCOMPARE(book.read(5,8).toString(), QString("Auto (0x10000000000000000)"));
        }
    }
}

void CliEnhancementsTests::refusesAmbiguousGenerationAndMultipleDocuments()
{
    Fixture f;
    const auto source = read(f.path);
    QVERIFY(QDir().mkpath(f.directory.filePath("out")));
    QVERIFY(write(f.xlsx, "original workbook"));
    const auto check = [&](const QByteArray& input, const QString& code) {
        QVERIFY(write(f.path, input));
        const auto validation = call({"validate", f.path});
        QVERIFY(validation.code != 0);
        QVERIFY2(validation.bytes.contains(code.toUtf8()), validation.bytes.constData());
        const QString hash = "sha256:" + QString::fromLatin1(
            QCryptographicHash::hash(input, QCryptographicHash::Sha256).toHex());
        const auto change = call({"apply", f.path, "-", "--expect", hash},
            {{"api_version", 1}, {"operations", QJsonArray{set("status-a","description","change")}}});
        QVERIFY(change.code != 0);
        QCOMPARE(read(f.path), input);
        QCOMPARE(read(f.xlsx), QByteArray("original workbook"));
        QVERIFY(!QFileInfo::exists(f.directory.filePath("out/other.xlsx")));
        QVERIFY(loadWorkspaceFromProjectText(input.toStdString(), f.path.toStdWString()).hasErrors());
    };
    for (const auto& line : {QByteArray("  output_directory: out"), QByteArray("  targets:"),
                             QByteArray("      path: map.xlsx")}) {
        QVERIFY(source.contains(line));
        auto duplicated = source;
        duplicated.replace(line, line + '\n' + QByteArray(line).replace("map.xlsx", "other.xlsx"));
        check(duplicated, "RM1106");
    }
    auto options = source;
    options.replace("path: map.xlsx", "path: map.xlsx\n      options:\n        enum_tables: full\n        enum_tables: consecutive");
    check(options, "RM1106");
    check(source + "\n---\n" + source, "RM1000");
    QVERIFY(write(f.path, "---\n" + source + "\n...\n"));
    QCOMPARE(call({"validate", f.path}).code, 0);
}

void CliEnhancementsTests::distinguishesDuplicateKeysAndOverlappingRegisters()
{
    Fixture f;
    const auto original = read(f.path);
    const auto key = original.indexOf("offset: 0x4");
    QVERIFY(key > 0);
    const auto start = original.lastIndexOf('\n', key) + 1;
    const auto end = original.indexOf('\n', key);
    auto duplicate = original;
    auto repeated = original.sliced(start, end - start);
    repeated.replace("0x4", "0x8");
    duplicate.insert(end, '\n' + repeated);
    QVERIFY(write(f.path, duplicate));
    const auto diagnostic = [](const Reply& reply, const QString& code) {
        for (const auto& value : reply.root.value("diagnostics").toArray())
            if (value.toObject().value("code") == code) return value.toObject();
        return QJsonObject{};
    };
    const auto repeatedReply = call({"validate", f.path});
    QVERIFY(repeatedReply.code != 0);
    const auto error = diagnostic(repeatedReply, "RM1106");
    const auto first = error.value("related_source").toObject();
    const auto second = error.value("source").toObject();
    QCOMPARE(first.value("row").toInteger(), original.first(key).count('\n') + 1);
    QCOMPARE(second.value("row").toInteger(), first.value("row").toInteger() + 1);
    QCOMPARE(first.value("column").toInteger(), key - start + 1);
    QCOMPARE(second.value("column"), first.value("column"));
    QCOMPARE(second.value("cell"), first.value("cell"));
    QVERIFY(first.value("cell").toString().endsWith(".offset"));
    QCOMPARE(QDir::fromNativeSeparators(first.value("file").toString()), f.path);
    QCOMPARE(read(f.path), duplicate);

    auto overlap = original;
    overlap.replace(key, sizeof("offset: 0x4") - 1, "offset: 0x0");
    QVERIFY(write(f.path, overlap));
    const auto overlapping = call({"validate", f.path});
    QCOMPARE(overlapping.code, 1);
    QVERIFY(diagnostic(overlapping, "RM1106").isEmpty());
    const auto conflict = diagnostic(overlapping, "RM3024");
    QVERIFY(conflict.value("source").toObject().value("row").toInt() > 0);
    QVERIFY(conflict.value("related_source").toObject().value("row").toInt() > 0);
    QVERIFY(conflict.value("source") != conflict.value("related_source"));
}

void CliEnhancementsTests::reportsContentAndPermissionOperations()
{
    Fixture f;
    auto generated = call({"generate", f.path});
    QCOMPARE(generated.code, 0);
    QVERIFY(generated.result().value("written").toBool());
    const auto original = read(f.xlsx);
    QVERIFY(original.startsWith("PK"));
    const auto modified = QFileInfo(f.xlsx).lastModified();
    QVERIFY(QFile::setPermissions(f.xlsx, QFileDevice::ReadOwner | QFileDevice::WriteOwner));
    const auto preview = call({"generate", f.path, "--dry-run"}).result().value("artifacts").toArray().first().toObject();
    QCOMPARE(preview.value("action").toString(), QStringLiteral("set_permissions"));
    QCOMPARE(preview.value("permissions_changed"), QJsonValue(false));
    for (bool repair : {true, false}) {
        generated = call({"generate", f.path});
        QCOMPARE(generated.code, 0);
        const auto item = generated.result().value("artifacts").toArray().first().toObject();
        QCOMPARE(item.value("action").toString(), repair ? QStringLiteral("permissions_updated") : QStringLiteral("skipped"));
        QCOMPARE(generated.result().value("written"), QJsonValue(false));
        QCOMPARE(generated.result().value("permissions_changed"), QJsonValue(repair));
        QCOMPARE(item.value("written"), QJsonValue(false));
        QCOMPARE(item.value("permissions_changed"), QJsonValue(repair));
        QCOMPARE(item.value("skipped"), QJsonValue(!repair));
        QCOMPARE(item.value("failed"), QJsonValue(false));
        QVERIFY(item.value("read_only").toBool());
        QCOMPARE(QFileInfo(f.xlsx).lastModified(), modified);
        QCOMPARE(read(f.xlsx), original);
    }
    for (bool repair : {false,true}) {
        if (repair) QVERIFY(QFile::setPermissions(f.xlsx, QFileDevice::ReadOwner | QFileDevice::WriteOwner));
        const auto edit = set("status-a","fixed",repair);
        const auto dry = f.apply({edit},{"--dry-run"});
        QCOMPARE(dry.code,0);
        QCOMPARE(dry.result()["outputs_written"],QJsonValue(false));
        const auto applied = f.apply({edit});
        QVERIFY2(applied.code == 0,applied.bytes.constData());
        const auto result = applied.result();
        QVERIFY(result["saved"].toBool());
        QVERIFY(result["generated"].toBool());
        QVERIFY(result["outputs_current"].toBool());
        QCOMPARE(result["outputs_written"],QJsonValue(false));
        const auto artifact = result["artifacts"].toArray().at(0).toObject();
        QCOMPARE(artifact["written"],QJsonValue(false));
        QCOMPARE(artifact["permissions_changed"],QJsonValue(repair));
        QCOMPARE(artifact["skipped"],QJsonValue(!repair));
        QCOMPARE(QFileInfo(f.xlsx).lastModified(),modified);
        QCOMPARE(read(f.xlsx),original);
    }
    const auto visible = f.apply({set("status-a","description","New status")});
    QVERIFY2(visible.code == 0,visible.bytes.constData());
    QCOMPARE(visible.result()["outputs_written"],QJsonValue(true));
    QVERIFY(visible.result()["artifacts"].toArray().at(0).toObject()["written"].toBool());
    QVERIFY(read(f.xlsx) != original);
    // Move the newly committed file between the real write and chmod operations.
    const auto path = f.directory.filePath("replacement.xlsx");
    const auto captured = f.directory.filePath("committed.xlsx");
    GeneratedArtifact artifact{GenerationTargetKind::xlsx, std::filesystem::path(path.toStdWString()),
                               {original.begin(), original.end()}};
    const auto interrupted = regmap::cli::writeArtifactsWithReport({artifact},
        [&](std::string_view stage, double, std::uint64_t bytes, bool ok) {
            if (stage == "write.xlsx" && ok && bytes > 0) QVERIFY(QFile::rename(path, captured));
        });
    const auto item = interrupted.artifacts.first().toObject();
    QCOMPARE(read(captured), original);
    QCOMPARE(interrupted.writtenCount, 1);
    QCOMPARE(interrupted.failedCount, 1);
    QCOMPARE(item.value("written"), QJsonValue(true));
    QCOMPARE(item.value("permissions_changed"), QJsonValue(false));
    QCOMPARE(item.value("failed"), QJsonValue(true));
    QVERIFY(!interrupted.diagnostics.empty());
    QCOMPARE(interrupted.diagnostics.front().code, std::string("RM4000"));
    const auto alreadyProtected = regmap::cli::writeArtifactsWithReport({artifact},
        [&](std::string_view stage, double, std::uint64_t bytes, bool ok) {
            if (stage == "write.xlsx" && ok && bytes > 0)
                QVERIFY(QFile::setPermissions(path, QFileDevice::ReadOwner));
        });
    QVERIFY(alreadyProtected.successful());
    const auto protectedItem = alreadyProtected.artifacts.first().toObject();
    QCOMPARE(protectedItem.value("written"), QJsonValue(true));
    QCOMPARE(protectedItem.value("permissions_changed"), QJsonValue(false));
    QCOMPARE(read(path), original);
    // A failure before commit cannot claim either mutation.
    artifact.path = std::filesystem::path(captured.toStdWString()) / "invalid.xlsx";
    const auto blocked = regmap::cli::writeArtifactsWithReport({artifact});
    QCOMPARE(blocked.writtenCount, 0);
    QCOMPARE(blocked.failedCount, 1);
    QCOMPARE(blocked.artifacts.first().toObject().value("permissions_changed"), QJsonValue(false));
}

void CliEnhancementsTests::resolvesAncestorThroughItsChildren()
{
    for (const auto& separator : {QString("."), QString("/"), QString(" / ")}) {
        Fixture f;
        const auto path = "Control" + separator + "ENABLE";
        const auto setup = f.apply({set("block-a","name","Control"), set("version-a","name","ENABLE"),
            set("version-b","name","Control"),set("status-b","description","Read " + path)}, {"--defer-generation"});
        QCOMPARE(setup.code, 0);
        const auto response = call({"references",f.path,"block-a","version-a","version-b"});
        QCOMPARE(response.code, 0);
        QStringList hits;
        for (const auto& r : response.result()["references"].toArray()) {
            const auto finding = r.toObject();
            if (finding["object_id"] == "status-b" && finding["kind"] == "text") {
                QVERIFY(!finding["ambiguous"].toBool());
                hits << finding["target_id"].toString();
            }
        }
        hits.sort();
        QCOMPARE(hits, QStringList({"block-a","version-a"}));
        const auto shadow = f.apply({set("version-b","name","OTHER")}, {"--dry-run","--defer-generation"});
        QCOMPARE(shadow.result()["remaining_reference_count"].toInt(-1), 0);
        for (const auto& args : {QStringList{"--dry-run","--defer-generation"},QStringList{"--defer-generation"}}) {
            const auto renamed = f.apply({set("block-a","name","BankControl")}, args);
            QCOMPARE(renamed.code, 0);
            QCOMPARE(renamed.result()["remaining_reference_count"].toInt(-1), 1);
        }
    }
}

void CliEnhancementsTests::resolvesQualifiedReferencesAfterSentences()
{
    Fixture f;
    const auto text = QStringLiteral("Done. Page_b.Common.VERSION\nDone.\nPage_b / Common / VERSION\n"
                                     "完成。Page_b/Common/VERSION\nDone. VERSION\n"
                                     "Unknown.Page_b.Common.VERSION\nWrong / Page_b / Common / VERSION");
    QCOMPARE(f.apply({set("status-a", "description", text)}, {"--defer-generation"}).code, 0);
    const auto saved = read(f.path);
    for (const auto& [id, expected] : {std::pair{"version-a", 1}, std::pair{"version-b", 3}}) {
        const auto reply = call({"references", f.path, id});
        QCOMPARE(reply.code, 0);
        int found = 0;
        for (const auto& entry : reply.result().value("references").toArray()) {
            const auto item = entry.toObject();
            if (item.value("object_id") != "status-a" || item.value("kind") != "text") continue;
            QCOMPARE(item.value("target_id").toString(), QString::fromLatin1(id));
            QVERIFY(!item.value("ambiguous").toBool());
            ++found;
        }
        QCOMPARE(found, expected);
    }
    QCOMPARE(read(f.path), saved);
}

void CliEnhancementsTests::previewsRenameAndReferenceFixTogether()
{
    Fixture f;
    QCOMPARE(f.apply({set("status-a","description",QStringLiteral("读取VERSION完成后处理")),
        set("status-b","description","VERSION")},{"--defer-generation"}).code,0);
    const auto original = read(f.path);
    const auto preview = f.apply({set("version-a","name","REVISION")},{"--dry-run","--defer-generation","--changes","summary"});
    QCOMPARE(preview.code,0); QCOMPARE(read(f.path),original);
    const auto findings = preview.result().value("reference_checks").toArray();
    QVERIFY(std::ranges::any_of(findings,[](const QJsonValue& value) {
        const auto item = value.toObject();
        return item.value("object_id") == "status-a" && item.value("status") == "remaining" && item.value("kind") == "text";
    }));
    QVERIFY(!std::ranges::any_of(findings,[](const QJsonValue& value) { return value.toObject().value("object_id") == "status-b"; }));
    const auto other = f.get("version-b");
    const auto applied = f.apply({set("status-a","description",QStringLiteral("读取REVISION完成后处理")),set("version-a","name","REVISION")},{"--defer-generation"});
    QCOMPARE(applied.code,0); QCOMPARE(applied.result().value("remaining_reference_count").toInt(),0);
    QVERIFY(std::ranges::any_of(applied.result().value("reference_checks").toArray(),[](const QJsonValue& value) {
        return value.toObject().value("object_id") == "status-a" && value.toObject().value("status") == "resolved";
    }));
    const auto after = f.get("version-b");
    for (const auto* property : {"address","offset","width","access"}) {
        QVERIFY(other.contains(property));
        QCOMPARE(after.value(property),other.value(property));
    }
    QCOMPARE(f.get("status-b").value("description").toString(),QStringLiteral("VERSION"));
}

void CliEnhancementsTests::deletesWithExplicitReferenceFixWithoutMovingOtherObjects()
{
    Fixture f;
    QCOMPARE(f.apply({set("status-a","description","VERSION is the source"),set("status-b","description","VERSION is local")},{"--defer-generation"}).code,0);
    const auto other = f.get("version-b"), status = f.get("status-a"), field = f.get("field-b-0");
    const QJsonObject remove{{"op","remove"},{"id","version-a"},{"cascade",true}};
    const auto preview = f.apply({remove},{"--dry-run","--defer-generation"});
    QCOMPARE(preview.code,0); QVERIFY(preview.result().value("remaining_reference_count").toInt() > 0);
    const auto applied = f.apply({set("status-a","description","Source removed by this patch"),remove},{"--defer-generation"});
    QCOMPARE(applied.code,0); QCOMPARE(applied.result().value("remaining_reference_count").toInt(),0);
    for (const auto* property : {"address","offset","width","access"}) {
        QVERIFY(other.contains(property)); QVERIFY(status.contains(property));
        QCOMPARE(f.get("version-b").value(property),other.value(property));
        QCOMPARE(f.get("status-a").value(property),status.value(property));
    }
    for (const auto* property : {"msb","lsb","width","software_access","hardware_access"}) {
        QVERIFY(field.contains(property));
        QCOMPARE(f.get("field-b-0").value(property),field.value(property));
    }
    QCOMPARE(f.get("status-b").value("description").toString(),QStringLiteral("VERSION is local"));
    QCOMPARE(call({"get",f.path,"version-a"}).code,1);
}
void CliEnhancementsTests::projectsWithoutChangingQuerySemantics()
{
    Fixture f;
    const auto text = [](const QStringList& args) {
        QString input, out, err;
        QTextStream in(&input,QIODevice::ReadOnly), output(&out), error(&err);
        const auto code = regmap::cli::run(args,in,output,error);
        return code == 0 ? out : err;
    };
    QCOMPARE(f.apply({set("version-a","name","ENABLE"),set("status-a","description","Uses ENABLE")},
                     {"--defer-generation"}).code,0);
    const QStringList find{"find",f.path,"ENA","--kind","register","--parent","block-a"};
    const auto expected = QStringLiteral("version-a\tENABLE\t0x0\tname\t2\nstatus-a\tSTATUS\t0x4\tdescription\t3\n");
    QCOMPARE(text(find + QStringList{"--properties","name,address"}), expected);
    QCOMPARE(text(find + QStringList{"--properties","id,match_rank,name,address,match_field"}), expected);
    QCOMPARE(text({"list",f.path,"--kind","register","--parent","block-a","--properties","address,name,lsb"}),
             QStringLiteral("version-a\t0x0\tENABLE\tnull\nstatus-a\t0x4\tSTATUS\tnull\n"));
    QVERIFY(text(find).startsWith("register\tversion-a\t"));
    const auto json = call(find + QStringList{"--properties","name,address"});
    QCOMPARE(json.root["result"].toArray().first().toObject().size(), 3);
    const auto full=call({"list",f.path,"--kind","register","--limit","1"});
    const auto small=call({"list",f.path,"--kind","register","--limit","1","--properties","name,address"});
    QCOMPARE(small.code,0); QCOMPARE(full.root.value("result_metadata"),small.root.value("result_metadata"));
    const auto item=small.root.value("result").toArray().first().toObject(); QCOMPARE(item.size(),3); QVERIFY(item.contains("id"));
    const auto many=call({"get-many",f.path,"version-a","missing","version-a","--properties","name"});
    const auto items=many.result().value("items").toArray(); QCOMPARE(items.size(),3);
    QCOMPARE(items[0].toObject().value("object").toObject().size(),2);
    QVERIFY(items[1].toObject().value("object").isNull()); QCOMPARE(items[2].toObject().value("request_index").toInteger(),2);
    QCOMPARE(call({"get",f.path,"version-a","--properties","typo"}).code,2);
    const auto stale=call({"get",f.path,"version-a","--expect","sha256:"+QString(64,'0'),"--properties","name"});
    QCOMPARE(stale.code,3); QVERIFY(!stale.root.value("result").toObject().contains("name"));
}
void CliEnhancementsTests::projectsPublicPropertiesThroughExecutable()
{
    Fixture f;
    QCOMPARE(f.apply({set("page-a","base","0x40000000"),
        set("field-a-0","software_access","rw"), set("field-a-0","hardware_access","ro")},
        {"--defer-generation"}).code, 0);
    const auto original = read(f.path);
    const auto invoke = [](QStringList arguments) {
        arguments.prepend("--json");
        QProcess process;
        process.start(QString::fromUtf8(REGMAP_CLI_EXECUTABLE), arguments);
        if (!process.waitForFinished(30000))
            return Reply{-1, {}, {}, process.errorString()};
        const auto bytes = process.readAllStandardOutput();
        return Reply{process.exitStatus() == QProcess::NormalExit ? process.exitCode() : -1,
            QJsonDocument::fromJson(bytes).object(), bytes, QString::fromUtf8(process.readAllStandardError())};
    };
    const auto schemaReply = invoke({"schema"});
    QCOMPARE(schemaReply.code, 0);
    const auto schema = schemaReply.result();
    const auto contract = schema.value("projection_contract").toObject();
    const auto allowed = contract.value("allowed_properties").toArray();
    QStringList propertyNames;
    for (const auto& property : allowed) propertyNames.append(property.toString());
    QVERIFY(!propertyNames.isEmpty());
    for (const auto* name : {"software_access","hardware_access","absolute_base","pages"})
        QVERIFY(propertyNames.contains(name));
    const auto properties = propertyNames.join(',');
    const auto projectedObject = [&](const QJsonObject& object) {
        QJsonObject expected{{"id", object.value("id")}};
        for (const auto& name : propertyNames)
            expected.insert(name, object.contains(name) ? object.value(name) : QJsonValue(QJsonValue::Null));
        return expected;
    };
    const std::vector<QStringList> queries{
        {"get",f.path}, {"get",f.path,"page-a"}, {"get",f.path,"block-a"},
        {"get",f.path,"version-a"}, {"get",f.path,"field-a-0"}, {"get",f.path,"field-a-0-e0"},
        {"get-many",f.path,"workspace","page-a","block-a","version-a","field-a-0","field-a-0-e0","missing","field-a-0"},
        {"list",f.path,"--all"}, {"list",f.path,"--kind","field","--offset","1","--limit","2"},
        {"find",f.path,"F","--kind","field","--offset","1","--limit","2"}
    };
    for (const auto& arguments : queries) {
        const auto full = invoke(arguments);
        QCOMPARE(full.code, arguments.front() == "get-many" ? 1 : 0);
        QVERIFY2(!full.root.isEmpty(), full.bytes.constData());
        auto requested = arguments;
        requested.append({"--properties", properties});
        const auto projected = invoke(requested);
        QCOMPARE(projected.code, full.code);
        auto expected = full.root;
        const auto result = full.root.value("result");
        if (result.isArray()) {
            QJsonArray objects;
            for (const auto& value : result.toArray()) {
                const auto object = value.toObject();
                for (const auto& key : object.keys()) QVERIFY2(propertyNames.contains(key), qPrintable(key));
                objects.append(projectedObject(object));
            }
            expected.insert("result", objects);
        } else if (arguments.front() == "get-many") {
            auto batch = result.toObject();
            QJsonArray items;
            for (const auto& value : batch.value("items").toArray()) {
                auto item = value.toObject();
                if (item.value("found").toBool()) {
                    const auto object = item.value("object").toObject();
                    for (const auto& key : object.keys()) QVERIFY2(propertyNames.contains(key), qPrintable(key));
                    item.insert("object", projectedObject(object));
                }
                items.append(item);
            }
            batch.insert("items", items);
            expected.insert("result", batch);
        } else {
            const auto object = result.toObject();
            for (const auto& key : object.keys()) QVERIFY2(propertyNames.contains(key), qPrintable(key));
            expected.insert("result", projectedObject(object));
        }
        QCOMPARE(projected.root, expected);
    }
    const auto field = invoke({"get",f.path,"field-a-0","--properties","software_access,hardware_access"});
    QCOMPARE(field.code, 0);
    QCOMPARE(field.result(), (QJsonObject{{"id","field-a-0"},{"software_access","rw"},{"hardware_access","ro"}}));
    const auto block = invoke({"get",f.path,"block-a","--properties","name,absolute_base"});
    QCOMPARE(block.code, 0);
    QCOMPARE(block.result(), (QJsonObject{{"id","block-a"},{"name","Common"},{"absolute_base","0x40000000"}}));
    const auto aliases = invoke({"get",f.path,"field-a-0","--properties","sw_access,hw_access"});
    QCOMPARE(aliases.code, 0);
    QCOMPARE(aliases.result(), (QJsonObject{{"id","field-a-0"},{"sw_access",QJsonValue::Null},{"hw_access",QJsonValue::Null}}));

    const std::vector<QStringList> boundaries{
        {"list",f.path}, {"find",f.path,"F"}, {"get",f.path,"field-a-0"}, {"get-many",f.path,"field-a-0"}
    };
    for (const auto& arguments : boundaries) {
        for (const auto* invalid : {"not_a_public_property","software_access,software_access"}) {
            auto requested = arguments;
            requested.append({"--properties",invalid});
            const auto failed = invoke(requested);
            QCOMPARE(failed.code, 2);
            QCOMPARE(failed.root.value("error_code").toString(), "RMC1000");
        }
        auto stale = arguments;
        stale.append({"--expect","sha256:"+QString(64,'0')});
        const auto failed = invoke(stale);
        QCOMPARE(failed.code, 3);
        stale.append({"--properties",properties});
        const auto projected = invoke(stale);
        QCOMPARE(projected.code, 3);
        auto expectedFailure = failed.root;
        if (arguments.front() == "get-many") {
            // Existing projected revision failures include an empty items array.
            auto result = expectedFailure.value("result").toObject();
            result.insert("items", QJsonArray{});
            expectedFailure.insert("result", result);
        }
        QCOMPARE(projected.root, expectedFailure);

        const auto help = invoke({"help",arguments.front()});
        QCOMPARE(help.code, 0);
        QCOMPARE(help.result().value("projection_contract"), QJsonValue(contract));
        auto schemaOptions = schema.value("command_argument_schemas").toObject().value(arguments.front()).toObject().value("options").toArray();
        auto helpOptions = help.result().value("argument_schema").toObject().value("options").toArray();
        QCOMPARE(helpOptions, schemaOptions);
        bool documented = false;
        for (const auto& option : helpOptions) if (option.toObject().value("name") == "--properties") {
            QCOMPARE(option.toObject().value("allowed_values").toArray(), allowed);
            documented = true;
        }
        QVERIFY(documented);
        QProcess process;
        process.start(QString::fromUtf8(REGMAP_CLI_EXECUTABLE), {"help",arguments.front()});
        QVERIFY(process.waitForFinished(30000));
        QCOMPARE(process.exitCode(), 0);
        const auto text = process.readAllStandardOutput();
        QVERIFY(text.contains(properties.toUtf8()));
    }
    QCOMPARE(read(f.path), original);
}

void CliEnhancementsTests::batchesSelectExactlyAndRollback()
{
    Fixture f; const auto before=read(f.path);
    const QJsonObject selector{{"kind","register"},{"names",QJsonArray{"VERSION"}},{"parents",QJsonArray{"page-a"}},{"recursive",true},{"tags",QJsonArray{"common"}}};
    QJsonObject batch{{"op","set-many"},{"select",selector},{"expect_count",1},{"values",QJsonObject{{"description","updated"},{"name","VERSION_UPDATED"}}}};
    const auto preview=f.apply({batch},{"--dry-run","--defer-generation"}); QCOMPARE(preview.code,0); QCOMPARE(read(f.path),before);
    QCOMPARE(preview.result().value("changes").toArray()[0].toObject().value("matched_count").toInt(),1);
    const auto actual=f.apply({batch},{"--defer-generation"}); QCOMPARE(actual.code,0);
    QCOMPARE(f.get("version-a").value("description").toString(),"updated"); QCOMPARE(f.get("version-b").value("description").toString(),"");
    const auto saved=read(f.path); batch.insert("expect_count",2);
    QCOMPARE(f.apply({batch},{"--defer-generation"}).code,2); QCOMPARE(read(f.path),saved);
    QJsonObject fields{{"op","set-many"},{"select",QJsonObject{{"kind","field"},{"parents",QJsonArray{"version-a"}},{"tags",QJsonArray{"common"}}}},
        {"expect_count",6},{"values",QJsonObject{{"description","fields"}}}};
    QCOMPARE(f.apply({fields},{"--defer-generation"}).code,0);
    const auto beforeDelete=read(f.path);
    const QJsonObject remove{{"op","remove-many"},{"select",QJsonObject{{"ids",QJsonArray{"version-b"}}}},{"expect_count",1}};
    QCOMPARE(f.apply({set("version-a","description","must rollback"),remove},{"--defer-generation"}).code,2);
    QCOMPARE(read(f.path),beforeDelete);
    auto cascade=remove;cascade.insert("cascade",true);QCOMPARE(f.apply({cascade},{"--defer-generation"}).code,0);
    QCOMPARE(call({"get",f.path,"version-b"}).code,1);
}
void CliEnhancementsTests::snapshotsCoupledBatchProperties()
{
    Fixture f;
    const auto path = std::filesystem::path(f.path.toStdWString());
    auto project = openProject(path);
    QVERIFY(project.workspace && project.manifest);
    for (auto& page : project.workspace->addressSpaces) {
        auto& fields = page.blocks[0].registers[0].fields;
        fields.resize(1);
        fields[0].lsb = page.id == "page-a" ? 28 : 0;
        fields[0].msb = fields[0].lsb + 3;
    }
    QVERIFY(saveProjectFile(*project.manifest, *project.workspace).empty());
    const QJsonObject selector{{"kind","field"},{"ids",QJsonArray{"field-b-0","field-a-0"}}};
    const auto batch = [&](QJsonObject values) {
        return QJsonObject{{"op","set-many"},{"select",selector},{"expect_count",2},{"values",values}};
    };
    const QJsonObject high{{"lsb",28},{"msb",31}}, low{{"lsb",0},{"msb",3}};
    const QJsonObject narrow{{"msb",3},{"width",4}}, wide{{"msb",7},{"width",8}};
    const auto detail = [](QString id, QJsonObject before, QJsonObject after) {
        return QJsonObject{{"id",id},{"before",before},{"after",after}};
    };
    const auto original = read(f.path);
    for (const auto& args : {QStringList{"--dry-run"}, QStringList{}}) {
        const auto result = f.apply({batch(low),batch(wide)}, args + QStringList{"--defer-generation"});
        QVERIFY2(result.code == 0, result.bytes.constData());
        const auto changes = result.result()["changes"].toArray();
        QCOMPARE(changes.size(), 2);
        QVERIFY(changes.at(0).toObject()["changed"].toBool());
        QCOMPARE(changes.at(0).toObject()["details"].toArray(),
                 QJsonArray({detail("field-a-0",high,low), detail("field-b-0",low,low)}));
        QCOMPARE(changes.at(1).toObject()["details"].toArray(),
                 QJsonArray({detail("field-a-0",narrow,wide), detail("field-b-0",narrow,wide)}));
        if (!args.isEmpty()) QCOMPARE(read(f.path), original);
    }
    for (const auto& id : {"field-a-0","field-b-0"}) {
        const auto object = f.get(id);
        QCOMPARE(object["lsb"].toInt(-1), 0);
        QCOMPARE(object["msb"].toInt(-1), 7);
        QCOMPARE(object["width"].toInt(-1), 8);
    }
    // Width restores the original MSB after an intermediate write.
    const auto saved = read(f.path);
    const auto same = f.apply({batch({{"msb",6},{"width",8}})}, {"--defer-generation"});
    QVERIFY2(same.code == 0, same.bytes.constData());
    const auto change = same.result()["changes"].toArray().at(0).toObject();
    QCOMPARE(change["details"].toArray(),
             QJsonArray({detail("field-a-0",wide,wide), detail("field-b-0",wide,wide)}));
    QVERIFY(!change["changed"].toBool(true));
    QVERIFY(!same.result()["saved"].toBool(true));
    QCOMPARE(read(f.path), saved);
}

void CliEnhancementsTests::summarizesSuccessAndFailureWithoutLosingReferences()
{
    Fixture f;
    QJsonObject first=set("version-a","description","one"); first.insert("ref","first");
    QJsonObject next=set("version-a","description","two");next.insert("id",QJsonObject{{"ref","first"}});
    const auto full=f.apply({first,next},{"--dry-run","--defer-generation"});
    const auto compact=f.apply({first,next},{"--dry-run","--defer-generation","--changes","summary"});
    QCOMPARE(compact.code,0); QCOMPARE(compact.result().value("new_revision"),full.result().value("new_revision"));
    QVERIFY(!compact.result().value("changes").toArray()[0].toObject().contains("before"));
    const auto failed=f.apply({first,set("missing","description","bad")},{"--dry-run","--changes","summary"});
    QCOMPARE(failed.code,2);const auto failure=failed.result().value("failure").toObject();
    QCOMPARE(failure.value("operation_index").toInt(),1);QCOMPARE(failure.value("json_pointer").toString(),"/operations/1");
    QVERIFY(failure.value("completed_operations_rolled_back").toBool());QVERIFY(!failure.value("writes_performed").toBool());
    const auto copy=f.directory.filePath("before.yaml");QVERIFY(write(copy,read(f.path)));
    QCOMPARE(f.apply({first},{"--defer-generation"}).code,0);
    const auto diff=call({"diff",copy,f.path,"--changes","summary"});QCOMPARE(diff.code,0);QVERIFY(diff.result().value("changed").toBool());
    QVERIFY(!diff.result().value("changes").toArray()[0].toObject().contains("after"));
}
void CliEnhancementsTests::validatesScopedRulesAndExceptions()
{
    Fixture f;const auto rules=f.directory.filePath("rules.json");
    QJsonObject rule{{"id","common-version"},{"scope",QJsonObject{{"kind","block"},{"names",QJsonArray{"Common"}}}},
        {"select",QJsonObject{{"kind","register"},{"names",QJsonArray{"VERSION"}}}},
        {"assert",QJsonObject{{"count",1},{"same",QJsonArray{"layout","description"}},{"properties",QJsonObject{{"description",""}}}}}};
    auto saveRules=[&] { return write(rules,QJsonDocument(QJsonObject{{"version",1},{"rules",QJsonArray{rule}}}).toJson()); };
    QVERIFY(saveRules());QCOMPARE(call({"validate",f.path,"--rules",rules}).code,0);
    const auto before=read(f.path);const auto failed=f.apply({set("version-b","description","board-specific")},{"--rules",rules,"--defer-generation"});
    QCOMPARE(failed.code,1);QCOMPARE(read(f.path),before);QVERIFY(!failed.result().value("rule_findings").toArray().isEmpty());
    const auto finding=failed.result().value("rule_findings").toArray().first().toObject();
    QCOMPARE(finding.value("page_id").toString(),"page-b");QVERIFY(finding.contains("expected"));QVERIFY(finding.contains("actual"));
    rule.insert("severity","warning");QVERIFY(saveRules());QCOMPARE(f.apply({set("version-b","description","board-specific")},{"--rules",rules,"--defer-generation"}).code,0);
    rule.insert("severity","error");rule.insert("scope",QJsonObject{{"kind","block"},{"exclude_ids",QJsonArray{"page-b"}}});
    QVERIFY(saveRules());QCOMPARE(call({"validate",f.path,"--rules",rules}).code,0);
    rule=QJsonObject{{"id","enum-required"},{"select",QJsonObject{{"kind","field"},{"names",QJsonArray{"F0"}}}},
        {"assert",QJsonObject{{"enum_values",QJsonArray{"0x0","0x1","0x2"}}}}};
    QVERIFY(saveRules());const auto invalid=call({"validate",f.path,"--rules",rules});QCOMPARE(invalid.code,1);
    QCOMPARE(invalid.result().value("rule_findings").toArray().size(),2);
    rule=QJsonObject{{"id","literal-description"},{"select",QJsonObject{{"ids",QJsonArray{"version-a"}}}},
        {"assert",QJsonObject{{"properties",QJsonObject{{"description","1"}}}}}};
    QVERIFY(saveRules());QCOMPARE(f.apply({set("version-a","description","0x1")},{"--defer-generation"}).code,0);
    QCOMPARE(call({"validate",f.path,"--rules",rules}).code,1);
}
void CliEnhancementsTests::defersAndSelectsOutputsWithRevisionGuards()
{
    Fixture f; QCOMPARE(call({"generate",f.path}).code,0);
    const auto x=read(f.xlsx); const auto previous=revision(f.path);
    const auto saved=f.apply({set("version-a","description","changed")},{"--defer-generation","--stats"});
    QCOMPARE(saved.code,0);QVERIFY(saved.result().value("saved").toBool());QCOMPARE(saved.result().value("generation_state").toString(),"deferred");
    QVERIFY(saved.result().value("outputs_current").isNull());QCOMPARE(saved.result().value("pending_outputs").toArray().size(),1);
    QCOMPARE(read(f.xlsx),x);
    QCOMPARE(call({"generate",f.path,"--expect",previous}).code,3); QCOMPARE(read(f.xlsx),x);
    const auto selected=f.apply({set("version-a","description","changed again")},{"--target","xlsx"});
    QCOMPARE(selected.code,0); QVERIFY(selected.result().value("pending_outputs").toArray().isEmpty());
    QVERIFY(read(f.xlsx)!=x);
    QCOMPARE(call({"generate",f.path,"--expect",revision(f.path)}).code,0);
    QCOMPARE(call({"status",f.path,"--require-current"}).code,0);
    QCOMPARE(f.apply({}, {"--defer-generation","--target","xlsx"}).code,2);
}
void CliEnhancementsTests::exactFindPreservesSignificantWhitespace()
{
    Fixture f;
    for (const auto& name : {QStringLiteral(" POWER"), QStringLiteral("POWER "),
                             QStringLiteral("POWER\u00a0"), QStringLiteral("POWER\u3000")}) {
        const auto setup = f.apply({set("version-a","name",name), set("version-b","name",name),
                                    set("status-a","name","POWER"), set("version-a","description","Read enable\n"),
                                    set("status-a","description","Read enable")}, {"--defer-generation"});
        QVERIFY2(setup.code == 0, setup.bytes.constData());
        const auto listed = call({"list",f.path,"--parent","block-a","--kind","register"});
        const auto row = listed.root["result"].toArray().first().toObject();
        QCOMPARE(row["name"].toString(), name);
        const auto find = [&](const QString& term, const QStringList& scope) {
            return call(QStringList{"find",f.path,term,"--kind","register","--exact","--require-one",
                                    "--expect",listed.root["revision"].toString()} + scope);
        };
        const QStringList direct{"--parent","block-a"};
        const auto firstId = [](const Reply& reply) {
            return reply.root["result"].toArray().first().toObject()["id"].toString();
        };
        for (const auto& property : {"name","path","description","id"}) {
            const auto resolved = find(row[property].toString(), direct);
            QVERIFY2(resolved.code == 0, resolved.bytes.constData());
            QCOMPARE(firstId(resolved), QString("version-a"));
        }
        QCOMPARE(firstId(find("POWER", direct)), QString("status-a"));
        QCOMPARE(firstId(find(name.toLower(), {"--parent","page-b","--recursive"})), QString("version-b"));
        QCOMPARE(find(name, {}).root["error_code"].toString(), QString("RMC2002"));
        QCOMPARE(find(" version-a ", direct).root["error_code"].toString(), QString("RMC2001"));
        const auto ranked = call({"find",f.path,name,"--parent","block-a","--kind","register"});
        QCOMPARE(firstId(ranked), QString("status-a"));
    }
    for (const auto& blank : {QString{},QStringLiteral(" \t\n"),QStringLiteral("\u00a0\u3000")}) {
        QCOMPARE(call({"find",f.path,blank,"--exact"}).code, 2);
        QCOMPARE(call({"find",f.path,blank}).code, 2);
    }
}

void CliEnhancementsTests::diffsDerivedFieldResets()
{
    Fixture f;
    auto project = openProject(std::filesystem::path(f.path.toStdWString()));
    QVERIFY(project.workspace && project.manifest);
    auto& reg = project.workspace->addressSpaces[0].blocks[0].registers[0];
    auto& group = reg.fields[1];
    group.type = FieldType::structure;
    group.enumValues.clear();
    Field member;
    member.id = member.name = "nested";
    member.msb = 1;
    group.members = {member};
    QVERIFY(saveProjectFile(*project.manifest, *project.workspace).empty());
    const auto original = f.directory.filePath("original.regmap.yaml");
    QVERIFY(QFile::copy(f.path, original));
    reg.resetValue = UnsignedValue(5);
    QVERIFY(saveProjectFile(*project.manifest, *project.workspace).empty());
    const QStringList args{"diff",original,f.path,"--kind","field","--require-equal"};
    const auto strict = call(args);
    QVERIFY2(strict.code == 6, strict.bytes.constData());
    QCOMPARE(strict.result()["change_count"].toInt(), 3);
    QStringList ids;
    for (const auto& change : strict.result()["changes"].toArray()) {
        const auto item = change.toObject();
        ids << item["id"].toString();
        const auto delta = item["property_changes"].toArray();
        QCOMPARE(delta.size(), 1);
        QCOMPARE(delta.at(0).toObject()["property"].toString(), "reset");
        QCOMPARE(delta.at(0).toObject()["before"].toString(), "0x0");
        QCOMPARE(delta.at(0).toObject()["after"].toString(), "0x1");
    }
    QCOMPARE(ids, (QStringList{"field-a-0","field-a-1","nested"}));
    const auto paged = call(args + QStringList{"--offset","3","--limit","1"});
    QCOMPARE(paged.code, 6);
    QVERIFY(paged.result()["changes"].toArray().isEmpty());
    reg.resetValue = UnsignedValue(1u << 20);
    QVERIFY(saveProjectFile(*project.manifest, *project.workspace).empty());
    QCOMPARE(call(args).code, 0);
    QCOMPARE(call({"diff",original,f.path,"--require-equal"}).code, 6);
}

void CliEnhancementsTests::filtersTypeChangesByEitherKind()
{
    Fixture f;
    const auto original = f.directory.filePath("original.regmap.yaml");
    QVERIFY(QFile::copy(f.path, original));
    auto project = openProject(std::filesystem::path(f.path.toStdWString()));
    QVERIFY(project.workspace && project.manifest);
    auto& regs = project.workspace->addressSpaces[0].blocks[0].registers;
    Field field;
    field.id = regs.back().id;
    field.name = regs.back().name;
    field.lsb = field.msb = 14;
    regs.pop_back();
    regs[0].fields.push_back(field);
    QVERIFY(saveProjectFile(*project.manifest, *project.workspace).empty());
    for (bool reverse : {false,true}) {
        const QStringList args{"diff",reverse ? f.path : original,reverse ? original : f.path,"--require-equal"};
        for (const auto* kind : {"field","register","all"}) {
            const auto result = call(args + QStringList{"--kind",kind});
            QVERIFY2(result.code == 6,result.bytes.constData());
            QCOMPARE(result.result()["change_count"].toInt(), 1);
            const auto delta = result.result()["changes"].toArray().at(0).toObject();
            QCOMPARE(delta["id"].toString(), "status-a");
            QCOMPARE(delta["change"].toString(), "modified");
            QCOMPARE(delta["before"].toObject()["kind"].toString(), reverse ? "field" : "register");
            QCOMPARE(delta["after"].toObject()["kind"].toString(), reverse ? "register" : "field");
        }
        QCOMPARE(call(args + QStringList{"--kind","block"}).code, 0);
    }
}

void CliEnhancementsTests::autoPlacementKeepsDocumentOrder()
{
    Fixture f;
    const auto path = std::filesystem::path(f.path.toStdWString());
    auto project = openProject(path);
    QVERIFY(project.workspace && project.manifest);
    auto& block = project.workspace->addressSpaces[0].blocks[0];
    block.registers.clear();
    for (const auto id : std::string("ABC")) {
        Register reg;
        reg.name = reg.id = std::string(1, id);
        reg.offset = id == 'A' ? 4 : id == 'B' ? 0 : 8;
        block.registers.push_back(reg);
    }
    QVERIFY(saveProjectFile(*project.manifest, *project.workspace).empty());
    QCOMPARE(call({"generate", f.path}).code, 0);
    const auto yaml = read(f.path);
    const auto xlsx = read(f.xlsx);
    QVERIFY(!xlsx.isEmpty());
    const auto move = [](QString id, QString target) {
        return QJsonObject{{"op","move"},{"id",id},{"parent_id",target},{"placement","auto"}};
    };
    for (const auto& args : {QStringList{"--dry-run"}, QStringList{}}) {
        const auto reply = f.apply({move("C","block-a")}, args);
        QVERIFY2(reply.code == 0, reply.bytes.constData());
        const auto change = reply.result()["changes"].toArray().at(0).toObject();
        QVERIFY(!change["changed"].toBool(true));
        QVERIFY(!reply.result()["saved"].toBool());
        QCOMPARE(read(f.path), yaml);
        QCOMPARE(read(f.xlsx), xlsx);
    }
    const auto shift = f.apply({move("B","block-a")});
    QVERIFY2(shift.code == 0, shift.bytes.constData());
    const auto after = openProject(path);
    QVERIFY(after.workspace);
    const auto& rows = after.workspace->addressSpaces[0].blocks[0].registers;
    QCOMPARE(rows.size(), size_t(3));
    QCOMPARE(rows[0].id, std::string("A"));
    QCOMPARE(rows[1].id, std::string("B"));
    QCOMPARE(rows[1].offset, 12u);
    QCOMPARE(rows[2].id, std::string("C"));
    const auto transfer = f.apply({move("C","block-b")});
    QVERIFY2(transfer.code == 0, transfer.bytes.constData());
    QCOMPARE(f.get("C")["offset"].toString(), "0x8");
}

void CliEnhancementsTests::unchangedAutomaticBlockAndFieldKeepSiblingOrder()
{
    Fixture f;
    const auto path = std::filesystem::path(f.path.toStdWString());
    auto project = openProject(path);
    QVERIFY(project.workspace && project.manifest);
    auto& blocks = project.workspace->addressSpaces.front().blocks;
    blocks.clear();
    for (const char letter : std::string("CBA")) {
        RegisterBlock block;
        block.name = block.id = std::string(1, letter);
        block.size = 4;
        block.baseAddress = static_cast<std::uint64_t>(letter - 'A') * 4;
        blocks.push_back(block);
    }
    Register reg;
    reg.name = reg.id = "CTRL";
    reg.type = FieldType::structure;
    const auto bits = [](const std::string& prefix) {
        std::vector<Field> result;
        for (const char letter : std::string("BAC")) {
            Field field;
            field.name = std::string(1, letter);
            field.id = prefix + letter;
            field.lsb = field.msb = static_cast<std::uint32_t>(letter - 'A');
            result.push_back(field);
        }
        return result;
    };
    reg.fields = bits("bit");
    Field group;
    group.name = group.id = "GROUP";
    group.type = FieldType::structure;
    group.lsb = 8;
    group.msb = 15;
    group.members = bits("member");
    reg.fields.push_back(group);
    blocks.front().registers.push_back(reg);
    QVERIFY(saveProjectFile(*project.manifest, *project.workspace).empty());
    const auto generated = call({"generate", f.path});
    QVERIFY2(generated.code == 0, generated.bytes.constData());
    const auto yaml = read(f.path);
    const auto xlsx = read(f.xlsx);
    QVERIFY(!yaml.isEmpty() && !xlsx.isEmpty());
    const auto move = [](QString id, QString parent) {
        return QJsonObject{{"op","move"},{"id",id},{"parent_id",parent},{"placement","auto"}};
    };
    for (const auto& operation : {move("C","page-a"), move("bitC","CTRL"), move("memberC","GROUP")}) {
        for (const auto& args : {QStringList{"--dry-run"}, QStringList{}}) {
            const auto reply = f.apply({operation}, args);
            QVERIFY2(reply.code == 0, reply.bytes.constData());
            const auto change = reply.result()["changes"].toArray().at(0).toObject();
            QVERIFY(!change["changed"].toBool(true));
            QVERIFY(!reply.result()["saved"].toBool());
            QCOMPARE(read(f.path), yaml);
            QCOMPARE(read(f.xlsx), xlsx);
        }
    }
    auto reorder = move("C","page-a");
    reorder["before_id"] = "A";
    const auto reply = f.apply({reorder, move("GROUP","CTRL")});
    QVERIFY2(reply.code == 0, reply.bytes.constData());
    QVERIFY(reply.result()["saved"].toBool());
    const auto after = openProject(path);
    QVERIFY(after.workspace);
    const auto& rows = after.workspace->addressSpaces.front().blocks;
    QCOMPARE(rows[0].id, std::string("B"));
    QCOMPARE(rows[1].id, std::string("C"));
    QCOMPARE(rows[1].baseAddress, 8u);
    QCOMPARE(rows[2].id, std::string("A"));
    const auto* shifted = findField(*after.workspace, "GROUP");
    QVERIFY(shifted);
    QCOMPARE(shifted->lsb, 3u);
    QCOMPARE(shifted->msb, 10u);
}

void CliEnhancementsTests::movesOnlyAffectedPhysicalSlots()
{
    Fixture f;
    auto project = openProject(std::filesystem::path(f.path.toStdWString()));
    QVERIFY(project.workspace && project.manifest);
    auto& regs = project.workspace->addressSpaces[0].blocks[0].registers;
    regs.clear();
    for (const char id : std::string("BADCE")) {
        Register reg;
        reg.id = reg.name = std::string(1, id);
        reg.offset = static_cast<unsigned>(id - 'A') * 4U;
        reg.addressFixed = id == 'C';
        reg.displayOrder = static_cast<unsigned>('E' - id);
        regs.push_back(reg);
    }
    QVERIFY(saveProjectFile(*project.manifest, *project.workspace).empty());
    QCOMPARE(call({"generate", f.path}).code, 0);
    const auto yaml = read(f.path);
    const auto workbook = read(f.xlsx);
    QVERIFY(!workbook.isEmpty());
    const auto move = [](QString id, QJsonValue before) {
        return QJsonObject{{"op","move"},{"id",id},{"parent_id","block-a"},{"before_id",before}};
    };
    for (const auto& op : {move("E", QJsonValue::Null), move("A","B"), move("B","C")}) {
        for (const auto& args : {QStringList{"--dry-run"}, QStringList{}}) {
            const auto reply = f.apply({op}, args);
            QVERIFY2(reply.code == 0, reply.bytes.constData());
            const auto change = reply.result()["changes"].toArray().at(0).toObject();
            QCOMPARE(change["changed"].toBool(true), false);
            QVERIFY(change["offset_changes"].toArray().isEmpty());
            QCOMPARE(read(f.path), yaml);
            QCOMPARE(read(f.xlsx), workbook);
        }
    }
    for (const auto& op : {move("C","A"), move("B","status-b"), move("B","missing")}) {
        QVERIFY(f.apply({op}).code != 0);
        QCOMPARE(read(f.path), yaml);
        QCOMPARE(read(f.xlsx), workbook);
    }
    const auto action = move("D","B");
    const auto preview = f.apply({action}, {"--dry-run"});
    QCOMPARE(preview.code, 0);
    QCOMPARE(read(f.path), yaml);
    const auto done = f.apply({action});
    QVERIFY2(done.code == 0, done.bytes.constData());
    QCOMPARE(done.result()["changes"], preview.result()["changes"]);
    const auto offsets = done.result()["changes"].toArray().at(0).toObject()["offset_changes"].toArray();
    QCOMPARE(offsets.size(), 2);
    QCOMPARE(offsets.at(0).toObject(), (QJsonObject{{"id","D"},{"before","0xC"},{"after","0x4"}}));
    QCOMPARE(offsets.at(1).toObject(), (QJsonObject{{"id","B"},{"before","0x4"},{"after","0xC"}}));
    QCOMPARE(f.get("A")["offset"].toString(), "0x0");
    QCOMPARE(f.get("C")["offset"].toString(), "0x8");
    QCOMPARE(f.get("E")["offset"].toString(), "0x10");
    QCOMPARE(f.get("D")["offset"].toString(), "0x4");
    QCOMPARE(f.get("B")["offset"].toString(), "0xC");

    // Move E across two movable slots and one fixed slot. Count the operation once.
    for (const auto& args : {QStringList{"--dry-run"}, QStringList{}}) {
        const auto summary = f.apply({move("E","D")}, args + QStringList{"--changes","summary"});
        QVERIFY2(summary.code == 0, summary.bytes.constData());
        QCOMPARE(summary.result()["reported_change_count"].toInt(-1), 1);
        QCOMPARE(summary.result()["reported_object_ids"].toArray(), QJsonArray({"E","D","B"}));
    }
    const auto same = f.apply({move("E","D")}, {"--changes","summary"});
    QCOMPARE(same.code,0);
    QCOMPARE(same.result()["reported_change_count"].toInt(-1),0);
    QVERIFY(same.result()["reported_object_ids"].toArray().isEmpty());
    QVERIFY(!same.result()["saved"].toBool(true));
}

void CliEnhancementsTests::keepsFindQueryLiteralInDiagnostics()
{
    Fixture f;
    for (const auto& term : {QStringLiteral("PWM %1"), QStringLiteral("PWM %2"),
                             QStringLiteral("脉冲 50%1 %2"), QStringLiteral("PWM 50%")}) {
        QCOMPARE(f.apply({set("version-a", "name", term), set("status-a", "description", term)},
                         {"--defer-generation"}).code, 0);
        const QStringList args{"find", f.path, term, "--exact", "--require-one", "--kind", "register"};
        const auto expected = "find --require-one expected exactly one match for query '" +
                              term + "', but found 2.";
        const auto reply = call(args);
        QCOMPARE(reply.code, 1);
        QCOMPARE(reply.root["error_code"].toString(), QString("RMC2002"));
        QCOMPARE(reply.root["diagnostics"].toArray().first().toObject()["message"].toString(), expected);
        QCOMPARE(reply.root["result_metadata"].toObject()["total_count"].toInt(), 2);
        const auto rows = reply.root["result"].toArray();
        QCOMPARE(rows.size(), 2);
        QCOMPARE(rows[0].toObject()["id"].toString(), QString("version-a"));
        QCOMPARE(rows[1].toObject()["id"].toString(), QString("status-a"));
        QString input, out, err;
        QTextStream in(&input, QIODevice::ReadOnly), output(&out), error(&err);
        QCOMPARE(regmap::cli::run(args, in, output, error), 1);
        QCOMPARE(err.trimmed(), "ERROR RMC2002: " + expected);
    }
}

void CliEnhancementsTests::comparesSignedLimitsNumerically()
{
    Fixture f;
    auto project = openProject(std::filesystem::path(f.path.toStdWString()));
    QVERIFY(project.workspace && project.manifest);
    for (auto& page : project.workspace->addressSpaces) {
        auto& reg = page.blocks[0].registers[1];
        reg.type = FieldType::signedInteger;
        reg.minimumValue = page.id == "page-a" ? "-8" : "-0x8";
        reg.maximumValue = page.id == "page-a" ? "-2" : "-0x2";
        reg.resetValue = UnsignedValue(0xfffffffe);
        reg.description = "-0x8";
    }
    QVERIFY(saveProjectFile(*project.manifest, *project.workspace).empty());
    const auto path = f.directory.filePath("limits.json");
    const auto check = [&](QJsonObject properties) {
        const QJsonObject rule{{"id","signed-limits"},{"scope", QJsonObject{{"kind","block"}}},
            {"select",QJsonObject{{"kind","register"},{"names",QJsonArray{"STATUS"}}}},
            {"assert", QJsonObject{{"same",QJsonArray{"minimum","maximum"}},{"properties",properties}}}};
        if (!write(path,QJsonDocument(QJsonObject{{"version",1},{"rules",QJsonArray{rule}}}).toJson()))
            return Reply{-1,{},{},"write failed"};
        return call({"validate",f.path,"--rules",path});
    };
    const auto good = check({{"minimum",-8},{"maximum","-0b10"}});
    QVERIFY2(good.code == 0,good.bytes.constData());
    QCOMPARE(f.apply({set("block-a","description","updated")},{"--rules",path,"--defer-generation"}).code,0);
    const auto saved = read(f.path);
    const auto wrong = f.apply({set("status-b","minimum","-9")},{"--rules",path,"--defer-generation"});
    QVERIFY(wrong.code != 0 && wrong.bytes.contains("RMC2100"));
    QCOMPARE(read(f.path),saved);
    for (const auto& bad : {QJsonObject{{"minimum",8}}, QJsonObject{{"minimum","-9"}},
                            QJsonObject{{"description","-8"}}}) {
        const auto mismatch = check(bad);
        QVERIFY2(mismatch.code != 0 && mismatch.bytes.contains("RMC2100"), mismatch.bytes.constData());
    }
}

void CliEnhancementsTests::autoPlacementPreservesWorkbookTies()
{
    for (const auto& mode : {QString("mixed"), QString("tied"), QString("unique"), QString("none")}) {
        Fixture f;
        const auto path = std::filesystem::path(f.path.toStdWString());
        auto project = openProject(path);
        QVERIFY(project.workspace && project.manifest);
        auto& regs = project.workspace->addressSpaces[0].blocks[0].registers;
        if (mode != "none") {
            regs[0].displayOrder = 1;
            regs[1].displayOrder = 0;
        }
        for (const auto& name : {std::string("A"),std::string("B")}) {
            Register reg;
            reg.id = reg.name = name;
            reg.offset = name == "A" ? 8 : 12;
            reg.addressFixed = name == "B";
            if (mode == "tied") reg.displayOrder = std::numeric_limits<std::uint64_t>::max();
            if (mode == "unique") reg.displayOrder = name == "A" ? 25 : 42;
            regs.push_back(reg);
        }
        QVERIFY(saveProjectFile(*project.manifest,*project.workspace).empty());
        const auto names = [&] {
            QXlsx::Document book(f.xlsx);
            QStringList result;
            if (book.selectSheet("Page_a")) {
                for (int row=1; row<=book.dimension().lastRow(); ++row) {
                    const auto name = book.read(row,3).toString();
                    if (name == "A" || name == "B" || name == "STATUS" || name == "VERSION") result << name;
                }
            }
            return result;
        };
        QCOMPARE(call({"generate",f.path}).code,0);
        const auto original = names();
        QCOMPARE(original.size(),4);
        QCOMPARE(original.mid(2),QStringList({"A","B"}));
        const QJsonObject move{{"op","move"},{"id","A"},{"parent_id","block-a"},{"placement","auto"}};
        const bool persist = mode == "mixed" || mode == "tied";
        for (const auto& args : {QStringList{"--dry-run"}, QStringList{}}) {
            const auto reply = f.apply({move}, args);
            QVERIFY2(reply.code == 0,reply.bytes.constData());
            const auto change = reply.result()["changes"].toArray().at(0).toObject();
            QCOMPARE(change["affected_ids"].toArray(),persist ? QJsonArray({"A","B"}) : QJsonArray{});
            QCOMPARE(names(),original);
        }
        const auto saved = openProject(path);
        QVERIFY(saved.workspace);
        const auto& rows = saved.workspace->addressSpaces[0].blocks[0].registers;
        QCOMPARE(rows.size(),regs.size());
        for (std::size_t i=0; i<rows.size(); ++i) {
            QCOMPARE(rows[i].id,regs[i].id);
            QCOMPARE(rows[i].offset,i == 2 ? 16u : regs[i].offset);
            QCOMPARE(rows[i].addressFixed,regs[i].addressFixed);
            if (!persist || i<2) QCOMPARE(rows[i].displayOrder,regs[i].displayOrder);
            else QCOMPARE(rows[i].displayOrder,std::optional<std::uint64_t>(i));
        }
        const auto again = f.apply({move});
        QCOMPARE(again.code,0);
        QVERIFY(!again.result()["changed"].toBool(true));
        QVERIFY(!again.result()["saved"].toBool(true));
    }
}

void CliEnhancementsTests::reordersFromWorkbookOrder()
{
    for (const auto& mode : {QString("none"), QString("tie"), QString("maximum")}) {
        Fixture f;
        auto project = openProject(std::filesystem::path(f.path.toStdWString()));
        QVERIFY(project.workspace && project.manifest);
        auto& regs = project.workspace->addressSpaces[0].blocks[0].registers;
        std::reverse(regs.begin(),regs.end());
        auto tail = regs.front();
        tail.id = "tail"; tail.name = "TAIL"; tail.offset = 8;
        regs.insert(regs.begin()+1, tail);
        if (mode == "tie") {
            regs[0].displayOrder = 3;
            regs[2].displayOrder = 3;
        } else if (mode == "maximum") {
            regs[0].displayOrder = std::numeric_limits<std::uint64_t>::max();
        }
        QVERIFY(saveProjectFile(*project.manifest,*project.workspace).empty());
        const auto original = read(f.path);
        const auto names = [&] {
            QXlsx::Document book(f.xlsx);
            QStringList result;
            if (!book.selectSheet("Page_a")) return result;
            for (int row=1; row<=book.dimension().lastRow(); ++row) {
                const auto name = book.read(row,3).toString();
                if (name == "STATUS" || name == "VERSION" || name == "TAIL") result << name;
            }
            return result;
        };
        QCOMPARE(call({"generate",f.path}).code,0);
        const QStringList expected = mode == "none" ? QStringList{"STATUS","TAIL","VERSION"} :
            mode == "tie" ? QStringList{"VERSION","STATUS","TAIL"} : QStringList{"STATUS","VERSION","TAIL"};
        QCOMPARE(names(),expected);
        const auto change = mode == "tie" ? QJsonObject{{"op","reorder"},{"id","status-a"},{"before_id","version-a"}}
                                          : QJsonObject{{"op","reorder"},{"id","version-a"},{"before_id","status-a"}};
        const auto preview = f.apply({change},{"--dry-run"});
        QVERIFY2(preview.result().value("changed").toBool(),preview.bytes.constData());
        QCOMPARE(read(f.path), original);
        QCOMPARE(names(), expected);
        const auto result = f.apply({change});
        QVERIFY2(result.result().value("changed").toBool(),result.bytes.constData());
        const QStringList after = mode == "tie" ? QStringList{"STATUS","VERSION","TAIL"} :
                                                   QStringList{"VERSION","STATUS","TAIL"};
        QCOMPARE(names(), after);
        QCOMPARE(f.get("status-a").value("offset").toString(), "0x4");
        QCOMPARE(f.get("version-a").value("offset").toString(), "0x0");
        const auto repeated = f.apply({change});
        QCOMPARE(repeated.code, 0);
        QVERIFY(!repeated.result().value("changed").toBool());
    }
}

void CliEnhancementsTests::reordersDocumentsAndPreservesHistory()
{
    Fixture f;const auto base=openProject(std::filesystem::path(f.path.toStdWString()));QVERIFY(base.workspace);
    const QJsonObject reorder{{"op","reorder"},{"id","status-a"},{"before_id","version-a"}};
    QCOMPARE(f.apply({reorder},{"--target","xlsx"}).code,0);
    const auto after=openProject(std::filesystem::path(f.path.toStdWString()));QVERIFY(after.workspace);
    const auto* status=findRegister(*after.workspace,"status-a");QVERIFY(status);QCOMPARE(status->offset,std::uint64_t(4));QVERIFY(status->addressFixed);
    QCOMPARE(documentRegisters(after.workspace->addressSpaces[0].blocks[0])[0]->id,std::string("status-a"));
    QXlsx::Document book(f.xlsx);
    QVERIFY(book.selectSheet("Page_a"));
    QStringList names;
    for (int row=1; row<=book.dimension().lastRow(); ++row) names << book.read(row,3).toString();
    QVERIFY(names.contains("STATUS")); QVERIFY(names.indexOf("STATUS") < names.indexOf("VERSION"));
    const auto restored=parseWorkspaceState(serializeWorkspaceState(*after.workspace));QVERIFY(restored.workspace);
    QVERIFY(diffWorkspaces(*after.workspace,*restored.workspace).empty());
    WorkspaceStore store(*base.workspace);QVERIFY(store.transact("Reorder",[&](Workspace& workspace){workspace=*after.workspace;}));
    QVERIFY(store.undo());QVERIFY(!findRegister(*store.workspace(),"status-a")->displayOrder);
    QVERIFY(store.redo());QCOMPARE(findRegister(*store.workspace(),"status-a")->displayOrder,std::optional<std::uint64_t>(0));
    auto disk=*base.workspace;findRegister(disk,"version-a")->description="Disk description";
    const auto merged=mergeWorkspaces(*base.workspace,*after.workspace,disk);QVERIFY(merged.merged);
    QCOMPARE(findRegister(*merged.merged,"status-a")->displayOrder,std::optional<std::uint64_t>(0));
    const auto saved=read(f.path);QCOMPARE(f.apply({QJsonObject{{"op","reorder"},{"id","status-a"},{"before_id","version-b"}}},{"--defer-generation"}).code,2);QCOMPARE(read(f.path),saved);
}
void CliEnhancementsTests::referencesOnlyConsecutiveIdenticalEnums()
{
    Fixture f; QCOMPARE(call({"generate",f.path}).code,0); const auto full=read(f.xlsx);
    const auto compact=f.apply({}, {"--enum-tables","consecutive"});QCOMPARE(compact.code,0);QVERIFY(compact.result().value("saved").toBool());
    QVERIFY(read(f.xlsx)!=full);
    const auto project=openProject(std::filesystem::path(f.path.toStdWString()));QVERIFY(project.manifest);
    for(const auto& target:project.manifest->targets) QCOMPARE(target.options.at("enum_tables"),std::string("consecutive"));
    QXlsx::Document book(f.xlsx);bool checked=false;
    for(const auto& sheet:book.sheetNames()) { book.selectSheet(sheet);
        QMap<QString,int> rows;for(int row=1;row<=book.dimension().lastRow();++row) { const auto name=book.read(row,3).toString();if(name.startsWith('F')) rows.insert(name,row); }
        if(!rows.contains("F0")) continue;
        QVERIFY(book.read(rows["F0"],10).toString().contains("OFF=0x0"));
        QCOMPARE(book.read(rows["F1"],10).toString(), QStringLiteral("枚举定义同 F0"));
        QVERIFY(!book.read(rows["F3"],10).toString().startsWith(QStringLiteral("枚举定义同")));QVERIFY(!book.read(rows["F5"],10).toString().startsWith(QStringLiteral("枚举定义同")));checked=true;
    }
    QVERIFY(checked);QCOMPARE(call({"status",f.path,"--require-current"}).code,0);
    QCOMPARE(f.apply({}, {"--enum-tables","full"}).code,0);QCOMPARE(read(f.xlsx),full);
}
void CliEnhancementsTests::reportsStatsForSuccessFailureAndExecutable()
{
    Fixture f;const auto ordinary=call({"generate",f.path,"--dry-run","--target","xlsx"});
    const auto measured=call({"generate",f.path,"--dry-run","--target","xlsx","--stats"});
    QCOMPARE(measured.code,0);QCOMPARE(measured.result(),ordinary.result());
    QCOMPARE(measured.root.value("stats").toObject().value("response_bytes").toInteger(),measured.bytes.size());
    QVERIFY(measured.root.value("stats").toObject().value("generated_bytes").toInteger()>0);
    const auto failed=f.apply({set("missing","name","bad")},{"--stats","--dry-run"});QCOMPARE(failed.code,2);
    QCOMPARE(failed.root.value("stats").toObject().value("operation_count").toInt(),1);
    const QJsonObject request{{"api_version",1},{"operations",QJsonArray{
        set("status-a","description","Alpha"), set("status-b","description","Beta"),
        set("version-b","description","Gamma")}}};
    const auto before = read(f.path);
    const auto stale = QStringLiteral("sha256:") + QString(64, '0');
    for (const auto& options : {QStringList{}, QStringList{"--dry-run"}}) {
        const auto rejected = call(QStringList{"apply",f.path,"-","--stats","--expect",stale} + options, request);
        QCOMPARE(rejected.code, 3);
        QCOMPARE(rejected.root["stats"].toObject()["operation_count"].toInt(-1), 3);
        QVERIFY(!rejected.result()["saved"].toBool(true));
        QCOMPARE(read(f.path), before);
    }
    const auto current = call({"apply",f.path,"-","--stats","--expect",revision(f.path),"--dry-run"},request);
    QCOMPARE(current.code, 0);
    QCOMPARE(current.root["stats"].toObject()["operation_count"].toInt(-1), 3);
    QCOMPARE(read(f.path), before);
    const auto badRules=call({"validate",f.path,"--rules",f.directory.filePath("missing.json"),"--stats"});
    QCOMPARE(badRules.code,2);QVERIFY(badRules.root.contains("stats"));
    bool patch=false;for(const auto& stage:failed.root.value("stats").toObject().value("stages").toArray()) if(stage.toObject().value("name")=="patch") patch=true;QVERIFY(patch);
    QProcess process;process.start(QString::fromUtf8(REGMAP_CLI_EXECUTABLE),{"--json","list",f.path,"--properties","name","--stats"});
    QVERIFY(process.waitForFinished(30000));QCOMPARE(process.exitCode(),0);const auto bytes=process.readAllStandardOutput();
    const auto root=QJsonDocument::fromJson(bytes).object();QCOMPARE(root.value("stats").toObject().value("response_bytes").toInteger(),bytes.size());QVERIFY(process.readAllStandardError().isEmpty());
    process.start(QString::fromUtf8(REGMAP_CLI_EXECUTABLE),{"validate",f.path,"--rules",f.directory.filePath("missing.json"),"--stats"});
    QVERIFY(process.waitForFinished(30000));QCOMPARE(process.exitCode(),2);
    const auto errors=process.readAllStandardError();QVERIFY(errors.contains("Stats: {"));QVERIFY(errors.contains("rules_load_parse"));
}
void CliEnhancementsTests::exposesCapabilitiesInSchemaAndHelp()
{
    const auto schema=call({"schema"}).result();QVERIFY(schema.value("operation_schemas").toObject().contains("set-many"));
    QVERIFY(schema.contains("stats_contract"));QVERIFY(schema.contains("consistency_rules_contract"));
    const auto help=call({"help","apply"}).result();QVERIFY(help.value("operation_schemas").toObject().value("move").toObject().contains("register_before_id_restriction"));
    QVERIFY(help.value("usage").toString().contains("--enum-tables"));
    QVERIFY(help.value("usage").toString().contains("--session"));
    QVERIFY(call({"help","gui"}).result().value("usage").toString().contains("--discover"));
    const auto references = call({"help","references"});
    QCOMPARE(references.code,0);
    QVERIFY(!references.result().value("usage").toString().contains("--stats"));
    QCOMPARE(schema.value("reference_check_contract").toObject().value("automatic_edits").toBool(),false);
    QVERIFY(schema.value("collaborative_commit_contract").toObject().value("result_members").toArray().contains("saved_revision"));
}
void CliEnhancementsTests::preflightsStaticShapes()
{
    Fixture f;
    const auto original = read(f.path);
    const auto first = set("status-a","description","not executed");
    auto typo = first; typo.insert("typo",true);
    auto badType = first; badType.insert("property",false);
    auto badId = first; badId.insert("id",4);
    const QJsonObject batch{{"op","set-many"},{"select",QJsonObject{{"kind","register"}}},{"expect_count",4},{"values","x"}};
    for (const auto& invalid : {typo,badType,badId,batch,
        QJsonObject{{"op","reorder"},{"id","status-a"},{"before_id",false}},
        QJsonObject{{"op","add"},{"kind",42},{"id","bad"},{"parent_id","block-a"},{"value",QJsonObject{}}},
        QJsonObject{{"op","remove"},{"id","status-a"},{"cascade","true"}},
        QJsonObject{{"op","copy"},{"id","status-a"},{"new_id","copy"},{"parent_id","block-a"},{"unique_name",1}},
        QJsonObject{{"op","move"},{"id","status-a"},{"parent_id","block-a"},{"placement","wrong"}}}) {
        const auto reply = f.apply({first, invalid}, {"--preflight"});
        QCOMPARE(reply.code,2);
        const auto failure = reply.result().value("failure").toObject();
        QCOMPARE(failure.value("stage").toString(),"preflight");
        QCOMPARE(failure.value("completed_operation_count").toInt(-1),0);
        QCOMPARE(failure.value("operation_index").toInt(),1);
        QCOMPARE(read(f.path),original);
        QVERIFY(!QFileInfo::exists(f.xlsx));
    }
    for (const bool preflight : {false,true}) {
        const auto reply = f.apply({first,preflight ? set("unknown","description","state") : badType},
                                   preflight ? QStringList{"--preflight"} : QStringList{});
        const auto failure = reply.result().value("failure").toObject();
        QCOMPARE(failure.value("stage").toString(),"operation");
        QCOMPARE(failure.value("completed_operation_count").toInt(),1);
        QCOMPARE(read(f.path),original);
    }
}

void CliEnhancementsTests::evaluatesPublicFieldProperties()
{
    Fixture f;
    const auto file = f.directory.filePath("field-rules.json");
    const auto field = f.get("field-a-0");
    QJsonObject properties;
    QJsonArray same;
    for (const auto* key : {"width","reset","software_access","hardware_access","msb","lsb"}) {
        QVERIFY(field.contains(key));
        properties.insert(key,field.value(key));
        same.append(key);
    }
    const auto rules = [&](const QJsonObject& expected) {
        QJsonObject assertions{{"same",same}};
        if (!expected.isEmpty()) assertions.insert("properties",expected);
        QJsonObject rule{{"id","field-rule"},{"select",QJsonObject{{"kind","field"},
            {"ids",QJsonArray{"field-a-0","field-b-0"}}}},
            {"assert",assertions}};
        return write(file,QJsonDocument(QJsonObject{{"version",1},{"rules",QJsonArray{rule}}}).toJson());
    };
    QVERIFY(rules(properties));
    const auto validation = call({"validate",f.path,"--rules",file});
    QVERIFY2(validation.code == 0,validation.bytes.constData());
    QCOMPARE(f.apply({set("field-a-0","description","updated")},{"--rules",file,"--defer-generation"}).code,0);
    const auto saved = read(f.path);
    QVERIFY(rules({}));
    const auto unequal = f.apply({set("version-a","reset","0x1")},{"--rules",file});
    QVERIFY2(unequal.code != 0 && unequal.bytes.contains("RMC2100"),unequal.bytes.constData());
    QCOMPARE(read(f.path),saved);
    for (const auto* key : {"width","reset","software_access","hardware_access"}) {
        auto wrong = properties;
        wrong.insert(key,"9");
        QVERIFY(rules(wrong));
        const auto reply = call({"validate",f.path,"--rules",file});
        QVERIFY(reply.code != 0 && reply.bytes.contains("RMC2100"));
        QVERIFY(!reply.bytes.contains("<missing>"));
    }
}

void CliEnhancementsTests::comparesObjectOrderNumerically()
{
    Fixture f;
    const auto file = f.directory.filePath("order.json");
    const auto writeRules = [&](QJsonValue first, QJsonValue second) {
        const auto rule = [](const char* id, QJsonArray ids, QJsonValue order) {
            const QJsonObject assertion{{"properties", QJsonObject{{"order", order}}}};
            return QJsonObject{{"id", id}, {"select", QJsonObject{{"ids", ids}}}, {"assert", assertion}};
        };
        const QJsonArray rules{
            rule("first", {"page-a", "block-a", "version-a", "field-a-0", "field-a-0-e0"}, first),
            rule("second", {"page-b", "status-a", "field-a-1", "field-a-0-e1"}, second)};
        return write(file, QJsonDocument(QJsonObject{{"version", 1}, {"rules", rules}}).toJson());
    };
    const QStringList args{"--rules", file, "--defer-generation"};
    const auto edit = QJsonArray{set("version-a", "description", "Updated")};
    const auto original = read(f.path);
    for (const auto& first : QJsonArray{0, "0", "0x0", "0x0000"}) {
        QVERIFY(writeRules(first, "0x0001"));
        const auto validated = call({"validate", f.path, "--rules", file});
        QVERIFY2(validated.code == 0, validated.bytes.constData());
        QCOMPARE(f.apply(edit, args + QStringList{"--dry-run"}).code, 0);
        QCOMPARE(read(f.path), original);
    }
    QVERIFY(f.apply(edit, args).result()["saved"].toBool());
    const auto saved = read(f.path);
    for (const auto& second : QJsonArray{"0x2", "-1", "invalid"}) {
        QVERIFY(writeRules("0x0", second));
        const auto rejected = f.apply({set("version-a", "description", "Blocked")}, args);
        QCOMPARE(rejected.code, 1);
        QVERIFY(rejected.bytes.contains("RMC2100") && !rejected.result()["saved"].toBool());
        QCOMPARE(read(f.path), saved);
    }
}

void CliEnhancementsTests::preflightsWithoutRejectingEarlierStateChanges()
{
    Fixture f;const auto original=read(f.path);
    const QJsonObject move{{"op","move"},{"id","status-a"},{"parent_id","block-a"},{"before_id","version-a"}};
    const QJsonObject moveLast{{"op","move"},{"id","version-a"},{"parent_id","block-a"},{"before_id",QJsonValue::Null}};
    const QJsonObject reorder{{"op","reorder"},{"id","version-a"},{"before_id",QJsonValue::Null}};
    const auto batch = [](const char* id, const QJsonObject& values) {
        return QJsonObject{{"op","set-many"},{"select",QJsonObject{{"ids",QJsonArray{id}}}},
                           {"expect_count",1},{"values",values}};
    };
    auto named = set("version-a","description","Updated");
    named.insert("ref","edited");
    auto byName = moveLast, byIndex = moveLast;
    byName.insert("id",QJsonObject{{"ref","edited"}});
    byIndex.insert("id",QJsonObject{{"operation",0}});
    for (const auto& operations : {
             QJsonArray{batch("version-a",{{"description","Updated"}}),moveLast},
             QJsonArray{reorder,moveLast},
             QJsonArray{named,byName},
             QJsonArray{named,byIndex},
             QJsonArray{set("status-a","fixed",false),moveLast},
             QJsonArray{batch("status-a",{{"fixed",false}}),moveLast}}) {
        const auto failure = f.apply(operations,{"--preflight"}).result()["failure"].toObject();
        QCOMPARE(failure["stage"].toString(),QString("preflight"));
        QCOMPARE(failure["completed_operation_count"].toInt(-1),0);
        QCOMPARE(failure["operation_index"].toInt(-1),1);
        QCOMPARE(read(f.path),original);
    }
    const auto unlocked = f.apply({batch("version-a",{{"fixed",false}}),moveLast},
                                   {"--preflight","--dry-run","--defer-generation"});
    QVERIFY2(unlocked.code == 0,unlocked.bytes.constData());
    QCOMPARE(read(f.path),original);
    const auto failed=f.apply({set("version-a","description","not executed"),move},{"--preflight","--defer-generation"});
    QCOMPARE(failed.code,2);QCOMPARE(read(f.path),original);const auto failure=failed.result().value("failure").toObject();
    QCOMPARE(failure.value("stage").toString(),"preflight");QCOMPARE(failure.value("completed_operation_count").toInt(),0);
    QCOMPARE(failure.value("operation_index").toInt(),1);
    const auto allowed=f.apply({set("status-a","fixed",false),set("version-a","fixed",false),move},{"--preflight","--defer-generation"});
    QCOMPARE(allowed.code,0);
}
void CliEnhancementsTests::preservesWorkbookOrderAndRejectsInvalidOutputOptions()
{
    Fixture f;
    auto project=openProject(std::filesystem::path(f.path.toStdWString()));QVERIFY(project.workspace);QVERIFY(project.manifest);
    auto& fields=project.workspace->addressSpaces[0].blocks[0].registers[0].fields;
    std::reverse(fields.begin(),fields.end());
    auto& registers=project.workspace->addressSpaces[0].blocks[0].registers;
    std::reverse(registers.begin(),registers.end());
    QVERIFY(saveProjectFile(*project.manifest,*project.workspace).empty());
    QCOMPARE(call({"generate",f.path,"--target","xlsx"}).code,0);
    QXlsx::Document full(f.xlsx);QString page;
    for(const auto& sheet:full.sheetNames()) if(sheet.contains("Page_a")) page=sheet;
    QVERIFY(!page.isEmpty());QVERIFY(full.selectSheet(page));
    int statusRow=0,versionRow=0,firstField=0;
    for(int row=1;row<=full.dimension().lastRow();++row) {
        const auto name=full.read(row,3).toString();
        if(name=="STATUS") statusRow=row;
        if(name=="VERSION") versionRow=row;
        if(name.startsWith('F') && firstField==0) firstField=row;
    }
    QVERIFY(statusRow<versionRow);QCOMPARE(full.read(firstField,3).toString(),"F5");
    QCOMPARE(f.apply({}, {"--enum-tables","consecutive","--target","xlsx"}).code,0);
    QXlsx::Document compact(f.xlsx);QVERIFY(compact.selectSheet(page));QCOMPARE(compact.read(firstField,3).toString(),"F5");
    QMap<QString,int> rows;for(int row=1;row<=compact.dimension().lastRow();++row) rows.insert(compact.read(row,3).toString(),row);
    QCOMPARE(compact.read(rows["F1"],10).toString(), QStringLiteral("枚举定义同 F2"));
    project=openProject(std::filesystem::path(f.path.toStdWString()));project.manifest->targets[0].options["enum_tables"]="unknown";
    QVERIFY(saveProjectFile(*project.manifest,*project.workspace).empty());const auto before=read(f.xlsx);
    const auto failed=call({"generate",f.path,"--target","xlsx","--stats"});QCOMPARE(failed.code,1);QCOMPARE(read(f.xlsx),before);
    QVERIFY(failed.root.value("stats").toObject().value("stages").toArray().size()>0);
}
QTEST_MAIN(CliEnhancementsTests)
#include "cli_enhancements_tests.moc"
