#include "phase_timer.hpp"
#include "main_window.hpp"

#include "bitfield_view.hpp"
#include "source_navigation.hpp"
#include "table_selection_utils.hpp"
#include "workbench_theme.hpp"
#include "workbench_controls.hpp"
#include "workspace_header.hpp"

#include "regmap/core/model_tokens.hpp"
#include "regmap/core/serialization.hpp"
#include "regmap/core/sync_diff.hpp"
#include "regmap/core/unsigned_value.hpp"
#include "regmap/core/validation.hpp"
#include "regmap/core/workspace_store.hpp"

#include <QAbstractItemView>
#include <QAction>
#include <QApplication>
#include <QBrush>
#include <QClipboard>
#include <QCheckBox>
#include <QCloseEvent>
#include <QColor>
#include <QComboBox>
#include <QCompleter>
#include <QCryptographicHash>
#include <QDrag>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QFontDatabase>
#include <QFrame>
#include <QHBoxLayout>
#include <QFormLayout>
#include <QHeaderView>
#include <QHash>
#include <QIcon>
#include <QInputDialog>
#include <QItemSelection>
#include <QItemSelectionModel>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QModelIndex>
#include <QMouseEvent>
#include <QMimeData>
#include <QPaintEvent>
#include <QPersistentModelIndex>
#include <QPainter>
#include <QPointer>
#include <QPixmap>
#include <QPushButton>
#include <QRegularExpression>
#include <QResizeEvent>
#include <QScopedValueRollback>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QShortcut>
#include <QSettings>
#include <QSizePolicy>
#include <QStyle>
#include <QSplitter>
#include <QSplitterHandle>
#include <QStyledItemDelegate>
#include <QStyleOptionButton>
#include <QStyleOptionViewItem>
#include <QStandardItem>
#include <QStandardPaths>
#include <QStandardItemModel>
#include <QStatusBar>
#include <QDropEvent>
#include <QEvent>
#include <QStringList>
#include <QTabWidget>
#include <QTableView>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QTreeView>
#include <QUrl>
#include <QVBoxLayout>
#include <QWidget>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <numeric>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace {

constexpr std::uint32_t maximumRegisterWidth = 32;
constexpr std::uint32_t maximumFieldWidth = 65536;
constexpr std::string_view addressWidthDiagnosticCode = "RM3010";
constexpr std::string_view addressRangeDiagnosticCode = "RM3011";
constexpr std::string_view registerRangeDiagnosticCode = "RM3023";
constexpr std::string_view addressOverlapDiagnosticCode = "RM3024";
constexpr std::string_view blockOverlapDiagnosticCode = "RM3025";
constexpr std::string_view fieldRangeDiagnosticCode = "RM3030";
constexpr std::string_view fieldOverlapDiagnosticCode = "RM3031";
constexpr std::string_view fieldTypeDiagnosticCode = "RM3036";
constexpr std::string_view numericRangeDiagnosticCode = "RM3052";
constexpr auto tableClipboardMimeType =
    "application/x-regmap-workbench-table-cells";
constexpr auto hierarchyClipboardMimeType =
    "application/x-regmap-workbench-hierarchy-object";
constexpr auto hierarchyClipboardPayloadMimeType =
    "application/x-regmap-workbench-hierarchy-object-yaml-v1";
constexpr auto registerRangeClipboardMimeType =
    "application/x-regmap-workbench-register-range-yaml-v1";
constexpr auto registerRangeClipboardCountMimeType =
    "application/x-regmap-workbench-register-range-count-v1";
constexpr auto fieldRangeClipboardMimeType =
    "application/x-regmap-workbench-field-range-yaml-v1";
constexpr auto fieldRangeClipboardCountMimeType =
    "application/x-regmap-workbench-field-range-count-v1";
constexpr auto hierarchyDragMimeType =
    "application/x-regmap-workbench-hierarchy-drag";
constexpr auto registerDragMimeType =
    "application/x-regmap-workbench-register-drag";
constexpr auto registerDragOmittedFixedMimeType =
    "application/x-regmap-workbench-register-drag-omitted-fixed";
constexpr auto recentProjectsSettingsKey = "projects/recent";
constexpr auto navigationSettingsPrefix = "navigation/v2";
constexpr auto choiceEditorPopupProperty =
    "regmapWorkbenchChoiceEditorPopup";
constexpr auto mainWindowGeometrySettingsKey =
    "ui/v1/mainWindowGeometry";
constexpr auto workspaceSplitterSettingsKey =
    "ui/v1/workspaceSplitter";
constexpr auto editorSplitterSettingsKey =
    "ui/v1/editorSplitter";
constexpr auto editorSplitterFractionSettingsKey =
    "ui/v1/editorSplitterLowerFraction";
constexpr auto resultsSplitterSettingsKey =
    "ui/v1/resultsSplitter";
constexpr auto advancedFieldsSettingsKey =
    "ui/v1/showAdvancedFieldColumns";
constexpr auto detailedRegistersSettingsKey =
    "ui/v1/showDetailedRegisterColumns";
constexpr auto registerHeaderSettingsKey =
    "ui/v1/registerHeader";
constexpr auto fieldHeaderSettingsKey =
    "ui/v1/fieldHeader";
constexpr qsizetype maximumRecentProjectCount = 8;
constexpr std::size_t maximumRecentObjectCount = 12;
constexpr int maximumVisibleSearchResults = 40;
constexpr int compactLayoutThreshold = 1180;

enum class HierarchyDropPlacement {
    onItem,
    aboveItem,
    belowItem,
    viewport,
};

[[nodiscard]] QIcon fixedAddressIcon()
{
    QPixmap pixmap(14, 14);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing, true);
    const auto& token =
        WorkbenchTheme::currentTokens();
    const QColor ink = token.reset;
    painter.setPen(QPen(ink, 1.5));
    painter.setBrush(token.selection);
    painter.drawRoundedRect(QRectF(2.5, 6.0, 9.0, 6.5), 1.2, 1.2);
    painter.setBrush(Qt::NoBrush);
    painter.drawArc(QRectF(4.0, 1.5, 6.0, 8.0), 0, 180 * 16);
    return QIcon(pixmap);
}

[[nodiscard]] bool isNumericValueType(
    regmap::FieldType type) noexcept
{
    return type == regmap::FieldType::signedInteger ||
        type == regmap::FieldType::unsignedInteger;
}

[[nodiscard]] const QStringList& valueTypeChoices()
{
    static const QStringList choices{
        QStringLiteral("bits"),   QStringLiteral("bool"),
        QStringLiteral("enum"),   QStringLiteral("uint8"),
        QStringLiteral("uint16"), QStringLiteral("uint32"),
        QStringLiteral("uint64"), QStringLiteral("int8"),
        QStringLiteral("int16"),  QStringLiteral("int32"),
        QStringLiteral("int64"),   QStringLiteral("field"),
        QStringLiteral("reserved")};
    return choices;
}

[[nodiscard]] const QStringList& registerValueTypeChoices()
{
    static const QStringList choices{
        QStringLiteral("bits"),   QStringLiteral("bool"),
        QStringLiteral("enum"),   QStringLiteral("uint8"),
        QStringLiteral("uint16"), QStringLiteral("uint32"),
        QStringLiteral("int8"),   QStringLiteral("int16"),
        QStringLiteral("int32"),  QStringLiteral("field"),
        QStringLiteral("reserved")};
    return choices;
}

enum RegisterColumn {
    registerNameColumn = 0,
    registerOffsetColumn,
    registerAddressColumn,
    registerWidthColumn,
    registerTypeColumn,
    registerFieldsColumn,
    registerRangeColumn,
    registerInitialColumn,
    registerResetColumn,
    registerAccessColumn,
    registerTagsColumn,
    registerDescriptionColumn,
    registerLocationColumn,
};

enum FieldColumn {
    fieldNameColumn = 0,
    fieldParentColumn,
    fieldMsbColumn,
    fieldLsbColumn,
    fieldWidthColumn,
    fieldTypeColumn,
    fieldMinimumColumn,
    fieldMaximumColumn,
    fieldSoftwareAccessColumn,
    fieldHardwareAccessColumn,
    fieldResetColumn,
    fieldReadEffectColumn,
    fieldWriteEffectColumn,
    fieldDescriptionColumn,
};

enum EnumColumn {
    enumNameColumn = 0,
    enumValueColumn,
    enumDescriptionColumn,
};

template <typename Integer>
[[nodiscard]] QString quantityLabel(
    Integer count,
    const QString& singular,
    const QString& plural)
{
    return QStringLiteral("%1 %2")
        .arg(QString::number(count))
        .arg(count == 1 ? singular : plural);
}

struct TabularTextParseResult {
    QList<QStringList> rows;
    QString error;
};

[[nodiscard]] TabularTextParseResult
parseTabularText(
    const QString& text)
{
    TabularTextParseResult result;
    QStringList row;
    QString cell;
    bool fieldStarted = false;
    bool inQuotes = false;
    bool quoteClosed = false;
    const auto finishCell =
        [&] {
        row.push_back(cell);
        cell.clear();
        fieldStarted = false;
        quoteClosed = false;
    };
    const auto finishRow =
        [&] {
        finishCell();
        result.rows.push_back(row);
        row.clear();
    };

    for (qsizetype index = 0;
         index < text.size();
         ++index) {
        const QChar character =
            text.at(index);
        if (inQuotes) {
            if (character ==
                QLatin1Char('"')) {
                if (index + 1 <
                        text.size() &&
                    text.at(index + 1) ==
                        QLatin1Char('"')) {
                    cell +=
                        QLatin1Char('"');
                    ++index;
                } else {
                    inQuotes = false;
                    quoteClosed = true;
                }
            } else {
                cell += character;
            }
            continue;
        }
        if (quoteClosed) {
            if (character ==
                QLatin1Char('\t')) {
                finishCell();
                continue;
            }
            if (character ==
                QLatin1Char('\n')) {
                finishRow();
                continue;
            }
            result.error =
                QStringLiteral(
                    "unexpected text after a closing quote");
            result.rows.clear();
            return result;
        }
        if (!fieldStarted &&
            character ==
                QLatin1Char('"')) {
            fieldStarted = true;
            inQuotes = true;
            continue;
        }
        if (character ==
            QLatin1Char('\t')) {
            finishCell();
            continue;
        }
        if (character ==
            QLatin1Char('\n')) {
            finishRow();
            continue;
        }
        fieldStarted = true;
        cell += character;
    }
    if (inQuotes) {
        result.error =
            QStringLiteral(
                "unterminated quoted cell");
        result.rows.clear();
        return result;
    }
    finishRow();
    return result;
}

[[nodiscard]] QString tabularCellText(
    QString value)
{
    if (!value.contains(
            QLatin1Char('\t')) &&
        !value.contains(
            QLatin1Char('\n')) &&
        !value.contains(
            QLatin1Char('\r')) &&
        !value.contains(
            QLatin1Char('"'))) {
        return value;
    }
    value.replace(
        QLatin1Char('"'),
        QStringLiteral("\"\""));
    return QStringLiteral("\"%1\"")
        .arg(value);
}

[[nodiscard]] QString unsavedChangeSummary(std::size_t count)
{
    return quantityLabel(
        count,
        QStringLiteral("unsaved Workbench change"),
        QStringLiteral("unsaved Workbench changes"));
}

[[nodiscard]] QString fromUtf8(std::string_view value)
{
    return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
}

[[nodiscard]] QString propertyDisplayName(
    std::string_view property)
{
    if (property == "address_width") {
        return QStringLiteral(
            "Address Width");
    }
    if (property == "field_width") {
        return QStringLiteral(
            "Field Width");
    }
    if (property == "sw_access") {
        return QStringLiteral(
            "Access");
    }
    if (property == "hw_access") {
        return QStringLiteral(
            "HW Access");
    }
    if (property == "read_side_effect") {
        return QStringLiteral(
            "Read Effect");
    }
    if (property == "write_side_effect") {
        return QStringLiteral(
            "Write Effect");
    }
    if (property == "minimum") {
        return QStringLiteral(
            "Range Minimum");
    }
    if (property == "maximum") {
        return QStringLiteral(
            "Range Maximum");
    }
    if (property == "initial") {
        return QStringLiteral(
            "Initial Value");
    }
    if (property == "reset") {
        return QStringLiteral(
            "Reset Value");
    }
    if (property == "base") {
        return QStringLiteral(
            "Base Address");
    }
    if (property == "size") {
        return QStringLiteral(
            "Block Size");
    }
    if (property == "name") {
        return QStringLiteral(
            "Name");
    }
    if (property == "description") {
        return QStringLiteral(
            "Description");
    }
    if (property == "offset") {
        return QStringLiteral(
            "Offset");
    }
    if (property == "width") {
        return QStringLiteral(
            "Width");
    }
    if (property == "type") {
        return QStringLiteral(
            "Type");
    }
    if (property == "value") {
        return QStringLiteral(
            "Enum Value");
    }
    if (property == "range") {
        return QStringLiteral(
            "Range");
    }
    if (property == "access") {
        return QStringLiteral(
            "Access");
    }
    if (property == "tags") {
        return QStringLiteral(
            "Tags");
    }
    if (property == "msb") {
        return QStringLiteral(
            "MSB");
    }
    return fromUtf8(property);
}

[[nodiscard]] QString fromPath(const std::filesystem::path& path)
{
    return QString::fromStdWString(path.wstring());
}

[[nodiscard]] QString projectChooserDirectory(
    const std::filesystem::path& manifestPath, const QString& untitledDirectory)
{
    if (!manifestPath.empty() && !manifestPath.parent_path().empty()) {
        return fromPath(manifestPath.parent_path());
    }
    if (!untitledDirectory.isEmpty()) return untitledDirectory;
    return QStandardPaths::writableLocation(
        QStandardPaths::DocumentsLocation);
}

[[nodiscard]] QString compactProjectIdentity(
    const std::filesystem::path& manifestPath)
{
    const QFileInfo information(fromPath(manifestPath));
    const QString directoryName = information.dir().dirName();
    if (directoryName.isEmpty()) {
        return information.fileName();
    }
    return QDir::toNativeSeparators(
        directoryName + QLatin1Char('/') +
        information.fileName());
}

[[nodiscard]] QString normalizedProjectPath(const QString& path)
{
    return QDir::cleanPath(QFileInfo(path).absoluteFilePath());
}

[[nodiscard]] std::optional<QString>
droppedProjectPath(
    const QMimeData* mimeData)
{
    if (mimeData == nullptr ||
        !mimeData->hasUrls()) {
        return std::nullopt;
    }
    const QList<QUrl> urls =
        mimeData->urls();
    if (urls.size() != 1 ||
        !urls.front().isLocalFile()) {
        return std::nullopt;
    }
    const QString path =
        normalizedProjectPath(
            urls.front().toLocalFile());
    const QFileInfo information(path);
    if (!information.exists() ||
        !information.isFile() ||
        (!path.endsWith(
             QStringLiteral(".yaml"),
             Qt::CaseInsensitive) &&
         !path.endsWith(
             QStringLiteral(".yml"),
             Qt::CaseInsensitive))) {
        return std::nullopt;
    }
    return path;
}

[[nodiscard]] QString navigationSettingsBase(
    const std::filesystem::path& manifestPath,
    std::string_view workspaceId)
{
    QString projectPath =
        normalizedProjectPath(
            fromPath(manifestPath));
#ifdef Q_OS_WIN
    projectPath =
        projectPath.toCaseFolded();
#endif
    const QByteArray projectKey =
        QCryptographicHash::hash(
            projectPath.toUtf8(),
            QCryptographicHash::Sha256)
            .toHex()
            .left(16);
    return QStringLiteral("%1/%2/%3")
        .arg(
            QString::fromLatin1(
                navigationSettingsPrefix),
            QString::fromLatin1(
                projectKey),
            fromUtf8(workspaceId));
}

[[nodiscard]] bool sameProjectPath(const QString& left,
                                   const QString& right)
{
#ifdef Q_OS_WIN
    return left.compare(right, Qt::CaseInsensitive) == 0;
#else
    return left == right;
#endif
}

[[nodiscard]] QString hex(std::uint64_t value)
{
    return fromUtf8(regmap::UnsignedValue(value).toHexString());
}

[[nodiscard]] QString valueText(const std::optional<regmap::UnsignedValue>& value)
{
    return value ? fromUtf8(value->toHexString()) : QString{};
}

[[nodiscard]] QString sourceText(const regmap::SourceLocation& source)
{
    if (source.empty()) {
        return {};
    }
    QString result = fromPath(source.workbook);
    if (!source.sheet.empty()) {
        result += QStringLiteral(" / ") + fromUtf8(source.sheet);
    }
    if (!source.cell.empty()) {
        result += QStringLiteral("!") + fromUtf8(source.cell);
    } else if (source.row.has_value()) {
        result += QStringLiteral(":%1").arg(*source.row);
    }
    return result;
}

[[nodiscard]] QString accessText(regmap::AccessMode access)
{
    switch (access) {
    case regmap::AccessMode::none:
        return QStringLiteral("NONE");
    case regmap::AccessMode::readOnly:
        return QStringLiteral("RO");
    case regmap::AccessMode::writeOnly:
        return QStringLiteral("WO");
    case regmap::AccessMode::readWrite:
        return QStringLiteral("RW");
    }
    return QStringLiteral("UNKNOWN");
}

[[nodiscard]] bool accessCanRead(regmap::AccessMode access) noexcept
{
    return access == regmap::AccessMode::readOnly ||
           access == regmap::AccessMode::readWrite;
}

[[nodiscard]] bool accessCanWrite(regmap::AccessMode access) noexcept
{
    return access == regmap::AccessMode::writeOnly ||
           access == regmap::AccessMode::readWrite;
}

[[nodiscard]] bool accessFitsWithin(regmap::AccessMode access,
                                    regmap::AccessMode containingAccess) noexcept
{
    return (!accessCanRead(access) || accessCanRead(containingAccess)) &&
           (!accessCanWrite(access) || accessCanWrite(containingAccess));
}

[[nodiscard]] bool
fieldAccessFitsRegister(const std::vector<regmap::Field>& fields,
                        regmap::AccessMode registerAccess)
{
    return std::ranges::all_of(fields, [registerAccess](const regmap::Field& field) {
        return accessFitsWithin(field.softwareAccess, registerAccess) &&
               fieldAccessFitsRegister(field.members, registerAccess);
    });
}

[[nodiscard]] QString valueTypeText(regmap::FieldType type, std::uint64_t width)
{
    switch (type) {
    case regmap::FieldType::bits:
        return QStringLiteral("bits");
    case regmap::FieldType::boolean:
        return QStringLiteral("bool");
    case regmap::FieldType::unsignedInteger:
        return QStringLiteral("uint%1").arg(width);
    case regmap::FieldType::signedInteger:
        return QStringLiteral("int%1").arg(width);
    case regmap::FieldType::enumeration:
        return QStringLiteral("enum");
    case regmap::FieldType::structure:
        return QStringLiteral("field");
    case regmap::FieldType::reserved:
        return QStringLiteral("reserved");
    }
    return QStringLiteral("unknown");
}

[[nodiscard]] QString fieldTypeText(const regmap::Field& field)
{
    return valueTypeText(field.type, field.width());
}

[[nodiscard]] QString registerTypeText(const regmap::Register& reg)
{
    return valueTypeText(reg.type, reg.width);
}

[[nodiscard]] QString rangeText(const std::optional<std::string>& minimum,
                                const std::optional<std::string>& maximum)
{
    if (!minimum && !maximum) {
        return {};
    }
    return QStringLiteral("%1 .. %2")
        .arg(minimum ? fromUtf8(*minimum) : QString{}, maximum ? fromUtf8(*maximum) : QString{});
}

struct NumericRangeText {
    std::optional<std::string> minimum;
    std::optional<std::string> maximum;
};

[[nodiscard]] std::optional<NumericRangeText>
parseNumericRangeText(const QString& value)
{
    const QString normalized = value.trimmed();
    if (normalized.isEmpty()) {
        return NumericRangeText{};
    }
    const QRegularExpression rangePattern(
        QStringLiteral(R"(^\s*(.*?)\s*\.\.\s*(.*?)\s*$)"));
    const QRegularExpressionMatch match =
        rangePattern.match(normalized);
    if (!match.hasMatch()) {
        return std::nullopt;
    }
    const QString minimumText =
        match.captured(1).trimmed();
    const QString maximumText =
        match.captured(2).trimmed();
    if (minimumText.isEmpty() &&
        maximumText.isEmpty()) {
        return std::nullopt;
    }
    NumericRangeText result;
    if (!minimumText.isEmpty()) {
        result.minimum =
            minimumText.toUtf8().toStdString();
    }
    if (!maximumText.isEmpty()) {
        result.maximum =
            maximumText.toUtf8().toStdString();
    }
    return result;
}

[[nodiscard]] QString readSideEffectText(regmap::ReadSideEffect effect)
{
    switch (effect) {
    case regmap::ReadSideEffect::none:
        return QStringLiteral("none");
    case regmap::ReadSideEffect::clear:
        return QStringLiteral("clear");
    case regmap::ReadSideEffect::set:
        return QStringLiteral("set");
    }
    return QStringLiteral("unknown");
}

[[nodiscard]] QString writeSideEffectText(regmap::WriteSideEffect effect)
{
    switch (effect) {
    case regmap::WriteSideEffect::none:
        return QStringLiteral("none");
    case regmap::WriteSideEffect::write:
        return QStringLiteral("write");
    case regmap::WriteSideEffect::oneToClear:
        return QStringLiteral("w1c");
    case regmap::WriteSideEffect::oneToSet:
        return QStringLiteral("w1s");
    case regmap::WriteSideEffect::zeroToClear:
        return QStringLiteral("w0c");
    case regmap::WriteSideEffect::zeroToSet:
        return QStringLiteral("w0s");
    case regmap::WriteSideEffect::toggle:
        return QStringLiteral("toggle");
    }
    return QStringLiteral("unknown");
}

[[nodiscard]] QString severityText(regmap::DiagnosticSeverity severity)
{
    switch (severity) {
    case regmap::DiagnosticSeverity::information:
        return QStringLiteral("Info");
    case regmap::DiagnosticSeverity::warning:
        return QStringLiteral("Warning");
    case regmap::DiagnosticSeverity::error:
        return QStringLiteral("Error");
    }
    return QStringLiteral("Unknown");
}

[[nodiscard]] QStandardItem* item(const QString& text)
{
    auto* result = new QStandardItem(text);
    result->setEditable(false);
    result->setTextAlignment(Qt::AlignCenter);
    return result;
}

[[nodiscard]] QStandardItem* leftItem(
    const QString& text)
{
    auto* result = item(text);
    result->setTextAlignment(
        Qt::AlignLeft |
        Qt::AlignVCenter);
    if (!text.isEmpty()) {
        result->setToolTip(text);
    }
    return result;
}

[[nodiscard]] QStandardItem* editableItem(const QString& text, const regmap::ObjectId& objectId,
                                          std::string_view property, int objectRole,
                                          int propertyRole)
{
    auto* result = new QStandardItem(text);
    result->setEditable(true);
    result->setTextAlignment(property == "description" ? Qt::AlignLeft | Qt::AlignVCenter
                                                        : Qt::AlignCenter);
    result->setData(fromUtf8(objectId), objectRole);
    result->setData(fromUtf8(property), propertyRole);
    return result;
}

[[nodiscard]] QFont fontWithWeight(QFont::Weight weight)
{
    QFont font = QApplication::font();
    font.setWeight(weight);
    return font;
}

[[nodiscard]] QFont monospaceFont()
{
    return WorkbenchTheme::monospaceFont();
}

class PanelScrollArea final : public QScrollArea {
public:
    using QScrollArea::QScrollArea;
    QSize sizeHint() const override
    {
        // QScrollArea caches the initial hint, before project-dependent sections
        // appear. Recompute it so an unconstrained pane does not hide its map.
        if (!widget()) return QScrollArea::sizeHint();
        QSize hint = widget()->sizeHint();
        hint.rwidth() += 2 * frameWidth();
        hint.rheight() += 2 * frameWidth();
        if (widget()->minimumSizeHint().width() > viewport()->width())
            hint.rheight() += horizontalScrollBar()->sizeHint().height();
        return hint;
    }
protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        const bool result = QScrollArea::eventFilter(watched, event);
        if (watched == widget() && (event->type() == QEvent::LayoutRequest ||
                                   event->type() == QEvent::Resize))
            updateGeometry();
        return result;
    }
};

void makePanelScrollable(QWidget* panel, const QString& name, QWidget* pinnedTable = nullptr)
{
    if (pinnedTable) panel->layout()->removeWidget(pinnedTable);
    auto* content = new QWidget;
    content->setObjectName(name + QStringLiteral("Content"));
    content->setLayout(panel->layout());
    content->layout()->setSizeConstraint(QLayout::SetMinimumSize);
    auto* scroll = new PanelScrollArea(panel);
    scroll->setObjectName(name);
    scroll->setFrameShape(QFrame::NoFrame);
    // Tab navigation remains available, but clicks on TabFocus commands must
    // reach their validation guard before an ancestor steals the cell focus.
    scroll->setFocusPolicy(Qt::TabFocus);
    scroll->setWidgetResizable(true);
    scroll->setWidget(content);
    WorkbenchControls::styleScrollArea(scroll);
    QObject::connect(qApp, &QApplication::focusChanged, scroll,
        [scroll](QWidget*, QWidget* focused) {
            if (focused && scroll->widget() && scroll->widget()->isAncestorOf(focused))
                scroll->ensureWidgetVisible(focused, 8, 8);
        });
    scroll->setAccessibleName(name == QStringLiteral("registerPanelScroll")
                                 ? QStringLiteral("Register workspace scroll area")
                                 : QStringLiteral("Field workspace scroll area"));
    auto* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(WorkbenchTheme::metrics().baseSpacing);
    layout->addWidget(scroll);
    if (pinnedTable) {
        scroll->setSizeAdjustPolicy(QAbstractScrollArea::AdjustToContents);
        scroll->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
        layout->addWidget(pinnedTable, 1);
    }
}

[[nodiscard]] QStandardItem* addRowItem(const QString& text, int addRole)
{
    auto* result = new QStandardItem(text);
    result->setEditable(false);
    result->setTextAlignment(Qt::AlignCenter);
    result->setData(true, addRole);
    result->setFont(fontWithWeight(QFont::DemiBold));
    result->setForeground(
        WorkbenchTheme::currentTokens()
            .address);
    return result;
}

[[nodiscard]] QStandardItem* pasteableItem(const QString& text, std::string_view objectId,
                                           std::string_view property, int objectRole,
                                           int propertyRole)
{
    auto* result = item(text);
    result->setData(fromUtf8(objectId), objectRole);
    result->setData(fromUtf8(property), propertyRole);
    return result;
}

struct TableCellReference {
    std::string objectId;
    std::string property;

    auto operator<=>(const TableCellReference&) const = default;
};

struct TableSelectionSnapshot {
    std::vector<TableCellReference> selected;
    std::vector<std::string> completeRows;
    std::optional<TableCellReference> current;
    int horizontalScroll{0};
    int verticalScroll{0};
};

struct ResultCellReference {
    QString rowKey;
    int column{0};

    bool operator==(const ResultCellReference&) const = default;
};

struct ResultSelectionSnapshot {
    std::vector<ResultCellReference> selected;
    std::optional<ResultCellReference> current;
    int previousRow{-1};
    int horizontalScroll{0};
    int verticalScroll{0};
};

[[nodiscard]] std::optional<TableCellReference>
tableCellReference(const QModelIndex& index, int objectRole, int propertyRole)
{
    if (!index.isValid()) {
        return std::nullopt;
    }
    TableCellReference reference{
        index.data(objectRole).toString().toUtf8().toStdString(),
        index.data(propertyRole).toString().toUtf8().toStdString(),
    };
    if (reference.objectId.empty() || reference.property.empty()) {
        return std::nullopt;
    }
    return reference;
}

[[nodiscard]] TableSelectionSnapshot
captureTableSelection(QTableView* view, int objectRole, int propertyRole)
{
    TableSelectionSnapshot snapshot;
    if (view == nullptr || view->selectionModel() == nullptr) {
        return snapshot;
    }
    std::set<TableCellReference> seenCells;
    for (const QModelIndex& index : view->selectionModel()->selectedIndexes()) {
        if (auto reference = tableCellReference(index, objectRole, propertyRole);
            reference && seenCells.insert(*reference).second) {
            snapshot.selected.push_back(std::move(*reference));
        }
    }
    for (const int row :
         regmap::ui::fullySelectedRows(view)) {
        const std::string objectId =
            view->model()
                ->index(row, 0)
                .data(objectRole)
                .toString()
                .toUtf8()
                .toStdString();
        if (!objectId.empty() &&
            std::ranges::find(
                snapshot.completeRows,
                objectId) ==
                snapshot.completeRows.end()) {
            snapshot.completeRows.push_back(
                objectId);
        }
    }
    snapshot.current =
        tableCellReference(view->currentIndex(), objectRole, propertyRole);
    snapshot.horizontalScroll =
        view->horizontalScrollBar()->value();
    snapshot.verticalScroll =
        view->verticalScrollBar()->value();
    return snapshot;
}

[[nodiscard]] std::vector<std::string>
neighboringRowObjectIds(
    QTableView* view,
    const std::string& objectId,
    int objectRole)
{
    std::vector<std::string> result;
    if (view == nullptr ||
        view->model() == nullptr ||
        objectId.empty()) {
        return result;
    }
    int objectRow = -1;
    for (int row = 0;
         row < view->model()->rowCount();
         ++row) {
        if (view->model()
                ->index(row, 0)
                .data(objectRole)
                .toString()
                .toUtf8()
                .toStdString() ==
            objectId) {
            objectRow = row;
            break;
        }
    }
    if (objectRow < 0) {
        return result;
    }
    const auto appendRow =
        [&](int row) {
            const std::string candidate =
                view->model()
                    ->index(row, 0)
                    .data(objectRole)
                    .toString()
                    .toUtf8()
                    .toStdString();
            if (!candidate.empty() &&
                candidate != objectId &&
                std::ranges::find(
                    result, candidate) ==
                    result.end()) {
                result.push_back(candidate);
            }
        };
    for (int row = objectRow + 1;
         row < view->model()->rowCount();
         ++row) {
        appendRow(row);
    }
    for (int row = objectRow - 1;
         row >= 0;
         --row) {
        appendRow(row);
    }
    return result;
}

[[nodiscard]] std::set<std::string>
registerObjectIds(
    const regmap::Workspace* workspace)
{
    std::set<std::string> result;
    if (workspace == nullptr) {
        return result;
    }
    for (const auto& page :
         workspace->addressSpaces) {
        for (const auto& block :
             page.blocks) {
            for (const auto& reg :
                 block.registers) {
                result.insert(reg.id);
            }
        }
    }
    return result;
}

[[nodiscard]] std::vector<std::string>
visibleRowObjectIds(
    QTableView* view,
    int objectRole)
{
    std::vector<std::string> result;
    if (view == nullptr ||
        view->model() == nullptr) {
        return result;
    }
    for (int row = 0;
         row < view->model()->rowCount();
         ++row) {
        const std::string id =
            view->model()
                ->index(row, 0)
                .data(objectRole)
                .toString()
                .toUtf8()
                .toStdString();
        if (!id.empty() &&
            std::ranges::find(
                result, id) ==
                result.end()) {
            result.push_back(id);
        }
    }
    return result;
}

template <typename Exists>
void retargetRemovedSelection(
    TableSelectionSnapshot& snapshot,
    const std::string& removedId,
    const std::string& replacementId,
    Exists exists)
{
    std::vector<TableCellReference> retained;
    const auto appendUnique =
        [&retained](
            TableCellReference reference) {
            if (std::ranges::find(
                    retained, reference) ==
                retained.end()) {
                retained.push_back(
                    std::move(reference));
            }
        };
    for (auto reference :
         snapshot.selected) {
        if (exists(reference.objectId)) {
            appendUnique(
                std::move(reference));
        } else if (
            reference.objectId ==
                removedId &&
            !replacementId.empty()) {
            reference.objectId =
                replacementId;
            appendUnique(
                std::move(reference));
        }
    }
    snapshot.selected =
        std::move(retained);
    std::vector<std::string> retainedRows;
    for (auto rowId : snapshot.completeRows) {
        if (exists(rowId)) {
            retainedRows.push_back(
                std::move(rowId));
        } else if (rowId == removedId &&
                   !replacementId.empty() &&
                   std::ranges::find(
                       retainedRows,
                       replacementId) ==
                       retainedRows.end()) {
            retainedRows.push_back(
                replacementId);
        }
    }
    snapshot.completeRows =
        std::move(retainedRows);
    if (snapshot.current &&
        !exists(
            snapshot.current
                ->objectId)) {
        if (snapshot.current
                    ->objectId ==
                removedId &&
            !replacementId.empty()) {
            snapshot.current
                ->objectId =
                replacementId;
        } else {
            snapshot.current.reset();
        }
    }
    if (snapshot.selected.empty() &&
        snapshot.current) {
        snapshot.selected.push_back(
            *snapshot.current);
    }
}

void restoreTableSelection(QTableView* view, const TableSelectionSnapshot& snapshot,
                           int objectRole, int propertyRole)
{
    if (view == nullptr || view->model() == nullptr || view->selectionModel() == nullptr ||
        (snapshot.selected.empty() && snapshot.completeRows.empty())) {
        return;
    }
    QModelIndex first;
    QModelIndex current;
    QItemSelection restored;
    std::map<std::string, std::set<std::string>> selectedProperties;
    for (const auto& cell : snapshot.selected) selectedProperties[cell.objectId].insert(cell.property);
    const std::set<std::string> completeRows(snapshot.completeRows.begin(), snapshot.completeRows.end());
    for (int row = 0; row < view->model()->rowCount(); ++row) {
        const std::string rowObjectId =
            view->model()
                ->index(row, 0)
                .data(objectRole)
                .toString()
                .toUtf8()
                .toStdString();
        const bool complete = completeRows.contains(rowObjectId);
        if (complete) {
            restored.select(view->model()->index(row, 0),
                            view->model()->index(row, view->model()->columnCount() - 1));
        }
        const auto found = selectedProperties.find(rowObjectId);
        if (found == selectedProperties.end()) continue;
        for (int column = 0; column < view->model()->columnCount(); ++column) {
            const QModelIndex index = view->model()->index(row, column);
            const auto reference = tableCellReference(index, objectRole, propertyRole);
            if (!reference || reference->objectId != rowObjectId || !found->second.contains(reference->property)) {
                continue;
            }
            if (!complete) restored.select(index, index);
            if (!first.isValid()) {
                first = index;
            }
            if (snapshot.current && *reference == *snapshot.current) {
                current = index;
            }
        }
    }
    view->selectionModel()->select(restored, QItemSelectionModel::ClearAndSelect);
    const QModelIndex restoredCurrent = current.isValid() ? current : first;
    if (restoredCurrent.isValid()) {
        view->selectionModel()->setCurrentIndex(
            restoredCurrent, QItemSelectionModel::NoUpdate);
        view->horizontalScrollBar()->setValue(
            snapshot.horizontalScroll);
        view->verticalScrollBar()->setValue(
            snapshot.verticalScroll);
    }
}

[[nodiscard]] ResultSelectionSnapshot
captureResultSelection(
    QTableView* view,
    int keyRole)
{
    ResultSelectionSnapshot snapshot;
    if (view == nullptr ||
        view->model() == nullptr ||
        view->selectionModel() == nullptr) {
        return snapshot;
    }
    const auto referenceForIndex =
        [view, keyRole](
            const QModelIndex& index)
            -> std::optional<ResultCellReference> {
            if (!index.isValid()) {
                return std::nullopt;
            }
            const QString key =
                view->model()
                    ->index(index.row(), 0)
                    .data(keyRole)
                    .toString();
            if (key.isEmpty()) {
                return std::nullopt;
            }
            return ResultCellReference{
                key,
                index.column()};
        };
    for (const QModelIndex& index :
         view->selectionModel()
             ->selectedIndexes()) {
        const auto reference =
            referenceForIndex(index);
        if (reference &&
            std::ranges::find(
                snapshot.selected,
                *reference) ==
                snapshot.selected.end()) {
            snapshot.selected.push_back(
                *reference);
        }
    }
    const QModelIndex current =
        view->currentIndex();
    snapshot.current =
        referenceForIndex(current);
    snapshot.previousRow =
        current.isValid()
            ? current.row()
            : -1;
    snapshot.horizontalScroll =
        view->horizontalScrollBar()
            ->value();
    snapshot.verticalScroll =
        view->verticalScrollBar()
            ->value();
    return snapshot;
}

void restoreResultSelection(
    QTableView* view,
    const ResultSelectionSnapshot& snapshot,
    int keyRole)
{
    if (view == nullptr ||
        view->model() == nullptr ||
        view->selectionModel() == nullptr ||
        snapshot.previousRow < 0 ||
        view->model()->rowCount() == 0 ||
        view->model()->columnCount() == 0) {
        return;
    }
    const auto rowForKey =
        [view, keyRole](
            const QString& key) {
            for (int row = 0;
                 row <
                 view->model()
                     ->rowCount();
                 ++row) {
                if (view->model()
                        ->index(row, 0)
                        .data(keyRole)
                        .toString() ==
                    key) {
                    return row;
                }
            }
            return -1;
        };

    view->selectionModel()
        ->clearSelection();
    QModelIndex firstRestored;
    for (const auto& reference :
         snapshot.selected) {
        const int row =
            rowForKey(reference.rowKey);
        if (row < 0) {
            continue;
        }
        const QModelIndex restored =
            view->model()->index(
                row,
                std::clamp(
                    reference.column,
                    0,
                    view->model()
                            ->columnCount() -
                        1));
        view->selectionModel()
            ->select(
                restored,
                QItemSelectionModel::Select);
        if (!firstRestored.isValid()) {
            firstRestored = restored;
        }
    }

    QModelIndex restoredCurrent;
    if (snapshot.current) {
        const int row =
            rowForKey(
                snapshot.current
                    ->rowKey);
        if (row >= 0) {
            restoredCurrent =
                view->model()->index(
                    row,
                    std::clamp(
                        snapshot.current
                            ->column,
                        0,
                        view->model()
                                ->columnCount() -
                            1));
        }
    }
    if (!restoredCurrent.isValid()) {
        const int column =
            snapshot.current
                ? snapshot.current
                      ->column
                : 0;
        restoredCurrent =
            view->model()->index(
                std::min(
                    snapshot.previousRow,
                    view->model()
                            ->rowCount() -
                        1),
                std::clamp(
                    column,
                    0,
                    view->model()
                            ->columnCount() -
                        1));
    }
    if (restoredCurrent.isValid()) {
        if (!firstRestored.isValid()) {
            view->selectionModel()
                ->select(
                    restoredCurrent,
                    QItemSelectionModel::
                        Select);
        }
        view->selectionModel()
            ->setCurrentIndex(
                restoredCurrent,
                QItemSelectionModel::
                    NoUpdate);
        view->horizontalScrollBar()
            ->setValue(
                snapshot.horizontalScroll);
        view->verticalScrollBar()
            ->setValue(
                snapshot.verticalScroll);
        if (view->isVisible()) {
            view->scrollTo(
                restoredCurrent,
                QAbstractItemView::
                    EnsureVisible);
        }
    }
}

[[nodiscard]] QString tagsText(const std::vector<std::string>& tags)
{
    QStringList values;
    for (const auto& tag : tags) {
        values.push_back(fromUtf8(tag));
    }
    return values.join(QStringLiteral(", "));
}

void installProjectDropRouting(
    QWidget* editor)
{
    if (editor == nullptr) {
        return;
    }
    MainWindow* filter = nullptr;
    for (QWidget* current = editor;
         current != nullptr;
         current =
             current->parentWidget()) {
        filter =
            qobject_cast<MainWindow*>(
                current);
        if (filter != nullptr) {
            break;
        }
    }
    if (filter == nullptr) {
        return;
    }
    editor->installEventFilter(
        filter);
    for (QWidget* child :
         editor->findChildren<
             QWidget*>()) {
        child->installEventFilter(
            filter);
    }
}

class WorkbenchItemDelegate final
    : public QStyledItemDelegate {
public:
    explicit WorkbenchItemDelegate(
        QObject* parent = nullptr)
        : QStyledItemDelegate(parent)
    {
    }

    [[nodiscard]] QWidget* createEditor(
        QWidget* parent,
        const QStyleOptionViewItem& option,
        const QModelIndex& index) const override
    {
        QWidget* editor =
            QStyledItemDelegate::createEditor(
                parent, option, index);
        installProjectDropRouting(
            editor);
        return editor;
    }
};

class HierarchyItemDelegate final : public QStyledItemDelegate {
public:
    HierarchyItemDelegate(QPushButton* rowAction, QObject* parent)
        : QStyledItemDelegate(parent), rowAction_(rowAction) {}

    void paint(QPainter* painter, const QStyleOptionViewItem& option,
               const QModelIndex& index) const override
    {
        QStyleOptionViewItem item(option);
        initStyleOption(&item, index);
        if (item.state.testFlag(QStyle::State_Selected)) {
            item.font.setBold(true);
            item.backgroundBrush = WorkbenchTheme::currentTokens().selection;
            item.state &= ~(QStyle::State_Selected | QStyle::State_MouseOver);
            if (!rowAction_->isHidden())
                item.rect.setRight(qMin(item.rect.right(), rowAction_->x() - 4));
        }
        QStyle* style = item.widget ? item.widget->style() : QApplication::style();
        style->drawControl(QStyle::CE_ItemViewItem, &item, painter, item.widget);
    }

    [[nodiscard]] QWidget* createEditor(
        QWidget* parent,
        const QStyleOptionViewItem& option,
        const QModelIndex& index) const override
    {
        QWidget* editor =
            QStyledItemDelegate::createEditor(
                parent, option, index);
        installProjectDropRouting(
            editor);
        return editor;
    }

    [[nodiscard]] QSize sizeHint(const QStyleOptionViewItem& option,
                                 const QModelIndex& index) const override
    {
        QSize result = QStyledItemDelegate::sizeHint(option, index);
        result.setHeight(std::max(result.height(), 32));
        return result;
    }

    void updateEditorGeometry(QWidget* editor, const QStyleOptionViewItem& option,
                              const QModelIndex& index) const override
    {
        Q_UNUSED(index)
        editor->setGeometry(option.rect.adjusted(1, 1, -1, -1));
    }
private:
    QPushButton* rowAction_;
};

class FieldHierarchyDelegate final : public QStyledItemDelegate {
public:
    FieldHierarchyDelegate(int depthRole, QObject* parent = nullptr)
        : QStyledItemDelegate(parent)
        , depthRole_(depthRole)
    {
    }

    void paint(QPainter* painter, const QStyleOptionViewItem& option,
               const QModelIndex& index) const override
    {
        QStyleOptionViewItem decorated(option);
        initStyleOption(&decorated, index);
        const int depth = std::max(0, index.data(depthRole_).toInt());
        if (depth > 0) {
            decorated.text =
                QString(depth * 3, QChar::Space) +
                QStringLiteral("└ ") + decorated.text;
        }
        const QWidget* widget = decorated.widget;
        QStyle* style = widget != nullptr
                            ? widget->style()
                            : QApplication::style();
        style->drawControl(
            QStyle::CE_ItemViewItem, &decorated,
            painter, widget);
    }

    [[nodiscard]] QWidget* createEditor(
        QWidget* parent, const QStyleOptionViewItem& option,
        const QModelIndex& index) const override
    {
        QWidget* editor = QStyledItemDelegate::createEditor(
            parent, option, index);
        installProjectDropRouting(editor);
        return editor;
    }

    void updateEditorGeometry(
        QWidget* editor, const QStyleOptionViewItem& option,
        const QModelIndex& index) const override
    {
        const int depth = std::max(0, index.data(depthRole_).toInt());
        editor->setGeometry(
            option.rect.adjusted(depth * 18, 1, -1, -1));
    }

private:
    int depthRole_;
};

class AccessItemDelegate final : public QStyledItemDelegate {
public:
    explicit AccessItemDelegate(QObject* parent = nullptr)
        : QStyledItemDelegate(parent)
    {
    }

    [[nodiscard]] QWidget* createEditor(
        QWidget* parent, const QStyleOptionViewItem& option,
        const QModelIndex& index) const override
    {
        Q_UNUSED(option)
        Q_UNUSED(index)
        auto* editor = WorkbenchControls::cellComboBox(parent, true);
        editor->setObjectName(QStringLiteral("fieldAccessEditor"));
        editor->setEditable(false);
        editor->addItems({QStringLiteral("NONE"), QStringLiteral("RO"),
                          QStringLiteral("WO"), QStringLiteral("RW")});
        installProjectDropRouting(
            editor);
        auto* delegate = const_cast<AccessItemDelegate*>(this);
        connect(editor, QOverload<int>::of(&QComboBox::activated), editor,
                [delegate, editor] {
                    const QPointer<QComboBox> guardedEditor(editor);
                    editor->hidePopup();
                    QTimer::singleShot(0, delegate, [delegate, guardedEditor] {
                        if (!guardedEditor || !guardedEditor->isVisible()) return;
                        Q_EMIT delegate->commitData(guardedEditor.data());
                        if (guardedEditor) Q_EMIT delegate->closeEditor(guardedEditor.data());
                    });
                });
        return editor;
    }

    void setEditorData(QWidget* editor, const QModelIndex& index) const override
    {
        auto* combo = qobject_cast<QComboBox*>(editor);
        if (combo == nullptr) {
            return;
        }
        const int current = combo->findText(index.data().toString(), Qt::MatchFixedString);
        if (current >= 0) {
            combo->setCurrentIndex(current);
        }
    }

    void setModelData(QWidget* editor, QAbstractItemModel* model,
                      const QModelIndex& index) const override
    {
        const auto* combo = qobject_cast<QComboBox*>(editor);
        if (combo != nullptr) {
            model->setData(index, combo->currentText());
        }
    }

    void updateEditorGeometry(QWidget* editor, const QStyleOptionViewItem& option,
                              const QModelIndex& index) const override
    {
        Q_UNUSED(index)
        editor->setGeometry(option.rect);
    }
};

class TypeItemDelegate final : public QStyledItemDelegate {
public:
    explicit TypeItemDelegate(
        QStringList choices,
        QObject* parent = nullptr)
        : QStyledItemDelegate(parent)
        , choices_(std::move(choices))
    {
    }

    [[nodiscard]] QWidget* createEditor(
        QWidget* parent, const QStyleOptionViewItem& option,
        const QModelIndex& index) const override
    {
        Q_UNUSED(option)
        Q_UNUSED(index)
        auto* editor = WorkbenchControls::cellComboBox(parent, true);
        editor->setObjectName(QStringLiteral("typeEditor"));
        editor->setEditable(true);
        editor->setInsertPolicy(QComboBox::NoInsert);
        // Preserve literal custom widths (uint1 must not become uint16).
        editor->setCompleter(nullptr);
        // The delegate owns focus-loss commits. QComboBox's implicit activation
        // would instead close the popup as soon as an edited preset opens it.
        QObject::disconnect(editor->lineEdit(), &QLineEdit::editingFinished, editor, nullptr);
        editor->addItems(choices_);
        editor->setToolTip(
            QStringLiteral(
                "Select a common Type or enter a custom intN/uintN width."));
        installProjectDropRouting(
            editor);
        auto* delegate = const_cast<TypeItemDelegate*>(this);
        connect(editor, &QComboBox::textActivated, editor,
                [delegate, editor] {
                    const QPointer<QComboBox> guardedEditor(editor);
                    editor->hidePopup();
                    QTimer::singleShot(
                        0, delegate,
                        [delegate, guardedEditor] {
                            if (guardedEditor == nullptr ||
                                !guardedEditor->isVisible()) {
                                return;
                            }
                            Q_EMIT delegate->commitData(
                                guardedEditor.data());
                        });
                    QTimer::singleShot(
                        1, delegate,
                        [delegate, guardedEditor] {
                            if (guardedEditor != nullptr) {
                                Q_EMIT delegate->closeEditor(
                                    guardedEditor.data());
                            }
                        });
                });
        return editor;
    }

    void setEditorData(QWidget* editor, const QModelIndex& index) const override
    {
        auto* combo = qobject_cast<QComboBox*>(editor);
        if (combo == nullptr) {
            return;
        }
        const QString value = index.data().toString();
        // Select the matching preset too; custom widths have no selected preset.
        combo->setCurrentIndex(combo->findText(value, Qt::MatchFixedString));
        combo->setEditText(value);
        if (combo->lineEdit() != nullptr) {
            combo->lineEdit()->selectAll();
        }
    }

    void setModelData(QWidget* editor, QAbstractItemModel* model,
                      const QModelIndex& index) const override
    {
        const auto* combo = qobject_cast<QComboBox*>(editor);
        if (combo != nullptr) {
            model->setData(index, combo->currentText().trimmed());
        }
    }

    void updateEditorGeometry(QWidget* editor, const QStyleOptionViewItem& option,
                              const QModelIndex& index) const override
    {
        Q_UNUSED(index)
        editor->setGeometry(option.rect);
    }

private:
    QStringList choices_;
};

class FieldsButtonDelegate final : public QStyledItemDelegate {
public:
    FieldsButtonDelegate(int actionRole, int activeRole, QObject* parent = nullptr)
        : QStyledItemDelegate(parent)
        , actionRole_(actionRole)
        , activeRole_(activeRole)
    {
    }

    void paint(QPainter* painter, const QStyleOptionViewItem& option,
               const QModelIndex& index) const override
    {
        if (!index.data(actionRole_).toBool()) {
            QStyledItemDelegate::paint(painter, option, index);
            return;
        }

        QStyleOptionButton button;
        button.rect = option.rect.adjusted(6, 3, -6, -3);
        button.state = QStyle::State_Enabled;
        if (index.data(activeRole_).toBool()) {
            button.state |= QStyle::State_On | QStyle::State_Sunken;
        } else {
            button.state |= QStyle::State_Raised;
        }
        if (option.state & QStyle::State_MouseOver) {
            button.state |= QStyle::State_MouseOver;
        }
        if (option.state & QStyle::State_HasFocus) {
            button.state |= QStyle::State_HasFocus;
        }
        button.palette = option.palette;
        button.text = index.data(Qt::DisplayRole).toString();
        QStyle* style = option.widget == nullptr ? QApplication::style() : option.widget->style();
        style->drawControl(QStyle::CE_PushButton, &button, painter, option.widget);
    }

private:
    int actionRole_;
    int activeRole_;
};

class GuidedLineEditDelegate final
    : public QStyledItemDelegate {
public:
    GuidedLineEditDelegate(
        QString objectName, QString placeholder,
        QString toolTip, QObject* parent = nullptr)
        : QStyledItemDelegate(parent)
        , objectName_(std::move(objectName))
        , placeholder_(std::move(placeholder))
        , toolTip_(std::move(toolTip))
    {
    }

    [[nodiscard]] QWidget* createEditor(
        QWidget* parent,
        const QStyleOptionViewItem& option,
        const QModelIndex& index) const override
    {
        QWidget* editor =
            QStyledItemDelegate::createEditor(
                parent, option, index);
        if (auto* lineEdit =
                qobject_cast<QLineEdit*>(editor)) {
            lineEdit->setObjectName(objectName_);
            lineEdit->setPlaceholderText(placeholder_);
            lineEdit->setToolTip(toolTip_);
        }
        installProjectDropRouting(
            editor);
        return editor;
    }

private:
    QString objectName_;
    QString placeholder_;
    QString toolTip_;
};

class HierarchyTreeView final : public QTreeView {
public:
    using DropHandler = std::function<void(const std::string&, const std::string&, int)>;

    explicit HierarchyTreeView(int objectRole, QWidget* parent = nullptr)
        : QTreeView(parent)
        , objectRole_(objectRole)
    {
    }

    void setDropHandler(DropHandler handler) { dropHandler_ = std::move(handler); }

    void setRowAction(QPushButton* button)
    {
        rowAction_ = button;
        setItemDelegate(new HierarchyItemDelegate(button, this));
        syncRowAction();
    }

    void syncRowAction()
    {
        if (!rowAction_) return;
        const QRect row = visualRect(currentIndex());
        if (state() == EditingState || !row.intersects(viewport()->rect())) {
            rowAction_->hide();
            return;
        }
        const int width = rowAction_->sizeHint().width();
        const int height = qMin(row.height() - 2, rowAction_->sizeHint().height());
        rowAction_->setGeometry(viewport()->width() - width - 5, row.top() + (row.height() - height) / 2,
                                width, height);
        rowAction_->show();
    }

protected:
    void paintEvent(QPaintEvent* event) override
    {
        syncRowAction();
        QTreeView::paintEvent(event);
    }

    void scrollContentsBy(int dx, int dy) override
    {
        QTreeView::scrollContentsBy(dx, dy);
        syncRowAction();
    }

    void drawRow(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override
    {
        const bool selected = selectionModel()->isSelected(index);
        const QRect row(0, option.rect.y(), viewport()->width(), option.rect.height());
        if (selected) painter->fillRect(row, WorkbenchTheme::currentTokens().selection);
        QTreeView::drawRow(painter, option, index);
        if (selected) painter->fillRect(row.left(), row.top(), 3, row.height(), WorkbenchTheme::currentTokens().focus);
    }

    void drawBranches(QPainter* painter, const QRect& rect, const QModelIndex& index) const override
    {
        if (index.parent().isValid()) {
            painter->save();
            painter->setPen(QPen(WorkbenchTheme::currentTokens().border, 1, Qt::DotLine));
            int x = rect.right() - indentation() / 2;
            const int y = rect.center().y();
            const int gap = model()->hasChildren(index) ? 5 : 0;
            painter->drawLine(x, rect.top(), x, y - gap);
            if (index.row() + 1 < model()->rowCount(index.parent()))
                painter->drawLine(x, y + gap, x, rect.bottom());
            painter->drawLine(x + gap, y, rect.right(), y);
            for (auto parent = index.parent(); parent.parent().isValid(); parent = parent.parent()) {
                x -= indentation();
                if (parent.row() + 1 < model()->rowCount(parent.parent()))
                    painter->drawLine(x, rect.top(), x, rect.bottom());
            }
            painter->restore();
        }
        QTreeView::drawBranches(painter, rect, index);
    }

    void startDrag(Qt::DropActions supportedActions) override
    {
        const QModelIndex source = currentIndex();
        const QString sourceId = source.data(objectRole_).toString();
        if (!source.isValid() || sourceId.isEmpty() ||
            !(source.flags() & Qt::ItemIsDragEnabled) || model() == nullptr) {
            return;
        }

        QModelIndexList indexes{source};
        QMimeData* mimeData = model()->mimeData(indexes);
        if (mimeData == nullptr) {
            mimeData = new QMimeData;
        }
        mimeData->setData(QString::fromLatin1(hierarchyDragMimeType), sourceId.toUtf8());

        QDrag drag(this);
        drag.setMimeData(mimeData);
        static_cast<void>(drag.exec(supportedActions & Qt::MoveAction, Qt::MoveAction));
    }

    void dragEnterEvent(QDragEnterEvent* event) override
    {
        if (event->mimeData() != nullptr &&
            event->mimeData()->hasFormat(QString::fromLatin1(hierarchyDragMimeType))) {
            event->setDropAction(Qt::MoveAction);
            event->accept();
            return;
        }
        QTreeView::dragEnterEvent(event);
    }

    void dragMoveEvent(QDragMoveEvent* event) override
    {
        if (event->mimeData() != nullptr &&
            event->mimeData()->hasFormat(QString::fromLatin1(hierarchyDragMimeType))) {
            QTreeView::dragMoveEvent(event);
            event->setDropAction(Qt::MoveAction);
            event->accept();
            return;
        }
        QTreeView::dragMoveEvent(event);
    }

    void dropEvent(QDropEvent* event) override
    {
        const QMimeData* mimeData = event->mimeData();
        if (mimeData == nullptr ||
            !mimeData->hasFormat(QString::fromLatin1(hierarchyDragMimeType)) ||
            !dropHandler_) {
            QTreeView::dropEvent(event);
            return;
        }

        const std::string sourceId =
            mimeData->data(QString::fromLatin1(hierarchyDragMimeType))
                .toStdString();
        const QModelIndex target = indexAt(event->position().toPoint());
        const std::string targetId =
            target.data(objectRole_).toString().toUtf8().toStdString();
        HierarchyDropPlacement placement = HierarchyDropPlacement::viewport;
        if (target.isValid()) {
            const QRect rectangle = visualRect(target);
            const int edge = std::max(4, rectangle.height() / 4);
            const int y = event->position().toPoint().y();
            if (y < rectangle.top() + edge) {
                placement = HierarchyDropPlacement::aboveItem;
            } else if (y > rectangle.bottom() - edge) {
                placement = HierarchyDropPlacement::belowItem;
            } else {
                placement = HierarchyDropPlacement::onItem;
            }
        }

        event->setDropAction(Qt::MoveAction);
        event->accept();
        QTimer::singleShot(
            0, this,
            [this, sourceId, targetId, placement] {
                dropHandler_(sourceId, targetId, static_cast<int>(placement));
            });
    }

private:
    QPushButton* rowAction_{nullptr};
    int objectRole_;
    DropHandler dropHandler_;
};

[[nodiscard]] bool focusBelongsToWidgetOutsidePopup(
    const QWidget* focus, const QWidget* widget)
{
    for (const QWidget* current = focus; current != nullptr;
         current = current->parentWidget()) {
        if (current->windowType() == Qt::Popup) {
            return false;
        }
        if (current == widget) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] bool focusBelongsToWidgetIncludingPopup(
    const QWidget* focus, const QWidget* widget)
{
    for (const QWidget* current = focus; current != nullptr;
         current = current->parentWidget()) {
        if (current == widget) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] bool focusUsesChoiceEditor(
    const QWidget* focus)
{
    for (const QWidget* current = focus; current != nullptr;
         current = current->parentWidget()) {
        if (qobject_cast<const QComboBox*>(current) != nullptr ||
            current->property(choiceEditorPopupProperty).toBool()) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] QLineEdit* commandTextEditor(
    QWidget* focus,
    QLineEdit* searchEditor,
    QCompleter* searchCompleter)
{
    if (auto* editor =
            qobject_cast<QLineEdit*>(
                focus);
        editor != nullptr) {
        return editor;
    }
    if (searchEditor == nullptr) {
        return nullptr;
    }
    if (focusBelongsToWidgetIncludingPopup(
            focus,
            searchEditor)) {
        return searchEditor;
    }
    QAbstractItemView* popup =
        searchCompleter == nullptr
        ? nullptr
        : searchCompleter->popup();
    if (popup != nullptr &&
        popup->isVisible() &&
        (focusBelongsToWidgetIncludingPopup(
             focus,
             popup) ||
         QApplication::activePopupWidget() ==
             popup)) {
        return searchEditor;
    }
    return nullptr;
}

[[nodiscard]] QFrame* createAnchoredPopup(QTableView* view, const QModelIndex& index,
                                          const QString& objectName, int preferredWidth,
                                          int preferredHeight)
{
    if (QWidget* active = QApplication::activePopupWidget()) {
        active->close();
    }

    auto* popup = new QFrame(view, Qt::Popup);
    popup->setObjectName(objectName);
    popup->setProperty(choiceEditorPopupProperty, true);
    popup->setAttribute(Qt::WA_DeleteOnClose);
    popup->setFrameShape(QFrame::StyledPanel);
    popup->setFrameShadow(QFrame::Raised);
    popup->resize(std::max(preferredWidth, view->visualRect(index).width()), preferredHeight);

    auto* closeShortcut =
        new QShortcut(QKeySequence::Cancel, popup);
    closeShortcut->setObjectName(
        QStringLiteral("closeAnchoredPopupShortcut"));
    closeShortcut->setContext(
        Qt::WidgetWithChildrenShortcut);
    const QPersistentModelIndex anchor(index);
    QObject::connect(
        closeShortcut, &QShortcut::activated, popup,
        [popup, view, anchor] {
            popup->close();
            if (anchor.isValid()) {
                view->setCurrentIndex(anchor);
                view->scrollTo(anchor);
            }
            view->setFocus(Qt::OtherFocusReason);
        });

    const QRect cell = view->visualRect(index);
    QPoint position = view->viewport()->mapToGlobal(cell.bottomLeft() + QPoint(0, 1));
    if (const QScreen* screen = QApplication::screenAt(position)) {
        const QRect available = screen->availableGeometry();
        if (position.y() + popup->height() > available.bottom()) {
            position.setY(view->viewport()->mapToGlobal(cell.topLeft()).y() - popup->height() - 1);
        }
        position.setX(
            std::clamp(position.x(), available.left(),
                       std::max(available.left(), available.right() - popup->width() + 1)));
    }
    popup->move(position);
    return popup;
}

class UsableCellTableView : public QTableView {
public:
    using AdditionalTabTargetPredicate =
        std::function<bool(const QModelIndex&)>;
    using KeyboardActionPredicate =
        std::function<bool(const QModelIndex&)>;
    using KeyboardActionHandler =
        std::function<void(const QModelIndex&)>;
    using SelectionExclusionPredicate =
        std::function<bool(const QModelIndex&)>;

    explicit UsableCellTableView(QWidget* parent = nullptr)
        : QTableView(parent)
    {
    }

    void setAdditionalTabTargetPredicate(
        AdditionalTabTargetPredicate predicate)
    {
        additionalTabTargetPredicate_ =
            std::move(predicate);
    }

    void setKeyboardActionPredicate(
        KeyboardActionPredicate predicate)
    {
        keyboardActionPredicate_ =
            std::move(predicate);
        setAdditionalTabTargetPredicate(
            keyboardActionPredicate_);
    }

    void setKeyboardActionHandler(
        KeyboardActionHandler handler)
    {
        keyboardActionHandler_ =
            std::move(handler);
    }

    void setSelectionExclusionPredicate(
        SelectionExclusionPredicate predicate)
    {
        selectionExclusionPredicate_ =
            std::move(predicate);
    }

    void selectAll() override
    {
        if (model() == nullptr ||
            selectionModel() == nullptr) {
            return;
        }
        QItemSelection selection;
        QModelIndex first;
        for (int row = 0;
             row < model()->rowCount();
             ++row) {
            for (int column = 0;
                 column <
                 model()->columnCount();
                 ++column) {
                const QModelIndex index =
                    model()->index(
                        row, column);
                if (isColumnHidden(
                        column) ||
                    (selectionExclusionPredicate_ &&
                     selectionExclusionPredicate_(
                         index))) {
                    continue;
                }
                selection.select(
                    index, index);
                if (!first.isValid()) {
                    first = index;
                }
            }
        }
        selectionModel()->select(
            selection,
            QItemSelectionModel::
                ClearAndSelect);
        if (!selectionModel()
                 ->isSelected(
                     currentIndex()) &&
            first.isValid()) {
            selectionModel()
                ->setCurrentIndex(
                    first,
                    QItemSelectionModel::
                        NoUpdate);
        }
    }

protected:
    void keyPressEvent(QKeyEvent* event) override
    {
        const QModelIndex index =
            currentIndex();
        if ((event->key() == Qt::Key_Return ||
             event->key() == Qt::Key_Enter ||
             event->key() == Qt::Key_Space ||
             event->key() == Qt::Key_F2) &&
            keyboardActionPredicate_ &&
            keyboardActionPredicate_(index) &&
            keyboardActionHandler_) {
            keyboardActionHandler_(index);
            event->accept();
            return;
        }
        QTableView::keyPressEvent(event);
    }

    [[nodiscard]] QModelIndex moveCursor(
        CursorAction cursorAction,
        Qt::KeyboardModifiers modifiers) override
    {
        if ((cursorAction != MoveNext &&
             cursorAction != MovePrevious) ||
            model() == nullptr ||
            model()->rowCount() == 0 ||
            model()->columnCount() == 0) {
            return QTableView::moveCursor(
                cursorAction, modifiers);
        }

        const QModelIndex current = currentIndex();
        if (!current.isValid()) {
            return QTableView::moveCursor(
                cursorAction, modifiers);
        }
        const int columns = model()->columnCount();
        const int cellCount = model()->rowCount() * columns;
        const int startingCell =
            current.row() * columns + current.column();
        const int direction =
            cursorAction == MoveNext ? 1 : -1;
        for (int distance = 1;
             distance < cellCount;
             ++distance) {
            const int candidateCell =
                (startingCell + direction * distance +
                 cellCount) %
                cellCount;
            const QModelIndex candidate =
                model()->index(candidateCell / columns,
                               candidateCell % columns);
            const bool additionalTarget =
                additionalTabTargetPredicate_ &&
                additionalTabTargetPredicate_(candidate);
            if (!isColumnHidden(candidate.column()) &&
                (candidate.flags() & Qt::ItemIsEnabled) &&
                ((candidate.flags() & Qt::ItemIsEditable) ||
                 additionalTarget)) {
                return candidate;
            }
        }
        return current;
    }

private:
    AdditionalTabTargetPredicate
        additionalTabTargetPredicate_;
    KeyboardActionPredicate
        keyboardActionPredicate_;
    KeyboardActionHandler
        keyboardActionHandler_;
    SelectionExclusionPredicate
        selectionExclusionPredicate_;
};

class RegisterTableView final : public UsableCellTableView {
public:
    using BoundaryPredicate = std::function<bool(int)>;
    using InsertHandler = std::function<void(int)>;
    using CellActionPredicate = std::function<bool(const QModelIndex&)>;
    using CellActionHandler = std::function<void(const QModelIndex&)>;
    using RowMoveHandler =
        std::function<void(
            const std::vector<std::string>&,
            int,
            const std::vector<std::string>&)>;

    explicit RegisterTableView(QWidget* parent = nullptr)
        : UsableCellTableView(parent)
    {
        setMouseTracking(true);
        viewport()->setMouseTracking(true);
        setDragEnabled(true);
        setAcceptDrops(true);
        setDropIndicatorShown(true);
        setDragDropMode(QAbstractItemView::DragDrop);
    }

    void setBoundaryPredicate(BoundaryPredicate predicate)
    {
        boundaryPredicate_ = std::move(predicate);
    }

    void setInsertHandler(InsertHandler handler) { insertHandler_ = std::move(handler); }
    void setRowMoveHandler(
        int objectRole,
        int fixedRole,
        RowMoveHandler handler)
    {
        rowDragObjectRole_ = objectRole;
        rowDragFixedRole_ = fixedRole;
        rowMoveHandler_ = std::move(handler);
    }
    void setRowReorderEnabled(
        bool enabled)
    {
        rowReorderEnabled_ = enabled;
        rowDragArmed_ = false;
        rowDragIds_.clear();
        rowDragOmittedFixedIds_.clear();
        setDragEnabled(
            enabled);
        if (!enabled) {
            viewport()->unsetCursor();
        }
    }

    void setCellActionPredicate(CellActionPredicate predicate)
    {
        cellActionPredicate_ = std::move(predicate);
    }
    void setCellActionHandler(CellActionHandler handler)
    {
        cellActionHandler_ = std::move(handler);
    }
    void setKeyboardActionPredicate(CellActionPredicate predicate)
    {
        keyboardActionPredicate_ = std::move(predicate);
        setAdditionalTabTargetPredicate(
            keyboardActionPredicate_);
    }
    void setKeyboardActionHandler(CellActionHandler handler)
    {
        keyboardActionHandler_ = std::move(handler);
    }

protected:
    void startDrag(Qt::DropActions supportedActions) override
    {
        const QModelIndex source = currentIndex();
        const QString sourceId =
            source.data(rowDragObjectRole_).toString();
        if (!rowReorderEnabled_ ||
            !rowDragArmed_ || !source.isValid() ||
            sourceId.isEmpty() ||
            !rowMoveHandler_) {
            return;
        }
        if (rowDragIds_.empty()) {
            rowDragIds_.push_back(
                sourceId.toUtf8().toStdString());
        }
        QByteArray payload;
        for (const auto& id : rowDragIds_) {
            if (!payload.isEmpty()) {
                payload.append('\n');
            }
            payload.append(
                QByteArray::fromStdString(id));
        }
        auto* mimeData = new QMimeData;
        mimeData->setData(
            QString::fromLatin1(registerDragMimeType),
            payload);
        if (!rowDragOmittedFixedIds_.empty()) {
            QByteArray omittedPayload;
            for (const auto& id :
                 rowDragOmittedFixedIds_) {
                if (!omittedPayload.isEmpty()) {
                    omittedPayload.append('\n');
                }
                omittedPayload.append(
                    QByteArray::fromStdString(id));
            }
            mimeData->setData(
                QString::fromLatin1(
                    registerDragOmittedFixedMimeType),
                omittedPayload);
        }
        QDrag drag(this);
        drag.setMimeData(mimeData);
        static_cast<void>(drag.exec(supportedActions & Qt::MoveAction, Qt::MoveAction));
        rowDragArmed_ = false;
        rowDragIds_.clear();
        rowDragOmittedFixedIds_.clear();
        setDragEnabled(rowReorderEnabled_);
    }

    void dragEnterEvent(QDragEnterEvent* event) override
    {
        if (rowReorderEnabled_ &&
            event->mimeData() != nullptr &&
            event->mimeData()->hasFormat(QString::fromLatin1(registerDragMimeType))) {
            event->setDropAction(Qt::MoveAction);
            event->accept();
            return;
        }
        QTableView::dragEnterEvent(event);
    }

    void dragMoveEvent(QDragMoveEvent* event) override
    {
        if (rowReorderEnabled_ &&
            event->mimeData() != nullptr &&
            event->mimeData()->hasFormat(QString::fromLatin1(registerDragMimeType))) {
            event->setDropAction(Qt::MoveAction);
            event->accept();
            return;
        }
        QTableView::dragMoveEvent(event);
    }

    void dropEvent(QDropEvent* event) override
    {
        if (!rowReorderEnabled_ ||
            event->mimeData() == nullptr ||
            !event->mimeData()->hasFormat(QString::fromLatin1(registerDragMimeType)) ||
            !rowMoveHandler_ || model() == nullptr) {
            QTableView::dropEvent(event);
            return;
        }
        std::vector<std::string> sourceIds;
        for (const QByteArray& id :
             event->mimeData()
                 ->data(
                     QString::fromLatin1(
                         registerDragMimeType))
                 .split('\n')) {
            if (!id.isEmpty()) {
                sourceIds.push_back(id.toStdString());
            }
        }
        if (sourceIds.empty()) {
            event->ignore();
            return;
        }
        std::vector<std::string>
            omittedFixedIds;
        for (const QByteArray& id :
             event->mimeData()
                 ->data(
                     QString::fromLatin1(
                         registerDragOmittedFixedMimeType))
                 .split('\n')) {
            if (!id.isEmpty()) {
                omittedFixedIds.push_back(
                    id.toStdString());
            }
        }
        const QPoint position = event->position().toPoint();
        int insertionRow = rowAt(position.y());
        const int dataRows = std::max(0, model()->rowCount() - 1);
        if (insertionRow < 0) {
            insertionRow = dataRows;
        } else {
            const QRect rowRectangle = visualRect(model()->index(insertionRow, 0));
            if (position.y() > rowRectangle.center().y()) {
                ++insertionRow;
            }
            insertionRow = std::clamp(insertionRow, 0, dataRows);
        }
        event->setDropAction(Qt::MoveAction);
        event->accept();
        QTimer::singleShot(
            0, this,
            [this, sourceIds,
             insertionRow,
             omittedFixedIds] {
                rowMoveHandler_(
                    sourceIds,
                    insertionRow,
                    omittedFixedIds);
        });
    }
    void keyPressEvent(QKeyEvent* event) override
    {
        const QModelIndex index = currentIndex();
        if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter ||
             event->key() == Qt::Key_Space || event->key() == Qt::Key_F2)) {
            if (keyboardActionPredicate_ &&
                keyboardActionPredicate_(index) &&
                keyboardActionHandler_) {
                keyboardActionHandler_(index);
                event->accept();
                return;
            }
            if (cellActionPredicate_ && cellActionPredicate_(index) &&
                cellActionHandler_) {
                cellActionHandler_(index);
                event->accept();
                return;
            }
        }
        QTableView::keyPressEvent(event);
    }

    void mouseMoveEvent(QMouseEvent* event) override
    {
        const QPoint position = event->position().toPoint();
        int candidate = -1;
        if (position.x() <= insertionHotspotWidth && model() != nullptr &&
            model()->rowCount() >= 3) {
            const int row = rowAt(position.y());
            if (row >= 0) {
                const QRect rowRectangle = visualRect(model()->index(row, 0));
                constexpr int activationDistance = 7;
                if (row > 0 && std::abs(position.y() - rowRectangle.top()) <= activationDistance) {
                    candidate = row;
                } else if (row + 1 < model()->rowCount() - 1 &&
                           std::abs(position.y() - rowRectangle.bottom()) <= activationDistance) {
                    candidate = row + 1;
                }
            }
        }
        if (candidate >= 0 && boundaryPredicate_ && !boundaryPredicate_(candidate)) {
            candidate = -1;
        }
        setInsertionBoundary(candidate);
        QTableView::mouseMoveEvent(event);
        const bool overCellAction =
            cellActionPredicate_ && cellActionPredicate_(indexAt(position));
        const bool overInsertionAction =
            insertionBoundary_ >= 0 && plusRectangle().contains(position);
        const QModelIndex hovered =
            indexAt(position);
        const bool overRegisterName =
            hovered.isValid() &&
            hovered.column() ==
                registerNameColumn &&
            !hovered
                 .data(
                     rowDragObjectRole_)
                 .toString()
                 .isEmpty();
        const bool overFixedRegister =
            overRegisterName &&
            hovered
                .data(
                    rowDragFixedRole_)
                .toBool();
        if (overCellAction || overInsertionAction) {
            viewport()->setCursor(Qt::PointingHandCursor);
        } else if (
            rowReorderEnabled_ &&
            overFixedRegister) {
            viewport()->setCursor(
                Qt::ForbiddenCursor);
        } else if (
            rowReorderEnabled_ &&
            overRegisterName) {
            viewport()->setCursor(
                Qt::OpenHandCursor);
        } else {
            viewport()->unsetCursor();
        }
    }

    void leaveEvent(QEvent* event) override
    {
        setInsertionBoundary(-1);
        viewport()->unsetCursor();
        QTableView::leaveEvent(event);
    }

    void mousePressEvent(QMouseEvent* event) override
    {
        if (event->button() == Qt::LeftButton && insertionBoundary_ >= 0 &&
            plusRectangle().contains(event->position().toPoint()) && insertHandler_) {
            const int boundary = insertionBoundary_;
            setInsertionBoundary(-1);
            viewport()->unsetCursor();
            insertHandler_(boundary);
            event->accept();
            return;
        }
        const QModelIndex pressed = indexAt(event->position().toPoint());
        rowDragArmed_ = event->button() == Qt::LeftButton &&
            rowReorderEnabled_ &&
            pressed.isValid() && !pressed.data(rowDragObjectRole_).toString().isEmpty() &&
            pressed.column() == registerNameColumn &&
            !pressed
                 .data(
                     rowDragFixedRole_)
                 .toBool();
        rowDragIds_.clear();
        rowDragOmittedFixedIds_.clear();
        if (rowDragArmed_) {
            const std::string pressedId =
                pressed.data(rowDragObjectRole_)
                    .toString()
                    .toUtf8()
                    .toStdString();
            std::set<std::string, std::less<>>
                selectedIds;
            std::set<std::string, std::less<>>
                selectedFixedIds;
            if (selectionModel() != nullptr) {
                for (const int row :
                     regmap::ui::fullySelectedRows(this)) {
                    const QModelIndex identity =
                        model()->index(
                            row,
                            registerNameColumn);
                    const std::string id =
                        identity
                            .data(
                                rowDragObjectRole_)
                            .toString()
                            .toUtf8()
                            .toStdString();
                    if (id.empty()) {
                        continue;
                    }
                    if (identity
                            .data(
                                rowDragFixedRole_)
                            .toBool()) {
                        selectedFixedIds.insert(
                            id);
                    } else {
                        selectedIds.insert(
                            id);
                    }
                }
            }
            if (!selectedIds.contains(pressedId)) {
                selectedIds.clear();
                selectedFixedIds.clear();
                selectedIds.insert(pressedId);
            }
            if (model() != nullptr) {
                for (int row = 0;
                     row < model()->rowCount();
                     ++row) {
                    const std::string id =
                        model()
                            ->index(row, registerNameColumn)
                            .data(rowDragObjectRole_)
                            .toString()
                            .toUtf8()
                            .toStdString();
                    if (selectedIds.contains(id)) {
                        rowDragIds_.push_back(id);
                    } else if (
                        selectedFixedIds
                            .contains(id)) {
                        rowDragOmittedFixedIds_
                            .push_back(id);
                    }
                }
            }
        }
        setDragEnabled(
            rowReorderEnabled_ &&
            rowDragArmed_);
        QTableView::mousePressEvent(event);
    }

    void mouseReleaseEvent(QMouseEvent* event) override
    {
        QTableView::mouseReleaseEvent(event);
        rowDragArmed_ = false;
        rowDragIds_.clear();
        rowDragOmittedFixedIds_.clear();
        setDragEnabled(
            rowReorderEnabled_);
    }

    void paintEvent(QPaintEvent* event) override
    {
        QTableView::paintEvent(event);
        if (insertionBoundary_ < 0 || model() == nullptr ||
            insertionBoundary_ >= model()->rowCount()) {
            return;
        }
        const int boundaryY = rowViewportPosition(insertionBoundary_);
        QPainter painter(viewport());
        painter.setRenderHint(QPainter::Antialiasing, true);
        const auto& token =
            WorkbenchTheme::currentTokens();
        painter.setPen(
            QPen(token.selectionStrong, 2));
        painter.drawLine(4, boundaryY, viewport()->width() - 4, boundaryY);
        painter.setBrush(
            token.selectionStrong);
        painter.setPen(Qt::NoPen);
        painter.drawEllipse(QPoint(plusCenterX, boundaryY), 9, 9);
        painter.setPen(
            QPen(token.onAccent, 2));
        painter.drawLine(plusCenterX - 4, boundaryY, plusCenterX + 4, boundaryY);
        painter.drawLine(plusCenterX, boundaryY - 4, plusCenterX, boundaryY + 4);
    }

private:
    static constexpr int insertionHotspotWidth = 40;
    static constexpr int plusCenterX = 18;

    BoundaryPredicate boundaryPredicate_;
    InsertHandler insertHandler_;
    CellActionPredicate cellActionPredicate_;
    CellActionHandler cellActionHandler_;
    CellActionPredicate keyboardActionPredicate_;
    CellActionHandler keyboardActionHandler_;
    int insertionBoundary_{-1};

    int rowDragObjectRole_{-1};
    int rowDragFixedRole_{-1};
    RowMoveHandler rowMoveHandler_;
    std::vector<std::string> rowDragIds_;
    std::vector<std::string>
        rowDragOmittedFixedIds_;
    bool rowDragArmed_{false};
    bool rowReorderEnabled_{true};
    [[nodiscard]] QRect plusRectangle() const
    {
        if (insertionBoundary_ < 0) {
            return {};
        }
        const int boundaryY = rowViewportPosition(insertionBoundary_);
        return QRect(plusCenterX - 11, boundaryY - 11, 22, 22);
    }

    void setInsertionBoundary(int boundary)
    {
        if (insertionBoundary_ == boundary) {
            return;
        }
        insertionBoundary_ = boundary;
        viewport()->update();
    }
};

[[nodiscard]] std::uint64_t registerExtent(const regmap::Register& reg)
{
    Q_UNUSED(reg);
    return 4;
}

[[nodiscard]] const regmap::Field* findFieldRecursive(const std::vector<regmap::Field>& fields,
                                                      std::string_view id)
{
    for (const auto& field : fields) {
        if (field.id == id) {
            return &field;
        }
        if (const auto* result = findFieldRecursive(field.members, id)) {
            return result;
        }
    }
    return nullptr;
}

struct EnumOwnerContext {
    const std::vector<regmap::EnumValue>* values;
    std::size_t width;
    regmap::ObjectId ownerId;
    regmap::FieldType ownerType;
    bool registerOwner;
};

[[nodiscard]] std::optional<EnumOwnerContext>
enumOwnerContext(const std::vector<regmap::Field>& fields,
                 std::string_view enumValueId)
{
    for (const auto& field : fields) {
        if (std::ranges::any_of(field.enumValues, [&](const regmap::EnumValue& value) {
                return value.id == enumValueId;
            })) {
            return EnumOwnerContext{&field.enumValues,
                                    static_cast<std::size_t>(field.width()),
                                    field.id, field.type, false};
        }
        if (auto context = enumOwnerContext(field.members, enumValueId)) {
            return context;
        }
    }
    return std::nullopt;
}

[[nodiscard]] std::optional<EnumOwnerContext>
enumOwnerContext(const regmap::Workspace& workspace, std::string_view enumValueId)
{
    for (const auto& addressSpace : workspace.addressSpaces) {
        for (const auto& block : addressSpace.blocks) {
            for (const auto& reg : block.registers) {
                if (std::ranges::any_of(reg.enumValues, [&](const regmap::EnumValue& value) {
                        return value.id == enumValueId;
                    })) {
                    return EnumOwnerContext{&reg.enumValues,
                                            static_cast<std::size_t>(reg.width),
                                            reg.id, reg.type, true};
                }
                if (auto context = enumOwnerContext(reg.fields, enumValueId)) {
                    return context;
                }
            }
        }
    }
    return std::nullopt;
}

[[nodiscard]] bool enumValuesFitWidth(const std::vector<regmap::EnumValue>& values,
                                      std::size_t width)
{
    return std::ranges::all_of(values, [width](const regmap::EnumValue& value) {
        return value.value.fitsInBits(width);
    });
}

[[nodiscard]] bool registerValuesFitWidth(const regmap::Register& reg, std::size_t width,
                                          bool includeEnumValues)
{
    const bool initialFits = !reg.initialValue || reg.initialValue->fitsInBits(width);
    const bool resetFits = !reg.resetValue || reg.resetValue->fitsInBits(width);
    return initialFits && resetFits &&
           (!includeEnumValues || enumValuesFitWidth(reg.enumValues, width));
}

[[nodiscard]] bool fieldValuesFitWidth(const regmap::Field& field,
                                       const regmap::Register& owner, std::size_t width,
                                       bool includeEnumValues)
{
    const bool resetFits =
        owner.resetValue || !field.resetValue || field.resetValue->fitsInBits(width);
    const bool enumsFit =
        !includeEnumValues || enumValuesFitWidth(field.enumValues, width);
    const bool membersFit =
        std::ranges::all_of(field.members, [width](const regmap::Field& member) {
            return member.msb < width;
        });
    return resetFits && enumsFit && membersFit;
}

[[nodiscard]] QModelIndex
prepareContextSelection(
    QTableView* view,
    const QModelIndex& index)
{
    if (view == nullptr || !index.isValid() ||
        view->model() == nullptr ||
        view->selectionModel() == nullptr) {
        return {};
    }
    if (!view->selectionModel()
             ->isRowSelected(
                 index.row(), {})) {
        view->selectionModel()->select(
            index,
            QItemSelectionModel::
                    ClearAndSelect |
                QItemSelectionModel::Rows);
    }
    return index;
}

[[nodiscard]] bool addOverflow(std::uint64_t left, std::uint64_t right, std::uint64_t& output)
{
    if (right > std::numeric_limits<std::uint64_t>::max() - left) {
        return true;
    }
    output = left + right;
    return false;
}

struct BlockAddressInterval {
    std::uint64_t first{0};
    std::uint64_t last{0};
};

[[nodiscard]] std::optional<std::uint64_t>
checkedRegisterExtent(const regmap::Register& reg)
{
    Q_UNUSED(reg);
    return std::uint64_t{4};
}

[[nodiscard]] std::optional<std::uint64_t>
availableRegisterRangeOffset(
    const regmap::RegisterBlock& block,
    std::uint64_t desiredStart,
    std::uint64_t span,
    std::uint64_t alignment)
{
    if (span == 0 || alignment == 0) {
        return std::nullopt;
    }
    const auto aligned =
        [alignment](std::uint64_t value)
        -> std::optional<std::uint64_t> {
        const std::uint64_t remainder =
            value % alignment;
        if (remainder == 0) {
            return value;
        }
        std::uint64_t result = 0;
        return addOverflow(
                   value, alignment - remainder, result)
            ? std::nullopt
            : std::optional{result};
    };
    auto candidate = aligned(desiredStart);
    if (!candidate) {
        return std::nullopt;
    }

    std::vector<std::pair<std::uint64_t, std::uint64_t>>
        occupied;
    occupied.reserve(block.registers.size());
    for (const auto& reg : block.registers) {
        const auto extent = checkedRegisterExtent(reg);
        std::uint64_t end = 0;
        if (!extent ||
            addOverflow(reg.offset, *extent, end)) {
            return std::nullopt;
        }
        occupied.emplace_back(reg.offset, end);
    }
    std::ranges::sort(occupied);

    const auto fitsLimit =
        [&block, span](std::uint64_t start) {
        std::uint64_t end = 0;
        return !addOverflow(start, span, end) &&
            (!block.size || end <= *block.size);
    };
    for (const auto& [first, last] : occupied) {
        if (last <= *candidate) {
            continue;
        }
        std::uint64_t candidateEnd = 0;
        if (!addOverflow(
                *candidate, span, candidateEnd) &&
            candidateEnd <= first &&
            fitsLimit(*candidate)) {
            return candidate;
        }
        candidate = aligned(
            std::max(*candidate, last));
        if (!candidate) {
            return std::nullopt;
        }
    }
    return fitsLimit(*candidate)
        ? candidate
        : std::nullopt;
}

[[nodiscard]] std::optional<std::uint64_t>
blockAllocationSize(const regmap::RegisterBlock& block)
{
    std::uint64_t allocation = block.size.value_or(0);
    if (block.size.has_value() && *block.size == 0) {
        return std::nullopt;
    }
    for (const auto& reg : block.registers) {
        const auto extent = checkedRegisterExtent(reg);
        std::uint64_t end = 0;
        if (!extent || addOverflow(reg.offset, *extent, end)) {
            return std::nullopt;
        }
        allocation = std::max(allocation, end);
    }
    return allocation == 0 ? std::optional<std::uint64_t>{1}
                           : std::optional{allocation};
}

[[nodiscard]] std::optional<BlockAddressInterval>
blockAddressInterval(const regmap::RegisterBlock& block)
{
    const auto allocation = blockAllocationSize(block);
    std::uint64_t last = 0;
    if (!allocation ||
        addOverflow(block.baseAddress, *allocation - 1, last)) {
        return std::nullopt;
    }
    return BlockAddressInterval{block.baseAddress, last};
}

[[nodiscard]] bool blockFitsPage(const regmap::AddressSpace& page,
                                 const regmap::RegisterBlock& block)
{
    const auto interval = blockAddressInterval(block);
    std::uint64_t absoluteFirst = 0;
    std::uint64_t absoluteLast = 0;
    if (!interval || page.addressWidth == 0 || page.addressWidth > 64 ||
        addOverflow(page.baseAddress, interval->first, absoluteFirst) ||
        addOverflow(page.baseAddress, interval->last, absoluteLast)) {
        return false;
    }
    if (page.addressWidth == 64) {
        return true;
    }
    return absoluteLast < (std::uint64_t{1} << page.addressWidth);
}

[[nodiscard]] bool intervalsOverlap(const BlockAddressInterval& left,
                                    const BlockAddressInterval& right) noexcept
{
    return left.first <= right.last && right.first <= left.last;
}

[[nodiscard]] bool blockPlacementAvailable(
    const regmap::AddressSpace& page, const regmap::RegisterBlock& block,
    std::string_view ignoredBlockId = {})
{
    const auto candidate = blockAddressInterval(block);
    if (!candidate || !blockFitsPage(page, block)) {
        return false;
    }
    for (const auto& existing : page.blocks) {
        if (!ignoredBlockId.empty() && existing.id == ignoredBlockId) {
            continue;
        }
        const auto occupied = blockAddressInterval(existing);
        if (!occupied || intervalsOverlap(*candidate, *occupied)) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] std::optional<std::uint64_t>
availableBlockBase(const regmap::AddressSpace& page,
                   const regmap::RegisterBlock& block)
{
    const auto searchFrom =
        [&](std::uint64_t startingBase) -> std::optional<std::uint64_t> {
        regmap::RegisterBlock candidate = block;
        candidate.baseAddress = startingBase;
        for (std::size_t attempt = 0; attempt <= page.blocks.size(); ++attempt) {
            if (blockPlacementAvailable(page, candidate)) {
                return candidate.baseAddress;
            }
            const auto candidateInterval = blockAddressInterval(candidate);
            if (!candidateInterval) {
                return std::nullopt;
            }
            std::optional<std::uint64_t> nextBase;
            for (const auto& existing : page.blocks) {
                const auto occupied = blockAddressInterval(existing);
                if (!occupied) {
                    return std::nullopt;
                }
                if (intervalsOverlap(*candidateInterval, *occupied)) {
                    if (occupied->last ==
                        std::numeric_limits<std::uint64_t>::max()) {
                        return std::nullopt;
                    }
                    nextBase = std::max(
                        nextBase.value_or(0), occupied->last + 1);
                }
            }
            if (!nextBase || *nextBase <= candidate.baseAddress) {
                return std::nullopt;
            }
            candidate.baseAddress = *nextBase;
        }
        return std::nullopt;
    };

    if (const auto retainedBase = searchFrom(block.baseAddress)) {
        return retainedBase;
    }
    return block.baseAddress == 0 ? std::nullopt : searchFrom(0);
}

[[nodiscard]] std::optional<std::uint64_t>
fieldAbsoluteLsb(const std::vector<regmap::Field>& fields, std::string_view fieldId,
                 std::uint64_t parentLsb = 0)
{
    for (const auto& field : fields) {
        std::uint64_t absoluteLsb = 0;
        if (addOverflow(parentLsb, field.lsb, absoluteLsb)) {
            continue;
        }
        if (field.id == fieldId) {
            return absoluteLsb;
        }
        if (const auto nested = fieldAbsoluteLsb(field.members, fieldId, absoluteLsb)) {
            return nested;
        }
    }
    return std::nullopt;
}

[[nodiscard]] regmap::Register* findRegisterContainingField(regmap::Workspace& workspace,
                                                            std::string_view fieldId)
{
    for (auto& addressSpace : workspace.addressSpaces) {
        for (auto& block : addressSpace.blocks) {
            for (auto& reg : block.registers) {
                if (findFieldRecursive(reg.fields, fieldId) != nullptr) {
                    return &reg;
                }
            }
        }
    }
    return nullptr;
}

[[nodiscard]] const regmap::Register*
findRegisterContainingField(const regmap::Workspace& workspace, std::string_view fieldId)
{
    for (const auto& addressSpace : workspace.addressSpaces) {
        for (const auto& block : addressSpace.blocks) {
            for (const auto& reg : block.registers) {
                if (findFieldRecursive(reg.fields, fieldId) != nullptr) {
                    return &reg;
                }
            }
        }
    }
    return nullptr;
}

[[nodiscard]] std::string copiedObjectId(const regmap::Workspace& workspace,
                                         std::string_view prefix,
                                         std::set<regmap::ObjectId, std::less<>>& generatedIds)
{
    for (;;) {
        std::string candidate = regmap::makeStableObjectId(workspace, prefix);
        if (generatedIds.insert(candidate).second) {
            return candidate;
        }
    }
}

void prepareCopiedEnumValue(const regmap::Workspace& workspace, regmap::EnumValue& value,
                            std::set<regmap::ObjectId, std::less<>>& generatedIds)
{
    value.id = copiedObjectId(workspace, "enum", generatedIds);
    value.source = {};
    value.propertySources.clear();
}

void prepareCopiedField(const regmap::Workspace& workspace, regmap::Field& field,
                        std::set<regmap::ObjectId, std::less<>>& generatedIds)
{
    field.id = copiedObjectId(workspace, "field", generatedIds);
    field.source = {};
    field.propertySources.clear();
    for (auto& value : field.enumValues) {
        prepareCopiedEnumValue(workspace, value, generatedIds);
    }
    for (auto& member : field.members) {
        prepareCopiedField(workspace, member, generatedIds);
    }
}

void prepareCopiedRegister(const regmap::Workspace& workspace, regmap::Register& reg,
                           std::set<regmap::ObjectId, std::less<>>& generatedIds)
{
    reg.id = copiedObjectId(workspace, "reg", generatedIds);
    reg.source = {};
    reg.propertySources.clear();
    for (auto& value : reg.enumValues) {
        prepareCopiedEnumValue(workspace, value, generatedIds);
    }
    for (auto& field : reg.fields) {
        prepareCopiedField(workspace, field, generatedIds);
    }
}

void prepareCopiedBlock(const regmap::Workspace& workspace, regmap::RegisterBlock& block,
                        std::set<regmap::ObjectId, std::less<>>& generatedIds)
{
    block.id = copiedObjectId(workspace, "block", generatedIds);
    block.source = {};
    block.propertySources.clear();
    for (auto& reg : block.registers) {
        prepareCopiedRegister(workspace, reg, generatedIds);
    }
}

void prepareCopiedPage(const regmap::Workspace& workspace, regmap::AddressSpace& page,
                       std::set<regmap::ObjectId, std::less<>>& generatedIds)
{
    page.id = copiedObjectId(workspace, "space", generatedIds);
    page.source = {};
    page.propertySources.clear();
    for (auto& block : page.blocks) {
        prepareCopiedBlock(workspace, block, generatedIds);
    }
}

template <typename Exists>
[[nodiscard]] std::string uniqueCopiedName(std::string_view original, Exists&& exists)
{
    const std::string base = original.empty() ? std::string{"Untitled"} : std::string{original};
    for (std::size_t suffix = 1;; ++suffix) {
        std::string candidate = base + " Copy";
        if (suffix > 1) {
            candidate += " " + std::to_string(suffix);
        }
        if (!exists(candidate)) {
            return candidate;
        }
    }
}

template <typename Value>
[[nodiscard]] std::string
uniqueDefaultName(const std::vector<Value>& values, std::string_view base)
{
    std::string candidate(base);
    for (std::size_t suffix = 2;
         std::ranges::any_of(
             values, [&](const Value& value) { return value.name == candidate; });
         ++suffix) {
        candidate = std::string(base) + '_' + std::to_string(suffix);
    }
    return candidate;
}

[[nodiscard]] regmap::Field
makeDefaultRegisterField(const regmap::Workspace& workspace,
                         const regmap::Register& reg, std::uint32_t bit)
{
    regmap::Field field;
    field.id = regmap::makeStableObjectId(workspace, "field");
    field.name = uniqueDefaultName(reg.fields, "NEW_FIELD");
    field.msb = bit;
    field.lsb = bit;
    field.type = regmap::FieldType::bits;
    field.softwareAccess = reg.access;
    field.hardwareAccess = regmap::AccessMode::none;
    field.resetValue =
        reg.resetValue
            ? std::optional{reg.resetValue->slice(static_cast<std::size_t>(bit), 1)}
            : std::nullopt;
    field.writeSideEffect =
        reg.access == regmap::AccessMode::writeOnly ||
                reg.access == regmap::AccessMode::readWrite
            ? regmap::WriteSideEffect::write
            : regmap::WriteSideEffect::none;
    return field;
}

[[nodiscard]] std::size_t fieldTreeSize(const std::vector<regmap::Field>& fields)
{
    std::size_t result = fields.size();
    for (const auto& field : fields) {
        result += fieldTreeSize(field.members);
    }
    return result;
}

struct RegisterDeletionImpact {
    std::size_t fieldCount{0};
    std::size_t enumValueCount{0};
    std::size_t rangeBoundCount{0};
    std::size_t tagCount{0};
    std::size_t nonZeroValueCount{0};
    std::size_t descriptionCount{0};
};

void accumulateFieldDeletionImpact(const std::vector<regmap::Field>& fields,
                                   RegisterDeletionImpact& impact);

void accumulateFieldContentsDeletionImpact(const regmap::Field& field,
                                           RegisterDeletionImpact& impact)
{
    impact.enumValueCount += field.enumValues.size();
    impact.rangeBoundCount +=
        static_cast<std::size_t>(field.minimumValue.has_value()) +
        field.maximumValue.has_value();
    impact.nonZeroValueCount += static_cast<std::size_t>(
        field.resetValue.has_value() && !field.resetValue->isZero());
    impact.descriptionCount +=
        static_cast<std::size_t>(!field.description.empty());
    impact.descriptionCount += static_cast<std::size_t>(
        std::ranges::count_if(field.enumValues, [](const regmap::EnumValue& value) {
            return !value.description.empty();
        }));
    accumulateFieldDeletionImpact(field.members, impact);
}

void accumulateFieldDeletionImpact(const std::vector<regmap::Field>& fields,
                                   RegisterDeletionImpact& impact)
{
    for (const auto& field : fields) {
        ++impact.fieldCount;
        accumulateFieldContentsDeletionImpact(field, impact);
    }
}

void accumulateRegisterDeletionImpact(const regmap::Register& reg,
                                      RegisterDeletionImpact& impact)
{
    impact.enumValueCount += reg.enumValues.size();
    impact.rangeBoundCount +=
        static_cast<std::size_t>(reg.minimumValue.has_value()) +
        reg.maximumValue.has_value();
    impact.tagCount += reg.tags.size();
    impact.nonZeroValueCount +=
        static_cast<std::size_t>(
            reg.initialValue.has_value() && !reg.initialValue->isZero()) +
        static_cast<std::size_t>(
            reg.resetValue.has_value() && !reg.resetValue->isZero());
    impact.descriptionCount +=
        static_cast<std::size_t>(!reg.description.empty()) +
        static_cast<std::size_t>(
            std::ranges::count_if(reg.enumValues, [](const regmap::EnumValue& value) {
                return !value.description.empty();
            }));
    accumulateFieldDeletionImpact(reg.fields, impact);
}

void appendDeletionCount(QStringList& output, std::size_t count,
                         const QString& singular, const QString& plural)
{
    if (count == 0) {
        return;
    }
    output << (
        count == 1
            ? QStringLiteral("1 %1").arg(singular)
            : QStringLiteral("%1 %2").arg(count).arg(plural));
}

[[nodiscard]] QStringList
configuredDeletionItems(const RegisterDeletionImpact& impact)
{
    QStringList result;
    appendDeletionCount(result, impact.fieldCount, QStringLiteral("Field"),
                        QStringLiteral("Fields/Members"));
    appendDeletionCount(result, impact.enumValueCount,
                        QStringLiteral("Enum value"),
                        QStringLiteral("Enum values"));
    appendDeletionCount(result, impact.rangeBoundCount,
                        QStringLiteral("Range bound"),
                        QStringLiteral("Range bounds"));
    appendDeletionCount(result, impact.tagCount, QStringLiteral("tag"),
                        QStringLiteral("tags"));
    appendDeletionCount(result, impact.nonZeroValueCount,
                        QStringLiteral("non-zero Initial/Reset value"),
                        QStringLiteral("non-zero Initial/Reset values"));
    appendDeletionCount(result, impact.descriptionCount,
                        QStringLiteral("description"),
                        QStringLiteral("descriptions"));
    return result;
}

[[nodiscard]] std::optional<regmap::UnsignedValue>
effectiveFieldReset(const regmap::Field& field, const regmap::Register* owner)
{
    if (owner == nullptr || !owner->resetValue) {
        return std::nullopt;
    }
    const auto absoluteLsb = fieldAbsoluteLsb(owner->fields, field.id);
    if (!absoluteLsb ||
        *absoluteLsb > owner->width ||
        field.width() >
            static_cast<std::uint64_t>(owner->width) -
                *absoluteLsb) {
        return std::nullopt;
    }
    return owner->resetValue->slice(
        static_cast<std::size_t>(*absoluteLsb),
        static_cast<std::size_t>(field.width()));
}

[[nodiscard]] std::vector<regmap::EnumValue>
makeDefaultEnumValues(
    const regmap::Workspace& workspace,
    const std::vector<std::optional<regmap::UnsignedValue>>& referencedValues)
{
    std::vector<regmap::EnumValue> result;
    std::set<regmap::ObjectId, std::less<>> generatedIds;
    const auto append = [&](const regmap::UnsignedValue& value) {
        if (std::ranges::any_of(
                result, [&](const regmap::EnumValue& candidate) {
                    return candidate.value == value;
                })) {
            return;
        }
        regmap::EnumValue enumValue;
        enumValue.id = copiedObjectId(workspace, "enum", generatedIds);
        enumValue.name = uniqueDefaultName(result, "NEW_VALUE");
        enumValue.value = value;
        result.push_back(std::move(enumValue));
    };

    for (const auto& value : referencedValues) {
        if (value) {
            append(*value);
        }
    }
    if (result.empty()) {
        append(regmap::UnsignedValue(0));
    }
    return result;
}

[[nodiscard]] QString enumValuesCreatedText(std::size_t count)
{
    return count == 1
               ? QStringLiteral("NEW_VALUE created")
               : QStringLiteral("%1 Enum values created").arg(count);
}

template <typename Value>
[[nodiscard]] bool
isUniqueSiblingName(const std::vector<Value>& values, std::string_view objectId,
                    std::string_view name)
{
    return !name.empty() &&
           std::ranges::none_of(values, [&](const Value& value) {
               return value.id != objectId && value.name == name;
           });
}

[[nodiscard]] std::optional<std::uint32_t>
availableFieldLsb(const std::vector<regmap::Field>& fields,
                   std::uint64_t desiredWidth,
                   std::uint64_t containerWidth,
                   std::uint64_t startingLsb = 0)
{
    if (desiredWidth == 0 ||
        desiredWidth > containerWidth ||
        startingLsb >= containerWidth) {
        return std::nullopt;
    }

    std::vector<std::pair<std::uint64_t, std::uint64_t>> occupied;
    occupied.reserve(fields.size());
    for (const auto& field : fields) {
        if (field.msb < field.lsb || field.lsb >= containerWidth) {
            continue;
        }
        occupied.emplace_back(
            field.lsb,
            std::min<std::uint64_t>(field.msb, containerWidth - 1));
    }
    std::ranges::sort(occupied);

    std::uint64_t cursor = startingLsb;
    for (const auto& [first, last] : occupied) {
        if (last < cursor) {
            continue;
        }
        if (first > cursor && desiredWidth <= first - cursor) {
            return static_cast<std::uint32_t>(cursor);
        }
        if (last >= cursor) {
            cursor = last + 1;
            if (cursor >= containerWidth) {
                break;
            }
        }
    }
    if (cursor < containerWidth &&
        desiredWidth <= containerWidth - cursor &&
        cursor <= std::numeric_limits<std::uint32_t>::max()) {
        return static_cast<std::uint32_t>(cursor);
    }
    return std::nullopt;
}

[[nodiscard]] const std::vector<regmap::Field>*
fieldSiblings(const std::vector<regmap::Field>& fields, std::string_view fieldId)
{
    if (std::ranges::any_of(
            fields, [&](const regmap::Field& field) { return field.id == fieldId; })) {
        return &fields;
    }
    for (const auto& field : fields) {
        if (const auto* siblings = fieldSiblings(field.members, fieldId)) {
            return siblings;
        }
    }
    return nullptr;
}

[[nodiscard]] std::vector<regmap::Field>*
fieldSiblings(std::vector<regmap::Field>& fields, std::string_view fieldId)
{
    if (std::ranges::any_of(
            fields,
            [&](const regmap::Field& field) {
                return field.id == fieldId;
            })) {
        return &fields;
    }
    for (auto& field : fields) {
        if (auto* siblings =
                fieldSiblings(field.members, fieldId)) {
            return siblings;
        }
    }
    return nullptr;
}

[[nodiscard]] const std::vector<regmap::Field>*
fieldSiblings(const regmap::Workspace& workspace, std::string_view fieldId)
{
    for (const auto& page : workspace.addressSpaces) {
        for (const auto& block : page.blocks) {
            for (const auto& reg : block.registers) {
                if (const auto* siblings = fieldSiblings(reg.fields, fieldId)) {
                    return siblings;
                }
            }
        }
    }
    return nullptr;
}

[[nodiscard]] const regmap::Field*
parentFieldOf(const std::vector<regmap::Field>& fields, std::string_view fieldId)
{
    for (const auto& field : fields) {
        if (std::ranges::any_of(
                field.members,
                [&](const regmap::Field& member) { return member.id == fieldId; })) {
            return &field;
        }
        if (const auto* parent = parentFieldOf(field.members, fieldId)) {
            return parent;
        }
    }
    return nullptr;
}

[[nodiscard]] const regmap::Field*
parentFieldOf(const regmap::Workspace& workspace, std::string_view fieldId)
{
    for (const auto& page : workspace.addressSpaces) {
        for (const auto& block : page.blocks) {
            for (const auto& reg : block.registers) {
                if (const auto* parent = parentFieldOf(reg.fields, fieldId)) {
                    return parent;
                }
            }
        }
    }
    return nullptr;
}

[[nodiscard]] const std::vector<regmap::Register>*
registerSiblings(const regmap::Workspace& workspace, std::string_view registerId)
{
    for (const auto& page : workspace.addressSpaces) {
        for (const auto& block : page.blocks) {
            if (std::ranges::any_of(
                    block.registers,
                    [&](const regmap::Register& reg) { return reg.id == registerId; })) {
                return &block.registers;
            }
        }
    }
    return nullptr;
}

[[nodiscard]] const regmap::RegisterBlock*
registerBlockContaining(
    const regmap::Workspace& workspace,
    std::string_view registerId)
{
    for (const auto& page :
         workspace.addressSpaces) {
        for (const auto& block :
             page.blocks) {
            if (std::ranges::any_of(
                    block.registers,
                    [registerId](
                        const regmap::Register&
                            reg) {
                        return reg.id ==
                            registerId;
                    })) {
                return &block;
            }
        }
    }
    return nullptr;
}

[[nodiscard]] const std::vector<regmap::Register>*
sharedRegisterParent(
    const regmap::Workspace& workspace,
    const std::vector<std::string>& ids)
{
    if (ids.empty()) {
        return nullptr;
    }
    const auto* siblings =
        registerSiblings(
            workspace,
            ids.front());
    if (siblings == nullptr) {
        return nullptr;
    }
    const bool allPresent =
        std::ranges::all_of(
            ids,
            [siblings](
                const std::string& id) {
                return std::ranges::any_of(
                    *siblings,
                    [&id](
                        const regmap::Register&
                            reg) {
                        return reg.id == id;
                    });
            });
    return allPresent
        ? siblings
        : nullptr;
}

[[nodiscard]] const std::vector<regmap::Field>*
sharedFieldParent(
    const regmap::Workspace& workspace,
    const std::vector<std::string>& ids)
{
    if (ids.empty()) {
        return nullptr;
    }
    const auto* siblings =
        fieldSiblings(
            workspace,
            ids.front());
    if (siblings == nullptr) {
        return nullptr;
    }
    const bool allPresent =
        std::ranges::all_of(
            ids,
            [siblings](
                const std::string& id) {
                return std::ranges::any_of(
                    *siblings,
                    [&id](
                        const regmap::Field&
                            field) {
                        return field.id == id;
                    });
            });
    return allPresent
        ? siblings
        : nullptr;
}

[[nodiscard]] const std::vector<regmap::RegisterBlock>*
blockSiblings(const regmap::Workspace& workspace, std::string_view blockId)
{
    for (const auto& page : workspace.addressSpaces) {
        if (std::ranges::any_of(
                page.blocks,
                [&](const regmap::RegisterBlock& block) { return block.id == blockId; })) {
            return &page.blocks;
        }
    }
    return nullptr;
}

bool containsEditedField(const std::vector<regmap::Field>& fields, std::string_view id)
{
    for (const auto& field : fields) {
        if (field.id == id || std::ranges::any_of(field.enumValues,
                [id](const auto& value) { return value.id == id; })
            || containsEditedField(field.members, id)) return true;
    }
    return false;
}

std::string cellEditState(const regmap::Workspace& workspace, std::string_view id)
{
    for (const auto& page : workspace.addressSpaces) {
        for (const auto& block : page.blocks) {
            for (const auto& reg : block.registers) {
                if (reg.id != id && !std::ranges::any_of(reg.enumValues,
                        [id](const auto& value) { return value.id == id; })
                    && !containsEditedField(reg.fields, id)) continue;
                regmap::Workspace scope;
                scope.id = workspace.id;
                scope.addressSpaces.emplace_back();
                auto& scopedPage = scope.addressSpaces.back();
                scopedPage.id = page.id;
                scopedPage.blocks.emplace_back();
                scopedPage.blocks.back().id = block.id;
                scopedPage.blocks.back().registers.push_back(reg);
                return regmap::serializeWorkspaceState(scope, false);
            }
        }
    }
    return regmap::serializeWorkspaceState(workspace, false);
}

[[nodiscard]] bool isAddressLayoutDiagnostic(std::string_view code) noexcept
{
    return code == addressWidthDiagnosticCode ||
           code == addressRangeDiagnosticCode ||
           code == registerRangeDiagnosticCode ||
           code == addressOverlapDiagnosticCode ||
           code == blockOverlapDiagnosticCode;
}

[[nodiscard]] const regmap::AddressSpace*
addressSpaceContaining(const regmap::Workspace& workspace,
                       std::string_view objectId)
{
    for (const auto& page : workspace.addressSpaces) {
        if (page.id == objectId) {
            return &page;
        }
        for (const auto& block : page.blocks) {
            if (block.id == objectId ||
                std::ranges::any_of(
                    block.registers,
                    [objectId](const regmap::Register& reg) {
                        return reg.id == objectId;
                    })) {
                return &page;
            }
        }
    }
    return nullptr;
}

[[nodiscard]] std::vector<std::string>
addressLayoutIssues(const regmap::Workspace& workspace,
                    std::string_view targetId,
                    const std::vector<regmap::Diagnostic>* provided = nullptr)
{
    const auto* page = addressSpaceContaining(workspace, targetId);
    if (page == nullptr) {
        return {std::string{"missing-address-owner:"} + std::string{targetId}};
    }

    std::set<std::string, std::less<>> objectIds{page->id};
    for (const auto& block : page->blocks) {
        objectIds.insert(block.id);
        for (const auto& reg : block.registers) {
            objectIds.insert(reg.id);
        }
    }

    std::vector<std::string> issues;
    const auto owned = provided ? std::vector<regmap::Diagnostic>{} : regmap::validateWorkspace(workspace);
    for (const auto& diagnostic : provided ? *provided : owned) {
        if (!isAddressLayoutDiagnostic(diagnostic.code) ||
            !objectIds.contains(diagnostic.objectId)) {
            continue;
        }
        issues.push_back(
            diagnostic.code + '\n' + diagnostic.objectId + '\n' +
            diagnostic.message);
    }
    std::ranges::sort(issues);
    return issues;
}

[[nodiscard]] bool introducesNoNewIssues(
    const std::vector<std::string>& beforeIssues,
    const std::vector<std::string>& afterIssues)
{
    return std::includes(
        beforeIssues.begin(), beforeIssues.end(),
        afterIssues.begin(), afterIssues.end());
}

[[nodiscard]] std::vector<std::string>
validationIssueSignatures(const regmap::Workspace& workspace,
                          const std::vector<regmap::Diagnostic>* provided = nullptr)
{
    std::vector<std::string> issues;
    const auto owned = provided ? std::vector<regmap::Diagnostic>{} : regmap::validateWorkspace(workspace);
    for (const auto& diagnostic : provided ? *provided : owned) {
        issues.push_back(
            diagnostic.code + '\n' + diagnostic.objectId + '\n' +
            diagnostic.message);
    }
    std::ranges::sort(issues);
    return issues;
}

[[nodiscard]] bool workspaceEditDoesNotWorsen(
    const regmap::Workspace& before,
    const regmap::Workspace& after,
    const std::vector<regmap::Diagnostic>* beforeDiagnostics = nullptr,
    const std::vector<regmap::Diagnostic>* afterDiagnostics = nullptr)
{
    return introducesNoNewIssues(
        validationIssueSignatures(before, beforeDiagnostics),
        validationIssueSignatures(after, afterDiagnostics));
}

[[nodiscard]] bool addressEditDoesNotWorsen(
    const regmap::Workspace& before, const regmap::Workspace& after,
    std::string_view targetId,
    const std::vector<regmap::Diagnostic>* beforeDiagnostics = nullptr,
    const std::vector<regmap::Diagnostic>* afterDiagnostics = nullptr)
{
    const auto beforeIssues = addressLayoutIssues(before, targetId, beforeDiagnostics);
    const auto afterIssues = addressLayoutIssues(after, targetId, afterDiagnostics);
    return introducesNoNewIssues(beforeIssues, afterIssues);
}

[[nodiscard]] bool isFieldGeometryDiagnostic(std::string_view code) noexcept
{
    return code == fieldRangeDiagnosticCode ||
           code == fieldOverlapDiagnosticCode ||
           code == fieldTypeDiagnosticCode;
}

void collectFieldObjectIds(
    const std::vector<regmap::Field>& fields,
    std::set<std::string, std::less<>>& objectIds)
{
    for (const auto& field : fields) {
        objectIds.insert(field.id);
        collectFieldObjectIds(field.members, objectIds);
    }
}

[[nodiscard]] std::vector<std::string>
fieldGeometryIssues(const regmap::Workspace& workspace,
                    std::string_view fieldId,
                    const std::vector<regmap::Diagnostic>* provided = nullptr)
{
    const auto* reg = findRegisterContainingField(workspace, fieldId);
    if (reg == nullptr) {
        return {std::string{"missing-field-owner:"} + std::string{fieldId}};
    }

    std::set<std::string, std::less<>> objectIds;
    collectFieldObjectIds(reg->fields, objectIds);
    std::vector<std::string> issues;
    const auto owned = provided ? std::vector<regmap::Diagnostic>{} : regmap::validateWorkspace(workspace);
    for (const auto& diagnostic : provided ? *provided : owned) {
        if (!isFieldGeometryDiagnostic(diagnostic.code) ||
            !objectIds.contains(diagnostic.objectId)) {
            continue;
        }
        issues.push_back(
            diagnostic.code + '\n' + diagnostic.objectId + '\n' +
            diagnostic.message);
    }
    std::ranges::sort(issues);
    return issues;
}

[[nodiscard]] bool fieldGeometryEditDoesNotWorsen(
    const regmap::Workspace& before, const regmap::Workspace& after,
    std::string_view fieldId,
    const std::vector<regmap::Diagnostic>* beforeDiagnostics = nullptr,
    const std::vector<regmap::Diagnostic>* afterDiagnostics = nullptr)
{
    const auto beforeIssues = fieldGeometryIssues(before, fieldId, beforeDiagnostics);
    const auto afterIssues = fieldGeometryIssues(after, fieldId, afterDiagnostics);
    return introducesNoNewIssues(beforeIssues, afterIssues);
}

[[nodiscard]] std::vector<std::string>
numericRangeIssues(const regmap::Workspace& workspace,
                   std::string_view objectId,
                    const std::vector<regmap::Diagnostic>* provided = nullptr)
{
    std::vector<std::string> issues;
    const auto owned = provided ? std::vector<regmap::Diagnostic>{} : regmap::validateWorkspace(workspace);
    for (const auto& diagnostic : provided ? *provided : owned) {
        if (diagnostic.code != numericRangeDiagnosticCode ||
            diagnostic.objectId != objectId) {
            continue;
        }
        issues.push_back(
            diagnostic.code + '\n' + diagnostic.objectId + '\n' +
            diagnostic.message);
    }
    std::ranges::sort(issues);
    return issues;
}

[[nodiscard]] bool numericRangeEditDoesNotWorsen(
    const regmap::Workspace& before, const regmap::Workspace& after,
    std::string_view objectId,
    const std::vector<regmap::Diagnostic>* beforeDiagnostics = nullptr,
    const std::vector<regmap::Diagnostic>* afterDiagnostics = nullptr)
{
    const auto beforeIssues = numericRangeIssues(before, objectId, beforeDiagnostics);
    const auto afterIssues = numericRangeIssues(after, objectId, afterDiagnostics);
    return introducesNoNewIssues(beforeIssues, afterIssues);
}

[[nodiscard]] std::optional<std::size_t>
pagePosition(const regmap::Workspace& workspace, std::string_view pageId)
{
    for (std::size_t index = 0; index < workspace.addressSpaces.size(); ++index) {
        if (workspace.addressSpaces[index].id == pageId) {
            return index;
        }
    }
    return std::nullopt;
}

struct BlockPosition {
    std::size_t page{0};
    std::size_t block{0};
};

[[nodiscard]] std::optional<BlockPosition>
blockPosition(const regmap::Workspace& workspace, std::string_view blockId)
{
    for (std::size_t page = 0; page < workspace.addressSpaces.size(); ++page) {
        const auto& blocks = workspace.addressSpaces[page].blocks;
        for (std::size_t block = 0; block < blocks.size(); ++block) {
            if (blocks[block].id == blockId) {
                return BlockPosition{page, block};
            }
        }
    }
    return std::nullopt;
}

struct HierarchyPasteDestination {
    bool valid{false};
    QString description;
};

[[nodiscard]] HierarchyPasteDestination
hierarchyPasteDestination(
    const regmap::Workspace& workspace,
    std::string_view targetId,
    const QByteArray& kind)
{
    if (kind ==
        QByteArrayLiteral("page")) {
        if (targetId.empty() ||
            targetId == workspace.id) {
            return {
                true,
                QStringLiteral(
                    "at the end of Workspace %1")
                    .arg(
                        fromUtf8(
                            workspace.name))};
        }
        if (const auto page =
                pagePosition(
                    workspace,
                    targetId)) {
            return {
                true,
                QStringLiteral(
                    "after Page %1")
                    .arg(
                        fromUtf8(
                            workspace
                                .addressSpaces[
                                    *page]
                                .name))};
        }
        if (const auto block =
                blockPosition(
                    workspace,
                    targetId)) {
            const auto& parent =
                workspace.addressSpaces[
                    block->page];
            return {
                true,
                QStringLiteral(
                    "after Page %1 (the selected Block belongs to this Page)")
                    .arg(
                        fromUtf8(
                            parent.name))};
        }
        return {};
    }

    if (kind !=
        QByteArrayLiteral("block")) {
        return {};
    }
    if (const auto block =
            blockPosition(
                workspace,
                targetId)) {
        const auto& page =
            workspace.addressSpaces[
                block->page];
        const auto& selected =
            page.blocks[
                block->block];
        return {
            true,
            QStringLiteral(
                "after Block %1 in Page %2")
                .arg(
                    fromUtf8(
                        selected.name),
                    fromUtf8(
                        page.name))};
    }
    if (const auto page =
            pagePosition(
                workspace,
                targetId)) {
        return {
            true,
            QStringLiteral(
                "at the end of Page %1")
                .arg(
                    fromUtf8(
                        workspace
                            .addressSpaces[
                                *page]
                            .name))};
    }
    return {};
}

void refreshFieldResets(regmap::Field& field,
                        const std::optional<regmap::UnsignedValue>& registerReset,
                        std::uint64_t parentLsb)
{
    if (!registerReset) {
        field.resetValue.reset();
        for (auto& member : field.members) {
            refreshFieldResets(
                member, std::nullopt, 0);
        }
        return;
    }
    std::uint64_t absoluteLsb = 0;
    if (field.msb < field.lsb || addOverflow(parentLsb, field.lsb, absoluteLsb)) {
        field.resetValue.reset();
        for (auto& member : field.members) {
            refreshFieldResets(
                member, std::nullopt, 0);
        }
        return;
    }
    const std::size_t width = field.width();
    field.resetValue = registerReset->slice(
        static_cast<std::size_t>(absoluteLsb), width);
    for (auto& member : field.members) {
        refreshFieldResets(member, registerReset, absoluteLsb);
    }
}

void refreshRegisterFieldResets(regmap::Register& reg)
{
    for (auto& field : reg.fields) {
        refreshFieldResets(field, reg.resetValue, 0);
    }
}

[[nodiscard]] std::optional<regmap::UnsignedValue>
mergedRegisterReset(const regmap::Register& reg, std::string_view fieldId,
                    const regmap::UnsignedValue& fieldReset)
{
    if (!reg.resetValue) {
        return std::nullopt;
    }
    const auto* field = findFieldRecursive(reg.fields, fieldId);
    const auto absoluteLsb = fieldAbsoluteLsb(reg.fields, fieldId);
    if (field == nullptr || !absoluteLsb) {
        return std::nullopt;
    }
    return reg.resetValue->replacingSlice(
        static_cast<std::size_t>(*absoluteLsb),
        static_cast<std::size_t>(field->width()), fieldReset);
}

void assignFieldReset(regmap::Workspace& workspace, std::string_view fieldId,
                      const std::optional<regmap::UnsignedValue>& value)
{
    auto* reg = findRegisterContainingField(workspace, fieldId);
    if (reg == nullptr) {
        return;
    }
    if (value && reg->resetValue) {
        const auto merged = mergedRegisterReset(*reg, fieldId, *value);
        if (merged) {
            reg->resetValue = *merged;
            refreshRegisterFieldResets(*reg);
            return;
        }
    }
    refreshRegisterFieldResets(*reg);
}

[[nodiscard]] bool enumValueIsReferenced(const regmap::Workspace& workspace,
                                         const EnumOwnerContext& context,
                                         const regmap::UnsignedValue& value)
{
    if (context.registerOwner) {
        const auto* reg = regmap::findRegister(workspace, context.ownerId);
        return reg != nullptr &&
               ((reg->initialValue && *reg->initialValue == value) ||
                (reg->resetValue && *reg->resetValue == value));
    }

    const auto* field = regmap::findField(workspace, context.ownerId);
    if (field == nullptr) {
        return false;
    }
    const auto* reg = findRegisterContainingField(workspace, context.ownerId);
    if (reg == nullptr || !reg->resetValue) {
        return false;
    }
    const auto absoluteLsb = fieldAbsoluteLsb(reg->fields, context.ownerId);
    return absoluteLsb &&
           *absoluteLsb <= reg->width &&
           field->width() <=
               static_cast<std::uint64_t>(reg->width) -
                   *absoluteLsb &&
           reg->resetValue
                   ->slice(static_cast<std::size_t>(*absoluteLsb),
                           static_cast<std::size_t>(field->width())) ==
               value;
}

enum class EnumDeleteBlock {
    none,
    referencedValue,
    lastEnumerationValue,
};

[[nodiscard]] EnumDeleteBlock
enumDeleteBlock(const regmap::Workspace& workspace,
                const EnumOwnerContext& context,
                const regmap::EnumValue& value)
{
    if (context.ownerType == regmap::FieldType::enumeration &&
        context.values->size() == 1) {
        return EnumDeleteBlock::lastEnumerationValue;
    }
    const bool enumerationLike =
        context.ownerType == regmap::FieldType::enumeration ||
        context.ownerType == regmap::FieldType::boolean;
    if (!enumerationLike ||
        !enumValueIsReferenced(workspace, context, value.value)) {
        return EnumDeleteBlock::none;
    }
    const bool representedAfterDeletion =
        std::ranges::any_of(
            *context.values, [&](const regmap::EnumValue& candidate) {
                return candidate.id != value.id && candidate.value == value.value;
            });
    if (representedAfterDeletion ||
        (context.ownerType == regmap::FieldType::boolean &&
         context.values->size() == 1)) {
        return EnumDeleteBlock::none;
    }
    return EnumDeleteBlock::referencedValue;
}

[[nodiscard]] bool
resetMatchesFieldEnums(const std::vector<regmap::Field>& fields,
                       const regmap::UnsignedValue& reset,
                       std::uint64_t containerWidth,
                       std::uint64_t parentLsb = 0)
{
    for (const auto& field : fields) {
        if (field.msb < field.lsb || field.msb >= containerWidth) {
            continue;
        }
        std::uint64_t absoluteLsb = 0;
        if (addOverflow(parentLsb, field.lsb, absoluteLsb)) {
            continue;
        }
        const std::size_t width = static_cast<std::size_t>(field.width());
        const bool enumerationLike =
            field.type == regmap::FieldType::enumeration ||
            field.type == regmap::FieldType::boolean;
        if (enumerationLike && !field.enumValues.empty()) {
            const regmap::UnsignedValue fieldReset =
                reset.slice(static_cast<std::size_t>(absoluteLsb), width);
            if (std::ranges::none_of(
                    field.enumValues, [&](const regmap::EnumValue& enumValue) {
                        return enumValue.value == fieldReset;
                    })) {
                return false;
            }
        }
        if (!resetMatchesFieldEnums(field.members, reset, field.width(),
                                    absoluteLsb)) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] std::optional<QByteArray> serializeClipboardWorkspace(
    regmap::Workspace workspace)
{
    regmap::ProjectManifest manifest;
    manifest.workspaceId = workspace.id;
    manifest.workspaceName = workspace.name;
    const auto serialized =
        regmap::serializeProjectText(manifest, workspace);
    if (!serialized.text) {
        return std::nullopt;
    }
    return QByteArray(
        serialized.text->data(),
        static_cast<qsizetype>(
            serialized.text->size()));
}

[[nodiscard]] std::optional<QByteArray> serializeRegisterRangeClipboard(
    const std::vector<regmap::Register>& registers)
{
    if (registers.empty()) {
        return std::nullopt;
    }
    regmap::RegisterBlock block;
    block.id = "clipboard-block";
    block.name = "Clipboard Block";
    block.registers = registers;
    regmap::AddressSpace page;
    page.id = "clipboard-page";
    page.name = "Clipboard Page";
    page.addressWidth = 64;
    page.blocks.push_back(std::move(block));
    regmap::Workspace workspace;
    workspace.id = "clipboard-workspace";
    workspace.name =
        "Csrio Clipboard";
    workspace.addressSpaces.push_back(
        std::move(page));
    return serializeClipboardWorkspace(
        std::move(workspace));
}

[[nodiscard]] std::optional<QByteArray> serializeFieldRangeClipboard(
    const std::vector<regmap::Field>& fields)
{
    if (fields.empty()) {
        return std::nullopt;
    }
    regmap::Register reg;
    reg.id = "clipboard-register";
    reg.name = "Clipboard Register";
    reg.type = regmap::FieldType::structure;
    reg.fields = fields;
    reg.width = 1;
    for (const auto& field : fields) {
        if (field.msb <
            std::numeric_limits<std::uint32_t>::max()) {
            reg.width =
                std::max(reg.width, field.msb + 1U);
        }
    }
    regmap::RegisterBlock block;
    block.id = "clipboard-block";
    block.name = "Clipboard Block";
    block.registers.push_back(std::move(reg));
    regmap::AddressSpace page;
    page.id = "clipboard-page";
    page.name = "Clipboard Page";
    page.addressWidth = 64;
    page.blocks.push_back(std::move(block));
    regmap::Workspace workspace;
    workspace.id = "clipboard-workspace";
    workspace.name =
        "Csrio Clipboard";
    workspace.addressSpaces.push_back(
        std::move(page));
    return serializeClipboardWorkspace(
        std::move(workspace));
}

[[nodiscard]] std::optional<regmap::Workspace> loadClipboardWorkspace(
    const QMimeData* mimeData,
    const char* mimeType)
{
    if (mimeData == nullptr ||
        !mimeData->hasFormat(
            QString::fromLatin1(mimeType))) {
        return std::nullopt;
    }
    const QByteArray payload =
        mimeData->data(
            QString::fromLatin1(mimeType));
    const auto loaded =
        regmap::loadWorkspaceFromProjectText(
            std::string_view(
                payload.constData(),
                static_cast<std::size_t>(
                    payload.size())),
            std::filesystem::path(
                "Clipboard"));
    return loaded.workspace;
}

[[nodiscard]] std::optional<std::vector<regmap::Register>>
registerRangeFromClipboard(
    const QMimeData* mimeData)
{
    auto workspace =
        loadClipboardWorkspace(
            mimeData,
            registerRangeClipboardMimeType);
    if (!workspace ||
        workspace->addressSpaces.size() != 1 ||
        workspace->addressSpaces.front()
                .blocks.size() != 1 ||
        workspace->addressSpaces.front()
                .blocks.front()
                .registers.empty()) {
        return std::nullopt;
    }
    return std::move(
        workspace->addressSpaces.front()
            .blocks.front()
            .registers);
}

[[nodiscard]] std::optional<std::vector<regmap::Field>>
fieldRangeFromClipboard(
    const QMimeData* mimeData)
{
    auto workspace =
        loadClipboardWorkspace(
            mimeData,
            fieldRangeClipboardMimeType);
    if (!workspace ||
        workspace->addressSpaces.size() != 1 ||
        workspace->addressSpaces.front()
                .blocks.size() != 1 ||
        workspace->addressSpaces.front()
                .blocks.front()
                .registers.size() != 1 ||
        workspace->addressSpaces.front()
                .blocks.front()
                .registers.front()
                .fields.empty()) {
        return std::nullopt;
    }
    return std::move(
        workspace->addressSpaces.front()
            .blocks.front()
            .registers.front()
            .fields);
}

} // namespace

MainWindow::MainWindow(QWidget* parent, bool deskGridManaged)
    : QMainWindow(parent)
    , controller_(this)
    , deskGridManaged_(deskGridManaged)
{
    if (!deskGridManaged_) controller_.beginUntitled();
    setStatusBar(WorkbenchControls::statusBar(this));
    buildUi();
    buildActions();
    installWorkspaceHeader();
    connectSignals();
    buildWorkflowActions();
    refreshRangeClipboardState();
    resize(1500, 920);
    restoreUiState();
    uiStateRestoreComplete_ = true;
    updateResponsiveLayout();
    ensureSafeSplitterSizes();
    refreshProject();
    statusBar()->setSizeGripEnabled(false);
    if (controller_.isUntitled()) {
        QTimer::singleShot(0, this, [this] {
            if (controller_.isUntitled() && !QApplication::activeModalWidget()) registerView_->setFocus();
        });
        statusBar()->showMessage(QStringLiteral("Click + in the register table or press Insert to add the first register"));
    }
    setAcceptDrops(!deskGridManaged_);
    if (deskGridManaged_) {
        newProjectAction_->setEnabled(false);
        openProjectAction_->setEnabled(false);
        recentProjectsMenu_->setEnabled(false);
    }
}

void MainWindow::buildUi()
{
    const WorkbenchTheme::DensityMetrics& density =
        WorkbenchTheme::metrics();
    hierarchyModel_ = new QStandardItemModel(this);
    registerModel_ = new QStandardItemModel(this);
    fieldModel_ = new QStandardItemModel(this);
    enumModel_ = new QStandardItemModel(this);
    problemsModel_ = new QStandardItemModel(this);
    generatedModel_ = new QStandardItemModel(this);
    diffModel_ = new QStandardItemModel(this);
    searchCompletionModel_ = new QStandardItemModel(this);
    searchCompletionModel_->setObjectName(
        QStringLiteral("searchCompletionModel"));

    auto* hierarchyTree = new HierarchyTreeView(objectIdRole, this);
    WorkbenchControls::styleHierarchy(hierarchyTree);
    hierarchyView_ = hierarchyTree;
    hierarchyView_->setObjectName(QStringLiteral("hierarchyView"));
    hierarchyView_->setModel(hierarchyModel_);
    hierarchyView_->setHeaderHidden(true);
    hierarchyView_->setUniformRowHeights(true);
    hierarchyView_->setIndentation(20);
    hierarchyView_->setIconSize(QSize(17, 17));
    hierarchyView_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    hierarchyView_->header()->setStretchLastSection(false);
    hierarchyView_->header()->setSectionResizeMode(QHeaderView::Stretch);
    hierarchyView_->setEditTriggers(QAbstractItemView::DoubleClicked |
                                    QAbstractItemView::EditKeyPressed);
    hierarchyView_->setExpandsOnDoubleClick(false);
    hierarchyView_->setContextMenuPolicy(Qt::CustomContextMenu);
    hierarchyView_->setSelectionMode(QAbstractItemView::SingleSelection);
    hierarchyView_->setDragEnabled(true);
    hierarchyView_->setAcceptDrops(true);
    hierarchyView_->setDropIndicatorShown(true);
    hierarchyView_->setDragDropMode(QAbstractItemView::InternalMove);
    hierarchyView_->setDefaultDropAction(Qt::MoveAction);
    hierarchyView_->setDragDropOverwriteMode(false);
    hierarchyView_->setAutoExpandDelay(600);
    hierarchyTree->setDropHandler(
        [this](const std::string& sourceId, const std::string& targetId, int placement) {
            moveHierarchyObject(sourceId, targetId, placement);
        });
    auto* hierarchyInsertShortcut =
        new QShortcut(
            QKeySequence(Qt::Key_Insert),
            hierarchyView_);
    hierarchyInsertShortcut->setObjectName(
        QStringLiteral(
            "hierarchyInsertShortcut"));
    hierarchyInsertShortcut->setContext(
        Qt::WidgetShortcut);
    auto* hierarchyPanel = new QWidget(this);
    hierarchyPanel->setObjectName(QStringLiteral("hierarchyPanel"));
    hierarchyPanel->setMinimumWidth(220);
    hierarchyPanel->setSizePolicy(
        QSizePolicy::Ignored,
        QSizePolicy::Expanding);
    auto* hierarchyLayout = new QVBoxLayout(hierarchyPanel);
    hierarchyLayout->setContentsMargins(0, 0, 0, 0);
    hierarchyLayout->setSpacing(0);
    auto* hierarchyHeader = new QWidget(hierarchyPanel);
    hierarchyHeader->setObjectName(QStringLiteral("hierarchyHeaderBar"));
    auto* hierarchyHeaderLayout = new QHBoxLayout(hierarchyHeader);
    hierarchyHeaderLayout->setContentsMargins(
        density.panelHeaderHorizontalPadding,
        density.panelHeaderVerticalPadding,
        density.panelHeaderHorizontalPadding,
        density.panelHeaderVerticalPadding);
    hierarchyHeaderLayout->setSpacing(density.baseSpacing);
    auto* hierarchyTitle =
        WorkbenchControls::label(QStringLiteral("Workspace"), hierarchyHeader);
    hierarchyTitle->setObjectName(QStringLiteral("hierarchyTitle"));
    hierarchyTitle->setToolTip(QStringLiteral("Workspace / Pages / Blocks"));
    hierarchyAddButton_ = new QPushButton(QStringLiteral("+ Page"), hierarchyTree->viewport());
    hierarchyAddButton_->setObjectName(QStringLiteral("hierarchyAddButton"));
    hierarchyAddButton_->setFlat(true);
    hierarchyAddButton_->setFocusPolicy(Qt::TabFocus);
    hierarchyAddButton_->setEnabled(false);
    hierarchyTree->setRowAction(hierarchyAddButton_);
    favoriteToggleButton_ = WorkbenchControls::toolButton(hierarchyHeader);
    favoriteToggleButton_->setObjectName(QStringLiteral("favoriteToggleButton"));
    favoriteToggleButton_->setText(QStringLiteral("\u2606"));
    favoriteToggleButton_->setEnabled(false);
    favoriteToggleButton_->setToolTip(QStringLiteral("Add the active Page, Block, or Register to Favorites"));
    quickNavigationButton_ = WorkbenchControls::toolButton(hierarchyHeader);
    quickNavigationButton_->setObjectName(QStringLiteral("quickNavigationButton"));
    quickNavigationButton_->setText(QStringLiteral("Navigate"));
    quickNavigationButton_->setToolTip(
        QStringLiteral(
            "Open Favorites and recent objects (Ctrl+K)"));
    quickNavigationButton_->setPopupMode(QToolButton::InstantPopup);
    quickNavigationButton_->setEnabled(false);
    quickNavigationMenu_ = WorkbenchControls::menu(quickNavigationButton_);
    quickNavigationMenu_->setObjectName(QStringLiteral("quickNavigationMenu"));
    quickNavigationButton_->setMenu(quickNavigationMenu_);
    auto* quickNavigationShortcut =
        new QShortcut(
            QKeySequence(QStringLiteral("Ctrl+K")),
            this);
    quickNavigationShortcut->setObjectName(
        QStringLiteral("quickNavigationShortcut"));
    connect(
        quickNavigationShortcut,
        &QShortcut::activated,
        quickNavigationButton_,
        [this] {
            if (quickNavigationButton_->isEnabled()) {
                quickNavigationButton_->showMenu();
            }
        });
    hierarchyHeaderLayout->addWidget(hierarchyTitle, 1);
    hierarchyHeaderLayout->addWidget(favoriteToggleButton_);
    hierarchyHeaderLayout->addWidget(quickNavigationButton_);
    hierarchyLayout->addWidget(hierarchyHeader);
    hierarchyLayout->addWidget(hierarchyView_, 1);
    connect(
        hierarchyInsertShortcut,
        &QShortcut::activated,
        hierarchyAddButton_,
        &QPushButton::click);

    auto* registerTable = new RegisterTableView(this);
    registerView_ = registerTable;
    registerView_->setObjectName(QStringLiteral("registerView"));
    registerView_->setModel(registerModel_);
    regmap::ui::configureDataTable(registerView_);
    regmap::ui::configureRowSelectionGutter(registerView_);
    registerView_->setItemDelegate(
        new WorkbenchItemDelegate(
            registerView_));
    registerTable
        ->setSelectionExclusionPredicate(
            [this](
                const QModelIndex& index) {
                return index
                    .data(addRowRole)
                    .toBool();
            });
    registerView_->setAccessibleName(
        QStringLiteral("Register table"));
    registerView_->setAccessibleDescription(
        QStringLiteral(
            "Single-click selects cells. Double-click edits editable values. Press Insert anywhere in this table, or activate the final plus row, to add a Register."));
    registerView_->setItemDelegateForColumn(
        registerFieldsColumn,
        new FieldsButtonDelegate(openFieldsRole, fieldsOpenRole, registerView_));
    registerView_->setItemDelegateForColumn(
        registerTypeColumn,
        new TypeItemDelegate(
            registerValueTypeChoices(),
            registerView_));
    registerView_->setItemDelegateForColumn(
        registerOffsetColumn,
        new GuidedLineEditDelegate(
            QStringLiteral("registerOffsetEditor"),
            QStringLiteral("0x0 or 0"),
            QStringLiteral(
                "Byte Offset: enter decimal or 0x-prefixed hexadecimal."),
            registerView_));
    registerView_->setItemDelegateForColumn(
        registerWidthColumn,
        new GuidedLineEditDelegate(
            QStringLiteral("registerWidthEditor"),
            QStringLiteral("32"),
            QStringLiteral(
                "Register width in bits: enter 1 to 32. Every Register occupies one 4-byte address slot."),
            registerView_));
    registerView_->setItemDelegateForColumn(
        registerInitialColumn,
        new GuidedLineEditDelegate(
            QStringLiteral("registerInitialEditor"),
            QStringLiteral("0x0 or blank"),
            QStringLiteral(
                "Initial Value: enter decimal or 0x-prefixed hexadecimal fitting Width; clear to unset."),
            registerView_));
    registerView_->setItemDelegateForColumn(
        registerResetColumn,
        new GuidedLineEditDelegate(
            QStringLiteral("registerResetEditor"),
            QStringLiteral("0x0 or blank"),
            QStringLiteral(
                "Reset Value: enter decimal or 0x-prefixed hexadecimal fitting Width; clear to unset."),
            registerView_));
    registerView_->setMinimumHeight(104);
    registerView_->setEditTriggers(
        QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
    registerView_->setContextMenuPolicy(Qt::CustomContextMenu);
    registerView_->setItemDelegateForColumn(
        registerRangeColumn,
        new GuidedLineEditDelegate(
            QStringLiteral("registerRangeEditor"),
            QStringLiteral("minimum .. maximum"),
            QStringLiteral(
                "Examples: 0 .. 255, -128 .. 127, or 0 .."),
            registerView_));
    registerTable->setBoundaryPredicate([this](int row) { return canInsertRegisterAt(row); });
    registerTable->setInsertHandler([this](int row) { insertRegisterAt(row); });
    registerTable->setRowMoveHandler(
        objectIdRole,
        fixedAddressRole,
        [this](
            const std::vector<std::string>& ids,
            int row,
            const std::vector<std::string>&
                omittedFixedIds) {
            moveRegisters(
                ids,
                row,
                omittedFixedIds);
        });
    registerTable->setCellActionPredicate(
        [this](const QModelIndex& index) { return index.data(openFieldsRole).toBool(); });
    registerTable->setCellActionHandler(
        [this](const QModelIndex& index) { openFieldsAt(index); });
    registerTable->setKeyboardActionPredicate(
        [this](const QModelIndex& index) {
            if (!index.isValid()) {
                return false;
            }
            if (index.data(addRowRole).toBool()) {
                return index.column() ==
                       registerNameColumn;
            }
            if (
                index.data(objectIdRole).toString().isEmpty()) {
                return false;
            }
            return index.data(openFieldsRole).toBool() ||
                   index.column() == registerTagsColumn ||
                   index.column() == registerAccessColumn ||
                   index.column() == registerLocationColumn;
        });
    registerTable->setKeyboardActionHandler(
        [this](const QModelIndex& index) {
            if (index.data(addRowRole).toBool()) {
                addRegister();
            } else if (index.data(openFieldsRole).toBool()) {
                openFieldsAt(index);
            } else if (index.column() == registerTagsColumn) {
                editRegisterTags(index);
            } else if (index.column() == registerAccessColumn) {
                editRegisterAccess(index);
            } else if (
                index.column() ==
                registerLocationColumn) {
                openRegisterLocationAt(
                    index);
            }
        });
    auto* registerInsertShortcut =
        new QShortcut(
            QKeySequence(Qt::Key_Insert),
            registerView_);
    registerInsertShortcut->setObjectName(
        QStringLiteral(
            "registerInsertShortcut"));
    registerInsertShortcut->setContext(
        Qt::WidgetShortcut);
    connect(
        registerInsertShortcut,
        &QShortcut::activated,
        this,
        [this] {
            addRegister();
        });

    pageContextLabel_ = WorkbenchControls::label(QStringLiteral("Page: —"), this);
    pageContextLabel_->setObjectName(QStringLiteral("contextTitle"));
    pageBaseEdit_ = WorkbenchControls::lineEdit(this);
    pageBaseEdit_->setObjectName(QStringLiteral("pageBaseEdit"));
    pageBaseEdit_->setPlaceholderText(QStringLiteral("0x00000000"));
    pageBaseEdit_->setAccessibleName(QStringLiteral("Page base address"));
    pageBaseEdit_->setToolTip(
        QStringLiteral(
            "Absolute base address of this Page. Enter a 64-bit unsigned decimal value or 0x-prefixed hexadecimal."));
    pageBaseEdit_->setMaximumWidth(120);
    pageBaseEdit_->setMinimumWidth(110);
    pageWidthEdit_ = WorkbenchControls::lineEdit(this);
    pageWidthEdit_->setObjectName(QStringLiteral("pageWidthEdit"));
    pageWidthEdit_->setPlaceholderText(QStringLiteral("32"));
    pageWidthEdit_->setAccessibleName(QStringLiteral("Page address width in bits"));
    pageWidthEdit_->setToolTip(
        QStringLiteral(
            "Address width in bits for this Page. Enter a decimal value from 1 to 64."));
    pageWidthEdit_->setMaximumWidth(90);
    pageWidthEdit_->setMinimumWidth(40);
    pageDescriptionEdit_ = WorkbenchControls::lineEdit(this);
    pageDescriptionEdit_->setObjectName(QStringLiteral("pageDescriptionEdit"));
    pageDescriptionEdit_->setPlaceholderText(QStringLiteral("Optional page description"));
    pageDescriptionEdit_->setAccessibleName(QStringLiteral("Page description"));
    pageDescriptionEdit_->setMinimumWidth(170);

    blockContextLabel_ = WorkbenchControls::label(QStringLiteral("Block: —"), this);
    blockContextLabel_->setObjectName(QStringLiteral("contextTitle"));
    blockBaseEdit_ = WorkbenchControls::lineEdit(this);
    blockBaseEdit_->setObjectName(QStringLiteral("blockBaseEdit"));
    blockBaseEdit_->setPlaceholderText(QStringLiteral("0x0000"));
    blockBaseEdit_->setAccessibleName(QStringLiteral("Block base offset"));
    blockBaseEdit_->setToolTip(
        QStringLiteral(
            "Base offset of this Block relative to its Page. Enter a 64-bit unsigned decimal value or 0x-prefixed hexadecimal."));
    blockBaseEdit_->setMaximumWidth(120);
    blockBaseEdit_->setMinimumWidth(80);
    blockSizeEdit_ = WorkbenchControls::lineEdit(this);
    blockSizeEdit_->setObjectName(QStringLiteral("blockSizeEdit"));
    blockSizeEdit_->setPlaceholderText(QStringLiteral("0x1000"));
    blockSizeEdit_->setAccessibleName(QStringLiteral("Block size in bytes"));
    blockSizeEdit_->setToolTip(
        QStringLiteral(
            "Reserved address span of this Block in bytes. Enter a positive decimal value or 0x-prefixed hexadecimal; clear to leave the size unspecified."));
    blockSizeEdit_->setMaximumWidth(120);
    blockSizeEdit_->setMinimumWidth(80);
    blockDescriptionEdit_ = WorkbenchControls::lineEdit(this);
    blockDescriptionEdit_->setObjectName(QStringLiteral("blockDescriptionEdit"));
    blockDescriptionEdit_->setPlaceholderText(QStringLiteral("Optional block description"));
    blockDescriptionEdit_->setAccessibleName(QStringLiteral("Block description"));
    blockDescriptionEdit_->setMinimumWidth(170);

    tagFilter_ = WorkbenchControls::comboBox(this);
    tagFilter_->setObjectName(QStringLiteral("tagFilter"));
    tagFilter_->setAccessibleName(
        QStringLiteral(
            "Filter Registers by Tag"));
    tagFilter_->setEditable(true);
    tagFilter_->setInsertPolicy(
        QComboBox::NoInsert);
    tagFilter_->setMaxVisibleItems(12);
    tagFilter_->setMinimumContentsLength(10);
    tagFilter_->setMaximumWidth(190);
    tagFilter_->addItem(QStringLiteral("All tags"));
    if (auto* editor =
            tagFilter_->lineEdit()) {
        // Filtering requires Enter or an explicit candidate selection. Qt's
        // editable combo otherwise selects an exact match on focus loss.
        QObject::disconnect(editor, &QLineEdit::editingFinished, tagFilter_, nullptr);
        editor->setObjectName(
            QStringLiteral(
                "tagFilterSearch"));
        editor->setClearButtonEnabled(false);
        clearTagFilterAction_ = editor->addAction(style()->standardIcon(QStyle::SP_DialogCloseButton), QLineEdit::TrailingPosition);
        clearTagFilterAction_->setObjectName(QStringLiteral("clearTagFilterAction"));
        clearTagFilterAction_->setText(QStringLiteral("Clear tag filter"));
        clearTagFilterAction_->setToolTip(clearTagFilterAction_->text());
        clearTagFilterAction_->setVisible(false);
        connect(clearTagFilterAction_, &QAction::triggered, this, [this] { applyTagFilterSelection(0); });
        editor->setPlaceholderText(QStringLiteral("Search tags"));
        editor->setToolTip(
            QStringLiteral(
                "Type to filter existing Tags. Press Enter or click an exact candidate to apply it; Escape keeps the current filter."));
        editor->installEventFilter(this);
    }
    tagFilterCompleter_ =
        tagFilter_->completer();
    if (tagFilterCompleter_ != nullptr) {
        tagFilterCompleter_->setObjectName(
            QStringLiteral(
                "tagFilterCompleter"));
        tagFilterCompleter_->setCaseSensitivity(
            Qt::CaseInsensitive);
        tagFilterCompleter_->setFilterMode(
            Qt::MatchContains);
        tagFilterCompleter_->setCompletionMode(
            QCompleter::PopupCompletion);
        tagFilterCompleter_->setMaxVisibleItems(
            12);
        if (tagFilterCompleter_->popup() !=
                nullptr) {
            tagFilterCompleter_->popup()
                ->setObjectName(
                    QStringLiteral(
                        "tagFilterResultsPopup"));
            tagFilterCompleter_->popup()
                ->installEventFilter(this);
            tagFilterCompleter_->popup()
                ->viewport()
                ->installEventFilter(this);
        }
    }
    auto* registerPanel = new QWidget(this);
    registerPanel->setMinimumHeight(140);
    QSizePolicy registerPanelPolicy =
        registerPanel->sizePolicy();
    registerPanelPolicy.setHorizontalPolicy(
        QSizePolicy::Ignored);
    registerPanelPolicy.setVerticalPolicy(
        QSizePolicy::Ignored);
    registerPanel->setSizePolicy(
        registerPanelPolicy);
    auto* registerLayout = new QVBoxLayout(registerPanel);
    registerLayout->setContentsMargins(0, 0, 0, 0);
    registerLayout->setSpacing(density.baseSpacing * 2);
    auto* contextBar = new QWidget(registerPanel);
    contextBar->setObjectName(QStringLiteral("registerContextBar"));
    auto* contextLayout = new QVBoxLayout(contextBar);
    contextLayout->setContentsMargins(
        density.panelHeaderHorizontalPadding,
        density.panelHeaderVerticalPadding,
        density.panelHeaderHorizontalPadding,
        density.panelHeaderVerticalPadding);
    contextLayout->setSpacing(density.baseSpacing);

    auto* pageRow = new QHBoxLayout;
    pageRow->setContentsMargins(0, 0, 0, 0);
    pageRow->addWidget(pageContextLabel_);
    auto* baseCaption = WorkbenchControls::label(QStringLiteral("Base"), contextBar);
    baseCaption->setToolTip(QStringLiteral("Page base address"));
    pageRow->addWidget(baseCaption);
    pageRow->addWidget(pageBaseEdit_);
    auto* widthCaption = WorkbenchControls::label(QStringLiteral("Bits"), contextBar);
    widthCaption->setToolTip(QStringLiteral("Page address width in bits"));
    pageRow->addWidget(widthCaption);
    pageRow->addWidget(pageWidthEdit_);
    pageDescriptionLabel_ =
        WorkbenchControls::label(
            QStringLiteral("Description"),
            contextBar);
    pageRow->addWidget(
        pageDescriptionLabel_);
    pageRow->addWidget(pageDescriptionEdit_, 1);
    contextLayout->addLayout(pageRow);

    auto* blockRow = new QHBoxLayout;
    blockRow->setContentsMargins(0, 0, 0, 0);
    blockRow->addWidget(blockContextLabel_);
    auto* offsetCaption = WorkbenchControls::label(QStringLiteral("Offset"), contextBar);
    offsetCaption->setToolTip(QStringLiteral("Block base offset"));
    blockRow->addWidget(offsetCaption);
    blockRow->addWidget(blockBaseEdit_);
    auto* sizeCaption = WorkbenchControls::label(QStringLiteral("Bytes"), contextBar);
    sizeCaption->setToolTip(QStringLiteral("Block size in bytes"));
    blockRow->addWidget(sizeCaption);
    blockRow->addWidget(blockSizeEdit_);
    blockDescriptionLabel_ =
        WorkbenchControls::label(
            QStringLiteral("Description"),
            contextBar);
    blockRow->addWidget(
        blockDescriptionLabel_);
    blockRow->addWidget(blockDescriptionEdit_, 1);
    auto* tagLabel = WorkbenchControls::label(QStringLiteral("Filter by tag"), contextBar);
    tagLabel->setBuddy(tagFilter_);
    blockRow->addWidget(tagLabel);
    blockRow->addWidget(tagFilter_);
    contextLayout->addLayout(blockRow);

    registerFeedbackBar_ =
        new QWidget(registerPanel);
    registerFeedbackBar_->setObjectName(
        QStringLiteral("registerFeedbackBar"));
    auto* registerFeedbackLayout =
        new QHBoxLayout(registerFeedbackBar_);
    registerFeedbackLayout->setContentsMargins(
        density.panelHeaderHorizontalPadding,
        density.panelHeaderVerticalPadding,
        density.panelHeaderHorizontalPadding,
        density.panelHeaderVerticalPadding);
    registerFeedbackLayout->setSpacing(density.baseSpacing * 2);
    registerFeedbackLabel_ =
        WorkbenchControls::label(registerFeedbackBar_);
    registerFeedbackLabel_->setObjectName(
        QStringLiteral("registerFeedbackLabel"));
    registerFeedbackLabel_->setWordWrap(true);
    registerFeedbackLabel_->setTextInteractionFlags(
        Qt::TextSelectableByMouse);
    auto* dismissRegisterFeedback =
        WorkbenchControls::toolButton(registerFeedbackBar_);
    dismissRegisterFeedback->setText(
        QStringLiteral("Close"));
    dismissRegisterFeedback->setToolTip(
        QStringLiteral("Dismiss this operation message"));
    registerFeedbackLayout->addWidget(
        registerFeedbackLabel_, 1);
    registerFeedbackLayout->addWidget(
        dismissRegisterFeedback);
    connect(
        dismissRegisterFeedback,
        &QToolButton::clicked,
        registerFeedbackBar_,
        &QWidget::hide);
    registerFeedbackBar_->setVisible(false);

    registerLayout->addWidget(contextBar);
    registerLayout->addWidget(registerFeedbackBar_);
    registerLayout->addWidget(registerView_, 1);

    auto* fieldTable =
        new UsableCellTableView(this);
    fieldView_ = fieldTable;
    fieldView_->setObjectName(QStringLiteral("fieldView"));
    fieldView_->setModel(fieldModel_);
    regmap::ui::configureDataTable(fieldView_);
    fieldView_->setMinimumHeight(104);
    regmap::ui::configureRowSelectionGutter(fieldView_);
    fieldView_->setItemDelegate(
        new WorkbenchItemDelegate(
            fieldView_));
    fieldView_->setItemDelegateForColumn(
        fieldNameColumn,
        new FieldHierarchyDelegate(
            fieldDepthRole, fieldView_));
    fieldTable
        ->setSelectionExclusionPredicate(
            [this](
                const QModelIndex& index) {
                return index
                    .data(addRowRole)
                    .toBool();
            });
    fieldView_->setAccessibleName(
        QStringLiteral("Field table"));
    fieldView_->setAccessibleDescription(
        QStringLiteral(
            "Single-click selects cells. Double-click edits editable values. Press Insert to add a Field. Press Alt+Left or Alt+Right to move the current Field one local bit toward MSB or LSB."));
    fieldView_->setItemDelegateForColumn(
        fieldSoftwareAccessColumn, new AccessItemDelegate(fieldView_));
    fieldView_->setItemDelegateForColumn(
        fieldHardwareAccessColumn, new AccessItemDelegate(fieldView_));
    fieldView_->setItemDelegateForColumn(
        fieldTypeColumn,
        new TypeItemDelegate(
            valueTypeChoices(), fieldView_));
    fieldView_->setItemDelegateForColumn(
        fieldMsbColumn,
        new GuidedLineEditDelegate(
            QStringLiteral("fieldMsbEditor"),
            QStringLiteral("bit index"),
            QStringLiteral(
                "MSB: enter an upper bit index at or above LSB and within the Register width."),
            fieldView_));
    fieldView_->setItemDelegateForColumn(
        fieldWidthColumn,
        new GuidedLineEditDelegate(
            QStringLiteral("fieldWidthEditor"),
            QStringLiteral("1"),
            QStringLiteral(
                "Width / Bits: enter a positive bit count. LSB stays fixed and MSB is recalculated."),
            fieldView_));
    fieldView_->setEditTriggers(
        QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
    fieldView_->setContextMenuPolicy(Qt::CustomContextMenu);
    fieldView_->setItemDelegateForColumn(
        fieldMinimumColumn,
        new GuidedLineEditDelegate(
            QStringLiteral("fieldMinimumEditor"),
            QStringLiteral("minimum"),
            QStringLiteral(
                "Minimum value for an intN or uintN Field"),
            fieldView_));
    fieldView_->setItemDelegateForColumn(
        fieldMaximumColumn,
        new GuidedLineEditDelegate(
            QStringLiteral("fieldMaximumEditor"),
            QStringLiteral("maximum"),
            QStringLiteral(
                "Maximum value for an intN or uintN Field"),
            fieldView_));
    fieldTable->setKeyboardActionPredicate(
        [](const QModelIndex& index) {
            return index.isValid() &&
                   index.data(addRowRole).toBool() &&
                   index.column() ==
                       fieldNameColumn;
        });
    fieldTable->setKeyboardActionHandler(
        [this](const QModelIndex&) {
            addField();
        });
    auto* fieldInsertShortcut =
        new QShortcut(
            QKeySequence(Qt::Key_Insert),
            fieldView_);
    fieldInsertShortcut->setObjectName(
        QStringLiteral(
            "fieldInsertShortcut"));
    fieldInsertShortcut->setContext(
        Qt::WidgetShortcut);
    connect(
        fieldInsertShortcut,
        &QShortcut::activated,
        this,
        [this] {
            addField();
        });

    bitfieldView_ = new BitfieldView(this);
    bitfieldView_->setObjectName(QStringLiteral("bitfieldView"));
    bitfieldView_->setFocusPolicy(
        Qt::StrongFocus);
    bitfieldView_->setAccessibleDescription(
        QStringLiteral(
            "Click a Field or use Left/Right and Home/End to select it. Drag to move it, or use Alt+Left and Alt+Right for one-bit movement."));
    bitfieldView_->setToolTip(
        QStringLiteral(
            "Click or use Left/Right and Home/End to select; drag to move; Alt+Left moves one bit toward MSB and Alt+Right moves one bit toward LSB."));
    const auto addFieldMoveShortcut =
        [this](
            QWidget* parent,
            const QString& objectName,
            const QString& sequence,
            int delta) {
            auto* shortcut =
                new QShortcut(
                    QKeySequence(sequence),
                    parent);
            shortcut->setObjectName(
                objectName);
            shortcut->setContext(
                Qt::WidgetShortcut);
            connect(
                shortcut,
                &QShortcut::activated,
                this,
                [this, delta] {
                    moveSelectedFieldBy(
                        delta);
                });
        };
    addFieldMoveShortcut(
        fieldView_,
        QStringLiteral(
            "fieldMoveTowardMsbShortcut"),
        QStringLiteral(
            "Alt+Left"),
        1);
    addFieldMoveShortcut(
        fieldView_,
        QStringLiteral(
            "fieldMoveTowardLsbShortcut"),
        QStringLiteral(
            "Alt+Right"),
        -1);
    addFieldMoveShortcut(
        bitfieldView_,
        QStringLiteral(
            "bitfieldMoveTowardMsbShortcut"),
        QStringLiteral(
            "Alt+Left"),
        1);
    addFieldMoveShortcut(
        bitfieldView_,
        QStringLiteral(
            "bitfieldMoveTowardLsbShortcut"),
        QStringLiteral(
            "Alt+Right"),
        -1);
    fieldPanel_ = new QWidget(this);
    fieldPanel_->setObjectName(QStringLiteral("fieldPanel"));
    QSizePolicy fieldPanelPolicy =
        fieldPanel_->sizePolicy();
    fieldPanelPolicy.setHorizontalPolicy(
        QSizePolicy::Ignored);
    fieldPanelPolicy.setVerticalPolicy(
        QSizePolicy::Ignored);
    fieldPanel_->setSizePolicy(
        fieldPanelPolicy);
    auto* fieldPanel = fieldPanel_;
    auto* fieldLayout = new QVBoxLayout(fieldPanel);
    fieldLayout->setContentsMargins(0, 0, 0, 0);
    fieldLayout->setSpacing(density.baseSpacing * 2);
    fieldHeaderBar_ = new QWidget(fieldPanel);
    fieldHeaderBar_->setObjectName(QStringLiteral("fieldHeaderBar"));
    auto* fieldHeaderLayout = new QHBoxLayout(fieldHeaderBar_);
    fieldHeaderLayout->setContentsMargins(
        density.panelHeaderHorizontalPadding,
        density.panelHeaderVerticalPadding,
        density.panelHeaderHorizontalPadding,
        density.panelHeaderVerticalPadding);
    fieldHeaderLayout->setSpacing(density.baseSpacing * 2);
    fieldContextLabel_ = WorkbenchControls::label(QStringLiteral("Fields"), fieldHeaderBar_);
    fieldContextLabel_->setObjectName(QStringLiteral("fieldContextLabel"));
    selectedFieldSummaryLabel_ =
        WorkbenchControls::label(fieldHeaderBar_);
    selectedFieldSummaryLabel_->setObjectName(
        QStringLiteral(
            "selectedFieldSummaryLabel"));
    selectedFieldSummaryLabel_->setAccessibleName(
        QStringLiteral(
            "Selected Field summary"));
    selectedFieldSummaryLabel_->setTextInteractionFlags(
        Qt::TextSelectableByMouse);
    selectedFieldSummaryLabel_->setSizePolicy(
        QSizePolicy::Ignored,
        QSizePolicy::Preferred);
    selectedFieldSummaryLabel_->setVisible(false);
    fieldSelectionLabel_ = WorkbenchControls::label(fieldHeaderBar_);
    fieldSelectionLabel_->setObjectName(
        QStringLiteral("fieldSelectionLabel"));
    fieldSelectionLabel_->setVisible(false);
    fieldBatchEditButton_ =
        WorkbenchControls::toolButton(
            fieldHeaderBar_);
    fieldBatchEditButton_->setObjectName(
        QStringLiteral(
            "fieldBatchEditButton"));
    fieldBatchEditButton_->setText(
        QStringLiteral(
            "Batch Edit"));
    fieldBatchEditButton_->setToolTip(
        QStringLiteral(
            "Edit shared properties of all selected Field rows (Ctrl+Shift+E)"));
    fieldBatchEditButton_->setAccessibleName(
        QStringLiteral(
            "Batch edit selected Fields"));
    fieldBatchEditButton_->setVisible(
        false);
    closeFieldsButton_ = WorkbenchControls::pushButton(QStringLiteral("Close Details"), fieldHeaderBar_);
    closeFieldsButton_->setObjectName(QStringLiteral("closeFieldsButton"));
    closeFieldsButton_->setToolTip(QStringLiteral("Close the Register details workspace"));
    closeFieldsButton_->setAutoDefault(false);
    fieldHeaderLayout->addWidget(fieldContextLabel_);
    fieldHeaderLayout->addWidget(
        selectedFieldSummaryLabel_, 1);
    fieldHeaderLayout->addWidget(fieldSelectionLabel_);
    fieldHeaderLayout->addWidget(
        fieldBatchEditButton_);
    fieldHeaderLayout->addWidget(closeFieldsButton_);
    fieldFeedbackBar_ =
        new QWidget(fieldPanel);
    fieldFeedbackBar_->setObjectName(
        QStringLiteral("fieldFeedbackBar"));
    auto* fieldFeedbackLayout =
        new QHBoxLayout(fieldFeedbackBar_);
    fieldFeedbackLayout->setContentsMargins(
        density.panelHeaderHorizontalPadding,
        density.panelHeaderVerticalPadding,
        density.panelHeaderHorizontalPadding,
        density.panelHeaderVerticalPadding);
    fieldFeedbackLayout->setSpacing(density.baseSpacing * 2);
    fieldFeedbackLabel_ =
        WorkbenchControls::label(fieldFeedbackBar_);
    fieldFeedbackLabel_->setObjectName(
        QStringLiteral("fieldFeedbackLabel"));
    fieldFeedbackLabel_->setWordWrap(true);
    fieldFeedbackLabel_->setTextInteractionFlags(
        Qt::TextSelectableByMouse);
    auto* dismissFieldFeedback =
        WorkbenchControls::toolButton(fieldFeedbackBar_);
    dismissFieldFeedback->setText(
        QStringLiteral("Close"));
    dismissFieldFeedback->setToolTip(
        QStringLiteral("Dismiss this operation message"));
    fieldFeedbackLayout->addWidget(
        fieldFeedbackLabel_, 1);
    fieldFeedbackLayout->addWidget(
        dismissFieldFeedback);
    connect(
        dismissFieldFeedback,
        &QToolButton::clicked,
        fieldFeedbackBar_,
        &QWidget::hide);
    fieldFeedbackBar_->setVisible(false);
    enumPanel_ = new QWidget(fieldPanel);
    enumPanel_->setObjectName(QStringLiteral("enumPanel"));
    enumPanel_->setSizePolicy(
        QSizePolicy::Expanding, QSizePolicy::Fixed);
    auto* enumLayout = new QVBoxLayout(enumPanel_);
    enumLayout->setContentsMargins(0, 0, 0, 0);
    enumLayout->setSpacing(density.baseSpacing);
    enumContextLabel_ = WorkbenchControls::label(QStringLiteral("Enum Values"), enumPanel_);
    enumContextLabel_->setObjectName(QStringLiteral("contextTitle"));
    customizeBooleanValuesButton_ =
        WorkbenchControls::toolButton(enumPanel_);
    customizeBooleanValuesButton_->setObjectName(
        QStringLiteral(
            "customizeBooleanValuesButton"));
    customizeBooleanValuesButton_->setText(
        QStringLiteral(
            "Customize FALSE / TRUE"));
    customizeBooleanValuesButton_->setToolTip(
        QStringLiteral(
            "Convert the implicit Boolean values to editable Enum rows"));
    customizeBooleanValuesButton_->setAccessibleName(
        QStringLiteral(
            "Customize implicit Boolean values"));
    customizeBooleanValuesButton_->setVisible(false);
    connect(
        customizeBooleanValuesButton_,
        &QToolButton::clicked,
        this,
        &MainWindow::addEnumValue);
    auto* enumHeaderLayout =
        new QHBoxLayout;
    enumHeaderLayout->setContentsMargins(
        0, 0, 0, 0);
    enumHeaderLayout->setSpacing(density.baseSpacing);
    enumHeaderLayout->addWidget(
        enumContextLabel_);
    enumHeaderLayout->addStretch(1);
    enumHeaderLayout->addWidget(
        customizeBooleanValuesButton_);
    auto* enumTable =
        new UsableCellTableView(enumPanel_);
    enumView_ = enumTable;
    enumView_->setObjectName(QStringLiteral("enumView"));
    enumView_->setModel(enumModel_);
    regmap::ui::configureDataTable(enumView_);
    regmap::ui::configureRowSelectionGutter(enumView_);
    enumView_->setItemDelegate(
        new WorkbenchItemDelegate(
            enumView_));
    enumTable
        ->setSelectionExclusionPredicate(
            [this](
                const QModelIndex& index) {
                return index
                    .data(addRowRole)
                    .toBool();
            });
    enumView_->setAccessibleName(
        QStringLiteral("Enum value table"));
    enumView_->setAccessibleDescription(
        QStringLiteral(
            "Single-click selects cells. Double-click edits editable values. Press Insert anywhere in this table, or activate the final plus row, to add an Enum value."));
    enumView_->setItemDelegateForColumn(
        enumValueColumn,
        new GuidedLineEditDelegate(
            QStringLiteral("enumValueEditor"),
            QStringLiteral("0x0 or 0"),
            QStringLiteral(
                "Enum Value: enter an unsigned decimal value or 0x-prefixed hexadecimal. It must fit the owner and be unique."),
            enumView_));
    enumView_->setEditTriggers(
        QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
    enumView_->setContextMenuPolicy(Qt::CustomContextMenu);
    enumTable->setKeyboardActionPredicate(
        [](const QModelIndex& index) {
            return index.isValid() &&
                   index.data(addRowRole).toBool() &&
                   index.column() ==
                       enumNameColumn;
        });
    enumTable->setKeyboardActionHandler(
        [this](const QModelIndex&) {
            addEnumValue();
        });
    auto* enumInsertShortcut =
        new QShortcut(
            QKeySequence(Qt::Key_Insert),
            enumView_);
    enumInsertShortcut->setObjectName(
        QStringLiteral(
            "enumInsertShortcut"));
    enumInsertShortcut->setContext(
        Qt::WidgetShortcut);
    connect(
        enumInsertShortcut,
        &QShortcut::activated,
        this,
        [this] {
            addEnumValue();
        });
    enumView_->setFixedHeight(112);
    enumLayout->addLayout(enumHeaderLayout);
    enumLayout->addWidget(enumView_);

    fieldLayout->addWidget(fieldHeaderBar_);
    fieldLayout->addWidget(fieldFeedbackBar_);
    fieldLayout->addWidget(bitfieldView_);
    fieldLayout->addWidget(fieldView_, 1);
    fieldLayout->addWidget(enumPanel_, 0, Qt::AlignTop);

    if (WorkbenchControls::backend() == WorkbenchControls::Backend::ela) {
        makePanelScrollable(registerPanel, QStringLiteral("registerPanelScroll"), registerView_);
        makePanelScrollable(fieldPanel, QStringLiteral("fieldPanelScroll"));
    }

    editorSplitter_ = new QSplitter(Qt::Vertical, this);
    editorSplitter_->setObjectName(
        QStringLiteral("editorSplitter"));
    editorSplitter_->setSizePolicy(
        QSizePolicy::Ignored,
        QSizePolicy::Ignored);
    editorSplitter_->addWidget(registerPanel);
    editorSplitter_->addWidget(fieldPanel);
    editorSplitter_->setStretchFactor(0, 3);
    editorSplitter_->setStretchFactor(1, 2);
    editorSplitter_->setChildrenCollapsible(false);
    editorSplitter_->setHandleWidth(8);
    editorSplitter_->handle(1)->setFocusPolicy(
        Qt::StrongFocus);
    editorSplitter_->handle(1)->setAccessibleName(
        QStringLiteral(
            "Resize Register canvas and Field inspector"));

    workspaceSplitter_ = new QSplitter(Qt::Horizontal, this);
    workspaceSplitter_->setObjectName(
        QStringLiteral("workspaceSplitter"));
    workspaceSplitter_->setSizePolicy(
        QSizePolicy::Ignored,
        QSizePolicy::Ignored);
    workspaceSplitter_->addWidget(hierarchyPanel);
    workspaceSplitter_->addWidget(editorSplitter_);
    workspaceSplitter_->setStretchFactor(0, 0);
    workspaceSplitter_->setStretchFactor(1, 1);
    workspaceSplitter_->setChildrenCollapsible(false);
    workspaceSplitter_->setHandleWidth(8);
    workspaceSplitter_->handle(1)->setFocusPolicy(
        Qt::StrongFocus);
    workspaceSplitter_->handle(1)->setAccessibleName(
        QStringLiteral(
            "Resize Workspace navigation"));
    workspaceSplitter_->setSizes({270, 1220});

    problemsView_ = WorkbenchControls::resultTable(this);
    problemsView_->setObjectName(QStringLiteral("problemsView"));
    problemsView_->setModel(problemsModel_);
    regmap::ui::configureDataTable(problemsView_);
    problemsView_->setContextMenuPolicy(
        Qt::CustomContextMenu);
    problemsView_->setAccessibleName(
        QStringLiteral("Validation problems"));
    problemsView_->setToolTip(
        QStringLiteral(
            "Double-click or press Enter to locate the affected object. Right-click for result actions."));
    generatedView_ = WorkbenchControls::resultTable(this);
    generatedView_->setObjectName(QStringLiteral("generatedView"));
    generatedView_->setModel(generatedModel_);
    regmap::ui::configureDataTable(generatedView_);
    generatedView_->setContextMenuPolicy(Qt::CustomContextMenu);
    generatedView_->setAccessibleName(
        QStringLiteral("Generated outputs"));
    generatedView_->setToolTip(
        QStringLiteral(
            "Double-click or press Enter to open a file. Right-click for path actions."));
    diffView_ = WorkbenchControls::resultTable(this);
    diffView_->setObjectName(QStringLiteral("diffView"));
    diffView_->setModel(diffModel_);
    regmap::ui::configureDataTable(diffView_);
    diffView_->setContextMenuPolicy(
        Qt::CustomContextMenu);
    diffView_->setAccessibleName(
        QStringLiteral("Pending model changes"));
    diffView_->setToolTip(
        QStringLiteral(
            "Double-click or press Enter to locate an existing changed object or explain a removed object. Right-click for result actions."));
    for (QTableView* resultView :
         {problemsView_,
          generatedView_,
          diffView_}) {
        resultView->setEditTriggers(QAbstractItemView::NoEditTriggers);
        resultView
            ->installEventFilter(this);
        resultView->viewport()
            ->installEventFilter(this);
    }
    for (QTableView* editorView :
         {registerView_,
          fieldView_,
          enumView_}) {
        editorView
            ->installEventFilter(this);
        editorView->viewport()
            ->installEventFilter(this);
    }
    for (QWidget* auxiliaryControl :
         std::array<QWidget*, 8>{bitfieldView_, tagFilter_, closeFieldsButton_, favoriteToggleButton_,
                                 quickNavigationButton_, customizeBooleanValuesButton_, hierarchyAddButton_,
                                 fieldBatchEditButton_}) {
        auxiliaryControl->installEventFilter(this);
    }
    for (QLineEdit* contextEdit :
         {pageBaseEdit_,
          pageWidthEdit_,
          pageDescriptionEdit_,
          blockBaseEdit_,
          blockSizeEdit_,
          blockDescriptionEdit_}) {
        contextEdit->installEventFilter(this);
    }
    hierarchyView_->viewport()
        ->installEventFilter(this);
    hierarchyView_
        ->installEventFilter(this);

    tabs_ = WorkbenchControls::tabWidget(this);
    tabs_->setObjectName(QStringLiteral("resultTabs"));
    tabs_->setDocumentMode(true);
    auto* problemsPanel = new QWidget(tabs_);
    auto* problemsLayout = new QVBoxLayout(problemsPanel);
    problemsLayout->setContentsMargins(0, 0, 0, 0);
    problemsLayout->setSpacing(density.baseSpacing);
    problemsSummaryLabel_ = WorkbenchControls::label(problemsPanel);
    problemsSummaryLabel_->setObjectName(
        QStringLiteral("problemsSummaryLabel"));
    problemsSummaryLabel_->setContentsMargins(8, 4, 8, 0);
    problemsSummaryLabel_->setAccessibleName(
        QStringLiteral("Validation summary"));
    auto* diagnosticsToolbar =
        new QWidget(problemsPanel);
    diagnosticsToolbar->setObjectName(
        QStringLiteral("diagnosticsToolbar"));
    diagnosticsToolbar->setSizePolicy(
        QSizePolicy::Ignored,
        QSizePolicy::Preferred);
    auto* diagnosticsToolbarLayout =
        new QHBoxLayout(diagnosticsToolbar);
    diagnosticsToolbarLayout->setContentsMargins(
        density.panelHeaderHorizontalPadding,
        density.panelHeaderVerticalPadding,
        density.panelHeaderHorizontalPadding,
        density.panelHeaderVerticalPadding);
    diagnosticsToolbarLayout->setSpacing(density.baseSpacing);
    diagnosticsToolbarLayout->addWidget(
        problemsSummaryLabel_, 1);
    diagnosticsSeverityFilter_ =
        WorkbenchControls::comboBox(diagnosticsToolbar);
    diagnosticsSeverityFilter_->setObjectName(
        QStringLiteral(
            "diagnosticsSeverityFilter"));
    diagnosticsSeverityFilter_->setAccessibleName(
        QStringLiteral(
            "Filter diagnostics by severity"));
    diagnosticsSeverityFilter_->addItems(
        {QStringLiteral("All severities"),
         QStringLiteral("Errors"),
         QStringLiteral("Warnings"),
         QStringLiteral("Information")});
    diagnosticsFilterEdit_ =
        WorkbenchControls::lineEdit(diagnosticsToolbar);
    diagnosticsFilterEdit_->setObjectName(
        QStringLiteral(
            "diagnosticsFilterEdit"));
    diagnosticsFilterEdit_->setAccessibleName(
        QStringLiteral(
            "Search diagnostics"));
    diagnosticsFilterEdit_->setPlaceholderText(
        QStringLiteral(
            "Filter code, message, object, or source"));
    diagnosticsFilterEdit_->setClearButtonEnabled(
        true);
    diagnosticsFilterEdit_->setMaximumWidth(
        320);
    diagnosticsToolbarLayout->addWidget(
        diagnosticsSeverityFilter_);
    diagnosticsToolbarLayout->addWidget(
        diagnosticsFilterEdit_);
    problemsLayout->addWidget(
        diagnosticsToolbar);
    problemsLayout->addWidget(problemsView_, 1);
    tabs_->addTab(problemsPanel, QStringLiteral("Problems"));
    auto* generatedPanel = new QWidget(tabs_);
    auto* generatedLayout = new QVBoxLayout(generatedPanel);
    generatedLayout->setContentsMargins(0, 0, 0, 0);
    generatedLayout->setSpacing(density.baseSpacing);
    auto* generatedActions = new QHBoxLayout;
    generatedActions->setContentsMargins(
        density.panelHeaderHorizontalPadding,
        density.panelHeaderVerticalPadding,
        density.panelHeaderHorizontalPadding,
        0);
    generatedActions->addStretch();
    retryOutputsButton_ = WorkbenchControls::pushButton(QStringLiteral("Retry outputs"), generatedPanel);
    retryOutputsButton_->setObjectName(QStringLiteral("retryOutputsButton"));
    retryOutputsButton_->installEventFilter(this);
    retryOutputsButton_->setVisible(false);
    generatedActions->addWidget(retryOutputsButton_);
    generatedLayout->addLayout(generatedActions);
    generatedLayout->addWidget(generatedView_, 1);
    tabs_->addTab(generatedPanel, QStringLiteral("Generated"));
    auto* diffPanel = new QWidget(tabs_);
    auto* diffLayout = new QVBoxLayout(diffPanel);
    diffLayout->setContentsMargins(0, 0, 0, 0);
    diffLayout->setSpacing(density.baseSpacing);
    externalDecisionBar_ = new QWidget(diffPanel);
    externalDecisionBar_->setObjectName(
        QStringLiteral("externalDecisionBar"));
    externalDecisionBar_->setAccessibleName(
        QStringLiteral("External Disk and CLI change decisions"));
    auto* externalDecisionLayout =
        new QHBoxLayout(externalDecisionBar_);
    externalDecisionLayout->setContentsMargins(
        density.panelHeaderHorizontalPadding,
        density.panelHeaderVerticalPadding,
        density.panelHeaderHorizontalPadding,
        density.panelHeaderVerticalPadding);
    externalDecisionLayout->setSpacing(density.baseSpacing);
    externalDecisionStatusLabel_ = WorkbenchControls::label(externalDecisionBar_);
    externalDecisionStatusLabel_->setObjectName(
        QStringLiteral("externalDecisionStatusLabel"));
    externalDecisionStatusLabel_->setWordWrap(true);
    externalDecisionStatusLabel_->setSizePolicy(
        QSizePolicy::Ignored, QSizePolicy::Preferred);
    externalDecisionStatusLabel_->setAccessibleName(
        QStringLiteral("External change decision status"));
    externalDecisionLayout->addWidget(
        externalDecisionStatusLabel_, 1);
    previewExternalButton_ = WorkbenchControls::pushButton(
        QStringLiteral("&Preview"), externalDecisionBar_);
    previewExternalButton_->setObjectName(
        QStringLiteral("previewExternalButton"));
    previewExternalButton_->setAccessibleName(
        QStringLiteral("Preview selected external changes"));
    previewExternalButton_->setShortcut(
        QKeySequence(QStringLiteral("Alt+P")));
    previewExternalButton_->setToolTip(
        QStringLiteral(
            "Validate the selected external changes and show dependency expansion. Shortcut: Alt+P."));
    acceptExternalButton_ = WorkbenchControls::pushButton(
        QStringLiteral("&Accept selected"), externalDecisionBar_);
    acceptExternalButton_->setObjectName(
        QStringLiteral("acceptExternalButton"));
    acceptExternalButton_->setAccessibleName(
        QStringLiteral("Accept selected external changes"));
    acceptExternalButton_->setShortcut(
        QKeySequence(QStringLiteral("Alt+A")));
    acceptExternalButton_->setToolTip(
        QStringLiteral(
            "Apply selected Disk / CLI changes as one undoable Workbench edit without writing disk. Shortcut: Alt+A."));
    rejectExternalButton_ = WorkbenchControls::pushButton(
        QStringLiteral("&Reject selected"), externalDecisionBar_);
    rejectExternalButton_->setObjectName(
        QStringLiteral("rejectExternalButton"));
    rejectExternalButton_->setAccessibleName(
        QStringLiteral("Reject selected external changes"));
    rejectExternalButton_->setShortcut(
        QKeySequence(QStringLiteral("Alt+R")));
    rejectExternalButton_->setToolTip(
        QStringLiteral(
            "Keep Workbench values for the selected changes in this observed disk revision. Shortcut: Alt+R."));
    acceptAllExternalButton_ = WorkbenchControls::pushButton(
        QStringLiteral("Accept all"), externalDecisionBar_);
    acceptAllExternalButton_->setObjectName(
        QStringLiteral("acceptAllExternalButton"));
    acceptAllExternalButton_->setAccessibleName(
        QStringLiteral("Accept all external changes"));
    acceptAllExternalButton_->setShortcut(
        QKeySequence(QStringLiteral("Ctrl+Alt+A")));
    acceptAllExternalButton_->setToolTip(
        QStringLiteral(
            "Validate and apply every pending Disk / CLI change as one undoable Workbench edit."));
    rejectAllExternalButton_ = WorkbenchControls::pushButton(
        QStringLiteral("Reject all"), externalDecisionBar_);
    rejectAllExternalButton_->setObjectName(
        QStringLiteral("rejectAllExternalButton"));
    rejectAllExternalButton_->setAccessibleName(
        QStringLiteral("Reject all external changes"));
    rejectAllExternalButton_->setShortcut(
        QKeySequence(QStringLiteral("Ctrl+Alt+R")));
    rejectAllExternalButton_->setToolTip(
        QStringLiteral(
            "Keep all current Workbench values for this observed disk revision."));
    for (QPushButton* button :
         {previewExternalButton_, acceptExternalButton_,
          rejectExternalButton_, acceptAllExternalButton_,
          rejectAllExternalButton_}) {
        button->setMinimumHeight(density.compactControlHeight);
        button->setFocusPolicy(Qt::StrongFocus);
        externalDecisionLayout->addWidget(button);
    }
    externalDecisionBar_->setVisible(false);
    diffLayout->addWidget(externalDecisionBar_);
    diffLayout->addWidget(diffView_, 1);
    tabs_->addTab(diffPanel, QStringLiteral("Diff"));
    tabs_->setMinimumHeight(0);
    tabs_->setSizePolicy(
        QSizePolicy::Ignored,
        QSizePolicy::Ignored);

    resultsSplitter_ = new QSplitter(Qt::Vertical, this);
    resultsSplitter_->setObjectName(
        QStringLiteral("resultsSplitter"));
    resultsSplitter_->setSizePolicy(
        QSizePolicy::Ignored,
        QSizePolicy::Ignored);
    resultsSplitter_->addWidget(workspaceSplitter_);
    resultsPanel_ = new QWidget(this);
    resultsPanel_->setObjectName(QStringLiteral("resultsPanel"));
    auto* resultsLayout = new QVBoxLayout(resultsPanel_);
    resultsLayout->setContentsMargins(0, 0, 0, 0);
    resultsLayout->addWidget(tabs_);
    WorkbenchControls::installPanelMotion(resultsPanel_, Qt::BottomEdge);
    resultsSplitter_->addWidget(resultsPanel_);
    resultsSplitter_->setStretchFactor(0, 1);
    resultsSplitter_->setStretchFactor(1, 0);
    resultsSplitter_->setChildrenCollapsible(true);
    resultsSplitter_->setHandleWidth(density.largeRadius);
    resultsSplitter_->handle(1)->setFocusPolicy(
        Qt::StrongFocus);
    resultsSplitter_->handle(1)->setAccessibleName(
        QStringLiteral(
            "Resize diagnostics and synchronization drawer"));
    resultsSplitter_->setContentsMargins(0, 0, 0, 0);
    resultsSplitter_->setSizes({690, 230});

    auto* workbenchCanvas =
        new QWidget(this);
    workbenchCanvas->setObjectName(
        QStringLiteral("workbenchCanvas"));
    workbenchCanvas->setSizePolicy(
        QSizePolicy::Ignored,
        QSizePolicy::Ignored);
    auto* canvasLayout =
        new QVBoxLayout(workbenchCanvas);
    canvasLayout->setContentsMargins(
        density.baseSpacing * 2,
        density.baseSpacing * 2,
        density.baseSpacing * 2,
        density.baseSpacing * 2);
    canvasLayout->setSpacing(density.baseSpacing * 2);
    canvasLayout->addWidget(
        resultsSplitter_, 1);
    resultsToggleButton_ = WorkbenchControls::toolButton(workbenchCanvas);
    resultsToggleButton_->setObjectName(QStringLiteral("resultsToggleButton"));
    resultsToggleButton_->setText(QStringLiteral("Results"));
    resultsToggleButton_->setAccessibleName(QStringLiteral("Results"));
    resultsToggleButton_->setCheckable(true);
    resultsToggleButton_->setEnabled(false);
    resultsToggleButton_->installEventFilter(this);
    canvasLayout->addWidget(resultsToggleButton_, 0, Qt::AlignLeft);
    setCentralWidget(workbenchCanvas);
    const std::array<QAbstractScrollArea*, 7> scrollAreas{
        hierarchyView_, registerView_, fieldView_, enumView_, problemsView_,
        generatedView_, diffView_};
    for (auto* area : scrollAreas) WorkbenchControls::styleScrollArea(area);
    WorkbenchControls::installPanelMotion(fieldPanel_, Qt::RightEdge);
}

void MainWindow::installWorkspaceHeader()
{
    if (!workspaceHeader_)
        workspaceHeader_ = new WorkspaceHeader(historyTools_, windowSearch_, themeButton_, this);
    if (!deskGridManaged_ && !windowChrome_)
        windowChrome_ = WorkbenchControls::installWindowChrome(this, workspaceHeader_, {historyTools_, windowSearch_, themeButton_});
    if (windowChrome_) {
        // On DeskGrid release the header has been reparented into the native caption.
        if (menuWidget()) setMenuWidget(nullptr);
    } else if (!menuWidget()) {
        auto* host = new QWidget(this);
        auto* layout = new QVBoxLayout(host);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->addWidget(workspaceHeader_);
        setMenuWidget(host);
    }
}

void MainWindow::buildActions()
{
    newProjectAction_ = new QAction(QStringLiteral("New Project..."), this);
    newProjectAction_->setObjectName(QStringLiteral("newProjectAction"));
    newProjectAction_->setIcon(workspaceIcon(WorkspaceGlyph::newProject));
    newProjectAction_->setShortcut(QKeySequence::New);
    connect(newProjectAction_, &QAction::triggered, this, [this] {
        if (controller_.isUntitled()) {
            createProjectFromDialog();
        } else if (confirmProjectReplacement()) {
            untitledDirectory_ = projectChooserDirectory(controller_.manifestPath(), untitledDirectory_);
            finalizeProjectReplacement(controller_.beginUntitled(discardRecoveryAfterReplacement_));
            registerView_->setFocus();
        }
    });

    openProjectAction_ = new QAction(QStringLiteral("Open Project…"), this);
    openProjectAction_->setObjectName(QStringLiteral("openProjectAction"));
    openProjectAction_->setIcon(workspaceIcon(WorkspaceGlyph::folder));
    openProjectAction_->setShortcut(QKeySequence::Open);
    connect(openProjectAction_, &QAction::triggered, this, [this] {
        if (!commitActiveEditor()) {
            return;
        }
        const QString path = QFileDialog::getOpenFileName(
            this, QStringLiteral("Open register-map project"),
            projectChooserDirectory(controller_.manifestPath(), untitledDirectory_),
            QStringLiteral("Register Map Project (*.regmap.yaml *.yaml *.yml);;All "
                           "Files (*)"));
        if (!path.isEmpty()) {
            if (keepCurrentProjectIfSame(
                    path)) {
                return;
            }
            if (confirmProjectReplacement()) {
                if (!openProjectPath(path)) {
                    reportProjectOpenFailure();
                    return;
                }
                rememberRecentProject(path);
            }
        }
    });

    saveAction_ = new QAction(QStringLiteral("Save"), this);
    saveAction_->setObjectName(QStringLiteral("saveSyncAction"));
    saveAction_->setShortcut(QKeySequence::Save);
    saveAction_->setEnabled(false);
    connect(saveAction_, &QAction::triggered, this, &MainWindow::saveCurrentProject);

    reloadAction_ = new QAction(QStringLiteral("Reload from Disk"), this);
    reloadAction_->setShortcut(QKeySequence::Refresh);
    reloadAction_->setEnabled(false);
    connect(reloadAction_, &QAction::triggered, this, [this] {
        if (!commitActiveEditor()) {
            return;
        }
        if (controller_.isDirty()) {
            const std::size_t changeCount = controller_.savedChanges().size();
            const QString changeSummary =
                changeCount == 0
                    ? QStringLiteral("the unsaved Workbench edits")
                    : (changeCount == 1
                           ? QStringLiteral("1 unsaved Workbench change")
                           : QStringLiteral("%1 unsaved Workbench changes")
                                 .arg(changeCount));
            QMessageBox dialog(this);
            dialog.setIcon(QMessageBox::Warning);
            dialog.setWindowTitle(QStringLiteral("Reload Project"));
            dialog.setText(
                QStringLiteral("Discard %1 and reload %2 from disk?")
                    .arg(
                        changeSummary,
                        QFileInfo(fromPath(controller_.manifestPath()))
                            .fileName()));
            dialog.setInformativeText(
                QStringLiteral(
                    "The current Workbench model will be replaced by the saved "
                    "project. Undo history for the discarded "
                    "local edits will be cleared.\n\nUse Save first if "
                    "you need to keep these edits."));
            auto* reload = dialog.addButton(
                QStringLiteral("Discard and Reload"),
                QMessageBox::DestructiveRole);
            reload->setObjectName(
                QStringLiteral("confirmReloadFromDiskButton"));
            auto* cancel = dialog.addButton(QMessageBox::Cancel);
            dialog.setDefaultButton(cancel);
            dialog.setEscapeButton(cancel);
            dialog.exec();
            if (dialog.clickedButton() != reload) {
                statusBar()->showMessage(
                    QStringLiteral(
                        "Reload cancelled · unsaved Workbench edits kept"),
                    7000);
                return;
            }
        }
        controller_.reload();
        if (!controller_.isDirty() && !controller_.recoveryDraftDeferred()) {
            controller_.discardRecoveryDraft();
        }
    });

    undoAction_ = new QAction(QStringLiteral("Undo"), this);
    undoAction_->setObjectName(
        QStringLiteral("undoAction"));
    undoAction_->setShortcut(QKeySequence::Undo);
    undoAction_->setIcon(workspaceIcon(WorkspaceGlyph::undo));
    undoAction_->setEnabled(false);
    connect(undoAction_, &QAction::triggered, this, [this] {
        QWidget* focus = QApplication::focusWidget();
        if (auto* edit =
                commandTextEditor(
                    focus,
                    globalSearchEdit_,
                    searchCompleter_)) {
            edit->undo();
            return;
        }
        if (focusUsesChoiceEditor(focus)) {
            return;
        }
        if (!controller_.canUndo()) {
            return;
        }
        const QString operation =
            controller_.undoText().isEmpty()
            ? QStringLiteral("last edit")
            : controller_.undoText();
        const bool restoresDeletedRegister =
            operation ==
            QStringLiteral(
                "Delete register and shift following offsets");
        const std::set<std::string>
            registerIdsBefore =
                restoresDeletedRegister
                ? registerObjectIds(
                      controller_
                          .workspace())
                : std::set<std::string>{};
        controller_.undo();
        if (restoresDeletedRegister) {
            const std::set<std::string>
                registerIdsAfter =
                    registerObjectIds(
                        controller_
                            .workspace());
            std::vector<std::string>
                restoredIds;
            for (const auto& id :
                 registerIdsAfter) {
                if (!registerIdsBefore
                         .contains(id)) {
                    restoredIds.push_back(
                        id);
                }
            }
            if (restoredIds.size() == 1) {
                const auto* restored =
                    findRegister(
                        restoredIds.front());
                const bool visible =
                    restored != nullptr &&
                    (selectedTagFilter_
                         .empty() ||
                     std::ranges::find(
                         restored->tags,
                         selectedTagFilter_) !=
                         restored->tags.end());
                if (visible) {
                    static_cast<void>(
                        navigateToObject(
                            restoredIds
                                .front(),
                            true));
                }
            }
        }
        statusBar()->showMessage(
            QStringLiteral(
                "Undid %1 · %2 to redo")
                .arg(
                    operation,
                    QKeySequence(
                        QKeySequence::Redo)
                        .toString(
                            QKeySequence::
                                NativeText)),
            6000);
    });

    redoAction_ = new QAction(QStringLiteral("Redo"), this);
    redoAction_->setObjectName(
        QStringLiteral("redoAction"));
    redoAction_->setShortcut(QKeySequence::Redo);
    redoAction_->setIcon(workspaceIcon(WorkspaceGlyph::redo));
    redoAction_->setEnabled(false);
    connect(redoAction_, &QAction::triggered, this, [this] {
        QWidget* focus = QApplication::focusWidget();
        if (auto* edit =
                commandTextEditor(
                    focus,
                    globalSearchEdit_,
                    searchCompleter_)) {
            edit->redo();
            return;
        }
        if (focusUsesChoiceEditor(focus)) {
            return;
        }
        if (!controller_.canRedo()) {
            return;
        }
        const QString operation =
            controller_.redoText().isEmpty()
            ? QStringLiteral("last edit")
            : controller_.redoText();
        const bool deletesRegister =
            operation ==
            QStringLiteral(
                "Delete register and shift following offsets");
        const std::set<std::string>
            registerIdsBefore =
                deletesRegister
                ? registerObjectIds(
                      controller_
                          .workspace())
                : std::set<std::string>{};
        const std::vector<std::string>
            visibleIdsBefore =
                deletesRegister
                ? visibleRowObjectIds(
                      registerView_,
                      objectIdRole)
                : std::vector<
                      std::string>{};
        controller_.redo();
        if (deletesRegister) {
            const std::set<std::string>
                registerIdsAfter =
                    registerObjectIds(
                        controller_
                            .workspace());
            std::vector<std::string>
                removedIds;
            for (const auto& id :
                 registerIdsBefore) {
                if (!registerIdsAfter
                         .contains(id)) {
                    removedIds.push_back(
                        id);
                }
            }
            if (removedIds.size() == 1) {
                const auto removed =
                    std::ranges::find(
                        visibleIdsBefore,
                        removedIds.front());
                std::string replacement;
                if (removed !=
                    visibleIdsBefore.end()) {
                    for (auto candidate =
                             std::next(
                                 removed);
                         candidate !=
                         visibleIdsBefore.end();
                         ++candidate) {
                        if (registerIdsAfter
                                .contains(
                                    *candidate)) {
                            replacement =
                                *candidate;
                            break;
                        }
                    }
                    if (replacement.empty()) {
                        for (auto candidate =
                                 removed;
                             candidate !=
                             visibleIdsBefore.begin();) {
                            --candidate;
                            if (registerIdsAfter
                                    .contains(
                                        *candidate)) {
                                replacement =
                                    *candidate;
                                break;
                            }
                        }
                    }
                }
                if (!replacement.empty()) {
                    static_cast<void>(
                        navigateToObject(
                            replacement,
                            true));
                }
            }
        }
        statusBar()->showMessage(
            QStringLiteral(
                "Redid %1 · %2 to undo")
                .arg(
                    operation,
                    QKeySequence(
                        QKeySequence::Undo)
                        .toString(
                            QKeySequence::
                                NativeText)),
            6000);
    });

    generateAction_ = new QAction(QStringLiteral("Generate"), this);
    generateAction_->setObjectName(
        QStringLiteral("generateAction"));
    generateAction_->setShortcut(QKeySequence(QStringLiteral("Ctrl+G")));
    generateAction_->setEnabled(false);
    connect(generateAction_, &QAction::triggered, this, [this] {
        if (!commitActiveEditor()) {
            return;
        }
        controller_.generateNow();
    });

    openSourceAction_ = new QAction(QStringLiteral("Open Source"), this);
    openSourceAction_->setObjectName(QStringLiteral("openSourceAction"));
    openSourceAction_->setShortcut(QKeySequence(QStringLiteral("Ctrl+L")));
    openSourceAction_->setEnabled(false);
    connect(openSourceAction_, &QAction::triggered, this, [this] {
        if (currentSource_.has_value()) {
            openSource(*currentSource_);
        }
    });

    addEnumValueAction_ = new QAction(QStringLiteral("Add Enum Value"), enumView_);
    addEnumValueAction_->setObjectName(QStringLiteral("addEnumValueAction"));
    connect(addEnumValueAction_, &QAction::triggered, this, &MainWindow::addEnumValue);

    deleteAction_ = new QAction(QStringLiteral("Delete Selected Object"), this);
    deleteAction_->setObjectName(
        QStringLiteral("deleteSelectionAction"));
    deleteAction_->setShortcut(QKeySequence::Delete);
    deleteAction_->setEnabled(false);
    connect(deleteAction_, &QAction::triggered, this, &MainWindow::deleteSelection);

    copyAction_ = new QAction(QStringLiteral("Copy"), this);
    copyAction_->setObjectName(
        QStringLiteral("copySelectionAction"));
    copyAction_->setShortcut(QKeySequence::Copy);
    connect(copyAction_, &QAction::triggered, this, &MainWindow::copySelection);
    pasteAction_ = new QAction(QStringLiteral("Paste"), this);
    pasteAction_->setObjectName(
        QStringLiteral("pasteSelectionAction"));
    pasteAction_->setShortcut(QKeySequence::Paste);
    connect(pasteAction_, &QAction::triggered, this, &MainWindow::pasteSelection);

    duplicateAction_ =
        new QAction(QStringLiteral("Duplicate Register / Field"), this);
    duplicateAction_->setObjectName(
        QStringLiteral("duplicateSelectionAction"));
    duplicateAction_->setShortcut(
        QKeySequence(QStringLiteral("Ctrl+D")));
    duplicateAction_->setShortcutContext(
        Qt::WidgetWithChildrenShortcut);
    duplicateAction_->setEnabled(false);
    registerView_->addAction(duplicateAction_);
    fieldView_->addAction(duplicateAction_);
    connect(duplicateAction_, &QAction::triggered,
            this, &MainWindow::duplicateFocusedObject);
    batchEditAction_ = new QAction(QStringLiteral("Batch Edit Selected Rows..."), this);
    batchEditAction_->setObjectName(QStringLiteral("batchEditRegistersAction"));
    batchEditAction_->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+E")));
    batchEditAction_->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    registerView_->addAction(batchEditAction_);
    fieldView_->addAction(batchEditAction_);
    connect(batchEditAction_, &QAction::triggered,
            this, &MainWindow::batchEditSelection);

    copyRangeAction_ = new QAction(QStringLiteral("Copy Full Register / Field Range"), this);
    copyRangeAction_->setObjectName(QStringLiteral("copyObjectRangeAction"));
    copyRangeAction_->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+C")));
    copyRangeAction_->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    registerView_->addAction(copyRangeAction_);
    fieldView_->addAction(copyRangeAction_);
    connect(copyRangeAction_, &QAction::triggered,
            this, &MainWindow::copyObjectRange);

    pasteRangeAction_ = new QAction(QStringLiteral("Paste Full Register / Field Range"), this);
    pasteRangeAction_->setObjectName(QStringLiteral("pasteObjectRangeAction"));
    pasteRangeAction_->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+V")));
    pasteRangeAction_->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    registerView_->addAction(pasteRangeAction_);
    fieldView_->addAction(pasteRangeAction_);
    connect(pasteRangeAction_, &QAction::triggered,
            this, &MainWindow::pasteObjectRange);

    toggleFixedAddressAction_ = new QAction(QStringLiteral("Toggle Fixed Address"), this);
    toggleFixedAddressAction_->setObjectName(QStringLiteral("toggleFixedAddressAction"));
    toggleFixedAddressAction_->setShortcut(QKeySequence(QStringLiteral("Ctrl+Alt+L")));
    toggleFixedAddressAction_->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    registerView_->addAction(toggleFixedAddressAction_);
    connect(toggleFixedAddressAction_, &QAction::triggered,
            this, &MainWindow::toggleSelectedRegisterFixed);

    moveRegistersUpAction_ =
        new QAction(
            QStringLiteral("Move Selected Registers Up"),
            this);
    moveRegistersUpAction_->setObjectName(
        QStringLiteral("moveRegistersUpAction"));
    moveRegistersUpAction_->setShortcut(
        QKeySequence(
            QStringLiteral("Alt+Up")));
    moveRegistersUpAction_->setShortcutContext(
        Qt::WidgetWithChildrenShortcut);
    moveRegistersUpAction_->setEnabled(false);
    registerView_->addAction(
        moveRegistersUpAction_);
    connect(
        moveRegistersUpAction_,
        &QAction::triggered,
        this,
        [this] {
            moveSelectedRegistersBy(-1);
        });

    moveRegistersDownAction_ =
        new QAction(
            QStringLiteral(
                "Move Selected Registers Down"),
            this);
    moveRegistersDownAction_->setObjectName(
        QStringLiteral(
            "moveRegistersDownAction"));
    moveRegistersDownAction_->setShortcut(
        QKeySequence(
            QStringLiteral("Alt+Down")));
    moveRegistersDownAction_->setShortcutContext(
        Qt::WidgetWithChildrenShortcut);
    moveRegistersDownAction_->setEnabled(false);
    registerView_->addAction(
        moveRegistersDownAction_);
    connect(
        moveRegistersDownAction_,
        &QAction::triggered,
        this,
        [this] {
            moveSelectedRegistersBy(1);
        });

    toggleFavoriteAction_ =
        new QAction(
            QStringLiteral(
                "Add Selected Object to Favorites"),
            this);
    toggleFavoriteAction_->setObjectName(
        QStringLiteral(
            "toggleFavoriteAction"));
    toggleFavoriteAction_->setShortcut(
        QKeySequence(
            QStringLiteral("Ctrl+Alt+F")));
    toggleFavoriteAction_->setShortcutContext(
        Qt::WindowShortcut);
    toggleFavoriteAction_->setEnabled(false);
    connect(
        toggleFavoriteAction_,
        &QAction::triggered,
        this,
        &MainWindow::toggleFavoriteObject);

    showDetailedRegistersAction_ =
        new QAction(
            QStringLiteral(
                "Show Register Range Column"),
            this);
    showDetailedRegistersAction_->setObjectName(
        QStringLiteral(
            "showDetailedRegistersAction"));
    showDetailedRegistersAction_->setCheckable(
        true);
    showDetailedRegistersAction_->setChecked(
        false);
    connect(
        showDetailedRegistersAction_,
        &QAction::toggled, this,
        [this] {
            applyRegisterColumnVisibility();
        });

    showAdvancedFieldsAction_ = new QAction(QStringLiteral("Show Advanced Field Columns"), this);
    showAdvancedFieldsAction_->setObjectName(
        QStringLiteral("showAdvancedFieldsAction"));
    showAdvancedFieldsAction_->setCheckable(true);
    showAdvancedFieldsAction_->setChecked(false);
    connect(showAdvancedFieldsAction_, &QAction::toggled, this,
            [this] { applyFieldColumnVisibility(); });

    toggleResultsAction_ =
        new QAction(
            QStringLiteral(
                "Show Results"),
            this);
    toggleResultsAction_->setObjectName(
        QStringLiteral(
            "toggleResultsAction"));
    toggleResultsAction_->setShortcut(
        QKeySequence(
            QStringLiteral(
                "Ctrl+J")));
    toggleResultsAction_->setCheckable(
        true);
    toggleResultsAction_->setEnabled(
        false);
    connect(
        toggleResultsAction_,
        &QAction::toggled,
        this,
        [this](bool checked) {
            setResultsPanelRequested(
                checked);
        });

    auto* exitAction = new QAction(QStringLiteral("Exit"), this);
    exitAction->setShortcut(QKeySequence::Quit);
    connect(exitAction, &QAction::triggered, this, &QWidget::close);

    addActions({saveAction_, generateAction_, openSourceAction_, toggleResultsAction_, toggleFavoriteAction_});
    addAction(newProjectAction_);
    addAction(openProjectAction_);
    addAction(reloadAction_);
    addAction(exitAction);
    addActions({undoAction_, redoAction_, copyAction_, pasteAction_, deleteAction_});
    historyTools_ = WorkbenchControls::toolBar(QStringLiteral("Workbench"), this);
    historyTools_->setObjectName(QStringLiteral("workbenchHistoryToolBar"));
    historyTools_->setAccessibleName(QStringLiteral("Workbench toolbar"));
    historyTools_->setMovable(false);
    historyTools_->setFloatable(false);
    for (auto* action : {undoAction_, redoAction_}) {
        auto* button = WorkbenchControls::toolButton(historyTools_);
        button->setObjectName(action == undoAction_ ? QStringLiteral("undoButton") : QStringLiteral("redoButton"));
        button->setAccessibleName(action->text());
        button->setDefaultAction(action);
        button->setToolButtonStyle(Qt::ToolButtonIconOnly);
        button->setAutoRaise(true);
        historyTools_->addWidget(button);
    }
    auto* workspacePane = hierarchyView_->parentWidget();
    auto* footer = new QWidget(workspacePane);
    footer->setObjectName(QStringLiteral("workspaceProjectActions"));
    auto* projectButtons = new QHBoxLayout(footer);
    projectButtons->setContentsMargins(6, 7, 6, 6);
    projectButtons->setSpacing(6);
    int projectButtonWidth = 0;
    for (auto* action : {newProjectAction_, openProjectAction_}) {
        auto* button = WorkbenchControls::toolButton(footer);
        button->setObjectName(action == newProjectAction_ ? QStringLiteral("newProjectButton")
                                                         : QStringLiteral("openProjectButton"));
        button->setDefaultAction(action);
        if (action == openProjectAction_) {
            recentProjectsMenu_ = WorkbenchControls::menu(button);
            recentProjectsMenu_->setTitle(QStringLiteral("Open Recent"));
            recentProjectsMenu_->setObjectName(QStringLiteral("recentProjectsMenu"));
            button->setMenu(recentProjectsMenu_);
            button->setPopupMode(QToolButton::MenuButtonPopup);
            rebuildRecentProjectsMenu();
        }
        button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        button->setProperty("requiresEditorCommit", true);
        button->installEventFilter(this);
        button->ensurePolished();
        projectButtonWidth = qMax(projectButtonWidth, button->minimumSizeHint().width());
        projectButtons->addWidget(button, 1);
    }
    for (int i = 0; i < projectButtons->count(); ++i)
        projectButtons->itemAt(i)->widget()->setMinimumWidth(projectButtonWidth);
    static_cast<QVBoxLayout*>(workspacePane->layout())->addWidget(footer);
    themeButton_ = WorkbenchControls::toolButton(this);
    themeButton_->setObjectName(QStringLiteral("themeButton"));
    themeButton_->setAutoRaise(true);
    themeButton_->setToolButtonStyle(Qt::ToolButtonIconOnly);
    const auto updateThemeButton = [this] {
        const bool dark = WorkbenchTheme::currentMode() == WorkbenchTheme::Mode::dark;
        themeButton_->setIcon(workspaceIcon(dark ? WorkspaceGlyph::sun : WorkspaceGlyph::moon));
        const auto label = dark ? QStringLiteral("Switch to light theme") : QStringLiteral("Switch to dark theme");
        themeButton_->setAccessibleName(label);
        themeButton_->setToolTip(label);
    };
    updateThemeButton();
    connect(themeButton_, &QToolButton::clicked, this, [this, updateThemeButton] {
        const auto mode = WorkbenchTheme::currentMode() == WorkbenchTheme::Mode::dark
            ? WorkbenchTheme::Mode::light : WorkbenchTheme::Mode::dark;
        WorkbenchTheme::apply(*qApp, mode);
        WorkbenchTheme::storePreference(mode);
        updateThemeButton();
        displayedDiagnosticsValid_ = false;
        requestDerivedRefresh(true, true);
        refreshProject();
    });

    activeContextLabel_ =
        WorkbenchControls::label(
            QStringLiteral("Selected: none"),
            statusBar());
    activeContextLabel_->setObjectName(
        QStringLiteral("activeContextLabel"));
    activeContextLabel_->setAccessibleName(
        QStringLiteral(
            "Current operation target"));
    activeContextLabel_->setToolTip(
        QStringLiteral(
            "Copy, paste, batch edit, delete, and favorite actions apply to this context."));
    activeContextLabel_->setSizePolicy(
        QSizePolicy::Ignored,
        QSizePolicy::Preferred);
    activeContextLabel_->setMinimumWidth(0);
    activeContextLabel_->setMaximumWidth(260);
    statusBar()->addPermanentWidget(
        activeContextLabel_);

    windowSearch_ = new QWidget(this);
    windowSearch_->setObjectName(QStringLiteral("windowSearch"));
    auto* searchLayout = new QHBoxLayout(windowSearch_);
    searchLayout->setContentsMargins(0, 0, 0, 0);
    searchLayout->setSpacing(WorkbenchTheme::metrics().baseSpacing);
    globalSearchEdit_ = WorkbenchControls::lineEdit(windowSearch_);
    globalSearchEdit_->setObjectName(QStringLiteral("globalSearchEdit"));
    globalSearchEdit_->addAction(workspaceIcon(WorkspaceGlyph::search), QLineEdit::LeadingPosition);
    globalSearchEdit_->setAccessibleName(
        QStringLiteral(
            "Global register-map search"));
    globalSearchEdit_->setClearButtonEnabled(true);
    globalSearchEdit_->setPlaceholderText(
        QStringLiteral("Search name, address, tag, description…"));
    globalSearchEdit_->setToolTip(
        QStringLiteral("Select a suggestion, or press Enter in the search box to open a match."));
    globalSearchEdit_->setMinimumWidth(100);
    globalSearchEdit_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    globalSearchEdit_->installEventFilter(
        this);
    searchCompleter_ =
        new QCompleter(
            searchCompletionModel_,
            globalSearchEdit_);
    searchCompleter_->setObjectName(
        QStringLiteral("searchCompleter"));
    searchCompleter_->setCaseSensitivity(
        Qt::CaseInsensitive);
    searchCompleter_->setCompletionMode(
        QCompleter::UnfilteredPopupCompletion);
    searchCompleter_->setMaxVisibleItems(12);
    searchCompleter_->setPopup(WorkbenchControls::listView(globalSearchEdit_));
    WorkbenchControls::styleScrollArea(searchCompleter_->popup());
    searchCompleter_->popup()->setObjectName(
        QStringLiteral("searchResultsPopup"));
    searchCompleter_->popup()->installEventFilter(
        this);
    searchCompleter_->popup()
        ->viewport()
        ->installEventFilter(
            this);
    globalSearchEdit_->setCompleter(
        searchCompleter_);
    auto* clearSearchShortcut =
        new QShortcut(QKeySequence::Cancel, globalSearchEdit_);
    clearSearchShortcut->setObjectName(
        QStringLiteral("clearSearchShortcut"));
    clearSearchShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(clearSearchShortcut, &QShortcut::activated,
            this, &MainWindow::clearSearch);
    searchLayout->addWidget(globalSearchEdit_, 1);
    searchResultLabel_ = WorkbenchControls::label(windowSearch_);
    searchResultLabel_->setObjectName(QStringLiteral("searchResultLabel"));
    searchLayout->addWidget(searchResultLabel_);
    recoveryStateLabel_ =
        WorkbenchControls::label(this);
    recoveryStateLabel_->setObjectName(
        QStringLiteral(
            "recoveryStateBadge"));
    recoveryStateLabel_->setProperty(
        "state", QStringLiteral("pending"));
    recoveryStateLabel_->setAccessibleName(
        QStringLiteral(
            "Unsaved edit recovery state"));
    recoveryStateLabel_->setVisible(false);
    statusBar()->addPermanentWidget(
        recoveryStateLabel_);

    connect(globalSearchEdit_, &QLineEdit::textChanged, this, [this] {
        searchQuery_.clear();
        searchResults_.clear();
        searchResultLabels_.clear();
        searchResultIndex_ = -1;
        searchResultLabel_->clear();
        refreshSearchCompletion();
    });
    connect(
        globalSearchEdit_,
        &QLineEdit::textEdited,
        this,
        [this](const QString& text) {
            lastTypedSearchText_ =
                text;
        });
    connect(globalSearchEdit_, &QLineEdit::returnPressed, this,
            [this] {
                if (suppressNextSearchReturn_) {
                    suppressNextSearchReturn_ =
                        false;
                    return;
                }
                runSearch();
            });
    connect(
        searchCompleter_,
        QOverload<const QModelIndex&>::of(
            &QCompleter::activated),
        this,
        [this](const QModelIndex& index) {
            const std::string id =
                index.data(objectIdRole)
                    .toString()
                    .toUtf8()
                    .toStdString();
            if (!lastTypedSearchText_
                     .trimmed()
                     .isEmpty() &&
                globalSearchEdit_->text() !=
                    lastTypedSearchText_) {
                const QSignalBlocker blocker(
                    globalSearchEdit_);
                globalSearchEdit_->setText(
                    lastTypedSearchText_);
            }
            searchQuery_ =
                globalSearchEdit_
                    ->text()
                    .trimmed();
            rebuildSearchResults();
            const auto found =
                std::ranges::find(
                    searchResults_, id);
            if (found != searchResults_.end()) {
                searchResultIndex_ =
                    static_cast<int>(
                        std::distance(
                            searchResults_.begin(),
                            found));
                searchResultLabel_->setText(
                    QStringLiteral("%1/%2")
                        .arg(
                            searchResultIndex_ +
                            1)
                        .arg(
                            searchResults_.size()));
            }
            static_cast<void>(
                navigateToObject(id));
            suppressNextSearchReturn_ =
                true;
            QTimer::singleShot(
                100, this,
                [this] {
                    suppressNextSearchReturn_ =
                        false;
                });
        });
    connect(
        resultsToggleButton_,
        &QToolButton::toggled,
        this,
        [this](bool checked) {
            setResultsPanelRequested(
                checked);
        });
    connect(
        retryOutputsButton_,
        &QPushButton::clicked,
        this,
        [this] {
            if (auxiliaryNavigationBlocked_ ||
                !commitActiveEditor()) {
                return;
            }
            controller_.generateNow();
        });
}

void MainWindow::connectSignals()
{
    const auto invalidateSearchIndex = [this] { searchIndexValid_ = false; };
    connect(&controller_, &ProjectController::projectChanged, this, invalidateSearchIndex);
    connect(&controller_, &ProjectController::editStateChanged, this, invalidateSearchIndex);
    connect(
        diagnosticsFilterEdit_,
        &QLineEdit::textChanged,
        this,
        [this] {
            refreshDiagnostics();
        });
    connect(
        diagnosticsSeverityFilter_,
        &QComboBox::currentIndexChanged,
        this,
        [this] {
            refreshDiagnostics();
        });
    connect(
        qApp,
        &QApplication::focusChanged,
        this,
        [this](
            QWidget* previous,
            QWidget* current) {
            if (current == this ||
                (current != nullptr &&
                 isAncestorOf(
                     current))) {
                bool updateImmediately =
                    false;
                if (focusBelongsToWidgetOutsidePopup(
                        current,
                        hierarchyView_)) {
                    lastCommandView_ =
                        hierarchyView_;
                    updateImmediately =
                        true;
                } else if (
                    focusBelongsToWidgetOutsidePopup(
                        current,
                        registerView_)) {
                    lastCommandView_ =
                        registerView_;
                    updateImmediately =
                        true;
                } else if (
                    focusBelongsToWidgetOutsidePopup(
                        current,
                        fieldView_)) {
                    lastCommandView_ =
                        fieldView_;
                    updateImmediately =
                        fieldEditContextActive_;
                } else if (
                    focusBelongsToWidgetOutsidePopup(
                        current,
                        enumView_)) {
                    lastCommandView_ =
                        enumView_;
                    updateImmediately =
                        true;
                } else {
                    for (QTableView*
                             resultView :
                         {problemsView_,
                          generatedView_,
                          diffView_}) {
                        if (focusBelongsToWidgetOutsidePopup(
                                current,
                                resultView)) {
                            lastCommandView_ =
                                resultView;
                            updateImmediately =
                                true;
                            break;
                        }
                    }
                }
                if (focusBelongsToWidgetOutsidePopup(current, lastCommandView_) &&
                    !focusBelongsToWidgetOutsidePopup(previous, lastCommandView_)) {
                    updateFocusedSource();
                }
                if (updateImmediately) {
                    updateEditActions();
                }
                QTimer::singleShot(
                    0,
                    this,
                    [this] {
                        updateEditActions();
                    });
            }
        });
    connect(
        QApplication::clipboard(),
        &QClipboard::dataChanged,
        this,
        [this] {
            refreshRangeClipboardState();
            updateEditActions();
        });
    registerView_->horizontalHeader()->setContextMenuPolicy(
        Qt::CustomContextMenu);
    fieldView_->horizontalHeader()->setContextMenuPolicy(
        Qt::CustomContextMenu);
    connect(
        registerView_->horizontalHeader(),
        &QHeaderView::customContextMenuRequested,
        this,
        [this](const QPoint& position) {
            showTableHeaderContextMenu(
                registerView_, position, true);
        });
    connect(
        fieldView_->horizontalHeader(),
        &QHeaderView::customContextMenuRequested,
        this,
        [this](const QPoint& position) {
            showTableHeaderContextMenu(
                fieldView_, position, false);
        });
    connect(
        editorSplitter_,
        &QSplitter::splitterMoved,
        this,
        [this] {
            if (
                ignoreProgrammaticEditorSplitterMoves_) {
                return;
            }
            if (compactLayout_ || enumOnlyEditorLayout_ ||
                !WorkbenchControls::panelRequestedVisible(fieldPanel_)) {
                return;
            }
            preserveRestoredEditorState_ =
                false;
            expandedEditorSplitterState_ =
                editorSplitter_->saveState();
            const QList<int> sizes =
                editorSplitter_->sizes();
            if (sizes.size() == 2 &&
                sizes[0] + sizes[1] > 0) {
                expandedEditorLowerFraction_ =
                    static_cast<double>(
                        sizes[1]) /
                    static_cast<double>(
                        sizes[0] + sizes[1]);
            }
        });
    connect(
        qApp, &QApplication::focusChanged,
        this, [this](
                  QWidget*,
                  QWidget* current) {
            if (focusBelongsToWidgetOutsidePopup(
                    current,
                    hierarchyView_)) {
                lastCommandView_ =
                    hierarchyView_;
            } else if (focusBelongsToWidgetOutsidePopup(
                    current, enumView_)) {
                fieldEditContextActive_ =
                    false;
                lastCellTable_ =
                    enumView_;
                lastCommandView_ =
                    enumView_;
            } else if (
                focusBelongsToWidgetOutsidePopup(
                    current, fieldPanel_)) {
                fieldEditContextActive_ =
                    true;
                lastCommandView_ =
                    fieldView_;
                if (focusBelongsToWidgetOutsidePopup(
                        current, fieldView_)) {
                    lastCellTable_ =
                        fieldView_;
                }
            } else if (
                focusBelongsToWidgetOutsidePopup(
                    current,
                    registerView_)) {
                fieldEditContextActive_ =
                    false;
                lastCellTable_ =
                    registerView_;
                lastCommandView_ =
                    registerView_;
            } else if (
                focusBelongsToWidgetOutsidePopup(
                    current,
                    problemsView_)) {
                lastCommandView_ =
                    problemsView_;
            } else if (
                focusBelongsToWidgetOutsidePopup(
                    current,
                    generatedView_)) {
                lastCommandView_ =
                    generatedView_;
            } else if (
                focusBelongsToWidgetOutsidePopup(
                    current,
                    diffView_)) {
                lastCommandView_ =
                    diffView_;
            }
            QTimer::singleShot(
                0, this,
                &MainWindow::updateEditActions);
        });
    connect(&controller_, &ProjectController::projectChanged, this, [this] {
        synchronizeDerivedRefreshContext();
        clearInlineFailure();
        searchRefreshPending_ =
            globalSearchEdit_ != nullptr &&
            !globalSearchEdit_
                 ->text()
                 .trimmed()
                 .isEmpty();
        if (!searchRefreshPending_) {
            searchQuery_.clear();
            searchResults_.clear();
            searchResultLabels_.clear();
            searchResultIndex_ = -1;
        }
        searchCompletionModel_->clear();
        searchResultLabel_->clear();
        requestProjectRefresh();
    });
    connect(&controller_, &ProjectController::diagnosticsChanged, this, [this] {
        synchronizeDerivedRefreshContext();
        generateAction_->setEnabled(controller_.manifest() && controller_.workspace() && !controller_.hasProjectErrors());
        rebuildInlineDiagnosticIndex();
        requestDerivedRefresh(true, false);
    });
    connect(&controller_, &ProjectController::generationChanged, this,
            &MainWindow::refreshGenerated);
    connect(qApp, &QApplication::focusChanged, this, [this] {
        if (controller_.hasExternalProjectChange()) QTimer::singleShot(0,this,&MainWindow::adoptExternalRevisionIfClean);
    });
    connect(
        &controller_,
        &ProjectController::editStateChanged,
        this,
        [this] {
            updateEditActions();
            updateRecoveryPresentation();
            if (controller_.hasExternalProjectChange()) QTimer::singleShot(0,this,&MainWindow::adoptExternalRevisionIfClean);
        });
    const auto requestDiff = [this] { requestDerivedRefresh(false, true); };
    connect(&controller_, &ProjectController::comparisonChanged,
            this, requestDiff);
    connect(&controller_, &ProjectController::syncStatusChanged, this,
            [this](const QString& text) {
                statusBar()->showMessage(text);
                updateOutputStatus(text);
                WorkbenchControls::dismissMessage(centralWidget());
                if (text == QStringLiteral("Project saved; generating XLSX")) {
                    WorkbenchControls::successMessage(centralWidget(), QStringLiteral("Project saved"), text);
                } else if (text.startsWith(QStringLiteral("Generated ")) &&
                           text.endsWith(QStringLiteral(" read-only artifact(s)"))) {
                    WorkbenchControls::successMessage(centralWidget(), QStringLiteral("Generated"), text);
                }
            });
    connect(
        statusBar(),
        &QStatusBar::messageChanged,
        this,
        [this](const QString& message) {
            const QStringList failurePrefixes{
                QStringLiteral("Cannot "),
                QStringLiteral("Paste skipped"),
                QStringLiteral("Paste cancelled"),
                QStringLiteral("Edit rejected"),
                QStringLiteral("Select "),
                QStringLiteral("Clear the "),
                QStringLiteral("Field move is "),
                QStringLiteral("Only top-level "),
                QStringLiteral("The moving field "),
                QStringLiteral("Add a page first")};
            if (std::ranges::any_of(
                    failurePrefixes,
                    [&message](const QString& prefix) {
                        return message.startsWith(prefix);
                    })) {
                showInlineFailure(message);
            }
        });
    connect(
        &controller_,
        &ProjectController::
            externalProjectChangeChanged,
        this,
        [this] {
            if (controller_.
                    hasExternalProjectChange()) {
                QWidget* focus =
                    QApplication::focusWidget();
                const bool navigationControl =
                    focusBelongsToWidgetOutsidePopup(
                        focus,
                        globalSearchEdit_) ||
                    focusBelongsToWidgetOutsidePopup(
                        focus,
                        tagFilter_);
                const bool tableEditor =
                    qobject_cast<QLineEdit*>(
                        focus) != nullptr &&
                    (focusBelongsToWidgetOutsidePopup(
                         focus,
                         hierarchyView_) ||
                     focusBelongsToWidgetOutsidePopup(
                         focus,
                         registerView_) ||
                     focusBelongsToWidgetOutsidePopup(
                         focus,
                         fieldView_) ||
                     focusBelongsToWidgetOutsidePopup(
                         focus,
                         enumView_));
                const bool contextEditor =
                    focus == pageBaseEdit_ ||
                    focus == pageWidthEdit_ ||
                    focus ==
                        pageDescriptionEdit_ ||
                    focus == blockBaseEdit_ ||
                    focus == blockSizeEdit_ ||
                    focus ==
                        blockDescriptionEdit_;
                if (!navigationControl &&
                    (tableEditor ||
                     contextEditor ||
                     focusUsesChoiceEditor(
                         focus))) {
                    controller_.
                        deferExternalProjectReload();
                }
            }
            updateEditActions();
            updateExternalDecisionBar();
            updateBottomPanelVisibility();
            updateOutputStatus();
            QTimer::singleShot(0,this,&MainWindow::adoptExternalRevisionIfClean);
        });
    connect(
        &controller_,
        &ProjectController::
            externalProjectSaveConflict,
        this,
        &MainWindow::
            resolveExternalProjectSaveConflict);
    connect(&controller_, &ProjectController::recoveryDraftStatusChanged, this,
            [this](const QString& text) {
                statusBar()->showMessage(
                    text, 5000);
                updateRecoveryPresentation(
                    text);
            });
    connect(favoriteToggleButton_, &QToolButton::clicked,
            this, &MainWindow::toggleFavoriteObject);
    connect(
        quickNavigationMenu_,
        &QMenu::aboutToShow,
        this,
        [this] {
            if (auxiliaryNavigationBlocked_ ||
                !commitActiveEditor()) {
                QTimer::singleShot(
                    0,
                    quickNavigationMenu_,
                    &QMenu::close);
                return;
            }
            rebuildQuickNavigationMenu();
        });
    connect(hierarchyView_->selectionModel(), &QItemSelectionModel::currentChanged, this,
            [this](const QModelIndex& current) {
                if (refreshing_) {
                    return;
                }
                if (hierarchyInteractionBlocked_) {
                    QTimer::singleShot(
                        0, this,
                        [this] {
                            if (hierarchyInteractionBlocked_) {
                                populateHierarchy();
                            }
                        });
                    return;
                }
                selectedAddressId_ = current.data(addressIdRole).toString().toUtf8().toStdString();
                selectedBlockId_ = current.data(blockIdRole).toString().toUtf8().toStdString();
                selectedRegisterId_.clear();
                selectedFieldId_.clear();
                openFieldsRegisterId_.clear();
                const std::string objectId =
                    current.data(objectIdRole).toString().toUtf8().toStdString();
                activeNavigationObjectId_ = objectId;
                updateContextBar();
                populateRegisters();
                const auto* workspace = controller_.workspace();
                addSelectedObjectToRecent();
                updateFavoritePresentation();
                if (workspace != nullptr && objectId == workspace->id) {
                    setCurrentSource({});
                } else if (const auto* block = findBlock(selectedBlockId_)) {
                    setCurrentSource(block->source);
                } else if (const auto* page = findAddressSpace(selectedAddressId_)) {
                    setCurrentSource(page->source);
                } else {
                    setCurrentSource({});
                }
                updateHierarchyAddAction();
                updateEditActions();
            });
    connect(registerView_->selectionModel(), &QItemSelectionModel::currentChanged, this,
            [this](const QModelIndex& current) {
                if (refreshing_) {
                    return;
                }
                if (current.data(addRowRole).toBool()) {
                    selectedRegisterId_.clear();
                    selectedFieldId_.clear();
                    openFieldsRegisterId_.clear();
                    populateFields(nullptr);
                    setCurrentSource({});
                    updateEditActions();
                    return;
                }
                const QModelIndex first = registerModel_->index(current.row(), 0);
                const std::string nextRegisterId =
                    first.data(objectIdRole).toString().toUtf8().toStdString();
                if (nextRegisterId != selectedRegisterId_) {
                    selectedFieldId_.clear();
                    if (openFieldsRegisterId_ != nextRegisterId) {
                        const std::string closedRegisterId = openFieldsRegisterId_;
                        openFieldsRegisterId_.clear();
                        updateFieldsAction(closedRegisterId);
                    }
                }
                selectedRegisterId_ = nextRegisterId;
                activeNavigationObjectId_ = selectedRegisterId_;
                addSelectedObjectToRecent();
                updateFavoritePresentation();
                const regmap::Register* reg = findRegister(selectedRegisterId_);
                populateFields(reg);
                setCurrentSource(reg == nullptr ? regmap::SourceLocation{} : reg->source);
                updateContextBar();
                updateEditActions();
            });
    connect(
        registerView_->selectionModel(),
        &QItemSelectionModel::selectionChanged,
        this,
        [this] {
            if (!refreshing_) {
                updateRowSelectionPresentation();
                updateEditActions();
            }
        });
    connect(fieldView_->selectionModel(), &QItemSelectionModel::currentChanged, this,
            [this](const QModelIndex& current) {
                if (refreshing_) {
                    return;
                }
                if (current.data(addRowRole).toBool()) {
                    selectedFieldId_.clear();
                    const auto* reg =
                        findRegister(selectedRegisterId_);
                    bitfieldView_->setRegister(reg);
                    populateEnumValues(reg, nullptr);
                    setCurrentSource(
                        reg == nullptr
                            ? regmap::SourceLocation{}
                            : reg->source);
                    updateEditActions();
                    return;
                }
                const QModelIndex first = fieldModel_->index(current.row(), 0);
                selectedFieldId_ = first.data(objectIdRole).toString().toUtf8().toStdString();
                const regmap::Register* reg = findRegister(selectedRegisterId_);
                const regmap::Field* field =
                    reg == nullptr ? nullptr : findField(*reg, selectedFieldId_);
                const regmap::Field* parent =
                    reg == nullptr
                        ? nullptr
                        : parentFieldOf(
                              reg->fields,
                              selectedFieldId_);
                if (parent != nullptr) {
                    bitfieldView_->setFieldContainer(
                        parent, field);
                    const QString parentPath =
                        fieldModel_->index(
                            current.row(),
                            fieldParentColumn)
                            .data()
                            .toString();
                    fieldContextLabel_->setText(
                        QStringLiteral(
                            "Fields — %1 · %2.%3 · member bits are local to %2")
                            .arg(
                                reg == nullptr
                                    ? QString{}
                                    : fromUtf8(reg->name),
                                parentPath,
                                field == nullptr
                                    ? QString{}
                                    : fromUtf8(field->name)));
                } else {
                    bitfieldView_->setRegister(reg);
                    bitfieldView_->setSelectedField(field);
                    if (reg != nullptr) {
                        fieldContextLabel_->setText(
                            QStringLiteral(
                                "Fields — %1 · top-level Register bits")
                                .arg(fromUtf8(reg->name)));
                    }
                }
                populateEnumValues(reg, field);
                setCurrentSource(field == nullptr ? regmap::SourceLocation{} : field->source);
                updateEditActions();
            });
    connect(
        fieldView_->selectionModel(),
        &QItemSelectionModel::selectionChanged,
        this,
        [this] {
            if (!refreshing_) {
                updateRowSelectionPresentation();
                updateEditActions();
            }
        });
    connect(registerView_->selectionModel(),
            &QItemSelectionModel::selectionChanged, this,
            [this] {
                if (!refreshing_) {
                    updateRowSelectionPresentation();
                    updateEditActions();
                }
            });
    connect(fieldView_->selectionModel(),
            &QItemSelectionModel::selectionChanged, this,
            [this] {
                if (!refreshing_) {
                    updateRowSelectionPresentation();
                    updateEditActions();
                }
            });
    connect(enumView_->selectionModel(), &QItemSelectionModel::currentChanged, this,
            [this](const QModelIndex& index) {
                if (refreshing_ || !enumView_->hasFocus()) return;
                const auto* workspace = controller_.workspace();
                const auto id = index.data(objectIdRole).toString().toStdString();
                const auto* value = workspace && !id.empty() ? regmap::findEnumValue(*workspace, id) : nullptr;
                setCurrentSource(value ? value->source : regmap::SourceLocation{});
            });
    connect(enumView_->selectionModel(),
            &QItemSelectionModel::selectionChanged, this,
            [this] {
                if (!refreshing_) {
                    updateRowSelectionPresentation();
                    updateEditActions();
                }
            });
    connect(bitfieldView_, &BitfieldView::fieldActivated, this,
            [this](const QString& id) {
                if (auxiliaryNavigationBlocked_ ||
                    !commitActiveEditor()) {
                    return;
                }
                selectField(id.toUtf8().toStdString());
            });
    connect(bitfieldView_, &BitfieldView::fieldDragPreview, this,
            [this](const QString&, std::uint32_t lsb, std::uint32_t msb) {
                statusBar()->showMessage(QStringLiteral("Moving field [%1:%2]").arg(msb).arg(lsb));
            });
    connect(
        bitfieldView_,
        &BitfieldView::fieldDragCancelled,
        this,
        [this](const QString&) {
            statusBar()->showMessage(
                QStringLiteral(
                    "Field move cancelled · no bits changed"),
                3500);
        });
    connect(bitfieldView_, &BitfieldView::fieldMoveRequested, this,
            [this](const QString& id, std::uint32_t lsb, std::uint32_t msb) {
                if (auxiliaryNavigationBlocked_ ||
                    !commitActiveEditor()) {
                    return;
                }
                moveField(id.toUtf8().toStdString(), lsb, msb);
            });
    connect(
        fieldBatchEditButton_,
        &QToolButton::clicked,
        this,
        &MainWindow::batchEditSelectedFields);
    connect(closeFieldsButton_, &QPushButton::clicked, this, [this] {
        if (auxiliaryNavigationBlocked_ ||
            !commitActiveEditor()) {
            return;
        }
        closeFields();
    });

    connect(hierarchyAddButton_, &QPushButton::clicked, this, [this] {
        if (hierarchyInteractionBlocked_) return;
        const auto* workspace =
            controller_.workspace();
        if (workspace == nullptr) {
            return;
        }
        if (workspace->addressSpaces
                .empty()) {
            addFirstRegister();
            return;
        }
        const QModelIndex current = hierarchyView_->currentIndex();
        if (current.isValid() && !current.data(blockIdRole).toString().isEmpty()) {
            addRegister();
            return;
        }
        if (current.isValid() && !current.data(addressIdRole).toString().isEmpty()) {
            addBlock();
            return;
        }
        addAddressSpace();
    });

    connect(registerView_, &QTableView::clicked, this, [this](const QModelIndex& index) {
        if (index.data(addRowRole).toBool()) {
            if (index.column() == registerNameColumn) {
                addRegister();
            }
            return;
        }
        if (index.data(openFieldsRole).toBool()) {
            openFieldsAt(index);
            return;
        }
    });
    connect(registerView_, &QTableView::doubleClicked, this,
            [this](const QModelIndex& index) {
                if (index.column() ==
                    registerLocationColumn) {
                    openRegisterLocationAt(
                        index);
                    return;
                }
                if (index.column() != registerTagsColumn &&
                    index.column() != registerAccessColumn) {
                    return;
                }
                const QPersistentModelIndex target(index);
                QTimer::singleShot(0, this, [this, target] {
                    if (!target.isValid()) {
                        return;
                    }
                    if (target.column() == registerTagsColumn) {
                        editRegisterTags(target);
                    } else {
                        editRegisterAccess(target);
                    }
                });
    });
    connect(fieldView_, &QTableView::clicked, this, [this](const QModelIndex& index) {
        if (index.data(addRowRole).toBool()) {
            if (index.column() == fieldNameColumn) {
                addField();
            }
        }
    });
    connect(enumView_, &QTableView::clicked, this, [this](const QModelIndex& index) {
        if (index.data(addRowRole).toBool()) {
            if (index.column() == enumNameColumn) {
                addEnumValueAction_->trigger();
            }
        }
    });
    connect(enumView_, &QWidget::customContextMenuRequested, this, [this](const QPoint& position) {
        if (tableInteractionBlocked_ ||
            !commitActiveEditor()) {
            return;
        }
        const QModelIndex index = enumView_->indexAt(position);
        if (!index.isValid()) {
            return;
        }
        if (index.data(addRowRole).toBool()) {
            const std::unique_ptr<QMenu> ownedMenu(WorkbenchControls::menu(this));
            QMenu& menu = *ownedMenu;
            menu.setObjectName(
                QStringLiteral("enumAddRowContextMenu"));
            auto* add = menu.addAction(addEnumValueAction_->text());
            add->setObjectName(QStringLiteral("addEnumValueContextAction"));
            if (menu.exec(enumView_->viewport()->mapToGlobal(position)) == add)
                addEnumValueAction_->trigger();
            return;
        }
        const QModelIndex
            contextCurrent =
                prepareContextSelection(
                    enumView_, index);
        enumView_->selectionModel()
            ->setCurrentIndex(
                contextCurrent,
                QItemSelectionModel::
                    NoUpdate);
        lastCommandView_ =
            enumView_;
        updateEditActions();
        const std::string id = index.data(objectIdRole).toString().toUtf8().toStdString();
        if (id.empty()) {
            return;
        }
        const auto* workspace = controller_.workspace();
        const auto* enumValue =
            workspace == nullptr ? nullptr : regmap::findEnumValue(*workspace, id);
        if (enumValue == nullptr) {
            return;
        }
        const std::size_t selectedCount =
            selectedEnumValueIds()
                .size();
        const std::unique_ptr<QMenu> ownedMenu(WorkbenchControls::menu(this));
        QMenu& menu = *ownedMenu;
        menu.setObjectName(QStringLiteral("enumContextMenu"));
        menu.setToolTipsVisible(true);
        addObjectContextActions(menu, id, enumValue->source);
        menu.addAction(copyAction_);
        menu.addAction(pasteAction_);
        menu.addSeparator();
        QAction* remove =
            menu.addAction(
                selectedCount > 1
                    ? QStringLiteral(
                          "Delete %1 Selected Enum Values")
                          .arg(
                              selectedCount)
                    : QStringLiteral(
                          "Delete Enum Value"));
        remove->setObjectName(QStringLiteral("deleteEnumValueAction"));
        QAction* chosen =
            menu.exec(
                enumView_->viewport()
                    ->mapToGlobal(
                        position));
        lastCommandView_ =
            enumView_;
        updateEditActions();
        if (chosen != remove) {
            if (chosen == nullptr) {
                QTimer::singleShot(
                    0,
                    enumView_,
                    [this,
                     view = enumView_] {
                        if (QApplication::
                                activePopupWidget() !=
                            nullptr) {
                            return;
                        }
                        view->window()
                            ->activateWindow();
                        view->setFocus(
                            Qt::
                                OtherFocusReason);
                        lastCommandView_ =
                            view;
                        updateEditActions();
                    });
            }
            return;
        }
        const auto selectedValues =
            selectedEnumValueIds();
        if (selectedValues.size() >
            1) {
            deleteSelectedEnumValues(
                selectedValues);
        } else {
            deleteEnumValue(id);
        }
    });
    connect(hierarchyView_, &QWidget::customContextMenuRequested, this,
            &MainWindow::showHierarchyContextMenu);
    connect(registerView_, &QWidget::customContextMenuRequested, this,
            &MainWindow::showRegisterContextMenu);
    connect(fieldView_, &QWidget::customContextMenuRequested, this,
            &MainWindow::showFieldContextMenu);
    connect(
        tagFilter_,
        &QComboBox::currentIndexChanged,
        this,
        &MainWindow::applyTagFilterSelection);
    connect(
        tagFilter_,
        &QComboBox::activated,
        this,
        [this](int index) {
            if (index < 0) {
                restoreTagFilterEditor();
                return;
            }
            const std::string candidate =
                index == 0
                ? std::string{}
                : tagFilter_->itemText(index)
                      .toUtf8()
                      .toStdString();
            if (candidate ==
                selectedTagFilter_) {
                restoreTagFilterEditor();
            } else {
                applyTagFilterSelection(
                    index);
            }
        });
    if (tagFilterCompleter_ != nullptr) {
        connect(
            tagFilterCompleter_,
            QOverload<const QString&>::of(
                &QCompleter::activated),
            this,
            [this](const QString& candidate) {
                int exactIndex = -1;
                for (int index = 0;
                     index < tagFilter_->count();
                     ++index) {
                    if (tagFilter_->itemText(index)
                            .compare(
                                candidate,
                                Qt::CaseInsensitive) ==
                        0) {
                        exactIndex = index;
                        break;
                    }
                }
                if (exactIndex < 0) {
                    restoreTagFilterEditor();
                    return;
                }
                const std::string selected =
                    exactIndex == 0
                    ? std::string{}
                    : tagFilter_->itemText(
                          exactIndex)
                          .toUtf8()
                          .toStdString();
                if (selected ==
                    selectedTagFilter_) {
                    restoreTagFilterEditor();
                } else if (
                    tagFilter_->currentIndex() ==
                    exactIndex) {
                    applyTagFilterSelection(
                        exactIndex);
                } else {
                    tagFilter_->setCurrentIndex(
                        exactIndex);
                }
            });
    }
    if (auto* editor =
            tagFilter_->lineEdit()) {
        connect(
            editor,
            &QLineEdit::textEdited,
            this,
            [this](const QString& text) {
                if (tagFilterCompleter_ ==
                        nullptr) {
                    return;
                }
                tagFilterCompleter_
                    ->setCompletionPrefix(
                        text.trimmed());
                tagFilterCompleter_
                    ->complete();
            });
        connect(
            editor,
            &QLineEdit::returnPressed,
            this,
            &MainWindow::commitTagFilterEditor);
        connect(
            editor,
            &QLineEdit::editingFinished,
            this,
            [this] {
                QTimer::singleShot(
                    0,
                    this,
                    [this] {
                        QWidget* popup =
                            QApplication::
                                activePopupWidget();
                        if (popup != nullptr &&
                            (popup ==
                                 tagFilter_
                                     ->view()
                                     ->window() ||
                             (tagFilterCompleter_ !=
                                  nullptr &&
                              popup ==
                                  tagFilterCompleter_
                                      ->popup()
                                      ->window()))) {
                            return;
                        }
                        restoreTagFilterEditor();
                    });
            });
    }
    connect(pageBaseEdit_, &QLineEdit::editingFinished, this, [this] {
        const std::string id =
            pageBaseEdit_->property("objectId").toString().toUtf8().toStdString();
        if (const auto* page = findAddressSpace(id)) {
            applyPropertyEdit(page->id, "base", pageBaseEdit_->text());
        }
    });
    connect(blockBaseEdit_, &QLineEdit::editingFinished, this, [this] {
        const std::string id =
            blockBaseEdit_->property("objectId").toString().toUtf8().toStdString();
        if (const auto* block = findBlock(id)) {
            applyPropertyEdit(block->id, "base", blockBaseEdit_->text());
        }
    });
    connect(pageWidthEdit_, &QLineEdit::editingFinished, this, [this] {
        const std::string id =
            pageWidthEdit_->property("objectId").toString().toUtf8().toStdString();
        if (const auto* page = findAddressSpace(id)) {
            applyPropertyEdit(page->id, "address_width", pageWidthEdit_->text());
        }
    });
    connect(pageDescriptionEdit_, &QLineEdit::editingFinished, this, [this] {
        const std::string id =
            pageDescriptionEdit_->property("objectId").toString().toUtf8().toStdString();
        if (const auto* page = findAddressSpace(id)) {
            applyPropertyEdit(page->id, "description", pageDescriptionEdit_->text());
        }
    });
    connect(blockSizeEdit_, &QLineEdit::editingFinished, this, [this] {
        const std::string id =
            blockSizeEdit_->property("objectId").toString().toUtf8().toStdString();
        if (const auto* block = findBlock(id)) {
            applyPropertyEdit(block->id, "size", blockSizeEdit_->text());
        }
    });
    connect(blockDescriptionEdit_, &QLineEdit::editingFinished, this, [this] {
        const std::string id =
            blockDescriptionEdit_->property("objectId").toString().toUtf8().toStdString();
        if (const auto* block = findBlock(id)) {
            applyPropertyEdit(block->id, "description", blockDescriptionEdit_->text());
        }
    });
    connect(problemsView_, &QTableView::doubleClicked,
            this, &MainWindow::activateProblemIndex);
    connect(generatedView_, &QTableView::doubleClicked,
            this, &MainWindow::activateGeneratedIndex);
    connect(diffView_, &QTableView::doubleClicked,
            this, &MainWindow::activateDiffIndex);
    connect(problemsView_, &QWidget::customContextMenuRequested,
            this, &MainWindow::showProblemContextMenu);
    connect(generatedView_, &QWidget::customContextMenuRequested,
            this, &MainWindow::showGeneratedContextMenu);
    connect(diffView_, &QWidget::customContextMenuRequested,
            this, &MainWindow::showDiffContextMenu);
    connect(previewExternalButton_, &QPushButton::clicked,
            this, [this] { previewExternalSelection(false); });
    connect(acceptExternalButton_, &QPushButton::clicked,
            this, [this] { acceptExternalSelection(false); });
    connect(rejectExternalButton_, &QPushButton::clicked,
            this, [this] { rejectExternalSelection(false); });
    connect(acceptAllExternalButton_, &QPushButton::clicked,
            this, [this] { acceptExternalSelection(true); });
    connect(rejectAllExternalButton_, &QPushButton::clicked,
            this, [this] { rejectExternalSelection(true); });
    connect(diffView_->selectionModel(),
            &QItemSelectionModel::selectionChanged,
            this,
            [this] { updateExternalDecisionBar(); });
    for (QTableView* resultView :
         {problemsView_,
          generatedView_,
          diffView_}) {
        const auto updateResultContext =
            [this, resultView] {
                if (refreshing_) {
                    return;
                }
                lastCommandView_ =
                    resultView;
                updateEditActions();
            };
        connect(
            resultView
                ->selectionModel(),
            &QItemSelectionModel::
                currentChanged,
            this,
            [updateResultContext](
                const QModelIndex&,
                const QModelIndex&) {
                updateResultContext();
            });
        connect(
            resultView
                ->selectionModel(),
            &QItemSelectionModel::
                selectionChanged,
            this,
            [updateResultContext](
                const QItemSelection&,
                const QItemSelection&) {
                updateResultContext();
            });
    }

    const auto addResultActivationShortcuts =
        [this](QTableView* view,
               auto activation) {
            for (const int key :
                 {Qt::Key_Return, Qt::Key_Enter}) {
                auto* shortcut =
                    new QShortcut(
                        QKeySequence(key),
                        view);
                shortcut->setContext(
                    Qt::WidgetWithChildrenShortcut);
                connect(
                    shortcut,
                    &QShortcut::activated,
                    this,
                    [view, activation] {
                        if (view->currentIndex().isValid()) {
                            activation(
                                view->currentIndex());
                        }
                    });
            }
        };
    addResultActivationShortcuts(
        problemsView_,
        [this](const QModelIndex& index) {
            activateProblemIndex(index);
        });
    addResultActivationShortcuts(
        generatedView_,
        [this](const QModelIndex& index) {
            activateGeneratedIndex(index);
        });
    addResultActivationShortcuts(
        diffView_,
        [this](const QModelIndex& index) {
            activateDiffIndex(index);
        });

    auto* closeDetailsShortcut =
        new QShortcut(
            QKeySequence::Cancel,
            fieldPanel_);
    closeDetailsShortcut->setObjectName(
        QStringLiteral("closeDetailsShortcut"));
    closeDetailsShortcut->setContext(
        Qt::WidgetWithChildrenShortcut);
    connect(
        closeDetailsShortcut,
        &QShortcut::activated,
        this,
        [this] {
            QWidget* focus =
                QApplication::focusWidget();
            if (qobject_cast<QLineEdit*>(focus) != nullptr ||
                focusUsesChoiceEditor(focus)) {
                return;
            }
            closeFields();
            registerView_->setFocus(
                Qt::ShortcutFocusReason);
            statusBar()->showMessage(
                QStringLiteral("Register details closed"),
                2000);
        });

    const auto handleModelEdit = [this](QStandardItem* changedItem) {
        if (refreshing_ || changedItem == nullptr) {
            return;
        }
        const std::string objectId =
            changedItem->data(objectIdRole).toString().toUtf8().toStdString();
        const std::string property =
            changedItem->data(propertyRole).toString().toUtf8().toStdString();
        if (!objectId.empty() && !property.empty()) {
            {
                const QScopedValueRollback editGuard(modelEditInProgress_, true);
                applyPropertyEdit(
                    objectId, property,
                    changedItem->text());
            }
            if (refreshPending_) {
                QTimer::singleShot(0, this, [this] {
                    if (modelEditInProgress_ || !refreshPending_) {
                        return;
                    }
                    refreshPending_ = false;
                    refreshProject();
                });
            }
        }
    };
    connect(hierarchyModel_, &QStandardItemModel::itemChanged, this, handleModelEdit);
    connect(registerModel_, &QStandardItemModel::itemChanged, this, handleModelEdit);
    connect(fieldModel_, &QStandardItemModel::itemChanged, this, handleModelEdit);
    connect(enumModel_, &QStandardItemModel::itemChanged, this, handleModelEdit);
}

bool MainWindow::commitActiveEditor()
{
    activeEditorCommitRejected_ = false;
    QWidget* focused = QApplication::focusWidget();
    QLineEdit* contextEditor =
        qobject_cast<QLineEdit*>(focused);
    if (contextEditor != pageBaseEdit_ &&
        contextEditor != pageWidthEdit_ &&
        contextEditor != pageDescriptionEdit_ &&
        contextEditor != blockBaseEdit_ &&
        contextEditor != blockSizeEdit_ &&
        contextEditor != blockDescriptionEdit_) {
        contextEditor = nullptr;
    }
    QAbstractItemView* ownerView = nullptr;
    if (focusBelongsToWidgetOutsidePopup(
            focused, enumView_)) {
        ownerView = enumView_;
    } else if (
        focusBelongsToWidgetOutsidePopup(
            focused, fieldView_)) {
        ownerView = fieldView_;
    } else if (
        focusBelongsToWidgetOutsidePopup(
            focused, registerView_)) {
        ownerView = registerView_;
    } else if (
        focusBelongsToWidgetOutsidePopup(
            focused, hierarchyView_)) {
        ownerView = hierarchyView_;
    }
    QComboBox* combo = nullptr;
    for (QWidget* current = focused; current != nullptr;
         current = current->parentWidget()) {
        combo = qobject_cast<QComboBox*>(current);
        if (combo != nullptr) {
            break;
        }
    }
    const auto preflightTableEdit =
        [this, ownerView](
            const QString& value) {
        if (ownerView == nullptr) {
            return PropertyEditResult{
                PropertyEditStatus::
                    unchanged,
                {}};
        }
        const QModelIndex current =
            ownerView->currentIndex();
        const std::string objectId =
            current.data(objectIdRole)
                .toString()
                .toUtf8()
                .toStdString();
        const std::string property =
            current.data(propertyRole)
                .toString()
                .toUtf8()
                .toStdString();
        if (!current.isValid() ||
            objectId.empty() ||
            property.empty()) {
            return PropertyEditResult{
                PropertyEditStatus::
                    unchanged,
                {}};
        }
        return applyPropertyEdit(
            objectId,
            property,
            value,
            false,
            false);
    };
    const auto cancelTableEditor =
        [](QWidget* editor) {
        const QPointer<QWidget> guarded(
            editor);
        if (guarded == nullptr) {
            return;
        }
        QKeyEvent escape(
            QEvent::KeyPress,
            Qt::Key_Escape,
            Qt::NoModifier);
        QCoreApplication::sendEvent(
            guarded,
            &escape);
    };
    if (combo != nullptr) {
        const QScopedValueRollback commitGuard(committingActiveEditor_, true);
        combo->clearFocus();
    } else if (auto* edit = qobject_cast<QLineEdit*>(focused)) {
        const QScopedValueRollback commitGuard(committingActiveEditor_, true);
        if (ownerView != nullptr) {
            const PropertyEditResult preflight =
                preflightTableEdit(
                    edit->text());
            if (preflight.status ==
                PropertyEditStatus::
                    rejected) {
                activeEditorCommitRejected_ =
                    true;
                statusBar()->showMessage(
                    QStringLiteral(
                        "Edit rejected: expected %1")
                        .arg(
                            preflight
                                .expectation),
                    5000);
                cancelTableEditor(edit);
                requestProjectRefresh();
                ownerView->setFocus(
                    Qt::OtherFocusReason);
                return false;
            }
        }
        edit->clearFocus();
    }
    if (activeEditorCommitRejected_ && ownerView != nullptr) {
        const QPointer<QAbstractItemView> guardedView(ownerView);
        ownerView->setFocus(Qt::OtherFocusReason);
        QTimer::singleShot(0, this, [guardedView] {
            if (guardedView != nullptr) {
                guardedView->setFocus(Qt::OtherFocusReason);
            }
        });
    } else if (
        activeEditorCommitRejected_ &&
        contextEditor != nullptr) {
        const QPointer<QLineEdit> guardedEditor(
            contextEditor);
        QTimer::singleShot(0, this, [guardedEditor] {
            if (guardedEditor != nullptr) {
                guardedEditor->setFocus(
                    Qt::OtherFocusReason);
                guardedEditor->selectAll();
            }
        });
    }
    return !activeEditorCommitRejected_;
}

bool MainWindow::eventFilter(
    QObject* watched,
    QEvent* event)
{
    if (watched == diffView_ && event->type() == QEvent::Show)
        QTimer::singleShot(0, this, &MainWindow::refreshChangeDetails);
    if (watched->property("requiresEditorCommit").toBool() &&
        event->type() == QEvent::MouseButtonPress && !commitActiveEditor()) {
        event->accept();
        return true;
    }
    const auto isViewportOf =
        [watched](const QAbstractItemView* view) {
            return view != nullptr &&
                watched == view->viewport();
        };
    QAbstractItemView* searchPopup =
        searchCompleter_ == nullptr
        ? nullptr
        : searchCompleter_->popup();
    const bool searchCommandSurface =
        watched == globalSearchEdit_ ||
        watched == searchPopup ||
        isViewportOf(searchPopup);
    QAbstractItemView* tagFilterPopup =
        tagFilterCompleter_ == nullptr
        ? nullptr
        : tagFilterCompleter_->popup();
    const bool tagFilterCommandSurface =
        watched == tagFilter_ ||
        (tagFilter_ != nullptr &&
         watched == tagFilter_->lineEdit()) ||
        watched == tagFilterPopup ||
        isViewportOf(tagFilterPopup);
    if (tagFilter_ != nullptr &&
        watched == tagFilter_->lineEdit() &&
        event != nullptr &&
        (event->type() ==
             QEvent::FocusIn ||
         event->type() ==
             QEvent::MouseButtonPress)) {
        const QPointer<QLineEdit> editor(
            tagFilter_->lineEdit());
        QTimer::singleShot(
            0,
            this,
            [editor] {
                if (editor != nullptr &&
                    editor->hasFocus()) {
                    editor->selectAll();
                }
            });
    }
    if (tagFilterCommandSurface &&
        event != nullptr &&
        event->type() ==
            QEvent::KeyPress) {
        auto* keyEvent =
            static_cast<QKeyEvent*>(
                event);
        if (keyEvent->key() ==
                Qt::Key_Escape &&
            keyEvent->modifiers() ==
                Qt::NoModifier) {
            restoreTagFilterEditor();
            tagFilter_->setFocus(
                Qt::ShortcutFocusReason);
            statusBar()->showMessage(
                QStringLiteral(
                    "Tag filter input cancelled · current filter kept"),
                3000);
            keyEvent->accept();
            return true;
        }
    }
    if (searchCommandSurface &&
        event != nullptr &&
        (event->type() ==
             QEvent::FocusIn ||
         event->type() ==
             QEvent::FocusOut ||
         event->type() ==
             QEvent::Show ||
         event->type() ==
             QEvent::Hide)) {
        QTimer::singleShot(
            0,
            this,
            &MainWindow::updateEditActions);
    }
    const bool clipboardCommandSurface =
        watched == hierarchyView_ ||
        isViewportOf(hierarchyView_) ||
        watched == registerView_ ||
        isViewportOf(registerView_) ||
        watched == fieldView_ ||
        isViewportOf(fieldView_) ||
        watched == enumView_ ||
        isViewportOf(enumView_) ||
        watched == problemsView_ ||
        isViewportOf(problemsView_) ||
        watched == generatedView_ ||
        isViewportOf(generatedView_) ||
        watched == diffView_ ||
        isViewportOf(diffView_);
    if (event != nullptr &&
        event->type() ==
            QEvent::KeyPress &&
        clipboardCommandSurface) {
        auto* keyEvent =
            static_cast<QKeyEvent*>(
                event);
        if (keyEvent->modifiers() ==
                Qt::ControlModifier &&
            ((keyEvent->key() ==
                  Qt::Key_C &&
              !copyAction_
                   ->isEnabled()) ||
             (keyEvent->key() ==
                  Qt::Key_V &&
              !pasteAction_
                   ->isEnabled()))) {
            const QAction* action =
                keyEvent->key() ==
                        Qt::Key_C
                ? copyAction_
                : pasteAction_;
            statusBar()->showMessage(
                (keyEvent->key() ==
                         Qt::Key_C
                     ? QStringLiteral(
                           "Copy skipped: ")
                     : QStringLiteral(
                           "Paste skipped: ")) +
                    action->toolTip(),
                5000);
            keyEvent->accept();
            return true;
        }
    }
    if (event != nullptr &&
        event->type() ==
            QEvent::DragEnter) {
        auto* drag =
            static_cast<
                QDragEnterEvent*>(event);
        if (droppedProjectPath(
                drag->mimeData())) {
            drag->acceptProposedAction();
            statusBar()->showMessage(
                QStringLiteral(
                    "Drop to open this register-map project"),
                3000);
            return true;
        }
    } else if (
        event != nullptr &&
        event->type() ==
            QEvent::DragMove) {
        auto* drag =
            static_cast<
                QDragMoveEvent*>(event);
        if (droppedProjectPath(
                drag->mimeData())) {
            drag->acceptProposedAction();
            return true;
        }
    } else if (
        event != nullptr &&
        event->type() ==
            QEvent::Drop) {
        auto* drop =
            static_cast<
                QDropEvent*>(event);
        if (droppedProjectPath(
                drop->mimeData())) {
            dropEvent(drop);
            return true;
        }
    }
    const bool resultViewport =
        isViewportOf(problemsView_) ||
        isViewportOf(generatedView_) ||
        isViewportOf(diffView_);
    const bool hierarchyInteraction =
        isViewportOf(hierarchyView_) || watched == hierarchyAddButton_;
    const bool editorTableViewport =
        isViewportOf(registerView_) ||
        isViewportOf(fieldView_) ||
        isViewportOf(enumView_);
    const bool directAuxiliaryInteraction =
        watched == bitfieldView_ ||
        watched == tagFilter_ ||
        (tagFilter_ != nullptr &&
         watched == tagFilter_->lineEdit()) ||
        watched == tagFilterPopup ||
        isViewportOf(tagFilterPopup) ||
        watched == closeFieldsButton_ ||
        watched ==
            favoriteToggleButton_ ||
        watched ==
            quickNavigationButton_ ||
        watched ==
            customizeBooleanValuesButton_ ||
        watched == retryOutputsButton_ ||
        watched ==
            fieldBatchEditButton_ ||
        watched ==
            resultsToggleButton_;
    const bool mouseActivation =
        event != nullptr &&
        (event->type() ==
             QEvent::MouseButtonPress ||
         event->type() ==
             QEvent::MouseButtonDblClick);
    if ((resultViewport ||
         hierarchyInteraction ||
         editorTableViewport ||
         directAuxiliaryInteraction) &&
        mouseActivation) {
        if ((resultViewport &&
             resultInteractionBlocked_) ||
            (hierarchyInteraction &&
             hierarchyInteractionBlocked_) ||
            (editorTableViewport &&
             tableInteractionBlocked_) ||
            (directAuxiliaryInteraction &&
             auxiliaryNavigationBlocked_)) {
            return true;
        }
        QWidget* focused =
            QApplication::focusWidget();
        QWidget* editorContext = nullptr;
        if (focusBelongsToWidgetOutsidePopup(
                focused,
                hierarchyView_)) {
            editorContext =
                hierarchyView_;
        } else if (
            focusBelongsToWidgetOutsidePopup(
                focused,
                registerView_)) {
            editorContext =
                registerView_;
        } else if (
            focusBelongsToWidgetOutsidePopup(
                focused,
                fieldView_)) {
            editorContext =
                fieldView_;
        } else if (
            focusBelongsToWidgetOutsidePopup(
                focused,
                enumView_)) {
            editorContext =
                enumView_;
        } else if (
            focused == pageBaseEdit_ ||
            focused == pageWidthEdit_ ||
            focused ==
                pageDescriptionEdit_ ||
            focused == blockBaseEdit_ ||
            focused == blockSizeEdit_ ||
            focused ==
                blockDescriptionEdit_) {
            editorContext = focused;
        }
        if (editorContext != nullptr &&
            !commitActiveEditor()) {
            if (resultViewport) {
                resultInteractionBlocked_ =
                    true;
            } else if (
                hierarchyInteraction) {
                hierarchyInteractionBlocked_ =
                    true;
            } else if (
                editorTableViewport) {
                tableInteractionBlocked_ =
                    true;
            } else {
                auxiliaryNavigationBlocked_ =
                    true;
            }
            const QPointer<QWidget>
                guardedEditorContext(
                    editorContext);
            QTimer::singleShot(
                QApplication::
                        doubleClickInterval() +
                    50,
                this,
                [this,
                 resultViewport,
                 hierarchyInteraction,
                 editorTableViewport,
                 guardedEditorContext] {
                    if (resultViewport) {
                        resultInteractionBlocked_ =
                            false;
                    } else if (
                        hierarchyInteraction) {
                        hierarchyInteractionBlocked_ =
                            false;
                        populateHierarchy();
                    } else if (
                        editorTableViewport) {
                        tableInteractionBlocked_ =
                            false;
                    } else {
                        auxiliaryNavigationBlocked_ =
                            false;
                    }
                    if (guardedEditorContext !=
                        nullptr) {
                        guardedEditorContext
                            ->setFocus(
                                Qt::
                                    OtherFocusReason);
                    }
                });
            return true;
        }
    }
    return QMainWindow::eventFilter(
        watched,
        event);
}

void MainWindow::restoreUiState()
{
    QSettings settings;
    if (deskGridManaged_) settings.beginGroup(QStringLiteral("DeskGrid"));
    const QByteArray geometry =
        settings.value(
                    QString::fromLatin1(
                        mainWindowGeometrySettingsKey))
            .toByteArray();
    if (!geometry.isEmpty()) {
        if (restoreGeometry(geometry)) {
            const QRect available =
                screen() == nullptr
                    ? QRect{}
                    : screen()
                          ->availableGeometry();
            if (available.isValid()) {
                QSize bounded = size()
                                    .boundedTo(
                                        available.size());
                bounded.setWidth(
                    std::max(640,
                             bounded.width()));
                bounded.setHeight(
                    std::max(480,
                             bounded.height()));
                resize(bounded);
                if (!available.intersects(
                        this->geometry())) {
                    move(available.center() -
                         QPoint(width() / 2,
                                height() / 2));
                }
            }
        }
    }
    const auto restoreSplitter =
        [&settings](QSplitter* splitter, const char* key) {
            const QByteArray state =
                settings.value(QString::fromLatin1(key))
                    .toByteArray();
            if (!state.isEmpty()) {
                static_cast<void>(
                    splitter->restoreState(state));
            }
        };
    restoreSplitter(
        workspaceSplitter_, workspaceSplitterSettingsKey);
    const QByteArray editorState =
        settings.value(
                    QString::fromLatin1(
                        editorSplitterSettingsKey))
            .toByteArray();
    if (!editorState.isEmpty()) {
        static_cast<void>(
            editorSplitter_->restoreState(
                editorState));
        expandedEditorSplitterState_ =
            editorState;
    } else {
        expandedEditorSplitterState_ =
            editorSplitter_->saveState();
    }
    const double savedEditorFraction =
        settings.value(
                    QString::fromLatin1(
                        editorSplitterFractionSettingsKey),
                    0.58)
            .toDouble();
    expandedEditorLowerFraction_ =
        std::clamp(
            savedEditorFraction,
            0.1, 0.9);
    restoreSplitter(
        resultsSplitter_, resultsSplitterSettingsKey);
    registerHeaderState_ =
        settings.value(
                    QString::fromLatin1(
                        registerHeaderSettingsKey))
            .toByteArray();
    fieldHeaderState_ =
        settings.value(
                    QString::fromLatin1(
                        fieldHeaderSettingsKey))
            .toByteArray();
    showDetailedRegistersAction_->setChecked(
        settings.value(
                    QString::fromLatin1(
                        detailedRegistersSettingsKey),
                    false)
            .toBool());
    showAdvancedFieldsAction_->setChecked(
        settings.value(
                    QString::fromLatin1(
                        advancedFieldsSettingsKey),
                    false)
            .toBool());
    applyRegisterColumnVisibility();
    applyFieldColumnVisibility();
}

void MainWindow::updateResponsiveLayout()
{
    if (editorSplitter_ == nullptr) {
        return;
    }
    const bool nextCompact =
        width() < compactLayoutThreshold;
    const Qt::Orientation nextOrientation =
        nextCompact
            ? Qt::Vertical
            : Qt::Horizontal;
    const bool orientationChanged =
        editorSplitter_->orientation() != nextOrientation;
    if (orientationChanged) {
        if (!compactLayout_ && !enumOnlyEditorLayout_ && uiStateRestoreComplete_ &&
            fieldPanel_ != nullptr &&
            WorkbenchControls::panelRequestedVisible(fieldPanel_)) {
            const QList<int> oldSizes =
                editorSplitter_->sizes();
            if (oldSizes.size() == 2 &&
                oldSizes[0] + oldSizes[1] > 0) {
                expandedEditorLowerFraction_ =
                    static_cast<double>(
                        oldSizes[1]) /
                    static_cast<double>(
                        oldSizes[0] +
                        oldSizes[1]);
            }
        }
        const QSignalBlocker blocker(
            editorSplitter_);
        editorSplitter_->setOrientation(
            nextOrientation);
        const int total =
            nextOrientation == Qt::Horizontal
                ? editorSplitter_->width()
                : editorSplitter_->height();
        if (total > 1 &&
            fieldPanel_ != nullptr &&
            WorkbenchControls::panelRequestedVisible(fieldPanel_)) {
            const int inspector =
                std::clamp(
                    static_cast<int>(
                        static_cast<double>(
                            total) *
                        expandedEditorLowerFraction_),
                    1, total - 1);
            editorSplitter_->setSizes(
                {total - inspector,
                 inspector});
        }
    }
    compactLayout_ = nextCompact;
    if (auto* hierarchyPanel =
            findChild<QWidget*>(
                QStringLiteral(
                    "hierarchyPanel"))) {
        hierarchyPanel->setMinimumWidth(qMax(compactLayout_ ? 224 : 264, hierarchyPanel->minimumSizeHint().width()));
    }
    if (bitfieldView_ != nullptr) {
        // The bitfield painter includes endpoints, a 54px bar and a legend.
        // Keep the complete canvas; the surrounding panel scrolls in short panes.
        bitfieldView_->setMinimumHeight(188);
        bitfieldView_->setMaximumHeight(QWIDGETSIZE_MAX);
    }
    if (enumView_ != nullptr) {
        enumView_->setFixedHeight(
            compactLayout_ ? 96 : 112);
    }
    if (pageDescriptionLabel_ != nullptr) {
        const bool showContextDescriptions =
            !compactLayout_ &&
            (fieldPanel_ == nullptr ||
             !WorkbenchControls::panelRequestedVisible(fieldPanel_));
        pageDescriptionLabel_->setVisible(
            showContextDescriptions);
        pageDescriptionEdit_->setVisible(
            showContextDescriptions);
        blockDescriptionLabel_->setVisible(
            showContextDescriptions);
        blockDescriptionEdit_->setVisible(
            showContextDescriptions);
    }
    if (diagnosticsFilterEdit_ != nullptr) {
        diagnosticsFilterEdit_->setMaximumWidth(
            compactLayout_ ? 220 : 320);
    }
    if (problemsView_ != nullptr &&
        problemsView_->model() != nullptr &&
        problemsView_->model()->columnCount() > 4) {
        problemsView_->setColumnHidden(
            4, compactLayout_);
    }
    if (fieldPanel_ != nullptr) {
        if (enumOnlyEditorLayout_) {
            fieldPanel_->setMinimumWidth(
                compactLayout_ ? 0 : 280);
            fieldPanel_->setMaximumHeight(
                compactLayout_
                    ? fieldHeaderBar_->sizeHint()
                              .height() +
                          enumPanel_->sizeHint()
                              .height() +
                          8
                    : QWIDGETSIZE_MAX);
        } else {
            fieldPanel_->setMaximumHeight(
                QWIDGETSIZE_MAX);
            fieldPanel_->setMinimumWidth(
                compactLayout_ ? 0 : 300);
        }
    }
    updateHierarchyAddAction();
    updateContextBar();
    updateFocusedEditorLayout();
    if (orientationChanged && !compactLayout_ && !enumOnlyEditorLayout_ &&
        WorkbenchControls::panelRequestedVisible(fieldPanel_)) {
        const QSignalBlocker blocker(editorSplitter_);
        const int total = std::max(2, editorSplitter_->width() - editorSplitter_->handleWidth());
        const int inspector = std::clamp(
            static_cast<int>(total * expandedEditorLowerFraction_ + 0.5), 1, total - 1);
        editorSplitter_->setSizes({total - inspector, inspector});
    }
    ensureSafeSplitterSizes();
    updateOutputStatus();
}

void MainWindow::ensureSafeSplitterSizes()
{
    const auto clampSplitter =
        [](QSplitter* splitter,
           const int firstMinimum,
           const int secondMinimum) {
            if (splitter == nullptr) {
                return;
            }
            QList<int> sizes =
                splitter->sizes();
            if (sizes.size() != 2) {
                return;
            }
            const int total =
                sizes[0] + sizes[1];
            if (total <= 1 || !splitter->widget(0)->isVisible() ||
                !splitter->widget(1)
                     ->isVisible()) {
                return;
            }
            const int safeFirst =
                std::min(firstMinimum,
                         std::max(1, total / 2));
            const int safeSecond =
                std::min(secondMinimum,
                         std::max(1,
                                  total -
                                      safeFirst));
            if (total <=
                safeFirst + safeSecond) {
                const int second =
                    std::max(1, total / 3);
                splitter->setSizes(
                    {std::max(1,
                              total - second),
                     second});
                return;
            }
            const int first =
                std::clamp(
                    sizes[0], safeFirst,
                    total - safeSecond);
            if (first != sizes[0]) {
                splitter->setSizes(
                    {first, total - first});
            }
        };
    clampSplitter(
        workspaceSplitter_, 190, 360);
    clampSplitter(
        editorSplitter_,
        compactLayout_ ? 150 : 360,
        compactLayout_ ? 150 : 280);
    clampSplitter(
        resultsSplitter_, 260, 150);
}

void MainWindow::updateSelectedFieldSummary()
{
    if (selectedFieldSummaryLabel_ ==
        nullptr) {
        return;
    }
    const auto* reg =
        findRegister(selectedRegisterId_);
    const auto* field =
        reg == nullptr ||
                selectedFieldId_.empty()
            ? nullptr
            : findField(
                  *reg,
                  selectedFieldId_);
    if (field == nullptr) {
        selectedFieldSummaryLabel_->clear();
        selectedFieldSummaryLabel_->setVisible(
            false);
        return;
    }
    const QString reset =
        field->resetValue.has_value()
            ? fromUtf8(
                  field->resetValue
                      ->toHexString())
            : QStringLiteral("—");
    const QString text =
        QStringLiteral("%1 · [%2:%3] · SW %4 / HW %5 · Reset %6")
            .arg(fromUtf8(field->name))
            .arg(field->msb)
            .arg(field->lsb)
            .arg(accessText(
                field->softwareAccess))
            .arg(accessText(
                field->hardwareAccess))
            .arg(reset);
    selectedFieldSummaryLabel_->setText(
        text);
    selectedFieldSummaryLabel_->setToolTip(
        field->description.empty()
            ? text
            : text +
                  QStringLiteral("\n") +
                  fromUtf8(
                      field->description));
    selectedFieldSummaryLabel_->setVisible(
        true);
}

void MainWindow::saveUiState() const
{
    QSettings settings;
    if (deskGridManaged_) settings.beginGroup(QStringLiteral("DeskGrid"));
    settings.setValue(
        QString::fromLatin1(mainWindowGeometrySettingsKey),
        saveGeometry());
    settings.setValue(
        QString::fromLatin1(workspaceSplitterSettingsKey),
        workspaceSplitter_->saveState());
    QByteArray editorState =
        expandedEditorSplitterState_;
    if (!compactLayout_ && !enumOnlyEditorLayout_ &&
        WorkbenchControls::panelRequestedVisible(fieldPanel_)) {
        editorState = editorSplitter_->saveState();
    }
    if (editorState.isEmpty()) {
        editorState = editorSplitter_->saveState();
    }
    settings.setValue(
        QString::fromLatin1(editorSplitterSettingsKey),
        editorState);
    double editorLowerFraction =
        expandedEditorLowerFraction_;
    if (!compactLayout_ && !enumOnlyEditorLayout_ &&
        WorkbenchControls::panelRequestedVisible(fieldPanel_)) {
        const QList<int> sizes =
            editorSplitter_->sizes();
        if (sizes.size() == 2 &&
            sizes[0] + sizes[1] > 0) {
            editorLowerFraction =
                static_cast<double>(
                    sizes[1]) /
                static_cast<double>(
                    sizes[0] + sizes[1]);
        }
    }
    settings.setValue(
        QString::fromLatin1(
            editorSplitterFractionSettingsKey),
        editorLowerFraction);
    settings.setValue(
        QString::fromLatin1(resultsSplitterSettingsKey),
        resultsSplitter_->saveState());
    settings.setValue(
        QString::fromLatin1(advancedFieldsSettingsKey),
        showAdvancedFieldsAction_->isChecked());
    settings.setValue(
        QString::fromLatin1(
            detailedRegistersSettingsKey),
        showDetailedRegistersAction_->isChecked());
    const QByteArray registerHeaderState =
        registerColumnsInitialized_
            ? registerView_->horizontalHeader()->saveState()
            : registerHeaderState_;
    const QByteArray fieldHeaderState =
        fieldColumnsInitialized_
            ? fieldView_->horizontalHeader()->saveState()
            : fieldHeaderState_;
    if (!registerHeaderState.isEmpty()) {
        settings.setValue(
            QString::fromLatin1(
                registerHeaderSettingsKey),
            registerHeaderState);
    }
    if (!fieldHeaderState.isEmpty()) {
        settings.setValue(
            QString::fromLatin1(fieldHeaderSettingsKey),
            fieldHeaderState);
    }
    settings.sync();
}

void MainWindow::updateEditorPanelMode(
    bool hasOpenFieldEditor, bool hasEnumEditor)
{
    updateFocusedEditorLayout();
    const auto updateContextDescriptionVisibility =
        [this](const bool inspectorVisible) {
            if (pageDescriptionLabel_ ==
                nullptr) {
                return;
            }
            const bool visible =
                !compactLayout_ &&
                !inspectorVisible;
            pageDescriptionLabel_->setVisible(
                visible);
            pageDescriptionEdit_->setVisible(
                visible);
            blockDescriptionLabel_->setVisible(
                visible);
            blockDescriptionEdit_->setVisible(
                visible);
        };
    const bool nextEnumOnly =
        hasEnumEditor && !hasOpenFieldEditor;
    const bool returningFromEnumOnly =
        enumOnlyEditorLayout_ &&
        hasOpenFieldEditor;
    if (!compactLayout_ && !enumOnlyEditorLayout_ &&
        WorkbenchControls::panelRequestedVisible(fieldPanel_)) {
        if (!preserveRestoredEditorState_) {
            expandedEditorSplitterState_ =
                editorSplitter_->saveState();
            const QList<int> sizes =
                editorSplitter_->sizes();
            if (sizes.size() == 2 &&
                sizes[0] + sizes[1] > 0) {
                expandedEditorLowerFraction_ =
                    static_cast<double>(
                        sizes[1]) /
                    static_cast<double>(
                        sizes[0] + sizes[1]);
            }
        }
    }

    if (nextEnumOnly) {
        enumOnlyEditorLayout_ = true;
        preserveRestoredEditorState_ =
            true;
        fieldPanel_->setMinimumHeight(0);
        fieldPanel_->setMinimumWidth(
            compactLayout_ ? 0 : 280);
        fieldPanel_->setMaximumHeight(
            compactLayout_
                ? fieldHeaderBar_->sizeHint().height() +
                      enumPanel_->sizeHint().height() +
                      8
                : QWIDGETSIZE_MAX);
        WorkbenchControls::setPanelVisible(fieldPanel_, true);
        fieldPanel_->updateGeometry();
        updateContextDescriptionVisibility(
            true);
        updateContextBar();
        return;
    }

    enumOnlyEditorLayout_ = false;
    fieldPanel_->setMinimumHeight(
        hasOpenFieldEditor && compactLayout_
            ? 140
            : 0);
    fieldPanel_->setMinimumWidth(
        hasOpenFieldEditor && !compactLayout_
            ? 300
            : 0);
    fieldPanel_->setMaximumHeight(
        QWIDGETSIZE_MAX);
    WorkbenchControls::setPanelVisible(fieldPanel_,
        hasOpenFieldEditor);
    fieldPanel_->updateGeometry();
    updateContextDescriptionVisibility(
        hasOpenFieldEditor);
    updateContextBar();
    if (hasOpenFieldEditor) {
        const QSignalBlocker blocker(
            editorSplitter_);
        const QList<int> sizes =
            editorSplitter_->sizes();
        if (sizes.size() == 2) {
            const int total =
                sizes[0] + sizes[1];
            if (total > 1) {
                const int lower =
                    std::clamp(
                        static_cast<int>(
                            static_cast<double>(
                                total) *
                                expandedEditorLowerFraction_ +
                            0.5),
                        1, total - 1);
                editorSplitter_->setSizes(
                    {total - lower, lower});
            }
        }
        ensureSafeSplitterSizes();
        if (returningFromEnumOnly) {
            ignoreProgrammaticEditorSplitterMoves_ =
                true;
            QTimer::singleShot(
                100, this,
                [this] {
                    ignoreProgrammaticEditorSplitterMoves_ =
                        false;
                });
        }
    }
}

MainWindow::UnsavedChoice MainWindow::promptUnsavedChanges(bool closing)
{
    const QString changeSummary =
        unsavedChangeSummary(controller_.savedChanges().size());

    QString projectName =
        QFileInfo(fromPath(controller_.manifestPath())).fileName();
    if (projectName.isEmpty() && controller_.workspace() != nullptr) {
        projectName = fromUtf8(controller_.workspace()->name);
    }
    if (projectName.isEmpty()) {
        projectName = QStringLiteral("the current project");
    }

    QMessageBox dialog(this);
    dialog.setIcon(QMessageBox::Warning);
    dialog.setWindowTitle(QStringLiteral("Unsaved Register Map"));
    dialog.setText(
        QStringLiteral("Save %1 in %2 before %3?")
            .arg(changeSummary, projectName,
                 closing ? QStringLiteral("closing")
                         : QStringLiteral("opening another project")));
    dialog.setInformativeText(
        closing
            ? QStringLiteral(
                  "Save writes the current Workbench model and updates the XLSX workbook.\n\nDiscard closes the application without "
                  "saving these local edits. Their Undo history is cleared, "
                  "and the edits cannot be recovered after the application "
                  "closes.")
            : QStringLiteral(
                  "Save writes the current Workbench model before "
                  "the project changes.\n\nDiscard lets the selected project "
                  "replace this one without saving these local edits. If "
                  "replacement succeeds, their Undo history is cleared and "
                  "the edits cannot be recovered."));

    auto* save = dialog.addButton(QMessageBox::Save);
    save->setObjectName(QStringLiteral("saveUnsavedChangesButton"));
    auto* discard = dialog.addButton(QMessageBox::Discard);
    discard->setObjectName(QStringLiteral("discardUnsavedChangesButton"));
    auto* cancel = dialog.addButton(QMessageBox::Cancel);
    cancel->setObjectName(QStringLiteral("cancelUnsavedChangesButton"));
    dialog.setDefaultButton(save);
    dialog.setEscapeButton(cancel);
    dialog.exec();

    if (dialog.clickedButton() == save) {
        return UnsavedChoice::save;
    }
    if (dialog.clickedButton() == discard) {
        return UnsavedChoice::discard;
    }
    return UnsavedChoice::cancel;
}

bool MainWindow::createProjectFromDialog()
{
    if (deskGridManaged_ || !commitActiveEditor()) return false;
    QFileDialog dialog(this, QStringLiteral("Create register-map project"),
                       projectChooserDirectory(controller_.manifestPath(), untitledDirectory_),
                       QStringLiteral("Register Map Project (*.regmap.yaml)"));
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    dialog.setDefaultSuffix(QStringLiteral("regmap.yaml"));
    if (dialog.exec() != QDialog::Accepted || dialog.selectedFiles().isEmpty()) return false;
    QString path = dialog.selectedFiles().front();
    if (!path.endsWith(QStringLiteral(".regmap.yaml"), Qt::CaseInsensitive)) {
        path += QStringLiteral(".regmap.yaml");
        if (QFileInfo::exists(path) && QMessageBox::question(this, QStringLiteral("Replace Project"),
                QStringLiteral("Replace the existing project at %1?").arg(QDir::toNativeSeparators(path)),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) return false;
    }
    const bool created = controller_.createProject(path, discardRecoveryAfterReplacement_);
    finalizeProjectReplacement(created);
    if (!created) {
        QMessageBox::critical(this, QStringLiteral("Create Project"), statusBar()->currentMessage());
        return false;
    }
    promptRecoveryDraft();
    rememberRecentProject(fromPath(controller_.manifestPath()));
    return true;
}

bool MainWindow::saveCurrentProject()
{
    if (controller_.isUntitled()) return createProjectFromDialog();
    if (!commitActiveEditor() || !controller_.manifest()) return false;
    controller_.save();
    return !controller_.isDirty();
}

bool MainWindow::confirmProjectReplacement()
{
    if (deskGridManaged_) return false;
    discardRecoveryAfterReplacement_ = false;
    if (!commitActiveEditor()) {
        return false;
    }
    if (!controller_.isDirty()) {
        controller_.finishPendingWorkbookSave();
        return true;
    }

    const UnsavedChoice choice = promptUnsavedChanges(false);
    if (choice == UnsavedChoice::cancel) {
        statusBar()->showMessage(
            QStringLiteral(
                "Project change cancelled · %1 kept")
                .arg(unsavedChangeSummary(controller_.savedChanges().size())),
            7000);
        return false;
    }
    if (choice == UnsavedChoice::save) {
        if (!saveCurrentProject()) return false;
        controller_.finishPendingWorkbookSave();
        return true;
    }

    discardRecoveryAfterReplacement_ = true;
    return true;
}

bool MainWindow::openProjectPath(const QString& path, bool offerRecovery)
{
    const bool opened = controller_.openProject(path, discardRecoveryAfterReplacement_);
    finalizeProjectReplacement(opened);
    if (opened && offerRecovery) promptRecoveryDraft();
    return opened;
}

void MainWindow::dragEnterEvent(
    QDragEnterEvent* event)
{
    if (droppedProjectPath(
            event->mimeData())) {
        event->acceptProposedAction();
        statusBar()->showMessage(
            QStringLiteral(
                "Drop to open this register-map project"),
            3000);
        return;
    }
    QMainWindow::dragEnterEvent(event);
}

void MainWindow::dropEvent(
    QDropEvent* event)
{
    const auto path =
        droppedProjectPath(
            event->mimeData());
    if (!path) {
        event->ignore();
        statusBar()->showMessage(
            QStringLiteral(
                "Drop one local .regmap.yaml project file"),
            5000);
        return;
    }
    event->acceptProposedAction();
    if (keepCurrentProjectIfSame(
            *path)) {
        return;
    }
    if (QWidget* active =
            QApplication::
                activePopupWidget();
        active != nullptr &&
        active->property(
            choiceEditorPopupProperty)
            .toBool()) {
        active->close();
    }
    if (!confirmProjectReplacement()) {
        return;
    }
    if (!openProjectPath(*path)) {
        reportProjectOpenFailure();
        return;
    }
    rememberRecentProject(*path);
    statusBar()->showMessage(
        QStringLiteral(
            "Project opened from dropped file: %1")
            .arg(
                QFileInfo(*path)
                    .fileName()),
        5000);
}

void MainWindow::finalizeProjectReplacement(bool succeeded)
{
    if (succeeded) {
        resetGuiSession();
        blockedAutoRevision_.clear();
        lastSaveConflictRevision_.clear();
    }
    discardRecoveryAfterReplacement_ = false;
}

bool MainWindow::keepCurrentProjectIfSame(
    const QString& path)
{
    if (controller_.workspace() ==
            nullptr ||
        controller_.manifestPath()
            .empty()) {
        return false;
    }
    const QString normalized =
        normalizedProjectPath(path);
    const QString current =
        normalizedProjectPath(
            fromPath(
                controller_
                    .manifestPath()));
    if (!sameProjectPath(
            normalized,
            current)) {
        return false;
    }
    rememberRecentProject(
        normalized);
    statusBar()->showMessage(
        controller_.isDirty()
            ? QStringLiteral(
                  "Project already open · pending Workbench edits kept · use Reload from Disk to reload")
            : QStringLiteral(
                  "Project already open · use Reload from Disk to reload"),
        7000);
    return true;
}

void MainWindow::promptRecoveryDraft()
{
    const auto info =
        controller_.recoveryDraftInfo(true);
    if (!info) {
        return;
    }

    QMessageBox dialog(this);
    dialog.setIcon(QMessageBox::Warning);
    dialog.setWindowTitle(QStringLiteral("Recovery Draft Found"));
    const QDateTime modified = controller_.recoveryDraftModified();
    const QString savedAt =
        modified.isValid()
        ? modified.toString(
              QStringLiteral(
                  "yyyy-MM-dd HH:mm:ss"))
        : QStringLiteral(
              "an unknown time");
    QPushButton* restoreDraft =
        nullptr;
    QPushButton* restoreDiskConflicts =
        nullptr;
    if (info->mergeBaseAvailable &&
        info->projectChangedSinceDraft &&
        info->conflictCount > 0) {
        dialog.setText(
            QStringLiteral(
                "The recovery draft and the saved project both changed "
                "%1.")
                .arg(quantityLabel(
                    info->conflictCount,
                    QStringLiteral("property value"),
                    QStringLiteral("property values"))));
        dialog.setInformativeText(
            QStringLiteral(
                "Independent draft and disk changes will be combined. "
                "Choose which version wins only for the conflicting values. "
                "The draft was saved at %1; no project file or read-only "
                "output changes until Save.")
                .arg(savedAt));
        restoreDiskConflicts =
            dialog.addButton(
                QStringLiteral(
                    "Use Disk for Conflicts"),
                QMessageBox::AcceptRole);
        restoreDiskConflicts->
            setObjectName(
                QStringLiteral(
                    "restoreRecoveryKeepDiskButton"));
        restoreDraft =
            dialog.addButton(
                QStringLiteral(
                    "Use Draft for Conflicts"),
                QMessageBox::ActionRole);
        restoreDraft->setObjectName(
            QStringLiteral(
                "restoreRecoveryKeepDraftButton"));
    } else if (
        info->mergeBaseAvailable &&
        info->projectChangedSinceDraft) {
        dialog.setText(
            QStringLiteral(
                "An unsaved Workbench draft and newer saved project "
                "changes are available."));
        dialog.setInformativeText(
            QStringLiteral(
                "The changes do not conflict and can be combined safely. "
                "The draft was saved at %1; the project file and read-only "
                "outputs remain unchanged until Save.")
                .arg(savedAt));
        restoreDraft =
            dialog.addButton(
                QStringLiteral(
                    "Merge Draft"),
                QMessageBox::AcceptRole);
        restoreDraft->setObjectName(
            QStringLiteral(
                "mergeRecoveryDraftButton"));
    } else if (
        !info->mergeBaseAvailable &&
        info->projectChangedSinceDraft) {
        dialog.setText(
            QStringLiteral(
                "A legacy recovery draft exists, but its saved-project "
                "baseline is unavailable."));
        dialog.setInformativeText(
            QStringLiteral(
                "The project may have changed after this draft was saved "
                "at %1. Restoring loads the complete draft into Workbench "
                "and may replace newer disk values in the working model. "
                "No file changes until Save.")
                .arg(savedAt));
        restoreDraft =
            dialog.addButton(
                QStringLiteral(
                    "Restore Entire Draft"),
                QMessageBox::DestructiveRole);
        restoreDraft->setObjectName(
            QStringLiteral(
                "restoreLegacyRecoveryDraftButton"));
    } else {
        dialog.setText(
            QStringLiteral(
                "An unsaved Workbench draft is available for this project."));
        dialog.setInformativeText(
            QStringLiteral(
                "The draft was saved automatically at %1. Restoring changes "
                "only the Workbench model; the project file and read-only "
                "outputs remain unchanged until Save.")
                .arg(savedAt));
        restoreDraft =
            dialog.addButton(
                QStringLiteral(
                    "Restore Draft"),
                QMessageBox::AcceptRole);
        restoreDraft->setObjectName(
            QStringLiteral(
                "restoreRecoveryDraftButton"));
    }
    auto* discard = dialog.addButton(
        QStringLiteral("Discard Draft"), QMessageBox::DestructiveRole);
    discard->setObjectName(QStringLiteral("discardRecoveryDraftButton"));
    auto* later = dialog.addButton(
        QStringLiteral("Not Now"), QMessageBox::RejectRole);
    later->setObjectName(QStringLiteral("keepRecoveryDraftButton"));
    dialog.setDefaultButton(
        restoreDiskConflicts != nullptr
            ? restoreDiskConflicts
            : info->mergeBaseAvailable ||
                      !info->
                           projectChangedSinceDraft
            ? restoreDraft
            : later);
    dialog.setEscapeButton(later);
    if (controller_.isDirty()) {
        dialog.setText(dialog.text().replace("saved project", "current Workbench"));
        dialog.setInformativeText(dialog.informativeText() +
            QStringLiteral("\nCurrent values include your pending Workbench edits."));
        if (restoreDiskConflicts) restoreDiskConflicts->setText("Use Current for Conflicts");
    }
    QStringList preview;
    for (const auto& conflict : info->conflicts) {
        preview << QStringLiteral("CONFLICT: %1 / %2\n  Current: %3\n  Draft: %4\n  Base: %5\n")
            .arg(QString::fromStdString(conflict.objectName),
                 QString::fromStdString(conflict.property),
                 QString::fromStdString(conflict.diskValue.value_or("<absent>")),
                 QString::fromStdString(conflict.workbenchValue.value_or("<absent>")),
                 QString::fromStdString(conflict.baseValue.value_or("<absent>")));
    }
    for (const auto& difference : info->differences) {
        preview << QStringLiteral("%1 / %2\n  Current: %3\n  Draft: %4\n")
            .arg(difference.path, difference.property, difference.before, difference.after);
    }
    dialog.setDetailedText(preview.join('\n'));
    for (auto* button : dialog.buttons()) {
        if (dialog.buttonRole(button) == QMessageBox::ActionRole && button != restoreDraft)
            button->click();
    }
    dialog.exec();

    if (dialog.clickedButton() ==
        restoreDraft) {
        if (!controller_.restoreRecoveryDraft(
                regmap::MergePreference::
                    workbench, info->revision)) {
            QMessageBox::warning(
                this, QStringLiteral("Restore Recovery Draft"),
                QStringLiteral("The recovery draft could not be restored. If the preview changed, open Recovery Draft again to review the latest values."));
        }
        return;
    }
    if (dialog.clickedButton() ==
        restoreDiskConflicts) {
        if (!controller_.restoreRecoveryDraft(
                regmap::MergePreference::
                    disk, info->revision)) {
            QMessageBox::warning(
                this,
                QStringLiteral(
                    "Restore Recovery Draft"),
                QStringLiteral(
                    "The recovery draft could not be merged."));
        }
        return;
    }
    if (dialog.clickedButton() == discard) {
        controller_.discardRecoveryDraft();
        statusBar()->showMessage(QStringLiteral("Recovery draft discarded"), 5000);
        return;
    }
    controller_.deferRecoveryDraft();
    statusBar()->showMessage(
        QStringLiteral("Recovery draft kept · Right-click the project to reopen Recovery Draft"), 5000);
}
bool MainWindow::openStartupProjectPath(
    const QString& path,
    const QString& selectedObjectId)
{
    if (!openProjectPath(path)) {
        reportProjectOpenFailure();
        return false;
    }
    rememberRecentProject(fromPath(controller_.manifestPath()));
    if (selectedObjectId.isEmpty()) {
        return true;
    }
    const std::string objectId =
        selectedObjectId.toUtf8()
            .toStdString();
    if (navigateToObject(
            objectId,
            true)) {
        return true;
    }
    QMessageBox::warning(
        this,
        QStringLiteral(
            "Startup Target Not Found"),
        QStringLiteral(
            "The project opened, but no Workspace, Page, Block, Register, "
            "Field, or Enum value has stable ID:\n%1\n\n"
            "The project remains open at its default location.")
            .arg(selectedObjectId));
    statusBar()->showMessage(
        QStringLiteral(
            "Project opened · startup target %1 was not found")
            .arg(selectedObjectId),
        10000);
    return true;
}

bool MainWindow::openProjectForSuite(const QString& path,
                                     const QString& selectedObjectId,
                                     QString* failureReason)
{
    const auto fail = [failureReason](const QString& reason) {
        if (failureReason)
            *failureReason = reason;
        return false;
    };
    if (QApplication::activeModalWidget() != nullptr || !commitActiveEditor()) {
        return fail(QStringLiteral("Finish the current dialog or edit before opening a Suite resource"));
    }
    if (!keepCurrentProjectIfSame(path)) {
        // A synchronous IPC request must not discard edits or wait for a dialog.
        if (controller_.isDirty()) {
            return fail(QStringLiteral("Save or discard the current project's edits before opening another project"));
        }
        if (!openProjectPath(path, false)) {
            return fail(QStringLiteral("Csrio could not open the project; the current project was retained"));
        }
        rememberRecentProject(fromPath(controller_.manifestPath()));
        QTimer::singleShot(0, this, [this, path] {
            if (currentWorkspaceForSuite(path) != nullptr)
                promptRecoveryDraft();
        });
    }
    if (!selectedObjectId.isEmpty() &&
        !navigateToObject(selectedObjectId.toUtf8().toStdString(), true)) {
        return fail(QStringLiteral("The requested object could not be selected in the current project"));
    }
    return true;
}

QJsonObject MainWindow::guiSession(const QJsonObject& parameters)
{
    const QString path = parameters.value(QStringLiteral("project")).toString();
    const QString expected = parameters.value(QStringLiteral("expect")).toString();
    const QString requestedId = parameters.value(QStringLiteral("select")).toString();
    const bool adopt = parameters.value(QStringLiteral("adopt")).toBool();
    bool adopted = false;
    bool located = false;
    const auto activeEditor = [this] {
        return hasActiveGuiEditor();
    };
    const auto selectedObjectId = [this] {
        const QAbstractItemView* view = lastCommandView_ == enumView_ ? enumView_
            : lastCommandView_ == fieldView_ ? fieldView_
            : lastCommandView_ == registerView_ ? registerView_
            : static_cast<QAbstractItemView*>(hierarchyView_);
        return view->currentIndex().data(objectIdRole).toString();
    };
    const auto state = [&](const QString& code = {}, const QString& message = {}) {
        const QString disk = controller_.diskRevision();
        const QString accepted = controller_.adoptedRevision();
        const bool pending = disk != accepted;
        const bool editing = activeEditor();
        const bool modal = QApplication::activeModalWidget() != nullptr;
        const bool recovery = controller_.recoveryDraftAvailable();
        const QString selectedId = selectedObjectId();
        QJsonObject result{
            {QStringLiteral("ok"), code.isEmpty()},
            {QStringLiteral("session"), QString::number(QCoreApplication::applicationPid())},
            {QStringLiteral("session_epoch"), sessionEpoch()},
            {QStringLiteral("commit_pending"), pendingGuiCommit_.has_value()},
            {QStringLiteral("project"), fromPath(controller_.manifestPath())},
            {QStringLiteral("disk_revision"), disk},
            {QStringLiteral("adopted_revision"), accepted},
            {QStringLiteral("model_revision"), static_cast<qint64>(controller_.modelRevision())},
            {QStringLiteral("dirty"), controller_.isDirty()},
            {QStringLiteral("active_editor"), editing},
            {QStringLiteral("modal"), modal},
            {QStringLiteral("synchronization_conflict"), false},
            {QStringLiteral("recovery_pending"), recovery},
            {QStringLiteral("pending"), pending},
            {QStringLiteral("status"), !code.isEmpty() || controller_.isDirty() || editing || modal || recovery ? QStringLiteral("conflict")
                : pending ? QStringLiteral("pending") : QStringLiteral("ready")},
            {QStringLiteral("adopted"), adopted},
            {QStringLiteral("located"), located},
            {QStringLiteral("requested_id"), requestedId},
            {QStringLiteral("selected_id"), selectedId},
            {QStringLiteral("writes_performed"), false},
            {QStringLiteral("write_scope"), QStringLiteral("project_and_outputs")}};
        if (!selectedId.isEmpty() && controller_.workspace()) {
            const auto& objects = controller_.currentInspection();
            const auto object = objects.constFind(selectedId);
            if (object != objects.cend())
                result.insert(QStringLiteral("object"), QJsonObject{
                    {QStringLiteral("id"), object->id}, {QStringLiteral("kind"), object->kind},
                    {QStringLiteral("path"), object->path}, {QStringLiteral("properties"), object->properties}});
        }
        if (!code.isEmpty()) {
            result.insert(QStringLiteral("error_code"), code);
            result.insert(QStringLiteral("error"), message);
        }
        return result;
    };
    for (auto it = parameters.begin(); it != parameters.end(); ++it) {
        if ((it.key() == QStringLiteral("adopt") && it.value().isBool()) ||
            ((it.key() == QStringLiteral("project") || it.key() == QStringLiteral("expect") ||
              it.key() == QStringLiteral("select")) && it.value().isString())) continue;
        return state(QStringLiteral("invalid_request"), QStringLiteral("Unknown or incorrectly typed session parameter."));
    }
    if (path.isEmpty() || currentWorkspaceForSuite(path) == nullptr)
        return state(QStringLiteral("project_mismatch"), QStringLiteral("This session does not have the requested project open."));
    if (adopt && pendingGuiCommit_ && !completingGuiCommit_)
        return state(QStringLiteral("commit_in_progress"), QStringLiteral("A coordinated commit is in progress; wait for its result before adopting."));
    if ((adopt || !requestedId.isEmpty()) && expected.isEmpty())
        return state(QStringLiteral("invalid_request"), QStringLiteral("Adoption and navigation require an expected revision."));
    if (!expected.isEmpty() && controller_.diskRevision() != expected)
        return state(QStringLiteral("revision_conflict"), QStringLiteral("The disk revision does not match the expected revision."));
    if (adopt || !requestedId.isEmpty()) {
        if (QApplication::activeModalWidget())
            return state(QStringLiteral("modal"), QStringLiteral("Close the modal dialog before changing the session."));
        if (activeEditor())
            return state(QStringLiteral("active_editor"), QStringLiteral("Finish the active editor before changing the session."));
        if (controller_.isDirty())
            return state(QStringLiteral("dirty"), QStringLiteral("Save or resolve local Workbench edits before changing the session."));
        if (adopt) {
            QString reason;
            const QString before = controller_.adoptedRevision();
            const QString code = adoptGuiRevision(expected, requestedId, &reason);
            if (!code.isEmpty()) return state(code, reason);
            adopted = before != controller_.adoptedRevision();
        }
    }
    if (!expected.isEmpty() && (controller_.adoptedRevision() != expected || controller_.diskRevision() != expected))
        return state(QStringLiteral("revision_conflict"), QStringLiteral("The window has not adopted the requested revision. Use --adopt after reviewing pending state."));
    if (!requestedId.isEmpty()) {
        if (!navigateToObject(requestedId.toUtf8().toStdString(), true))
            return state(QStringLiteral("object_not_found"), QStringLiteral("The stable ID could not be selected in the adopted model."));
        located = selectedObjectId() == requestedId;
        if (!located)
            return state(QStringLiteral("navigation_failed"), QStringLiteral("The object exists but the current view did not select it."));
    }
    const QJsonObject finalState = state();
    if (!expected.isEmpty() && finalState.value(QStringLiteral("disk_revision")).toString() != expected)
        return state(QStringLiteral("revision_conflict"), QStringLiteral("The disk changed during navigation; inspect the adopted revision and retry explicitly."));
    return finalState;
}

const regmap::Workspace* MainWindow::currentWorkspaceForSuite(
    const QString& projectPath) const
{
    if (controller_.workspace() == nullptr ||
        controller_.manifestPath().empty()) {
        return nullptr;
    }
    const QString requested = normalizedProjectPath(projectPath);
    const QString current = normalizedProjectPath(fromPath(controller_.manifestPath()));
    return sameProjectPath(requested, current)
        ? controller_.workspace()
        : nullptr;
}

void MainWindow::reportProjectOpenFailure()
{
    const QString detail =
        statusBar()->currentMessage().isEmpty()
            ? QStringLiteral(
                  "The register-map project could not be opened.")
            : statusBar()->currentMessage();
    QMessageBox::critical(
        this, QStringLiteral("Open Project"), detail);
}

void MainWindow::rebuildRecentProjectsMenu()
{
    if (recentProjectsMenu_ == nullptr) {
        return;
    }
    recentProjectsMenu_->clear();
    QSettings settings;
    const QStringList paths =
        settings.value(
                    QString::fromLatin1(recentProjectsSettingsKey))
            .toStringList();
    if (paths.isEmpty()) {
        QAction* empty = recentProjectsMenu_->addAction(
            QStringLiteral("(No recent projects)"));
        empty->setEnabled(false);
        return;
    }

    for (qsizetype index = 0; index < paths.size(); ++index) {
        const QString path = paths[index];
        const QFileInfo information(path);
        const QString label =
            QStringLiteral("&%1 %2 — %3")
                .arg(index + 1)
                .arg(information.fileName(),
                     QDir::toNativeSeparators(
                         information.absolutePath()));
        QAction* action = recentProjectsMenu_->addAction(label);
        action->setObjectName(QStringLiteral("recentProjectAction"));
        action->setData(path);
        action->setToolTip(QDir::toNativeSeparators(path));
        connect(action, &QAction::triggered, this,
                [this, path] { openRecentProject(path); });
    }

    recentProjectsMenu_->addSeparator();
    QAction* clear = recentProjectsMenu_->addAction(
        QStringLiteral("Clear Recent Projects"));
    clear->setObjectName(QStringLiteral("clearRecentProjectsAction"));
    connect(clear, &QAction::triggered, this, [this] {
        QSettings settings;
        settings.remove(
            QString::fromLatin1(recentProjectsSettingsKey));
        settings.sync();
        QTimer::singleShot(0, this, [this] {
            rebuildRecentProjectsMenu();
        });
        statusBar()->showMessage(
            QStringLiteral("Recent projects cleared"), 4000);
    });
}

void MainWindow::rememberRecentProject(const QString& path)
{
    const QString normalized = normalizedProjectPath(path);
    if (normalized.isEmpty()) {
        return;
    }
    QSettings settings;
    QStringList paths =
        settings.value(
                    QString::fromLatin1(recentProjectsSettingsKey))
            .toStringList();
    paths.removeIf([&](const QString& candidate) {
        return sameProjectPath(candidate, normalized);
    });
    paths.prepend(normalized);
    while (paths.size() > maximumRecentProjectCount) {
        paths.removeLast();
    }
    settings.setValue(
        QString::fromLatin1(recentProjectsSettingsKey), paths);
    settings.sync();
    QTimer::singleShot(0, this, [this] {
        rebuildRecentProjectsMenu();
    });
}

void MainWindow::removeRecentProject(const QString& path)
{
    QSettings settings;
    QStringList paths =
        settings.value(
                    QString::fromLatin1(recentProjectsSettingsKey))
            .toStringList();
    paths.removeIf([&](const QString& candidate) {
        return sameProjectPath(candidate, path);
    });
    settings.setValue(
        QString::fromLatin1(recentProjectsSettingsKey), paths);
    settings.sync();
}

void MainWindow::openRecentProject(const QString& path)
{
    if (!commitActiveEditor()) {
        return;
    }
    const QString normalized = normalizedProjectPath(path);
    const QFileInfo information(normalized);
    if (!information.exists() || !information.isFile()) {
        removeRecentProject(normalized);
        QMessageBox::warning(
            this, QStringLiteral("Recent Project Missing"),
            QStringLiteral(
                "Could not find:\n%1\n\nThe entry was removed from "
                "Open Recent. The current project is unchanged.")
                .arg(QDir::toNativeSeparators(normalized)));
        QTimer::singleShot(0, this, [this] {
            rebuildRecentProjectsMenu();
        });
        statusBar()->showMessage(
            QStringLiteral(
                "Recent project missing · entry removed · current project unchanged"),
            7000);
        return;
    }
    if (keepCurrentProjectIfSame(
            normalized)) {
        return;
    }
    if (!confirmProjectReplacement()) {
        return;
    }
    if (!openProjectPath(normalized)) {
        reportProjectOpenFailure();
        return;
    }
    rememberRecentProject(normalized);
}

void MainWindow::requestProjectRefresh()
{
    if (!modelEditInProgress_) {
        refreshPending_ = false;
        refreshProject();
        return;
    }
    if (refreshPending_) {
        return;
    }
    refreshPending_ = true;
    QTimer::singleShot(0, this, [this] {
        if (modelEditInProgress_ || !refreshPending_) {
            return;
        }
        refreshPending_ = false;
        refreshProject();
    });
}

bool MainWindow::refreshIncrementalEdit()
{
    const auto* workspace = controller_.workspace();
    if (workspace == nullptr || pendingIncrementalObjectId_.empty() ||
        pendingIncrementalProperty_.empty()) {
        return false;
    }
    const auto propertyAllowed =
        [this](std::initializer_list<std::string_view> values) {
            return std::ranges::find(
                       values, pendingIncrementalProperty_) != values.end();
        };
    const auto rowForObject = [](QStandardItemModel* model,
                                 const std::string& objectId) {
        if (model == nullptr) {
            return -1;
        }
        for (int row = 0; row < model->rowCount(); ++row) {
            if (model->index(row, 0)
                    .data(objectIdRole)
                    .toString()
                    .toUtf8()
                    .toStdString() == objectId) {
                return row;
            }
        }
        return -1;
    };
    const auto setText = [](QStandardItemModel* model, const int row,
                            const int column, const QString& text) {
        if (QStandardItem* current = model->item(row, column)) {
            current->setText(text);
        }
    };

    bool updated = false;
    if (const auto* reg = regmap::findRegister(
            *workspace, pendingIncrementalObjectId_);
        reg != nullptr &&
        propertyAllowed({"description", "access", "initial", "reset"})) {
        const int row = rowForObject(registerModel_, reg->id);
        if (row < 0) {
            return false;
        }
        const regmap::AddressSpace* ownerPage = nullptr;
        const regmap::RegisterBlock* ownerBlock = nullptr;
        for (const auto& page : workspace->addressSpaces) {
            for (const auto& block : page.blocks) {
                if (std::ranges::any_of(
                        block.registers,
                        [reg](const regmap::Register& candidate) {
                            return candidate.id == reg->id;
                        })) {
                    ownerPage = &page;
                    ownerBlock = &block;
                    break;
                }
            }
            if (ownerBlock != nullptr) {
                break;
            }
        }
        if (ownerPage == nullptr || ownerBlock == nullptr) {
            return false;
        }
        const QScopedValueRollback refreshGuard(refreshing_, true);
        QSignalBlocker modelBlocker(registerModel_);
        std::uint64_t blockAddress = 0;
        std::uint64_t address = 0;
        const bool overflow =
            addOverflow(ownerPage->baseAddress, ownerBlock->baseAddress,
                        blockAddress) ||
            addOverflow(blockAddress, reg->offset, address);
        setText(registerModel_, row, registerOffsetColumn, hex(reg->offset));
        setText(registerModel_, row, registerAddressColumn,
                overflow ? QStringLiteral("overflow") : hex(address));
        setText(registerModel_, row, registerWidthColumn,
                QString::number(reg->width));
        setText(registerModel_, row, registerTypeColumn,
                registerTypeText(*reg));
        setText(registerModel_, row, registerRangeColumn,
                rangeText(reg->minimumValue, reg->maximumValue));
        setText(registerModel_, row, registerInitialColumn,
                valueText(reg->initialValue));
        setText(registerModel_, row, registerResetColumn,
                valueText(reg->resetValue));
        setText(registerModel_, row, registerAccessColumn,
                accessText(reg->access).toUpper());
        setText(registerModel_, row, registerTagsColumn,
                tagsText(reg->tags));
        setText(registerModel_, row, registerDescriptionColumn,
                 fromUtf8(reg->description));
        applyInlineDiagnosticsToRow(registerModel_, row, true);
        modelBlocker.unblock();
        Q_EMIT registerModel_->dataChanged(registerModel_->index(row, 0),
            registerModel_->index(row, registerModel_->columnCount() - 1));
        if (reg->id == selectedRegisterId_) {
            bitfieldView_->setRegister(reg);
            if (openFieldsRegisterId_ == reg->id) {
                populateFields(reg);
            }
        }
        updated = true;
    } else if (const auto* field = regmap::findField(
                   *workspace, pendingIncrementalObjectId_);
               field != nullptr &&
                propertyAllowed({"description", "sw_access", "hw_access",
                                 "read_side_effect", "write_side_effect"})) {
        const int row = rowForObject(fieldModel_, field->id);
        if (row < 0) {
            return false;
        }
        const regmap::Register* owner = nullptr;
        for (const auto& page : workspace->addressSpaces) {
            for (const auto& block : page.blocks) {
                for (const auto& candidate : block.registers) {
                    if (findFieldRecursive(candidate.fields, field->id) != nullptr) {
                        owner = &candidate;
                        break;
                    }
                }
                if (owner != nullptr) {
                    break;
                }
            }
            if (owner != nullptr) {
                break;
            }
        }
        if (owner == nullptr) {
            return false;
        }
        const QScopedValueRollback refreshGuard(refreshing_, true);
        QSignalBlocker modelBlocker(fieldModel_);
        setText(fieldModel_, row, fieldMsbColumn,
                QString::number(field->msb));
        setText(fieldModel_, row, fieldLsbColumn,
                QString::number(field->lsb));
        setText(fieldModel_, row, fieldWidthColumn,
                QString::number(field->width()));
        setText(fieldModel_, row, fieldTypeColumn, fieldTypeText(*field));
        setText(fieldModel_, row, fieldMinimumColumn,
                field->minimumValue ? fromUtf8(*field->minimumValue) : QString{});
        setText(fieldModel_, row, fieldMaximumColumn,
                field->maximumValue ? fromUtf8(*field->maximumValue) : QString{});
        setText(fieldModel_, row, fieldSoftwareAccessColumn,
                accessText(field->softwareAccess));
        setText(fieldModel_, row, fieldHardwareAccessColumn,
                accessText(field->hardwareAccess));
        setText(fieldModel_, row, fieldReadEffectColumn,
                readSideEffectText(field->readSideEffect));
        setText(fieldModel_, row, fieldWriteEffectColumn,
                writeSideEffectText(field->writeSideEffect));
        setText(fieldModel_, row, fieldDescriptionColumn,
                fromUtf8(field->description));
        const auto absoluteLsb = fieldAbsoluteLsb(owner->fields, field->id);
        const bool resetSliceInRange =
            absoluteLsb && *absoluteLsb <= owner->width &&
            field->width() <=
                static_cast<std::uint64_t>(owner->width) - *absoluteLsb;
        const std::optional<regmap::UnsignedValue> reset =
            owner->resetValue && resetSliceInRange
            ? std::optional<regmap::UnsignedValue>(owner->resetValue->slice(
                  static_cast<std::size_t>(*absoluteLsb),
                  static_cast<std::size_t>(field->width())))
            : std::nullopt;
        setText(fieldModel_, row, fieldResetColumn, valueText(reset));
        applyInlineDiagnosticsToRow(fieldModel_, row, false);
        modelBlocker.unblock();
        Q_EMIT fieldModel_->dataChanged(fieldModel_->index(row, 0),
            fieldModel_->index(row, fieldModel_->columnCount() - 1));
        bitfieldView_->setRegister(owner);
        if (field->id == selectedFieldId_) {
            bitfieldView_->setSelectedField(field);
        }
        updated = true;
    }
    if (!updated) {
        return false;
    }

    ++incrementalTableRefreshCount_;
    setProperty("incrementalTableRefreshCount",
                QVariant::fromValue<qulonglong>(incrementalTableRefreshCount_));
    updateSelectedFieldSummary();
    updateContextBar();
    requestDerivedRefresh(false, true);
    updateRowSelectionPresentation();
    updateEditActions();
    if (searchRefreshPending_) {
        searchRefreshPending_ = false;
        if (!globalSearchEdit_->text().trimmed().isEmpty()) {
            refreshSearchCompletion();
        }
    }
    updateDocumentTitle();
    updateOutputStatus();
    updateBottomPanelVisibility();
    return true;
}

void MainWindow::refreshProject()
{
    const PhaseTimer phaseTimer(this, "phaserefreshProjectMs");
    updateNavigationActions();
    rebuildInlineDiagnosticIndex();
    const auto& manifestPath = controller_.manifestPath();
    if (manifestPath == displayedManifestPath_ &&
        !incrementalRefreshAmbiguous_ && refreshIncrementalEdit()) {
        pendingIncrementalObjectId_.clear();
        pendingIncrementalProperty_.clear();
        return;
    }
    pendingIncrementalObjectId_.clear();
    pendingIncrementalProperty_.clear();
    incrementalRefreshAmbiguous_ = false;
    ++fullTableRefreshCount_;
    setProperty("fullTableRefreshCount",
                QVariant::fromValue<qulonglong>(fullTableRefreshCount_));
    const auto* navigationWorkspace = controller_.workspace();
    const bool firstSaveOfDraft = displayedManifestPath_.empty() && !manifestPath.empty()
        && navigationWorkspace && navigationWorkspace->id == navigationWorkspaceId_;
    if (manifestPath != displayedManifestPath_ && !firstSaveOfDraft) {
        selectedAddressId_.clear();
        selectedBlockId_.clear();
        selectedRegisterId_.clear();
        selectedFieldId_.clear();
        openFieldsRegisterId_.clear();
        selectedTagFilter_.clear();
        searchQuery_.clear();
        lastTypedSearchText_.clear();
        suppressNextSearchReturn_ =
            false;
        searchResults_.clear();
        searchResultLabels_.clear();
        searchCompletionModel_->clear();
        searchResultIndex_ = -1;
        resultsPanelRequested_ = false;
        resultsPanelAutoOpenedForProblems_ =
            false;
        searchRefreshPending_ = false;
        globalSearchEdit_->clear();
        searchResultLabel_->clear();
        hierarchyInitialized_ = false;
        navigationWorkspaceId_.clear();
        activeNavigationObjectId_.clear();
    }
    displayedManifestPath_ = manifestPath;
    if (firstSaveOfDraft) saveNavigationState();
    const std::string nextNavigationWorkspaceId =
        navigationWorkspace == nullptr ? std::string{} : navigationWorkspace->id;
    if (nextNavigationWorkspaceId != navigationWorkspaceId_) {
        navigationWorkspaceId_ = nextNavigationWorkspaceId;
        loadNavigationState();
    }
    cleanupNavigationState();
    if (!hierarchyInitialized_ &&
        activeNavigationObjectId_.empty() &&
        selectedAddressId_.empty() &&
        selectedBlockId_.empty() &&
        selectedRegisterId_.empty() &&
        !recentObjectIds_.empty() &&
        navigationWorkspace != nullptr) {
        const std::string& recentId =
            recentObjectIds_.front();
        bool restored = false;
        for (const auto& page :
             navigationWorkspace
                 ->addressSpaces) {
            if (page.id == recentId) {
                selectedAddressId_ =
                    page.id;
                activeNavigationObjectId_ =
                    page.id;
                lastCommandView_ =
                    hierarchyView_;
                restored = true;
                break;
            }
            for (const auto& block :
                 page.blocks) {
                if (block.id ==
                    recentId) {
                    selectedAddressId_ =
                        page.id;
                    selectedBlockId_ =
                        block.id;
                    activeNavigationObjectId_ =
                        block.id;
                    lastCommandView_ =
                        hierarchyView_;
                    restored = true;
                    break;
                }
                const auto recentRegister =
                    std::ranges::find(
                        block.registers,
                        recentId,
                        &regmap::Register::id);
                if (recentRegister !=
                    block.registers.end()) {
                    selectedAddressId_ =
                        page.id;
                    selectedBlockId_ =
                        block.id;
                    selectedRegisterId_ =
                        recentRegister->id;
                    activeNavigationObjectId_ =
                        recentRegister->id;
                    lastCommandView_ =
                        registerView_;
                    restored = true;
                    break;
                }
            }
            if (restored) {
                break;
            }
        }
    }
    populateHierarchy();
    updateHierarchyAddAction();
    updateContextBar();
    updateTagFilter();
    populateRegisters();
    updateFavoritePresentation();
    requestDerivedRefresh(false, true);
    if (searchRefreshPending_) {
        searchRefreshPending_ = false;
        if (!globalSearchEdit_
                 ->text()
                 .trimmed()
                 .isEmpty()) {
            refreshSearchCompletion();
        }
    }
    reloadAction_->setEnabled(!controller_.manifestPath().empty());
    generateAction_->setEnabled(controller_.manifest() && controller_.workspace() &&
                                !controller_.hasProjectErrors());
    updateEditActions();

    updateDocumentTitle();
    updateOutputStatus();
    updateBottomPanelVisibility();
}

void MainWindow::updateDocumentTitle()
{
    if (const auto* workspace = controller_.workspace()) {
        const QString manifestPath =
            fromPath(controller_.manifestPath());
        const QString name = fromUtf8(workspace->name);
        workspaceHeader_->setDocument(controller_.isUntitled() ? name : QFileInfo(manifestPath).fileName(),
                                      manifestPath, controller_.isDirty());
        setWindowFilePath(manifestPath);
        setWindowTitle(controller_.isUntitled() ? name + QStringLiteral("[*] — Csrio")
                       : name + QStringLiteral("[*] — ") + compactProjectIdentity(controller_.manifestPath())
                             + QStringLiteral(" — Csrio"));
        setWindowModified(controller_.isDirty());
    } else {
        workspaceHeader_->setDocument({}, {}, false);
        setWindowFilePath(QString{});
        setWindowModified(false);
        setWindowTitle(QStringLiteral("Csrio"));
    }
}

void MainWindow::updateContextBar()
{
    std::string pageId = selectedAddressId_;
    std::string blockId = selectedBlockId_;
    if (const auto* workspace = controller_.workspace()) {
        bool foundContext = false;
        for (const auto& candidatePage : workspace->addressSpaces) {
            for (const auto& candidateBlock : candidatePage.blocks) {
                const bool selectedBlock = !blockId.empty() && candidateBlock.id == blockId;
                const bool selectedRegister =
                    !selectedRegisterId_.empty() &&
                    std::ranges::any_of(candidateBlock.registers, [&](const regmap::Register& reg) {
                        return reg.id == selectedRegisterId_;
                    });
                if (selectedBlock || selectedRegister) {
                    pageId = candidatePage.id;
                    blockId = candidateBlock.id;
                    foundContext = true;
                    break;
                }
            }
            if (foundContext) {
                break;
            }
        }
    }
    const auto* page = findAddressSpace(pageId);
    const auto* block = findBlock(blockId);
    const bool explicitBlockScope =
        !selectedBlockId_.empty() &&
        activeNavigationObjectId_ ==
            selectedBlockId_ &&
        findBlock(selectedBlockId_) != nullptr;
    const QSignalBlocker pageBaseBlocker(pageBaseEdit_);
    const QSignalBlocker pageWidthBlocker(pageWidthEdit_);
    const QSignalBlocker pageDescriptionBlocker(pageDescriptionEdit_);
    const QSignalBlocker blockBaseBlocker(blockBaseEdit_);
    const QSignalBlocker blockSizeBlocker(blockSizeEdit_);
    const QSignalBlocker blockDescriptionBlocker(blockDescriptionEdit_);

    const QString pageObjectId = page == nullptr ? QString{} : fromUtf8(page->id);
    for (QLineEdit* edit : {pageBaseEdit_, pageWidthEdit_, pageDescriptionEdit_}) {
        edit->setProperty("objectId", pageObjectId);
        edit->setEnabled(page != nullptr);
        edit->setReadOnly(!explicitBlockScope);
        edit->setProperty(
            "aggregateReadOnly",
            page != nullptr && !explicitBlockScope);
    }
    const QString pageContext =
        page == nullptr
        ? QStringLiteral("Page: select in tree")
        : QStringLiteral("Page: %1%2")
              .arg(
                  fromUtf8(page->name),
                  explicitBlockScope
                      ? QString{}
                      : QStringLiteral(
                            " · read-only aggregate"));
    const bool constrainedContext =
        compactLayout_ ||
        (fieldPanel_ != nullptr &&
         WorkbenchControls::panelRequestedVisible(fieldPanel_));
    pageContextLabel_->setText(
        constrainedContext && page != nullptr
            ? QStringLiteral("Page: %1")
                  .arg(fromUtf8(page->name))
            : pageContext);
    pageContextLabel_->setToolTip(
        pageContext);
    pageBaseEdit_->setText(page == nullptr ? QString{} : hex(page->baseAddress));
    pageWidthEdit_->setText(page == nullptr ? QString{} : QString::number(page->addressWidth));
    pageDescriptionEdit_->setText(page == nullptr ? QString{} : fromUtf8(page->description));

    const QString blockObjectId = block == nullptr ? QString{} : fromUtf8(block->id);
    for (QLineEdit* edit : {blockBaseEdit_, blockSizeEdit_, blockDescriptionEdit_}) {
        edit->setProperty("objectId", blockObjectId);
        edit->setEnabled(block != nullptr);
        edit->setReadOnly(!explicitBlockScope);
        edit->setProperty(
            "aggregateReadOnly",
            block != nullptr && !explicitBlockScope);
    }
    const QString blockContext =
        block == nullptr
        ? QStringLiteral("Block: select in tree")
        : QStringLiteral("Block: %1%2")
              .arg(
                  fromUtf8(block->name),
                  explicitBlockScope
                      ? QString{}
                      : QStringLiteral(
                            " · open Block to edit"));
    blockContextLabel_->setText(
        constrainedContext && block != nullptr
            ? QStringLiteral("Block: %1")
                  .arg(fromUtf8(block->name))
            : blockContext);
    blockContextLabel_->setToolTip(
        blockContext);
    blockBaseEdit_->setText(block == nullptr ? QString{} : hex(block->baseAddress));
    blockSizeEdit_->setText(block == nullptr || !block->size ? QString{} : hex(*block->size));
    blockDescriptionEdit_->setText(block == nullptr ? QString{} : fromUtf8(block->description));
}

void MainWindow::populateHierarchy()
{
    const PhaseTimer phaseTimer(this, "phasepopulateHierarchyMs");
    QScopedValueRollback guard(refreshing_, true);
    const bool restoreExpansion =
        hierarchyInitialized_;
    std::set<std::string> expandedObjects;
    QString previousCurrentObject;
    const int previousVerticalScroll =
        restoreExpansion
            ? hierarchyView_->verticalScrollBar()->value() : 0;
    if (restoreExpansion) {
        previousCurrentObject =
            hierarchyView_->currentIndex()
                .data(objectIdRole)
                .toString();
        const auto captureExpansion =
            [&](const auto& self,
                const QModelIndex& parent) -> void {
                for (int row = 0;
                     row < hierarchyModel_->rowCount(parent);
                     ++row) {
                    const QModelIndex index =
                        hierarchyModel_->index(row, 0, parent);
                    if (hierarchyView_->isExpanded(index)) {
                        expandedObjects.insert(
                            index.data(objectIdRole)
                                .toString()
                                .toUtf8()
                                .toStdString());
                    }
                    self(self, index);
                }
            };
        captureExpansion(captureExpansion, {});
    }
    hierarchyModel_->clear();
    hierarchyModel_->setHorizontalHeaderLabels({QStringLiteral("Workspace / Pages / Blocks")});
    const regmap::Workspace* workspace = controller_.workspace();
    if (workspace == nullptr) {
        hierarchyInitialized_ = false;
        return;
    }

    const auto node = [](const std::string& name, const regmap::ObjectId& id, WorkspaceGlyph glyph) {
        auto* entry = editableItem(fromUtf8(name), id, "name", objectIdRole, propertyRole);
        entry->setTextAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        entry->setIcon(workspaceIcon(glyph));
        entry->setToolTip(entry->text());
        return entry;
    };
    auto* workspaceItem = node(workspace->name, workspace->id, WorkspaceGlyph::folder);
    Qt::ItemFlags workspaceFlags = workspaceItem->flags();
    workspaceFlags.setFlag(Qt::ItemIsDragEnabled, false);
    workspaceFlags.setFlag(Qt::ItemIsDropEnabled, true);
    workspaceItem->setFlags(workspaceFlags);
    hierarchyModel_->appendRow(workspaceItem);
    QModelIndex selected = workspaceItem->index();
    QModelIndex firstPageIndex;
    QModelIndex firstBlockIndex;
    for (const auto& addressSpace : workspace->addressSpaces) {
        auto* addressItem = node(addressSpace.name, addressSpace.id, WorkspaceGlyph::page);
        addressItem->setData(fromUtf8(addressSpace.id), addressIdRole);
        Qt::ItemFlags addressFlags = addressItem->flags();
        addressFlags.setFlag(Qt::ItemIsDragEnabled, true);
        addressFlags.setFlag(Qt::ItemIsDropEnabled, true);
        addressItem->setFlags(addressFlags);
        workspaceItem->appendRow(addressItem);
        if (!firstPageIndex.isValid()) {
            firstPageIndex =
                addressItem->index();
        }
        if (addressSpace.id == selectedAddressId_ && selectedBlockId_.empty()) {
            selected = addressItem->index();
        }
        for (const auto& block : addressSpace.blocks) {
            auto* blockItem = node(block.name, block.id, WorkspaceGlyph::block);
            blockItem->setData(fromUtf8(addressSpace.id), addressIdRole);
            blockItem->setData(fromUtf8(block.id), blockIdRole);
            Qt::ItemFlags blockFlags = blockItem->flags();
            blockFlags.setFlag(Qt::ItemIsDragEnabled, true);
            blockFlags.setFlag(Qt::ItemIsDropEnabled, true);
            blockItem->setFlags(blockFlags);
            addressItem->appendRow(blockItem);
            if (!firstBlockIndex.isValid()) {
                firstBlockIndex =
                    blockItem->index();
            }
            if (addressSpace.id == selectedAddressId_ && block.id == selectedBlockId_) {
                selected = blockItem->index();
            }
        }
    }
    if (!restoreExpansion &&
        selectedAddressId_.empty() &&
        selectedBlockId_.empty()) {
        if (firstBlockIndex.isValid()) {
            selected = firstBlockIndex;
        } else if (firstPageIndex.isValid()) {
            selected = firstPageIndex;
        }
    }
    if (!restoreExpansion) {
        hierarchyView_->expandAll();
    } else {
        const auto restoreObjectExpansion =
            [&](const auto& self,
                const QModelIndex& parent) -> void {
                for (int row = 0;
                     row < hierarchyModel_->rowCount(parent);
                     ++row) {
                    const QModelIndex index =
                        hierarchyModel_->index(row, 0, parent);
                    const std::string id =
                        index.data(objectIdRole)
                            .toString()
                            .toUtf8()
                            .toStdString();
                    hierarchyView_->setExpanded(
                        index, expandedObjects.contains(id));
                    self(self, index);
                }
            };
        restoreObjectExpansion(restoreObjectExpansion, {});
    }
    if (selected.isValid()) {
        const std::string newAddressId =
            selected.data(addressIdRole).toString().toUtf8().toStdString();
        const std::string newBlockId = selected.data(blockIdRole).toString().toUtf8().toStdString();
        if (newAddressId != selectedAddressId_ || newBlockId != selectedBlockId_) {
            selectedRegisterId_.clear();
            selectedFieldId_.clear();
            openFieldsRegisterId_.clear();
        }
        selectedAddressId_ = newAddressId;
        selectedBlockId_ = newBlockId;
        hierarchyView_->setCurrentIndex(selected);
        const QString selectedObject =
            selected.data(objectIdRole).toString();
        if (activeNavigationObjectId_.empty() &&
            !selectedObject.isEmpty()) {
            const std::string selectedId =
                selectedObject.toUtf8()
                    .toStdString();
            if (isNavigationObject(
                    selectedId)) {
                activeNavigationObjectId_ =
                    selectedId;
                addSelectedObjectToRecent();
            }
        }
        if (restoreExpansion &&
            selectedObject != previousCurrentObject) {
            for (QModelIndex parent = selected.parent();
                 parent.isValid();
                 parent = parent.parent()) {
                hierarchyView_->setExpanded(parent, true);
            }
            hierarchyView_->scrollTo(selected);
        } else if (restoreExpansion) {
            hierarchyView_->verticalScrollBar()->setValue(
                previousVerticalScroll);
        }
    }
    hierarchyInitialized_ = true;
}

void MainWindow::updateHierarchyAddAction()
{
    const auto setPresentation =
        [this](const QString& wideText,
               const QString& accessibleName,
               const QString& toolTip,
               const bool enabled) {
            hierarchyAddButton_->setText(wideText);
            hierarchyAddButton_
                ->setAccessibleName(
                    accessibleName);
            hierarchyAddButton_->setToolTip(
                toolTip);
            hierarchyAddButton_->setEnabled(
                enabled);
            static_cast<HierarchyTreeView*>(hierarchyView_)->syncRowAction();
        };
    const auto* workspace =
        controller_.workspace();
    if (workspace == nullptr) {
        setPresentation(
            QStringLiteral("+ Page"),
            QStringLiteral("Add Page"),
            QStringLiteral(
                "Open or create a project before adding a Page"),
            false);
        return;
    }
    if (workspace->addressSpaces
            .empty()) {
        setPresentation(
            QStringLiteral(
                "+ First Register"),
            QStringLiteral(
                "Create First Register"),
            QStringLiteral(
                "Create the first Register. Workbench will create a default Page and Block when needed. Shortcut: Insert."),
            true);
        return;
    }

    const QModelIndex current = hierarchyView_->currentIndex();
    if (current.isValid() && !current.data(blockIdRole).toString().isEmpty()) {
        setPresentation(
            QStringLiteral("+ Register"),
            QStringLiteral("Add Register"),
            QStringLiteral(
                "Add a Register to the selected Block. Shortcut: Insert."),
            true);
    } else if (current.isValid() && !current.data(addressIdRole).toString().isEmpty()) {
        setPresentation(
            QStringLiteral("+ Block"),
            QStringLiteral("Add Register Block"),
            QStringLiteral(
                "Add a Register Block to the selected Page. Shortcut: Insert."),
            true);
    } else {
        setPresentation(
            QStringLiteral("+ Page"),
            QStringLiteral("Add Page"),
            QStringLiteral(
                "Add a Page to this Workspace. Shortcut: Insert."),
            true);
    }
}

void MainWindow::populateRegisters()
{
    const PhaseTimer phaseTimer(this, "phasepopulateRegistersMs");
    QScopedValueRollback guard(refreshing_, true);
    const TableSelectionSnapshot previousSelection =
        captureTableSelection(registerView_, objectIdRole, propertyRole);
    const std::string preferredRegister = selectedRegisterId_;
    if (registerColumnsInitialized_) {
        registerHeaderState_ =
            registerView_->horizontalHeader()->saveState();
    }
    registerModel_->clear();
    registerRowsById_.clear();
    registerModel_->setHorizontalHeaderLabels(
        {QStringLiteral("Name"), QStringLiteral("Offset"), QStringLiteral("Address"),
         QStringLiteral("Width / Bits"), QStringLiteral("Value Type"), QStringLiteral("Details"),
         QStringLiteral("Value Range"), QStringLiteral("Initial Value"),
         QStringLiteral("Reset Value"),
         QStringLiteral("Access"), QStringLiteral("Tags"), QStringLiteral("Description"),
         QStringLiteral("Location")});
    registerModel_->horizontalHeaderItem(
        registerRangeColumn)
        ->setToolTip(
            QStringLiteral(
                "intN/uintN only · enter minimum .. maximum"));
    registerModel_->horizontalHeaderItem(
        registerOffsetColumn)
        ->setToolTip(
            QStringLiteral(
                "Byte Offset · enter decimal or 0x-prefixed hexadecimal"));
    registerModel_->horizontalHeaderItem(
        registerAddressColumn)
        ->setToolTip(
            QStringLiteral(
                "Read-only absolute byte address = Page Base + Block Base + Offset"));
    registerModel_->horizontalHeaderItem(
        registerWidthColumn)
        ->setToolTip(
            QStringLiteral(
                "Register width in bits · enter 1 to 32; address slots remain 4 bytes"));
    registerModel_->horizontalHeaderItem(
        registerInitialColumn)
        ->setToolTip(
            QStringLiteral(
                "Initial Value · enter decimal or 0x-prefixed hexadecimal; clear to unset"));
    registerModel_->horizontalHeaderItem(
        registerResetColumn)
        ->setToolTip(
            QStringLiteral(
                "Reset Value · enter decimal or 0x-prefixed hexadecimal; clear to unset"));
    registerModel_->horizontalHeaderItem(
        registerTypeColumn)
        ->setToolTip(
            QStringLiteral(
                "Value interpretation. Width / Bits remains the physical Register width."));
    registerModel_->horizontalHeaderItem(
        registerFieldsColumn)
        ->setToolTip(
            QStringLiteral(
                "Open this Register's Field or Enum details when available"));
    registerModel_->horizontalHeaderItem(
        registerLocationColumn)
        ->setToolTip(
            QStringLiteral(
                "Read-only parent Page / Register Block. Shown in aggregate Page and Workspace views. Double-click or press Enter or Space to open that Block."));

    const regmap::Workspace* workspace = controller_.workspace();
    if (workspace == nullptr) {
        static_cast<RegisterTableView*>(
            registerView_)
            ->setRowReorderEnabled(false);
        if (!registerHeaderState_.isEmpty() &&
            registerView_->horizontalHeader()->restoreState(
                registerHeaderState_)) {
            registerColumnsInitialized_ = true;
        }
        openFieldsRegisterId_.clear();
        populateFields(nullptr);
        setCurrentSource({});
        return;
    }

    const bool explicitBlockScope =
        !selectedBlockId_.empty() &&
        findBlock(selectedBlockId_) !=
            nullptr;
    static_cast<RegisterTableView*>(
        registerView_)
        ->setRowReorderEnabled(
            explicitBlockScope &&
            selectedTagFilter_
                .empty());

    int preferredRow = -1;
    for (const auto& addressSpace : workspace->addressSpaces) {
        if (!selectedAddressId_.empty() && addressSpace.id != selectedAddressId_) {
            continue;
        }
        for (const auto& block : addressSpace.blocks) {
            if (!selectedBlockId_.empty() && block.id != selectedBlockId_) {
                continue;
            }
            for (const auto& reg : block.registers) {
                if (!selectedTagFilter_.empty() &&
                    std::ranges::find(reg.tags, selectedTagFilter_) == reg.tags.end()) {
                    continue;
                }
                std::uint64_t address = 0;
                std::uint64_t blockAddress = 0;
                const bool overflow =
                    addOverflow(addressSpace.baseAddress, block.baseAddress, blockAddress) ||
                    addOverflow(blockAddress, reg.offset, address);
                QList<QStandardItem*> row;
                auto* name =
                    editableItem(fromUtf8(reg.name), reg.id, "name", objectIdRole, propertyRole);
                name->setData(fromUtf8(reg.id), objectIdRole);
                name->setData(fromUtf8(addressSpace.id), addressIdRole);
                name->setData(fromUtf8(block.id), blockIdRole);
                name->setData(
                    reg.addressFixed,
                    fixedAddressRole);
                name->setToolTip(
                    !explicitBlockScope
                        ? QStringLiteral(
                              "Select this Register's Block in Workspace before reordering.")
                        : !selectedTagFilter_.empty()
                        ? QStringLiteral(
                              "Clear the Tag Filter before reordering Registers so hidden rows keep their positions.")
                        : reg.addressFixed
                        ? QStringLiteral(
                              "Fixed address: this Register cannot be dragged until it is made movable.")
                        : QStringLiteral(
                              "Drag this name cell to reorder the Register. If multiple Register rows are selected, they move together."));
                const bool structureDetails =
                    !reg.reserved &&
                    reg.type ==
                        regmap::FieldType::structure;
                const bool enumDetails =
                    !reg.reserved &&
                    (reg.type ==
                         regmap::FieldType::boolean ||
                     reg.type ==
                         regmap::FieldType::enumeration ||
                     !reg.enumValues.empty());
                const bool canOpenDetails =
                    structureDetails ||
                    enumDetails;
                const bool detailsOpen =
                    canOpenDetails &&
                    openFieldsRegisterId_ ==
                        reg.id;
                const std::size_t detailCount =
                    structureDetails
                    ? reg.fields.size()
                    : (reg.type ==
                               regmap::FieldType::
                                   boolean &&
                           reg.enumValues.empty()
                           ? 2U
                           : reg.enumValues.size());
                auto* fieldsAction =
                    item(canOpenDetails
                             ? QStringLiteral("%1 %2 (%3)")
                                   .arg(
                                       detailsOpen
                                       ? QStringLiteral(
                                             "Close")
                                       : QStringLiteral(
                                             "Open"),
                                       structureDetails
                                       ? QStringLiteral(
                                             "Fields")
                                       : QStringLiteral(
                                             "Enum"))
                                   .arg(
                                       detailCount)
                             : QString{});
                fieldsAction->setData(canOpenDetails, openFieldsRole);
                fieldsAction->setData(detailsOpen, fieldsOpenRole);
                fieldsAction->setData(fromUtf8(reg.id), objectIdRole);
                fieldsAction->setToolTip(
                    canOpenDetails
                        ? (detailsOpen
                               ? QStringLiteral(
                                     "Close these Register details. Click, press Enter, or press Space.")
                               : QStringLiteral(
                                     "Open this Register's %1 details. Click, press Enter, or press Space.")
                                     .arg(
                                         structureDetails
                                         ? QStringLiteral(
                                               "Field")
                                         : QStringLiteral(
                                               "Enum")))
                        : QString{});
                const bool numericRange =
                    isNumericValueType(reg.type);
                const bool hasRange =
                    reg.minimumValue.has_value() ||
                    reg.maximumValue.has_value();
                QStandardItem* range =
                    numericRange || hasRange
                        ? editableItem(
                              rangeText(
                                  reg.minimumValue,
                                  reg.maximumValue),
                              reg.id, "range",
                              objectIdRole, propertyRole)
                        : item(QString{});
                range->setToolTip(
                    numericRange
                        ? QStringLiteral(
                              "Double-click and enter minimum .. maximum. "
                              "Either bound may be empty; clear the cell "
                              "to remove the Range.")
                        : (hasRange
                               ? QStringLiteral(
                                     "This non-numeric Register still has "
                                     "Range data. Clear it or change Type.")
                               : QStringLiteral(
                                     "Range is available only for intN or "
                                     "uintN Registers.")));
                auto* type =
                    editableItem(registerTypeText(reg), reg.id, "type",
                                 objectIdRole, propertyRole);
                type->setToolTip(
                    QStringLiteral(
                        "Value interpretation. Width / Bits remains the physical Register width."));
                auto* access =
                    pasteableItem(accessText(reg.access).toUpper(), reg.id, "access",
                                  objectIdRole, propertyRole);
                access->setForeground(
                    WorkbenchTheme::currentTokens()
                        .access);
                access->setFont(
                    fontWithWeight(
                        QFont::DemiBold));
                access->setToolTip(
                    QStringLiteral(
                        "Double-click or press Enter, Space, or F2 to choose Access."));
                auto* tags =
                    pasteableItem(tagsText(reg.tags), reg.id, "tags",
                                  objectIdRole, propertyRole);
                tags->setToolTip(
                    QStringLiteral(
                        "Double-click or press Enter, Space, or F2 to edit Tags."));
                auto* offset =
                    editableItem(hex(reg.offset), reg.id, "offset",
                                 objectIdRole, propertyRole);
                offset->setData(
                    reg.addressFixed,
                    fixedAddressRole);
                offset->setToolTip(
                    QStringLiteral(
                        "Double-click and enter a byte Offset as decimal or 0x-prefixed hexadecimal. %1")
                        .arg(
                            reg.addressFixed
                                ? QStringLiteral("Fixed address: automatic reordering, insert-shift, and delete-shift will not move this Register. Manual Offset edits remain available.")
                                : QStringLiteral("Movable address. Use the context menu or Ctrl+Alt+L to fix it.")));
                if (reg.addressFixed) {
                    offset->setIcon(
                        fixedAddressIcon());
                    offset->setBackground(
                        WorkbenchTheme::currentTokens()
                            .selection);
                    offset->setFont(
                        fontWithWeight(QFont::DemiBold));
                }
                auto* absoluteAddress =
                    item(
                        overflow
                            ? QStringLiteral("overflow")
                            : hex(address));
                absoluteAddress->setToolTip(
                    overflow
                        ? QStringLiteral(
                              "Address overflow: Page Base %1 + Block Base %2 + Offset %3 exceeds 64 bits. Edit one of those values.")
                              .arg(
                                  hex(addressSpace.baseAddress),
                                  hex(block.baseAddress),
                                  hex(reg.offset))
                        : QStringLiteral(
                              "Read-only Address = Page Base %1 + Block Base %2 + Offset %3.")
                              .arg(
                                  hex(addressSpace.baseAddress),
                                  hex(block.baseAddress),
                                  hex(reg.offset)));
                auto* width =
                    editableItem(
                        QString::number(reg.width), reg.id, "width",
                        objectIdRole, propertyRole);
                width->setToolTip(
                    QStringLiteral(
                        "Double-click and enter a Register width from 1 to 32 bits. Address slots remain 4 bytes."));
                auto* initial =
                    editableItem(
                        valueText(reg.initialValue), reg.id, "initial",
                        objectIdRole, propertyRole);
                initial->setToolTip(
                    QStringLiteral(
                        "Double-click and enter decimal or 0x-prefixed hexadecimal fitting Width; clear to unset."));
                auto* reset =
                    editableItem(
                        valueText(reg.resetValue), reg.id, "reset",
                        objectIdRole, propertyRole);
                reset->setToolTip(
                    QStringLiteral(
                        "Double-click and enter decimal or 0x-prefixed hexadecimal fitting Width; clear to unset. Enum/Bool Field slices must match existing values."));
                auto* location =
                    item(
                        QStringLiteral("%1 / %2")
                            .arg(
                                fromUtf8(addressSpace.name),
                                fromUtf8(block.name)));
                location->setTextAlignment(
                    Qt::AlignLeft |
                    Qt::AlignVCenter);
                location->setData(
                    fromUtf8(reg.id),
                    objectIdRole);
                location->setData(
                    fromUtf8(addressSpace.id),
                    addressIdRole);
                location->setData(
                    fromUtf8(block.id),
                    blockIdRole);
                location->setForeground(
                    QApplication::palette()
                        .brush(
                            QPalette::Link));
                location->setFont(
                    fontWithWeight(
                        QFont::Medium));
                location->setToolTip(
                    QStringLiteral(
                        "Read-only location: Page %1 / Register Block %2. Double-click or press Enter or Space to open this Block while keeping the Register selected.")
                        .arg(
                            fromUtf8(addressSpace.name),
                            fromUtf8(block.name)));
                row << name
                    << offset
                    << absoluteAddress
                    << width
                    << type
                    << fieldsAction
                    << range
                    << initial
                    << reset
                    << access
                    << tags
                    << editableItem(fromUtf8(reg.description), reg.id, "description", objectIdRole,
                                    propertyRole)
                    << location;
                for (const int column :
                     {registerOffsetColumn,
                      registerAddressColumn,
                      registerWidthColumn,
                      registerInitialColumn,
                      registerResetColumn}) {
                    row[column]->setFont(
                        monospaceFont());
                }
                offset->setForeground(
                    WorkbenchTheme::currentTokens()
                        .address);
                absoluteAddress->setForeground(
                    WorkbenchTheme::currentTokens()
                        .address);
                reset->setForeground(
                    WorkbenchTheme::currentTokens()
                        .reset);
                if (reg.reserved) {
                    for (auto* current : row) {
                        current->setFont(
                            fontWithWeight(QFont::DemiBold));
                        current->setForeground(
                            WorkbenchTheme::currentTokens()
                                .reserved);
                    }
                }
                const int rowNumber = registerModel_->rowCount();
                registerModel_->appendRow(row);
                registerRowsById_.emplace(
                    reg.id, QPersistentModelIndex(registerModel_->index(rowNumber, 0)));
                applyInlineDiagnosticsToRow(
                    registerModel_, rowNumber, true);
                if (reg.id == preferredRegister) {
                    preferredRow = rowNumber;
                }
            }
        }
    }

    const bool canAddToSelectedBlock =
        explicitBlockScope;
    const bool canBootstrapFirstRegister =
        workspace->addressSpaces.empty();
    const bool showRegisterAddRow =
        canAddToSelectedBlock ||
        canBootstrapFirstRegister;
    QString registerTableDescription =
        canAddToSelectedBlock
            ? QStringLiteral(
                  "Single-click selects cells. Double-click edits editable values. Press Insert anywhere in this table, or activate the final plus row, to add a Register to the selected Block.")
            : canBootstrapFirstRegister
            ? QStringLiteral(
                  "This project is empty. Press Insert or activate the plus row to create a default Page, Block, and first Register.")
            : QStringLiteral(
                  "This table is an aggregate Page or Workspace view. Select a Register Block in the Workspace pane before adding a Register.");
    if (canAddToSelectedBlock &&
        !selectedTagFilter_.empty()) {
        registerTableDescription +=
            QStringLiteral(
                " Register reordering is disabled while the Tag Filter hides rows; clear the filter to reorder.");
    }
    registerView_->setAccessibleDescription(
        registerTableDescription);
    if (showRegisterAddRow) {
        QList<QStandardItem*> addRow;
        for (int column = 0;
             column <=
             registerLocationColumn;
             ++column) {
            addRow << addRowItem(
                column ==
                        registerNameColumn
                    ? QStringLiteral("+")
                    : QString{},
                addRowRole);
        }
        addRow[registerNameColumn]
            ->setToolTip(
                canBootstrapFirstRegister
                    ? QStringLiteral(
                          "Create a default Page, Block, and first Register. Click, activate this cell with Enter or Space, or press Insert anywhere in the Register table.")
                    : QStringLiteral(
                          "Add a Register at the next available address in the selected Block. Click, activate this cell with Enter or Space, or press Insert anywhere in the Register table."));
        registerModel_->appendRow(
            addRow);
    }
    const int dataRowCount =
        registerModel_->rowCount() -
        (showRegisterAddRow ? 1 : 0);
    const bool restoredHeader =
        !registerHeaderState_.isEmpty() &&
        registerView_->horizontalHeader()->restoreState(
            registerHeaderState_);
    if (!restoredHeader) {
        registerView_->resizeColumnsToContents();
        registerView_->setColumnWidth(
            registerFieldsColumn,
            std::max(
                registerView_->columnWidth(
                    registerFieldsColumn),
                140));
    }
    if (restoredHeader || dataRowCount > 0) {
        registerColumnsInitialized_ = true;
        registerHeaderState_ =
            registerView_->horizontalHeader()->saveState();
    }
    applyRegisterColumnVisibility();
    if (preferredRow < 0 && dataRowCount > 0) {
        preferredRow = 0;
    }
    if (preferredRow >= 0) {
        registerView_->setCurrentIndex(registerModel_->index(preferredRow, 0));
        const std::string id = registerModel_->index(preferredRow, 0)
                                   .data(objectIdRole)
                                   .toString()
                                   .toUtf8()
                                   .toStdString();
        if (id != selectedRegisterId_) {
            selectedFieldId_.clear();
            if (openFieldsRegisterId_ != id) {
                openFieldsRegisterId_.clear();
            }
        }
        selectedRegisterId_ = id;
        const regmap::Register* selectedRegister = findRegister(selectedRegisterId_);
        populateFields(selectedRegister);
        if (selectedFieldId_.empty()) {
            setCurrentSource(selectedRegister == nullptr ? regmap::SourceLocation{}
                                                         : selectedRegister->source);
        }
    } else {
        selectedRegisterId_.clear();
        openFieldsRegisterId_.clear();
        populateFields(nullptr);
        setCurrentSource({});
    }
    if (previousSelection.current &&
        previousSelection.current->objectId == selectedRegisterId_) {
        restoreTableSelection(
            registerView_, previousSelection, objectIdRole, propertyRole);
    }
    updateContextBar();
    updateRowSelectionPresentation();
}

void MainWindow::populateFields(const regmap::Register* reg)
{
    const PhaseTimer phaseTimer(this, "phasepopulateFieldsMs");
    QScopedValueRollback guard(refreshing_, true);
    const TableSelectionSnapshot previousSelection =
        captureTableSelection(fieldView_, objectIdRole, propertyRole);
    const std::string preferredField = selectedFieldId_;
    if (fieldColumnsInitialized_) {
        fieldHeaderState_ =
            fieldView_->horizontalHeader()->saveState();
    }
    fieldModel_->clear();
    fieldRowsById_.clear();
    fieldModel_->setHorizontalHeaderLabels(
        {QStringLiteral("Name"), QStringLiteral("Parent"), QStringLiteral("MSB"),
         QStringLiteral("LSB"), QStringLiteral("Width / Bits"), QStringLiteral("Value Type"),
         QStringLiteral("Range Min"), QStringLiteral("Range Max"), QStringLiteral("Access"),
         QStringLiteral("HW Access"), QStringLiteral("Reset Value"),
         QStringLiteral("Read Effect"),
         QStringLiteral("Write Effect"), QStringLiteral("Description")});
    fieldModel_->horizontalHeaderItem(
        fieldMinimumColumn)
        ->setToolTip(
            QStringLiteral("Minimum value for an intN or uintN Field"));
    fieldModel_->horizontalHeaderItem(
        fieldMaximumColumn)
        ->setToolTip(
            QStringLiteral("Maximum value for an intN or uintN Field"));
    fieldModel_->horizontalHeaderItem(
        fieldParentColumn)
        ->setToolTip(
            QStringLiteral(
                "Read-only containing Field path; blank means a top-level Field"));
    fieldModel_->horizontalHeaderItem(
        fieldMsbColumn)
        ->setToolTip(
            QStringLiteral(
                "Editable upper bit index · must be at or above LSB and within the Register"));
    fieldModel_->horizontalHeaderItem(
        fieldLsbColumn)
        ->setToolTip(
            QStringLiteral(
                "Read-only lower bit index · move the Field in the bit layout to change its position"));
    fieldModel_->horizontalHeaderItem(
        fieldWidthColumn)
        ->setToolTip(
            QStringLiteral(
                "Editable bit width · LSB stays fixed and MSB is recalculated"));
    fieldModel_->horizontalHeaderItem(
        fieldResetColumn)
        ->setToolTip(
            QStringLiteral(
                "Derived read-only slice of the containing Register Reset Value"));
    fieldModel_->horizontalHeaderItem(
        fieldTypeColumn)
        ->setToolTip(
            QStringLiteral(
                "Value interpretation. Width / Bits is derived from MSB and LSB."));
    bitfieldView_->setRegister(reg);
    const bool hasFieldEditor =
        reg != nullptr && !reg->reserved && reg->type == regmap::FieldType::structure;
    const bool hasEnumEditor =
        reg != nullptr &&
        !reg->reserved &&
        (reg->type ==
             regmap::FieldType::boolean ||
         reg->type ==
             regmap::FieldType::enumeration ||
         !reg->enumValues.empty());
    const bool hasDetails =
        hasFieldEditor ||
        hasEnumEditor;
    if (!hasDetails && reg != nullptr && openFieldsRegisterId_ == reg->id) {
        openFieldsRegisterId_.clear();
    }
    const bool showDetails =
        hasDetails &&
        reg != nullptr &&
        openFieldsRegisterId_ ==
            reg->id;
    const bool showFieldEditor =
        hasFieldEditor &&
        showDetails;
    fieldHeaderBar_->setVisible(showDetails);
    bitfieldView_->setVisible(showFieldEditor);
    fieldView_->setVisible(showFieldEditor);
    if (showDetails && !showFieldEditor) {
        fieldContextLabel_->setText(
            QStringLiteral(
                "Enum details — %1")
                .arg(
                    fromUtf8(
                        reg->name)));
    }
    if (!showFieldEditor) {
        selectedFieldId_.clear();
        if (!fieldHeaderState_.isEmpty() &&
            fieldView_->horizontalHeader()->restoreState(
                fieldHeaderState_)) {
            fieldColumnsInitialized_ = true;
        }
        restoreTableSelection(
            fieldView_, previousSelection, objectIdRole, propertyRole);
        populateEnumValues(reg, nullptr);
        applyFieldColumnVisibility();
        updateRowSelectionPresentation();
        return;
    }
    fieldContextLabel_->setText(
        QStringLiteral("Fields — %1 · %2")
            .arg(fromUtf8(reg->name))
            .arg(quantityLabel(
                reg->fields.size(),
                QStringLiteral("field"),
                QStringLiteral("fields"))));

    int preferredRow = -1;
    const auto appendFields = [&](const auto& self, const std::vector<regmap::Field>& fields,
                                  const std::string& parentPath,
                                  const int depth) -> void {
        for (const auto& field : fields) {
            QList<QStandardItem*> row;
            auto* name =
                editableItem(fromUtf8(field.name), field.id, "name", objectIdRole, propertyRole);
            name->setData(fromUtf8(field.id), objectIdRole);
            name->setData(depth, fieldDepthRole);
            name->setToolTip(
                parentPath.empty()
                    ? QStringLiteral("Top-level Field %1")
                          .arg(fromUtf8(field.name))
                    : QStringLiteral(
                          "Member Field %1.%2. Bit positions are local to %1.")
                          .arg(fromUtf8(parentPath),
                               fromUtf8(field.name)));
            const bool numericRange =
                isNumericValueType(field.type);
            const bool hasRange =
                field.minimumValue.has_value() ||
                field.maximumValue.has_value();
            auto* minimum =
                numericRange || hasRange
                    ? editableItem(
                          field.minimumValue
                              ? fromUtf8(*field.minimumValue)
                              : QString{},
                          field.id, "minimum",
                          objectIdRole, propertyRole)
                    : item(QString{});
            auto* maximum =
                numericRange || hasRange
                    ? editableItem(
                          field.maximumValue
                              ? fromUtf8(*field.maximumValue)
                              : QString{},
                          field.id, "maximum",
                          objectIdRole, propertyRole)
                    : item(QString{});
            const QString rangeToolTip =
                numericRange
                    ? QStringLiteral(
                          "Numeric Range bound for this intN/uintN Field.")
                    : (hasRange
                           ? QStringLiteral(
                                 "This non-numeric Field still has Range "
                                 "data. Clear it or change Type.")
                           : QStringLiteral(
                                 "Range is available only for intN or "
                                 "uintN Fields."));
            minimum->setToolTip(rangeToolTip);
            maximum->setToolTip(rangeToolTip);
            auto* type =
                editableItem(fieldTypeText(field), field.id, "type",
                             objectIdRole, propertyRole);
            type->setToolTip(
                QStringLiteral(
                    "Value interpretation. Width / Bits is derived from MSB and LSB."));
            auto* msb =
                editableItem(
                    QString::number(field.msb), field.id, "msb",
                    objectIdRole, propertyRole);
            msb->setToolTip(
                QStringLiteral(
                    "Double-click and enter an MSB at or above LSB %1 and below Register width %2. The resulting Field must remain non-overlapping.")
                    .arg(field.lsb)
                    .arg(reg->width));
            auto* lsb =
                item(QString::number(field.lsb));
            lsb->setToolTip(
                QStringLiteral(
                    "LSB is read-only here. Move this Field in the bit layout to change its position."));
            auto* width =
                editableItem(
                    QString::number(field.width()), field.id,
                    "field_width", objectIdRole,
                    propertyRole);
            width->setToolTip(
                QStringLiteral(
                    "Double-click and enter a positive bit count. LSB %1 stays fixed; MSB is recalculated and the Field must remain non-overlapping.")
                    .arg(field.lsb));
            const auto absoluteLsb =
                fieldAbsoluteLsb(reg->fields, field.id);
            const bool resetSliceInRange =
                absoluteLsb &&
                *absoluteLsb <= reg->width &&
                field.width() <=
                    static_cast<std::uint64_t>(reg->width) -
                        *absoluteLsb;
            const std::optional<regmap::UnsignedValue>
                derivedReset =
                    reg->resetValue && resetSliceInRange
                        ? std::optional<regmap::UnsignedValue>(
                              reg->resetValue->slice(
                                  static_cast<std::size_t>(*absoluteLsb),
                                  static_cast<std::size_t>(field.width())))
                        : std::nullopt;
            auto* reset = item(valueText(derivedReset));
            reset->setForeground(
                WorkbenchTheme::currentTokens()
                    .reset);
            reset->setBackground(
                WorkbenchTheme::currentTokens()
                    .panel);
            reset->setFont(
                monospaceFont());
            reset->setToolTip(
                reg->resetValue && resetSliceInRange
                    ? QStringLiteral(
                          "Read-only: bits [%1:%2] derived from Register Reset Value. Edit Reset in the Register table.")
                          .arg(*absoluteLsb + field.width() - 1)
                          .arg(*absoluteLsb)
                    : (reg->resetValue
                           ? QStringLiteral(
                                 "Read-only and blank because this Field is outside the containing Register bit range. Correct its MSB/Width first.")
                           : QStringLiteral(
                                 "Read-only and blank because the containing Register has no Reset Value. Edit Reset in the Register table.")));
            auto* parent =
                item(fromUtf8(parentPath));
            parent->setToolTip(
                parentPath.empty()
                    ? QStringLiteral(
                          "Top-level Field. Parent is read-only.")
                    : QStringLiteral(
                          "Read-only containing Field path: %1")
                          .arg(
                              fromUtf8(
                                  parentPath)));
            row << name << parent
                << msb
                << lsb
                << width
                << type
                << minimum
                << maximum
                << editableItem(accessText(field.softwareAccess), field.id, "sw_access",
                                objectIdRole, propertyRole)
                << editableItem(accessText(field.hardwareAccess), field.id, "hw_access",
                                objectIdRole, propertyRole)
                << reset
                << editableItem(readSideEffectText(field.readSideEffect), field.id,
                                "read_side_effect", objectIdRole, propertyRole)
                << editableItem(writeSideEffectText(field.writeSideEffect), field.id,
                                "write_side_effect", objectIdRole, propertyRole)
                << editableItem(fromUtf8(field.description), field.id, "description", objectIdRole,
                                propertyRole);
            for (const int column :
                 {fieldMsbColumn,
                  fieldLsbColumn,
                  fieldWidthColumn,
                  fieldMinimumColumn,
                  fieldMaximumColumn,
                  fieldResetColumn}) {
                row[column]->setFont(
                    monospaceFont());
            }
            for (const int column :
                 {fieldSoftwareAccessColumn,
                  fieldHardwareAccessColumn}) {
                row[column]->setForeground(
                    WorkbenchTheme::currentTokens()
                        .access);
                row[column]->setFont(
                    fontWithWeight(
                        QFont::DemiBold));
            }
            const int rowNumber = fieldModel_->rowCount();
            fieldModel_->appendRow(row);
            fieldRowsById_.emplace(
                field.id, QPersistentModelIndex(fieldModel_->index(rowNumber, 0)));
            applyInlineDiagnosticsToRow(
                fieldModel_, rowNumber, false);
            if (field.id == preferredField) {
                preferredRow = rowNumber;
            }
            const std::string path =
                parentPath.empty() ? field.name : parentPath + '.' + field.name;
            self(self, field.members, path, depth + 1);
        }
    };
    appendFields(appendFields, reg->fields, {}, 0);
    if (!reg->reserved) {
        QList<QStandardItem*> addRow;
        for (int column = 0; column <= fieldDescriptionColumn; ++column) {
            addRow << addRowItem(column == fieldNameColumn ? QStringLiteral("+") : QString{},
                                 addRowRole);
        }
        addRow[fieldNameColumn]->setToolTip(
            QStringLiteral(
                "Add a Field in the next available bit range. Click, activate this cell with Enter or Space, or press Insert anywhere in the Field table."));
        fieldModel_->appendRow(addRow);
    }
    const int fieldCount = fieldModel_->rowCount() - (reg->reserved ? 0 : 1);
    const bool restoredHeader =
        !fieldHeaderState_.isEmpty() &&
        fieldView_->horizontalHeader()->restoreState(
            fieldHeaderState_);
    if (!restoredHeader) {
        fieldView_->resizeColumnsToContents();
    }
    if (restoredHeader || fieldCount > 0) {
        fieldColumnsInitialized_ = true;
        fieldHeaderState_ =
            fieldView_->horizontalHeader()->saveState();
    }
    if (preferredRow < 0 && fieldCount > 0) {
        preferredRow = 0;
    }
    if (preferredRow >= 0) {
        fieldView_->setCurrentIndex(fieldModel_->index(preferredRow, 0));
        selectedFieldId_ = fieldModel_->index(preferredRow, 0)
                               .data(objectIdRole)
                               .toString()
                               .toUtf8()
                               .toStdString();
        const regmap::Field* selectedField = findField(*reg, selectedFieldId_);
        const regmap::Field* selectedParent =
            parentFieldOf(reg->fields, selectedFieldId_);
        if (selectedParent != nullptr) {
            bitfieldView_->setFieldContainer(
                selectedParent, selectedField);
            const QString parentPath =
                fieldModel_->index(
                    preferredRow,
                    fieldParentColumn)
                    .data()
                    .toString();
            fieldContextLabel_->setText(
                QStringLiteral(
                    "Fields — %1 · %2.%3 · member bits are local to %2")
                    .arg(
                        fromUtf8(reg->name),
                        parentPath,
                        selectedField == nullptr
                            ? QString{}
                            : fromUtf8(selectedField->name)));
        } else {
            bitfieldView_->setSelectedField(
                selectedField);
        }
        populateEnumValues(reg, selectedField);
        setCurrentSource(selectedField == nullptr ? regmap::SourceLocation{}
                                                  : selectedField->source);
    } else {
        selectedFieldId_.clear();
        populateEnumValues(reg, nullptr);
        setCurrentSource(reg->source);
    }
    applyFieldColumnVisibility();
    if (previousSelection.current &&
        previousSelection.current->objectId == selectedFieldId_) {
        restoreTableSelection(
            fieldView_, previousSelection, objectIdRole, propertyRole);
    }
    updateRowSelectionPresentation();
}

void MainWindow::populateEnumValues(const regmap::Register* reg, const regmap::Field* field)
{
    QScopedValueRollback guard(refreshing_, true);
    const TableSelectionSnapshot previousSelection =
        captureTableSelection(enumView_, objectIdRole, propertyRole);
    enumView_->reset();
    enumModel_->clear();
    enumModel_->setHorizontalHeaderLabels(
        {QStringLiteral("Name"), QStringLiteral("Value"), QStringLiteral("Description")});
    enumModel_->horizontalHeaderItem(
        enumValueColumn)
        ->setToolTip(
            QStringLiteral(
                "Unsigned decimal or 0x-prefixed hexadecimal · must fit the owner and be unique"));

    const std::vector<regmap::EnumValue>* enumValues = nullptr;
    regmap::FieldType type = regmap::FieldType::bits;
    QString ownerKind;
    QString ownerName;
    std::uint64_t ownerWidth = 0;
    if (field != nullptr) {
        enumValues = &field->enumValues;
        type = field->type;
        ownerKind = QStringLiteral("Field");
        ownerName = fromUtf8(field->name);
        ownerWidth = field->width();
    } else if (reg != nullptr) {
        enumValues = &reg->enumValues;
        type = reg->type;
        ownerKind = QStringLiteral("Register");
        ownerName = fromUtf8(reg->name);
        ownerWidth = reg->width;
    }
    const bool enumAvailable =
        enumValues != nullptr && (type == regmap::FieldType::boolean ||
                                  type == regmap::FieldType::enumeration || !enumValues->empty());
    const bool implicitBoolean =
        enumValues != nullptr &&
        type == regmap::FieldType::boolean &&
        enumValues->empty();
    const bool hasOpenFieldEditor =
        reg != nullptr && !reg->reserved && reg->type == regmap::FieldType::structure &&
        openFieldsRegisterId_ == reg->id;
    const bool detailsOpen =
        reg != nullptr &&
        openFieldsRegisterId_ ==
            reg->id &&
        (field == nullptr ||
         hasOpenFieldEditor);
    const bool visible =
        enumAvailable &&
        detailsOpen;
    enumPanel_->setProperty(
        "implicitBoolean",
        implicitBoolean);
    enumPanel_->setVisible(visible);
    enumView_->setVisible(
        visible);
    updateEditorPanelMode(
        hasOpenFieldEditor, visible);
    if (!visible) {
        customizeBooleanValuesButton_->setVisible(
            false);
        restoreTableSelection(
            enumView_, previousSelection, objectIdRole, propertyRole);
        return;
    }

    enumContextLabel_->setText(
        type == regmap::FieldType::boolean
            ? QStringLiteral(
                  "%1 Bool Values — %2%3")
                  .arg(
                      ownerKind,
                      ownerName,
                      implicitBoolean
                          ? QStringLiteral(
                                " · implicit")
                          : QString{})
            : QStringLiteral(
                  "%1 Enum Values — %2")
                  .arg(
                      ownerKind,
                      ownerName));
    customizeBooleanValuesButton_->setVisible(
        implicitBoolean);
    enumView_->setAccessibleDescription(
        implicitBoolean
            ? QStringLiteral(
                  "FALSE and TRUE are implicit read-only Boolean values. Use Customize FALSE / TRUE, or press Insert while this table has focus, to make their names and descriptions editable.")
            : QStringLiteral(
                  "Single-click selects cells. Double-click edits editable values. Press Insert anywhere in this table, or activate the final plus row, to add an Enum value."));
    if (implicitBoolean) {
        auto* falseName = item(QStringLiteral("FALSE"));
        auto* falseValue = item(QStringLiteral("0"));
        auto* falseDescription = item(QStringLiteral("Implicit"));
        falseDescription->setTextAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        falseName->setToolTip(
            QStringLiteral(
                "Implicit Boolean value. Use Customize FALSE / TRUE to edit it."));
        falseValue->setToolTip(falseName->toolTip());
        enumModel_->appendRow(
            {falseName, falseValue, falseDescription});
        auto* trueName = item(QStringLiteral("TRUE"));
        auto* trueValue = item(QStringLiteral("1"));
        auto* trueDescription = item(QStringLiteral("Implicit"));
        trueDescription->setTextAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        trueName->setToolTip(
            QStringLiteral(
                "Implicit Boolean value. Use Customize FALSE / TRUE to edit it."));
        trueValue->setToolTip(trueName->toolTip());
        enumModel_->appendRow(
            {trueName, trueValue, trueDescription});
    } else {
        for (const auto& enumValue : *enumValues) {
            auto* value =
                editableItem(
                    fromUtf8(
                        enumValue.value.toHexString()),
                    enumValue.id, "value",
                    objectIdRole, propertyRole);
            value->setToolTip(
                QStringLiteral(
                    "Double-click and enter an unsigned decimal value or 0x-prefixed hexadecimal fitting this %1-bit %2. The value must be unique.")
                    .arg(ownerWidth)
                    .arg(ownerKind));
            enumModel_->appendRow(
                {editableItem(
                     fromUtf8(enumValue.name),
                     enumValue.id, "name",
                     objectIdRole, propertyRole),
                 value,
                 editableItem(
                     fromUtf8(
                         enumValue.description),
                     enumValue.id, "description",
                     objectIdRole, propertyRole)});
        }
        QList<QStandardItem*> addRow;
        for (int column = 0; column <= enumDescriptionColumn; ++column) {
            addRow << addRowItem(column == enumNameColumn ? QStringLiteral("+") : QString{},
                                 addRowRole);
        }
        addRow[enumNameColumn]->setToolTip(
            QStringLiteral(
                "Add the next available Enum value. Click, activate this cell with Enter or Space, or press Insert anywhere in the Enum table."));
        enumModel_->appendRow(addRow);
    }
    enumView_->resizeColumnsToContents();
    restoreTableSelection(
        enumView_, previousSelection, objectIdRole, propertyRole);
}
void MainWindow::rebuildInlineDiagnosticIndex()
{
    decltype(inlineDiagnosticIndex_) next;
    const auto& diagnostics = controller_.diagnostics();
    for (std::size_t index = 0; index < diagnostics.size(); ++index) {
        const auto& diagnostic = diagnostics[index];
        if (diagnostic.objectId.empty() ||
            !diagnostic.code.starts_with("RM3")) {
            continue;
        }
        next[diagnostic.objectId].push_back(diagnostic);
    }
    for (const auto& [id, previous] : inlineDiagnosticIndex_) {
        const auto found = next.find(id);
        if (found == next.end() || found->second != previous)
            pendingInlineDiagnosticIds_.insert(id);
    }
    for (const auto& [id, current] : next) {
        const auto found = inlineDiagnosticIndex_.find(id);
        if (found == inlineDiagnosticIndex_.end() || found->second != current)
            pendingInlineDiagnosticIds_.insert(id);
    }
    inlineDiagnosticIndex_ = std::move(next);
}

void MainWindow::applyInlineDiagnosticsToRow(
    QStandardItemModel* model,
    const int row,
    const bool registerRow)
{
    if (model == nullptr || row < 0 || row >= model->rowCount()) {
        return;
    }
    ++inlineDiagnosticRowVisits_;
    for (int column = 0; column < model->columnCount(); ++column) {
        QStandardItem* current = model->item(row, column);
        if (current == nullptr ||
            !current->data(inlineDiagnosticTextRole).isValid()) {
            continue;
        }
        ++inlineDiagnosticCellUpdates_;
        current->setData(
            current->data(inlineOriginalToolTipRole), Qt::ToolTipRole);
        current->setData(
            current->data(inlineOriginalForegroundRole), Qt::ForegroundRole);
        current->setData(
            current->data(inlineOriginalIconRole), Qt::DecorationRole);
        current->setData(
            current->data(inlineOriginalAccessibleRole),
            Qt::AccessibleDescriptionRole);
        for (const int role :
             {inlineDiagnosticTextRole, inlineOriginalToolTipRole,
              inlineOriginalForegroundRole, inlineOriginalIconRole,
              inlineOriginalAccessibleRole}) {
            current->setData(QVariant{}, role);
        }
    }

    QStandardItem* nameItem = model->item(row, 0);
    if (nameItem == nullptr || nameItem->data(addRowRole).toBool()) {
        return;
    }
    const std::string objectId =
        nameItem->data(objectIdRole).toString().toUtf8().toStdString();
    const auto found = inlineDiagnosticIndex_.find(objectId);
    if (found == inlineDiagnosticIndex_.end()) {
        return;
    }

    struct CellDiagnostics {
        int severity{0};
        QStringList messages;
    };
    std::map<int, CellDiagnostics> byColumn;
    const auto targetColumn = [registerRow](std::string_view code) -> int {
        if (registerRow) {
            if (code == "RM3020") return registerWidthColumn;
            if (code == "RM3023" || code == "RM3052") return registerRangeColumn;
            if (code == "RM3024" || code == "RM3026") return registerAddressColumn;
            if (code == "RM3034" || code == "RM3043") return registerResetColumn;
            if (code == "RM3036" || code == "RM3042" || code == "RM3050") {
                return registerTypeColumn;
            }
            if (code == "RM3051") return registerTagsColumn;
            if (code == "RM3054") return registerInitialColumn;
            return registerNameColumn;
        }
        if (code == "RM3030" || code == "RM3031" || code == "RM3053") {
            return fieldMsbColumn;
        }
        if (code == "RM3032") return fieldSoftwareAccessColumn;
        if (code == "RM3033") return fieldReadEffectColumn;
        if (code == "RM3034" || code == "RM3043") return fieldResetColumn;
        if (code == "RM3036" || code == "RM3042") return fieldTypeColumn;
        if (code == "RM3052") return fieldMinimumColumn;
        return fieldNameColumn;
    };
    for (const auto& diagnostic : found->second) {
        const int severity =
            diagnostic.severity == regmap::DiagnosticSeverity::error
            ? 2
            : 1;
        CellDiagnostics& cell = byColumn[targetColumn(diagnostic.code)];
        cell.severity = std::max(cell.severity, severity);
        cell.messages.push_back(
            QStringLiteral("%1 %2: %3")
                .arg(
                    severity == 2 ? QStringLiteral("Error")
                                  : QStringLiteral("Warning"),
                    fromUtf8(diagnostic.code),
                    fromUtf8(diagnostic.message)));
    }
    for (const auto& [column, diagnostic] : byColumn) {
        QStandardItem* current = model->item(row, column);
        if (current == nullptr || diagnostic.messages.isEmpty()) {
            continue;
        }
        ++inlineDiagnosticCellUpdates_;
        const QString message = diagnostic.messages.join(QLatin1Char('\n'));
        current->setData(current->data(Qt::ToolTipRole),
                         inlineOriginalToolTipRole);
        current->setData(current->data(Qt::ForegroundRole),
                         inlineOriginalForegroundRole);
        current->setData(current->data(Qt::DecorationRole),
                         inlineOriginalIconRole);
        current->setData(current->data(Qt::AccessibleDescriptionRole),
                         inlineOriginalAccessibleRole);
        current->setData(message, inlineDiagnosticTextRole);
        const QString baseToolTip =
            current->data(Qt::ToolTipRole).toString();
        current->setToolTip(
            baseToolTip.isEmpty()
                ? message
                : baseToolTip + QStringLiteral("\n\n") + message);
        current->setData(message, Qt::AccessibleDescriptionRole);
        current->setForeground(
            diagnostic.severity == 2
                ? WorkbenchTheme::currentTokens().diagnosticError
                : WorkbenchTheme::currentTokens().diagnosticWarning);
        current->setIcon(
            QApplication::style()->standardIcon(
                diagnostic.severity == 2
                    ? QStyle::SP_MessageBoxCritical
                    : QStyle::SP_MessageBoxWarning));
    }
}

void MainWindow::refreshInlineDiagnostics()
{
    QScopedValueRollback guard(refreshing_, true);
    const QSignalBlocker registerBlocker(registerModel_);
    const QSignalBlocker fieldBlocker(fieldModel_);
    const auto changedIds = std::exchange(pendingInlineDiagnosticIds_, {});
    for (const auto& id : changedIds) {
        const auto update = [&](const auto& rows, QStandardItemModel* model, bool registers) {
            // Invalid projects can contain duplicate IDs. Keep every displayed
            // row, while unique IDs still require only one hash lookup/visit.
            const auto [begin, end] = rows.equal_range(id);
            for (auto current = begin; current != end; ++current) {
                if (current->second.isValid())
                    applyInlineDiagnosticsToRow(model, current->second.row(), registers);
            }
        };
        update(registerRowsById_, registerModel_, true);
        update(fieldRowsById_, fieldModel_, false);
    }
}

void MainWindow::synchronizeDerivedRefreshContext()
{
    const auto* workspace = controller_.workspace();
    const std::string id = workspace ? workspace->id : std::string{};
    if (derivedRefreshPath_ == controller_.manifestPath() &&
        derivedRefreshWorkspaceId_ == id) return;
    if (derivedRefreshTimer_) derivedRefreshTimer_->stop();
    ++derivedRefreshGeneration_;
    derivedRefreshPath_ = controller_.manifestPath();
    derivedRefreshWorkspaceId_ = id;
    diagnosticsRefreshPending_ = diffRefreshPending_ = false;
    incrementalRefreshAmbiguous_ = false;
    displayedDiagnosticsValid_ = false;
    displayedDiagnostics_.clear();
    pendingInlineDiagnosticIds_.clear();
    inlineDiagnosticIndex_.clear();
}

void MainWindow::requestDerivedRefresh(bool diagnostics, bool differences)
{
    synchronizeDerivedRefreshContext();
    diagnosticsRefreshPending_ |= diagnostics;
    diffRefreshPending_ |= differences;
    if (!derivedRefreshTimer_) {
        derivedRefreshTimer_ = new QTimer(this);
        derivedRefreshTimer_->setObjectName(QStringLiteral("derivedViewRefreshTimer"));
        derivedRefreshTimer_->setSingleShot(true);
        connect(derivedRefreshTimer_, &QTimer::timeout, this, [this] {
            // Do not reset a model while its delegate or structural refresh is active.
            if (modelEditInProgress_ || refreshPending_) {
                derivedRefreshTimer_->start(1);
                return;
            }
            const bool diagnostics = std::exchange(diagnosticsRefreshPending_, false);
            const bool differences = std::exchange(diffRefreshPending_, false);
            const auto generation = derivedRefreshGeneration_;
            const QPointer<MainWindow> guard(this);
            if (diagnostics) {
                refreshInlineDiagnostics();
                if (!guard || generation != derivedRefreshGeneration_) return;
                if (!displayedDiagnosticsValid_ ||
                    displayedDiagnostics_ != controller_.diagnostics()) refreshDiagnostics();
            }
            if (!guard || generation != derivedRefreshGeneration_) return;
            if (differences) refreshDiff();
        });
    }
    // As in ZeroSlack's DiagnosticsRefreshController, accumulate scope while one
    // delivery is pending. The timer owns no old model snapshot and dies with us.
    if (!derivedRefreshTimer_->isActive()) derivedRefreshTimer_->start(0);
}

void MainWindow::refreshDiagnostics()
{
    ++diagnosticsRefreshCount_;
    displayedDiagnostics_ = controller_.diagnostics();
    displayedDiagnosticsValid_ = true;
    QScopedValueRollback refreshGuard(
        refreshing_, true);
    const bool sameProject =
        !controller_.manifestPath()
             .empty() &&
        diagnosticsManifestPath_ ==
            controller_.manifestPath();
    const ResultSelectionSnapshot
        previousSelection =
            sameProject
            ? captureResultSelection(
                  problemsView_,
                  resultKeyRole)
            : ResultSelectionSnapshot{};
    diagnosticsManifestPath_ =
        controller_.manifestPath();

    problemsModel_->clear();
    problemsModel_->setHorizontalHeaderLabels(
        {QStringLiteral("Severity"), QStringLiteral("Code"), QStringLiteral("Message"),
         QStringLiteral("Object ID"), QStringLiteral("Source")});
    const auto& diagnostics = controller_.diagnostics();
    totalDiagnostics_ =
        static_cast<int>(diagnostics.size());
    const auto diagnosticBaseKey =
        [](const regmap::Diagnostic&
               diagnostic) {
            const QString
                diagnosticSource =
                    sourceText(
                        diagnostic.source);
            QString key =
                QStringLiteral(
                    "diagnostic:%1:%2:%3")
                    .arg(
                        fromUtf8(
                            diagnostic.code),
                        fromUtf8(
                            diagnostic.objectId),
                        diagnosticSource);
            if (diagnostic.objectId.empty() &&
                diagnosticSource.isEmpty()) {
                key +=
                    QStringLiteral(":%1")
                        .arg(
                            fromUtf8(
                                diagnostic.message));
            }
            return key;
        };
    QStringList diagnosticBaseKeys;
    diagnosticBaseKeys.reserve(
        static_cast<qsizetype>(
            diagnostics.size()));
    QHash<QString, int>
        diagnosticBaseKeyCounts;
    for (const auto& diagnostic :
         diagnostics) {
        const QString key =
            diagnosticBaseKey(
                diagnostic);
        diagnosticBaseKeys.push_back(
            key);
        ++diagnosticBaseKeyCounts[key];
    }
    QHash<QString, int>
        duplicateDiagnosticOrdinals;
    const int errorCount =
        static_cast<int>(std::ranges::count_if(
            diagnostics,
            [](const regmap::Diagnostic& diagnostic) {
                return diagnostic.severity ==
                    regmap::DiagnosticSeverity::error;
            }));
    const int warningCount =
        static_cast<int>(std::ranges::count_if(
            diagnostics,
            [](const regmap::Diagnostic& diagnostic) {
                return diagnostic.severity ==
                    regmap::DiagnosticSeverity::warning;
            }));
    int nonOutputErrorCount = 0;
    for (const auto& diagnostic : diagnostics) {
        if (diagnostic.severity ==
                regmap::DiagnosticSeverity::error &&
            !diagnostic.code.starts_with("RM4")) {
            ++nonOutputErrorCount;
        }
    }
    std::vector<std::size_t> diagnosticOrder(
        diagnostics.size());
    std::iota(
        diagnosticOrder.begin(),
        diagnosticOrder.end(),
        std::size_t{0});
    const auto severityRank =
        [](const regmap::DiagnosticSeverity severity) {
            switch (severity) {
            case regmap::DiagnosticSeverity::error:
                return 0;
            case regmap::DiagnosticSeverity::warning:
                return 1;
            case regmap::DiagnosticSeverity::information:
                return 2;
            }
            return 3;
        };
    std::ranges::stable_sort(
        diagnosticOrder,
        [&](const std::size_t left,
            const std::size_t right) {
            const auto& leftDiagnostic =
                diagnostics[left];
            const auto& rightDiagnostic =
                diagnostics[right];
            return std::tuple{
                       severityRank(
                           leftDiagnostic.severity),
                       sourceText(
                           leftDiagnostic.source),
                       fromUtf8(
                           leftDiagnostic.code)} <
                std::tuple{
                       severityRank(
                           rightDiagnostic.severity),
                       sourceText(
                           rightDiagnostic.source),
                       fromUtf8(
                           rightDiagnostic.code)};
        });
    const QString filterText =
        diagnosticsFilterEdit_ == nullptr
            ? QString{}
            : diagnosticsFilterEdit_->text()
                  .trimmed();
    const int severityFilter =
        diagnosticsSeverityFilter_ == nullptr
            ? 0
            : diagnosticsSeverityFilter_
                  ->currentIndex();
    const auto matchesSeverity =
        [severityFilter](
            const regmap::DiagnosticSeverity severity) {
            return severityFilter == 0 ||
                (severityFilter == 1 &&
                 severity ==
                     regmap::DiagnosticSeverity::error) ||
                (severityFilter == 2 &&
                 severity ==
                     regmap::DiagnosticSeverity::warning) ||
                (severityFilter == 3 &&
                 severity ==
                     regmap::DiagnosticSeverity::information);
        };
    const auto& theme =
        WorkbenchTheme::currentTokens();
    for (const std::size_t index :
         diagnosticOrder) {
        const auto& diagnostic = diagnostics[index];
        const QString diagnosticSource =
            sourceText(diagnostic.source);
        const QString searchable =
            QStringLiteral("%1 %2 %3 %4 %5")
                .arg(
                    severityText(
                        diagnostic.severity),
                    fromUtf8(
                        diagnostic.code),
                    fromUtf8(
                        diagnostic.message),
                    fromUtf8(
                        diagnostic.objectId),
                    diagnosticSource);
        if (!matchesSeverity(
                diagnostic.severity) ||
            (!filterText.isEmpty() &&
             !searchable.contains(
                 filterText,
                 Qt::CaseInsensitive))) {
            continue;
        }
        auto* severity = item(severityText(diagnostic.severity));
        severity->setData(static_cast<int>(index), rowIndexRole);
        QString diagnosticKey =
            diagnosticBaseKeys[
                static_cast<qsizetype>(
                    index)];
        if (diagnosticBaseKeyCounts[
                diagnosticKey] > 1) {
            diagnosticKey +=
                QStringLiteral(
                    ":message:%1")
                    .arg(
                        fromUtf8(
                            diagnostic.message));
            const int ordinal =
                duplicateDiagnosticOrdinals[
                    diagnosticKey]++;
            diagnosticKey +=
                QStringLiteral(
                    ":occurrence:%1")
                    .arg(ordinal);
        }
        severity->setData(
            diagnosticKey,
            resultKeyRole);
        if (diagnostic.severity == regmap::DiagnosticSeverity::error) {
            severity->setForeground(
                QBrush(theme.diagnosticError));
        } else if (diagnostic.severity == regmap::DiagnosticSeverity::warning) {
            severity->setForeground(
                QBrush(theme.diagnosticWarning));
        } else {
            severity->setForeground(
                QBrush(theme.diagnosticInfo));
        }
        problemsModel_->appendRow(
            {severity, item(fromUtf8(diagnostic.code)),
             leftItem(fromUtf8(diagnostic.message)),
             item(fromUtf8(diagnostic.objectId)),
             leftItem(diagnosticSource)});
    }
    problemsView_->resizeColumnsToContents();
    problemsView_->setColumnHidden(
        3, true);
    problemsView_->setColumnHidden(
        4, compactLayout_);
    auto* problemsHeader =
        problemsView_
            ->horizontalHeader();
    problemsHeader->setStretchLastSection(
        false);
    problemsHeader->setSectionResizeMode(
        QHeaderView::Interactive);
    problemsHeader->setSectionResizeMode(
        0,
        QHeaderView::ResizeToContents);
    problemsHeader->setSectionResizeMode(
        1,
        QHeaderView::ResizeToContents);
    problemsHeader->setSectionResizeMode(
        2,
        QHeaderView::Stretch);
    problemsHeader->setSectionResizeMode(
        4,
        QHeaderView::ResizeToContents);
    if (sameProject) {
        restoreResultSelection(
            problemsView_,
            previousSelection,
            resultKeyRole);
    }
    QStringList summary;
    if (errorCount > 0) {
        summary << (errorCount == 1
                        ? QStringLiteral("1 error")
                        : QStringLiteral("%1 errors")
                              .arg(errorCount));
    }
    if (warningCount > 0) {
        summary << (warningCount == 1
                        ? QStringLiteral("1 warning")
                        : QStringLiteral("%1 warnings")
                              .arg(warningCount));
    }
    const int otherCount =
        static_cast<int>(diagnostics.size()) -
        errorCount - warningCount;
    if (otherCount > 0) {
        summary << (otherCount == 1
                        ? QStringLiteral("1 notice")
                        : QStringLiteral("%1 notices")
                              .arg(otherCount));
    }
    const int visibleDiagnosticCount =
        problemsModel_->rowCount();
    const bool filtered =
        !filterText.isEmpty() ||
        severityFilter != 0;
    problemsSummaryLabel_->setText(
        (summary.empty()
            ? QStringLiteral(
                  "No validation problems")
            : summary.join(
                  QStringLiteral(" · "))) +
        (filtered
             ? QStringLiteral(" · %1 shown")
                   .arg(visibleDiagnosticCount)
             : QString{}));
    problemsSummaryLabel_->setProperty(
        "state",
        errorCount > 0
            ? QStringLiteral("error")
            : QStringLiteral("warning"));
    problemsSummaryLabel_->setAccessibleDescription(
        QStringLiteral(
            "Summary of validation results for the current Workbench model."));
    problemsSummaryLabel_->style()->unpolish(
        problemsSummaryLabel_);
    problemsSummaryLabel_->style()->polish(
        problemsSummaryLabel_);
    tabs_->setTabText(
        0,
        filtered
            ? QStringLiteral("Problems (%1/%2)")
                  .arg(visibleDiagnosticCount)
                  .arg(diagnostics.size())
            : QStringLiteral("Problems (%1)")
                  .arg(diagnostics.size()));
    generateAction_->setEnabled(controller_.manifest() && controller_.workspace() &&
                                !controller_.hasProjectErrors());
    if (errorCount > 0) {
        const bool onlyOutputErrors =
            nonOutputErrorCount == 0 && generatedModel_->rowCount() > 0;
        tabs_->setCurrentIndex(onlyOutputErrors ? 1 : 0);
    } else if (warningCount > 0 &&
               !resultsPanelRequested_) {
        // Keep warnings non-blocking, but make Problems the first
        // view shown if the user explicitly opens Results.
        tabs_->setCurrentIndex(0);
    }
    if (nonOutputErrorCount > 0) {
        if (!resultsPanelRequested_) {
            resultsPanelAutoOpenedForProblems_ =
                true;
        }
        resultsPanelRequested_ = true;
    } else if (
        errorCount == 0 &&
        resultsPanelAutoOpenedForProblems_) {
        resultsPanelAutoOpenedForProblems_ =
            false;
        if (generatedOutputsNeedingRetry_ == 0) {
            resultsPanelRequested_ =
                false;
        }
    }
    updateBottomPanelVisibility();
    updateOutputStatus();
}

void MainWindow::refreshGenerated()
{
    QScopedValueRollback refreshGuard(
        refreshing_, true);
    const bool sameProject =
        !controller_.manifestPath()
             .empty() &&
        generatedManifestPath_ ==
            controller_.manifestPath();
    const ResultSelectionSnapshot
        previousSelection =
            sameProject
            ? captureResultSelection(
                  generatedView_,
                  resultKeyRole)
            : ResultSelectionSnapshot{};
    generatedManifestPath_ =
        controller_.manifestPath();

    generatedModel_->clear();
    generatedModel_->setHorizontalHeaderLabels(
        {QStringLiteral("Target"), QStringLiteral("Path"), QStringLiteral("Status"),
         QStringLiteral("Updated")});
    const auto& artifacts = controller_.artifacts();
    int retryCount = 0;
    const bool modelDirty = controller_.isDirty();
    for (std::size_t index = 0; index < artifacts.size(); ++index) {
        const auto& artifact = artifacts[index];
        auto* kind = item(fromUtf8(regmap::toString(artifact.kind)));
        kind->setData(static_cast<int>(index), rowIndexRole);
        kind->setData(
            QStringLiteral(
                "artifact:%1:%2")
                .arg(
                    kind->text(),
                    fromPath(
                        artifact.path
                            .lexically_normal())),
            resultKeyRole);
        QString failure;
        for (const auto& diagnostic : controller_.diagnostics()) {
            if (diagnostic.severity == regmap::DiagnosticSeverity::error &&
                (diagnostic.code == "RM4000" || diagnostic.code == "RM4100") &&
                diagnostic.source.workbook.lexically_normal() == artifact.path.lexically_normal()) {
                failure = fromUtf8(diagnostic.message);
                break;
            }
        }
        const QFileInfo information(fromPath(artifact.path));
        QString status = QStringLiteral("Synchronized");
        if (!failure.isEmpty()) {
            status = QStringLiteral("Failed");
            ++retryCount;
        } else if (artifact.binaryContent.empty() && controller_.generationPending()) {
            status = modelDirty ? QStringLiteral("Out of date") : QStringLiteral("Generating");
        } else if (!information.exists()) {
            status = QStringLiteral("Missing");
            ++retryCount;
        } else if (modelDirty || artifact.binaryContent.empty()) {
            status = QStringLiteral("Out of date");
            if (!modelDirty) ++retryCount;
        } else if (!controller_.generatedArtifactIsCurrent(index)) {
            status = QStringLiteral("Externally changed");
            ++retryCount;
        }
        auto* statusItem = item(status);
        if (!failure.isEmpty()) {
            statusItem->setToolTip(failure);
        } else if (status == QStringLiteral("Missing")) {
            statusItem->setToolTip(
                QStringLiteral("The generated file is missing; use Retry outputs."));
        } else if (status == QStringLiteral("Out of date")) {
            statusItem->setToolTip(modelDirty ? QStringLiteral("Save to update this output.")
                                              : QStringLiteral("Use Retry outputs to update this output."));
        } else if (status == QStringLiteral("Externally changed")) {
            statusItem->setToolTip(
                QStringLiteral(
                    "This output differs from the saved Workbench model "
                    "or is writable; use Retry outputs to restore it."));
        }
        if (status == QStringLiteral("Out of date") ||
            status == QStringLiteral("Externally changed")) {
            statusItem->setForeground(
                WorkbenchTheme::currentTokens()
                    .outputStale);
        } else if (status != QStringLiteral("Synchronized")) {
            statusItem->setForeground(
                WorkbenchTheme::currentTokens()
                    .outputError);
        } else {
            statusItem->setForeground(
                WorkbenchTheme::currentTokens()
                    .outputCurrent);
        }
        generatedModel_->appendRow(
            {kind, leftItem(fromPath(artifact.path)), statusItem,
             item(information.exists()
                      ? information.lastModified().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"))
                      : QStringLiteral("—"))});
    }
    generatedOutputsNeedingRetry_ = retryCount;
    generatedView_->resizeColumnsToContents();
    auto* generatedHeader =
        generatedView_
            ->horizontalHeader();
    generatedHeader->setStretchLastSection(
        false);
    generatedHeader->setSectionResizeMode(
        QHeaderView::Interactive);
    generatedHeader->setSectionResizeMode(
        0,
        QHeaderView::ResizeToContents);
    generatedHeader->setSectionResizeMode(
        1,
        QHeaderView::Stretch);
    generatedHeader->setSectionResizeMode(
        2,
        QHeaderView::ResizeToContents);
    generatedHeader->setSectionResizeMode(
        3,
        QHeaderView::ResizeToContents);
    if (sameProject) {
        restoreResultSelection(
            generatedView_,
            previousSelection,
            resultKeyRole);
    }
    tabs_->setTabText(1, QStringLiteral("Generated (%1)").arg(artifacts.size()));
    retryOutputsButton_->setVisible(
        retryCount > 0 && !modelDirty);
    if (retryCount > 0 && !modelDirty) {
        tabs_->setCurrentIndex(1);
        resultsPanelRequested_ = true;
    }
    updateBottomPanelVisibility();
    updateOutputStatus();
}

void MainWindow::refreshDiff()
{
    ++diffRefreshCount_;
    QScopedValueRollback refreshGuard(
        refreshing_, true);
    const bool sameProject =
        !controller_.manifestPath()
             .empty() &&
        diffManifestPath_ ==
            controller_.manifestPath();
    const ResultSelectionSnapshot
        previousSelection =
            sameProject
            ? captureResultSelection(
                  diffView_,
                  resultKeyRole)
            : ResultSelectionSnapshot{};
    diffManifestPath_ =
        controller_.manifestPath();

    diffModel_->clear();
    diffModel_->setHorizontalHeaderLabels(
        {QStringLiteral("Change"), QStringLiteral("Object Type"),
         QStringLiteral("Name"), QStringLiteral("Stable ID"),
         QStringLiteral("Summary"), QStringLiteral("Source"),
         QStringLiteral("Origin"), QStringLiteral("Revision")});
    const auto appendChanges =
        [this](
            const std::vector<regmap::ModelChange>& changes,
            const QString& origin,
            const QString& originKey) {
            for (std::size_t index = 0; index < changes.size(); ++index) {
                const auto& change = changes[index];
                auto* kind =
                    item(fromUtf8(regmap::toString(change.change)));
                kind->setData(static_cast<int>(index), rowIndexRole);
                kind->setData(originKey, changeOriginRole);
                kind->setData(
                    static_cast<int>(change.change), changeKindRole);
                kind->setData(fromUtf8(change.id), objectIdRole);
                kind->setData(fromUtf8(change.stableId),
                              externalChangeIdRole);
                kind->setData(
                    QVariant::fromValue<qulonglong>(
                        originKey == QStringLiteral("external")
                            ? controller_.externalChangeGeneration()
                            : 0),
                    externalGenerationRole);
                kind->setData(
                    QStringLiteral("change:%1:%2:%3:%4")
                        .arg(originKey,
                             fromUtf8(regmap::toString(change.objectKind)),
                             fromUtf8(change.id),
                             originKey == QStringLiteral("external")
                                 ? QString::number(
                                       controller_.externalChangeGeneration())
                                 : QStringLiteral("0")),
                    resultKeyRole);
                const auto& source = change.afterSource.empty()
                    ? change.beforeSource
                    : change.afterSource;
                QString summary = fromUtf8(change.summary);
                if (!change.dependencies.empty()) {
                    summary += QStringLiteral(" · %1 required parent change(s)")
                                   .arg(change.dependencies.size());
                }
                const QString revision =
                    originKey == QStringLiteral("external")
                    ? QStringLiteral("g%1 · %2")
                          .arg(controller_.externalChangeGeneration())
                          .arg(controller_.externalChangeDigest().left(10))
                    : QStringLiteral("—");
                diffModel_->appendRow(
                    {kind,
                     item(fromUtf8(regmap::toString(change.objectKind))),
                     item(fromUtf8(change.name)), item(fromUtf8(change.id)),
                     leftItem(summary),
                     leftItem(sourceText(source)), leftItem(origin),
                     leftItem(revision)});
            }
        };
    appendChanges(
        controller_.savedChanges(),
        QStringLiteral("Since save"), QStringLiteral("saved"));
    appendChanges(
        controller_.externalChanges(),
        QStringLiteral("Disk / CLI apply"), QStringLiteral("external"));
    diffView_->resizeColumnsToContents();
    diffView_->setColumnHidden(
        3, true);
    diffView_->setColumnHidden(
        5, true);
    auto* diffHeader =
        diffView_
            ->horizontalHeader();
    diffHeader->setStretchLastSection(
        false);
    diffHeader->setSectionResizeMode(
        QHeaderView::Interactive);
    diffHeader->setSectionResizeMode(
        0,
        QHeaderView::ResizeToContents);
    diffHeader->setSectionResizeMode(
        1,
        QHeaderView::ResizeToContents);
    diffHeader->setSectionResizeMode(
        2,
        QHeaderView::ResizeToContents);
    diffHeader->setSectionResizeMode(
        4,
        QHeaderView::Stretch);
    diffHeader->setSectionResizeMode(
        6,
        QHeaderView::ResizeToContents);
    diffHeader->setSectionResizeMode(
        7,
        QHeaderView::ResizeToContents);
    if (sameProject) {
        restoreResultSelection(
            diffView_,
            previousSelection,
            resultKeyRole);
    }
    tabs_->setTabText(
        2, QStringLiteral("Diff (%1)").arg(diffModel_->rowCount()));
    const bool firstExternalPresentation =
        controller_.hasExternalProjectChange() &&
        controller_.externalChangeGeneration() != 0 &&
        controller_.externalChangeGeneration() !=
            presentedExternalGeneration_;
    updateExternalDecisionBar();
    if (controller_.hasExternalProjectChange()) {
        resultsPanelRequested_ = true;
    }
    updateBottomPanelVisibility();
    // A newly populated Diff tab may still be hidden until visibility is updated.
    if (firstExternalPresentation) {
        tabs_->setCurrentIndex(2);
    }
    if (firstExternalPresentation) {
        presentedExternalGeneration_ =
            controller_.externalChangeGeneration();
    }
    updateOutputStatus();
}

std::vector<std::string> MainWindow::selectedExternalChangeIds() const
{
    std::set<int> rows;
    if (diffView_ != nullptr && diffView_->selectionModel() != nullptr) {
        for (const QModelIndex& index :
             diffView_->selectionModel()->selectedIndexes()) {
            rows.insert(index.row());
        }
        if (rows.empty() && diffView_->currentIndex().isValid()) {
            rows.insert(diffView_->currentIndex().row());
        }
    }
    std::vector<std::string> result;
    for (const int row : rows) {
        const QModelIndex identity = diffModel_->index(row, 0);
        if (identity.data(changeOriginRole).toString() !=
            QStringLiteral("external")) {
            continue;
        }
        const std::string stableId = identity.data(externalChangeIdRole)
            .toString().toUtf8().toStdString();
        if (!stableId.empty()) {
            result.push_back(stableId);
        }
    }
    return result;
}

std::vector<std::string> MainWindow::allExternalChangeIds() const
{
    std::vector<std::string> result;
    result.reserve(controller_.externalChanges().size());
    for (const regmap::ModelChange& change : controller_.externalChanges()) {
        result.push_back(change.stableId);
    }
    return result;
}

void MainWindow::updateExternalDecisionBar()
{
    if (externalDecisionBar_ == nullptr) {
        return;
    }
    const bool pending = controller_.hasExternalProjectChange();
    externalDecisionBar_->setVisible(pending);
    if (!pending) {
        return;
    }
    const QString status = controller_.externalChangeStatus().isEmpty()
        ? QStringLiteral(
              "Disk / CLI revision detected; review changes before Save or Reload")
        : controller_.externalChangeStatus();
    externalDecisionStatusLabel_->setText(status);
    const bool invalid = status.contains(
        QStringLiteral("invalid"), Qt::CaseInsensitive);
    externalDecisionStatusLabel_->setProperty(
        "state", invalid ? QStringLiteral("error") : QStringLiteral("pending"));
    externalDecisionStatusLabel_->style()->unpolish(
        externalDecisionStatusLabel_);
    externalDecisionStatusLabel_->style()->polish(
        externalDecisionStatusLabel_);
    const bool hasChanges = !controller_.externalChanges().empty();
    const bool hasSelection = !selectedExternalChangeIds().empty();
    previewExternalButton_->setEnabled(hasSelection && !invalid);
    acceptExternalButton_->setEnabled(
        hasSelection && !invalid);
    rejectExternalButton_->setEnabled(hasSelection && !invalid);
    acceptAllExternalButton_->setEnabled(
        hasChanges && !invalid);
    rejectAllExternalButton_->setEnabled(hasChanges && !invalid);
}

void MainWindow::previewExternalSelection(const bool all)
{
    if (!commitActiveEditor()) {
        externalDecisionStatusLabel_->setProperty(
            "state", QStringLiteral("error"));
        externalDecisionStatusLabel_->setText(
            QStringLiteral(
                "Preview paused: finish or cancel the active invalid editor; no model or disk value changed"));
        return;
    }
    const std::vector<std::string> requested =
        all ? allExternalChangeIds() : selectedExternalChangeIds();
    if (requested.empty()) {
        externalDecisionStatusLabel_->setProperty(
            "state", QStringLiteral("warning"));
        externalDecisionStatusLabel_->setText(
            QStringLiteral("Select at least one Disk / CLI diff row"));
        return;
    }
    const regmap::WorkspaceChangePlan plan =
        controller_.previewExternalChanges(
            requested, controller_.externalChangeGeneration());
    const auto error = std::ranges::find_if(
        plan.diagnostics,
        [](const regmap::Diagnostic& diagnostic) {
            return diagnostic.severity ==
                regmap::DiagnosticSeverity::error;
        });
    if (!plan.valid()) {
        externalDecisionStatusLabel_->setProperty(
            "state", QStringLiteral("error"));
        externalDecisionStatusLabel_->setText(
            error == plan.diagnostics.end()
                ? QStringLiteral("External change preview failed")
                : QStringLiteral("Preview blocked: %1")
                      .arg(fromUtf8(error->message)));
        return;
    }
    const std::size_t dependencyCount =
        plan.changes.size() > requested.size()
        ? plan.changes.size() - requested.size()
        : 0;
    const std::size_t warnings = static_cast<std::size_t>(std::ranges::count_if(
        plan.diagnostics,
        [](const regmap::Diagnostic& diagnostic) {
            return diagnostic.severity ==
                regmap::DiagnosticSeverity::warning;
        }));
    externalDecisionStatusLabel_->setProperty(
        "state", warnings == 0 ? QStringLiteral("success")
                                : QStringLiteral("warning"));
    externalDecisionStatusLabel_->setText(
        QStringLiteral(
            "Preview passed: %1 selected, %2 dependency change(s) included, %3 warning(s); Accept is one undoable edit and does not write disk")
            .arg(requested.size())
            .arg(dependencyCount)
            .arg(warnings));
}

void MainWindow::acceptExternalSelection(const bool all)
{
    if (!commitActiveEditor()) {
        updateExternalDecisionBar();
        statusBar()->showMessage(
            QStringLiteral(
                "External Accept paused: active editor value is invalid and was retained"),
            6000);
        return;
    }
    const std::vector<std::string> requested =
        all ? allExternalChangeIds() : selectedExternalChangeIds();
    const regmap::WorkspaceChangePlan preview =
        controller_.previewExternalChanges(
            requested, controller_.externalChangeGeneration());
    if (!preview.valid()) {
        previewExternalSelection(all);
        return;
    }
    const std::size_t removals = static_cast<std::size_t>(std::ranges::count_if(
        preview.changes,
        [](const regmap::ModelChange& change) {
            return change.change == regmap::ChangeKind::removed;
        }));
    if (removals > 0) {
        QMessageBox dialog(QMessageBox::Warning,
                           QStringLiteral("Accept External Removals"),
                           QStringLiteral(
                               "Accept %1 external change(s), including %2 removal(s)?")
                               .arg(preview.changes.size())
                               .arg(removals),
                           QMessageBox::Cancel,
                           this);
        dialog.setInformativeText(
            QStringLiteral(
                "Dependencies are included and validation passed. Workbench changes in one undoable step; the project file is not written until an explicit Save choice."));
        QPushButton* accept = dialog.addButton(
            QStringLiteral("Accept into Workbench"), QMessageBox::AcceptRole);
        accept->setObjectName(
            QStringLiteral("confirmExternalAcceptButton"));
        dialog.setDefaultButton(QMessageBox::Cancel);
        dialog.exec();
        if (dialog.clickedButton() != accept) {
            externalDecisionStatusLabel_->setText(
                QStringLiteral(
                    "External Accept canceled; Workbench and disk are unchanged"));
            return;
        }
    }
    QString failure;
    if (!controller_.acceptExternalChanges(
            requested, controller_.externalChangeGeneration(), &failure)) {
        externalDecisionStatusLabel_->setProperty(
            "state", QStringLiteral("error"));
        externalDecisionStatusLabel_->setText(
            QStringLiteral("Accept blocked: %1").arg(failure));
        return;
    }
    updateExternalDecisionBar();
}

void MainWindow::rejectExternalSelection(const bool all)
{
    if (!commitActiveEditor()) {
        updateExternalDecisionBar();
        statusBar()->showMessage(
            QStringLiteral(
                "External Reject paused: active editor value is invalid and was retained"),
            6000);
        return;
    }
    const std::vector<std::string> requested =
        all ? allExternalChangeIds() : selectedExternalChangeIds();
    QString failure;
    if (!controller_.rejectExternalChanges(
            requested, controller_.externalChangeGeneration(), &failure)) {
        externalDecisionStatusLabel_->setProperty(
            "state", QStringLiteral("error"));
        externalDecisionStatusLabel_->setText(
            QStringLiteral("Reject blocked: %1").arg(failure));
        return;
    }
    updateExternalDecisionBar();
}

void MainWindow::activateProblemIndex(
    const QModelIndex& index)
{
    if (!index.isValid() ||
        !commitActiveEditor()) {
        return;
    }
    const int diagnosticIndex =
        problemsModel_->index(
            index.row(), 0)
            .data(rowIndexRole)
            .toInt();
    if (diagnosticIndex < 0 ||
        static_cast<std::size_t>(
            diagnosticIndex) >=
            controller_.diagnostics().size()) {
        return;
    }
    const auto& diagnostic =
        controller_.diagnostics()[
            static_cast<std::size_t>(
                diagnosticIndex)];
    const bool located =
        !diagnostic.objectId.empty() &&
        navigateToObject(
            diagnostic.objectId,
            true);
    const QString navigationFeedback =
        located
            ? statusBar()
                  ->currentMessage()
            : QString{};
    if (!located) {
        if (!diagnostic.source.empty()) {
            openSource(
                diagnostic.source);
        } else {
            problemsView_->setFocus(
                Qt::OtherFocusReason);
        }
    }
    QString feedback =
        QStringLiteral(
            "Problem %1 of %2 · %3: %4")
            .arg(index.row() + 1)
            .arg(
                problemsModel_
                    ->rowCount())
            .arg(
                fromUtf8(
                    diagnostic.code),
                fromUtf8(
                    diagnostic.message));
    if (!navigationFeedback
             .isEmpty()) {
        feedback +=
            QStringLiteral(" · ") +
            navigationFeedback;
    }
    statusBar()->showMessage(
        feedback,
        7000);
}

void MainWindow::activateGeneratedIndex(
    const QModelIndex& index)
{
    if (!index.isValid() ||
        !commitActiveEditor()) {
        return;
    }
    const int artifactIndex =
        generatedModel_->index(
            index.row(), 0)
            .data(rowIndexRole)
            .toInt();
    if (artifactIndex < 0 ||
        static_cast<std::size_t>(
            artifactIndex) >=
            controller_.artifacts().size()) {
        return;
    }
    const auto& artifact =
        controller_.artifacts()[
            static_cast<std::size_t>(
                artifactIndex)];
    const QFileInfo information(
        fromPath(artifact.path));
    if (!information.isFile()) {
        statusBar()->showMessage(
            QStringLiteral(
                "Generated file is missing: %1 · use Retry outputs")
                .arg(
                    QDir::
                        toNativeSeparators(
                            information
                                .absoluteFilePath())),
            7000);
        return;
    }
    if (!SourceNavigation::openFile(
            artifact.path)) {
        statusBar()->showMessage(
            QStringLiteral(
                "Could not open generated file: %1 · check the default application and file permissions")
                .arg(
                    QDir::
                        toNativeSeparators(
                            information
                                .absoluteFilePath())),
            7000);
        return;
    }
    const QString target =
        fromUtf8(
            regmap::toString(
                artifact.kind));
    const QString status =
        generatedModel_->index(
            index.row(), 2)
            .data()
            .toString();
    if (status ==
        QStringLiteral(
            "Out of date")) {
        statusBar()->showMessage(
            QStringLiteral(
                "Opened last saved %1; unsaved Workbench changes are not included")
                .arg(target),
            7000);
    } else if (
        status ==
        QStringLiteral(
            "Failed")) {
        statusBar()->showMessage(
            QStringLiteral(
                "Opened existing %1; the latest generation failed")
                .arg(target),
            7000);
    } else if (
        status ==
        QStringLiteral(
            "Externally changed")) {
        statusBar()->showMessage(
            QStringLiteral(
                "Opened externally changed %1; use Retry outputs to restore the Workbench version")
                .arg(target),
            7000);
    } else {
        statusBar()->showMessage(
            QStringLiteral(
                "Opened generated %1")
                .arg(target),
            4000);
    }
}

void MainWindow::activateDiffIndex(
    const QModelIndex& index)
{
    if (!index.isValid() ||
        !commitActiveEditor()) {
        return;
    }
    const int changeIndex =
        diffModel_->index(
            index.row(), 0)
            .data(rowIndexRole)
            .toInt();
    const QString origin =
        diffModel_->index(index.row(), 0)
            .data(changeOriginRole)
            .toString();
    const std::vector<regmap::ModelChange>* changes = nullptr;
    if (origin == QStringLiteral("saved")) {
        changes = &controller_.savedChanges();
    } else if (origin == QStringLiteral("external")) {
        changes = &controller_.externalChanges();
    }
    if (changeIndex >= 0 &&
        changes != nullptr &&
        static_cast<std::size_t>(changeIndex) < changes->size()) {
        const auto& change =
            (*changes)[
                static_cast<std::size_t>(
                    changeIndex)];
        const bool absentFromCurrent =
            origin == QStringLiteral("external")
            ? change.change == regmap::ChangeKind::added
            : change.change == regmap::ChangeKind::removed;
        if (absentFromCurrent) {
            diffView_->setFocus(
                Qt::OtherFocusReason);
            statusBar()->showMessage(
                origin == QStringLiteral("external")
                    ? QStringLiteral(
                          "Incoming disk / CLI %1 %2 is not loaded because the current Workbench model is protected")
                          .arg(
                              fromUtf8(regmap::toString(change.objectKind)),
                              fromUtf8(change.name))
                    : QStringLiteral(
                          "Removed %1 %2 is not present in the current Workbench model · Undo (Ctrl+Z) can restore the deletion")
                          .arg(
                              fromUtf8(regmap::toString(change.objectKind)),
                              fromUtf8(change.name)),
                7000);
            return;
        }
        if (!navigateToObject(
                change.id,
                true)) {
            const auto& source =
                change.afterSource.empty()
                ? change.beforeSource
                : change.afterSource;
            if (!source.empty()) {
                openSource(source);
            } else {
                diffView_->setFocus(
                    Qt::OtherFocusReason);
                statusBar()->showMessage(
                    QStringLiteral(
                        "Could not locate changed %1 %2 in the current Workbench model")
                        .arg(
                            fromUtf8(
                                regmap::toString(
                                    change.objectKind)),
                            fromUtf8(
                                change.name)),
                    7000);
            }
        }
        return;
    }
    const std::string objectId =
        diffModel_->index(
            index.row(), 3)
            .data()
            .toString()
            .toUtf8()
            .toStdString();
    if (!navigateToObject(
            objectId,
            true)) {
        diffView_->setFocus(
            Qt::OtherFocusReason);
        statusBar()->showMessage(
            QStringLiteral(
                "Could not locate the conflict object in the current Workbench model"),
            7000);
    }
}

void MainWindow::showProblemContextMenu(
    const QPoint& position)
{
    QModelIndex index =
        problemsView_->indexAt(
            position);
    if (!index.isValid()) {
        index =
            problemsView_
                ->currentIndex();
    }
    if (!index.isValid()) {
        return;
    }
    const QModelIndex contextCurrent =
        prepareContextSelection(
            problemsView_, index);
    problemsView_->selectionModel()
        ->setCurrentIndex(
            contextCurrent,
            QItemSelectionModel::NoUpdate);
    lastCommandView_ =
        problemsView_;
    updateEditActions();

    const std::unique_ptr<QMenu> ownedMenu(WorkbenchControls::menu(this));
    QMenu& menu = *ownedMenu;
    menu.setObjectName(
        QStringLiteral(
            "problemContextMenu"));
    menu.setToolTipsVisible(true);
    QAction* locate =
        menu.addAction(
            QStringLiteral(
                "Locate Affected Object"));
    locate->setObjectName(
        QStringLiteral(
            "locateProblemContextAction"));
    menu.addSeparator();
    menu.addAction(copyAction_);
    menu.addAction(pasteAction_);
    QAction* chosen =
        menu.exec(
            problemsView_->viewport()
                ->mapToGlobal(position));
    lastCommandView_ =
        problemsView_;
    updateEditActions();
    if (chosen == locate) {
        activateProblemIndex(index);
    }
}

void MainWindow::showGeneratedContextMenu(
    const QPoint& position)
{
    QModelIndex index =
        generatedView_->indexAt(position);
    if (!index.isValid()) {
        index =
            generatedView_->currentIndex();
    }
    if (!index.isValid()) {
        return;
    }
    const QModelIndex contextCurrent =
        prepareContextSelection(
            generatedView_, index);
    generatedView_->selectionModel()
        ->setCurrentIndex(
            contextCurrent,
            QItemSelectionModel::NoUpdate);
    lastCommandView_ =
        generatedView_;
    updateEditActions();
    const int artifactIndex =
        generatedModel_->index(
            index.row(), 0)
            .data(rowIndexRole)
            .toInt();
    if (artifactIndex < 0 ||
        static_cast<std::size_t>(
            artifactIndex) >=
            controller_.artifacts().size()) {
        return;
    }
    // Workbook generation can replace both the artifact vector and table rows during exec().
    const auto artifactPath = controller_.artifacts()[static_cast<std::size_t>(artifactIndex)].path;
    const std::unique_ptr<QMenu> ownedMenu(WorkbenchControls::menu(this));
    QMenu& menu = *ownedMenu;
    menu.setObjectName(
        QStringLiteral(
            "generatedContextMenu"));
    menu.setToolTipsVisible(true);
    QAction* open = menu.addAction(
        QStringLiteral("Open File"));
    open->setObjectName(
        QStringLiteral(
            "openGeneratedFileAction"));
    const QFileInfo artifactInformation(fromPath(artifactPath));
    open->setEnabled(
        artifactInformation.isFile());
    if (!open->isEnabled()) {
        open->setToolTip(
            QStringLiteral(
                "The generated file is missing. Use Retry outputs to recreate it."));
    }
    menu.addSeparator();
    menu.addAction(copyAction_);
    menu.addAction(pasteAction_);
    QAction* copyPath = menu.addAction(
        QStringLiteral("Copy Path"));
    copyPath->setObjectName(
        QStringLiteral(
            "copyGeneratedPathAction"));
    QAction* openFolder = menu.addAction(
        QStringLiteral(
            "Open Containing Folder"));
    openFolder->setObjectName(
        QStringLiteral(
            "openGeneratedFolderAction"));
    const QFileInfo directoryInformation(
        artifactInformation
            .absolutePath());
    openFolder->setEnabled(
        directoryInformation.isDir());
    if (!openFolder->isEnabled()) {
        openFolder->setToolTip(
            QStringLiteral(
                "The containing folder does not exist."));
    }
    QAction* chosen = menu.exec(
        generatedView_->viewport()
            ->mapToGlobal(position));
    lastCommandView_ =
        generatedView_;
    updateEditActions();
    if (chosen == open) {
        const auto rows = generatedModel_->findItems(fromPath(artifactPath), Qt::MatchExactly, 1);
        if (!rows.empty()) activateGeneratedIndex(rows.front()->index());
        return;
    }
    if (chosen == copyPath) {
        const QString path =
            QDir::toNativeSeparators(
                fromPath(artifactPath));
        QApplication::clipboard()->setText(
            path);
        statusBar()->showMessage(
            QStringLiteral(
                "Generated path copied"),
            3000);
        return;
    }
    if (chosen == openFolder) {
        const auto directory =
            artifactPath.parent_path();
        if (directory.empty() ||
            !SourceNavigation::openFile(
                directory)) {
            statusBar()->showMessage(
                QStringLiteral(
                    "Could not open containing folder"),
                5000);
        }
    }
}

void MainWindow::showDiffContextMenu(
    const QPoint& position)
{
    QModelIndex index =
        diffView_->indexAt(position);
    if (!index.isValid()) {
        index =
            diffView_
                ->currentIndex();
    }
    if (!index.isValid()) {
        return;
    }
    const QModelIndex contextCurrent =
        prepareContextSelection(
            diffView_, index);
    diffView_->selectionModel()
        ->setCurrentIndex(
            contextCurrent,
            QItemSelectionModel::NoUpdate);
    lastCommandView_ =
        diffView_;
    updateEditActions();

    const std::unique_ptr<QMenu> ownedMenu(WorkbenchControls::menu(this));
    QMenu& menu = *ownedMenu;
    menu.setObjectName(
        QStringLiteral(
            "diffContextMenu"));
    menu.setToolTipsVisible(true);
    const bool removed =
        diffModel_->index(
            index.row(), 0)
            .data()
            .toString() ==
        QStringLiteral("Removed");
    QAction* locate =
        menu.addAction(
            removed
                ? QStringLiteral(
                      "Explain Removed Object")
                : QStringLiteral(
                      "Locate Changed Object"));
    locate->setObjectName(
        QStringLiteral(
            "locateDiffContextAction"));
    QAction* previewExternal = nullptr;
    QAction* acceptExternal = nullptr;
    QAction* rejectExternal = nullptr;
    QAction* acceptAllExternal = nullptr;
    QAction* rejectAllExternal = nullptr;
    const bool external =
        diffModel_->index(index.row(), 0)
            .data(changeOriginRole)
            .toString() == QStringLiteral("external");
    if (external) {
        menu.addSeparator();
        previewExternal = menu.addAction(
            QStringLiteral("Preview External Selection"));
        previewExternal->setObjectName(
            QStringLiteral("previewExternalContextAction"));
        acceptExternal = menu.addAction(
            QStringLiteral("Accept External Selection"));
        acceptExternal->setObjectName(
            QStringLiteral("acceptExternalContextAction"));
        rejectExternal = menu.addAction(
            QStringLiteral("Reject External Selection"));
        rejectExternal->setObjectName(
            QStringLiteral("rejectExternalContextAction"));
        acceptAllExternal = menu.addAction(
            QStringLiteral("Accept All External Changes"));
        acceptAllExternal->setObjectName(
            QStringLiteral("acceptAllExternalContextAction"));
        rejectAllExternal = menu.addAction(
            QStringLiteral("Reject All External Changes"));
        rejectAllExternal->setObjectName(
            QStringLiteral("rejectAllExternalContextAction"));
    }
    menu.addSeparator();
    menu.addAction(copyAction_);
    menu.addAction(pasteAction_);
    QAction* chosen =
        menu.exec(
            diffView_->viewport()
                ->mapToGlobal(position));
    lastCommandView_ =
        diffView_;
    updateEditActions();
    if (chosen == locate) {
        activateDiffIndex(index);
    } else if (chosen == previewExternal) {
        previewExternalSelection(false);
    } else if (chosen == acceptExternal) {
        acceptExternalSelection(false);
    } else if (chosen == rejectExternal) {
        rejectExternalSelection(false);
    } else if (chosen == acceptAllExternal) {
        acceptExternalSelection(true);
    } else if (chosen == rejectAllExternal) {
        rejectExternalSelection(true);
    }
}

void MainWindow::setResultsPanelRequested(
    const bool requested)
{
    if (!commitActiveEditor()) {
        updateBottomPanelVisibility();
        return;
    }
    const bool hasResults =
        totalDiagnostics_ > 0 ||
        generatedModel_->rowCount() > 0 ||
        diffModel_->rowCount() > 0;
    resultsPanelRequested_ =
        requested &&
        hasResults;
    resultsPanelAutoOpenedForProblems_ =
        false;
    updateBottomPanelVisibility();
}

void MainWindow::updateBottomPanelVisibility()
{
    const bool showProblems = totalDiagnostics_ > 0;
    const bool showGenerated = generatedModel_->rowCount() > 0;
    const bool showDiff = diffModel_->rowCount() > 0 ||
        controller_.hasExternalProjectChange();
    tabs_->setTabVisible(0, showProblems);
    tabs_->setTabVisible(1, showGenerated);
    tabs_->setTabVisible(2, showDiff);
    const bool hasResults =
        showProblems ||
        showGenerated ||
        showDiff;
    if (!hasResults) {
        resultsPanelRequested_ = false;
    }
    const bool showPanel =
        hasResults &&
        resultsPanelRequested_;
    if (showPanel) tabs_->show();
    WorkbenchControls::setPanelVisible(resultsPanel_, showPanel);
    if (!showPanel) tabs_->hide();
    if (showPanel &&
        resultsSplitter_ != nullptr) {
        const QList<int> sizes =
            resultsSplitter_->sizes();
        if (sizes.size() == 2 &&
            sizes[1] < 120) {
            const int total =
                std::max(
                    resultsSplitter_->height(),
                    sizes[0] + sizes[1]);
            const int lower =
                std::clamp(
                    total / 3,
                    180,
                    std::max(180, total - 160));
            resultsSplitter_->setSizes(
                {std::max(160, total - lower),
                 lower});
        }
    }
    if (resultsToggleButton_ != nullptr) {
        const int pendingTotal =
            totalDiagnostics_ +
            diffModel_->rowCount() +
            static_cast<int>(generatedOutputsNeedingRetry_);
        resultsToggleButton_->setText(
            pendingTotal > 0
            ? QStringLiteral(
                  "Results (%1)")
                  .arg(pendingTotal)
            : QStringLiteral(
                  "Results"));
        resultsToggleButton_->setEnabled(
            hasResults);
        resultsToggleButton_->setToolTip(
            QStringLiteral(
                "Show or hide Results (Ctrl+J): %1, %2, %3")
                .arg(quantityLabel(
                    totalDiagnostics_,
                    QStringLiteral("problem"),
                    QStringLiteral("problems")))
                .arg(quantityLabel(
                    generatedModel_->rowCount(),
                    QStringLiteral("generated output"),
                    QStringLiteral("generated outputs")))
                .arg(quantityLabel(
                    diffModel_->rowCount(),
                    QStringLiteral("pending change"),
                    QStringLiteral("pending changes"))));
        resultsToggleButton_->setAccessibleName(
            QStringLiteral(
                "Results: %1, %2, %3")
                .arg(quantityLabel(
                    totalDiagnostics_,
                    QStringLiteral("problem"),
                    QStringLiteral("problems")))
                .arg(quantityLabel(
                    generatedModel_->rowCount(),
                    QStringLiteral("generated output"),
                    QStringLiteral("generated outputs")))
                .arg(quantityLabel(
                    diffModel_->rowCount(),
                    QStringLiteral("pending change"),
                    QStringLiteral("pending changes"))));
        const QSignalBlocker blocker(
            resultsToggleButton_);
        resultsToggleButton_->setChecked(
            showPanel);
    }
    if (toggleResultsAction_ !=
        nullptr) {
        toggleResultsAction_->setEnabled(
            hasResults);
        toggleResultsAction_->setText(
            showPanel
                ? QStringLiteral(
                      "Hide Results")
                : QStringLiteral(
                      "Show Results"));
        toggleResultsAction_->setToolTip(
            hasResults
                ? QStringLiteral(
                      "Show or hide Problems, generated outputs, and pending changes.")
                : QStringLiteral(
                      "No Results are available."));
        const QSignalBlocker blocker(
            toggleResultsAction_);
        toggleResultsAction_->setChecked(
            showPanel);
    }
}

void MainWindow::updateOutputStatus(const QString& message)
{
    if (resultsToggleButton_ == nullptr) {
        return;
    }
    if (!message.isEmpty()) {
        lastSyncMessage_ = message;
    }
    QString text = QStringLiteral("No project");
    const auto* workspace = controller_.workspace();
    const bool outputFailure =
        std::ranges::any_of(controller_.diagnostics(), [](const regmap::Diagnostic& diagnostic) {
            return diagnostic.severity == regmap::DiagnosticSeverity::error &&
                diagnostic.code.starts_with("RM4");
        });
    const bool busy = lastSyncMessage_.startsWith(QStringLiteral("Loading")) ||
        lastSyncMessage_.startsWith(QStringLiteral("Synchronizing")) ||
        lastSyncMessage_.startsWith(QStringLiteral("Merging")) ||
        lastSyncMessage_.startsWith(QStringLiteral("Generating")) ||
        lastSyncMessage_.startsWith(QStringLiteral("Applying")) ||
        lastSyncMessage_.startsWith(QStringLiteral("Saving")) ||
        lastSyncMessage_.startsWith(QStringLiteral("Waiting"));

    if (workspace == nullptr) {
        // Keep the no-project state.
    } else if (controller_.isUntitled()) {
        text = controller_.isDirty() ? QStringLiteral("Unsaved draft") : QStringLiteral("Untitled register map");
    } else if (
        controller_.
            hasExternalProjectChange()) {
        text = QStringLiteral(
            "Disk changed · save paused");
    } else if (controller_.generationPending() && !controller_.isDirty()) {
        text = QStringLiteral("Saved · generating outputs…");
    } else if (busy) {
        text =
            lastSyncMessage_.startsWith(
                QStringLiteral("Generating"))
                ? QStringLiteral("Generating…")
                : lastSyncMessage_.startsWith(
                      QStringLiteral("Loading"))
                ? QStringLiteral("Loading…")
                : QStringLiteral("Applying…");
    } else if (controller_.hasProjectErrors()) {
        if (controller_.isDirty()) {
            const std::size_t changeCount = controller_.savedChanges().size();
            text = changeCount == 0
                ? QStringLiteral("Blocked · unsaved changes")
                : QStringLiteral("Blocked · %1")
                      .arg(quantityLabel(
                          changeCount,
                          QStringLiteral("unsaved change"),
                          QStringLiteral("unsaved changes")));
        } else {
            text = QStringLiteral("Blocked · see Problems");
        }
    } else if (controller_.isDirty()) {
        text = QStringLiteral("Unsaved · %1%2")
                   .arg(quantityLabel(
                       controller_.savedChanges().size(),
                       QStringLiteral("change"),
                       QStringLiteral("changes")))
                   .arg(
                       outputFailure
                           ? QStringLiteral(" · output failed")
                           : QString{});
    } else if (outputFailure) {
        text = QStringLiteral("Saved · output failed");
    } else if (generatedOutputsNeedingRetry_ > 0) {
        text =
            generatedOutputsNeedingRetry_ == 1
                ? QStringLiteral(
                      "Saved · 1 output needs regeneration")
                : QStringLiteral(
                      "Saved · %1 outputs need regeneration")
                      .arg(generatedOutputsNeedingRetry_);
    } else {
        text = QStringLiteral("Synchronized · %1 %2")
                   .arg(controller_.artifacts().size())
                   .arg(controller_.artifacts().size() == 1
                            ? QStringLiteral("output")
                            : QStringLiteral("outputs"));
    }

    resultsToggleButton_->setStatusTip(text);
    resultsToggleButton_->setAccessibleDescription(
        controller_.
                hasExternalProjectChange()
            ? QStringLiteral(
                  "The project file changed outside Workbench. "
                  "Save will ask whether to reload the disk "
                  "version or explicitly overwrite it.")
            : generatedOutputsNeedingRetry_ > 0 &&
                !controller_.isDirty() && !outputFailure
            ? QStringLiteral(
                  "One or more read-only outputs differ from the "
                  "saved Workbench model. Open Generated and use "
                  "Retry outputs.")
            : lastSyncMessage_);
}

void MainWindow::updateRecoveryPresentation(
    const QString& message)
{
    if (recoveryStateLabel_ == nullptr) {
        return;
    }
    if (controller_.recoveryDraftDeferred()) {
        recoveryStateLabel_->setText(controller_.isDirty()
            ? QStringLiteral("Earlier draft kept · new edits not backed up")
            : QStringLiteral("Earlier draft available · Right-click the project to review it"));
        recoveryStateLabel_->setToolTip(QStringLiteral(
            "Right-click the project and open Recovery Draft to review or discard the earlier draft and resume automatic backups."));
        recoveryStateLabel_->setVisible(true);
        return;
    }
    if (controller_.manifest() == nullptr || controller_.workspace() == nullptr ||
        !controller_.isDirty()) {
        recoveryStateLabel_->clear();
        recoveryStateLabel_->setToolTip({});
        recoveryStateLabel_->setVisible(
            false);
        return;
    }

    QString state =
        QStringLiteral("pending");
    QString text =
        QStringLiteral(
            "Crash backup pending · project not saved");
    QString toolTip =
        QStringLiteral(
            "Unsaved edits are waiting to be written to the project-local recovery draft.");
    if (message.contains(
            QStringLiteral(
                "could not be saved"),
            Qt::CaseInsensitive)) {
        state =
            QStringLiteral("failed");
        text =
            QStringLiteral(
                "Crash backup failed · project not saved");
        toolTip = message;
    } else if (message.contains(
                   QStringLiteral(
                       "restored"),
                   Qt::CaseInsensitive) ||
               message.contains(
                   QStringLiteral(
                       "merged"),
                   Qt::CaseInsensitive)) {
        state =
            QStringLiteral("saved");
        text =
            QStringLiteral(
                "Recovered draft · project not saved");
        toolTip = message;
    } else if (message.startsWith(
                   QStringLiteral(
                       "Recovery draft saved at"),
                   Qt::CaseInsensitive)) {
        state =
            QStringLiteral("saved");
        const QRegularExpression timePattern(
            QStringLiteral(
                R"(saved at\s+([0-9]{2}:[0-9]{2}:[0-9]{2}))"),
            QRegularExpression::
                CaseInsensitiveOption);
        const auto match =
            timePattern.match(message);
        text =
            match.hasMatch()
            ? QStringLiteral(
                  "Crash backup updated %1 · project not saved")
                  .arg(match.captured(1))
            : QStringLiteral(
                  "Crash backup updated · project not saved");
        toolTip = message;
    }
    toolTip += QStringLiteral(
        "\nThis is only a crash backup; the project is not saved until Save completes.");

    recoveryStateLabel_->setText(text);
    recoveryStateLabel_->setToolTip(
        toolTip);
    recoveryStateLabel_->setVisible(true);
    if (recoveryStateLabel_
            ->property("state")
            .toString() != state) {
        recoveryStateLabel_->setProperty(
            "state", state);
        recoveryStateLabel_->style()
            ->unpolish(
                recoveryStateLabel_);
        recoveryStateLabel_->style()
            ->polish(
                recoveryStateLabel_);
    }
}

void MainWindow::resolveExternalProjectSaveConflict()
{
    if (!controller_.hasExternalProjectChange() ||
        controller_.workspace() == nullptr) {
        return;
    }

    const auto revision = controller_.diskRevision();
    if (!revision.isEmpty() && revision == lastSaveConflictRevision_) {
        updateExternalDecisionBar();
        statusBar()->showMessage(QStringLiteral("Workbench edits and disk changes are retained. Review the Disk / CLI changes below."));
        return;
    }
    lastSaveConflictRevision_ = revision;

    const QString projectName =
        QFileInfo(
            fromPath(
                controller_.manifestPath()))
            .fileName();
    QMessageBox dialog(this);
    dialog.setObjectName(
        QStringLiteral(
            "externalProjectSaveConflictDialog"));
    dialog.setIcon(
        QMessageBox::Warning);
    dialog.setWindowTitle(
        QStringLiteral(
            "Project Changed on Disk"));
    dialog.setText(
        QStringLiteral(
            "%1 changed outside Workbench while it was open.")
            .arg(projectName));
    QString impact =
        QStringLiteral(
            "Saving now would replace the external project changes. "
            "Reload keeps the disk version; Overwrite keeps the current "
            "Workbench version. No file has been overwritten.");
    if (controller_.isDirty()) {
        impact.prepend(
            unsavedChangeSummary(
                controller_.savedChanges().size()) +
            QStringLiteral(
                " are still retained in Workbench. "));
    }
    dialog.setInformativeText(
        impact);
    auto* reload =
        dialog.addButton(
            QStringLiteral(
                "Reload Disk Version"),
            QMessageBox::AcceptRole);
    reload->setObjectName(
        QStringLiteral(
            "reloadExternalProjectButton"));
    auto* overwrite =
        dialog.addButton(
            QStringLiteral(
                "Overwrite with Workbench"),
            QMessageBox::DestructiveRole);
    overwrite->setObjectName(
        QStringLiteral(
            "overwriteExternalProjectButton"));
    auto* cancel =
        dialog.addButton(
            QMessageBox::Cancel);
    cancel->setObjectName(
        QStringLiteral(
            "cancelExternalProjectButton"));
    dialog.setDefaultButton(
        reload);
    dialog.setEscapeButton(
        cancel);
    dialog.exec();

    if (dialog.clickedButton() ==
        reload) {
        controller_.reload();
        if (!controller_.isDirty()) {
            controller_.discardRecoveryDraft();
        }
        return;
    }
    if (dialog.clickedButton() ==
        overwrite) {
        controller_.
            saveOverExternalProjectChange();
        return;
    }
    statusBar()->showMessage(
        QStringLiteral(
            "Save cancelled; Workbench edits and the external project "
            "version were both retained"),
        7000);
}


void MainWindow::applyRegisterColumnVisibility()
{
    if (registerView_ == nullptr) {
        return;
    }
    const bool detailed =
        showDetailedRegistersAction_ !=
            nullptr &&
        showDetailedRegistersAction_
            ->isChecked();
    registerView_->setColumnHidden(
        registerRangeColumn, !detailed);
    registerView_->setColumnHidden(
        registerInitialColumn, false);
    const bool explicitBlockScope =
        !selectedBlockId_.empty() &&
        findBlock(selectedBlockId_) !=
            nullptr;
    registerView_->setColumnHidden(
        registerLocationColumn,
        explicitBlockScope);
}

void MainWindow::applyFieldColumnVisibility()
{
    if (fieldView_ == nullptr) {
        return;
    }
    const bool advanced =
        showAdvancedFieldsAction_ != nullptr && showAdvancedFieldsAction_->isChecked();
    for (const int column :
         {fieldParentColumn, fieldHardwareAccessColumn, fieldReadEffectColumn,
          fieldWriteEffectColumn}) {
        fieldView_->setColumnHidden(column, !advanced);
    }
}

void MainWindow::showTableHeaderContextMenu(
    QTableView* view,
    const QPoint& position,
    bool registerTable)
{
    if (view == nullptr) {
        return;
    }
    const std::unique_ptr<QMenu> ownedMenu(WorkbenchControls::menu(this));
    QMenu& menu = *ownedMenu;
    menu.setObjectName(
        registerTable
            ? QStringLiteral("registerHeaderContextMenu")
            : QStringLiteral("fieldHeaderContextMenu"));
    QAction* toggleOptionalColumns =
        menu.addAction(
            registerTable
                ? QStringLiteral(
                      "Show Value Range")
                : QStringLiteral(
                      "Show Parent, HW Access, and Side Effects"));
    toggleOptionalColumns->setObjectName(
        registerTable
            ? QStringLiteral(
                  "toggleDetailedRegisterColumnsAction")
            : QStringLiteral(
                  "toggleAdvancedFieldColumnsAction"));
    toggleOptionalColumns->setCheckable(
        true);
    toggleOptionalColumns->setChecked(
        registerTable
            ? (showDetailedRegistersAction_ !=
                       nullptr &&
               showDetailedRegistersAction_
                   ->isChecked())
            : (showAdvancedFieldsAction_ !=
                       nullptr &&
               showAdvancedFieldsAction_
                   ->isChecked()));
    menu.addSeparator();
    QAction* fit = menu.addAction(
        QStringLiteral("Fit Columns to Content"));
    fit->setObjectName(
        QStringLiteral("fitColumnsAction"));
    QAction* reset = menu.addAction(
        QStringLiteral("Reset Default Column Layout"));
    reset->setObjectName(
        QStringLiteral("resetColumnsAction"));
    QAction* chosen = menu.exec(
        view->horizontalHeader()->mapToGlobal(position));
    if (chosen ==
        toggleOptionalColumns) {
        QAction* preference =
            registerTable
                ? showDetailedRegistersAction_
                : showAdvancedFieldsAction_;
        if (preference != nullptr) {
            preference->setChecked(
                toggleOptionalColumns
                    ->isChecked());
            statusBar()->showMessage(
                registerTable
                    ? QStringLiteral(
                          "Value Range column %1")
                          .arg(
                              preference
                                      ->isChecked()
                                  ? QStringLiteral(
                                        "shown")
                                  : QStringLiteral(
                                        "hidden"))
                    : QStringLiteral(
                          "Advanced Field columns %1")
                          .arg(
                              preference
                                      ->isChecked()
                                  ? QStringLiteral(
                                        "shown")
                                  : QStringLiteral(
                                        "hidden")),
                3000);
        }
    } else if (chosen == fit) {
        fitTableColumns(view);
    } else if (chosen == reset) {
        resetTableLayout(view, registerTable);
    }
}

void MainWindow::fitTableColumns(QTableView* view)
{
    if (view == nullptr || view->model() == nullptr) {
        return;
    }
    view->resizeColumnsToContents();
    if (view == registerView_) {
        view->setColumnWidth(
            registerFieldsColumn,
            std::max(
                140,
                view->columnWidth(
                    registerFieldsColumn)));
    }
    const int lastColumn =
        view->model()->columnCount() - 1;
    if (lastColumn >= 0) {
        view->setColumnWidth(
            lastColumn,
            std::max(
                220,
                view->columnWidth(lastColumn)));
    }
    if (view == registerView_) {
        registerHeaderState_ =
            view->horizontalHeader()->saveState();
    } else if (view == fieldView_) {
        fieldHeaderState_ =
            view->horizontalHeader()->saveState();
    }
    statusBar()->showMessage(
        QStringLiteral("Columns fitted to visible content"),
        3000);
}

void MainWindow::resetTableLayout(
    QTableView* view,
    bool registerTable)
{
    if (view == nullptr || view->model() == nullptr) {
        return;
    }
    QHeaderView* header =
        view->horizontalHeader();
    header->setStretchLastSection(false);
    for (int logical = 0;
         logical < header->count();
         ++logical) {
        const int visual =
            header->visualIndex(logical);
        if (visual >= 0 && visual != logical) {
            header->moveSection(
                visual, logical);
        }
        view->setColumnHidden(
            logical, false);
    }
    if (registerTable) {
        registerHeaderState_.clear();
        registerColumnsInitialized_ = false;
        if (showDetailedRegistersAction_ != nullptr) {
            showDetailedRegistersAction_->setChecked(false);
        }
        QSettings settings;
        settings.remove(
            QString::fromLatin1(
                registerHeaderSettingsKey));
        settings.setValue(
            QString::fromLatin1(
                detailedRegistersSettingsKey),
            false);
        applyRegisterColumnVisibility();
    } else {
        fieldHeaderState_.clear();
        fieldColumnsInitialized_ = false;
        if (showAdvancedFieldsAction_ != nullptr) {
            showAdvancedFieldsAction_->setChecked(false);
        }
        QSettings settings;
        settings.remove(
            QString::fromLatin1(
                fieldHeaderSettingsKey));
        settings.setValue(
            QString::fromLatin1(
                advancedFieldsSettingsKey),
            false);
        applyFieldColumnVisibility();
    }
    header->setStretchLastSection(true);
    fitTableColumns(view);
    statusBar()->showMessage(
        QStringLiteral("Default column layout restored"),
        3000);
}

void MainWindow::updateFocusedSource()
{
    regmap::SourceLocation source;
    if (const auto* workspace = controller_.workspace()) {
        const auto id = selectedSessionObjectId().toStdString();
        if (lastCommandView_ == registerView_) {
            if (const auto* reg = findRegister(id)) source = reg->source;
        } else if (lastCommandView_ == fieldView_) {
            if (const auto* field = regmap::findField(*workspace, id)) source = field->source;
        } else if (lastCommandView_ == enumView_) {
            if (const auto* value = regmap::findEnumValue(*workspace, id)) source = value->source;
        } else if (lastCommandView_ == hierarchyView_) {
            if (const auto* block = findBlock(id)) source = block->source;
            else if (const auto* page = findAddressSpace(id)) source = page->source;
        }
    }
    setCurrentSource(source);
}

void MainWindow::setCurrentSource(const regmap::SourceLocation& source)
{
    if (source.workbook.empty()) {
        currentSource_.reset();
        openSourceAction_->setEnabled(false);
        return;
    }
    currentSource_ = source;
    openSourceAction_->setEnabled(true);
}

const regmap::Register* MainWindow::findRegister(const std::string& id) const
{
    const regmap::Workspace* workspace = controller_.workspace();
    if (workspace == nullptr) {
        return nullptr;
    }
    for (const auto& addressSpace : workspace->addressSpaces) {
        for (const auto& block : addressSpace.blocks) {
            const auto iterator = std::ranges::find(block.registers, id, &regmap::Register::id);
            if (iterator != block.registers.end()) {
                return &*iterator;
            }
        }
    }
    return nullptr;
}

const regmap::AddressSpace* MainWindow::findAddressSpace(const std::string& id) const
{
    const regmap::Workspace* workspace = controller_.workspace();
    return workspace == nullptr ? nullptr : regmap::findAddressSpace(*workspace, id);
}

const regmap::RegisterBlock* MainWindow::findBlock(const std::string& id) const
{
    const regmap::Workspace* workspace = controller_.workspace();
    return workspace == nullptr ? nullptr : regmap::findRegisterBlock(*workspace, id);
}

const regmap::Field* MainWindow::findField(const regmap::Register& reg, const std::string& id) const
{
    return findFieldRecursive(reg.fields, id);
}

MainWindow::PropertyEditResult
MainWindow::applyPropertyEdit(const std::string& objectId, const std::string& property,
                              const QString& value, bool reportFeedback,
                              bool applyChanges,
                              regmap::Workspace* stagedWorkspace)
{
    const regmap::Workspace* workspace =
        stagedWorkspace != nullptr
            ? stagedWorkspace
            : controller_.workspace();
    if (workspace == nullptr) {
        return {PropertyEditStatus::rejected, QStringLiteral("an open project")};
    }
    const std::string textValue = value.trimmed().toUtf8().toStdString();
    const auto parseUnsigned = [&]() -> std::optional<regmap::UnsignedValue> {
        return regmap::UnsignedValue::parse(textValue);
    };
    const auto parseUInt64 = [&]() -> std::optional<std::uint64_t> {
        const auto parsed = parseUnsigned();
        return parsed ? parsed->toUInt64() : std::nullopt;
    };
    const auto parseUInt32 = [&]() -> std::optional<std::uint32_t> {
        const auto parsed = parseUInt64();
        if (!parsed || *parsed > std::numeric_limits<std::uint32_t>::max()) {
            return std::nullopt;
        }
        return static_cast<std::uint32_t>(*parsed);
    };
    const QString description =
        QStringLiteral("Edit %1")
            .arg(
                propertyDisplayName(
                    property));
    QWidget* rejectedEditContext =
        nullptr;
    if (regmap::findEnumValue(
            *workspace,
            objectId) != nullptr) {
        rejectedEditContext =
            enumView_;
    } else if (
        regmap::findField(
            *workspace,
            objectId) != nullptr) {
        rejectedEditContext =
            fieldView_;
    } else if (
        regmap::findRegister(
            *workspace,
            objectId) != nullptr) {
        rejectedEditContext =
            registerView_;
    } else if (
        regmap::findAddressSpace(
            *workspace,
            objectId) != nullptr) {
        if (property == "base") {
            rejectedEditContext =
                pageBaseEdit_;
        } else if (
            property ==
            "address_width") {
            rejectedEditContext =
                pageWidthEdit_;
        } else if (
            property ==
            "description") {
            rejectedEditContext =
                pageDescriptionEdit_;
        } else {
            rejectedEditContext =
                hierarchyView_;
        }
    } else if (
        regmap::findRegisterBlock(
            *workspace,
            objectId) != nullptr) {
        if (property == "base") {
            rejectedEditContext =
                blockBaseEdit_;
        } else if (
            property == "size") {
            rejectedEditContext =
                blockSizeEdit_;
        } else if (
            property ==
            "description") {
            rejectedEditContext =
                blockDescriptionEdit_;
        } else {
            rejectedEditContext =
                hierarchyView_;
        }
    } else {
        rejectedEditContext =
            hierarchyView_;
    }
    const auto markRejected =
        [this,
         stagedWorkspace,
         rejectedEditContext] {
        if (stagedWorkspace != nullptr) {
            return;
        }
        if (committingActiveEditor_) {
            activeEditorCommitRejected_ =
                true;
            return;
        }
        QWidget* focused =
            QApplication::focusWidget();
        const bool resultFocused =
            focusBelongsToWidgetOutsidePopup(
                focused,
                problemsView_) ||
            focusBelongsToWidgetOutsidePopup(
                focused,
                generatedView_) ||
            focusBelongsToWidgetOutsidePopup(
                focused,
                diffView_);
        const bool hierarchyFocused =
            focusBelongsToWidgetOutsidePopup(
                focused,
                hierarchyView_);
        const bool tableFocused =
            focusBelongsToWidgetOutsidePopup(
                focused,
                registerView_) ||
            focusBelongsToWidgetOutsidePopup(
                focused,
                fieldView_) ||
            focusBelongsToWidgetOutsidePopup(
                focused,
                enumView_);
        const bool rejectedTableEditorVisible =
            qobject_cast<QAbstractItemView*>(
                rejectedEditContext) !=
                nullptr &&
            std::ranges::any_of(
                rejectedEditContext
                    ->findChildren<
                        QLineEdit*>(),
                [](const QLineEdit*
                       editor) {
                    return editor
                        ->isVisible();
                });
        const bool tableEditorRejected =
            tableFocused &&
            rejectedTableEditorVisible;
        const bool auxiliaryFocused =
            focusBelongsToWidgetOutsidePopup(
                focused,
                quickNavigationButton_) ||
            focusBelongsToWidgetIncludingPopup(
                focused,
                bitfieldView_) ||
            focusBelongsToWidgetIncludingPopup(
                focused,
                tagFilter_) ||
            focusBelongsToWidgetIncludingPopup(
                focused,
                tagFilter_->view()) ||
            focusBelongsToWidgetIncludingPopup(
                focused,
                closeFieldsButton_) ||
            focusBelongsToWidgetIncludingPopup(
                focused,
                favoriteToggleButton_) ||
            focusBelongsToWidgetIncludingPopup(
                focused,
                customizeBooleanValuesButton_) ||
            focusBelongsToWidgetIncludingPopup(
                focused,
                retryOutputsButton_) ||
            focusBelongsToWidgetIncludingPopup(
                focused,
                fieldBatchEditButton_) ||
            QApplication::
                    activePopupWidget() ==
                quickNavigationMenu_;
        if ((!resultFocused &&
             !hierarchyFocused &&
             !tableEditorRejected &&
             !auxiliaryFocused) ||
            rejectedEditContext ==
                nullptr) {
            return;
        }
        if (resultFocused) {
            resultInteractionBlocked_ =
                true;
        } else if (hierarchyFocused) {
            hierarchyInteractionBlocked_ =
                true;
        } else if (tableEditorRejected) {
            tableInteractionBlocked_ =
                true;
        } else {
            auxiliaryNavigationBlocked_ =
                true;
        }
        const QPointer<QWidget>
            guardedContext(
                rejectedEditContext);
        QTimer::singleShot(
            QApplication::
                    doubleClickInterval() +
                50,
            this,
            [this,
             resultFocused,
             hierarchyFocused,
             tableEditorRejected,
             guardedContext] {
                if (resultFocused) {
                    resultInteractionBlocked_ =
                        false;
                } else if (
                    hierarchyFocused) {
                    hierarchyInteractionBlocked_ =
                        false;
                    populateHierarchy();
                } else if (
                    tableEditorRejected) {
                    tableInteractionBlocked_ =
                        false;
                } else {
                    auxiliaryNavigationBlocked_ =
                        false;
                }
                if (guardedContext !=
                    nullptr) {
                    guardedContext
                        ->setFocus(
                            Qt::
                                OtherFocusReason);
                }
            });
    };
    const auto editRevision = controller_.modelRevision();
    std::optional<ProjectController::PreparedEdit> preparedEdit;
    const auto prepareCandidate = [this, &preparedEdit](const regmap::WorkspaceStore::Mutation& mutation) {
        if (!preparedEdit) preparedEdit = controller_.prepareEdit(mutation);
        return preparedEdit ? &*preparedEdit : nullptr;
    };
    const auto commit =
        [this, &description, &objectId, &property, applyChanges,
         stagedWorkspace, &preparedEdit, editRevision](
            const regmap::WorkspaceStore::Mutation& mutation) {
            if (!applyChanges) {
                return PropertyEditResult{
                    PropertyEditStatus::unchanged,
                    {}};
            }
            if (stagedWorkspace != nullptr) {
                // A duplicate ID can alias an object outside this register in
                // the legacy flattened state. Preserve that behavior on invalid input.
                const bool scoped = std::ranges::none_of(controller_.modelDiagnostics(),
                    [](const auto& diagnostic) {
                        return diagnostic.code == "RM3000" || diagnostic.code == "RM3001";
                    });
                const auto state = [&] {
                    if (scoped) return cellEditState(*stagedWorkspace, objectId);
                    setProperty("pasteFullStateComparisons",
                        this->property("pasteFullStateComparisons").toULongLong() + 1);
                    return regmap::serializeWorkspaceState(*stagedWorkspace, false);
                };
                const std::string before = state();
                mutation(*stagedWorkspace);
                const std::string after = state();
                return PropertyEditResult{
                    before == after
                        ? PropertyEditStatus::unchanged
                        : PropertyEditStatus::changed,
                    {}};
            }
            if (refreshPending_ && (!pendingIncrementalObjectId_.empty()) &&
                (pendingIncrementalObjectId_ != objectId || pendingIncrementalProperty_ != property)) {
                // Several edits before delivery require a scope covering all of
                // them; keeping only the last row would miss derived cell values.
                incrementalRefreshAmbiguous_ = true;
            }
            pendingIncrementalObjectId_ = objectId;
            pendingIncrementalProperty_ = property;
            if (preparedEdit && controller_.modelRevision() != editRevision) {
                statusBar()->showMessage(QStringLiteral("Edit cancelled: the project changed; retry the edit"), 6000);
                return PropertyEditResult{PropertyEditStatus::rejected, QStringLiteral("the current project revision")};
            }
            const bool changed = preparedEdit
                ? controller_.commitPreparedEdit(description, std::move(*preparedEdit))
                : controller_.editWorkspace(description, mutation);
            if (changed) {
                return PropertyEditResult{PropertyEditStatus::changed, {}};
            }
            pendingIncrementalObjectId_.clear();
            pendingIncrementalProperty_.clear();
            return PropertyEditResult{PropertyEditStatus::unchanged, {}};
        };
    const auto reject = [this, reportFeedback, markRejected](const QString& expectation) {
        markRejected();
        if (reportFeedback) {
            statusBar()->showMessage(
                QStringLiteral("Edit rejected: expected %1").arg(expectation), 5000);
            requestProjectRefresh();
        }
        return PropertyEditResult{PropertyEditStatus::rejected, expectation};
    };
    const auto cancelEdit =
        [this, markRejected, applyChanges](
            const QString& expectation,
            const QString& message) {
            markRejected();
            if (applyChanges) {
                statusBar()->showMessage(
                    message, 6000);
                requestProjectRefresh();
            }
            return PropertyEditResult{
                PropertyEditStatus::rejected, expectation};
        };
    const auto acceptsNumericRange =
        [this, workspace, stagedWorkspace, &prepareCandidate](std::string_view targetId,
                    const std::optional<std::string>& minimum,
                    const std::optional<std::string>& maximum,
                    bool retainCandidate = true) {
            if (stagedWorkspace != nullptr) {
                return true;
            }
            const auto mutation = [&](regmap::Workspace& candidate) {
                if (auto* field = regmap::findField(candidate, targetId)) {
                    field->minimumValue = minimum;
                    field->maximumValue = maximum;
                } else if (auto* reg = regmap::findRegister(candidate, targetId)) {
                    reg->minimumValue = minimum;
                    reg->maximumValue = maximum;
                }
            };
            // Checking each bound in isolation temporarily removes the other
            // bound. Such a probe is not the state the user asked to commit.
            if (!retainCandidate) {
                auto probe = *workspace;
                mutation(probe);
                const auto diagnostics = regmap::validateWorkspace(probe);
                return std::ranges::none_of(diagnostics, [targetId](const auto& diagnostic) {
                    return diagnostic.code == numericRangeDiagnosticCode && diagnostic.objectId == targetId;
                });
            }
            const auto* prepared = prepareCandidate(mutation);
            if (!prepared) return false;
            return std::ranges::none_of(
                prepared->diagnostics(), [targetId](const regmap::Diagnostic& diagnostic) {
                    return diagnostic.code == numericRangeDiagnosticCode &&
                           diagnostic.objectId == targetId;
                });
        };
    const auto acceptsAddressEdit =
        [this, workspace, stagedWorkspace, &prepareCandidate](std::string_view targetId,
                    const regmap::WorkspaceStore::Mutation& mutation) {
            if (stagedWorkspace != nullptr) {
                return true;
            }
            const auto* prepared = prepareCandidate(mutation);
            return prepared && addressEditDoesNotWorsen(*workspace, prepared->workspace(), targetId,
                &controller_.modelDiagnostics(), &prepared->diagnostics());
        };
    const auto acceptsFieldGeometryEdit =
        [this, workspace, stagedWorkspace, &prepareCandidate](std::string_view fieldId,
                    const regmap::WorkspaceStore::Mutation& mutation) {
            if (stagedWorkspace != nullptr) {
                return true;
            }
            const auto* prepared = prepareCandidate(mutation);
            return prepared && fieldGeometryEditDoesNotWorsen(*workspace, prepared->workspace(), fieldId,
                &controller_.modelDiagnostics(), &prepared->diagnostics());
        };
    const auto acceptsNumericRangeEdit =
        [this, workspace, stagedWorkspace, &prepareCandidate](std::string_view targetId,
                    const regmap::WorkspaceStore::Mutation& mutation) {
            if (stagedWorkspace != nullptr) {
                return true;
            }
            const auto* prepared = prepareCandidate(mutation);
            return prepared && numericRangeEditDoesNotWorsen(*workspace, prepared->workspace(), targetId,
                &controller_.modelDiagnostics(), &prepared->diagnostics());
        };

    if (workspace->id == objectId && property == "name") {
        if (textValue.empty()) {
            return reject(QStringLiteral("a non-empty Workspace name"));
        }
        return commit(
            [=](regmap::Workspace& candidate) { candidate.name = textValue; });
    }

    if (const auto* currentEnum = regmap::findEnumValue(*workspace, objectId)) {
        if (property == "description") {
            return commit([=](regmap::Workspace& candidate) {
                if (auto* enumValue = regmap::findEnumValue(candidate, objectId)) {
                    enumValue->description = textValue;
                }
            });
        }
        const auto ownerContext = enumOwnerContext(*workspace, objectId);
        if (property == "name") {
            if (textValue.empty()) {
                return reject(QStringLiteral("a non-empty unique Enum name"));
            }
            if (!ownerContext) {
                return reject(QStringLiteral("a unique Enum name with a valid owner"));
            }
            const bool duplicate = std::ranges::any_of(
                *ownerContext->values, [&](const regmap::EnumValue& value) {
                    return value.id != objectId && value.name == textValue;
                });
            if (duplicate) {
                return reject(QStringLiteral("a unique Enum name within its owner"));
            }
            return commit([=](regmap::Workspace& candidate) {
                if (auto* enumValue = regmap::findEnumValue(candidate, objectId)) {
                    enumValue->name = textValue;
                }
            });
        }
        if (property == "value") {
            const auto parsed = parseUnsigned();
            if (!parsed || !ownerContext || !parsed->fitsInBits(ownerContext->width)) {
                return reject(
                    ownerContext
                        ? QStringLiteral(
                              "an unsigned integer fitting the owning %1-bit value")
                              .arg(ownerContext->width)
                        : QStringLiteral("an unsigned integer with a valid Enum owner"));
            }
            const bool duplicate = std::ranges::any_of(
                *ownerContext->values, [&](const regmap::EnumValue& value) {
                    return value.id != objectId && value.value == *parsed;
                });
            if (duplicate) {
                return reject(QStringLiteral("a unique Enum value within its owner"));
            }
            const regmap::UnsignedValue previousValue = currentEnum->value;
            const bool updatesReference =
                enumValueIsReferenced(*workspace, *ownerContext, previousValue);
            const PropertyEditResult result =
                commit([=](regmap::Workspace& candidate) {
                    if (auto* enumValue =
                            regmap::findEnumValue(candidate, objectId)) {
                        enumValue->value = *parsed;
                    }
                    if (!updatesReference) {
                        return;
                    }
                    if (ownerContext->registerOwner) {
                        if (auto* reg =
                                regmap::findRegister(candidate, ownerContext->ownerId)) {
                            bool resetChanged = false;
                            if (reg->initialValue && *reg->initialValue == previousValue) {
                                reg->initialValue = *parsed;
                            }
                            if (reg->resetValue && *reg->resetValue == previousValue) {
                                reg->resetValue = *parsed;
                                resetChanged = true;
                            }
                            if (resetChanged) {
                                refreshRegisterFieldResets(*reg);
                            }
                        }
                    } else {
                        assignFieldReset(candidate, ownerContext->ownerId, *parsed);
                    }
                });
            if (result.status == PropertyEditStatus::changed &&
                updatesReference && reportFeedback) {
                statusBar()->showMessage(
                    ownerContext->registerOwner
                        ? QStringLiteral(
                              "Enum value changed · matching Initial/Reset updated · "
                              "Ctrl+Z to restore")
                        : QStringLiteral(
                              "Enum value changed · matching Field/Register Reset updated · "
                              "Ctrl+Z to restore"),
                    6000);
            }
            return result;
        }
    }

    if (regmap::findField(*workspace, objectId) != nullptr) {
        if (property == "name") {
            const auto* siblings = fieldSiblings(*workspace, objectId);
            if (siblings == nullptr ||
                !isUniqueSiblingName(*siblings, objectId, textValue)) {
                return reject(
                    QStringLiteral("a non-empty unique Field name within its parent"));
            }
            return commit([=](regmap::Workspace& candidate) {
                if (auto* field = regmap::findField(candidate, objectId)) {
                    field->name = textValue;
                }
            });
        }
        if (property == "description") {
            return commit([=](regmap::Workspace& candidate) {
                if (auto* field = regmap::findField(candidate, objectId)) {
                    field->description = textValue;
                }
            });
        }
        if (property == "minimum" || property == "maximum") {
            const std::optional<std::string> range =
                textValue.empty() ? std::nullopt : std::optional{textValue};
            const auto* current = regmap::findField(*workspace, objectId);
            if (current == nullptr) {
                return reject(QStringLiteral("a numeric range with a valid Field owner"));
            }
            std::optional<std::string> minimum = current->minimumValue;
            std::optional<std::string> maximum = current->maximumValue;
            (property == "minimum" ? minimum : maximum) = range;
            const bool editedBoundValid =
                property == "minimum"
                    ? acceptsNumericRange(objectId, minimum, std::nullopt, false)
                    : acceptsNumericRange(objectId, std::nullopt, maximum, false);
            const bool otherBoundValid =
                property == "minimum"
                    ? acceptsNumericRange(objectId, std::nullopt, maximum, false)
                    : acceptsNumericRange(objectId, minimum, std::nullopt, false);
            if (!editedBoundValid ||
                (otherBoundValid &&
                 !acceptsNumericRange(objectId, minimum, maximum))) {
                return reject(
                    QStringLiteral(
                        "a numeric range whose bounds fit the Field type and width "
                        "and whose minimum does not exceed its maximum"));
            }
            return commit([=](regmap::Workspace& candidate) {
                if (auto* field = regmap::findField(candidate, objectId)) {
                    field->minimumValue = minimum;
                    field->maximumValue = maximum;
                }
            });
        }
        if (property == "msb") {
            const auto parsed = parseUInt32();
            const auto* current = regmap::findField(*workspace, objectId);
            const auto* owner = findRegisterContainingField(*workspace, objectId);
            if (!parsed || current == nullptr || owner == nullptr || *parsed < current->lsb ||
                *parsed >= owner->width ||
                !fieldValuesFitWidth(
                    *current, *owner,
                    static_cast<std::size_t>(
                        static_cast<std::uint64_t>(*parsed) - current->lsb + 1),
                    true)) {
                return reject(
                    QStringLiteral(
                        "an MSB between the field LSB and register width that preserves "
                        "Reset, Enum, and member Field values"));
            }
            const regmap::WorkspaceStore::Mutation mutation =
                [=](regmap::Workspace& candidate) {
                if (auto* field = regmap::findField(candidate, objectId)) {
                    field->msb = *parsed;
                    if (auto* reg = findRegisterContainingField(candidate, objectId)) {
                        refreshRegisterFieldResets(*reg);
                    }
                }
            };
            if (!acceptsFieldGeometryEdit(objectId, mutation)) {
                return reject(
                    QStringLiteral(
                        "an MSB that preserves a valid, non-overlapping Field layout"));
            }
            if (!acceptsNumericRangeEdit(objectId, mutation)) {
                return reject(
                    QStringLiteral(
                        "an MSB whose resulting width preserves the existing "
                        "numeric Range"));
            }
            return commit(mutation);
        }
        if (property == "field_width") {
            const auto parsed = parseUInt32();
            const auto* current = regmap::findField(*workspace, objectId);
            const auto* owner = findRegisterContainingField(*workspace, objectId);
            if (!parsed || *parsed == 0 || *parsed > maximumFieldWidth || current == nullptr ||
                owner == nullptr ||
                static_cast<std::uint64_t>(current->lsb) + *parsed - 1 >= owner->width ||
                !fieldValuesFitWidth(*current, *owner, static_cast<std::size_t>(*parsed), true)) {
                return reject(
                    QStringLiteral(
                        "a positive field width that fits in the register and preserves "
                        "Reset, Enum, and member Field values"));
            }
            const regmap::WorkspaceStore::Mutation mutation =
                [=](regmap::Workspace& candidate) {
                if (auto* field = regmap::findField(candidate, objectId)) {
                    field->msb = field->lsb + *parsed - 1;
                    if (auto* reg = findRegisterContainingField(candidate, objectId)) {
                        refreshRegisterFieldResets(*reg);
                    }
                }
            };
            if (!acceptsFieldGeometryEdit(objectId, mutation)) {
                return reject(
                    QStringLiteral(
                        "a Width that preserves a valid, non-overlapping Field layout"));
            }
            if (!acceptsNumericRangeEdit(objectId, mutation)) {
                return reject(
                    QStringLiteral(
                        "a Width that preserves the existing numeric Range"));
            }
            return commit(mutation);
        }
        if (property == "type") {
            const QString normalized = value.trimmed().toLower();
            const QRegularExpression numericPattern(QStringLiteral(R"(^(u?int)([1-9][0-9]*)$)"));
            const QRegularExpressionMatch numericMatch = numericPattern.match(normalized);
            std::optional<regmap::FieldType> parsed;
            std::optional<std::uint32_t> numericWidth;
            if (numericMatch.hasMatch()) {
                bool ok = false;
                const qulonglong width = numericMatch.captured(2).toULongLong(&ok);
                if (ok && width <= std::numeric_limits<std::uint32_t>::max()) {
                    numericWidth = static_cast<std::uint32_t>(width);
                    parsed = numericMatch.captured(1) == QStringLiteral("uint")
                                 ? regmap::FieldType::unsignedInteger
                                 : regmap::FieldType::signedInteger;
                }
            } else {
                parsed = regmap::parseFieldType(textValue);
            }
            if (!parsed) {
                return reject(
                    QStringLiteral("bits, bool, intN, uintN, enum, field, or reserved"));
            }
            const auto* currentField = regmap::findField(*workspace, objectId);
            const auto* owner = findRegisterContainingField(*workspace, objectId);
            const bool removesMembers =
                currentField != nullptr &&
                *parsed != regmap::FieldType::structure &&
                !currentField->members.empty();
            const std::size_t removedMemberCount =
                removesMembers ? fieldTreeSize(currentField->members) : 0;
            if (numericWidth &&
                (currentField == nullptr || owner == nullptr ||
                 *numericWidth > maximumFieldWidth ||
                 static_cast<std::uint64_t>(currentField->lsb) + *numericWidth - 1 >=
                     owner->width)) {
                return reject(
                    QStringLiteral("a numeric type width that fits the field position"));
            }
            const bool enumerationLike =
                *parsed == regmap::FieldType::enumeration ||
                *parsed == regmap::FieldType::boolean;
            const std::optional<std::uint32_t> targetWidth =
                numericWidth
                    ? numericWidth
                    : (*parsed == regmap::FieldType::boolean
                           ? std::optional<std::uint32_t>{1}
                           : std::nullopt);
            if (targetWidth && currentField != nullptr && owner != nullptr) {
                regmap::Field valueShape = *currentField;
                if (removesMembers) {
                    valueShape.members.clear();
                }
                if (!fieldValuesFitWidth(
                        valueShape, *owner, *targetWidth, enumerationLike)) {
                    return reject(QStringLiteral(
                        "a type width that preserves existing Reset and Enum values"));
                }
            }
            const bool numeric = *parsed == regmap::FieldType::signedInteger ||
                                 *parsed == regmap::FieldType::unsignedInteger;
            const bool clearsEnumValues =
                currentField != nullptr && !enumerationLike && !currentField->enumValues.empty();
            const std::size_t removedEnumValueCount =
                clearsEnumValues ? currentField->enumValues.size() : 0;
            const bool clearsRange = currentField != nullptr && !numeric &&
                                     (currentField->minimumValue || currentField->maximumValue);
            const std::size_t removedRangeBoundCount =
                clearsRange ? static_cast<std::size_t>(
                                  currentField->minimumValue.has_value()) +
                                  currentField->maximumValue.has_value()
                            : 0;
            const std::vector<regmap::EnumValue> defaultEnumValues =
                *parsed == regmap::FieldType::enumeration &&
                        currentField != nullptr &&
                        currentField->enumValues.empty()
                    ? makeDefaultEnumValues(
                          *workspace,
                          {effectiveFieldReset(*currentField, owner)})
                    : std::vector<regmap::EnumValue>{};
            std::optional<regmap::Field> defaultMember;
            if (*parsed == regmap::FieldType::structure && currentField != nullptr &&
                owner != nullptr && currentField->members.empty()) {
                regmap::Field member;
                member.id = regmap::makeStableObjectId(*workspace, "field");
                member.name = uniqueDefaultName(currentField->members, "NEW_MEMBER");
                member.msb = 0;
                member.lsb = 0;
                member.type = regmap::FieldType::bits;
                member.softwareAccess = currentField->softwareAccess;
                member.hardwareAccess = currentField->hardwareAccess;
                if (member.softwareAccess == regmap::AccessMode::none &&
                    member.hardwareAccess == regmap::AccessMode::none) {
                    member.softwareAccess = owner->access;
                }
                member.readSideEffect = currentField->readSideEffect;
                member.writeSideEffect = currentField->writeSideEffect;
                if (owner->resetValue) {
                    const auto absoluteLsb =
                        fieldAbsoluteLsb(owner->fields, objectId);
                    if (absoluteLsb) {
                        member.resetValue = owner->resetValue->slice(*absoluteLsb, 1);
                    }
                }
                defaultMember = std::move(member);
            }
            const regmap::AccessMode scalarAccess =
                owner == nullptr ? regmap::AccessMode::none
                                 : owner->access;
            const regmap::WorkspaceStore::Mutation mutation =
                [=](regmap::Workspace& candidate) {
                if (auto* field = regmap::findField(candidate, objectId)) {
                    field->type = *parsed;
                    if (numericWidth) {
                        field->msb = field->lsb + *numericWidth - 1;
                    } else if (*parsed == regmap::FieldType::boolean) {
                        field->msb = field->lsb;
                    } else if (*parsed == regmap::FieldType::structure ||
                               *parsed == regmap::FieldType::reserved) {
                        field->softwareAccess = regmap::AccessMode::none;
                        field->hardwareAccess = regmap::AccessMode::none;
                        field->readSideEffect = regmap::ReadSideEffect::none;
                        field->writeSideEffect = regmap::WriteSideEffect::none;
                    }
                    if (!enumerationLike) {
                        field->enumValues.clear();
                    }
                    if (!defaultEnumValues.empty() &&
                        field->enumValues.empty()) {
                        field->enumValues = defaultEnumValues;
                    }
                    if (!numeric) {
                        field->minimumValue.reset();
                        field->maximumValue.reset();
                    }
                    if (defaultMember && field->members.empty()) {
                        field->members.push_back(*defaultMember);
                    }
                    if (removesMembers) {
                        field->members.clear();
                        if (*parsed != regmap::FieldType::reserved) {
                            field->softwareAccess = scalarAccess;
                            field->hardwareAccess = regmap::AccessMode::none;
                            field->readSideEffect = regmap::ReadSideEffect::none;
                            field->writeSideEffect =
                                accessCanWrite(scalarAccess)
                                    ? regmap::WriteSideEffect::write
                                    : regmap::WriteSideEffect::none;
                        }
                    }
                    if (auto* reg = findRegisterContainingField(candidate, objectId)) {
                        refreshRegisterFieldResets(*reg);
                    }
                }
            };
            if (!acceptsFieldGeometryEdit(objectId, mutation)) {
                return reject(
                    QStringLiteral(
                        "a Type whose width preserves a valid, non-overlapping Field layout"));
            }
            if (!acceptsNumericRangeEdit(objectId, mutation)) {
                return reject(
                    QStringLiteral(
                        "a numeric Type whose width and signedness preserve the "
                        "existing Range"));
            }
            if (removesMembers) {
                const QString memberLabel =
                    removedMemberCount == 1
                        ? QStringLiteral("1 Member Field")
                        : QStringLiteral("%1 Member Fields").arg(removedMemberCount);
                const QString expectation =
                    QStringLiteral(
                        "an individually confirmed Type change before removing %1")
                        .arg(memberLabel);
                if (!reportFeedback || stagedWorkspace != nullptr) {
                    return reject(expectation);
                }
                const auto answer = stagedWorkspace != nullptr
                    ? QMessageBox::Yes
                    : QMessageBox::warning(
                    this, QStringLiteral("Change Compound Field Type"),
                    QStringLiteral(
                        "Change Field %1 to %2?\n\n"
                        "This removes %3 and all nested data.\n\n"
                        "Ctrl+Z can restore the complete compound Field.")
                        .arg(fromUtf8(currentField->name), value.trimmed(), memberLabel),
                    QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
                if (answer != QMessageBox::Yes) {
                    return cancelEdit(
                        expectation,
                        QStringLiteral(
                            "Type change cancelled · %1 kept")
                            .arg(memberLabel));
                }
            }
            if (clearsEnumValues) {
                const QString enumLabel =
                    removedEnumValueCount == 1
                        ? QStringLiteral("1 Enum value")
                        : QStringLiteral("%1 Enum values")
                              .arg(removedEnumValueCount);
                const QString expectation =
                    QStringLiteral(
                        "an individually confirmed Type change before removing %1")
                        .arg(enumLabel);
                if (!reportFeedback || stagedWorkspace != nullptr) {
                    return reject(expectation);
                }
                const auto answer = stagedWorkspace != nullptr
                    ? QMessageBox::Yes
                    : QMessageBox::warning(
                    this, QStringLiteral("Change Enum Field Type"),
                    QStringLiteral(
                        "Change Field %1 to %2?\n\n"
                        "This removes %3 and their descriptions.\n\n"
                        "Ctrl+Z can restore the complete Enum definition.")
                        .arg(fromUtf8(currentField->name),
                             value.trimmed(), enumLabel),
                    QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
                if (answer != QMessageBox::Yes) {
                    return cancelEdit(
                        expectation,
                        QStringLiteral("Type change cancelled · %1 kept")
                            .arg(enumLabel));
                }
            }
            if (clearsRange) {
                const QString rangeLabel =
                    removedRangeBoundCount == 1
                        ? QStringLiteral("1 Range bound")
                        : QStringLiteral("%1 Range bounds")
                              .arg(removedRangeBoundCount);
                const QString expectation =
                    QStringLiteral(
                        "an individually confirmed Type change before removing %1")
                        .arg(rangeLabel);
                if (!reportFeedback || stagedWorkspace != nullptr) {
                    return reject(expectation);
                }
                const auto answer = stagedWorkspace != nullptr
                    ? QMessageBox::Yes
                    : QMessageBox::warning(
                    this, QStringLiteral("Change Numeric Field Type"),
                    QStringLiteral(
                        "Change Field %1 to %2?\n\n"
                        "This removes %3.\n\n"
                        "Ctrl+Z can restore the complete numeric Range.")
                        .arg(fromUtf8(currentField->name),
                             value.trimmed(), rangeLabel),
                    QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
                if (answer != QMessageBox::Yes) {
                    return cancelEdit(
                        expectation,
                        QStringLiteral("Type change cancelled · %1 kept")
                            .arg(rangeLabel));
                }
            }
            const PropertyEditResult result = commit(mutation);
            if (result.status == PropertyEditStatus::changed && reportFeedback) {
                QStringList changes;
                if (removesMembers) {
                    changes << (
                        removedMemberCount == 1
                            ? QStringLiteral("1 Member Field removed")
                            : QStringLiteral("%1 Member Fields removed")
                                  .arg(removedMemberCount));
                }
                if (defaultMember) {
                    changes << QStringLiteral("NEW_MEMBER created");
                }
                if (!defaultEnumValues.empty()) {
                    changes << enumValuesCreatedText(defaultEnumValues.size());
                }
                if (clearsEnumValues) {
                    changes << (
                        removedEnumValueCount == 1
                            ? QStringLiteral("1 Enum value removed")
                            : QStringLiteral("%1 Enum values removed")
                                  .arg(removedEnumValueCount));
                }
                if (clearsRange) {
                    changes << (
                        removedRangeBoundCount == 1
                            ? QStringLiteral("1 Range bound removed")
                            : QStringLiteral("%1 Range bounds removed")
                                  .arg(removedRangeBoundCount));
                }
                if (!changes.empty()) {
                    statusBar()->showMessage(
                        QStringLiteral("Type changed · %1 · Ctrl+Z to restore")
                            .arg(changes.join(QStringLiteral(" · "))),
                        6000);
                }
            }
            return result;
        }
        if (property == "sw_access") {
            const auto parsed = regmap::parseAccessMode(textValue);
            if (!parsed) {
                return reject(QStringLiteral("none, ro, wo, or rw"));
            }
            const auto* current = regmap::findField(*workspace, objectId);
            const auto* owner = findRegisterContainingField(*workspace, objectId);
            if (current == nullptr || owner == nullptr) {
                return reject(
                    QStringLiteral("software access with a valid containing Register"));
            }
            if (current->type == regmap::FieldType::reserved &&
                *parsed != regmap::AccessMode::none) {
                return reject(QStringLiteral("NONE software access for a reserved Field"));
            }
            if (!accessFitsWithin(*parsed, owner->access)) {
                return reject(
                    QStringLiteral(
                        "Field software access permitted by its containing Register"));
            }
            const bool clearsReadEffect =
                current->readSideEffect != regmap::ReadSideEffect::none &&
                !accessCanRead(*parsed);
            const bool clearsWriteEffect =
                current->writeSideEffect != regmap::WriteSideEffect::none &&
                !accessCanWrite(*parsed);
            const PropertyEditResult result = commit([=](regmap::Workspace& candidate) {
                if (auto* field = regmap::findField(candidate, objectId)) {
                    field->softwareAccess = *parsed;
                    if (clearsReadEffect) {
                        field->readSideEffect = regmap::ReadSideEffect::none;
                    }
                    if (clearsWriteEffect) {
                        field->writeSideEffect = regmap::WriteSideEffect::none;
                    }
                }
            });
            if (result.status == PropertyEditStatus::changed &&
                (clearsReadEffect || clearsWriteEffect) && reportFeedback) {
                const QString cleared =
                    clearsReadEffect && clearsWriteEffect
                        ? QStringLiteral("Read and Write Effects")
                        : (clearsReadEffect ? QStringLiteral("Read Effect")
                                            : QStringLiteral("Write Effect"));
                statusBar()->showMessage(
                    QStringLiteral(
                        "Software Access changed; incompatible %1 cleared; Ctrl+Z to restore")
                        .arg(cleared),
                    6000);
            }
            return result;
        }
        if (property == "hw_access") {
            const auto parsed = regmap::parseAccessMode(textValue);
            const auto* current = regmap::findField(*workspace, objectId);
            if (!parsed) {
                return reject(QStringLiteral("none, ro, wo, or rw"));
            }
            if (current == nullptr ||
                (current->type == regmap::FieldType::reserved &&
                 *parsed != regmap::AccessMode::none)) {
                return reject(QStringLiteral("NONE hardware access for a reserved Field"));
            }
            return commit([=](regmap::Workspace& candidate) {
                if (auto* field = regmap::findField(candidate, objectId)) {
                    field->hardwareAccess = *parsed;
                }
            });
        }
        if (property == "read_side_effect") {
            const auto parsed = regmap::parseReadSideEffect(textValue);
            if (!parsed) {
                return reject(QStringLiteral("none, clear, or set"));
            }
            const auto* current = regmap::findField(*workspace, objectId);
            if (current == nullptr ||
                (*parsed != regmap::ReadSideEffect::none &&
                 !accessCanRead(current->softwareAccess))) {
                return reject(QStringLiteral("a Read Effect with software-readable access"));
            }
            return commit([=](regmap::Workspace& candidate) {
                if (auto* field = regmap::findField(candidate, objectId)) {
                    field->readSideEffect = *parsed;
                }
            });
        }
        if (property == "write_side_effect") {
            const auto parsed = regmap::parseWriteSideEffect(textValue);
            if (!parsed) {
                return reject(
                    QStringLiteral("none, write, w1c, w1s, w0c, w0s, or toggle"));
            }
            const auto* current = regmap::findField(*workspace, objectId);
            if (current == nullptr ||
                (*parsed != regmap::WriteSideEffect::none &&
                 !accessCanWrite(current->softwareAccess))) {
                return reject(QStringLiteral("a Write Effect with software-writable access"));
            }
            return commit([=](regmap::Workspace& candidate) {
                if (auto* field = regmap::findField(candidate, objectId)) {
                    field->writeSideEffect = *parsed;
                }
            });
        }
    }

    if (regmap::findRegister(*workspace, objectId) != nullptr) {
        if (property == "name") {
            const auto* siblings = registerSiblings(*workspace, objectId);
            if (siblings == nullptr ||
                !isUniqueSiblingName(*siblings, objectId, textValue)) {
                return reject(
                    QStringLiteral("a non-empty unique Register name within its Block"));
            }
            return commit([=](regmap::Workspace& candidate) {
                if (auto* reg = regmap::findRegister(candidate, objectId)) {
                    reg->name = textValue;
                }
            });
        }
        if (property == "description") {
            return commit([=](regmap::Workspace& candidate) {
                if (auto* reg = regmap::findRegister(candidate, objectId)) {
                    reg->description = textValue;
                }
            });
        }
        if (property == "tags") {
            std::vector<std::string> tags;
            const QStringList candidates = value.split(',', Qt::SkipEmptyParts);
            for (const QString& candidate : candidates) {
                const QString normalized = candidate.trimmed();
                if (normalized.isEmpty() ||
                    std::ranges::any_of(tags, [&normalized](const std::string& existing) {
                        return fromUtf8(existing).compare(normalized, Qt::CaseInsensitive) == 0;
                    })) {
                    continue;
                }
                tags.push_back(normalized.toUtf8().toStdString());
            }
            std::ranges::sort(tags);
            return commit(
                [objectId, tags = std::move(tags)](regmap::Workspace& candidate) {
                    if (auto* reg = regmap::findRegister(candidate, objectId)) {
                        reg->tags = tags;
                    }
                });
        }
        if (property == "range") {
            std::optional<std::string> minimum;
            std::optional<std::string> maximum;
            if (!value.trimmed().isEmpty()) {
                const QRegularExpression rangePattern(
                    QStringLiteral(R"(^\s*(.*?)\s*\.\.\s*(.*?)\s*$)"));
                const QRegularExpressionMatch match = rangePattern.match(value);
                if (!match.hasMatch()) {
                    return reject(
                        QStringLiteral("a range in the form minimum .. maximum"));
                }
                const QString minimumText = match.captured(1).trimmed();
                const QString maximumText = match.captured(2).trimmed();
                if (minimumText.isEmpty() && maximumText.isEmpty()) {
                    return reject(QStringLiteral("at least one range bound"));
                }
                if (!minimumText.isEmpty()) {
                    minimum = minimumText.toUtf8().toStdString();
                }
                if (!maximumText.isEmpty()) {
                    maximum = maximumText.toUtf8().toStdString();
                }
            }
            if (!acceptsNumericRange(objectId, minimum, maximum)) {
                return reject(
                    QStringLiteral(
                        "a numeric range whose bounds fit the Register type and width "
                        "and whose minimum does not exceed its maximum"));
            }
            return commit([=](regmap::Workspace& candidate) {
                if (auto* reg = regmap::findRegister(candidate, objectId)) {
                    reg->minimumValue = minimum;
                    reg->maximumValue = maximum;
                }
            });
        }
        if (property == "type") {
            const QString normalized = value.trimmed().toLower();
            const QRegularExpression numericPattern(QStringLiteral(R"(^(u?int)([1-9][0-9]*)$)"));
            const QRegularExpressionMatch numericMatch = numericPattern.match(normalized);
            std::optional<regmap::FieldType> parsed;
            std::optional<std::uint32_t> numericWidth;
            if (numericMatch.hasMatch()) {
                bool ok = false;
                const qulonglong width = numericMatch.captured(2).toULongLong(&ok);
                if (!ok || width > maximumRegisterWidth) {
                    return reject(
                        QStringLiteral(
                            "intN or uintN with N from 1 to 32 bits"));
                }
                numericWidth = static_cast<std::uint32_t>(width);
                parsed = numericMatch.captured(1) == QStringLiteral("uint")
                             ? regmap::FieldType::unsignedInteger
                             : regmap::FieldType::signedInteger;
            } else {
                parsed = regmap::parseFieldType(textValue);
            }
            const auto* current = regmap::findRegister(*workspace, objectId);
            if (!parsed || current == nullptr) {
                return reject(
                    QStringLiteral("bits, bool, intN, uintN, enum, field, or reserved"));
            }
            const bool removesFields =
                *parsed != regmap::FieldType::structure &&
                !current->fields.empty();
            const std::size_t removedFieldCount =
                removesFields ? fieldTreeSize(current->fields) : 0;
            const bool enumerationLike =
                *parsed == regmap::FieldType::enumeration ||
                *parsed == regmap::FieldType::boolean;
            const std::optional<std::uint32_t> targetWidth =
                numericWidth
                    ? numericWidth
                    : (*parsed == regmap::FieldType::boolean
                           ? std::optional<std::uint32_t>{1}
                           : std::nullopt);
            if (targetWidth &&
                !registerValuesFitWidth(*current, *targetWidth, enumerationLike)) {
                return reject(
                    enumerationLike
                        ? QStringLiteral(
                              "a type width that fits existing Initial, Reset, and Enum values")
                        : QStringLiteral(
                              "a type width that fits existing Initial and Reset values"));
            }
            const bool numeric = *parsed == regmap::FieldType::signedInteger ||
                                 *parsed == regmap::FieldType::unsignedInteger;
            const bool clearsEnumValues = !enumerationLike && !current->enumValues.empty();
            const std::size_t removedEnumValueCount =
                clearsEnumValues ? current->enumValues.size() : 0;
            const bool clearsRange =
                !numeric && (current->minimumValue || current->maximumValue);
            const std::size_t removedRangeBoundCount =
                clearsRange ? static_cast<std::size_t>(
                                  current->minimumValue.has_value()) +
                                  current->maximumValue.has_value()
                            : 0;
            const std::vector<regmap::EnumValue> defaultEnumValues =
                *parsed == regmap::FieldType::enumeration &&
                        current->enumValues.empty()
                    ? makeDefaultEnumValues(
                          *workspace,
                          {current->initialValue, current->resetValue})
                    : std::vector<regmap::EnumValue>{};
            const bool normalizesReserved =
                *parsed == regmap::FieldType::reserved &&
                (current->access != regmap::AccessMode::none ||
                 (current->initialValue && !current->initialValue->isZero()) ||
                 (current->resetValue && !current->resetValue->isZero()));
            std::optional<regmap::Field> defaultField;
            if (*parsed == regmap::FieldType::structure &&
                current->fields.empty()) {
                defaultField = makeDefaultRegisterField(*workspace, *current, 0);
            }
            const regmap::WorkspaceStore::Mutation mutation =
                [=](regmap::Workspace& candidate) {
                if (auto* reg = regmap::findRegister(candidate, objectId)) {
                    reg->type = *parsed;
                    reg->reserved = *parsed == regmap::FieldType::reserved;
                    if (numericWidth) {
                        reg->width = *numericWidth;
                    } else if (*parsed == regmap::FieldType::boolean) {
                        reg->width = 1;
                    } else if (*parsed == regmap::FieldType::reserved) {
                        reg->access = regmap::AccessMode::none;
                        reg->minimumValue.reset();
                        reg->maximumValue.reset();
                        reg->enumValues.clear();
                        reg->initialValue = regmap::UnsignedValue(0);
                        reg->resetValue = regmap::UnsignedValue(0);
                    }
                    if (!enumerationLike) {
                        reg->enumValues.clear();
                    }
                    if (!defaultEnumValues.empty() &&
                        reg->enumValues.empty()) {
                        reg->enumValues = defaultEnumValues;
                    }
                    if (!numeric) {
                        reg->minimumValue.reset();
                        reg->maximumValue.reset();
                    }
                    if (defaultField && reg->fields.empty()) {
                        reg->fields.push_back(*defaultField);
                    }
                    if (removesFields) {
                        reg->fields.clear();
                    }
                }
            };
            if (!acceptsAddressEdit(objectId, mutation)) {
                return reject(
                    QStringLiteral(
                        "a Register Type whose width preserves the address layout"));
            }
            if (!acceptsNumericRangeEdit(objectId, mutation)) {
                return reject(
                    QStringLiteral(
                        "a numeric Type whose width and signedness preserve the "
                        "existing Range"));
            }
            if (removesFields) {
                const QString fieldLabel =
                    removedFieldCount == 1
                        ? QStringLiteral("1 Field")
                        : QStringLiteral("%1 Fields").arg(removedFieldCount);
                const QString expectation =
                    QStringLiteral(
                        "an individually confirmed Type change before removing %1")
                        .arg(fieldLabel);
                if (!reportFeedback || stagedWorkspace != nullptr) {
                    return reject(expectation);
                }
                const auto answer = stagedWorkspace != nullptr
                    ? QMessageBox::Yes
                    : QMessageBox::warning(
                    this, QStringLiteral("Change Field Register Type"),
                    QStringLiteral(
                        "Change Register %1 to %2?\n\n"
                        "This removes %3, including nested Members and Enum values.\n\n"
                        "Ctrl+Z can restore the complete field Register.")
                        .arg(fromUtf8(current->name), value.trimmed(), fieldLabel),
                    QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
                if (answer != QMessageBox::Yes) {
                    return cancelEdit(
                        expectation,
                        QStringLiteral("Type change cancelled · %1 kept")
                            .arg(fieldLabel));
                }
            }
            if (clearsEnumValues) {
                const QString enumLabel =
                    removedEnumValueCount == 1
                        ? QStringLiteral("1 Enum value")
                        : QStringLiteral("%1 Enum values")
                              .arg(removedEnumValueCount);
                const QString expectation =
                    QStringLiteral(
                        "an individually confirmed Type change before removing %1")
                        .arg(enumLabel);
                if (!reportFeedback || stagedWorkspace != nullptr) {
                    return reject(expectation);
                }
                const auto answer = stagedWorkspace != nullptr
                    ? QMessageBox::Yes
                    : QMessageBox::warning(
                    this, QStringLiteral("Change Enum Register Type"),
                    QStringLiteral(
                        "Change Register %1 to %2?\n\n"
                        "This removes %3 and their descriptions.\n\n"
                        "Ctrl+Z can restore the complete Enum definition.")
                        .arg(fromUtf8(current->name),
                             value.trimmed(), enumLabel),
                    QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
                if (answer != QMessageBox::Yes) {
                    return cancelEdit(
                        expectation,
                        QStringLiteral("Type change cancelled · %1 kept")
                            .arg(enumLabel));
                }
            }
            if (clearsRange) {
                const QString rangeLabel =
                    removedRangeBoundCount == 1
                        ? QStringLiteral("1 Range bound")
                        : QStringLiteral("%1 Range bounds")
                              .arg(removedRangeBoundCount);
                const QString expectation =
                    QStringLiteral(
                        "an individually confirmed Type change before removing %1")
                        .arg(rangeLabel);
                if (!reportFeedback || stagedWorkspace != nullptr) {
                    return reject(expectation);
                }
                const auto answer = stagedWorkspace != nullptr
                    ? QMessageBox::Yes
                    : QMessageBox::warning(
                    this, QStringLiteral("Change Numeric Register Type"),
                    QStringLiteral(
                        "Change Register %1 to %2?\n\n"
                        "This removes %3.\n\n"
                        "Ctrl+Z can restore the complete numeric Range.")
                        .arg(fromUtf8(current->name),
                             value.trimmed(), rangeLabel),
                    QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
                if (answer != QMessageBox::Yes) {
                    return cancelEdit(
                        expectation,
                        QStringLiteral("Type change cancelled · %1 kept")
                            .arg(rangeLabel));
                }
            }
            const PropertyEditResult result = commit(mutation);
            if (result.status ==
                    PropertyEditStatus::changed &&
                enumerationLike) {
                openFieldsRegisterId_ =
                    objectId;
            }
            if (result.status == PropertyEditStatus::changed && reportFeedback) {
                QStringList changes;
                if (removesFields) {
                    changes << (
                        removedFieldCount == 1
                            ? QStringLiteral("1 Field removed")
                            : QStringLiteral("%1 Fields removed")
                                  .arg(removedFieldCount));
                }
                if (defaultField) {
                    changes << QStringLiteral("NEW_FIELD created");
                }
                if (!defaultEnumValues.empty()) {
                    changes << enumValuesCreatedText(defaultEnumValues.size());
                }
                if (clearsEnumValues) {
                    changes << (
                        removedEnumValueCount == 1
                            ? QStringLiteral("1 Enum value removed")
                            : QStringLiteral("%1 Enum values removed")
                                  .arg(removedEnumValueCount));
                }
                if (clearsRange) {
                    changes << (
                        removedRangeBoundCount == 1
                            ? QStringLiteral("1 Range bound removed")
                            : QStringLiteral("%1 Range bounds removed")
                                  .arg(removedRangeBoundCount));
                }
                if (normalizesReserved) {
                    changes << QStringLiteral(
                        "incompatible data cleared or normalized");
                }
                if (!changes.empty()) {
                    statusBar()->showMessage(
                        QStringLiteral("Type changed · %1 · Ctrl+Z to restore")
                            .arg(changes.join(QStringLiteral(" · "))),
                        6000);
                }
            }
            return result;
        }
        if (property == "offset") {
            const auto parsed = parseUInt64();
            if (!parsed) {
                return reject(QStringLiteral("a 64-bit unsigned integer"));
            }
            if (property == "offset" &&
                *parsed % 4U != 0U) {
                return reject(
                    QStringLiteral(
                        "a 4-byte-aligned Register Offset"));
            }
            const regmap::WorkspaceStore::Mutation mutation =
                [=](regmap::Workspace& candidate) {
                    if (auto* reg = regmap::findRegister(candidate, objectId)) {
                        reg->offset = *parsed;
                    }
                    if (property == "offset") {
                        for (auto& page : candidate.addressSpaces) {
                            for (auto& block : page.blocks) {
                                if (std::ranges::none_of(
                                        block.registers,
                                        [=](const regmap::Register& reg) {
                                            return reg.id == objectId;
                                        })) {
                                    continue;
                                }
                                std::ranges::stable_sort(
                                    block.registers,
                                    [](const regmap::Register& left,
                                       const regmap::Register& right) {
                                        return left.offset < right.offset;
                                    });
                                return;
                            }
                        }
                    }
                };
            if (!acceptsAddressEdit(objectId, mutation)) {
                return reject(
                    QStringLiteral(
                        "an address layout without new overlaps, overflow, "
                        "or out-of-block Register instances"));
            }
            return commit(mutation);
        }
        if (property == "width") {
            const auto parsed = parseUInt32();
            if (!parsed || *parsed == 0 ||
                *parsed > maximumRegisterWidth) {
                return reject(
                    QStringLiteral(
                        "a Register width from 1 to 32 bits; every Register occupies one 4-byte address slot"));
            }
            const auto* current = regmap::findRegister(*workspace, objectId);
            if (current != nullptr &&
                !std::ranges::all_of(current->fields, [&](const regmap::Field& field) {
                    return field.msb < *parsed;
                })) {
                return reject(
                    QStringLiteral("a register width that contains all existing fields"));
            }
            if (current != nullptr &&
                !registerValuesFitWidth(*current, *parsed, true)) {
                return reject(
                    QStringLiteral(
                        "a register width that fits existing Initial, Reset, and Enum values"));
            }
            const regmap::WorkspaceStore::Mutation mutation =
                [=](regmap::Workspace& candidate) {
                    if (auto* reg = regmap::findRegister(candidate, objectId)) {
                        reg->width = *parsed;
                    }
                };
            if (!acceptsAddressEdit(objectId, mutation)) {
                return reject(
                    QStringLiteral(
                        "a Register extent that preserves a non-overlapping "
                        "in-block address layout"));
            }
            if (!acceptsNumericRangeEdit(objectId, mutation)) {
                return reject(
                    QStringLiteral(
                        "a register width that preserves the existing numeric Range"));
            }
            return commit(mutation);
        }
        if (property == "initial" || property == "reset") {
            std::optional<regmap::UnsignedValue> parsed;
            const auto* current = regmap::findRegister(*workspace, objectId);
            if (!textValue.empty()) {
                parsed = parseUnsigned();
                if (!parsed || current == nullptr || !parsed->fitsInBits(current->width)) {
                    return reject(
                        QStringLiteral("an unsigned integer fitting the register width, or empty"));
                }
                const bool enumerationLike =
                    current->type == regmap::FieldType::enumeration ||
                    current->type == regmap::FieldType::boolean;
                if (enumerationLike && !current->enumValues.empty() &&
                    std::ranges::none_of(
                        current->enumValues, [&](const regmap::EnumValue& enumValue) {
                            return enumValue.value == *parsed;
                        })) {
                    return reject(
                        QStringLiteral("an existing Enum value for this register, or empty"));
                }
                if (property == "reset" &&
                    !resetMatchesFieldEnums(
                        current->fields, *parsed,
                        static_cast<std::uint64_t>(current->width))) {
                    return reject(
                        QStringLiteral(
                            "a Reset value whose Enum/Bool Field slices match "
                            "existing Enum values, or empty"));
                }
            }
            return commit([=](regmap::Workspace& candidate) {
                if (auto* reg = regmap::findRegister(candidate, objectId)) {
                    if (property == "initial") {
                        reg->initialValue = parsed;
                    } else {
                        reg->resetValue = parsed;
                        refreshRegisterFieldResets(*reg);
                    }
                }
            });
        }
        if (property == "access") {
            const auto parsed = regmap::parseAccessMode(textValue);
            if (!parsed) {
                return reject(QStringLiteral("none, ro, wo, or rw"));
            }
            const auto* current = regmap::findRegister(*workspace, objectId);
            if (current == nullptr ||
                (current->reserved && *parsed != regmap::AccessMode::none)) {
                return reject(QStringLiteral("NONE access for a reserved Register"));
            }
            if (!fieldAccessFitsRegister(current->fields, *parsed)) {
                return reject(
                    QStringLiteral(
                        "Register Access that permits every Field software access"));
            }
            return commit([=](regmap::Workspace& candidate) {
                if (auto* reg = regmap::findRegister(candidate, objectId)) {
                    reg->access = *parsed;
                }
            });
        }
    }

    if (regmap::findRegisterBlock(*workspace, objectId) != nullptr) {
        if (property == "name") {
            const auto* siblings = blockSiblings(*workspace, objectId);
            if (siblings == nullptr ||
                !isUniqueSiblingName(*siblings, objectId, textValue)) {
                return reject(
                    QStringLiteral("a non-empty unique Block name within its Page"));
            }
            return commit([=](regmap::Workspace& candidate) {
                if (auto* block = regmap::findRegisterBlock(candidate, objectId)) {
                    block->name = textValue;
                }
            });
        }
        if (property == "description") {
            return commit([=](regmap::Workspace& candidate) {
                if (auto* block = regmap::findRegisterBlock(candidate, objectId)) {
                    block->description = textValue;
                }
            });
        }
        if (property == "base" || property == "size") {
            std::optional<std::uint64_t> parsed;
            const bool optionalSize = property == "size" && textValue.empty();
            if (!optionalSize) {
                parsed = parseUInt64();
                if (!parsed) {
                    return reject(QStringLiteral("a 64-bit unsigned integer"));
                }
                if (property == "size" && *parsed == 0) {
                    return reject(
                        QStringLiteral("a positive block size or an empty value"));
                }
            }
            const regmap::WorkspaceStore::Mutation mutation =
                [=](regmap::Workspace& candidate) {
                if (auto* block = regmap::findRegisterBlock(candidate, objectId)) {
                    if (property == "base") {
                        block->baseAddress = *parsed;
                    } else {
                        block->size = parsed;
                    }
                }
            };
            if (!acceptsAddressEdit(objectId, mutation)) {
                return reject(
                    QStringLiteral(
                        "a Block address layout without new overflow, overlap, "
                        "or out-of-block Register instances"));
            }
            return commit(mutation);
        }
    }

    if (regmap::findAddressSpace(*workspace, objectId) != nullptr) {
        if (property == "name") {
            if (!isUniqueSiblingName(
                    workspace->addressSpaces, objectId, textValue)) {
                return reject(
                    QStringLiteral("a non-empty unique Page name within the Workspace"));
            }
            return commit([=](regmap::Workspace& candidate) {
                if (auto* space = regmap::findAddressSpace(candidate, objectId)) {
                    space->name = textValue;
                }
            });
        }
        if (property == "description") {
            return commit([=](regmap::Workspace& candidate) {
                if (auto* space = regmap::findAddressSpace(candidate, objectId)) {
                    space->description = textValue;
                }
            });
        }
        if (property == "base") {
            const auto parsed = parseUInt64();
            if (!parsed) {
                return reject(QStringLiteral("a 64-bit unsigned integer"));
            }
            const regmap::WorkspaceStore::Mutation mutation =
                [=](regmap::Workspace& candidate) {
                if (auto* space = regmap::findAddressSpace(candidate, objectId)) {
                    space->baseAddress = *parsed;
                }
            };
            if (!acceptsAddressEdit(objectId, mutation)) {
                return reject(
                    QStringLiteral(
                        "a Page Base that keeps its address layout within range"));
            }
            return commit(mutation);
        }
        if (property == "address_width") {
            const auto parsed = parseUInt32();
            if (!parsed || *parsed == 0 || *parsed > 64) {
                return reject(
                    QStringLiteral("an address width from 1 to 64 bits"));
            }
            const regmap::WorkspaceStore::Mutation mutation =
                [=](regmap::Workspace& candidate) {
                if (auto* space = regmap::findAddressSpace(candidate, objectId)) {
                    space->addressWidth = *parsed;
                }
            };
            if (!acceptsAddressEdit(objectId, mutation)) {
                return reject(
                    QStringLiteral(
                        "an Address Width containing the Page Base and all Registers"));
            }
            return commit(mutation);
        }
    }

    return reject(QStringLiteral("a supported editable property"));
}

void MainWindow::addAddressSpace()
{
    if (tableInteractionBlocked_ ||
        auxiliaryNavigationBlocked_ ||
        !commitActiveEditor()) {
        return;
    }
    const auto* workspace = controller_.workspace();
    if (workspace == nullptr) {
        return;
    }
    regmap::AddressSpace addressSpace;
    addressSpace.id = regmap::makeStableObjectId(*workspace, "space");
    addressSpace.name =
        uniqueDefaultName(workspace->addressSpaces, "NEW_PAGE");
    addressSpace.addressWidth = 32;
    const std::string newId = addressSpace.id;
    if (controller_.editWorkspace(
            QStringLiteral("Add page"),
            [addressSpace = std::move(addressSpace)](regmap::Workspace& candidate) mutable {
                candidate.addressSpaces.push_back(std::move(addressSpace));
            })) {
        selectedAddressId_ = newId;
        selectedBlockId_.clear();
        selectedRegisterId_.clear();
        selectedFieldId_.clear();
        openFieldsRegisterId_.clear();
        refreshProject();
        statusBar()->showMessage(
            QStringLiteral(
                "Added Page at Base 0x0 with 32-bit Address Width; Ctrl+Z to restore"),
            5000);
        beginHierarchyRename(newId);
    }
}

void MainWindow::addBlock(std::string parentId)
{
    if (tableInteractionBlocked_ ||
        auxiliaryNavigationBlocked_ ||
        !commitActiveEditor()) {
        return;
    }
    const auto* workspace = controller_.workspace();
    if (workspace == nullptr || workspace->addressSpaces.empty()) {
        statusBar()->showMessage(QStringLiteral("Add a page first"), 5000);
        return;
    }
    const bool explicitParent = !parentId.empty();
    if (parentId.empty()) {
        parentId = selectedAddressId_;
    }
    if (regmap::findAddressSpace(*workspace, parentId) == nullptr) {
        if (explicitParent) {
            statusBar()->showMessage(
                QStringLiteral("The target Page no longer exists; reopen the menu and try again"),
                5000);
            return;
        }
        parentId = workspace->addressSpaces.front().id;
    }
    regmap::RegisterBlock block;
    block.id = regmap::makeStableObjectId(*workspace, "block");
    const auto* parent = regmap::findAddressSpace(*workspace, parentId);
    if (parent == nullptr) {
        statusBar()->showMessage(
            QStringLiteral("The target Page no longer exists; reopen the menu and try again"),
            5000);
        return;
    }
    block.name = uniqueDefaultName(parent->blocks, "NEW_BLOCK");

    constexpr std::uint64_t preferredBlockSize = 0x1000;
    std::optional<std::uint64_t> placement;
    for (std::uint64_t size = preferredBlockSize;; size /= 2) {
        block.size = size;
        placement = availableBlockBase(*parent, block);
        if (placement || size == 1) {
            break;
        }
    }
    if (!placement) {
        statusBar()->showMessage(
            QStringLiteral(
                "Cannot add a Register Block to Page %1: no free address range "
                "remains. Resize or move an existing Block, or increase Address Width.")
                .arg(fromUtf8(parent->name)),
            8000);
        return;
    }
    block.baseAddress = *placement;
    const std::string newId = block.id;
    const std::uint64_t addedBase = block.baseAddress;
    const std::uint64_t addedSize = block.size.value_or(1);
    if (controller_.editWorkspace(
            QStringLiteral("Add register block"),
            [parentId, block = std::move(block)](regmap::Workspace& candidate) mutable {
                if (auto* parent = regmap::findAddressSpace(candidate, parentId)) {
                    parent->blocks.push_back(std::move(block));
                }
            })) {
        selectedAddressId_ = parentId;
        selectedBlockId_ = newId;
        selectedRegisterId_.clear();
        selectedFieldId_.clear();
        openFieldsRegisterId_.clear();
        refreshProject();
        statusBar()->showMessage(
            QStringLiteral(
                "Added Register Block at Base %1, Size %2; Ctrl+Z to restore")
                .arg(hex(addedBase), hex(addedSize)),
            5000);
        beginHierarchyRename(newId);
    }
}

void MainWindow::addFirstRegister()
{
    if (tableInteractionBlocked_ ||
        auxiliaryNavigationBlocked_ ||
        !commitActiveEditor()) {
        return;
    }
    const auto* workspace =
        controller_.workspace();
    if (workspace == nullptr) {
        return;
    }
    if (std::ranges::any_of(
            workspace->addressSpaces,
            [](const regmap::AddressSpace& page) {
                return !page.blocks.empty();
            })) {
        addRegister();
        return;
    }

    const bool createPage =
        workspace->addressSpaces.empty();
    std::string pageId =
        selectedAddressId_;
    const regmap::AddressSpace* existingPage =
        pageId.empty()
        ? nullptr
        : regmap::findAddressSpace(
              *workspace, pageId);
    if (!createPage &&
        existingPage == nullptr) {
        existingPage =
            &workspace->addressSpaces.front();
        pageId = existingPage->id;
    }

    regmap::AddressSpace page;
    if (createPage) {
        page.id =
            regmap::makeStableObjectId(
                *workspace, "space");
        page.name =
            uniqueDefaultName(
                workspace->addressSpaces,
                "MAIN");
        page.baseAddress = 0;
        page.addressWidth = 32;
        pageId = page.id;
    }

    regmap::RegisterBlock block;
    block.id =
        regmap::makeStableObjectId(
            *workspace, "block");
    block.name =
        existingPage == nullptr
        ? std::string("REGISTERS")
        : uniqueDefaultName(
              existingPage->blocks,
              "REGISTERS");
    constexpr std::uint64_t
        preferredBlockSize = 0x1000;
    std::optional<std::uint64_t>
        placement = std::uint64_t{0};
    if (existingPage != nullptr) {
        placement.reset();
        for (std::uint64_t size =
                 preferredBlockSize;;
             size /= 2) {
            block.size = size;
            placement =
                availableBlockBase(
                    *existingPage,
                    block);
            if (placement || size == 1) {
                break;
            }
        }
    } else {
        block.size =
            preferredBlockSize;
    }
    if (!placement) {
        statusBar()->showMessage(
            QStringLiteral(
                "Cannot create the first Register Block: the selected Page has no free address range."),
            7000);
        return;
    }
    block.baseAddress = *placement;

    regmap::Register reg;
    reg.id =
        regmap::makeStableObjectId(
            *workspace, "reg");
    reg.name = "NEW_REGISTER";
    reg.offset = 0;
    reg.width = 32;
    reg.array.count = 1;
    reg.array.stride = 4;
    reg.type =
        regmap::FieldType::
            unsignedInteger;
    reg.initialValue =
        regmap::UnsignedValue(0);
    reg.resetValue =
        regmap::UnsignedValue(0);
    reg.access =
        regmap::AccessMode::readWrite;
    if (!selectedTagFilter_.empty()) {
        reg.tags.push_back(
            selectedTagFilter_);
    }

    const std::string blockId =
        block.id;
    const std::string registerId =
        reg.id;
    block.registers.push_back(
        std::move(reg));
    if (createPage) {
        page.blocks.push_back(
            std::move(block));
    }
    if (!controller_.editWorkspace(
            QStringLiteral(
                "Add first register"),
            [createPage, pageId,
             page = std::move(page),
             block = std::move(block)](
                regmap::Workspace&
                    candidate) mutable {
                if (createPage) {
                    candidate
                        .addressSpaces
                        .push_back(
                            std::move(
                                page));
                } else if (
                    auto* parent =
                        regmap::
                            findAddressSpace(
                                candidate,
                                pageId)) {
                    parent->blocks
                        .push_back(
                            std::move(
                                block));
                }
            })) {
        return;
    }

    selectedAddressId_ = pageId;
    selectedBlockId_ = blockId;
    selectedRegisterId_ =
        registerId;
    selectedFieldId_.clear();
    openFieldsRegisterId_.clear();
    refreshProject();
    selectRegister(registerId);
    statusBar()->showMessage(
        createPage
        ? QStringLiteral(
              "Created default Page and Block with the first Register · Ctrl+Z to restore")
        : QStringLiteral(
              "Created a default Block with the first Register · Ctrl+Z to restore"),
        6000);
    beginRegisterRename(registerId);
}

void MainWindow::addRegister(
    std::string parentId,
    std::optional<std::uint64_t>
        preferredOffset)
{
    if (tableInteractionBlocked_ ||
        auxiliaryNavigationBlocked_ ||
        !commitActiveEditor()) {
        return;
    }
    const auto* workspace = controller_.workspace();
    if (workspace == nullptr) {
        return;
    }
    const bool explicitParent = !parentId.empty();
    if (parentId.empty()) {
        parentId = selectedBlockId_;
    }
    const regmap::RegisterBlock* parent = nullptr;
    std::string parentAddressId;
    for (const auto& space : workspace->addressSpaces) {
        const auto block = std::ranges::find(space.blocks, parentId, &regmap::RegisterBlock::id);
        if (block != space.blocks.end()) {
            parent = &*block;
            parentAddressId = space.id;
            break;
        }
    }
    if (parent == nullptr) {
        if (explicitParent) {
            statusBar()->showMessage(
                QStringLiteral("The target Register Block no longer exists; reopen the menu and "
                               "try again"),
                5000);
            return;
        }
        const bool hasBlock =
            std::ranges::any_of(
                workspace
                    ->addressSpaces,
                [](const regmap::AddressSpace&
                       space) {
                    return !space.blocks
                                .empty();
                });
        if (hasBlock) {
            statusBar()->showMessage(
                QStringLiteral(
                    "Select a Register Block in the Workspace pane before adding a Register; no change was made"),
                7000);
            return;
        }
    }
    if (parent == nullptr) {
        addFirstRegister();
        return;
    }

    constexpr std::uint64_t registerAlignment = 4;
    regmap::Register reg;
    reg.id = regmap::makeStableObjectId(*workspace, "reg");
    reg.name =
        uniqueDefaultName(parent->registers, "NEW_REGISTER");
    reg.width = 32;
    reg.array.count = 1;
    reg.array.stride = 4;
    reg.type = regmap::FieldType::unsignedInteger;
    reg.initialValue = regmap::UnsignedValue(0);
    reg.resetValue = regmap::UnsignedValue(0);
    reg.access = regmap::AccessMode::readWrite;
    const std::string inheritedTag = selectedTagFilter_;
    if (!inheritedTag.empty()) {
        reg.tags.push_back(inheritedTag);
    }

    std::uint64_t appendOffset = 0;
    bool appendOffsetValid = true;
    for (const auto& existing : parent->registers) {
        const auto extent = checkedRegisterExtent(existing);
        std::uint64_t end = 0;
        if (!extent || addOverflow(existing.offset, *extent, end)) {
            statusBar()->showMessage(
                QStringLiteral(
                    "Cannot add a Register to Block %1: an existing Register extent "
                    "overflows. Repair its Offset or Width first.")
                    .arg(fromUtf8(parent->name)),
                8000);
            return;
        }
        appendOffset = std::max(appendOffset, end);
    }
    if (appendOffset >
        std::numeric_limits<std::uint64_t>::max() -
            (registerAlignment - 1)) {
        appendOffsetValid = false;
    }
    const std::uint64_t registerSpan =
        checkedRegisterExtent(reg).value_or(4);
    std::optional<std::uint64_t> targetOffset;
    const bool usesRequestedOffset =
        preferredOffset.has_value();
    if (preferredOffset) {
        const auto available =
            availableRegisterRangeOffset(
                *parent,
                *preferredOffset,
                registerSpan,
                registerAlignment);
        if (available &&
            *available ==
                *preferredOffset) {
            targetOffset =
                *preferredOffset;
        }
    } else if (appendOffsetValid) {
        targetOffset =
            availableRegisterRangeOffset(
                *parent, appendOffset,
                registerSpan,
                registerAlignment);
    }
    const bool usesEarlierGap =
        !usesRequestedOffset &&
        !targetOffset.has_value() &&
        appendOffset != 0;
    if (!targetOffset &&
        !usesRequestedOffset) {
        targetOffset =
            availableRegisterRangeOffset(
                *parent, 0,
                registerSpan,
                registerAlignment);
    }
    if (!targetOffset) {
        statusBar()->showMessage(
            usesRequestedOffset
                ? QStringLiteral(
                      "Cannot add a 32-bit Register at the selected Offset %1 in Block %2: that free range is no longer available.")
                      .arg(
                          hex(*preferredOffset),
                          fromUtf8(
                              parent->name))
                : QStringLiteral(
                      "Cannot add a 32-bit Register to Block %1: no aligned 4-byte range is available. Increase Block Size or free an address range.")
                      .arg(fromUtf8(parent->name)),
            9000);
        return;
    }
    reg.offset = *targetOffset;

    regmap::Workspace candidate = *workspace;
    if (auto* candidateBlock =
            regmap::findRegisterBlock(candidate, parentId)) {
        candidateBlock->registers.push_back(reg);
        std::ranges::stable_sort(
            candidateBlock->registers,
            [](const regmap::Register& left,
               const regmap::Register& right) {
                return left.offset < right.offset;
            });
    }
    if (!addressEditDoesNotWorsen(*workspace, candidate, parentId)) {
        statusBar()->showMessage(
            QStringLiteral(
                "Cannot add a 32-bit Register at Offset %1 in Block %2: the aligned "
                "slot does not fit its Size or the Page address range. Increase Block "
                "Size or Address Width, or adjust existing Offsets.")
                .arg(hex(reg.offset), fromUtf8(parent->name)),
            9000);
        return;
    }

    const std::string newId = reg.id;
    const std::uint64_t addedOffset = reg.offset;
    if (controller_.editWorkspace(
            QStringLiteral("Add register"),
            [parentId, reg = std::move(reg)](regmap::Workspace& candidate) mutable {
                if (auto* block = regmap::findRegisterBlock(candidate, parentId)) {
                    block->registers.push_back(std::move(reg));
                    std::ranges::stable_sort(
                        block->registers,
                        [](const regmap::Register&
                               left,
                           const regmap::Register&
                               right) {
                            return left.offset < right.offset;
                        });
                }
            })) {
        selectedAddressId_ = parentAddressId;
        selectedBlockId_ = parentId;
        selectedRegisterId_ = newId;
        selectedFieldId_.clear();
        openFieldsRegisterId_.clear();
        refreshProject();
        selectRegister(newId);
        statusBar()->showMessage(
            usesRequestedOffset
                ? (inheritedTag.empty()
                       ? QStringLiteral(
                             "Added Register at selected free Offset %1; Ctrl+Z to restore")
                             .arg(
                                 hex(
                                     addedOffset))
                       : QStringLiteral(
                             "Added Register at selected free Offset %1 with Tag %2; Ctrl+Z to restore")
                             .arg(
                                 hex(
                                     addedOffset),
                                 fromUtf8(
                                     inheritedTag)))
                : (inheritedTag.empty()
                ? QStringLiteral(
                      "Added Register at Offset %1%2; Ctrl+Z to restore")
                      .arg(
                          hex(addedOffset),
                          usesEarlierGap
                              ? QStringLiteral(
                                    " in the first available gap")
                              : QString{})
                : QStringLiteral(
                      "Added Register at Offset %1%2 with Tag %3; "
                      "Ctrl+Z to restore")
                      .arg(
                          hex(addedOffset),
                          usesEarlierGap
                              ? QStringLiteral(
                                    " in the first available gap")
                              : QString{},
                          fromUtf8(inheritedTag))),
            5000);
        beginRegisterRename(newId);
    }
}

bool MainWindow::canInsertRegisterAt(int row) const
{
    if (!selectedTagFilter_.empty() || registerModel_ == nullptr || row <= 0 ||
        row >= registerModel_->rowCount() - 1) {
        return false;
    }
    const QModelIndex previous = registerModel_->index(row - 1, registerNameColumn);
    const QModelIndex next = registerModel_->index(row, registerNameColumn);
    const std::string previousBlock = previous.data(blockIdRole).toString().toUtf8().toStdString();
    const std::string nextBlock = next.data(blockIdRole).toString().toUtf8().toStdString();
    if (previousBlock.empty() || previousBlock != nextBlock) {
        return false;
    }
    const auto* block = findBlock(previousBlock);
    if (block == nullptr) {
        return false;
    }
    const std::string previousId = previous.data(objectIdRole).toString().toUtf8().toStdString();
    const std::string nextId = next.data(objectIdRole).toString().toUtf8().toStdString();
    const auto previousIterator =
        std::ranges::find(block->registers, previousId, &regmap::Register::id);
    const auto nextIterator = std::ranges::find(block->registers, nextId, &regmap::Register::id);
    return previousIterator != block->registers.end() && nextIterator != block->registers.end() &&
           std::next(previousIterator) == nextIterator;
}

void MainWindow::insertRegisterAt(int row)
{
    if (tableInteractionBlocked_ ||
        auxiliaryNavigationBlocked_ ||
        !commitActiveEditor()) {
        return;
    }
    if (!canInsertRegisterAt(row)) {
        return;
    }
    const QModelIndex nextIndex = registerModel_->index(row, registerNameColumn);
    const std::string blockId = nextIndex.data(blockIdRole).toString().toUtf8().toStdString();
    const std::string addressId = nextIndex.data(addressIdRole).toString().toUtf8().toStdString();
    const std::string nextId = nextIndex.data(objectIdRole).toString().toUtf8().toStdString();
    const auto* workspace = controller_.workspace();
    const auto* block = workspace == nullptr ? nullptr : findBlock(blockId);
    if (workspace == nullptr || block == nullptr) {
        return;
    }
    const auto next = std::ranges::find(block->registers, nextId, &regmap::Register::id);
    if (next == block->registers.end()) {
        return;
    }

    regmap::Register reg;
    reg.id = regmap::makeStableObjectId(*workspace, "reg");
    reg.name =
        uniqueDefaultName(block->registers, "NEW_REGISTER");
    reg.width = 32;
    reg.array.count = 1;
    reg.array.stride = 4;
    reg.type = regmap::FieldType::unsignedInteger;
    reg.initialValue = regmap::UnsignedValue(0);
    reg.resetValue = regmap::UnsignedValue(0);
    reg.access = regmap::AccessMode::readWrite;
    const std::uint64_t shift = registerExtent(reg);
    const auto previous =
        std::prev(next);
    const auto previousExtent =
        checkedRegisterExtent(*previous);
    std::uint64_t previousEnd = 0;
    if (!previousExtent ||
        addOverflow(
            previous->offset,
            *previousExtent,
            previousEnd) ||
        previousEnd >
            std::numeric_limits<
                std::uint64_t>::max() -
                3U) {
        statusBar()->showMessage(
            QStringLiteral(
                "Cannot insert: the preceding Register has an invalid address extent"),
            7000);
        return;
    }
    const std::uint64_t gapOffset =
        (previousEnd + 3U) & ~3ULL;
    std::uint64_t gapEnd = 0;
    const bool usesGap =
        !addOverflow(
            gapOffset, shift, gapEnd) &&
        gapEnd <= next->offset;
    reg.offset =
        usesGap ? gapOffset : next->offset;

    const auto shiftEnd =
        usesGap
        ? next
        : std::find_if(
              next,
              block->registers.end(),
              [](const regmap::Register&
                     current) {
                  return current.addressFixed;
              });
    if (!usesGap && shiftEnd == next) {
        statusBar()->showMessage(
            QStringLiteral(
                "Cannot insert before fixed Register %1 at Offset %2: no aligned 4-byte gap exists. Make its address movable or free an address range.")
                .arg(
                    fromUtf8(next->name),
                    hex(next->offset)),
            9000);
        return;
    }
    if (!usesGap &&
        std::ranges::any_of(
            next, shiftEnd,
            [shift](
                const regmap::Register&
                    current) {
                return current.offset >
                    std::numeric_limits<
                        std::uint64_t>::max() -
                        shift;
            })) {
        statusBar()->showMessage(
            QStringLiteral(
                "Cannot insert: a movable following Register offset would overflow"),
            7000);
        return;
    }

    regmap::Workspace candidate = *workspace;
    if (auto* targetBlock =
            regmap::findRegisterBlock(candidate, blockId)) {
        const auto insertion =
            std::ranges::find(
                targetBlock->registers, nextId,
                &regmap::Register::id);
        if (insertion != targetBlock->registers.end()) {
            if (!usesGap) {
                const auto fixed =
                    std::find_if(
                        insertion,
                        targetBlock->registers.end(),
                        [](const regmap::Register&
                               current) {
                            return current.addressFixed;
                        });
                for (auto current = insertion;
                     current != fixed; ++current) {
                    current->offset += shift;
                }
            }
            targetBlock->registers.insert(insertion, reg);
        }
    }
    if (!addressEditDoesNotWorsen(*workspace, candidate, blockId)) {
        statusBar()->showMessage(
            QStringLiteral(
                "Cannot insert a 32-bit Register at Offset %1: the available gap or movable Register shift would overlap a fixed address, exceed Block Size, or exceed the Page range. No address was changed.")
                .arg(hex(reg.offset)),
            9000);
        return;
    }

    const std::string newId = reg.id;
    const std::uint64_t addedOffset = reg.offset;
    const std::size_t shiftedCount =
        usesGap
        ? 0
        : static_cast<std::size_t>(
              std::distance(next, shiftEnd));
    if (controller_.editWorkspace(
            usesGap
                ? QStringLiteral(
                      "Insert register in address gap")
                : QStringLiteral(
                      "Insert register and shift movable following offsets"),
            [blockId, nextId, shift,
             usesGap,
             reg = std::move(reg)](
                regmap::Workspace&
                    candidate) mutable {
                auto* targetBlock = regmap::findRegisterBlock(candidate, blockId);
                if (targetBlock == nullptr) {
                    return;
                }
                const auto insertion =
                    std::ranges::find(targetBlock->registers, nextId, &regmap::Register::id);
                if (insertion == targetBlock->registers.end()) {
                    return;
                }
                if (!usesGap) {
                    const auto fixed =
                        std::find_if(
                            insertion,
                            targetBlock->registers.end(),
                            [](const regmap::Register&
                                   current) {
                                return current.addressFixed;
                            });
                    for (auto current =
                             insertion;
                         current != fixed;
                         ++current) {
                        current->offset +=
                            shift;
                    }
                }
                targetBlock->registers.insert(insertion, std::move(reg));
            })) {
        selectedAddressId_ = addressId;
        selectedBlockId_ = blockId;
        selectedRegisterId_ = newId;
        selectedFieldId_.clear();
        openFieldsRegisterId_.clear();
        refreshProject();
        selectRegister(newId);
        statusBar()->showMessage(
            usesGap
                ? QStringLiteral(
                      "Inserted Register at Offset %1 in the available gap; fixed addresses were preserved; Ctrl+Z to restore")
                      .arg(hex(addedOffset))
                : QStringLiteral(
                      "Inserted Register at Offset %1 and shifted %2; fixed addresses were preserved; Ctrl+Z to restore")
                      .arg(hex(addedOffset))
                      .arg(quantityLabel(
                          shiftedCount,
                          QStringLiteral("movable following Register"),
                          QStringLiteral("movable following Registers"))),
            7000);
        beginRegisterRename(newId);
    }
}

void MainWindow::addField()
{
    if (tableInteractionBlocked_ ||
        auxiliaryNavigationBlocked_ ||
        !commitActiveEditor()) {
        return;
    }
    const auto* workspace = controller_.workspace();
    const auto* reg =
        workspace == nullptr ? nullptr : regmap::findRegister(*workspace, selectedRegisterId_);
    if (workspace == nullptr || reg == nullptr) {
        statusBar()->showMessage(QStringLiteral("Select a register first"), 5000);
        return;
    }
    if (reg->reserved) {
        statusBar()->showMessage(QStringLiteral("Reserved registers cannot contain fields"), 5000);
        return;
    }
    std::vector<bool> used(reg->width, false);
    for (const auto& field : reg->fields) {
        if (field.msb < reg->width && field.lsb <= field.msb) {
            for (std::uint32_t bit = field.lsb; bit <= field.msb; ++bit) {
                used[bit] = true;
            }
        }
    }
    const auto freeBit = std::ranges::find(used, false);
    if (freeBit == used.end()) {
        statusBar()->showMessage(QStringLiteral("The selected register has no free bit"), 5000);
        return;
    }

    regmap::Field field = makeDefaultRegisterField(
        *workspace, *reg, static_cast<std::uint32_t>(std::distance(used.begin(), freeBit)));
    const std::string newId = field.id;
    const std::string newName = field.name;
    const std::uint32_t newBit = field.lsb;
    const std::string registerId = reg->id;
    if (controller_.editWorkspace(
            QStringLiteral("Add field"),
            [registerId, field = std::move(field)](regmap::Workspace& candidate) mutable {
                if (auto* target = regmap::findRegister(candidate, registerId)) {
                    target->type = regmap::FieldType::structure;
                    target->minimumValue.reset();
                    target->maximumValue.reset();
                    target->enumValues.clear();
                    target->fields.push_back(std::move(field));
                }
            })) {
        selectedFieldId_ = newId;
        refreshProject();
        selectRegister(registerId);
        selectField(newId);
        statusBar()->showMessage(
            QStringLiteral(
                "Added Field %1 at bit %2; Ctrl+Z to restore")
                .arg(
                    fromUtf8(newName))
                .arg(newBit),
            5000);
        beginFieldRename(newId);
    }
}

void MainWindow::addSubfield()
{
    const auto* workspace = controller_.workspace();
    const auto* reg = workspace == nullptr ? nullptr : findRegister(selectedRegisterId_);
    const auto* parent =
        workspace == nullptr ? nullptr : regmap::findField(*workspace, selectedFieldId_);
    if (workspace == nullptr || reg == nullptr || parent == nullptr ||
        parent->type != regmap::FieldType::structure) {
        statusBar()->showMessage(QStringLiteral("Select a field/compound field first"), 5000);
        return;
    }
    if (parent->width() > std::numeric_limits<std::size_t>::max()) {
        statusBar()->showMessage(QStringLiteral("Compound field width is too large"), 5000);
        return;
    }
    std::vector<bool> used(static_cast<std::size_t>(parent->width()), false);
    for (const auto& member : parent->members) {
        if (member.msb < used.size() && member.lsb <= member.msb) {
            for (std::uint32_t bit = member.lsb; bit <= member.msb; ++bit) {
                used[bit] = true;
            }
        }
    }
    const auto freeBit = std::ranges::find(used, false);
    if (freeBit == used.end()) {
        statusBar()->showMessage(QStringLiteral("The compound field has no free bit"), 5000);
        return;
    }

    regmap::Field member;
    member.id = regmap::makeStableObjectId(*workspace, "field");
    member.name = uniqueDefaultName(parent->members, "NEW_MEMBER");
    member.msb = member.lsb = static_cast<std::uint32_t>(std::distance(used.begin(), freeBit));
    member.type = regmap::FieldType::bits;
    member.softwareAccess = reg->access;
    member.hardwareAccess = regmap::AccessMode::none;
    member.writeSideEffect = (reg->access == regmap::AccessMode::writeOnly ||
                              reg->access == regmap::AccessMode::readWrite)
                                 ? regmap::WriteSideEffect::write
                                 : regmap::WriteSideEffect::none;
    const std::string newId = member.id;
    const std::string newName = member.name;
    const std::uint32_t newBit = member.lsb;
    const std::string parentId = parent->id;
    const std::string registerId = reg->id;
    if (controller_.editWorkspace(
            QStringLiteral("Add member field"), [parentId, registerId, member = std::move(member)](
                                                    regmap::Workspace& candidate) mutable {
                if (auto* target = regmap::findField(candidate, parentId)) {
                    target->members.push_back(std::move(member));
                    if (auto* owner = regmap::findRegister(candidate, registerId)) {
                        refreshRegisterFieldResets(*owner);
                    }
                }
            })) {
        selectedFieldId_ = newId;
        refreshProject();
        selectRegister(registerId);
        selectField(newId);
        statusBar()->showMessage(
            QStringLiteral(
                "Added Member Field %1 at bit %2; Ctrl+Z to restore")
                .arg(
                    fromUtf8(newName))
                .arg(newBit),
            5000);
        beginFieldRename(newId);
    }
}

void MainWindow::addEnumValue()
{
    if (tableInteractionBlocked_ ||
        auxiliaryNavigationBlocked_ ||
        !commitActiveEditor()) {
        return;
    }
    const auto* workspace = controller_.workspace();
    const auto* reg =
        workspace == nullptr ? nullptr : regmap::findRegister(*workspace, selectedRegisterId_);
    const auto* field = workspace == nullptr || selectedFieldId_.empty()
                            ? nullptr
                            : regmap::findField(*workspace, selectedFieldId_);
    if (workspace == nullptr || (field == nullptr && reg == nullptr)) {
        statusBar()->showMessage(QStringLiteral("Select a register or field first"), 5000);
        return;
    }

    const std::size_t structuredChildCount =
        field != nullptr
            ? fieldTreeSize(field->members)
            : fieldTreeSize(reg->fields);
    const bool structuredOwner =
        field != nullptr
            ? field->type == regmap::FieldType::structure
            : reg->type == regmap::FieldType::structure;
    if (structuredOwner) {
        const QString childLabel =
            field != nullptr
                ? (structuredChildCount == 1
                       ? QStringLiteral("1 Member Field")
                       : QStringLiteral("%1 Member Fields")
                             .arg(structuredChildCount))
                : (structuredChildCount == 1
                       ? QStringLiteral("1 Field")
                       : QStringLiteral("%1 Fields/Members")
                             .arg(structuredChildCount));
        statusBar()->showMessage(
            QStringLiteral(
                "Change Type to enum first to review removal of %1")
                .arg(childLabel),
            6000);
        return;
    }
    const bool reservedOwner =
        field != nullptr
            ? field->type == regmap::FieldType::reserved
            : reg->reserved || reg->type == regmap::FieldType::reserved;
    if (reservedOwner) {
        statusBar()->showMessage(
            QStringLiteral(
                "Change Type from reserved before adding Enum values"),
            6000);
        return;
    }

    const regmap::FieldType ownerType =
        field != nullptr ? field->type : reg->type;
    const bool changesType =
        ownerType != regmap::FieldType::enumeration &&
        ownerType != regmap::FieldType::boolean;
    const bool hasRange =
        field != nullptr
            ? field->minimumValue.has_value() ||
                  field->maximumValue.has_value()
            : reg->minimumValue.has_value() ||
                  reg->maximumValue.has_value();
    if (changesType && hasRange) {
        statusBar()->showMessage(
            QStringLiteral(
                "Change Type to enum first to review removal of the existing Range"),
            6000);
        return;
    }

    const auto& currentValues = field != nullptr ? field->enumValues : reg->enumValues;
    const bool materializesImplicitBoolean =
        ownerType == regmap::FieldType::boolean &&
        currentValues.empty();
    std::vector<regmap::EnumValue> addedValues;
    if (materializesImplicitBoolean) {
        std::set<regmap::ObjectId, std::less<>>
            generatedIds;
        regmap::EnumValue falseValue;
        falseValue.id = copiedObjectId(
            *workspace, "enum",
            generatedIds);
        falseValue.name = "FALSE";
        falseValue.value =
            regmap::UnsignedValue(0);
        addedValues.push_back(
            std::move(falseValue));

        regmap::EnumValue trueValue;
        trueValue.id = copiedObjectId(
            *workspace, "enum",
            generatedIds);
        trueValue.name = "TRUE";
        trueValue.value =
            regmap::UnsignedValue(1);
        addedValues.push_back(
            std::move(trueValue));
    } else if (currentValues.empty()) {
        addedValues =
            field != nullptr
                ? makeDefaultEnumValues(
                      *workspace, {effectiveFieldReset(*field, reg)})
                : makeDefaultEnumValues(
                      *workspace, {reg->initialValue, reg->resetValue});
    } else {
        const std::uint64_t width = field != nullptr ? field->width() : reg->width;
        std::uint64_t value = 0;
        while (std::ranges::any_of(
            currentValues, [&](const regmap::EnumValue& item) {
                return item.value == regmap::UnsignedValue(value);
            })) {
            ++value;
        }
        if (!regmap::UnsignedValue(value).fitsInBits(width)) {
            statusBar()->showMessage(
                QStringLiteral("No unused enum value fits in this object"), 5000);
            return;
        }
        regmap::EnumValue enumValue;
        enumValue.id = regmap::makeStableObjectId(*workspace, "enum");
        enumValue.name = uniqueDefaultName(currentValues, "NEW_VALUE");
        enumValue.value = regmap::UnsignedValue(value);
        addedValues.push_back(std::move(enumValue));
    }
    const std::string newId = addedValues.front().id;
    const std::size_t addedCount =
        addedValues.size();
    const std::string addedName =
        addedValues.front().name;
    const std::string addedValue =
        addedValues.front()
            .value.toHexString();
    const std::string ownerId = field != nullptr ? field->id : reg->id;
    const bool fieldOwner = field != nullptr;
    if (controller_.editWorkspace(
            QStringLiteral("Add enum value"),
            [ownerId, fieldOwner,
             addedValues = std::move(addedValues)](
                regmap::Workspace& candidate) mutable {
                if (fieldOwner) {
                    if (auto* target = regmap::findField(candidate, ownerId)) {
                        if (target->type != regmap::FieldType::boolean) {
                            target->type = regmap::FieldType::enumeration;
                        }
                        target->minimumValue.reset();
                        target->maximumValue.reset();
                        target->enumValues.insert(
                            target->enumValues.end(),
                            std::make_move_iterator(addedValues.begin()),
                            std::make_move_iterator(addedValues.end()));
                    }
                } else if (auto* target = regmap::findRegister(candidate, ownerId)) {
                    if (target->type != regmap::FieldType::boolean) {
                        target->type = regmap::FieldType::enumeration;
                    }
                    target->minimumValue.reset();
                    target->maximumValue.reset();
                    target->enumValues.insert(
                        target->enumValues.end(),
                        std::make_move_iterator(addedValues.begin()),
                        std::make_move_iterator(addedValues.end()));
                }
            })) {
        if (!fieldOwner) {
            openFieldsRegisterId_ = ownerId;
        }
        refreshProject();
        const auto* selectedRegister = findRegister(selectedRegisterId_);
        const auto* selectedField = selectedRegister == nullptr || selectedFieldId_.empty()
                                        ? nullptr
                                        : findField(*selectedRegister, selectedFieldId_);
        populateEnumValues(selectedRegister, selectedField);
        statusBar()->showMessage(
            materializesImplicitBoolean
                ? QStringLiteral(
                      "Implicit Bool values are now editable: FALSE = 0 and TRUE = 1; Ctrl+Z to restore")
                : (addedCount == 1
                ? QStringLiteral(
                      "Added Enum value %1 = %2; Ctrl+Z to restore")
                      .arg(
                          fromUtf8(addedName),
                          fromUtf8(addedValue))
                : QStringLiteral(
                      "Added %1 Enum values for the current Initial and Reset values; Ctrl+Z to restore")
                      .arg(
                          addedCount)),
            6000);
        if (materializesImplicitBoolean) {
            for (int row = 0;
                 row < enumModel_->rowCount();
                 ++row) {
                const QModelIndex index =
                    enumModel_->index(
                        row,
                        enumNameColumn);
                if (index.data(
                        objectIdRole)
                        .toString()
                        .toUtf8()
                        .toStdString() !=
                    newId) {
                    continue;
                }
                enumView_->selectionModel()
                    ->select(
                        index,
                        QItemSelectionModel::
                            ClearAndSelect);
                enumView_->setCurrentIndex(
                    index);
                enumView_->scrollTo(
                    index);
                WorkbenchControls::focusWhenVisible(enumView_,
                    Qt::OtherFocusReason);
                break;
            }
        } else {
            beginEnumRename(
                newId,
                ownerId,
                fieldOwner);
        }
    }
}
void MainWindow::restoreTagFilterEditor()
{
    if (tagFilter_ == nullptr) {
        return;
    }
    if (tagFilterCompleter_ != nullptr &&
        tagFilterCompleter_->popup() !=
            nullptr) {
        tagFilterCompleter_->popup()
            ->hide();
    }
    const int selectedIndex =
        selectedTagFilter_.empty()
        ? 0
        : tagFilter_->findText(
              fromUtf8(
                  selectedTagFilter_),
              Qt::MatchFixedString |
                  Qt::MatchCaseSensitive);
    const QSignalBlocker comboBlocker(
        tagFilter_);
    tagFilter_->setCurrentIndex(
        selectedIndex >= 0
        ? selectedIndex
        : 0);
    if (auto* editor =
            tagFilter_->lineEdit()) {
        const QSignalBlocker editorBlocker(
            editor);
        editor->setText(
            selectedTagFilter_.empty()
            ? QStringLiteral(
                  "All tags")
            : fromUtf8(
                  selectedTagFilter_));
        editor->setModified(false);
    }
}

void MainWindow::commitTagFilterEditor()
{
    if (tagFilter_ == nullptr ||
        tagFilter_->lineEdit() ==
            nullptr) {
        return;
    }
    const QString entered =
        tagFilter_->lineEdit()
            ->text()
            .trimmed();
    int exactIndex = -1;
    for (int index = 0;
         index < tagFilter_->count();
         ++index) {
        if (tagFilter_->itemText(index)
                .compare(
                    entered,
                    Qt::CaseInsensitive) ==
            0) {
            exactIndex = index;
            break;
        }
    }
    if (tagFilterCompleter_ != nullptr &&
        tagFilterCompleter_->popup() !=
            nullptr) {
        tagFilterCompleter_->popup()
            ->hide();
    }
    if (exactIndex < 0) {
        const QString rejected =
            entered.isEmpty()
            ? QStringLiteral(
                  "empty text")
            : QStringLiteral(
                  "\"%1\"")
                  .arg(entered);
        restoreTagFilterEditor();
        statusBar()->showMessage(
            QStringLiteral(
                "No exact Tag matches %1 · filter unchanged")
                .arg(rejected),
            5000);
        return;
    }
    const std::string candidate =
        exactIndex == 0
        ? std::string{}
        : tagFilter_->itemText(
              exactIndex)
              .toUtf8()
              .toStdString();
    if (candidate ==
        selectedTagFilter_) {
        restoreTagFilterEditor();
        return;
    }
    if (tagFilter_->currentIndex() ==
        exactIndex) {
        applyTagFilterSelection(
            exactIndex);
    } else {
        tagFilter_->setCurrentIndex(
            exactIndex);
    }
}

void MainWindow::applyTagFilterSelection(
    int index)
{
    if (refreshing_ ||
        tagFilter_ == nullptr ||
        index < 0 ||
        index >= tagFilter_->count()) {
        return;
    }
    if (auxiliaryNavigationBlocked_ ||
        !commitActiveEditor()) {
        restoreTagFilterEditor();
        return;
    }
    const bool clearingFilter =
        index == 0;
    selectedTagFilter_ =
        clearingFilter
        ? std::string{}
        : tagFilter_->itemText(index)
              .toUtf8()
              .toStdString();
    if (clearTagFilterAction_) clearTagFilterAction_->setVisible(!clearingFilter);
    if (clearingFilter) {
        updateTagFilter();
    } else {
        restoreTagFilterEditor();
    }
    populateRegisters();
    statusBar()->showMessage(clearingFilter ? QStringLiteral("Tag filter cleared")
                                            : QStringLiteral("Filtered by Tag \"%1\"").arg(fromUtf8(selectedTagFilter_)),
                             3500);
}

void MainWindow::updateTagFilter()
{
    std::set<std::string, std::less<>> tags;
    if (const auto* workspace = controller_.workspace()) {
        for (const auto& space : workspace->addressSpaces) {
            for (const auto& block : space.blocks) {
                for (const auto& reg : block.registers) {
                    tags.insert(reg.tags.begin(), reg.tags.end());
                }
            }
        }
    }
    const bool activeFilterHasMatches =
        selectedTagFilter_.empty() ||
        tags.contains(selectedTagFilter_);
    if (!selectedTagFilter_.empty()) {
        tags.insert(selectedTagFilter_);
    }
    const QSignalBlocker blocker(tagFilter_);
    tagFilter_->clear();
    tagFilter_->addItem(QStringLiteral("All tags"));
    int selectedIndex = 0;
    for (const auto& tag : tags) {
        tagFilter_->addItem(fromUtf8(tag));
        if (tag == selectedTagFilter_) {
            selectedIndex = tagFilter_->count() - 1;
        }
    }
    tagFilter_->setCurrentIndex(selectedIndex);
    if (clearTagFilterAction_) clearTagFilterAction_->setVisible(!selectedTagFilter_.empty());
    if (selectedTagFilter_.empty()) {
        tagFilter_->setToolTip(
            QStringLiteral(
                "Show all Registers. Type to search existing Tags. Press Enter or click an exact candidate to filter; Escape keeps All tags."));
    } else if (activeFilterHasMatches) {
        tagFilter_->setToolTip(
            QStringLiteral("Showing Registers tagged \"%1\". Type to search another Tag; Escape keeps this filter.")
                .arg(fromUtf8(selectedTagFilter_)));
    } else {
        tagFilter_->setToolTip(
            QStringLiteral(
                "No Registers currently use Tag \"%1\". The filter is kept "
                "so Undo or a new Register can restore a match; choose All "
                "tags to clear it.")
                .arg(fromUtf8(selectedTagFilter_)));
    }
}

void MainWindow::updateRowSelectionPresentation()
{
    const auto update = [](
                            QTableView* view,
                            QLabel* label,
                            const QString& singular,
                            const QString& plural) {
        if (view == nullptr || label == nullptr ||
            view->model() == nullptr ||
            view->selectionModel() == nullptr) {
            return;
        }
        int selectedRows = 0;
        for (const int row :
             regmap::ui::fullySelectedRows(view)) {
            const QModelIndex identity =
                view->model()->index(row, 0);
            if (identity.data(addRowRole).toBool()) {
                continue;
            }
            ++selectedRows;
        }
        label->setVisible(selectedRows > 0);
        label->setText(
            selectedRows == 1
                ? QStringLiteral("1 %1 selected").arg(singular)
                : QStringLiteral("%1 %2 selected")
                      .arg(selectedRows)
                      .arg(plural));
        label->setToolTip(
            QStringLiteral(
                "Complete-row selection. Batch edit, full-object copy, delete, and reorder use these rows. Ordinary copy and paste continue to use selected cells."));
    };
    update(
        fieldView_,
        fieldSelectionLabel_,
        QStringLiteral("Field"),
        QStringLiteral("Fields"));
    updateSelectedFieldSummary();
}

void MainWindow::showInlineFailure(
    const QString& message)
{
    if (message.isEmpty()) {
        return;
    }
    QWidget* focus =
        QApplication::focusWidget();
    const bool fieldContext =
        fieldPanel_ != nullptr &&
        WorkbenchControls::panelRequestedVisible(fieldPanel_) &&
        (focusBelongsToWidgetOutsidePopup(
             focus, fieldPanel_) ||
         lastCommandView_ == fieldView_ ||
         focus == bitfieldView_);
    QWidget* bar =
        fieldContext
            ? fieldFeedbackBar_
            : registerFeedbackBar_;
    QLabel* label =
        fieldContext
            ? fieldFeedbackLabel_
            : registerFeedbackLabel_;
    if (bar == nullptr || label == nullptr) {
        return;
    }
    label->setText(message);
    label->setAccessibleName(
        QStringLiteral("Operation failed: %1")
            .arg(message));
    bar->setVisible(true);
    bar->raise();
}

void MainWindow::clearInlineFailure()
{
    if (registerFeedbackBar_ != nullptr) {
        registerFeedbackBar_->setVisible(false);
    }
    if (fieldFeedbackBar_ != nullptr) {
        fieldFeedbackBar_->setVisible(false);
    }
}

void MainWindow::editRegisterTags(const QModelIndex& index)
{
    const auto* workspace = controller_.workspace();
    if (workspace == nullptr || !index.isValid()) {
        return;
    }
    const std::string registerId = registerModel_->index(index.row(), registerNameColumn)
                                       .data(objectIdRole)
                                       .toString()
                                       .toUtf8()
                                       .toStdString();
    const auto* reg = findRegister(registerId);
    if (reg == nullptr) {
        return;
    }

    QStringList available;
    const auto appendUnique = [&available](const std::string& value) {
        const QString candidate = fromUtf8(value);
        if (std::ranges::none_of(available, [&](const QString& current) {
                return current.compare(candidate, Qt::CaseInsensitive) == 0;
            })) {
            available.push_back(candidate);
        }
    };
    for (const auto& space : workspace->addressSpaces) {
        for (const auto& block : space.blocks) {
            for (const auto& current : block.registers) {
                for (const auto& tag : current.tags) {
                    appendUnique(tag);
                }
            }
        }
    }
    for (const auto& tag : reg->tags) {
        appendUnique(tag);
    }
    available.sort(Qt::CaseInsensitive);

    const auto tagUndoGroup = controller_.beginUndoGroup(
        QStringLiteral("Edit tags for %1").arg(fromUtf8(reg->name)));
    const std::filesystem::path
        tagSessionManifest =
            controller_.manifestPath();
    const QString registerName =
        fromUtf8(reg->name);
    auto* popup = createAnchoredPopup(registerView_, index, QStringLiteral("tagPopup"), 300, 270);
    const QPointer<QFrame>
        guardedPopup(popup);
    connect(
        popup,
        &QObject::destroyed,
        this,
        [this, tagUndoGroup,
         tagSessionManifest,
         registerId,
         registerName] {
            if (controller_.manifestPath() !=
                    tagSessionManifest ||
                controller_.workspace() ==
                    nullptr ||
                regmap::findRegister(
                    *controller_.workspace(),
                    registerId) ==
                    nullptr) {
                return;
            }
            if (controller_.endUndoGroup(tagUndoGroup)) {
                statusBar()->showMessage(
                    QStringLiteral(
                        "Updated Tags for %1 · Ctrl+Z restores the complete Tag edit")
                        .arg(
                            registerName),
                    5000);
            }
        });
    auto* layout = new QVBoxLayout(popup);
    layout->setContentsMargins(7, 7, 7, 7);
    layout->setSpacing(6);
    auto* inputRow = new QHBoxLayout;
    inputRow->setContentsMargins(0, 0, 0, 0);
    auto* search = WorkbenchControls::lineEdit(popup);
    search->setObjectName(QStringLiteral("tagSearch"));
    search->setPlaceholderText(QStringLiteral("Filter or enter a tag"));
    search->setToolTip(
        QStringLiteral(
            "Type to filter. Enter selects an exact or sole visible match; "
            "when no tag matches, Enter creates the typed tag. Use + to "
            "create explicitly."));
    auto* add = WorkbenchControls::toolButton(popup);
    add->setObjectName(QStringLiteral("addTagButton"));
    add->setText(QStringLiteral("+"));
    add->setToolTip(QStringLiteral("Create and select this tag"));
    add->setFixedWidth(34);
    add->setEnabled(false);
    inputRow->addWidget(search, 1);
    inputRow->addWidget(add);
    layout->addLayout(inputRow);

    auto* list = WorkbenchControls::listWidget(popup);
    WorkbenchControls::styleScrollArea(list);
    constexpr int selectedRole = Qt::UserRole;
    list->setObjectName(QStringLiteral("tagOptions"));
    list->setSelectionMode(QAbstractItemView::MultiSelection);
    list->setMouseTracking(true);
    for (const QString& value : available) {
        auto* current = new QListWidgetItem(value, list);
        current->setFlags(current->flags() & ~Qt::ItemIsUserCheckable);
        const bool selected = std::ranges::any_of(reg->tags, [&](const std::string& tag) {
            return fromUtf8(tag).compare(value, Qt::CaseInsensitive) == 0;
        });
        current->setData(selectedRole, selected);
        current->setSelected(selected);
    }
    layout->addWidget(list, 1);

    const auto containsTag = [list](const QString& value) {
        for (int itemIndex = 0; itemIndex < list->count(); ++itemIndex) {
            if (list->item(itemIndex)->text().compare(value, Qt::CaseInsensitive) == 0) {
                return true;
            }
        }
        return false;
    };
    const auto commit =
        [this, guardedPopup, list,
         registerId, tagUndoGroup] {
        std::vector<std::string> tags;
        for (int itemIndex = 0; itemIndex < list->count(); ++itemIndex) {
            if (list->item(itemIndex)->data(selectedRole).toBool()) {
                tags.push_back(list->item(itemIndex)->text().trimmed().toUtf8().toStdString());
            }
        }
        std::ranges::sort(tags);
        tags.erase(std::unique(tags.begin(), tags.end()), tags.end());
        selectedRegisterId_ = registerId;
        const bool changed = controller_.editWorkspace(
            QStringLiteral("Edit register tags"),
            [registerId, tags = std::move(tags)](regmap::Workspace& candidate) {
                if (auto* target = regmap::findRegister(candidate, registerId)) {
                    target->tags = tags;
                }
            }, tagUndoGroup);
        if (!changed || selectedTagFilter_.empty()) {
            return;
        }
        const auto* updated = findRegister(registerId);
        if (updated == nullptr ||
            std::ranges::find(updated->tags, selectedTagFilter_) ==
                updated->tags.end()) {
            if (guardedPopup !=
                nullptr) {
                guardedPopup->close();
            }
        }
    };
    const auto updateFilter = [list, add, containsTag](const QString& text) {
        const QString filter = text.trimmed();
        const bool containsSeparator = filter.contains(',');
        const bool duplicate = !filter.isEmpty() && containsTag(filter);
        for (int itemIndex = 0; itemIndex < list->count(); ++itemIndex) {
            list->item(itemIndex)->setHidden(
                !filter.isEmpty() &&
                !list->item(itemIndex)->text().contains(filter, Qt::CaseInsensitive));
        }
        add->setEnabled(!filter.isEmpty() && !containsSeparator && !duplicate);
        if (containsSeparator) {
            add->setToolTip(QStringLiteral("Tag names cannot contain commas; commas separate tags"));
        } else if (duplicate) {
            add->setToolTip(
                QStringLiteral("Press Enter to select or clear this existing tag"));
        } else {
            add->setToolTip(
                QStringLiteral("Create and select the typed tag explicitly"));
        }
    };
    connect(search, &QLineEdit::textChanged, popup, updateFilter);
    const auto toggleTag = [list, commit](QListWidgetItem* current) {
        current->setData(selectedRole, !current->data(selectedRole).toBool());
        for (int itemIndex = 0; itemIndex < list->count(); ++itemIndex) {
            list->item(itemIndex)->setSelected(
                list->item(itemIndex)->data(selectedRole).toBool());
        }
        commit();
    };
    connect(list, &QListWidget::itemClicked, popup, toggleTag);
    connect(list, &QListWidget::itemActivated, popup, toggleTag);
    connect(add, &QToolButton::clicked, popup, [=] {
        const QString candidate = search->text().trimmed();
        if (candidate.isEmpty() || candidate.contains(',') ||
            containsTag(candidate)) {
            return;
        }
        auto* current = new QListWidgetItem(candidate, list);
        current->setFlags(current->flags() & ~Qt::ItemIsUserCheckable);
        current->setData(selectedRole, true);
        current->setSelected(true);
        list->sortItems(Qt::AscendingOrder);
        search->clear();
        commit();
    });
    connect(search, &QLineEdit::returnPressed, popup,
            [this, search, add, list, toggleTag] {
                const QString candidate = search->text().trimmed();
                if (candidate.isEmpty()) {
                    return;
                }
                if (candidate.contains(',')) {
                    statusBar()->showMessage(
                        QStringLiteral("Tag was not created: commas separate tags"), 5000);
                    return;
                }
                for (int itemIndex = 0; itemIndex < list->count(); ++itemIndex) {
                    auto* current = list->item(itemIndex);
                    if (current->text().compare(candidate, Qt::CaseInsensitive) == 0) {
                        toggleTag(current);
                        return;
                    }
                }
                QListWidgetItem* soleVisible = nullptr;
                for (int itemIndex = 0; itemIndex < list->count(); ++itemIndex) {
                    auto* current = list->item(itemIndex);
                    if (current->isHidden()) {
                        continue;
                    }
                    if (soleVisible != nullptr) {
                        soleVisible = nullptr;
                        break;
                    }
                    soleVisible = current;
                }
                if (soleVisible != nullptr) {
                    toggleTag(soleVisible);
                    return;
                }
                if (add->isEnabled()) {
                    add->click();
                }
            });

    installProjectDropRouting(
        popup);
    popup->show();
    search->setFocus();
}

void MainWindow::editRegisterAccess(const QModelIndex& index)
{
    if (!index.isValid()) {
        return;
    }
    const std::string registerId = registerModel_->index(index.row(), registerNameColumn)
                                       .data(objectIdRole)
                                       .toString()
                                       .toUtf8()
                                       .toStdString();
    const auto* reg = findRegister(registerId);
    if (reg == nullptr) {
        return;
    }

    auto* popup =
        createAnchoredPopup(registerView_, index, QStringLiteral("accessPopup"), 150, 158);
    const QPointer<QFrame>
        guardedPopup(popup);
    auto* layout = new QVBoxLayout(popup);
    layout->setContentsMargins(6, 6, 6, 6);
    auto* list = WorkbenchControls::listWidget(popup);
    WorkbenchControls::styleScrollArea(list);
    list->setObjectName(QStringLiteral("accessOptions"));
    list->setSelectionMode(QAbstractItemView::SingleSelection);
    list->setMouseTracking(true);
    const QString currentAccess = accessText(reg->access).toUpper();
    for (const QString& value : {QStringLiteral("NONE"), QStringLiteral("RO"), QStringLiteral("WO"),
                                 QStringLiteral("RW")}) {
        auto* current = new QListWidgetItem(value, list);
        current->setFlags(current->flags() & ~Qt::ItemIsUserCheckable);
        if (value == currentAccess) {
            list->setCurrentItem(current);
        }
    }
    layout->addWidget(list);
    const auto chooseAccess =
        [this, guardedPopup,
         registerId](
            QListWidgetItem* current) {
            selectedRegisterId_ = registerId;
            applyPropertyEdit(registerId, "access", current->text().toLower());
            if (guardedPopup !=
                nullptr) {
                guardedPopup->close();
            }
        };
    connect(list, &QListWidget::itemClicked, popup, chooseAccess);
    connect(list, &QListWidget::itemActivated, popup, chooseAccess);
    installProjectDropRouting(
        popup);
    popup->show();
    list->setFocus();
}

void MainWindow::addObjectContextActions(QMenu& menu, const std::string& id, const regmap::SourceLocation& source)
{
    setCurrentSource(source);
    if (openSourceAction_->isEnabled()) menu.addAction(openSourceAction_);
    auto* references = menu.addAction(QStringLiteral("Check References"));
    references->setObjectName(QStringLiteral("checkReferencesAction"));
    connect(references, &QAction::triggered, this, [this, id] { showReferenceChecks(id); });
    menu.addSeparator();
}

void MainWindow::showHierarchyContextMenu(const QPoint& position)
{
    if (hierarchyInteractionBlocked_ ||
        tableInteractionBlocked_ ||
        auxiliaryNavigationBlocked_ ||
        !commitActiveEditor()) {
        return;
    }
    const auto* workspace = controller_.workspace();
    if (workspace == nullptr) {
        return;
    }

    if (QWidget* active = QApplication::activePopupWidget()) {
        active->close();
    }
    const QModelIndex index = hierarchyView_->indexAt(position);
    if (index.isValid()) {
        hierarchyView_->setCurrentIndex(index);
        hierarchyView_->setFocus(Qt::OtherFocusReason);
    }

    const std::string objectId =
        index.data(objectIdRole).toString().toUtf8().toStdString();
    const std::string addressId =
        index.data(addressIdRole).toString().toUtf8().toStdString();
    const std::string blockId =
        index.data(blockIdRole).toString().toUtf8().toStdString();
    const bool workspaceItem = index.isValid() && objectId == workspace->id;
    const bool pageItem = index.isValid() && !addressId.empty() && blockId.empty();
    const bool blockItem = index.isValid() && !blockId.empty();

    auto* menu = WorkbenchControls::menu(hierarchyView_);
    menu->setObjectName(QStringLiteral("hierarchyContextMenu"));
    menu->setAttribute(Qt::WA_DeleteOnClose);
    const auto action = [menu](const QString& text, const QString& objectName) {
        QAction* result = menu->addAction(text);
        result->setObjectName(objectName);
        return result;
    };

    QAction* newPage = nullptr;
    QAction* newBlock = nullptr;
    QAction* newRegister = nullptr;
    if (index.isValid()) {
        regmap::SourceLocation source;
        if (const auto* block = findBlock(blockId)) source = block->source;
        else if (const auto* page = findAddressSpace(addressId)) source = page->source;
        addObjectContextActions(*menu, objectId, source);
        if (workspaceItem && controller_.recoveryDraftAvailable())
            menu->addAction(recoveryDraftAction_);
    }
    if (!index.isValid() || workspaceItem) {
        newPage = action(QStringLiteral("New Page"), QStringLiteral("newPageContextAction"));
    } else if (pageItem) {
        newBlock = action(QStringLiteral("New Register Block"),
                          QStringLiteral("newBlockContextAction"));
    } else if (blockItem) {
        newRegister =
            action(QStringLiteral("New Register"), QStringLiteral("newRegisterContextAction"));
    }

    menu->addSeparator();
    QAction* copyObject = nullptr;
    if (pageItem || blockItem) {
        copyObject =
            action(
                pageItem
                    ? QStringLiteral(
                          "Copy Page")
                    : QStringLiteral(
                          "Copy Register Block"),
                QStringLiteral(
                    "copyHierarchyContextAction"));
        copyObject->setShortcut(
            QKeySequence::Copy);
        copyObject->setToolTip(
            QStringLiteral(
                "Copy the complete selected %1, including all contained objects")
                .arg(
                    pageItem
                    ? QStringLiteral(
                          "Page")
                    : QStringLiteral(
                          "Register Block")));
    }
    QAction* pasteObject =
        action(
            hierarchyClipboardValid_ &&
                    hierarchyClipboardKind_ ==
                        QByteArrayLiteral(
                            "page")
                ? QStringLiteral(
                      "Paste Page")
                : (hierarchyClipboardValid_ &&
                           hierarchyClipboardKind_ ==
                               QByteArrayLiteral(
                                   "block")
                       ? QStringLiteral(
                             "Paste Register Block")
                       : QStringLiteral(
                             "Paste Page / Block")),
            QStringLiteral(
                "pasteHierarchyContextAction"));
    pasteObject->setShortcut(
        QKeySequence::Paste);
    const HierarchyPasteDestination
        pasteDestination =
            hierarchyClipboardValid_
            ? hierarchyPasteDestination(
                  *workspace,
                  objectId,
                  hierarchyClipboardKind_)
            : HierarchyPasteDestination{};
    pasteObject->setEnabled(
        hierarchyClipboardValid_ &&
        pasteDestination.valid);
    pasteObject->setToolTip(
        !hierarchyClipboardPresent_
            ? QStringLiteral(
                  "Copy a Page or Register Block first")
        : !hierarchyClipboardValid_
            ? QStringLiteral(
                  "The clipboard contains invalid or incompatible Page / Block data")
        : !pasteDestination.valid
            ? (hierarchyClipboardKind_ ==
                       QByteArrayLiteral(
                           "block")
                   ? QStringLiteral(
                         "Select a destination Page or Register Block")
                   : QStringLiteral(
                         "Select the Workspace, a Page, or a Register Block"))
            : QStringLiteral(
                  "Paste %1 %2")
                  .arg(
                      hierarchyClipboardKind_ ==
                              QByteArrayLiteral(
                                  "page")
                          ? QStringLiteral(
                                "Page")
                          : QStringLiteral(
                                "Register Block"),
                      pasteDestination
                          .description));
    menu->setToolTipsVisible(
        true);

    QAction* rename = nullptr;
    QAction* remove = nullptr;
    QAction* favorite = nullptr;
    if (index.isValid()) {
        menu->addSeparator();
        rename = action(QStringLiteral("Rename"), QStringLiteral("renameContextAction"));
        rename->setShortcut(QKeySequence(Qt::Key_F2));
        if (pageItem || blockItem) {
            const bool alreadyFavorite =
                std::ranges::find(
                    favoriteObjectIds_,
                    objectId) !=
                favoriteObjectIds_.end();
            favorite = action(
                alreadyFavorite
                    ? QStringLiteral(
                          "Remove from Favorites")
                    : QStringLiteral(
                          "Add to Favorites"),
                QStringLiteral(
                    "toggleFavoriteContextAction"));
        }
        if (pageItem || blockItem) {
            remove = action(pageItem ? QStringLiteral("Delete Page")
                                     : QStringLiteral("Delete Register Block"),
                            QStringLiteral("deleteContextAction"));
            remove->setShortcut(QKeySequence::Delete);
        }
    }
    menu->addSeparator();
    QAction* expand =
        action(QStringLiteral("Expand All"), QStringLiteral("expandAllContextAction"));
    QAction* collapse =
        action(QStringLiteral("Collapse All"), QStringLiteral("collapseAllContextAction"));

    if (newPage != nullptr) {
        connect(newPage, &QAction::triggered, this, [this, menu] {
            menu->close();
            addAddressSpace();
        });
    }
    if (newBlock != nullptr) {
        connect(newBlock, &QAction::triggered, this, [this, menu, objectId] {
            menu->close();
            addBlock(objectId);
        });
    }
    if (newRegister != nullptr) {
        connect(newRegister, &QAction::triggered, this, [this, menu, objectId] {
            menu->close();
            addRegister(objectId);
        });
    }
    if (copyObject != nullptr) {
        connect(
            copyObject,
            &QAction::triggered,
            this,
            [this, menu] {
                menu->close();
                copyHierarchySelection();
            });
    }
    connect(
        pasteObject,
        &QAction::triggered,
        this,
        [this, menu] {
            menu->close();
            pasteHierarchySelection();
        });
    if (rename != nullptr) {
        connect(rename, &QAction::triggered, this, [this, menu, objectId] {
            menu->close();
            if (!navigateToObject(objectId)) {
                statusBar()->showMessage(
                    QStringLiteral("The target no longer exists; reopen the menu and try again"),
                    5000);
                return;
            }
            beginHierarchyRename(objectId);
        });
    }
    if (remove != nullptr) {
        connect(remove, &QAction::triggered, this, [this, menu, objectId] {
            menu->close();
            deleteObject(objectId);
        });
    }
    if (favorite != nullptr) {
        connect(
            favorite, &QAction::triggered,
            this,
            [this, menu, objectId] {
                menu->close();
                if (navigateToObject(objectId)) {
                    toggleFavoriteObject();
                }
            });
    }
    connect(expand, &QAction::triggered, this, [this, menu] {
        menu->close();
        hierarchyView_->expandAll();
    });
    connect(collapse, &QAction::triggered, this, [this, menu] {
        menu->close();
        hierarchyView_->collapseAll();
    });

    menu->popup(hierarchyView_->viewport()->mapToGlobal(position));
}

void MainWindow::openFieldsAt(const QModelIndex& index)
{
    if (!index.isValid() || !index.data(openFieldsRole).toBool()) {
        return;
    }
    const std::string registerId =
        registerModel_->index(index.row(), registerNameColumn)
            .data(objectIdRole)
            .toString()
            .toUtf8()
            .toStdString();
    openFieldsForRegister(
        registerId, true);
}

void MainWindow::openRegisterLocationAt(
    const QModelIndex& index)
{
    if (!index.isValid() ||
        index.column() !=
            registerLocationColumn ||
        tableInteractionBlocked_ ||
        auxiliaryNavigationBlocked_ ||
        !commitActiveEditor()) {
        return;
    }
    const QModelIndex name =
        registerModel_->index(
            index.row(),
            registerNameColumn);
    const std::string registerId =
        name.data(objectIdRole)
            .toString()
            .toUtf8()
            .toStdString();
    const auto* workspace =
        controller_.workspace();
    const auto* reg =
        workspace == nullptr
        ? nullptr
        : regmap::findRegister(
              *workspace,
              registerId);
    const auto* block =
        workspace == nullptr
        ? nullptr
        : registerBlockContaining(
              *workspace,
              registerId);
    if (reg == nullptr ||
        block == nullptr) {
        statusBar()->showMessage(
            QStringLiteral(
                "The Register location is no longer available; refresh the view and try again"),
            5000);
        return;
    }
    const QString registerName =
        fromUtf8(reg->name);
    const QString blockName =
        fromUtf8(block->name);
    if (!navigateToObject(registerId)) {
        statusBar()->showMessage(
            QStringLiteral(
                "The Register location is no longer available; refresh the view and try again"),
            5000);
        return;
    }
    registerView_->setFocus(
        Qt::OtherFocusReason);
    statusBar()->showMessage(
        QStringLiteral(
            "Opened Block %1 at Register %2")
            .arg(
                blockName,
                registerName),
        4000);
}

void MainWindow::openFieldsForRegister(
    const std::string& registerId,
    bool toggleIfOpen)
{
    const auto* reg = findRegister(registerId);
    if (reg == nullptr) {
        return;
    }
    const bool fieldDetails =
        !reg->reserved &&
        reg->type ==
            regmap::FieldType::structure;
    const bool enumDetails =
        !reg->reserved &&
        (reg->type ==
             regmap::FieldType::boolean ||
         reg->type ==
             regmap::FieldType::enumeration ||
         !reg->enumValues.empty());
    if (!fieldDetails && !enumDetails) {
        statusBar()->showMessage(
            QStringLiteral(
                "This Register has no Field or Enum details"),
            4000);
        return;
    }
    if (toggleIfOpen &&
        openFieldsRegisterId_ ==
            registerId &&
        WorkbenchControls::panelRequestedVisible(fieldPanel_)) {
        closeFields();
        return;
    }

    const std::string previousRegisterId = openFieldsRegisterId_;
    openFieldsRegisterId_ = registerId;
    selectedRegisterId_ = registerId;
    selectedFieldId_.clear();
    selectRegister(registerId);
    populateFields(reg);
    WorkbenchControls::setPanelVisible(fieldPanel_, true);
    if (previousRegisterId != registerId) {
        updateFieldsAction(previousRegisterId);
    }
    updateFieldsAction(registerId);
    if (fieldDetails &&
        fieldModel_->rowCount() > 0) {
        const QModelIndex first = fieldModel_->index(0, fieldNameColumn);
        fieldView_->setCurrentIndex(first);
        fieldView_->scrollTo(first);
        WorkbenchControls::focusWhenVisible(fieldView_,
            Qt::OtherFocusReason);
    } else if (
        enumDetails &&
        enumModel_->rowCount() > 0) {
        const QModelIndex first =
            enumModel_->index(
                0, enumNameColumn);
        enumView_->setCurrentIndex(first);
        enumView_->scrollTo(first);
        WorkbenchControls::focusWhenVisible(enumView_,
            Qt::OtherFocusReason);
    }
    fieldEditContextActive_ =
        fieldDetails;
    statusBar()->showMessage(
        QStringLiteral("Opened %1 details for %2")
            .arg(
                fieldDetails
                ? QStringLiteral("Field")
                : QStringLiteral("Enum"),
                fromUtf8(reg->name)),
        3000);
}

void MainWindow::updateFieldsAction(const std::string& registerId)
{
    if (registerId.empty()) {
        return;
    }
    const auto* reg = findRegister(registerId);
    for (int row = 0; row < registerModel_->rowCount(); ++row) {
        if (registerModel_->index(row, registerNameColumn)
                .data(objectIdRole)
                .toString()
                .toUtf8()
                .toStdString() != registerId) {
            continue;
        }
        auto* action = registerModel_->item(row, registerFieldsColumn);
        if (action == nullptr) {
            return;
        }
        const bool structureDetails =
            reg != nullptr &&
            !reg->reserved &&
            reg->type ==
                regmap::FieldType::structure;
        const bool enumDetails =
            reg != nullptr &&
            !reg->reserved &&
            (reg->type ==
                 regmap::FieldType::boolean ||
             reg->type ==
                 regmap::FieldType::enumeration ||
             !reg->enumValues.empty());
        const bool canOpenDetails =
            structureDetails ||
            enumDetails;
        const bool detailsOpen =
            canOpenDetails &&
            openFieldsRegisterId_ ==
                registerId;
        const std::size_t detailCount =
            reg == nullptr
            ? 0U
            : (structureDetails
                   ? reg->fields.size()
                   : (reg->type ==
                              regmap::FieldType::
                                  boolean &&
                          reg->enumValues.empty()
                          ? 2U
                          : reg->enumValues.size()));
        action->setText(
            canOpenDetails
                ? QStringLiteral(
                      "%1 %2 (%3)")
                      .arg(
                          detailsOpen
                          ? QStringLiteral(
                                "Close")
                          : QStringLiteral(
                                "Open"),
                          structureDetails
                          ? QStringLiteral(
                                "Fields")
                          : QStringLiteral(
                                "Enum"))
                      .arg(
                          detailCount)
                : QString{});
        action->setData(canOpenDetails, openFieldsRole);
        action->setData(detailsOpen, fieldsOpenRole);
        action->setToolTip(
            canOpenDetails
                ? (detailsOpen
                       ? QStringLiteral(
                             "Close these Register details. Click, press Enter, or press Space.")
                       : QStringLiteral(
                             "Open this Register's %1 details. Click, press Enter, or press Space.")
                             .arg(
                                 structureDetails
                                 ? QStringLiteral(
                                       "Field")
                                 : QStringLiteral(
                                       "Enum")))
                : QString{});
        return;
    }
}

void MainWindow::closeFields()
{
    if (openFieldsRegisterId_.empty()) {
        return;
    }
    const std::string closedRegisterId = openFieldsRegisterId_;
    openFieldsRegisterId_.clear();
    updateFieldsAction(closedRegisterId);
    selectedFieldId_.clear();
    fieldEditContextActive_ = false;
    const auto* reg = findRegister(selectedRegisterId_);
    populateFields(reg);
    setCurrentSource(reg == nullptr ? regmap::SourceLocation{} : reg->source);
    registerView_->setFocus(Qt::OtherFocusReason);
    statusBar()->showMessage(
        reg == nullptr
            ? QStringLiteral("Closed details")
            : QStringLiteral("Closed details for %1").arg(fromUtf8(reg->name)),
        3000);
}

void MainWindow::duplicateFocusedObject()
{
    QWidget* focus = QApplication::focusWidget();
    const bool fieldFocused =
        focusBelongsToWidgetOutsidePopup(focus, fieldView_);
    const bool registerFocused =
        !fieldFocused &&
        focusBelongsToWidgetOutsidePopup(focus, registerView_);
    QTableView* view =
        fieldFocused
            ? fieldView_
            : (registerFocused ? registerView_ : nullptr);
    if (view == nullptr) {
        return;
    }

    const QModelIndex current = view->currentIndex();
    const std::string objectId =
        current.data(objectIdRole).toString().toUtf8().toStdString();
    if (!current.isValid() ||
        current.data(addRowRole).toBool() ||
        objectId.empty() ||
        view->selectionModel() == nullptr ||
        !view->selectionModel()->isRowSelected(
            current.row(), {})) {
        statusBar()->showMessage(
            QStringLiteral(
                "Duplicate skipped: select an existing %1 with its row-number gutter")
                .arg(fieldFocused
                         ? QStringLiteral("Field")
                         : QStringLiteral("Register")),
            5000);
        return;
    }
    if (!commitActiveEditor()) {
        return;
    }

    if (fieldFocused) {
        if (controller_.workspace() == nullptr ||
            regmap::findField(*controller_.workspace(),
                              objectId) == nullptr) {
            statusBar()->showMessage(
                QStringLiteral(
                    "Duplicate skipped: the selected Field no longer exists"),
                5000);
            return;
        }
        selectedFieldId_ = objectId;
        duplicateSelectedField();
        return;
    }

    if (controller_.workspace() == nullptr ||
        regmap::findRegister(*controller_.workspace(),
                             objectId) == nullptr) {
        statusBar()->showMessage(
            QStringLiteral(
                "Duplicate skipped: the selected Register no longer exists"),
            5000);
        return;
    }
    selectedRegisterId_ = objectId;
    duplicateSelectedRegister();
}

void MainWindow::duplicateSelectedRegister()
{
    const auto* workspace = controller_.workspace();
    if (workspace == nullptr || selectedRegisterId_.empty()) {
        return;
    }

    const regmap::RegisterBlock* parent = nullptr;
    const regmap::Register* source = nullptr;
    std::string addressId;
    for (const auto& space : workspace->addressSpaces) {
        for (const auto& block : space.blocks) {
            const auto match = std::ranges::find(
                block.registers, selectedRegisterId_,
                &regmap::Register::id);
            if (match != block.registers.end()) {
                parent = &block;
                source = &*match;
                addressId = space.id;
                break;
            }
        }
        if (source != nullptr) {
            break;
        }
    }
    if (parent == nullptr || source == nullptr) {
        statusBar()->showMessage(
            QStringLiteral(
                "The selected Register no longer exists; reopen the menu and try again"),
            5000);
        return;
    }

    constexpr std::uint64_t registerAlignment = 4;
    for (const auto& existing : parent->registers) {
        const auto extent = checkedRegisterExtent(existing);
        std::uint64_t end = 0;
        if (!extent || addOverflow(existing.offset, *extent, end)) {
            statusBar()->showMessage(
                QStringLiteral(
                    "Cannot duplicate Register %1: Register %2 has an invalid "
                    "or overflowing extent. Repair its Offset, Width, or Array first.")
                    .arg(fromUtf8(source->name),
                         fromUtf8(existing.name)),
                9000);
            return;
        }
    }
    const auto sourceExtent =
        checkedRegisterExtent(*source);
    if (!sourceExtent) {
        statusBar()->showMessage(
            QStringLiteral(
                "Cannot duplicate Register %1: its address extent is invalid.")
                .arg(fromUtf8(source->name)),
            8000);
        return;
    }
    std::uint64_t preferredOffset = 0;
    const bool preferredOffsetValid =
        !addOverflow(
            source->offset,
            *sourceExtent,
            preferredOffset);
    std::optional<std::uint64_t> targetOffset;
    if (preferredOffsetValid) {
        targetOffset =
            availableRegisterRangeOffset(
                *parent, preferredOffset,
                *sourceExtent,
                registerAlignment);
    }
    const bool usesEarlierGap =
        !targetOffset.has_value() &&
        preferredOffset != 0;
    if (!targetOffset) {
        targetOffset =
            availableRegisterRangeOffset(
                *parent, 0,
                *sourceExtent,
                registerAlignment);
    }
    if (!targetOffset) {
        statusBar()->showMessage(
            QStringLiteral(
                "Cannot duplicate Register %1: the copy does not fit Block %3 or the Page address range because no aligned %2-byte range is available.")
                .arg(
                    fromUtf8(source->name))
                .arg(*sourceExtent)
                .arg(
                    fromUtf8(parent->name)),
            9000);
        return;
    }

    regmap::Register copy = *source;
    copy.name = uniqueCopiedName(
        copy.name, [&](const std::string& candidate) {
            return std::ranges::any_of(
                parent->registers,
                [&](const regmap::Register& reg) {
                    return reg.name == candidate;
                });
        });
    copy.offset = *targetOffset;
    std::set<regmap::ObjectId, std::less<>> generatedIds;
    prepareCopiedRegister(*workspace, copy, generatedIds);

    regmap::Workspace candidate = *workspace;
    if (auto* candidateBlock =
            regmap::findRegisterBlock(candidate, parent->id)) {
        candidateBlock->registers.push_back(copy);
        std::ranges::stable_sort(
            candidateBlock->registers,
            [](const regmap::Register& left,
               const regmap::Register& right) {
                return left.offset < right.offset;
            });
    }
    if (!addressEditDoesNotWorsen(*workspace, candidate, parent->id)) {
        statusBar()->showMessage(
            QStringLiteral(
                "Cannot duplicate Register %1 at Offset %2: the copy does not "
                "fit Block %3 or the Page address range. Increase Block Size "
                "or Address Width, or adjust existing Offsets.")
                .arg(fromUtf8(source->name), hex(copy.offset),
                     fromUtf8(parent->name)),
            9000);
        return;
    }

    const std::string blockId = parent->id;
    const std::string newId = copy.id;
    const QString sourceName = fromUtf8(source->name);
    const QString copyName = fromUtf8(copy.name);
    const std::uint64_t copyOffset = copy.offset;
    if (controller_.editWorkspace(
            QStringLiteral("Duplicate register %1").arg(sourceName),
            [blockId, copy = std::move(copy)](
                regmap::Workspace& target) mutable {
                if (auto* block =
                        regmap::findRegisterBlock(target, blockId)) {
                    block->registers.push_back(std::move(copy));
                    std::ranges::stable_sort(
                        block->registers,
                        [](const regmap::Register&
                               left,
                           const regmap::Register&
                               right) {
                            return left.offset < right.offset;
                        });
                }
            })) {
        selectedAddressId_ = addressId;
        selectedBlockId_ = blockId;
        selectedRegisterId_ = newId;
        selectedFieldId_.clear();
        openFieldsRegisterId_.clear();
        refreshProject();
        selectRegister(newId);
        statusBar()->showMessage(
            QStringLiteral(
                "Duplicated Register %1 as %2 at Offset %3%4; Ctrl+Z to restore")
                .arg(
                    sourceName,
                    copyName,
                    hex(copyOffset),
                    usesEarlierGap
                        ? QStringLiteral(
                              " in the first available gap")
                        : QString{}),
            7000);
    }
}

std::vector<std::string> MainWindow::selectedRegisterIds() const
{
    std::set<std::string, std::less<>> selected;
    if (registerView_ != nullptr && registerView_->selectionModel() != nullptr) {
        for (const int row :
             regmap::ui::fullySelectedRows(registerView_)) {
            const QModelIndex rowIdentity =
                registerModel_->index(
                    row,
                    registerNameColumn);
            const std::string id =
                rowIdentity.data(objectIdRole)
                    .toString()
                    .toUtf8()
                    .toStdString();
            if (!id.empty() &&
                !rowIdentity.data(addRowRole).toBool()) {
                selected.insert(id);
            }
        }
    }
    std::vector<std::string> result;
    for (int row = 0; row < registerModel_->rowCount(); ++row) {
        const std::string id = registerModel_->index(row, registerNameColumn)
                                   .data(objectIdRole).toString().toUtf8().toStdString();
        if (selected.contains(id)) {
            result.push_back(id);
        }
    }
    return result;
}

std::vector<std::string> MainWindow::selectedFieldIds() const
{
    std::set<std::string, std::less<>> selected;
    if (fieldView_ != nullptr && fieldView_->selectionModel() != nullptr) {
        for (const int row :
             regmap::ui::fullySelectedRows(fieldView_)) {
            const QModelIndex rowIdentity =
                fieldModel_->index(
                    row,
                    fieldNameColumn);
            const std::string id =
                rowIdentity.data(objectIdRole)
                    .toString()
                    .toUtf8()
                    .toStdString();
            if (!id.empty() &&
                !rowIdentity.data(addRowRole).toBool()) {
                selected.insert(id);
            }
        }
    }
    std::vector<std::string> result;
    for (int row = 0; row < fieldModel_->rowCount(); ++row) {
        const std::string id = fieldModel_->index(row, fieldNameColumn)
                                   .data(objectIdRole).toString().toUtf8().toStdString();
        if (selected.contains(id)) {
            result.push_back(id);
        }
    }
    return result;
}

std::vector<std::string> MainWindow::selectedEnumValueIds() const
{
    std::set<std::string, std::less<>>
        selected;
    if (enumView_ != nullptr &&
        enumView_->selectionModel() !=
            nullptr) {
        for (const int row :
             regmap::ui::fullySelectedRows(enumView_)) {
            const QModelIndex identity =
                enumModel_->index(
                    row,
                    enumNameColumn);
            const std::string id =
                identity
                    .data(objectIdRole)
                    .toString()
                    .toUtf8()
                    .toStdString();
            if (!id.empty() &&
                !identity
                     .data(addRowRole)
                     .toBool()) {
                selected.insert(id);
            }
        }
    }
    std::vector<std::string> result;
    for (int row = 0;
         row < enumModel_->rowCount();
         ++row) {
        const std::string id =
            enumModel_
                ->index(
                    row,
                    enumNameColumn)
                .data(objectIdRole)
                .toString()
                .toUtf8()
                .toStdString();
        if (selected.contains(id)) {
            result.push_back(id);
        }
    }
    return result;
}

void MainWindow::toggleSelectedRegisterFixed()
{
    if (tableInteractionBlocked_ ||
        !commitActiveEditor()) {
        return;
    }
    const auto* workspace = controller_.workspace();
    const std::vector<std::string> ids = selectedRegisterIds();
    if (workspace == nullptr || ids.empty()) {
        statusBar()->showMessage(QStringLiteral("Select one or more Registers first"), 5000);
        return;
    }
    std::size_t fixedCount = 0;
    for (const auto& id : ids) {
        const auto* reg =
            regmap::findRegister(
                *workspace, id);
        if (reg == nullptr) {
            statusBar()->showMessage(
                QStringLiteral(
                    "The Register selection changed; select the rows again"),
                5000);
            return;
        }
        fixedCount +=
            reg->addressFixed ? 1U : 0U;
    }
    const bool fixed =
        fixedCount != ids.size();
    if (controller_.editWorkspace(
            fixed ? QStringLiteral("Fix Register addresses")
                  : QStringLiteral("Make Register addresses movable"),
            [ids, fixed](regmap::Workspace& candidate) {
                for (const auto& id : ids) {
                    if (auto* reg = regmap::findRegister(candidate, id)) {
                        reg->addressFixed = fixed;
                    }
                }
            })) {
        refreshProject();
        statusBar()->showMessage(
            QStringLiteral("%1 set to %2; Ctrl+Z to restore")
                .arg(quantityLabel(
                    ids.size(),
                    QStringLiteral("Register address"),
                    QStringLiteral("Register addresses")))
                .arg(fixed ? QStringLiteral("Fixed") : QStringLiteral("Movable")),
            6000);
    }
}

void MainWindow::moveSelectedRegistersBy(
    int direction)
{
    if (tableInteractionBlocked_ ||
        !commitActiveEditor()) {
        return;
    }
    if (direction != -1 &&
        direction != 1) {
        return;
    }
    const auto* workspace =
        controller_.workspace();
    const std::vector<std::string> ids =
        selectedRegisterIds();
    if (workspace == nullptr ||
        ids.empty()) {
        statusBar()->showMessage(
            QStringLiteral(
                "Select one or more Registers first"),
            5000);
        return;
    }
    if (selectedBlockId_.empty() ||
        findBlock(selectedBlockId_) ==
            nullptr) {
        statusBar()->showMessage(
            QStringLiteral(
                "Select a Register Block in Workspace before reordering Registers; no change was made"),
            7000);
        return;
    }
    if (!selectedTagFilter_.empty()) {
        statusBar()->showMessage(
            QStringLiteral(
                "Clear the Tag Filter before reordering Registers so hidden rows are not moved unexpectedly"),
            8000);
        return;
    }

    const std::set<std::string, std::less<>>
        selected(ids.begin(), ids.end());
    const regmap::RegisterBlock* block =
        nullptr;
    std::vector<int> rows;
    for (const auto& page :
         workspace->addressSpaces) {
        for (const auto& candidate :
             page.blocks) {
            rows.clear();
            for (std::size_t index = 0;
                 index <
                 candidate.registers.size();
                 ++index) {
                if (selected.contains(
                        candidate.registers[index]
                            .id)) {
                    rows.push_back(
                        static_cast<int>(
                            index));
                }
            }
            if (rows.size() == ids.size()) {
                block = &candidate;
                break;
            }
        }
        if (block != nullptr) {
            break;
        }
    }
    if (block == nullptr ||
        rows.empty()) {
        statusBar()->showMessage(
            QStringLiteral(
                "Selected Registers must belong to one Register Block"),
            6000);
        return;
    }
    const bool contiguous =
        std::adjacent_find(
            rows.begin(), rows.end(),
            [](int left, int right) {
                return right != left + 1;
            }) == rows.end();
    if (!contiguous) {
        statusBar()->showMessage(
            QStringLiteral(
                "Keyboard reordering requires contiguous Register rows; drag the group for a non-contiguous selection"),
            7000);
        return;
    }

    const int first = rows.front();
    const int last = rows.back();
    if ((direction < 0 && first == 0) ||
        (direction > 0 &&
         last + 1 >=
             static_cast<int>(
                 block->registers.size()))) {
        statusBar()->showMessage(
            direction < 0
                ? QStringLiteral(
                      "Selected Registers are already at the top")
                : QStringLiteral(
                      "Selected Registers are already at the bottom"),
            4000);
        return;
    }

    moveRegisters(
        ids,
        direction < 0
            ? first - 1
            : last + 2);
}

void MainWindow::moveRegisters(
    const std::vector<std::string>& registerIds,
    int insertionRow,
    const std::vector<std::string>&
        omittedFixedIds)
{
    const auto* workspace = controller_.workspace();
    if (workspace == nullptr || registerIds.empty()) {
        return;
    }
    if (selectedBlockId_.empty() ||
        findBlock(selectedBlockId_) ==
            nullptr) {
        statusBar()->showMessage(
            QStringLiteral(
                "Select a Register Block in Workspace before reordering Registers; no change was made"),
            7000);
        return;
    }
    if (!selectedTagFilter_.empty()) {
        statusBar()->showMessage(
            QStringLiteral("Clear the Tag Filter before reordering Registers so hidden rows are not moved unexpectedly"),
            8000);
        return;
    }

    const regmap::RegisterBlock* sourceBlock = nullptr;
    std::string pageId;
    const std::set<std::string, std::less<>>
        requestedIds(
            registerIds.begin(), registerIds.end());
    for (const auto& page : workspace->addressSpaces) {
        for (const auto& block : page.blocks) {
            if (std::ranges::any_of(
                    block.registers,
                    [&](const regmap::Register& reg) {
                        return requestedIds.contains(reg.id);
                    })) {
                sourceBlock = &block;
                pageId = page.id;
                break;
            }
        }
        if (sourceBlock != nullptr) {
            break;
        }
    }
    if (sourceBlock == nullptr) {
        return;
    }

    QStringList omittedFixedNames;
    for (const auto& id :
         omittedFixedIds) {
        if (requestedIds.contains(id)) {
            continue;
        }
        const auto* reg =
            regmap::findRegister(
                *workspace, id);
        if (reg == nullptr ||
            !reg->addressFixed ||
            std::ranges::none_of(
                sourceBlock->registers,
                [&id](
                    const regmap::Register&
                        candidate) {
                    return candidate.id ==
                        id;
                })) {
            continue;
        }
        const QString name =
            fromUtf8(reg->name);
        if (!omittedFixedNames
                 .contains(name)) {
            omittedFixedNames.push_back(
                name);
        }
    }

    std::vector<std::string> orderedIds;
    QStringList fixedNames;
    std::vector<int> sourceRows;
    for (std::size_t index = 0;
         index < sourceBlock->registers.size();
         ++index) {
        const auto& reg = sourceBlock->registers[index];
        if (!requestedIds.contains(reg.id)) {
            continue;
        }
        orderedIds.push_back(reg.id);
        sourceRows.push_back(
            static_cast<int>(index));
        if (reg.addressFixed) {
            fixedNames.push_back(
                fromUtf8(reg.name));
        }
    }
    if (orderedIds.size() != requestedIds.size()) {
        statusBar()->showMessage(
            QStringLiteral(
                "Selected Registers must belong to the same Register Block before they can be moved"),
            7000);
        return;
    }
    if (!fixedNames.empty()) {
        statusBar()->showMessage(
            QStringLiteral(
                "Cannot move %1 because the selection includes %2 (%3). Make the fixed addresses movable before dragging.")
                .arg(quantityLabel(
                    orderedIds.size(),
                    QStringLiteral("selected Register"),
                    QStringLiteral("selected Registers")))
                .arg(quantityLabel(
                    fixedNames.size(),
                    QStringLiteral("fixed address"),
                    QStringLiteral("fixed addresses")))
                .arg(
                    fixedNames.join(
                        QStringLiteral(", "))),
            8000);
        return;
    }

    insertionRow = std::clamp(
        insertionRow, 0,
        static_cast<int>(
            sourceBlock->registers.size()));
    int adjustedInsertion = insertionRow;
    for (const int row : sourceRows) {
        if (row < insertionRow) {
            --adjustedInsertion;
        }
    }
    adjustedInsertion = std::max(
        0, adjustedInsertion);

    std::vector<regmap::Register> moved;
    std::vector<regmap::Register> reordered;
    moved.reserve(orderedIds.size());
    reordered.reserve(
        sourceBlock->registers.size());
    for (const auto& reg : sourceBlock->registers) {
        if (requestedIds.contains(reg.id)) {
            moved.push_back(reg);
        } else {
            reordered.push_back(reg);
        }
    }
    adjustedInsertion = std::min(
        adjustedInsertion,
        static_cast<int>(reordered.size()));
    reordered.insert(
        reordered.begin() + adjustedInsertion,
        moved.begin(), moved.end());

    std::vector<std::uint64_t> movableOffsets;
    for (const auto& reg : sourceBlock->registers) {
        if (!reg.addressFixed) {
            movableOffsets.push_back(reg.offset);
        }
    }
    std::ranges::sort(movableOffsets);
    std::size_t offsetIndex = 0;
    for (auto& reg : reordered) {
        if (!reg.addressFixed) {
            reg.offset = movableOffsets[offsetIndex++];
        }
    }
    std::ranges::stable_sort(
        reordered, [](const regmap::Register& left, const regmap::Register& right) {
            return left.offset < right.offset;
        });
    if (std::ranges::equal(
            reordered, sourceBlock->registers,
            [](const regmap::Register& left,
               const regmap::Register& right) {
                return left.id == right.id;
            })) {
        statusBar()->showMessage(
            QStringLiteral("Register order unchanged"),
            3000);
        return;
    }

    regmap::Workspace candidate = *workspace;
    if (auto* block = regmap::findRegisterBlock(candidate, sourceBlock->id)) {
        block->registers = reordered;
    }
    if (!addressEditDoesNotWorsen(*workspace, candidate, sourceBlock->id)) {
        statusBar()->showMessage(
            QStringLiteral(
                "Cannot reorder %1: a 4-byte destination slot is outside the Block or would overlap a fixed Register. No change was made.")
                .arg(quantityLabel(
                    orderedIds.size(),
                    QStringLiteral("Register"),
                    QStringLiteral("Registers"))),
            9000);
        return;
    }

    std::uint64_t firstMovedOffset =
        std::numeric_limits<std::uint64_t>::max();
    std::uint64_t lastMovedOffset = 0;
    for (const auto& reg : reordered) {
        if (!requestedIds.contains(reg.id)) {
            continue;
        }
        firstMovedOffset =
            std::min(firstMovedOffset, reg.offset);
        lastMovedOffset =
            std::max(lastMovedOffset, reg.offset);
    }
    const std::string blockId = sourceBlock->id;
    if (controller_.editWorkspace(
            orderedIds.size() == 1
                ? QStringLiteral("Reorder Register %1")
                      .arg(fromUtf8(
                          regmap::findRegister(
                              *workspace,
                              orderedIds.front())
                              ->name))
                : QStringLiteral("Reorder %1 Registers")
                      .arg(orderedIds.size()),
            [blockId, reordered = std::move(reordered)](
                regmap::Workspace& target) mutable {
                if (auto* block = regmap::findRegisterBlock(target, blockId)) {
                    block->registers = std::move(reordered);
                }
    })) {
        selectedAddressId_ = pageId;
        selectedBlockId_ = blockId;
        selectedRegisterId_ = orderedIds.front();
        refreshProject();
        QItemSelection selection;
        for (int row = 0;
             row < registerModel_->rowCount();
             ++row) {
            const QModelIndex index =
                registerModel_->index(
                    row, registerNameColumn);
            const std::string id =
                index.data(objectIdRole)
                    .toString()
                    .toUtf8()
                    .toStdString();
            if (requestedIds.contains(id)) {
                selection.select(
                    registerModel_->index(row, 0),
                    registerModel_->index(
                        row,
                        registerModel_->columnCount() -
                            1));
            }
        }
        if (!selection.isEmpty() &&
            registerView_->selectionModel() != nullptr) {
            registerView_->selectionModel()->select(
                selection,
                QItemSelectionModel::ClearAndSelect);
        }
        selectRegister(orderedIds.front());
        QString message =
            orderedIds.size() == 1
                ? QStringLiteral(
                      "Moved Register to Offset %1; fixed addresses were preserved")
                      .arg(hex(firstMovedOffset))
                : QStringLiteral(
                      "Moved %1 Registers to Offset range %2–%3; fixed addresses were preserved")
                      .arg(orderedIds.size())
                      .arg(hex(firstMovedOffset))
                      .arg(hex(lastMovedOffset));
        if (!omittedFixedNames
                 .isEmpty()) {
            message +=
                QStringLiteral(
                    "; %1 not moved: %2")
                    .arg(
                        quantityLabel(
                            omittedFixedNames
                                .size(),
                            QStringLiteral(
                                "selected fixed address"),
                            QStringLiteral(
                                "selected fixed addresses")),
                        omittedFixedNames.join(
                            QStringLiteral(
                                ", ")));
        }
        message +=
            QStringLiteral(
                "; Ctrl+Z to restore");
        statusBar()->showMessage(
            message, 9000);
    }
}
void MainWindow::batchEditSelection()
{
    if (fieldEditContext()) {
        batchEditSelectedFields();
        return;
    }
    batchEditSelectedRegisters();
}

void MainWindow::batchEditSelectedRegisters()
{
    if (tableInteractionBlocked_ ||
        auxiliaryNavigationBlocked_ ||
        !commitActiveEditor()) {
        return;
    }
    const auto* workspace = controller_.workspace();
    const std::vector<std::string> ids = selectedRegisterIds();
    if (workspace == nullptr || ids.size() < 2) {
        statusBar()->showMessage(
            QStringLiteral("Select cells from at least two Register rows for Batch Edit"),
            6000);
        return;
    }
    const TableSelectionSnapshot selectionBeforeEdit =
        captureTableSelection(
            registerView_, objectIdRole, propertyRole);
    std::vector<const regmap::Register*> selectedRegisters;
    selectedRegisters.reserve(ids.size());
    for (const auto& id : ids) {
        if (const auto* reg =
                regmap::findRegister(*workspace, id)) {
            selectedRegisters.push_back(reg);
        }
    }
    if (selectedRegisters.size() != ids.size()) {
        statusBar()->showMessage(
            QStringLiteral(
                "Batch Edit stopped because the Register selection changed"),
            5000);
        return;
    }
    const auto allSame =
        [&selectedRegisters](auto projection) {
            const auto first =
                projection(*selectedRegisters.front());
            return std::ranges::all_of(
                selectedRegisters,
                [&](const regmap::Register* reg) {
                    return projection(*reg) == first;
                });
        };

    const std::unique_ptr<QDialog> dialogOwner(WorkbenchControls::contentDialog(this));
    auto& dialog = *dialogOwner;
    dialog.setObjectName(QStringLiteral("batchEditRegistersDialog"));
    dialog.setWindowTitle(
        QStringLiteral("Batch Edit %1 Registers").arg(ids.size()));
    dialog.setMinimumWidth(520);
    auto* layout = new QVBoxLayout(WorkbenchControls::dialogContent(&dialog));
    layout->setContentsMargins(16, 16, 16, 16);
    layout->setSpacing(8);
    auto* summary = WorkbenchControls::label(
        QStringLiteral(
            "Only checked properties are changed. Mixed choices require an explicit replacement. Blank Range, Initial Value, Reset Value, or Description values clear that property. The complete edit is one Undo step."),
        &dialog);
    summary->setWordWrap(true);
    layout->addWidget(summary);
    auto* form = new QFormLayout;
    layout->addLayout(form);

    auto* accessApply = WorkbenchControls::checkBox(QStringLiteral("Access"), &dialog);
    accessApply->setObjectName(QStringLiteral("batchAccessApply"));
    auto* access = WorkbenchControls::comboBox(&dialog);
    access->setObjectName(QStringLiteral("batchAccessEditor"));
    access->addItems({QStringLiteral("RW"), QStringLiteral("RO"),
                      QStringLiteral("WO"), QStringLiteral("NONE")});
    access->setEnabled(false);
    form->addRow(accessApply, access);

    auto* tagsApply = WorkbenchControls::checkBox(QStringLiteral("Tags"), &dialog);
    tagsApply->setObjectName(QStringLiteral("batchTagsApply"));
    auto* tagsRow = new QWidget(&dialog);
    auto* tagsLayout = new QHBoxLayout(tagsRow);
    tagsLayout->setContentsMargins(0, 0, 0, 0);
    tagsLayout->setSizeConstraint(QLayout::SetMinimumSize);
    auto* tagsMode = WorkbenchControls::comboBox(tagsRow);
    tagsMode->setObjectName(QStringLiteral("batchTagsMode"));
    tagsMode->addItems({QStringLiteral("Replace"), QStringLiteral("Add"),
                        QStringLiteral("Remove")});
    auto* tags = WorkbenchControls::lineEdit(tagsRow);
    tags->setObjectName(QStringLiteral("batchTagsEditor"));
    tags->setPlaceholderText(QStringLiteral("comma-separated tags"));
    QStringList availableBatchTags;
    for (const auto& page : workspace->addressSpaces) {
        for (const auto& block : page.blocks) {
            for (const auto& reg : block.registers) {
                for (const auto& tag : reg.tags) {
                    const QString value = fromUtf8(tag);
                    if (std::ranges::none_of(
                            availableBatchTags,
                            [&value](const QString& existing) {
                                return existing.compare(
                                           value,
                                           Qt::CaseInsensitive) ==
                                    0;
                            })) {
                        availableBatchTags.push_back(
                            value);
                    }
                }
            }
        }
    }
    availableBatchTags.sort(
        Qt::CaseInsensitive);
    auto* tagsCompleter =
        new QCompleter(
            availableBatchTags, tags);
    tagsCompleter->setObjectName(
        QStringLiteral("batchTagsCompleter"));
    tagsCompleter->setWidget(tags);
    tagsCompleter->setCaseSensitivity(
        Qt::CaseInsensitive);
    tagsCompleter->setCompletionMode(
        QCompleter::PopupCompletion);
    tagsCompleter->setPopup(WorkbenchControls::listView(tags));
    tagsCompleter->setFilterMode(
        Qt::MatchContains);
    connect(
        tags, &QLineEdit::textEdited,
        tagsCompleter,
        [tags, tagsCompleter](
            const QString& text) {
            const int cursor =
                tags->cursorPosition();
            const int tokenStart =
                cursor == 0
                ? 0
                : static_cast<int>(
                      text.lastIndexOf(
                          ',', cursor - 1) +
                      1);
            int tokenEnd =
                static_cast<int>(
                    text.indexOf(',', cursor));
            if (tokenEnd < 0) {
                tokenEnd =
                    static_cast<int>(
                        text.size());
            }
            const QString prefix =
                text.mid(
                        tokenStart,
                        tokenEnd - tokenStart)
                    .trimmed();
            tagsCompleter->setCompletionPrefix(
                prefix);
            if (prefix.isEmpty()) {
                tagsCompleter->popup()->hide();
            } else {
                tagsCompleter->complete();
            }
        });
    connect(
        tagsCompleter,
        qOverload<const QString&>(
            &QCompleter::activated),
        tags,
        [tags](const QString& completion) {
            QString text = tags->text();
            const int cursor =
                tags->cursorPosition();
            int tokenStart =
                cursor == 0
                ? 0
                : static_cast<int>(
                      text.lastIndexOf(
                          ',', cursor - 1) +
                      1);
            int tokenEnd =
                static_cast<int>(
                    text.indexOf(',', cursor));
            if (tokenEnd < 0) {
                tokenEnd =
                    static_cast<int>(
                        text.size());
            }
            while (tokenStart < tokenEnd &&
                   text[tokenStart].isSpace()) {
                ++tokenStart;
            }
            while (tokenEnd > tokenStart &&
                   text[tokenEnd - 1].isSpace()) {
                --tokenEnd;
            }
            text.replace(
                tokenStart,
                tokenEnd - tokenStart,
                completion);
            tags->setText(text);
            tags->setCursorPosition(
                tokenStart +
                static_cast<int>(
                    completion.size()));
        });
    tags->setToolTip(
        QStringLiteral(
            "Type to filter existing Tags; separate multiple Tags with commas."));
    tagsLayout->addWidget(tagsMode);
    tagsLayout->addWidget(tags, 1);
    tagsRow->setEnabled(false);
    form->addRow(tagsApply, tagsRow);

    auto* rangeApply =
        WorkbenchControls::checkBox(QStringLiteral("Range"), &dialog);
    rangeApply->setObjectName(
        QStringLiteral("batchRangeApply"));
    auto* range = WorkbenchControls::lineEdit(&dialog);
    range->setObjectName(
        QStringLiteral("batchRangeEditor"));
    range->setPlaceholderText(
        QStringLiteral("minimum .. maximum; blank clears"));
    range->setEnabled(false);
    form->addRow(rangeApply, range);

    auto* initialApply =
        WorkbenchControls::checkBox(
            QStringLiteral("Initial Value"),
            &dialog);
    initialApply->setObjectName(QStringLiteral("batchInitialApply"));
    auto* initial = WorkbenchControls::lineEdit(&dialog);
    initial->setObjectName(QStringLiteral("batchInitialEditor"));
    initial->setPlaceholderText(QStringLiteral("unsigned value; blank clears"));
    initial->setEnabled(false);
    form->addRow(initialApply, initial);

    auto* resetApply =
        WorkbenchControls::checkBox(
            QStringLiteral("Reset Value"),
            &dialog);
    resetApply->setObjectName(QStringLiteral("batchResetApply"));
    auto* reset = WorkbenchControls::lineEdit(&dialog);
    reset->setObjectName(QStringLiteral("batchResetEditor"));
    reset->setPlaceholderText(QStringLiteral("unsigned value; blank clears"));
    reset->setEnabled(false);
    form->addRow(resetApply, reset);

    auto* descriptionApply =
        WorkbenchControls::checkBox(QStringLiteral("Description"), &dialog);
    descriptionApply->setObjectName(QStringLiteral("batchDescriptionApply"));
    auto* description = WorkbenchControls::lineEdit(&dialog);
    description->setObjectName(QStringLiteral("batchDescriptionEditor"));
    description->setPlaceholderText(QStringLiteral("blank clears"));
    description->setEnabled(false);
    form->addRow(descriptionApply, description);

    auto* fixedApply = WorkbenchControls::checkBox(QStringLiteral("Address"), &dialog);
    fixedApply->setObjectName(QStringLiteral("batchFixedAddressApply"));
    auto* fixed = WorkbenchControls::comboBox(&dialog);
    fixed->setObjectName(QStringLiteral("batchFixedAddressEditor"));
    fixed->addItems({QStringLiteral("Fixed"), QStringLiteral("Movable")});
    fixed->setEnabled(false);
    form->addRow(fixedApply, fixed);

    if (allSame([](const regmap::Register& reg) {
            return reg.access;
        })) {
        access->setCurrentText(
            accessText(selectedRegisters.front()->access));
    } else {
        access->insertItem(
            0, QStringLiteral("<select replacement>"));
        access->setCurrentIndex(0);
    }
    if (allSame([](const regmap::Register& reg) {
            return reg.tags;
        })) {
        tags->setText(
            tagsText(selectedRegisters.front()->tags));
    } else {
        tags->setPlaceholderText(
            QStringLiteral(
                "Mixed tags – enter replacement"));
    }
    if (allSame([](const regmap::Register& reg) {
            return std::pair{
                reg.minimumValue,
                reg.maximumValue};
        })) {
        range->setText(
            rangeText(
                selectedRegisters.front()->minimumValue,
                selectedRegisters.front()->maximumValue));
    } else {
        range->setPlaceholderText(
            QStringLiteral(
                "Mixed ranges – enter replacement"));
    }
    if (allSame([](const regmap::Register& reg) {
            return reg.initialValue;
        })) {
        initial->setText(
            valueText(
                selectedRegisters.front()->initialValue));
    } else {
        initial->setPlaceholderText(
            QStringLiteral(
                "Mixed values — enter replacement"));
    }
    if (allSame([](const regmap::Register& reg) {
            return reg.resetValue;
        })) {
        reset->setText(
            valueText(
                selectedRegisters.front()->resetValue));
    } else {
        reset->setPlaceholderText(
            QStringLiteral(
                "Mixed values — enter replacement"));
    }
    if (allSame([](const regmap::Register& reg) {
            return reg.description;
        })) {
        description->setText(
            fromUtf8(
                selectedRegisters.front()->description));
    } else {
        description->setPlaceholderText(
            QStringLiteral(
                "Mixed descriptions — enter replacement"));
    }
    if (allSame([](const regmap::Register& reg) {
            return reg.addressFixed;
        })) {
        fixed->setCurrentText(
            selectedRegisters.front()->addressFixed
                ? QStringLiteral("Fixed")
                : QStringLiteral("Movable"));
    } else {
        fixed->insertItem(
            0, QStringLiteral("<select replacement>"));
        fixed->setCurrentIndex(0);
    }

    connect(accessApply, &QCheckBox::toggled, access, &QWidget::setEnabled);
    connect(tagsApply, &QCheckBox::toggled, tagsRow, &QWidget::setEnabled);
    connect(rangeApply, &QCheckBox::toggled, range, &QWidget::setEnabled);
    connect(initialApply, &QCheckBox::toggled, initial, &QWidget::setEnabled);
    connect(resetApply, &QCheckBox::toggled, reset, &QWidget::setEnabled);
    connect(descriptionApply, &QCheckBox::toggled, description, &QWidget::setEnabled);
    connect(fixedApply, &QCheckBox::toggled, fixed, &QWidget::setEnabled);

    auto* buttons = WorkbenchControls::dialogButtons(&dialog);
    buttons->setObjectName(QStringLiteral("batchEditButtons"));
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    auto* validation = WorkbenchControls::label(&dialog);
    validation->setObjectName(
        QStringLiteral("batchRegisterValidation"));
    validation->setWordWrap(true);
    validation->setStyleSheet(
        QStringLiteral("color: %1;")
            .arg(WorkbenchTheme::currentTokens()
                     .diagnosticError
                     .name()));
    validation->hide();
    layout->addWidget(validation);
    const auto showValidation =
        [validation](const QString& message,
                     QWidget* editor) {
            validation->setText(message);
            validation->show();
            if (editor != nullptr) {
                editor->setFocus(
                    Qt::OtherFocusReason);
                if (auto* lineEdit =
                        qobject_cast<QLineEdit*>(
                            editor)) {
                    lineEdit->selectAll();
                }
            }
        };
    const auto clearValidation =
        [validation] {
            validation->clear();
            validation->hide();
        };
    for (QLineEdit* editor :
         {tags, range, initial, reset,
          description}) {
        connect(
            editor, &QLineEdit::textChanged,
            &dialog, clearValidation);
    }
    for (QComboBox* editor :
         {access, tagsMode, fixed}) {
        connect(
            editor,
            &QComboBox::currentIndexChanged,
            &dialog, clearValidation);
    }
    std::optional<regmap::Workspace>
        preparedCandidate;
    const auto prepareCandidate =
        [&](QString& error,
            QWidget*& errorEditor) {
            preparedCandidate.reset();
            const bool anyProperty =
                accessApply->isChecked() ||
                tagsApply->isChecked() ||
                rangeApply->isChecked() ||
                initialApply->isChecked() ||
                resetApply->isChecked() ||
                descriptionApply->isChecked() ||
                fixedApply->isChecked();
            if (!anyProperty) {
                error = QStringLiteral(
                    "Check at least one property to apply.");
                return false;
            }

            std::optional<regmap::AccessMode>
                parsedAccess;
            if (accessApply->isChecked()) {
                parsedAccess =
                    regmap::parseAccessMode(
                        access->currentText()
                            .toUtf8()
                            .toStdString());
                if (!parsedAccess) {
                    error = QStringLiteral(
                        "Choose an Access replacement before applying the batch edit.");
                    errorEditor = access;
                    return false;
                }
            }
            if (fixedApply->isChecked() &&
                fixed->currentText().startsWith('<')) {
                error = QStringLiteral(
                    "Choose Fixed or Movable before applying the batch edit.");
                errorEditor = fixed;
                return false;
            }

            const auto parsedRange =
                rangeApply->isChecked()
                ? parseNumericRangeText(
                      range->text())
                : std::optional<NumericRangeText>{
                      NumericRangeText{}};
            if (!parsedRange) {
                error = QStringLiteral(
                    "Range must use minimum .. maximum, with at least one bound, or be blank.");
                errorEditor = range;
                return false;
            }
            const auto parseOptionalValue =
                [](QLineEdit* editor)
                -> std::optional<std::optional<
                    regmap::UnsignedValue>> {
                const QString text =
                    editor->text().trimmed();
                if (text.isEmpty()) {
                    return std::optional<
                        std::optional<
                            regmap::UnsignedValue>>{
                        std::in_place,
                        std::nullopt};
                }
                const auto value =
                    regmap::UnsignedValue::parse(
                        text.toUtf8()
                            .toStdString());
                return value
                    ? std::optional<
                          std::optional<
                              regmap::UnsignedValue>>{
                          std::in_place,
                          *value}
                    : std::nullopt;
            };
            const auto parsedInitial =
                initialApply->isChecked()
                ? parseOptionalValue(initial)
                : std::optional<std::optional<
                      regmap::UnsignedValue>>{
                      std::in_place,
                      std::nullopt};
            if (initialApply->isChecked() &&
                !parsedInitial) {
                error = QStringLiteral(
                    "Initial must be an unsigned integer or blank.");
                errorEditor = initial;
                return false;
            }
            const auto parsedReset =
                resetApply->isChecked()
                ? parseOptionalValue(reset)
                : std::optional<std::optional<
                      regmap::UnsignedValue>>{
                      std::in_place,
                      std::nullopt};
            if (resetApply->isChecked() &&
                !parsedReset) {
                error = QStringLiteral(
                    "Reset must be an unsigned integer or blank.");
                errorEditor = reset;
                return false;
            }

            std::vector<std::string> parsedTags;
            if (tagsApply->isChecked()) {
                for (const QString& part :
                     tags->text().split(
                         ',', Qt::SkipEmptyParts)) {
                    const QString normalized =
                        part.trimmed();
                    if (normalized.isEmpty() ||
                        std::ranges::any_of(
                            parsedTags,
                            [&](const std::string&
                                    existing) {
                                return fromUtf8(
                                           existing)
                                           .compare(
                                               normalized,
                                               Qt::CaseInsensitive) ==
                                    0;
                            })) {
                        continue;
                    }
                    parsedTags.push_back(
                        normalized.toUtf8()
                            .toStdString());
                }
                std::ranges::sort(parsedTags);
                if (tagsMode->currentIndex() !=
                        0 &&
                    parsedTags.empty()) {
                    error =
                        tagsMode->currentIndex() == 1
                        ? QStringLiteral(
                              "Enter at least one Tag to add.")
                        : QStringLiteral(
                              "Enter at least one Tag to remove.");
                    errorEditor = tags;
                    return false;
                }
            }

            regmap::Workspace candidate =
                *workspace;
            for (const auto& id : ids) {
                auto* reg =
                    regmap::findRegister(
                        candidate, id);
                if (reg == nullptr) {
                    error = QStringLiteral(
                        "The Register selection changed; select the rows again.");
                    return false;
                }
                if (parsedAccess) {
                    reg->access = *parsedAccess;
                }
                if (tagsApply->isChecked()) {
                    if (tagsMode->currentIndex() ==
                        0) {
                        reg->tags = parsedTags;
                    } else if (
                        tagsMode->currentIndex() ==
                        1) {
                        for (const auto& tag :
                             parsedTags) {
                            if (std::ranges::none_of(
                                    reg->tags,
                                    [&](const std::string&
                                            existing) {
                                        return fromUtf8(
                                                   existing)
                                                   .compare(
                                                       fromUtf8(
                                                           tag),
                                                       Qt::CaseInsensitive) ==
                                            0;
                                    })) {
                                reg->tags.push_back(
                                    tag);
                            }
                        }
                        std::ranges::sort(
                            reg->tags);
                    } else {
                        std::erase_if(
                            reg->tags,
                            [&](const std::string&
                                    existing) {
                                return std::ranges::any_of(
                                    parsedTags,
                                    [&](const std::string&
                                            removed) {
                                        return fromUtf8(
                                                   existing)
                                                   .compare(
                                                       fromUtf8(
                                                           removed),
                                                       Qt::CaseInsensitive) ==
                                            0;
                                    });
                            });
                    }
                }
                if (rangeApply->isChecked()) {
                    reg->minimumValue =
                        parsedRange->minimum;
                    reg->maximumValue =
                        parsedRange->maximum;
                }
                if (initialApply->isChecked()) {
                    reg->initialValue =
                        *parsedInitial;
                }
                if (resetApply->isChecked()) {
                    reg->resetValue =
                        *parsedReset;
                    refreshRegisterFieldResets(
                        *reg);
                }
                if (descriptionApply
                        ->isChecked()) {
                    reg->description =
                        description->text()
                            .trimmed()
                            .toUtf8()
                            .toStdString();
                }
                if (fixedApply->isChecked()) {
                    reg->addressFixed =
                        fixed->currentText() ==
                        QStringLiteral("Fixed");
                }
            }
            if (!workspaceEditDoesNotWorsen(
                    *workspace, candidate)) {
                error = QStringLiteral(
                    "These values would create an invalid Access, Initial, Reset, Enum, Range, or address state. Adjust the checked values; no Register has been changed.");
                errorEditor =
                    rangeApply->isChecked()
                    ? static_cast<QWidget*>(range)
                    : (resetApply->isChecked()
                           ? static_cast<QWidget*>(
                                 reset)
                           : (initialApply
                                      ->isChecked()
                                  ? static_cast<
                                        QWidget*>(
                                        initial)
                                  : static_cast<
                                        QWidget*>(
                                        access)));
                return false;
            }
            preparedCandidate =
                std::move(candidate);
            return true;
        };
    connect(
        buttons, &QDialogButtonBox::accepted,
        &dialog,
        [&] {
            QString error;
            QWidget* errorEditor = nullptr;
            if (!prepareCandidate(
                    error, errorEditor)) {
                showValidation(
                    error, errorEditor);
                return;
            }
            clearValidation();
            dialog.accept();
        });
    const auto updateApplyButton = [=] {
        WorkbenchControls::standardButton(buttons, QDialogButtonBox::Ok)->setEnabled(
            accessApply->isChecked() ||
            tagsApply->isChecked() ||
            rangeApply->isChecked() ||
            initialApply->isChecked() ||
            resetApply->isChecked() ||
            descriptionApply->isChecked() ||
            fixedApply->isChecked());
    };
    for (QCheckBox* apply :
         {accessApply, tagsApply, rangeApply,
          initialApply, resetApply,
          descriptionApply, fixedApply}) {
        connect(
            apply, &QCheckBox::toggled,
            &dialog, updateApplyButton);
        connect(
            apply, &QCheckBox::toggled,
            &dialog, clearValidation);
    }
    updateApplyButton();
    layout->addWidget(buttons);
    if (dialog.exec() != QDialog::Accepted) {
        statusBar()->showMessage(QStringLiteral("Batch Edit cancelled"), 4000);
        return;
    }

    if (!preparedCandidate) {
        QString error;
        QWidget* errorEditor = nullptr;
        if (!prepareCandidate(
                error, errorEditor)) {
            QMessageBox::warning(
                this,
                QStringLiteral(
                    "Batch Edit Registers"),
                error);
            return;
        }
    }
    std::size_t hiddenByActiveFilter = 0;
    if (!selectedTagFilter_.empty()) {
        for (const auto& id : ids) {
            const auto* reg =
                regmap::findRegister(
                    *preparedCandidate, id);
            if (reg != nullptr &&
                std::ranges::find(
                    reg->tags,
                    selectedTagFilter_) ==
                    reg->tags.end()) {
                ++hiddenByActiveFilter;
            }
        }
    }

    if (controller_.editWorkspace(
            QStringLiteral("Batch edit %1 Registers").arg(ids.size()),
            [candidate =
                 std::move(*preparedCandidate)](
                regmap::Workspace& target) mutable {
                target = std::move(candidate);
            })) {
        selectedRegisterId_ = ids.front();
        refreshProject();
        restoreTableSelection(
            registerView_, selectionBeforeEdit,
            objectIdRole, propertyRole);
        statusBar()->showMessage(
            QStringLiteral(
                "Batch edited %1 Registers%2; Ctrl+Z restores the complete edit")
                .arg(ids.size())
                .arg(
                    hiddenByActiveFilter == 0
                        ? QString{}
                        : QStringLiteral(
                              "; %1 no longer match the active Tag filter")
                              .arg(
                                  hiddenByActiveFilter)),
            7000);
    } else {
        statusBar()->showMessage(
            QStringLiteral(
                "Batch Edit made no change because the selected Registers already have those values"),
            6000);
    }
}

void MainWindow::batchEditSelectedFields()
{
    if (tableInteractionBlocked_ ||
        auxiliaryNavigationBlocked_ ||
        !commitActiveEditor()) {
        return;
    }
    const auto* workspace = controller_.workspace();
    const std::vector<std::string> ids = selectedFieldIds();
    if (workspace == nullptr || ids.size() < 2) {
        statusBar()->showMessage(
            QStringLiteral(
                "Select cells from at least two Field rows for Batch Edit"),
            6000);
        return;
    }
    const TableSelectionSnapshot selectionBeforeEdit =
        captureTableSelection(
            fieldView_, objectIdRole, propertyRole);
    std::vector<const regmap::Field*> selectedFields;
    selectedFields.reserve(ids.size());
    for (const auto& id : ids) {
        if (const auto* field =
                regmap::findField(*workspace, id)) {
            selectedFields.push_back(field);
        }
    }
    if (selectedFields.size() != ids.size()) {
        statusBar()->showMessage(
            QStringLiteral(
                "Batch Edit stopped because the Field selection changed"),
            5000);
        return;
    }
    const auto allSame =
        [&selectedFields](auto projection) {
            const auto first =
                projection(*selectedFields.front());
            return std::ranges::all_of(
                selectedFields,
                [&](const regmap::Field* field) {
                    return projection(*field) == first;
                });
        };

    const std::unique_ptr<QDialog> dialogOwner(WorkbenchControls::contentDialog(this));
    auto& dialog = *dialogOwner;
    dialog.setObjectName(QStringLiteral("batchEditFieldsDialog"));
    dialog.setWindowTitle(
        QStringLiteral("Batch Edit %1 Fields").arg(ids.size()));
    dialog.setMinimumWidth(520);
    auto* layout = new QVBoxLayout(WorkbenchControls::dialogContent(&dialog));
    layout->setContentsMargins(16, 16, 16, 16);
    layout->setSpacing(8);
    auto* summary = WorkbenchControls::label(
        QStringLiteral(
            "Only checked properties are changed. Mixed choices require an explicit replacement. A blank Range or Description clears that property. Field Reset is derived from Register Reset and is not edited here. The complete edit is one Undo step."),
        &dialog);
    summary->setWordWrap(true);
    layout->addWidget(summary);
    auto* form = new QFormLayout;
    layout->addLayout(form);

    auto* accessApply =
        WorkbenchControls::checkBox(QStringLiteral("Access"), &dialog);
    accessApply->setObjectName(
        QStringLiteral("batchFieldAccessApply"));
    auto* access = WorkbenchControls::comboBox(&dialog);
    access->setObjectName(
        QStringLiteral("batchFieldAccessEditor"));
    access->addItems(
        {QStringLiteral("RW"), QStringLiteral("RO"),
         QStringLiteral("WO"), QStringLiteral("NONE")});
    access->setEnabled(false);
    form->addRow(accessApply, access);

    auto* rangeApply =
        WorkbenchControls::checkBox(QStringLiteral("Range"), &dialog);
    rangeApply->setObjectName(
        QStringLiteral("batchFieldRangeApply"));
    auto* range = WorkbenchControls::lineEdit(&dialog);
    range->setObjectName(
        QStringLiteral("batchFieldRangeEditor"));
    range->setPlaceholderText(
        QStringLiteral("minimum .. maximum; blank clears"));
    range->setEnabled(false);
    form->addRow(rangeApply, range);

    auto* readEffectApply =
        WorkbenchControls::checkBox(QStringLiteral("Read Effect"), &dialog);
    readEffectApply->setObjectName(
        QStringLiteral("batchFieldReadEffectApply"));
    auto* readEffect = WorkbenchControls::comboBox(&dialog);
    readEffect->setObjectName(
        QStringLiteral("batchFieldReadEffectEditor"));
    readEffect->addItems(
        {QStringLiteral("none"), QStringLiteral("clear"),
         QStringLiteral("set")});
    readEffect->setEnabled(false);
    form->addRow(readEffectApply, readEffect);

    auto* writeEffectApply =
        WorkbenchControls::checkBox(QStringLiteral("Write Effect"), &dialog);
    writeEffectApply->setObjectName(
        QStringLiteral("batchFieldWriteEffectApply"));
    auto* writeEffect = WorkbenchControls::comboBox(&dialog);
    writeEffect->setObjectName(
        QStringLiteral("batchFieldWriteEffectEditor"));
    writeEffect->addItems(
        {QStringLiteral("write"), QStringLiteral("none"),
         QStringLiteral("w1c"), QStringLiteral("w1s"),
         QStringLiteral("w0c"), QStringLiteral("w0s"),
         QStringLiteral("toggle")});
    writeEffect->setEnabled(false);
    form->addRow(writeEffectApply, writeEffect);

    auto* descriptionApply =
        WorkbenchControls::checkBox(QStringLiteral("Description"), &dialog);
    descriptionApply->setObjectName(
        QStringLiteral("batchFieldDescriptionApply"));
    auto* description = WorkbenchControls::lineEdit(&dialog);
    description->setObjectName(
        QStringLiteral("batchFieldDescriptionEditor"));
    description->setPlaceholderText(
        QStringLiteral("blank clears"));
    description->setEnabled(false);
    form->addRow(descriptionApply, description);

    if (allSame([](const regmap::Field& field) {
            return field.softwareAccess;
        })) {
        access->setCurrentText(
            accessText(
                selectedFields.front()->softwareAccess));
    } else {
        access->insertItem(
            0, QStringLiteral("<select replacement>"));
        access->setCurrentIndex(0);
    }
    if (allSame([](const regmap::Field& field) {
            return std::pair{
                field.minimumValue,
                field.maximumValue};
        })) {
        range->setText(
            rangeText(
                selectedFields.front()->minimumValue,
                selectedFields.front()->maximumValue));
    } else {
        range->setPlaceholderText(
            QStringLiteral(
                "Mixed ranges – enter replacement"));
    }
    if (allSame([](const regmap::Field& field) {
            return field.readSideEffect;
        })) {
        readEffect->setCurrentText(
            readSideEffectText(
                selectedFields.front()->readSideEffect));
    } else {
        readEffect->insertItem(
            0, QStringLiteral("<select replacement>"));
        readEffect->setCurrentIndex(0);
    }
    if (allSame([](const regmap::Field& field) {
            return field.writeSideEffect;
        })) {
        writeEffect->setCurrentText(
            writeSideEffectText(
                selectedFields.front()->writeSideEffect));
    } else {
        writeEffect->insertItem(
            0, QStringLiteral("<select replacement>"));
        writeEffect->setCurrentIndex(0);
    }
    if (allSame([](const regmap::Field& field) {
            return field.description;
        })) {
        description->setText(
            fromUtf8(
                selectedFields.front()->description));
    } else {
        description->setPlaceholderText(
            QStringLiteral(
                "Mixed descriptions — enter replacement"));
    }

    connect(
        accessApply, &QCheckBox::toggled,
        access, &QWidget::setEnabled);
    connect(
        rangeApply, &QCheckBox::toggled,
        range, &QWidget::setEnabled);
    connect(
        readEffectApply, &QCheckBox::toggled,
        readEffect, &QWidget::setEnabled);
    connect(
        writeEffectApply, &QCheckBox::toggled,
        writeEffect, &QWidget::setEnabled);
    connect(
        descriptionApply, &QCheckBox::toggled,
        description, &QWidget::setEnabled);

    auto* buttons = WorkbenchControls::dialogButtons(&dialog);
    buttons->setObjectName(
        QStringLiteral("batchEditFieldsButtons"));
    connect(
        buttons, &QDialogButtonBox::rejected,
        &dialog, &QDialog::reject);
    auto* validation = WorkbenchControls::label(&dialog);
    validation->setObjectName(
        QStringLiteral("batchFieldValidation"));
    validation->setWordWrap(true);
    validation->setStyleSheet(
        QStringLiteral("color: %1;")
            .arg(WorkbenchTheme::currentTokens()
                     .diagnosticError
                     .name()));
    validation->hide();
    layout->addWidget(validation);
    const auto showValidation =
        [validation](const QString& message,
                     QWidget* editor) {
            validation->setText(message);
            validation->show();
            if (editor != nullptr) {
                editor->setFocus(
                    Qt::OtherFocusReason);
                if (auto* lineEdit =
                        qobject_cast<QLineEdit*>(
                            editor)) {
                    lineEdit->selectAll();
                }
            }
        };
    const auto clearValidation =
        [validation] {
            validation->clear();
            validation->hide();
        };
    for (QLineEdit* editor :
         {range, description}) {
        connect(
            editor, &QLineEdit::textChanged,
            &dialog, clearValidation);
    }
    for (QComboBox* editor :
         {access, readEffect, writeEffect}) {
        connect(
            editor,
            &QComboBox::currentIndexChanged,
            &dialog, clearValidation);
    }
    std::optional<regmap::Workspace>
        preparedCandidate;
    const auto prepareCandidate =
        [&](QString& error,
            QWidget*& errorEditor) {
            preparedCandidate.reset();
            const bool anyProperty =
                accessApply->isChecked() ||
                rangeApply->isChecked() ||
                readEffectApply->isChecked() ||
                writeEffectApply->isChecked() ||
                descriptionApply->isChecked();
            if (!anyProperty) {
                error = QStringLiteral(
                    "Check at least one property to apply.");
                return false;
            }

            std::optional<regmap::AccessMode>
                parsedAccess;
            if (accessApply->isChecked()) {
                parsedAccess =
                    regmap::parseAccessMode(
                        access->currentText()
                            .toUtf8()
                            .toStdString());
                if (!parsedAccess) {
                    error = QStringLiteral(
                        "Choose an Access replacement before applying the batch edit.");
                    errorEditor = access;
                    return false;
                }
            }
            std::optional<
                regmap::ReadSideEffect>
                parsedReadEffect;
            if (readEffectApply->isChecked()) {
                parsedReadEffect =
                    regmap::parseReadSideEffect(
                        readEffect->currentText()
                            .toUtf8()
                            .toStdString());
                if (!parsedReadEffect) {
                    error = QStringLiteral(
                        "Choose a Read Effect replacement before applying the batch edit.");
                    errorEditor = readEffect;
                    return false;
                }
            }
            std::optional<
                regmap::WriteSideEffect>
                parsedWriteEffect;
            if (writeEffectApply->isChecked()) {
                parsedWriteEffect =
                    regmap::parseWriteSideEffect(
                        writeEffect->currentText()
                            .toUtf8()
                            .toStdString());
                if (!parsedWriteEffect) {
                    error = QStringLiteral(
                        "Choose a Write Effect replacement before applying the batch edit.");
                    errorEditor = writeEffect;
                    return false;
                }
            }
            const auto parsedRange =
                rangeApply->isChecked()
                ? parseNumericRangeText(
                      range->text())
                : std::optional<NumericRangeText>{
                      NumericRangeText{}};
            if (!parsedRange) {
                error = QStringLiteral(
                    "Range must use minimum .. maximum, with at least one bound, or be blank.");
                errorEditor = range;
                return false;
            }

            regmap::Workspace candidate =
                *workspace;
            for (const auto& id : ids) {
                auto* field =
                    regmap::findField(
                        candidate, id);
                if (field == nullptr) {
                    error = QStringLiteral(
                        "The Field selection changed; select the rows again.");
                    return false;
                }
                if (parsedAccess) {
                    field->softwareAccess =
                        *parsedAccess;
                }
                if (rangeApply->isChecked()) {
                    field->minimumValue =
                        parsedRange->minimum;
                    field->maximumValue =
                        parsedRange->maximum;
                }
                if (parsedReadEffect) {
                    field->readSideEffect =
                        *parsedReadEffect;
                }
                if (parsedWriteEffect) {
                    field->writeSideEffect =
                        *parsedWriteEffect;
                }
                if (descriptionApply
                        ->isChecked()) {
                    field->description =
                        description->text()
                            .trimmed()
                            .toUtf8()
                            .toStdString();
                }
            }
            if (!workspaceEditDoesNotWorsen(
                    *workspace, candidate)) {
                error = QStringLiteral(
                    "These values would create an invalid Range, Access, side-effect, or Field state. Adjust the checked values; no Field has been changed.");
                errorEditor =
                    rangeApply->isChecked()
                    ? static_cast<QWidget*>(range)
                    : (accessApply->isChecked()
                                  ? static_cast<
                                        QWidget*>(
                                        access)
                                  : (readEffectApply
                                             ->isChecked()
                                         ? static_cast<
                                               QWidget*>(
                                               readEffect)
                                         : static_cast<
                                               QWidget*>(
                                               writeEffect)));
                return false;
            }
            preparedCandidate =
                std::move(candidate);
            return true;
        };
    connect(
        buttons, &QDialogButtonBox::accepted,
        &dialog,
        [&] {
            QString error;
            QWidget* errorEditor = nullptr;
            if (!prepareCandidate(
                    error, errorEditor)) {
                showValidation(
                    error, errorEditor);
                return;
            }
            clearValidation();
            dialog.accept();
        });
    const auto updateApplyButton = [=] {
        WorkbenchControls::standardButton(buttons, QDialogButtonBox::Ok)->setEnabled(
            accessApply->isChecked() ||
            rangeApply->isChecked() ||
            readEffectApply->isChecked() ||
            writeEffectApply->isChecked() ||
            descriptionApply->isChecked());
    };
    for (QCheckBox* apply :
         {accessApply, rangeApply,
          readEffectApply, writeEffectApply,
          descriptionApply}) {
        connect(
            apply, &QCheckBox::toggled,
            &dialog, updateApplyButton);
        connect(
            apply, &QCheckBox::toggled,
            &dialog, clearValidation);
    }
    updateApplyButton();
    layout->addWidget(buttons);
    if (dialog.exec() != QDialog::Accepted) {
        statusBar()->showMessage(
            QStringLiteral("Batch Edit cancelled"), 4000);
        return;
    }

    if (!preparedCandidate) {
        QString error;
        QWidget* errorEditor = nullptr;
        if (!prepareCandidate(
                error, errorEditor)) {
            QMessageBox::warning(
                this,
                QStringLiteral(
                    "Batch Edit Fields"),
                error);
            return;
        }
    }

    const std::string firstId = ids.front();
    if (controller_.editWorkspace(
            QStringLiteral("Batch edit %1 Fields")
                .arg(ids.size()),
            [candidate =
                 std::move(*preparedCandidate)](
                regmap::Workspace& target) mutable {
                target = std::move(candidate);
            })) {
        selectedFieldId_ = firstId;
        refreshProject();
        selectField(firstId);
        restoreTableSelection(
            fieldView_, selectionBeforeEdit,
            objectIdRole, propertyRole);
        statusBar()->showMessage(
            QStringLiteral(
                "Batch edited %1 Fields; Ctrl+Z restores the complete edit")
                .arg(ids.size()),
            7000);
    } else {
        statusBar()->showMessage(
            QStringLiteral(
                "Batch Edit made no change because the selected Fields already have those values"),
            6000);
    }
}

void MainWindow::copyObjectRange()
{
    if (fieldEditContext()) {
        copyFieldRange();
        return;
    }
    copyRegisterRange();
}

void MainWindow::pasteObjectRange()
{
    if (tableInteractionBlocked_ ||
        !commitActiveEditor()) {
        return;
    }
    if (fieldEditContext()) {
        pasteFieldRange();
        return;
    }
    pasteRegisterRange();
}

void MainWindow::copyRegisterRange()
{
    const auto* workspace = controller_.workspace();
    const std::vector<std::string> ids = selectedRegisterIds();
    if (workspace == nullptr || ids.empty()) {
        statusBar()->showMessage(
            QStringLiteral("Select one or more Register rows to copy their complete definitions"),
            6000);
        return;
    }
    const std::set<std::string, std::less<>> selected(ids.begin(), ids.end());
    const regmap::RegisterBlock* owner = nullptr;
    for (const auto& page : workspace->addressSpaces) {
        for (const auto& block : page.blocks) {
            const std::size_t matches = static_cast<std::size_t>(
                std::ranges::count_if(
                    block.registers, [&](const regmap::Register& reg) {
                        return selected.contains(reg.id);
                    }));
            if (matches == ids.size()) {
                owner = &block;
                break;
            }
            if (matches != 0) {
                statusBar()->showMessage(
                    QStringLiteral("A full Register range must come from one Register Block"),
                    7000);
                return;
            }
        }
        if (owner != nullptr) {
            break;
        }
    }
    if (owner == nullptr) {
        return;
    }

    copiedRegisters_.clear();
    for (const auto& reg : owner->registers) {
        if (selected.contains(reg.id)) {
            copiedRegisters_.push_back(reg);
        }
    }
    const auto payload =
        serializeRegisterRangeClipboard(
            copiedRegisters_);
    if (!payload) {
        statusBar()->showMessage(
            QStringLiteral(
                "Cannot copy the complete Register range"),
            6000);
        return;
    }
    auto* mimeData = new QMimeData;
    mimeData->setData(
        QString::fromLatin1(
            registerRangeClipboardMimeType),
        *payload);
    mimeData->setData(
        QString::fromLatin1(
            registerRangeClipboardCountMimeType),
        QByteArray::number(
            static_cast<qulonglong>(
                copiedRegisters_.size())));
    mimeData->setText(
        quantityLabel(
            copiedRegisters_.size(),
            QStringLiteral(
                "complete Register definition"),
            QStringLiteral(
                "complete Register definitions")));
    QApplication::clipboard()->setMimeData(
        mimeData);
    statusBar()->showMessage(
        QStringLiteral("Copied %1; use Ctrl+Shift+V to paste")
            .arg(quantityLabel(
                copiedRegisters_.size(),
                QStringLiteral("complete Register definition"),
                QStringLiteral("complete Register definitions"))),
        6000);
    updateEditActions();
}

void MainWindow::pasteRegisterRange()
{
    if (tableInteractionBlocked_ ||
        !commitActiveEditor()) {
        return;
    }
    const auto* workspace = controller_.workspace();
    if (workspace == nullptr) {
        statusBar()->showMessage(
            QStringLiteral("Open a project before pasting a Register range"),
            5000);
        return;
    }
    std::vector<regmap::Register> sourceRegisters =
        copiedRegisters_;
    const QMimeData* mimeData =
        QApplication::clipboard()->mimeData();
    if (mimeData != nullptr &&
        mimeData->hasFormat(
            QString::fromLatin1(
                registerRangeClipboardMimeType))) {
        auto clipboardRegisters =
            registerRangeFromClipboard(
                mimeData);
        if (!clipboardRegisters) {
            statusBar()->showMessage(
                QStringLiteral(
                    "Cannot paste: the complete Register clipboard data is invalid or incompatible"),
                7000);
            return;
        }
        sourceRegisters =
            std::move(*clipboardRegisters);
    }
    if (sourceRegisters.empty()) {
        statusBar()->showMessage(
            QStringLiteral("Copy a full Register range before pasting"), 5000);
        return;
    }

    const regmap::RegisterBlock* targetBlock =
        nullptr;
    std::string pageId = selectedAddressId_;
    if (!selectedRegisterId_.empty()) {
        for (const auto& page : workspace->addressSpaces) {
            for (const auto& block : page.blocks) {
                if (std::ranges::any_of(
                        block.registers, [&](const regmap::Register& reg) {
                            return reg.id == selectedRegisterId_;
                        })) {
                    targetBlock = &block;
                    pageId = page.id;
                    break;
                }
            }
            if (targetBlock != nullptr) {
                break;
            }
        }
    }
    if (targetBlock == nullptr) {
        targetBlock =
            findBlock(
                selectedBlockId_);
    }
    if (targetBlock == nullptr) {
        statusBar()->showMessage(
            QStringLiteral("Select a destination Register Block before pasting"), 6000);
        return;
    }

    std::uint64_t sourceFirst = std::numeric_limits<std::uint64_t>::max();
    std::uint64_t sourceEnd = 0;
    for (const auto& reg : sourceRegisters) {
        const auto extent = checkedRegisterExtent(reg);
        std::uint64_t end = 0;
        if (!extent || addOverflow(reg.offset, *extent, end)) {
            statusBar()->showMessage(
                QStringLiteral("The copied Register range has an invalid extent"), 7000);
            return;
        }
        sourceFirst = std::min(sourceFirst, reg.offset);
        sourceEnd = std::max(sourceEnd, end);
    }
    if (sourceEnd <= sourceFirst) {
        statusBar()->showMessage(QStringLiteral("The copied Register range is empty"), 5000);
        return;
    }

    const std::uint64_t span =
        sourceEnd - sourceFirst;
    constexpr std::uint64_t alignment = 4;
    std::uint64_t preferredOffset = 0;
    QString placement =
        QStringLiteral("from the first available Offset");
    if (const auto selected =
            std::ranges::find(
                targetBlock->registers,
                selectedRegisterId_,
                &regmap::Register::id);
        selected != targetBlock->registers.end()) {
        const auto extent =
            checkedRegisterExtent(*selected);
        if (!extent ||
            addOverflow(
                selected->offset, *extent,
                preferredOffset)) {
            statusBar()->showMessage(
                QStringLiteral(
                    "The selected destination Register has an invalid extent"),
                7000);
            return;
        }
        placement =
            QStringLiteral("after %1")
                .arg(fromUtf8(selected->name));
    }
    auto destinationFirst =
        availableRegisterRangeOffset(
            *targetBlock, preferredOffset, span,
            alignment);
    if (!destinationFirst && preferredOffset != 0) {
        destinationFirst =
            availableRegisterRangeOffset(
                *targetBlock, 0, span, alignment);
        if (destinationFirst) {
            placement =
                QStringLiteral(
                    "in the first available earlier gap");
        }
    }
    if (!destinationFirst) {
        statusBar()->showMessage(
            QStringLiteral(
                "No aligned %1-byte range is available in the destination Block")
                .arg(span),
            8000);
        return;
    }

    std::vector<regmap::Register> prepared;
    std::set<regmap::ObjectId, std::less<>> generatedIds;
    for (const auto& source : sourceRegisters) {
        regmap::Register copy = source;
        const std::uint64_t relativeOffset = source.offset - sourceFirst;
        if (addOverflow(*destinationFirst, relativeOffset, copy.offset)) {
            statusBar()->showMessage(
                QStringLiteral("The pasted Register range would overflow the Page address range"),
                7000);
            return;
        }
        copy.name = uniqueCopiedName(
            copy.name, [&](const std::string& candidate) {
                return std::ranges::any_of(
                           targetBlock->registers,
                           [&](const regmap::Register& reg) {
                               return reg.name == candidate;
                           }) ||
                    std::ranges::any_of(
                           prepared, [&](const regmap::Register& reg) {
                               return reg.name == candidate;
                           });
            });
        prepareCopiedRegister(*workspace, copy, generatedIds);
        prepared.push_back(std::move(copy));
    }

    regmap::Workspace candidate = *workspace;
    if (auto* block = regmap::findRegisterBlock(candidate, targetBlock->id)) {
        block->registers.insert(
            block->registers.end(), prepared.begin(), prepared.end());
        std::ranges::stable_sort(
            block->registers,
            [](const regmap::Register& left,
               const regmap::Register& right) {
                return left.offset < right.offset;
            });
    }
    if (!addressEditDoesNotWorsen(*workspace, candidate, targetBlock->id)) {
        statusBar()->showMessage(
            QStringLiteral(
                "The complete Register range does not fit the destination Block or would overlap an existing Register. No change was made."),
            9000);
        return;
    }
    if (!workspaceEditDoesNotWorsen(*workspace, candidate)) {
        statusBar()->showMessage(
            QStringLiteral(
                "The complete Register range contains an invalid contract or would worsen existing Problems. No change was made."),
            9000);
        return;
    }

    const std::string blockId = targetBlock->id;
    const std::string firstId = prepared.front().id;
    const std::size_t count = prepared.size();
    const bool clearsTagFilter =
        !selectedTagFilter_.empty() &&
        std::ranges::any_of(
            prepared,
            [this](const regmap::Register& reg) {
                return std::ranges::find(
                           reg.tags,
                           selectedTagFilter_) ==
                    reg.tags.end();
            });
    if (controller_.editWorkspace(
            QStringLiteral("Paste %1 complete Registers").arg(count),
            [blockId, prepared = std::move(prepared)](
                regmap::Workspace& target) mutable {
                if (auto* block = regmap::findRegisterBlock(target, blockId)) {
                    block->registers.insert(
                        block->registers.end(),
                        std::make_move_iterator(prepared.begin()),
                        std::make_move_iterator(prepared.end()));
                    std::ranges::stable_sort(
                        block->registers,
                        [](const regmap::Register& left,
                           const regmap::Register& right) {
                            return left.offset < right.offset;
                        });
                }
            })) {
        selectedAddressId_ = pageId;
        selectedBlockId_ = blockId;
        selectedRegisterId_ = firstId;
        if (clearsTagFilter) {
            selectedTagFilter_.clear();
        }
        refreshProject();
        selectRegister(firstId);
        statusBar()->showMessage(
            QStringLiteral("Pasted %1 %2 at Offset %3%4; Ctrl+Z to restore")
                .arg(quantityLabel(
                    count,
                    QStringLiteral("complete Register definition"),
                    QStringLiteral("complete Register definitions")))
                .arg(placement)
                .arg(hex(*destinationFirst))
                .arg(
                    clearsTagFilter
                        ? QStringLiteral(
                              "; Tag filter cleared to show the pasted Registers")
                        : QString{}),
            8000);
    }
}

void MainWindow::copyFieldRange()
{
    const auto* workspace = controller_.workspace();
    const std::vector<std::string> ids = selectedFieldIds();
    if (workspace == nullptr || ids.empty()) {
        statusBar()->showMessage(
            QStringLiteral("Select one or more Field rows to copy their complete definitions"),
            6000);
        return;
    }
    const auto* owner = findRegisterContainingField(*workspace, ids.front());
    const auto* siblings = owner == nullptr
        ? nullptr
        : fieldSiblings(owner->fields, ids.front());
    if (owner == nullptr || siblings == nullptr) {
        return;
    }
    const std::set<std::string, std::less<>> selected(ids.begin(), ids.end());
    if (std::ranges::count_if(
            *siblings, [&](const regmap::Field& field) {
                return selected.contains(field.id);
            }) != static_cast<std::ptrdiff_t>(ids.size())) {
        statusBar()->showMessage(
            QStringLiteral("A full Field range must contain Fields with the same parent"),
            7000);
        return;
    }

    copiedFields_.clear();
    for (const auto& field : *siblings) {
        if (selected.contains(field.id)) {
            copiedFields_.push_back(field);
        }
    }
    const auto payload =
        serializeFieldRangeClipboard(
            copiedFields_);
    if (!payload) {
        statusBar()->showMessage(
            QStringLiteral(
                "Cannot copy the complete Field range"),
            6000);
        return;
    }
    auto* mimeData = new QMimeData;
    mimeData->setData(
        QString::fromLatin1(
            fieldRangeClipboardMimeType),
        *payload);
    mimeData->setData(
        QString::fromLatin1(
            fieldRangeClipboardCountMimeType),
        QByteArray::number(
            static_cast<qulonglong>(
                copiedFields_.size())));
    mimeData->setText(
        quantityLabel(
            copiedFields_.size(),
            QStringLiteral(
                "complete Field definition"),
            QStringLiteral(
                "complete Field definitions")));
    QApplication::clipboard()->setMimeData(
        mimeData);
    statusBar()->showMessage(
        QStringLiteral("Copied %1; use Ctrl+Shift+V to paste")
            .arg(quantityLabel(
                copiedFields_.size(),
                QStringLiteral("complete Field definition"),
                QStringLiteral("complete Field definitions"))),
        6000);
    updateEditActions();
}

void MainWindow::pasteFieldRange()
{
    if (tableInteractionBlocked_ ||
        !commitActiveEditor()) {
        return;
    }
    const auto* workspace = controller_.workspace();
    const auto* reg =
        findRegister(
            openFieldsRegisterId_
                    .empty()
                ? selectedRegisterId_
                : openFieldsRegisterId_);
    if (workspace == nullptr || reg == nullptr ||
        reg->reserved || reg->type != regmap::FieldType::structure) {
        statusBar()->showMessage(
            QStringLiteral("Open a field-type Register and copy a full Field range before pasting"),
            7000);
        return;
    }
    std::vector<regmap::Field> sourceFields =
        copiedFields_;
    const QMimeData* mimeData =
        QApplication::clipboard()->mimeData();
    if (mimeData != nullptr &&
        mimeData->hasFormat(
            QString::fromLatin1(
                fieldRangeClipboardMimeType))) {
        auto clipboardFields =
            fieldRangeFromClipboard(
                mimeData);
        if (!clipboardFields) {
            statusBar()->showMessage(
                QStringLiteral(
                    "Cannot paste: the complete Field clipboard data is invalid or incompatible"),
                7000);
            return;
        }
        sourceFields =
            std::move(*clipboardFields);
    }
    if (sourceFields.empty()) {
        statusBar()->showMessage(
            QStringLiteral(
                "Copy a full Field range before pasting"),
            5000);
        return;
    }

    const regmap::Field* parent = selectedFieldId_.empty()
        ? nullptr
        : parentFieldOf(reg->fields, selectedFieldId_);
    const std::vector<regmap::Field>* siblings = selectedFieldId_.empty()
        ? &reg->fields
        : fieldSiblings(reg->fields, selectedFieldId_);
    if (siblings == nullptr) {
        siblings = &reg->fields;
        parent = nullptr;
    }
    const std::uint64_t containerWidth = parent == nullptr
        ? reg->width
        : parent->width();

    std::uint32_t sourceFirst = std::numeric_limits<std::uint32_t>::max();
    std::uint32_t sourceLast = 0;
    for (const auto& field : sourceFields) {
        if (field.msb < field.lsb) {
            statusBar()->showMessage(
                QStringLiteral("The copied Field range has invalid bit geometry"), 7000);
            return;
        }
        sourceFirst = std::min(sourceFirst, field.lsb);
        sourceLast = std::max(sourceLast, field.msb);
    }
    const std::uint64_t span =
        static_cast<std::uint64_t>(sourceLast) - sourceFirst + 1U;
    std::uint64_t preferredLsb = 0;
    QString placement =
        QStringLiteral("in the first available bit range");
    if (!selectedFieldId_.empty()) {
        const auto selected =
            std::ranges::find(
                *siblings, selectedFieldId_,
                &regmap::Field::id);
        if (selected != siblings->end()) {
            preferredLsb =
                static_cast<std::uint64_t>(
                    selected->msb) +
                1U;
            placement =
                QStringLiteral("after %1")
                    .arg(fromUtf8(selected->name));
        }
    }
    auto destinationFirst = availableFieldLsb(
        *siblings, span, containerWidth,
        preferredLsb);
    if (!destinationFirst && preferredLsb != 0) {
        destinationFirst = availableFieldLsb(
            *siblings, span, containerWidth);
        if (destinationFirst) {
            placement =
                QStringLiteral(
                    "in the first available earlier bit range");
        }
    }
    if (!destinationFirst) {
        statusBar()->showMessage(
            QStringLiteral(
                "No contiguous %1-bit range remains in the destination Field container")
                .arg(span),
            8000);
        return;
    }

    std::uint64_t containerAbsoluteLsb = 0;
    if (parent != nullptr) {
        const auto absolute = fieldAbsoluteLsb(reg->fields, parent->id);
        if (!absolute) {
            statusBar()->showMessage(
                QStringLiteral("The destination compound Field has invalid geometry"), 7000);
            return;
        }
        containerAbsoluteLsb = *absolute;
    }

    std::vector<regmap::Field> prepared;
    std::set<regmap::ObjectId, std::less<>> generatedIds;
    for (const auto& source : sourceFields) {
        regmap::Field copy = source;
        copy.lsb = static_cast<std::uint32_t>(
            static_cast<std::uint64_t>(*destinationFirst) +
            (source.lsb - sourceFirst));
        copy.msb = static_cast<std::uint32_t>(
            static_cast<std::uint64_t>(*destinationFirst) +
            (source.msb - sourceFirst));
        copy.name = uniqueCopiedName(
            copy.name, [&](const std::string& candidate) {
                return std::ranges::any_of(
                           *siblings, [&](const regmap::Field& field) {
                               return field.name == candidate;
                           }) ||
                    std::ranges::any_of(
                           prepared, [&](const regmap::Field& field) {
                               return field.name == candidate;
                           });
            });
        prepareCopiedField(*workspace, copy, generatedIds);
        refreshFieldResets(copy, reg->resetValue, containerAbsoluteLsb);
        prepared.push_back(std::move(copy));
    }

    const std::string parentId = parent == nullptr ? std::string{} : parent->id;
    const std::string registerId = reg->id;
    regmap::Workspace candidate = *workspace;
    if (parentId.empty()) {
        if (auto* target = regmap::findRegister(candidate, registerId)) {
            target->fields.insert(
                target->fields.end(), prepared.begin(), prepared.end());
        }
    } else if (auto* target = regmap::findField(candidate, parentId)) {
        target->members.insert(
            target->members.end(), prepared.begin(), prepared.end());
    }
    if (!workspaceEditDoesNotWorsen(*workspace, candidate)) {
        statusBar()->showMessage(
            QStringLiteral(
                "The complete Field range would create an overlap or invalid Reset, Enum, Range, Access, or member layout. No change was made."),
            9000);
        return;
    }

    const std::string firstId = prepared.front().id;
    const std::size_t count = prepared.size();
    if (controller_.editWorkspace(
            QStringLiteral("Paste %1 complete Fields").arg(count),
            [registerId, parentId, prepared = std::move(prepared)](
                regmap::Workspace& target) mutable {
                if (parentId.empty()) {
                    if (auto* reg = regmap::findRegister(target, registerId)) {
                        reg->fields.insert(
                            reg->fields.end(),
                            std::make_move_iterator(prepared.begin()),
                            std::make_move_iterator(prepared.end()));
                    }
                } else if (auto* parent = regmap::findField(target, parentId)) {
                    parent->members.insert(
                        parent->members.end(),
                        std::make_move_iterator(prepared.begin()),
                        std::make_move_iterator(prepared.end()));
                }
            })) {
        selectedRegisterId_ = registerId;
        openFieldsRegisterId_ = registerId;
        selectedFieldId_ = firstId;
        refreshProject();
        selectRegister(registerId);
        selectField(firstId);
        statusBar()->showMessage(
            QStringLiteral("Pasted %1 %2 at bits %3:%4; Ctrl+Z to restore")
                .arg(quantityLabel(
                    count,
                    QStringLiteral("complete Field definition"),
                    QStringLiteral("complete Field definitions")))
                .arg(placement)
                .arg(static_cast<std::uint64_t>(*destinationFirst) + span - 1U)
                .arg(*destinationFirst),
            8000);
    }
}
void MainWindow::showRegisterContextMenu(const QPoint& position)
{
    if (tableInteractionBlocked_ ||
        !commitActiveEditor()) {
        return;
    }
    const QModelIndex index = registerView_->indexAt(position);
    if (!index.isValid()) {
        return;
    }
    if (index.data(addRowRole).toBool()) {
        const std::unique_ptr<QMenu> ownedMenu(WorkbenchControls::menu(this));
        QMenu& menu = *ownedMenu;
        menu.setObjectName(
            QStringLiteral(
                "registerAddRowContextMenu"));
        QAction* add =
            menu.addAction(
                QStringLiteral("Add Register"));
        add->setObjectName(
            QStringLiteral(
                "addRegisterContextAction"));
        if (menu.exec(
                registerView_->viewport()
                    ->mapToGlobal(
                        position)) == add) {
            addRegister();
        }
        return;
    }
    const QModelIndex contextCurrent =
        prepareContextSelection(
            registerView_, index);
    registerView_->selectionModel()
        ->setCurrentIndex(
            contextCurrent,
            QItemSelectionModel::
                NoUpdate);
    lastCommandView_ =
        registerView_;
    updateEditActions();
    const auto* reg = findRegister(selectedRegisterId_);
    if (reg == nullptr) {
        return;
    }

    const std::unique_ptr<QMenu> ownedMenu(WorkbenchControls::menu(this));
    QMenu& menu = *ownedMenu;
    menu.setObjectName(
        QStringLiteral("registerContextMenu"));
    menu.setToolTipsVisible(true);
    addObjectContextActions(menu, reg->id, reg->source);
    menu.addAction(copyAction_);
    menu.addAction(pasteAction_);
    menu.addSeparator();
    QAction* openContainingBlock =
        nullptr;
    const auto* workspace =
        controller_.workspace();
    const auto* containingBlock =
        workspace == nullptr
        ? nullptr
        : registerBlockContaining(
              *workspace,
              reg->id);
    if (containingBlock !=
            nullptr &&
        selectedBlockId_ !=
            containingBlock->id) {
        openContainingBlock =
            menu.addAction(
                QStringLiteral(
                    "Open Register Block %1")
                    .arg(
                        fromUtf8(
                            containingBlock
                                ->name)));
        openContainingBlock
            ->setObjectName(
                QStringLiteral(
                    "openContainingBlockAction"));
        openContainingBlock
            ->setToolTip(
                QStringLiteral(
                    "Open this Register's Block and keep the Register selected"));
        menu.addSeparator();
    }
    QAction* openDetails = nullptr;
    if (registerModel_
            ->index(
                index.row(),
                registerFieldsColumn)
            .data(openFieldsRole)
            .toBool()) {
        const bool detailsOpen =
            openFieldsRegisterId_ ==
                reg->id &&
            WorkbenchControls::panelRequestedVisible(fieldPanel_);
        openDetails =
            menu.addAction(
                QStringLiteral(
                    "%1 %2 Details")
                    .arg(
                        detailsOpen
                            ? QStringLiteral(
                                  "Close")
                            : QStringLiteral(
                                  "Open"),
                        reg->type ==
                                regmap::FieldType::
                                    structure
                            ? QStringLiteral(
                                  "Field")
                            : QStringLiteral(
                                  "Enum")));
        openDetails->setObjectName(
            QStringLiteral(
                "openRegisterDetailsAction"));
        menu.addSeparator();
    }
    QAction* duplicate =
        menu.addAction(QStringLiteral("Duplicate Register"));
    duplicate->setObjectName(QStringLiteral("duplicateRegisterAction"));
    duplicate->setShortcut(
        QKeySequence(QStringLiteral("Ctrl+D")));
    duplicate->setShortcutContext(Qt::WidgetShortcut);
    const std::vector<std::string> selectedIds =
        selectedRegisterIds();
    const std::size_t selectedCount =
        selectedIds.size();
    const bool oneRegisterBlock =
        controller_.workspace() !=
            nullptr &&
        sharedRegisterParent(
            *controller_.workspace(),
            selectedIds) !=
            nullptr;
    if (selectedCount > 1) {
        duplicate->setText(
            QStringLiteral(
                "Duplicate Current Register"));
        if (openDetails != nullptr) {
            QString text =
                openDetails->text();
            text.replace(
                QStringLiteral("Open "),
                QStringLiteral(
                    "Open Current "));
            text.replace(
                QStringLiteral("Close "),
                QStringLiteral(
                    "Close Current "));
            openDetails->setText(text);
        }
    }
    QAction* batch = menu.addAction(
        QStringLiteral("Batch Edit %1...")
            .arg(quantityLabel(
                selectedCount,
                QStringLiteral("Register"),
                QStringLiteral("Registers"))));
    batch->setObjectName(QStringLiteral("batchEditRegistersContextAction"));
    batch->setEnabled(selectedCount > 1);
    QAction* copyRange = menu.addAction(
        QStringLiteral("Copy %1")
            .arg(quantityLabel(
                selectedCount,
                QStringLiteral("Full Register"),
                QStringLiteral("Full Registers"))));
    copyRange->setObjectName(QStringLiteral("copyRegisterRangeContextAction"));
    copyRange->setEnabled(
        oneRegisterBlock);
    if (!oneRegisterBlock) {
        menu.setToolTipsVisible(
            true);
        copyRange->setToolTip(
            QStringLiteral(
                "Selected Registers span multiple Blocks"));
    }
    QAction* pasteRange = menu.addAction(QStringLiteral("Paste Full Register Range"));
    pasteRange->setObjectName(QStringLiteral("pasteRegisterRangeContextAction"));
    const std::size_t availablePasteCount =
        registerRangeClipboardPresent_
        ? (registerRangeClipboardValid_
               ? registerRangeClipboardCount_
               : 0U)
        : copiedRegisters_.size();
    pasteRange->setEnabled(
        availablePasteCount != 0);
    const auto* pasteBlock =
        controller_.workspace() ==
                nullptr
            ? nullptr
            : registerBlockContaining(
                  *controller_
                       .workspace(),
                  reg->id);
    if (!pasteRange->isEnabled()) {
        menu.setToolTipsVisible(
            true);
        pasteRange->setToolTip(
            registerRangeClipboardPresent_ &&
                    !registerRangeClipboardValid_
                ? QStringLiteral(
                      "The clipboard contains an invalid or incompatible complete Register range")
                : QStringLiteral(
                      "Copy a complete Register range first"));
    } else if (pasteBlock != nullptr) {
        pasteRange->setToolTip(
            QStringLiteral(
                "Paste into Block %1 after the current Register when space permits")
                .arg(
                    fromUtf8(
                        pasteBlock
                            ->name)));
    }
    menu.addAction(
        moveRegistersUpAction_);
    menu.addAction(
        moveRegistersDownAction_);
    const std::size_t fixedCount =
        static_cast<std::size_t>(
            std::ranges::count_if(
                selectedIds,
                [workspace = controller_.workspace()](
                    const std::string& id) {
                    const auto* selected =
                        workspace == nullptr
                        ? nullptr
                        : regmap::findRegister(
                              *workspace, id);
                    return selected != nullptr &&
                        selected->addressFixed;
                }));
    QAction* fixed = menu.addAction(
        fixedCount == selectedCount
            ? QStringLiteral(
                  "Make Selected Addresses Movable")
            : QStringLiteral(
                  "Fix Selected Addresses"));
    fixed->setObjectName(QStringLiteral("toggleFixedAddressContextAction"));
    const bool alreadyFavorite =
        std::ranges::find(
            favoriteObjectIds_,
            reg->id) !=
        favoriteObjectIds_.end();
    QAction* favorite =
        menu.addAction(
            alreadyFavorite
                ? (selectedCount > 1
                       ? QStringLiteral(
                             "Remove Current Register from Favorites")
                       : QStringLiteral(
                             "Remove from Favorites"))
                : (selectedCount > 1
                       ? QStringLiteral(
                             "Add Current Register to Favorites")
                : QStringLiteral(
                      "Add to Favorites")));
    favorite->setObjectName(
        QStringLiteral(
            "toggleRegisterFavoriteContextAction"));
    QAction* editTags =
        menu.addAction(
            selectedCount > 1
                ? QStringLiteral(
                      "Edit Current Register Tags…")
                : QStringLiteral(
                      "Edit Tags…"));
    editTags->setObjectName(
        QStringLiteral("editRegisterTagsContextAction"));
    menu.addSeparator();
    QAction* reserve =
        menu.addAction(
            selectedCount > 1
                ? QStringLiteral(
                      "Set Current Register to Reserved (Keep Offset)")
                : QStringLiteral(
                      "Set to Reserved (Keep Offset)"));
    reserve->setObjectName(QStringLiteral("reserveRegisterAction"));
    reserve->setFont(
        fontWithWeight(QFont::DemiBold));
    QPixmap reserveIcon(10, 10);
    reserveIcon.fill(
        WorkbenchTheme::currentTokens()
            .reserved);
    reserve->setIcon(QIcon(reserveIcon));
    reserve->setEnabled(!reg->reserved);
    QAction* removeAndShift =
        menu.addAction(
            selectedCount > 1
                ? QStringLiteral(
                      "Delete %1 Selected Registers and Compact Offsets…")
                      .arg(
                          selectedCount)
                : QStringLiteral(
                      "Delete and Shift Following Registers…"));
    removeAndShift->setObjectName(
        QStringLiteral("deleteAndShiftRegisterContextAction"));
    removeAndShift->setEnabled(
        selectedCount <= 1 ||
        oneRegisterBlock);
    if (!removeAndShift
             ->isEnabled()) {
        menu.setToolTipsVisible(
            true);
        removeAndShift->setToolTip(
            QStringLiteral(
                "Selected Registers span multiple Blocks"));
    }
    QAction* chosen = menu.exec(registerView_->viewport()->mapToGlobal(position));
    lastCommandView_ =
        registerView_;
    updateEditActions();
    if (chosen == nullptr) {
        const std::string
            fieldsRegisterAtClose =
                openFieldsRegisterId_;
        QTimer::singleShot(
            0,
            registerView_,
            [this,
             view = registerView_,
             fieldsRegisterAtClose] {
                if (openFieldsRegisterId_ !=
                    fieldsRegisterAtClose) {
                    return;
                }
                if (QApplication::
                        activePopupWidget() !=
                    nullptr) {
                    return;
                }
                QWidget* focus =
                    QApplication::
                        focusWidget();
                if (focus != nullptr &&
                    focus !=
                        view->window() &&
                    !focusBelongsToWidgetIncludingPopup(
                        focus,
                        view)) {
                    return;
                }
                view->window()
                    ->activateWindow();
                view->setFocus(
                    Qt::
                        OtherFocusReason);
                lastCommandView_ =
                    view;
                updateEditActions();
            });
        return;
    }
    if (openContainingBlock !=
            nullptr &&
        chosen ==
            openContainingBlock) {
        openRegisterLocationAt(
            registerModel_->index(
                index.row(),
                registerLocationColumn));
        return;
    }
    if (openDetails != nullptr &&
        chosen == openDetails) {
        openFieldsForRegister(
            reg->id, true);
        return;
    }
    if (chosen == batch) {
        batchEditSelectedRegisters();
        return;
    }
    if (chosen == copyRange) {
        copyRegisterRange();
        return;
    }
    if (chosen == pasteRange) {
        pasteRegisterRange();
        return;
    }
    if (chosen == fixed) {
        toggleSelectedRegisterFixed();
        return;
    }
    if (chosen == favorite) {
        activeNavigationObjectId_ =
            reg->id;
        toggleFavoriteObject();
        return;
    }
    if (chosen == editTags) {
        editRegisterTags(registerModel_->index(index.row(), registerTagsColumn));
    } else if (chosen == duplicate) {
        duplicateSelectedRegister();
    } else if (chosen == reserve) {
        convertSelectedRegisterToReserved();
    } else if (chosen == removeAndShift) {
        deleteSelectedRegisterAndShift();
    }
}

void MainWindow::duplicateSelectedField()
{
    const auto* workspace = controller_.workspace();
    if (workspace == nullptr || selectedFieldId_.empty()) {
        return;
    }

    const auto* reg =
        findRegisterContainingField(*workspace, selectedFieldId_);
    const auto* source =
        reg == nullptr
            ? nullptr
            : findFieldRecursive(reg->fields, selectedFieldId_);
    const auto* siblings =
        reg == nullptr
            ? nullptr
            : fieldSiblings(reg->fields, selectedFieldId_);
    const auto* parent =
        reg == nullptr
            ? nullptr
            : parentFieldOf(reg->fields, selectedFieldId_);
    if (reg == nullptr || source == nullptr || siblings == nullptr) {
        statusBar()->showMessage(
            QStringLiteral(
                "The selected Field no longer exists; reopen the menu and try again"),
            5000);
        return;
    }

    const std::uint64_t containerWidth =
        parent == nullptr ? reg->width : parent->width();
    const auto targetLsb =
        availableFieldLsb(*siblings, source->width(), containerWidth);
    const QString containerLabel =
        parent == nullptr
            ? QStringLiteral("Register %1").arg(fromUtf8(reg->name))
            : QStringLiteral("compound Field %1")
                  .arg(fromUtf8(parent->name));
    if (!targetLsb) {
        statusBar()->showMessage(
            QStringLiteral(
                "Cannot duplicate Field %1: no contiguous %2-bit free range "
                "remains in %3. Move or narrow Fields, or increase the "
                "containing width; no change was made.")
                .arg(fromUtf8(source->name))
                .arg(source->width())
                .arg(containerLabel),
            9000);
        return;
    }

    std::uint64_t containerAbsoluteLsb = 0;
    if (parent != nullptr) {
        const auto absolute =
            fieldAbsoluteLsb(reg->fields, parent->id);
        if (!absolute) {
            statusBar()->showMessage(
                QStringLiteral(
                    "Cannot duplicate Field %1: its compound Field position "
                    "is invalid; repair the Field layout first.")
                    .arg(fromUtf8(source->name)),
                8000);
            return;
        }
        containerAbsoluteLsb = *absolute;
    }

    regmap::Field copy = *source;
    copy.name = uniqueCopiedName(
        copy.name, [&](const std::string& candidate) {
            return std::ranges::any_of(
                *siblings, [&](const regmap::Field& field) {
                    return field.name == candidate;
                });
        });
    copy.lsb = *targetLsb;
    copy.msb = static_cast<std::uint32_t>(
        static_cast<std::uint64_t>(*targetLsb) +
        source->width() - 1);
    std::set<regmap::ObjectId, std::less<>> generatedIds;
    prepareCopiedField(*workspace, copy, generatedIds);
    refreshFieldResets(copy, reg->resetValue, containerAbsoluteLsb);
    const bool resetAdapted = copy.resetValue != source->resetValue;

    const std::string registerId = reg->id;
    const std::string parentId =
        parent == nullptr ? std::string{} : parent->id;
    regmap::Workspace candidate = *workspace;
    if (parentId.empty()) {
        if (auto* candidateRegister =
                regmap::findRegister(candidate, registerId)) {
            candidateRegister->fields.push_back(copy);
        }
    } else if (auto* candidateParent =
                   regmap::findField(candidate, parentId)) {
        candidateParent->members.push_back(copy);
    }
    if (!workspaceEditDoesNotWorsen(*workspace, candidate)) {
        statusBar()->showMessage(
            QStringLiteral(
                "Cannot duplicate Field %1 at bits %2:%3: its access, Reset, "
                "Enum values, Range, or Members would be invalid there; no "
                "change was made.")
                .arg(fromUtf8(source->name))
                .arg(copy.msb)
                .arg(copy.lsb),
            9000);
        return;
    }

    const std::string newId = copy.id;
    const QString sourceName = fromUtf8(source->name);
    const QString copyName = fromUtf8(copy.name);
    const std::uint32_t copyMsb = copy.msb;
    const std::uint32_t copyLsb = copy.lsb;
    if (controller_.editWorkspace(
            QStringLiteral("Duplicate field %1").arg(sourceName),
            [registerId, parentId, copy = std::move(copy)](
                regmap::Workspace& target) mutable {
                if (parentId.empty()) {
                    if (auto* targetRegister =
                            regmap::findRegister(target, registerId)) {
                        targetRegister->fields.push_back(
                            std::move(copy));
                    }
                } else if (auto* targetParent =
                               regmap::findField(target, parentId)) {
                    targetParent->members.push_back(
                        std::move(copy));
                }
            })) {
        selectedRegisterId_ = registerId;
        openFieldsRegisterId_ = registerId;
        selectedFieldId_ = newId;
        refreshProject();
        selectRegister(registerId);
        selectField(newId);
        statusBar()->showMessage(
            QStringLiteral(
                "Duplicated Field %1 as %2 at bits %3:%4%5; Ctrl+Z to restore")
                .arg(sourceName, copyName)
                .arg(copyMsb)
                .arg(copyLsb)
                .arg(resetAdapted
                         ? QStringLiteral(
                               "; Reset adapted to destination bits")
                         : QString{}),
            8000);
    }
}

void MainWindow::showFieldContextMenu(const QPoint& position)
{
    if (tableInteractionBlocked_ ||
        !commitActiveEditor()) {
        return;
    }
    const QModelIndex index = fieldView_->indexAt(position);
    if (!index.isValid()) {
        return;
    }
    if (index.data(addRowRole).toBool()) {
        const std::unique_ptr<QMenu> ownedMenu(WorkbenchControls::menu(this));
        QMenu& menu = *ownedMenu;
        menu.setObjectName(
            QStringLiteral(
                "fieldAddRowContextMenu"));
        QAction* add =
            menu.addAction(
                QStringLiteral("Add Field"));
        add->setObjectName(
            QStringLiteral(
                "addFieldContextAction"));
        if (menu.exec(
                fieldView_->viewport()
                    ->mapToGlobal(
                        position)) == add) {
            addField();
        }
        return;
    }
    const QModelIndex contextCurrent =
        prepareContextSelection(
            fieldView_, index);
    fieldView_->selectionModel()
        ->setCurrentIndex(
            contextCurrent,
            QItemSelectionModel::
                NoUpdate);
    lastCommandView_ =
        fieldView_;
    updateEditActions();
    const auto* workspace = controller_.workspace();
    const auto* field =
        workspace == nullptr ? nullptr : regmap::findField(*workspace, selectedFieldId_);
    if (field == nullptr) {
        return;
    }

    const std::unique_ptr<QMenu> ownedMenu(WorkbenchControls::menu(this));
    QMenu& menu = *ownedMenu;
    menu.setObjectName(
        QStringLiteral("fieldContextMenu"));
    menu.setToolTipsVisible(true);
    addObjectContextActions(menu, field->id, field->source);
    menu.addAction(copyAction_);
    menu.addAction(pasteAction_);
    menu.addSeparator();
    QAction* duplicate =
        menu.addAction(QStringLiteral("Duplicate Field"));
    duplicate->setObjectName(
        QStringLiteral("duplicateFieldAction"));
    duplicate->setShortcut(
        QKeySequence(QStringLiteral("Ctrl+D")));
    duplicate->setShortcutContext(Qt::WidgetShortcut);
    const std::vector<std::string>
        selectedIds =
            selectedFieldIds();
    const std::size_t selectedCount =
        selectedIds.size();
    const auto* commonFields =
        workspace == nullptr
        ? nullptr
        : sharedFieldParent(
              *workspace,
              selectedIds);
    const bool oneFieldParent =
        commonFields != nullptr;
    const bool removesAllMembers =
        workspace != nullptr &&
        commonFields != nullptr &&
        selectedCount > 1 &&
        selectedCount ==
            commonFields->size() &&
        parentFieldOf(
            *workspace,
            selectedIds.front()) !=
            nullptr;
    if (selectedCount > 1) {
        duplicate->setText(
            QStringLiteral(
                "Duplicate Current Field"));
    }
    QAction* batch = menu.addAction(
        QStringLiteral("Batch Edit %1...")
            .arg(quantityLabel(
                selectedCount,
                QStringLiteral("Field"),
                QStringLiteral("Fields"))));
    batch->setObjectName(
        QStringLiteral("batchEditFieldsContextAction"));
    batch->setEnabled(selectedCount > 1);
    QAction* copyRange = menu.addAction(
        QStringLiteral("Copy %1")
            .arg(quantityLabel(
                selectedCount,
                QStringLiteral("Full Field"),
                QStringLiteral("Full Fields"))));
    copyRange->setObjectName(QStringLiteral("copyFieldRangeContextAction"));
    copyRange->setEnabled(
        oneFieldParent);
    if (!oneFieldParent) {
        menu.setToolTipsVisible(
            true);
        copyRange->setToolTip(
            QStringLiteral(
                "Selected Fields have different parents"));
    }
    const auto* ownerRegister =
        workspace == nullptr
        ? nullptr
        : findRegisterContainingField(
              *workspace,
              field->id);
    QAction* pasteRange = menu.addAction(QStringLiteral("Paste Full Field Range"));
    pasteRange->setObjectName(QStringLiteral("pasteFieldRangeContextAction"));
    const std::size_t availablePasteCount =
        fieldRangeClipboardPresent_
        ? (fieldRangeClipboardValid_
               ? fieldRangeClipboardCount_
               : 0U)
        : copiedFields_.size();
    pasteRange->setEnabled(
        availablePasteCount != 0);
    if (!pasteRange->isEnabled()) {
        menu.setToolTipsVisible(
            true);
        pasteRange->setToolTip(
            fieldRangeClipboardPresent_ &&
                    !fieldRangeClipboardValid_
                ? QStringLiteral(
                      "The clipboard contains an invalid or incompatible complete Field range")
                : QStringLiteral(
                      "Copy a complete Field range first"));
    } else if (ownerRegister !=
               nullptr) {
        const auto* pasteParent =
            ownerRegister == nullptr
            ? nullptr
            : parentFieldOf(
                  ownerRegister->fields,
                  field->id);
        pasteRange->setToolTip(
            pasteParent != nullptr
                ? QStringLiteral(
                      "Paste into compound Field %1 after the current Member when space permits")
                      .arg(
                          fromUtf8(
                              pasteParent
                                  ->name))
                : QStringLiteral(
                      "Paste into Register %1 after the current Field when space permits")
                      .arg(
                          fromUtf8(
                              ownerRegister
                                  ->name)));
    }
    const bool topLevelField =
        ownerRegister != nullptr &&
        std::ranges::any_of(
            ownerRegister->fields,
            [field](const regmap::Field& candidate) {
                return candidate.id ==
                    field->id;
            });
    QAction* moveTowardMsb =
        menu.addAction(
            selectedCount > 1
                ? QStringLiteral(
                      "Move Current Field 1 Bit toward MSB")
                : QStringLiteral(
                      "Move Field 1 Bit toward MSB"));
    moveTowardMsb->setObjectName(
        QStringLiteral(
            "moveFieldTowardMsbContextAction"));
    moveTowardMsb->setShortcut(
        QKeySequence(
            QStringLiteral(
                "Alt+Left")));
    moveTowardMsb->setEnabled(
        topLevelField);
    QAction* moveTowardLsb =
        menu.addAction(
            selectedCount > 1
                ? QStringLiteral(
                      "Move Current Field 1 Bit toward LSB")
                : QStringLiteral(
                      "Move Field 1 Bit toward LSB"));
    moveTowardLsb->setObjectName(
        QStringLiteral(
            "moveFieldTowardLsbContextAction"));
    moveTowardLsb->setShortcut(
        QKeySequence(
            QStringLiteral(
                "Alt+Right")));
    moveTowardLsb->setEnabled(
        topLevelField);
    menu.addSeparator();
    QMenu* typeMenu =
        WorkbenchControls::addMenu(&menu,
            selectedCount > 1
                ? QStringLiteral(
                      "Set Current Field Type")
                : QStringLiteral(
                      "Set Type"));
    typeMenu->setObjectName(
        QStringLiteral("setFieldTypeContextMenu"));
    for (const auto& type : valueTypeChoices()) {
        QAction* action = typeMenu->addAction(type);
        action->setData(type);
    }
    QAction* addEnum =
        menu.addAction(
            selectedCount > 1
                ? QStringLiteral(
                      "Add Enum Value to Current Field")
                : QStringLiteral(
                      "Add Enum Value"));
    addEnum->setObjectName(
        QStringLiteral("addFieldEnumValueContextAction"));
    QAction* addMember =
        menu.addAction(
            selectedCount > 1
                ? QStringLiteral(
                      "Add Member to Current Field")
                : QStringLiteral(
                      "Add Member Field"));
    addMember->setObjectName(QStringLiteral("addMemberFieldAction"));
    addMember->setEnabled(field->type == regmap::FieldType::structure);
    menu.addSeparator();
    QAction* remove =
        menu.addAction(
            selectedCount > 1
                ? QStringLiteral(
                      "Delete %1 Selected Fields")
                      .arg(
                          selectedCount)
                : QStringLiteral(
                      "Delete Field"));
    remove->setObjectName(
        QStringLiteral("deleteFieldContextAction"));
    remove->setEnabled(
        (selectedCount <= 1 ||
         oneFieldParent) &&
        !removesAllMembers);
    if (!remove->isEnabled()) {
        menu.setToolTipsVisible(
            true);
        remove->setToolTip(
            removesAllMembers
                ? QStringLiteral(
                      "A compound Field must retain at least one Member")
                : QStringLiteral(
                      "Selected Fields have different parents"));
    }
    QAction* chosen = menu.exec(fieldView_->viewport()->mapToGlobal(position));
    lastCommandView_ =
        fieldView_;
    updateEditActions();
    if (chosen == nullptr) {
        const std::string
            fieldsRegisterAtClose =
                openFieldsRegisterId_;
        QTimer::singleShot(
            0,
            fieldView_,
            [this,
             view = fieldView_,
             fieldsRegisterAtClose] {
                if (openFieldsRegisterId_ !=
                    fieldsRegisterAtClose) {
                    return;
                }
                if (QApplication::
                        activePopupWidget() !=
                    nullptr) {
                    return;
                }
                QWidget* focus =
                    QApplication::
                        focusWidget();
                if (focus != nullptr &&
                    focus !=
                        view->window() &&
                    !focusBelongsToWidgetIncludingPopup(
                        focus,
                        view)) {
                    return;
                }
                view->window()
                    ->activateWindow();
                view->setFocus(
                    Qt::
                        OtherFocusReason);
                lastCommandView_ =
                    view;
                updateEditActions();
            });
        return;
    }
    if (chosen == batch) {
        batchEditSelectedFields();
        return;
    }
    if (chosen == copyRange) {
        copyFieldRange();
        return;
    }
    if (chosen == pasteRange) {
        pasteFieldRange();
        return;
    }
    if (chosen == moveTowardMsb) {
        moveSelectedFieldBy(1);
        return;
    }
    if (chosen == moveTowardLsb) {
        moveSelectedFieldBy(-1);
        return;
    }
    if (chosen == duplicate) {
        duplicateSelectedField();
    } else if (chosen->data().isValid()) {
        applyPropertyEdit(selectedFieldId_, "type", chosen->data().toString());
    } else if (chosen == addEnum) {
        addEnumValue();
    } else if (chosen == addMember) {
        addSubfield();
    } else if (chosen == remove) {
        deleteSelection();
    }
}

void MainWindow::convertSelectedRegisterToReserved()
{
    const auto* reg = findRegister(selectedRegisterId_);
    if (reg == nullptr || reg->reserved) {
        return;
    }
    const std::string registerId = reg->id;
    const std::string reservedName =
        (QStringLiteral("RESERVED_%1").arg(hex(reg->offset).mid(2).toUpper()))
            .toUtf8()
            .toStdString();
    const std::size_t fieldCount = fieldTreeSize(reg->fields);
    const std::size_t enumValueCount = reg->enumValues.size();
    const std::size_t rangeBoundCount =
        static_cast<std::size_t>(reg->minimumValue.has_value()) +
        reg->maximumValue.has_value();
    const std::size_t nonZeroValueCount =
        static_cast<std::size_t>(
            reg->initialValue.has_value() && !reg->initialValue->isZero()) +
        static_cast<std::size_t>(
            reg->resetValue.has_value() && !reg->resetValue->isZero());
    const bool replacesDescription =
        !reg->description.empty() &&
        reg->description != "Reserved address slot.";
    QStringList impacts;
    if (fieldCount != 0) {
        impacts << (
            fieldCount == 1
                ? QStringLiteral("1 Field and its definition")
                : QStringLiteral("%1 Fields/Members and their definitions")
                      .arg(fieldCount));
    }
    if (enumValueCount != 0) {
        impacts << (
            enumValueCount == 1
                ? QStringLiteral("1 Register Enum value")
                : QStringLiteral("%1 Register Enum values").arg(enumValueCount));
    }
    if (rangeBoundCount != 0) {
        impacts << (
            rangeBoundCount == 1
                ? QStringLiteral("1 Range bound")
                : QStringLiteral("%1 Range bounds").arg(rangeBoundCount));
    }
    if (nonZeroValueCount != 0) {
        impacts << (
            nonZeroValueCount == 1
                ? QStringLiteral("1 non-zero Initial/Reset value")
                : QStringLiteral("%1 non-zero Initial/Reset values")
                      .arg(nonZeroValueCount));
    }
    if (replacesDescription) {
        impacts << QStringLiteral("the Register description");
    }
    if (!impacts.empty()) {
        const auto answer = QMessageBox::warning(
            this, QStringLiteral("Set Register to Reserved"),
            QStringLiteral(
                "Set Register %1 at offset %2 to Reserved?\n\n"
                "The offset and tags will be kept. The name changes to %3; "
                "Type, Access, Initial, Reset, and Description use Reserved defaults.\n\n"
                "This removes or replaces %4.\n\n"
                "Ctrl+Z can restore the complete Register definition.")
                .arg(fromUtf8(reg->name), hex(reg->offset),
                     fromUtf8(reservedName), impacts.join(QStringLiteral(", "))),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (answer != QMessageBox::Yes) {
            statusBar()->showMessage(
                QStringLiteral("Reserved conversion cancelled · %1 kept")
                    .arg(fromUtf8(reg->name)),
                6000);
            return;
        }
    }
    if (controller_.editWorkspace(QStringLiteral("Reserve register address"),
                                  [registerId, reservedName](regmap::Workspace& candidate) {
                                      if (auto* target =
                                              regmap::findRegister(candidate, registerId)) {
                                          target->name = reservedName;
                                          target->reserved = true;
                                          target->type = regmap::FieldType::reserved;
                                          target->access = regmap::AccessMode::none;
                                          target->minimumValue.reset();
                                          target->maximumValue.reset();
                                          target->enumValues.clear();
                                          target->initialValue = regmap::UnsignedValue(0);
                                          target->resetValue = regmap::UnsignedValue(0);
                                          target->fields.clear();
                                          target->description = "Reserved address slot.";
                                      }
                                  })) {
        selectedFieldId_.clear();
        openFieldsRegisterId_.clear();
        selectedRegisterId_ = registerId;
        refreshProject();
        selectRegister(registerId);
        const QString impactFeedback =
            impacts.empty()
                ? QString{}
                : QStringLiteral(" · %1 removed or normalized")
                      .arg(impacts.join(QStringLiteral(", ")));
        statusBar()->showMessage(
            QStringLiteral("Register set to Reserved%1 · Ctrl+Z to restore")
                .arg(impactFeedback),
            6000);
    }
}

void MainWindow::deleteSelectedRegisterAndShift()
{
    std::vector<std::string> selectedIds =
        selectedRegisterIds();
    if (selectedIds.empty()) {
        statusBar()->showMessage(
            QStringLiteral(
                "Delete skipped: select a Register with its row-number gutter"),
            5000);
        return;
    }
    if (selectedIds.size() > 1) {
        deleteSelectedRegisterRangeAndShift(
            selectedIds);
        return;
    }
    selectedRegisterId_ = selectedIds.front();
    const auto* workspace = controller_.workspace();
    if (workspace == nullptr || selectedRegisterId_.empty()) {
        return;
    }
    TableSelectionSnapshot selectionBeforeDelete =
        captureTableSelection(
            registerView_,
            objectIdRole,
            propertyRole);
    const std::string registerId =
        selectedRegisterId_;
    const std::vector<std::string>
        visibleSelectionCandidates =
            neighboringRowObjectIds(
                registerView_,
                registerId,
                objectIdRole);
    std::string blockId;
    const std::string nextId =
        visibleSelectionCandidates.empty()
        ? std::string{}
        : visibleSelectionCandidates.front();
    std::string registerName;
    std::uint64_t registerOffset = 0;
    std::uint64_t shift = 0;
    std::uint64_t firstFollowingOffset = 0;
    std::uint64_t lastFollowingOffset = 0;
    std::size_t affectedCount = 0;
    std::size_t hiddenAffectedCount = 0;
    std::string underflowRegisterName;
    RegisterDeletionImpact contentImpact;
    std::uint64_t underflowOffset = 0;
    const std::string activeTagFilter =
        selectedTagFilter_;
    for (const auto& space : workspace->addressSpaces) {
        for (const auto& block : space.blocks) {
            const auto iterator =
                std::ranges::find(block.registers, selectedRegisterId_, &regmap::Register::id);
            if (iterator == block.registers.end()) {
                continue;
            }
            blockId = block.id;
            registerName = iterator->name;
            registerOffset = iterator->offset;
            accumulateRegisterDeletionImpact(*iterator, contentImpact);
            const auto extent = checkedRegisterExtent(*iterator);
            if (!extent) {
                statusBar()->showMessage(
                    QStringLiteral(
                        "Cannot delete and shift %1: its Register extent is invalid")
                        .arg(fromUtf8(registerName)),
                    7000);
                return;
            }
            shift = *extent;
            const auto firstFollowing = std::next(iterator);
            const auto shiftEnd = std::find_if(
                firstFollowing, block.registers.end(),
                [](const regmap::Register& following) {
                    return following.addressFixed;
                });
            affectedCount = static_cast<std::size_t>(
                std::distance(firstFollowing, shiftEnd));
            if (affectedCount > 0) {
                firstFollowingOffset = firstFollowing->offset;
                lastFollowingOffset = std::prev(shiftEnd)->offset;
                if (!activeTagFilter.empty()) {
                    hiddenAffectedCount = static_cast<std::size_t>(
                        std::ranges::count_if(
                            firstFollowing, shiftEnd,
                            [&activeTagFilter](const regmap::Register& following) {
                                return std::ranges::find(
                                           following.tags,
                                           activeTagFilter) == following.tags.end();
                            }));
                }
                const auto underflow = std::find_if(
                    firstFollowing, shiftEnd,
                    [shift](const regmap::Register& following) {
                        return following.offset < shift;
                    });
                if (underflow != shiftEnd) {
                    underflowRegisterName = underflow->name;
                    underflowOffset = underflow->offset;
                }
            }
            break;
        }
        if (!blockId.empty()) {
            break;
        }
    }
    if (blockId.empty()) {
        return;
    }
    if (!underflowRegisterName.empty()) {
        statusBar()->showMessage(
            QStringLiteral(
                "Cannot delete and shift %1: following Register %2 at Offset %3 "
                "would underflow when shifted by %4. Reorder the rows or edit "
                "Offsets first.")
                .arg(fromUtf8(registerName),
                     fromUtf8(underflowRegisterName), hex(underflowOffset),
                     hex(shift)),
            9000);
        return;
    }

    const regmap::WorkspaceStore::Mutation deleteAndShift =
        [blockId, registerId](regmap::Workspace& candidate) {
            auto* block =
                regmap::findRegisterBlock(candidate, blockId);
            if (block == nullptr) {
                return;
            }
            const auto iterator =
                std::ranges::find(
                    block->registers, registerId,
                    &regmap::Register::id);
            if (iterator == block->registers.end()) {
                return;
            }
            const auto extent = checkedRegisterExtent(*iterator);
            const auto shiftEnd = std::find_if(
                std::next(iterator), block->registers.end(),
                [](const regmap::Register& following) {
                    return following.addressFixed;
                });
            if (!extent ||
                std::ranges::any_of(
                    std::next(iterator), shiftEnd,
                    [extent](const regmap::Register& following) {
                        return following.offset < *extent;
                    })) {
                return;
            }
            const auto firstFollowing = block->registers.erase(iterator);
            for (auto current = firstFollowing;
                 current != block->registers.end() && !current->addressFixed;
                 ++current) {
                current->offset -= *extent;
            }
        };
    regmap::Workspace candidate = *workspace;
    deleteAndShift(candidate);
    if (regmap::findRegister(candidate, registerId) != nullptr ||
        !addressEditDoesNotWorsen(*workspace, candidate, blockId)) {
        statusBar()->showMessage(
            QStringLiteral(
                "Cannot delete and shift %1: the resulting Offsets would "
                "create an invalid Block/Page address layout. Reorder the rows "
                "or edit Offsets first.")
                .arg(fromUtf8(registerName)),
            9000);
        return;
    }

    QString shiftImpact = QStringLiteral("No following register will move.");
    if (affectedCount > 0) {
        shiftImpact =
            QStringLiteral("%1 will shift by %2:\n%3 … %4  →  %5 … %6")
                .arg(quantityLabel(
                    affectedCount,
                    QStringLiteral("following Register"),
                    QStringLiteral("following Registers")))
                .arg(hex(shift), hex(firstFollowingOffset), hex(lastFollowingOffset),
                     hex(firstFollowingOffset - shift),
                     hex(lastFollowingOffset - shift));
    }
    const QStringList removedContent = configuredDeletionItems(contentImpact);
    const QString contentSummary =
        removedContent.empty()
            ? QStringLiteral(
                  "The Register has no Fields, Enum values, Range bounds, tags, "
                  "non-zero Initial/Reset values, or descriptions.")
            : QStringLiteral("Deleting it also removes: %1.")
                  .arg(removedContent.join(QStringLiteral(", ")));
    const QString filterWarning =
        hiddenAffectedCount == 0
            ? QString{}
            : QStringLiteral(
                  "\n\nTag Filter \"%1\" hides %2. Hidden Registers will still shift. Choose No "
                  "and clear the filter to review them first.")
                  .arg(fromUtf8(activeTagFilter))
                  .arg(quantityLabel(
                      hiddenAffectedCount,
                      QStringLiteral("following Register"),
                      QStringLiteral("following Registers")));
    const QString prompt =
        QStringLiteral(
            "Delete %1 at offset %2?\n\n%3\n\n%4%5\n\n"
            "This can be restored with Ctrl+Z.")
            .arg(fromUtf8(registerName), hex(registerOffset), contentSummary,
                 shiftImpact, filterWarning);
    if (QMessageBox::warning(this, QStringLiteral("Delete and Shift Registers"), prompt,
                             QMessageBox::Yes | QMessageBox::No, QMessageBox::No) !=
        QMessageBox::Yes) {
        statusBar()->showMessage(
            QStringLiteral("Delete cancelled · %1 kept")
                .arg(fromUtf8(registerName)),
            6000);
        return;
    }

    if (controller_.editWorkspace(
            QStringLiteral("Delete register and shift following offsets"),
            deleteAndShift)) {
        selectedRegisterId_ = nextId;
        selectedFieldId_.clear();
        openFieldsRegisterId_.clear();
        refreshProject();
        if (!nextId.empty()) {
            selectRegister(nextId);
        }
        const auto* updatedWorkspace =
            controller_.workspace();
        const std::string replacementId =
            selectedRegisterId_;
        retargetRemovedSelection(
            selectionBeforeDelete,
            registerId,
            replacementId,
            [updatedWorkspace](
                const std::string& id) {
                return updatedWorkspace !=
                        nullptr &&
                    regmap::findRegister(
                        *updatedWorkspace,
                        id) != nullptr;
            });
        restoreTableSelection(
            registerView_,
            selectionBeforeDelete,
            objectIdRole,
            propertyRole);
        QTimer::singleShot(
            0,
            registerView_,
            [view = registerView_] {
                view->window()
                    ->activateWindow();
                view->setFocus(
                    Qt::OtherFocusReason);
            });
        const QString hiddenFeedback =
            hiddenAffectedCount == 0
                ? QString{}
                : QStringLiteral(" · %1 hidden by Tag Filter %2")
                      .arg(
                          hiddenAffectedCount == 1
                              ? QStringLiteral(
                                    "1 shifted register")
                              : QStringLiteral(
                                    "%1 shifted registers")
                                    .arg(hiddenAffectedCount),
                          fromUtf8(activeTagFilter));
        statusBar()->showMessage(
            QStringLiteral(
                "Deleted %1 · shifted %2%3 · Ctrl+Z to restore")
                .arg(fromUtf8(registerName))
                .arg(quantityLabel(
                    affectedCount,
                    QStringLiteral("Register"),
                    QStringLiteral("Registers")))
                .arg(hiddenFeedback),
            6000);
    }
}

void MainWindow::deleteSelectedRegisterRangeAndShift(
    const std::vector<std::string>& registerIds)
{
    const auto* workspace =
        controller_.workspace();
    if (workspace == nullptr ||
        registerIds.size() < 2) {
        return;
    }
    const std::set<std::string, std::less<>>
        selected(
            registerIds.begin(),
            registerIds.end());
    const regmap::RegisterBlock* owner =
        nullptr;
    for (const auto& page :
         workspace->addressSpaces) {
        for (const auto& block :
             page.blocks) {
            const std::size_t matches =
                static_cast<std::size_t>(
                    std::ranges::count_if(
                        block.registers,
                        [&selected](
                            const regmap::Register&
                                reg) {
                            return selected
                                .contains(
                                    reg.id);
                        }));
            if (matches ==
                selected.size()) {
                owner = &block;
                break;
            }
            if (matches != 0) {
                statusBar()->showMessage(
                    QStringLiteral(
                        "Selected Registers span multiple Blocks; open one Block and select rows within it"),
                    7000);
                return;
            }
        }
        if (owner != nullptr) {
            break;
        }
    }
    if (owner == nullptr) {
        statusBar()->showMessage(
            QStringLiteral(
                "The selected Register range is no longer available"),
            5000);
        return;
    }

    TableSelectionSnapshot
        selectionBeforeDelete =
            captureTableSelection(
                registerView_,
                objectIdRole,
                propertyRole);
    std::string replacementId;
    for (const auto& candidate :
         neighboringRowObjectIds(
             registerView_,
             selectedRegisterId_,
             objectIdRole)) {
        if (!selected.contains(
                candidate)) {
            replacementId =
                candidate;
            break;
        }
    }

    RegisterDeletionImpact contentImpact;
    QStringList selectedSummary;
    constexpr std::size_t
        maximumDisplayedRegisters = 8;
    std::size_t displayed = 0;
    for (const auto& reg :
         owner->registers) {
        if (!selected.contains(
                reg.id)) {
            continue;
        }
        accumulateRegisterDeletionImpact(
            reg, contentImpact);
        if (displayed <
            maximumDisplayedRegisters) {
            selectedSummary.push_back(
                QStringLiteral(
                    "%1 (%2)")
                    .arg(
                        fromUtf8(
                            reg.name),
                        hex(reg.offset)));
        }
        ++displayed;
    }
    if (displayed !=
        selected.size()) {
        statusBar()->showMessage(
            QStringLiteral(
                "One or more selected Registers no longer exist"),
            5000);
        return;
    }
    if (selected.size() >
        maximumDisplayedRegisters) {
        selectedSummary.push_back(
            QStringLiteral(
                "and %1 more")
                .arg(
                    selected.size() -
                    maximumDisplayedRegisters));
    }

    const std::string blockId =
        owner->id;
    const auto deleteAndShift =
        [blockId, selected](
            regmap::Workspace&
                candidate) {
            auto* block =
                regmap::findRegisterBlock(
                    candidate, blockId);
            if (block == nullptr) {
                return false;
            }
            while (true) {
                const auto iterator =
                    std::ranges::find_if(
                        block->registers,
                        [&selected](
                            const regmap::Register&
                                reg) {
                            return selected
                                .contains(
                                    reg.id);
                        });
                if (iterator ==
                    block->registers.end()) {
                    break;
                }
                const auto extent =
                    checkedRegisterExtent(
                        *iterator);
                const auto shiftEnd =
                    std::find_if(
                        std::next(
                            iterator),
                        block->registers.end(),
                        [](const regmap::Register&
                               following) {
                            return following
                                .addressFixed;
                        });
                if (!extent ||
                    std::ranges::any_of(
                        std::next(
                            iterator),
                        shiftEnd,
                        [extent](
                            const regmap::Register&
                                following) {
                            return following
                                       .offset <
                                *extent;
                        })) {
                    return false;
                }
                const auto firstFollowing =
                    block->registers.erase(
                        iterator);
                for (auto current =
                         firstFollowing;
                     current !=
                         block->registers.end() &&
                     !current
                          ->addressFixed;
                     ++current) {
                    current->offset -=
                        *extent;
                }
            }
            return true;
        };

    regmap::Workspace candidate =
        *workspace;
    if (!deleteAndShift(candidate) ||
        std::ranges::any_of(
            registerIds,
            [&candidate](
                const std::string& id) {
                return regmap::findRegister(
                           candidate, id) !=
                    nullptr;
            }) ||
        !addressEditDoesNotWorsen(
            *workspace,
            candidate,
            blockId) ||
        !workspaceEditDoesNotWorsen(
            *workspace,
            candidate)) {
        statusBar()->showMessage(
            QStringLiteral(
                "Cannot delete the selected Registers: compacting the remaining Offsets would underflow, overlap, exceed the Block/Page range, or worsen existing Problems"),
            9000);
        return;
    }

    const auto* candidateBlock =
        regmap::findRegisterBlock(
            candidate, blockId);
    if (candidateBlock == nullptr) {
        return;
    }
    std::size_t shiftedCount = 0;
    std::size_t hiddenShiftedCount = 0;
    for (const auto& original :
         owner->registers) {
        if (selected.contains(
                original.id)) {
            continue;
        }
        const auto updated =
            std::ranges::find(
                candidateBlock->registers,
                original.id,
                &regmap::Register::id);
        if (updated ==
                candidateBlock
                    ->registers.end() ||
            updated->offset ==
                original.offset) {
            continue;
        }
        ++shiftedCount;
        if (!selectedTagFilter_
                 .empty() &&
            std::ranges::find(
                original.tags,
                selectedTagFilter_) ==
                original.tags.end()) {
            ++hiddenShiftedCount;
        }
    }

    const QStringList removedContent =
        configuredDeletionItems(
            contentImpact);
    const QString contentSummary =
        removedContent.empty()
        ? QStringLiteral(
              "No configured Fields, Enum values, Range bounds, tags, non-zero values, or descriptions are attached.")
        : QStringLiteral(
              "This also removes: %1.")
              .arg(
                  removedContent.join(
                      QStringLiteral(
                          ", ")));
    QString shiftSummary =
        shiftedCount == 0
        ? QStringLiteral(
              "No surviving Register will move.")
        : QStringLiteral(
              "%1 will shift toward lower Offsets. Surviving fixed addresses remain unchanged and stop compaction.")
              .arg(
                  quantityLabel(
                      shiftedCount,
                      QStringLiteral(
                          "surviving Register"),
                      QStringLiteral(
                          "surviving Registers")));
    if (hiddenShiftedCount != 0) {
        shiftSummary +=
            QStringLiteral(
                "\nTag Filter \"%1\" hides %2 that will shift.")
                .arg(
                    fromUtf8(
                        selectedTagFilter_))
                .arg(
                    quantityLabel(
                        hiddenShiftedCount,
                        QStringLiteral(
                            "Register"),
                        QStringLiteral(
                            "Registers")));
    }
    const QString prompt =
        QStringLiteral(
            "Delete %1 selected Registers from Block %2?\n\n%3\n\n%4\n\n%5\n\nThis can be restored with one Ctrl+Z.")
            .arg(
                selected.size())
            .arg(
                fromUtf8(
                    owner->name),
                selectedSummary.join(
                    QStringLiteral(
                        ", ")),
                contentSummary,
                shiftSummary);
    if (QMessageBox::warning(
            this,
            QStringLiteral(
                "Delete and Shift Registers"),
            prompt,
            QMessageBox::Yes |
                QMessageBox::No,
            QMessageBox::No) !=
        QMessageBox::Yes) {
        statusBar()->showMessage(
            QStringLiteral(
                "Delete cancelled; %1 selected Registers kept")
                .arg(
                    selected.size()),
            6000);
        return;
    }

    if (controller_.editWorkspace(
            QStringLiteral(
                "Delete %1 registers and compact offsets")
                .arg(
                    selected.size()),
            [deleteAndShift](
                regmap::Workspace&
                    target) {
                static_cast<void>(
                    deleteAndShift(
                        target));
            })) {
        selectedBlockId_ =
            blockId;
        selectedRegisterId_ =
            replacementId;
        selectedFieldId_.clear();
        openFieldsRegisterId_.clear();
        refreshProject();
        if (!replacementId.empty()) {
            selectRegister(
                replacementId);
        }
        const auto* updatedWorkspace =
            controller_.workspace();
        for (const auto& removedId :
             registerIds) {
            retargetRemovedSelection(
                selectionBeforeDelete,
                removedId,
                replacementId,
                [updatedWorkspace](
                    const std::string&
                        id) {
                    return updatedWorkspace !=
                            nullptr &&
                        regmap::findRegister(
                            *updatedWorkspace,
                            id) !=
                        nullptr;
                });
        }
        restoreTableSelection(
            registerView_,
            selectionBeforeDelete,
            objectIdRole,
            propertyRole);
        QTimer::singleShot(
            0,
            registerView_,
            [view = registerView_] {
                view->window()
                    ->activateWindow();
                view->setFocus(
                    Qt::OtherFocusReason);
            });
        statusBar()->showMessage(
            QStringLiteral(
                "Deleted %1; shifted %2; Ctrl+Z restores the complete selection")
                .arg(
                    quantityLabel(
                        selected.size(),
                        QStringLiteral(
                            "Register"),
                        QStringLiteral(
                            "Registers")),
                    quantityLabel(
                        shiftedCount,
                        QStringLiteral(
                            "Register"),
                        QStringLiteral(
                            "Registers"))),
            7000);
    }
}

void MainWindow::deleteSelectedFieldRange(
    const std::vector<std::string>& fieldIds)
{
    const auto* workspace =
        controller_.workspace();
    if (workspace == nullptr ||
        fieldIds.size() < 2) {
        return;
    }
    const auto* owner =
        findRegisterContainingField(
            *workspace,
            fieldIds.front());
    const auto* siblings =
        owner == nullptr
        ? nullptr
        : fieldSiblings(
              owner->fields,
              fieldIds.front());
    if (owner == nullptr ||
        siblings == nullptr) {
        return;
    }
    const std::set<std::string, std::less<>>
        selected(
            fieldIds.begin(),
            fieldIds.end());
    const std::size_t siblingMatches =
        static_cast<std::size_t>(
            std::ranges::count_if(
                *siblings,
                [&selected](
                    const regmap::Field&
                        field) {
                    return selected
                        .contains(
                            field.id);
                }));
    if (siblingMatches !=
        selected.size()) {
        statusBar()->showMessage(
            QStringLiteral(
                "Selected Fields do not share one parent; select rows within one Field container"),
            7000);
        return;
    }
    const auto* parent =
        parentFieldOf(
            owner->fields,
            fieldIds.front());
    if (parent != nullptr &&
        selected.size() ==
            siblings->size()) {
        statusBar()->showMessage(
            QStringLiteral(
                "Cannot delete every Member of compound Field %1; keep one Member or delete the compound Field")
                .arg(
                    fromUtf8(
                        parent->name)),
            7000);
        return;
    }

    TableSelectionSnapshot
        selectionBeforeDelete =
            captureTableSelection(
                fieldView_,
                objectIdRole,
                propertyRole);
    std::string replacementId;
    for (const auto& candidate :
         neighboringRowObjectIds(
             fieldView_,
             selectedFieldId_,
             objectIdRole)) {
        if (!selected.contains(
                candidate)) {
            replacementId =
                candidate;
            break;
        }
    }

    RegisterDeletionImpact contentImpact;
    QStringList selectedSummary;
    constexpr std::size_t
        maximumDisplayedFields = 10;
    std::size_t displayed = 0;
    for (const auto& field :
         *siblings) {
        if (!selected.contains(
                field.id)) {
            continue;
        }
        accumulateFieldContentsDeletionImpact(
            field, contentImpact);
        if (displayed <
            maximumDisplayedFields) {
            selectedSummary.push_back(
                QStringLiteral(
                    "%1 [%2:%3]")
                    .arg(
                        fromUtf8(
                            field.name))
                    .arg(field.msb)
                    .arg(field.lsb));
        }
        ++displayed;
    }
    if (selected.size() >
        maximumDisplayedFields) {
        selectedSummary.push_back(
            QStringLiteral(
                "and %1 more")
                .arg(
                    selected.size() -
                    maximumDisplayedFields));
    }
    const QStringList removedContent =
        configuredDeletionItems(
            contentImpact);
    const QString contentSummary =
        removedContent.empty()
        ? QStringLiteral(
              "No nested Members, Enum values, Range bounds, non-zero values, or descriptions are attached.")
        : QStringLiteral(
              "This also removes: %1.")
              .arg(
                  removedContent.join(
                      QStringLiteral(
                          ", ")));
    const QString prompt =
        QStringLiteral(
            "Delete %1 selected Fields from %2?\n\n%3\n\n%4\n\nThis can be restored with one Ctrl+Z.")
            .arg(
                selected.size())
            .arg(
                parent == nullptr
                    ? QStringLiteral(
                          "Register %1")
                          .arg(
                              fromUtf8(
                                  owner->name))
                    : QStringLiteral(
                          "compound Field %1")
                          .arg(
                              fromUtf8(
                                  parent->name)),
                selectedSummary.join(
                    QStringLiteral(
                        ", ")),
                contentSummary);
    if (QMessageBox::warning(
            this,
            QStringLiteral(
                "Delete Register-Map Objects"),
            prompt,
            QMessageBox::Yes |
                QMessageBox::No,
            QMessageBox::No) !=
        QMessageBox::Yes) {
        statusBar()->showMessage(
            QStringLiteral(
                "Delete cancelled; %1 selected Fields kept")
                .arg(
                    selected.size()),
            6000);
        return;
    }

    const std::string registerId =
        owner->id;
    if (controller_.editWorkspace(
            QStringLiteral(
                "Delete %1 fields")
                .arg(
                    selected.size()),
            [fieldIds](
                regmap::Workspace&
                    candidate) {
                for (const auto& id :
                     fieldIds) {
                    static_cast<void>(
                        regmap::removeObject(
                            candidate,
                            id));
                }
            })) {
        selectedRegisterId_ =
            registerId;
        openFieldsRegisterId_ =
            registerId;
        selectedFieldId_ =
            replacementId;
        refreshProject();
        selectRegister(
            registerId);
        if (!replacementId.empty()) {
            selectField(
                replacementId);
        }
        const auto* updatedWorkspace =
            controller_.workspace();
        for (const auto& removedId :
             fieldIds) {
            retargetRemovedSelection(
                selectionBeforeDelete,
                removedId,
                replacementId,
                [updatedWorkspace](
                    const std::string&
                        id) {
                    return updatedWorkspace !=
                            nullptr &&
                        regmap::findField(
                            *updatedWorkspace,
                            id) !=
                        nullptr;
                });
        }
        restoreTableSelection(
            fieldView_,
            selectionBeforeDelete,
            objectIdRole,
            propertyRole);
        QTimer::singleShot(
            0,
            fieldView_,
            [view = fieldView_] {
                view->window()
                    ->activateWindow();
                view->setFocus(
                    Qt::OtherFocusReason);
            });
        statusBar()->showMessage(
            QStringLiteral(
                "Deleted %1; Ctrl+Z restores the complete selection")
                .arg(
                    quantityLabel(
                        selected.size(),
                        QStringLiteral(
                            "Field"),
                        QStringLiteral(
                            "Fields"))),
            7000);
    }
}

void MainWindow::moveSelectedFieldBy(
    int bitDelta)
{
    if (tableInteractionBlocked_ ||
        !commitActiveEditor()) {
        return;
    }
    const auto* reg =
        findRegister(
            selectedRegisterId_);
    if (reg == nullptr ||
        selectedFieldId_.empty()) {
        statusBar()->showMessage(
            QStringLiteral(
                "Select a Field before moving it"),
            4000);
        return;
    }
    const auto field =
        std::ranges::find(
            reg->fields,
            selectedFieldId_,
            &regmap::Field::id);
    if (field == reg->fields.end()) {
        statusBar()->showMessage(
            QStringLiteral(
                "Only top-level Fields can be moved; select the containing Field to reposition its complete layout"),
            6000);
        return;
    }
    if (bitDelta == 0) {
        return;
    }
    const std::string fieldId =
        field->id;
    if (bitDelta > 0) {
        const std::uint64_t delta =
            static_cast<std::uint64_t>(
                bitDelta);
        if (reg->width == 0 ||
            field->msb >= reg->width ||
            delta >
                static_cast<std::uint64_t>(
                    reg->width - 1U -
                    field->msb)) {
            statusBar()->showMessage(
                QStringLiteral(
                    "Field %1 already reaches the MSB edge; no change was made")
                    .arg(
                        fromUtf8(
                            field->name)),
                5000);
            return;
        }
        moveField(
            fieldId,
            static_cast<std::uint32_t>(
                static_cast<std::uint64_t>(
                    field->lsb) +
                delta),
            static_cast<std::uint32_t>(
                static_cast<std::uint64_t>(
                    field->msb) +
                delta));
        return;
    }

    const std::uint64_t delta =
        static_cast<std::uint64_t>(
            -static_cast<std::int64_t>(
                bitDelta));
    if (delta >
        static_cast<std::uint64_t>(
            field->lsb)) {
        statusBar()->showMessage(
            QStringLiteral(
                "Field %1 already reaches the LSB edge; no change was made")
                .arg(
                    fromUtf8(
                        field->name)),
            5000);
        return;
    }
    moveField(
        fieldId,
        static_cast<std::uint32_t>(
            static_cast<std::uint64_t>(
                field->lsb) -
            delta),
        static_cast<std::uint32_t>(
            static_cast<std::uint64_t>(
                field->msb) -
            delta));
}

void MainWindow::moveField(const std::string& fieldId, std::uint32_t lsb, std::uint32_t msb)
{
    const auto* workspace = controller_.workspace();
    const auto* reg =
        workspace == nullptr ? nullptr : findRegister(selectedRegisterId_);
    const auto* siblings =
        reg == nullptr
            ? nullptr
            : fieldSiblings(reg->fields, fieldId);
    const auto* parent =
        reg == nullptr
            ? nullptr
            : parentFieldOf(reg->fields, fieldId);
    const std::uint64_t containerWidth =
        parent == nullptr
            ? (reg == nullptr ? 0 : reg->width)
            : parent->width();
    if (reg == nullptr || siblings == nullptr ||
        msb < lsb || msb >= containerWidth) {
        statusBar()->showMessage(
            QStringLiteral(
                "Field move is outside its containing bit range"),
            5000);
        return;
    }
    const auto moving =
        std::ranges::find(
            *siblings, fieldId,
            &regmap::Field::id);
    if (moving == siblings->end()) {
        statusBar()->showMessage(
            QStringLiteral(
                "The selected Field is no longer available"),
            5000);
        return;
    }
    if (moving->lsb == lsb && moving->msb == msb) {
        return;
    }
    std::vector<std::pair<std::uint32_t, std::uint32_t>> obstacles;
    QStringList fullyCoveredFields;
    for (const auto& field : *siblings) {
        if (field.id != fieldId && field.msb >= field.lsb && lsb <= field.msb && field.lsb <= msb) {
            obstacles.emplace_back(field.lsb, field.msb);
            if (lsb <= field.lsb && msb >= field.msb) {
                fullyCoveredFields.push_back(fromUtf8(field.name));
            }
        }
    }
    const auto calculateTrimmedMovingRange = [&]()
        -> std::optional<std::pair<std::uint32_t, std::uint32_t>> {
        std::vector<std::pair<std::uint32_t, std::uint32_t>>
            segments{{lsb, msb}};
        std::ranges::sort(obstacles);
        for (const auto& [obstacleLsb, obstacleMsb] : obstacles) {
            std::vector<std::pair<std::uint32_t, std::uint32_t>> next;
            for (const auto& [segmentLsb, segmentMsb] : segments) {
                if (obstacleMsb < segmentLsb || obstacleLsb > segmentMsb) {
                    next.emplace_back(segmentLsb, segmentMsb);
                    continue;
                }
                if (obstacleLsb > segmentLsb) {
                    next.emplace_back(segmentLsb, obstacleLsb - 1);
                }
                if (obstacleMsb < segmentMsb) {
                    next.emplace_back(obstacleMsb + 1, segmentMsb);
                }
            }
            segments = std::move(next);
        }
        if (segments.empty()) {
            return std::nullopt;
        }
        const auto best = std::ranges::max_element(
            segments,
            [](const auto& left, const auto& right) {
                return (left.second - left.first) <
                    (right.second - right.first);
            });
        return *best;
    };
    const auto trimmedMovingRange =
        calculateTrimmedMovingRange();

    enum class Resolution { moveOnly, trimMoving, trimOthers, cancel };
    Resolution resolution = obstacles.empty() ? Resolution::moveOnly : Resolution::cancel;
    if (!obstacles.empty()) {
        QMessageBox dialog(this);
        dialog.setWindowTitle(QStringLiteral("Resolve field overlap"));
        dialog.setIcon(QMessageBox::Warning);
        dialog.setText(QStringLiteral("The moved field overlaps one or more fields. Choose "
                                      "which side may adapt its width."));
        auto* trimMoving =
            dialog.addButton(QStringLiteral("Trim moving field"), QMessageBox::AcceptRole);
        auto* trimOthers = dialog.addButton(
            fullyCoveredFields.empty()
                ? QStringLiteral("Trim overlapping fields")
                : QStringLiteral("Trim/delete overlapping fields"),
            QMessageBox::DestructiveRole);
        QStringList trimOthersPreview;
        for (const auto& field : *siblings) {
            if (field.id == fieldId || field.msb < field.lsb ||
                msb < field.lsb || lsb > field.msb) {
                continue;
            }
            const bool hasLeft = field.lsb < lsb;
            const bool hasRight = field.msb > msb;
            QString outcome = QStringLiteral("deleted");
            if (hasLeft || hasRight) {
                const std::uint32_t leftWidth =
                    hasLeft ? lsb - field.lsb : 0;
                const std::uint32_t rightWidth =
                    hasRight ? field.msb - msb : 0;
                outcome = leftWidth >= rightWidth
                              ? QStringLiteral("[%1:%2]")
                                    .arg(lsb - 1)
                                    .arg(field.lsb)
                              : QStringLiteral("[%1:%2]")
                                    .arg(field.msb)
                                    .arg(msb + 1);
            }
            trimOthersPreview.push_back(
                QStringLiteral("%1 [%2:%3] → %4")
                    .arg(fromUtf8(field.name))
                    .arg(field.msb)
                    .arg(field.lsb)
                    .arg(outcome));
        }
        const QString movingOutcome =
            trimmedMovingRange
                ? QStringLiteral("[%1:%2]")
                      .arg(trimmedMovingRange->second)
                      .arg(trimmedMovingRange->first)
                : QStringLiteral("no bits remain");
        const QString fullyCoveredSummary =
            fullyCoveredFields.empty()
                ? QString{}
                : QStringLiteral(
                      "This option will delete %1 fully covered %2: %3.\n\n")
                      .arg(fullyCoveredFields.size())
                      .arg(fullyCoveredFields.size() == 1
                               ? QStringLiteral("Field")
                               : QStringLiteral("Fields"))
                      .arg(fullyCoveredFields.join(QStringLiteral(", ")));
        dialog.setInformativeText(
            QStringLiteral(
                "Requested move\n%1 [%2:%3] → [%4:%5]\n\n"
                "Trim moving Field\n%1 [%2:%3] → %6\n\n"
                "Trim overlapping Fields\n%7\n\n%8"
                "All listed changes form one operation. Ctrl+Z restores it.")
                .arg(fromUtf8(moving->name))
                .arg(moving->msb)
                .arg(moving->lsb)
                .arg(msb)
                .arg(lsb)
                .arg(movingOutcome)
                .arg(trimOthersPreview.join(QStringLiteral("\n")))
                .arg(fullyCoveredSummary));
        auto* cancel = dialog.addButton(QMessageBox::Cancel);
        dialog.setDefaultButton(cancel);
        dialog.setEscapeButton(cancel);
        dialog.exec();
        if (dialog.clickedButton() == trimMoving) {
            resolution = Resolution::trimMoving;
        } else if (dialog.clickedButton() == trimOthers) {
            resolution = Resolution::trimOthers;
        }
    }
    if (resolution == Resolution::cancel) {
        statusBar()->showMessage(QStringLiteral("Field move cancelled"), 3000);
        return;
    }

    if (resolution == Resolution::trimMoving) {
        if (!trimmedMovingRange) {
            statusBar()->showMessage(QStringLiteral("The moving field has no non-overlapping bits"),
                                     5000);
            return;
        }
        lsb = trimmedMovingRange->first;
        msb = trimmedMovingRange->second;
    }

    const std::string registerId = reg->id;
    const regmap::WorkspaceStore::Mutation move =
        [registerId, fieldId, lsb, msb, resolution](
            regmap::Workspace& candidate) {
        auto* target = regmap::findRegister(candidate, registerId);
        if (target == nullptr) {
            return;
        }
        if (resolution == Resolution::trimOthers) {
            auto* targetSiblings =
                fieldSiblings(
                    target->fields,
                    fieldId);
            if (targetSiblings == nullptr) {
                return;
            }
            std::erase_if(*targetSiblings, [&](regmap::Field& field) {
                if (field.id == fieldId || field.msb < field.lsb || msb < field.lsb ||
                    lsb > field.msb) {
                        return false;
                }
                const bool hasLeft = field.lsb < lsb;
                const bool hasRight = field.msb > msb;
                if (!hasLeft && !hasRight) {
                    return true;
                }
                const std::uint32_t leftWidth = hasLeft ? lsb - field.lsb : 0;
                const std::uint32_t rightWidth = hasRight ? field.msb - msb : 0;
                if (leftWidth >= rightWidth) {
                    field.msb = lsb - 1;
                } else {
                    field.lsb = msb + 1;
                }
                return false;
            });
        }
        if (auto* field = regmap::findField(candidate, fieldId)) {
            field->lsb = lsb;
            field->msb = msb;
        }
        refreshRegisterFieldResets(*target);
    };
    regmap::Workspace candidate = *workspace;
    move(candidate);
    if (!workspaceEditDoesNotWorsen(*workspace, candidate)) {
        statusBar()->showMessage(
            QStringLiteral(
                "Cannot move Field %1: trimming would invalidate an existing "
                "Reset, Enum value, numeric Range, access rule, or Member Field. "
                "Edit the affected values or choose another placement; no change "
                "was made.")
                .arg(fromUtf8(moving->name)),
            10000);
        return;
    }

    if (controller_.editWorkspace(QStringLiteral("Move field"), move)) {
        selectedFieldId_ = fieldId;
        refreshProject();
        selectRegister(registerId);
        selectField(fieldId);
        statusBar()->showMessage(
            QStringLiteral(
                "Field moved: MSB %1 · LSB %2 · Ctrl+Z to restore")
                .arg(msb).arg(lsb), 5000);
    }
}

void MainWindow::deleteEnumValue(const std::string& id)
{
    const auto* workspace = controller_.workspace();
    const auto* value =
        workspace == nullptr ? nullptr : regmap::findEnumValue(*workspace, id);
    if (value == nullptr) {
        statusBar()->showMessage(
            QStringLiteral(
                "The Enum value no longer exists; select another value and try again"),
            5000);
        return;
    }
    const auto owner = enumOwnerContext(*workspace, id);
    if (!owner) {
        statusBar()->showMessage(
            QStringLiteral(
                "Cannot delete the Enum value because its owner is unavailable"),
            5000);
        return;
    }

    const QString label = fromUtf8(value->name);
    switch (enumDeleteBlock(*workspace, *owner, *value)) {
    case EnumDeleteBlock::lastEnumerationValue:
        statusBar()->showMessage(
            QStringLiteral(
                "Cannot delete %1: an Enumeration must retain at least one value. "
                "Change its Type instead.")
                .arg(label),
            8000);
        return;
    case EnumDeleteBlock::referencedValue:
        statusBar()->showMessage(
            owner->registerOwner
                ? QStringLiteral(
                      "Cannot delete %1: this value is used by Register Initial/Reset. "
                      "Change the reference first.")
                      .arg(label)
                : QStringLiteral(
                      "Cannot delete %1: this value is used by Field Reset. "
                      "Change the reference first.")
                      .arg(label),
            8000);
        return;
    case EnumDeleteBlock::none:
        break;
    }

    TableSelectionSnapshot selectionBeforeDelete =
        captureTableSelection(enumView_, objectIdRole, propertyRole);
    const auto selectionCandidates =
        neighboringRowObjectIds(enumView_, id, objectIdRole);
    if (!controller_.editWorkspace(
            QStringLiteral("Delete enum value %1").arg(label),
            [id](regmap::Workspace& candidate) {
                static_cast<void>(regmap::removeObject(candidate, id));
            })) {
        return;
    }

    std::string replacementId;
    const auto* updatedWorkspace = controller_.workspace();
    for (const auto& candidate : selectionCandidates) {
        if (updatedWorkspace != nullptr &&
            regmap::findEnumValue(*updatedWorkspace, candidate) != nullptr) {
            replacementId = candidate;
            break;
        }
    }
    refreshProject();
    updatedWorkspace = controller_.workspace();
    retargetRemovedSelection(
        selectionBeforeDelete, id, replacementId,
        [updatedWorkspace](const std::string& candidate) {
            return updatedWorkspace != nullptr &&
                   regmap::findEnumValue(*updatedWorkspace, candidate) != nullptr;
        });
    restoreTableSelection(
        enumView_, selectionBeforeDelete, objectIdRole, propertyRole);
    lastCommandView_ = enumView_;
    updateEditActions();
    QTimer::singleShot(0, enumView_, [this, view = enumView_] {
        view->window()->activateWindow();
        view->setFocus(Qt::OtherFocusReason);
        lastCommandView_ = view;
        updateEditActions();
    });
    statusBar()->showMessage(
        QStringLiteral("Deleted enum value %1 · Ctrl+Z to restore").arg(label),
        5000);
}

void MainWindow::deleteSelectedEnumValues(
    const std::vector<std::string>& enumValueIds)
{
    const auto* workspace =
        controller_.workspace();
    if (workspace == nullptr ||
        enumValueIds.size() < 2) {
        return;
    }
    const auto owner =
        enumOwnerContext(
            *workspace,
            enumValueIds.front());
    if (!owner) {
        statusBar()->showMessage(
            QStringLiteral(
                "Cannot delete the selected Enum values because their owner is unavailable"),
            5000);
        return;
    }
    const std::set<std::string, std::less<>>
        selected(
            enumValueIds.begin(),
            enumValueIds.end());
    const std::size_t matches =
        static_cast<std::size_t>(
            std::ranges::count_if(
                *owner->values,
                [&selected](
                    const regmap::EnumValue&
                        value) {
                    return selected
                        .contains(
                            value.id);
                }));
    if (matches !=
        selected.size()) {
        statusBar()->showMessage(
            QStringLiteral(
                "Selected Enum values do not share one Register or Field owner"),
            7000);
        return;
    }

    std::vector<regmap::EnumValue>
        remaining;
    remaining.reserve(
        owner->values->size() -
        selected.size());
    for (const auto& value :
         *owner->values) {
        if (!selected.contains(
                value.id)) {
            remaining.push_back(
                value);
        }
    }
    if (owner->ownerType ==
            regmap::FieldType::
                enumeration &&
        remaining.empty()) {
        statusBar()->showMessage(
            QStringLiteral(
                "Cannot delete all selected values: an Enumeration must retain at least one value. Change its Type instead."),
            8000);
        return;
    }

    QStringList referencedNames;
    for (const auto& value :
         *owner->values) {
        if (!selected.contains(
                value.id) ||
            !enumValueIsReferenced(
                *workspace,
                *owner,
                value.value)) {
            continue;
        }
        const bool represented =
            std::ranges::any_of(
                remaining,
                [&value](
                    const regmap::EnumValue&
                        candidate) {
                    return candidate.value ==
                        value.value;
                }) ||
            (owner->ownerType ==
                 regmap::FieldType::
                     boolean &&
             remaining.empty());
        if (!represented) {
            referencedNames.push_back(
                fromUtf8(
                    value.name));
        }
    }
    if (!referencedNames.empty()) {
        statusBar()->showMessage(
            owner->registerOwner
                ? QStringLiteral(
                      "Cannot delete %1: the selected value(s) are used by Register Initial/Reset. Change those references first.")
                      .arg(
                          referencedNames.join(
                              QStringLiteral(
                                  ", ")))
                : QStringLiteral(
                      "Cannot delete %1: the selected value(s) are used by Field Reset. Change that reference first.")
                      .arg(
                          referencedNames.join(
                              QStringLiteral(
                                  ", "))),
            9000);
        return;
    }

    TableSelectionSnapshot
        selectionBeforeDelete =
            captureTableSelection(
                enumView_,
                objectIdRole,
                propertyRole);
    std::string currentId =
        enumView_->currentIndex()
            .data(objectIdRole)
            .toString()
            .toUtf8()
            .toStdString();
    if (currentId.empty()) {
        currentId =
            enumValueIds.front();
    }
    std::string replacementId;
    for (const auto& candidate :
         neighboringRowObjectIds(
             enumView_,
             currentId,
             objectIdRole)) {
        if (!selected.contains(
                candidate)) {
            replacementId =
                candidate;
            break;
        }
    }

    QStringList selectedSummary;
    std::size_t descriptionCount = 0;
    constexpr std::size_t
        maximumDisplayedValues = 12;
    for (const auto& value :
         *owner->values) {
        if (!selected.contains(
                value.id)) {
            continue;
        }
        descriptionCount +=
            static_cast<std::size_t>(
                !value.description.empty());
        if (selectedSummary.size() <
            static_cast<qsizetype>(
                maximumDisplayedValues)) {
            selectedSummary.push_back(
                QStringLiteral(
                    "%1 = %2")
                    .arg(
                        fromUtf8(
                            value.name),
                        fromUtf8(
                            value.value
                                .toHexString())));
        }
    }
    if (selected.size() >
        maximumDisplayedValues) {
        selectedSummary.push_back(
            QStringLiteral(
                "and %1 more")
                .arg(
                    selected.size() -
                    maximumDisplayedValues));
    }
    const QString descriptionSummary =
        descriptionCount == 0
        ? QStringLiteral(
              "No descriptions are attached.")
        : QStringLiteral(
              "This also removes %1.")
              .arg(
                  quantityLabel(
                      descriptionCount,
                      QStringLiteral(
                          "description"),
                      QStringLiteral(
                          "descriptions")));
    const QString ownerKind =
        owner->registerOwner
        ? QStringLiteral("Register")
        : QStringLiteral("Field");
    const QString prompt =
        QStringLiteral(
            "Delete %1 selected Enum values from %2?\n\n%3\n\n%4\n\nThis can be restored with one Ctrl+Z.")
            .arg(
                selected.size())
            .arg(
                ownerKind,
                selectedSummary.join(
                    QStringLiteral(
                        ", ")),
                descriptionSummary);
    if (QMessageBox::warning(
            this,
            QStringLiteral(
                "Delete Enum Values"),
            prompt,
            QMessageBox::Yes |
                QMessageBox::No,
            QMessageBox::No) !=
        QMessageBox::Yes) {
        statusBar()->showMessage(
            QStringLiteral(
                "Delete cancelled; %1 selected Enum values kept")
                .arg(
                    selected.size()),
            6000);
        return;
    }

    const auto removeSelected =
        [enumValueIds](
            regmap::Workspace&
                candidate) {
            for (const auto& id :
                 enumValueIds) {
                static_cast<void>(
                    regmap::removeObject(
                        candidate, id));
            }
        };
    regmap::Workspace candidate =
        *workspace;
    removeSelected(candidate);
    if (!workspaceEditDoesNotWorsen(
            *workspace,
            candidate)) {
        statusBar()->showMessage(
            QStringLiteral(
                "Cannot delete the selected Enum values because the remaining Initial, Reset, width, or uniqueness contract would be invalid"),
            9000);
        return;
    }
    if (!controller_.editWorkspace(
            QStringLiteral(
                "Delete %1 enum values")
                .arg(
                    selected.size()),
            removeSelected)) {
        return;
    }

    refreshProject();
    const auto* updatedWorkspace =
        controller_.workspace();
    for (const auto& removedId :
         enumValueIds) {
        retargetRemovedSelection(
            selectionBeforeDelete,
            removedId,
            replacementId,
            [updatedWorkspace](
                const std::string&
                    candidateId) {
                return updatedWorkspace !=
                        nullptr &&
                    regmap::findEnumValue(
                        *updatedWorkspace,
                        candidateId) !=
                    nullptr;
            });
    }
    restoreTableSelection(
        enumView_,
        selectionBeforeDelete,
        objectIdRole,
        propertyRole);
    lastCommandView_ =
        enumView_;
    updateEditActions();
    QTimer::singleShot(
        0,
        enumView_,
        [this, view = enumView_] {
            view->window()
                ->activateWindow();
            view->setFocus(
                Qt::OtherFocusReason);
            lastCommandView_ =
                view;
            updateEditActions();
        });
    statusBar()->showMessage(
        QStringLiteral(
            "Deleted %1; Ctrl+Z restores the complete selection")
            .arg(
                quantityLabel(
                    selected.size(),
                    QStringLiteral(
                        "Enum value"),
                    QStringLiteral(
                        "Enum values"))),
        7000);
}

void MainWindow::deleteSelection()
{
    const QWidget* focus = QApplication::focusWidget();
    if (qobject_cast<const QLineEdit*>(focus) != nullptr ||
        qobject_cast<const QComboBox*>(focus) != nullptr) {
        return;
    }
    QWidget* commandView =
        nullptr;
    if (focusBelongsToWidgetOutsidePopup(
            focus, enumView_)) {
        commandView =
            enumView_;
    } else if (
        focusBelongsToWidgetOutsidePopup(
            focus, fieldView_) ||
        focusBelongsToWidgetOutsidePopup(
            focus, bitfieldView_)) {
        commandView =
            fieldView_;
    } else if (
        focusBelongsToWidgetOutsidePopup(
            focus, registerView_)) {
        commandView =
            registerView_;
    } else if (
        focusBelongsToWidgetOutsidePopup(
            focus, hierarchyView_)) {
        commandView =
            hierarchyView_;
    } else {
        commandView =
            lastCommandView_;
    }
    std::string id;
    if (commandView == enumView_) {
        std::vector<std::string>
            selectedValues =
                selectedEnumValueIds();
        if (selectedValues.empty()) {
            statusBar()->showMessage(
                QStringLiteral(
                    "Delete skipped: select an Enum value with its row-number gutter"),
                5000);
            return;
        }
        if (selectedValues.size() >
            1) {
            deleteSelectedEnumValues(
                selectedValues);
            return;
        }
        deleteEnumValue(
            selectedValues.front());
        return;
    } else if (commandView == fieldView_) {
        std::vector<std::string>
            selectedFields =
                selectedFieldIds();
        if (selectedFields.empty()) {
            statusBar()->showMessage(
                QStringLiteral(
                    "Delete skipped: select a Field with its row-number gutter"),
                5000);
            return;
        }
        if (selectedFields.size() >
            1) {
            deleteSelectedFieldRange(
                selectedFields);
            return;
        }
        id = selectedFields.front();
    } else if (commandView == registerView_) {
        deleteSelectedRegisterAndShift();
        return;
    } else if (commandView == hierarchyView_) {
        id = !selectedBlockId_.empty() ? selectedBlockId_ : selectedAddressId_;
    } else {
        statusBar()->showMessage(
            QStringLiteral(
                "Delete skipped: select a Page, Block, Register, Field, or Enum value"),
            4000);
        return;
    }
    if (id.empty()) {
        return;
    }
    deleteObject(id);
}

void MainWindow::deleteObject(const std::string& id)
{
    if (id.empty()) {
        return;
    }
    QString label = fromUtf8(id);
    QString compositeImpact;
    const auto* workspace = controller_.workspace();
    if (workspace == nullptr) {
        return;
    }
    bool deletingPage = false;
    bool deletingBlock = false;
    bool deletingRegister = false;
    bool deletingField = false;
    const std::string workspaceId =
        workspace->id;
    std::string hierarchyReplacementAddressId;
    std::string hierarchyReplacementBlockId;
    std::optional<TableSelectionSnapshot>
        fieldSelectionBeforeDelete;
    std::vector<std::string>
        fieldSelectionCandidates;
    if (const auto* page = regmap::findAddressSpace(*workspace, id)) {
        deletingPage = true;
        if (const auto position =
                pagePosition(*workspace, id)) {
            const auto& pages =
                workspace->addressSpaces;
            if (*position + 1 <
                pages.size()) {
                hierarchyReplacementAddressId =
                    pages[*position + 1].id;
            } else if (*position > 0) {
                hierarchyReplacementAddressId =
                    pages[*position - 1].id;
            }
        }
        RegisterDeletionImpact impact;
        impact.descriptionCount +=
            static_cast<std::size_t>(!page->description.empty());
        std::size_t registerCount = 0;
        for (const auto& block : page->blocks) {
            impact.descriptionCount +=
                static_cast<std::size_t>(!block.description.empty());
            registerCount += block.registers.size();
            for (const auto& reg : block.registers) {
                accumulateRegisterDeletionImpact(reg, impact);
            }
        }
        label = QStringLiteral("page %1").arg(fromUtf8(page->name));
        QStringList removedContent;
        appendDeletionCount(removedContent, page->blocks.size(),
                            QStringLiteral("Block"), QStringLiteral("Blocks"));
        appendDeletionCount(removedContent, registerCount,
                            QStringLiteral("Register"),
                            QStringLiteral("Registers"));
        removedContent.append(configuredDeletionItems(impact));
        compositeImpact =
            removedContent.empty()
                ? QStringLiteral("This Page contains no Blocks or Registers.")
                : QStringLiteral("This removes: %1.")
                      .arg(removedContent.join(QStringLiteral(", ")));
    } else if (const auto* block = regmap::findRegisterBlock(*workspace, id)) {
        deletingBlock = true;
        if (const auto position =
                blockPosition(*workspace, id)) {
            const auto& parent =
                workspace->addressSpaces[
                    position->page];
            hierarchyReplacementAddressId =
                parent.id;
            if (position->block + 1 <
                parent.blocks.size()) {
                hierarchyReplacementBlockId =
                    parent.blocks[
                        position->block + 1]
                        .id;
            } else if (
                position->block > 0) {
                hierarchyReplacementBlockId =
                    parent.blocks[
                        position->block - 1]
                        .id;
            }
        }
        label = QStringLiteral("block %1").arg(fromUtf8(block->name));
        RegisterDeletionImpact impact;
        impact.descriptionCount +=
            static_cast<std::size_t>(!block->description.empty());
        for (const auto& reg : block->registers) {
            accumulateRegisterDeletionImpact(reg, impact);
        }
        QStringList removedContent;
        appendDeletionCount(removedContent, block->registers.size(),
                            QStringLiteral("Register"),
                            QStringLiteral("Registers"));
        removedContent.append(configuredDeletionItems(impact));
        compositeImpact =
            removedContent.empty()
                ? QStringLiteral("This Block contains no Registers.")
                : QStringLiteral("This removes: %1.")
                      .arg(removedContent.join(QStringLiteral(", ")));
    } else if (const auto* reg = regmap::findRegister(*workspace, id)) {
        deletingRegister = true;
        label = QStringLiteral("register %1").arg(fromUtf8(reg->name));
    } else if (const auto* field = regmap::findField(*workspace, id)) {
        deletingField = true;
        fieldSelectionBeforeDelete =
            captureTableSelection(
                fieldView_,
                objectIdRole,
                propertyRole);
        fieldSelectionCandidates =
            neighboringRowObjectIds(
                fieldView_,
                id,
                objectIdRole);
        const auto* parent = parentFieldOf(*workspace, id);
        if (parent != nullptr && parent->type == regmap::FieldType::structure &&
            parent->members.size() == 1) {
            statusBar()->showMessage(
                QStringLiteral(
                    "Cannot delete the final Member of compound Field %1; "
                    "add another Member first (increase Width if needed), or delete "
                    "the compound Field")
                    .arg(fromUtf8(parent->name)),
                7000);
            return;
        }
        label = QStringLiteral("field %1").arg(fromUtf8(field->name));
        RegisterDeletionImpact impact;
        accumulateFieldContentsDeletionImpact(*field, impact);
        const QStringList removedContent = configuredDeletionItems(impact);
        if (!removedContent.empty()) {
            compositeImpact = QStringLiteral("This also removes: %1.")
                                  .arg(removedContent.join(QStringLiteral(", ")));
        }
    } else {
        statusBar()->showMessage(
            QStringLiteral("The target no longer exists; reopen the menu and try again"), 5000);
        return;
    }
    if (!compositeImpact.isEmpty()) {
        const auto answer = QMessageBox::warning(
            this, QStringLiteral("Delete Register-Map Objects"),
            QStringLiteral("Delete %1?\n\n%2\n\nThis can be restored with Ctrl+Z.")
                .arg(label, compositeImpact),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (answer != QMessageBox::Yes) {
            statusBar()->showMessage(
                QStringLiteral("Delete cancelled · %1 kept").arg(label),
                6000);
            return;
        }
    }

    const bool retargetDeletedBlock =
        deletingBlock &&
        id == selectedBlockId_;
    const bool retargetDeletedPage =
        deletingPage &&
        id == selectedAddressId_;
    bool restoreHierarchyFocus =
        false;
    if (controller_.editWorkspace(QStringLiteral("Delete %1").arg(label),
                                  [id](regmap::Workspace& candidate) {
                                      static_cast<void>(regmap::removeObject(candidate, id));
                                  })) {
        if (deletingField && id == selectedFieldId_) {
            selectedFieldId_.clear();
            const auto* updatedWorkspace =
                controller_.workspace();
            for (const auto& candidate :
                 fieldSelectionCandidates) {
                if (updatedWorkspace !=
                        nullptr &&
                    regmap::findField(
                        *updatedWorkspace,
                        candidate) !=
                        nullptr) {
                    selectedFieldId_ =
                        candidate;
                    break;
                }
            }
        } else if (deletingRegister && id == selectedRegisterId_) {
            selectedRegisterId_.clear();
            selectedFieldId_.clear();
            openFieldsRegisterId_.clear();
        } else if (retargetDeletedBlock) {
            selectedAddressId_ =
                hierarchyReplacementAddressId;
            selectedBlockId_ =
                hierarchyReplacementBlockId;
            selectedRegisterId_.clear();
            selectedFieldId_.clear();
            openFieldsRegisterId_.clear();
            activeNavigationObjectId_ =
                !selectedBlockId_.empty()
                    ? selectedBlockId_
                : (!selectedAddressId_.empty()
                       ? selectedAddressId_
                       : workspaceId);
            restoreHierarchyFocus =
                true;
        } else if (retargetDeletedPage) {
            selectedAddressId_ =
                hierarchyReplacementAddressId;
            selectedBlockId_.clear();
            selectedRegisterId_.clear();
            selectedFieldId_.clear();
            openFieldsRegisterId_.clear();
            activeNavigationObjectId_ =
                !selectedAddressId_.empty()
                    ? selectedAddressId_
                    : workspaceId;
            restoreHierarchyFocus =
                true;
        }
        refreshProject();
        if (deletingField &&
            fieldSelectionBeforeDelete) {
            const auto* updatedWorkspace =
                controller_.workspace();
            retargetRemovedSelection(
                *fieldSelectionBeforeDelete,
                id,
                selectedFieldId_,
                [updatedWorkspace](
                    const std::string&
                        candidate) {
                    return updatedWorkspace !=
                            nullptr &&
                        regmap::findField(
                            *updatedWorkspace,
                            candidate) !=
                            nullptr;
                });
            restoreTableSelection(
                fieldView_,
                *fieldSelectionBeforeDelete,
                objectIdRole,
                propertyRole);
            QTimer::singleShot(
                0,
                fieldView_,
                [view = fieldView_] {
                    view->window()
                        ->activateWindow();
                    view->setFocus(
                        Qt::OtherFocusReason);
                });
        }
        if (restoreHierarchyFocus) {
            QTimer::singleShot(
                0,
                hierarchyView_,
                [this, view =
                           hierarchyView_] {
                    view->window()
                        ->activateWindow();
                    view->setFocus(
                        Qt::OtherFocusReason);
                    lastCommandView_ =
                        view;
                    updateEditActions();
                });
        }
        statusBar()->showMessage(QStringLiteral("Deleted %1 · Ctrl+Z to restore").arg(label), 5000);
    }
}

bool MainWindow::navigateToObjectImpl(
    const std::string& id,
    const bool focusTarget)
{
    const auto* workspace = controller_.workspace();
    if (workspace == nullptr || id.empty()) {
        return false;
    }
    const bool hierarchyHadFocus =
        hierarchyView_->hasFocus();
    const auto navigationMessage =
        [](const QString& message,
           const bool clearedTagFilter) {
            return clearedTagFilter
                ? message +
                      QStringLiteral(
                          " · Tag filter cleared")
                : message;
        };

    if (workspace->id == id) {
        selectedAddressId_.clear();
        selectedBlockId_.clear();
        selectedRegisterId_.clear();
        selectedFieldId_.clear();
        openFieldsRegisterId_.clear();
        activeNavigationObjectId_.clear();
        lastCommandView_ =
            hierarchyView_;
        refreshProject();
        updateFavoritePresentation();
        if (focusTarget) {
            hierarchyView_->setFocus(
                Qt::OtherFocusReason);
        }
        statusBar()->showMessage(
            navigationMessage(
                QStringLiteral(
                    "Located workspace"),
                false),
            3000);
        return true;
    }

    for (const auto& page : workspace->addressSpaces) {
        if (page.id == id) {
            selectedAddressId_ = page.id;
            selectedBlockId_.clear();
            selectedRegisterId_.clear();
            selectedFieldId_.clear();
            openFieldsRegisterId_.clear();
            activeNavigationObjectId_ = page.id;
            lastCommandView_ =
                hierarchyView_;
            refreshProject();
            addSelectedObjectToRecent();
            if (focusTarget) {
                hierarchyView_->setFocus(
                    Qt::OtherFocusReason);
            }
            statusBar()->showMessage(
                navigationMessage(
                    QStringLiteral(
                        "Located page %1")
                        .arg(
                            fromUtf8(
                                page.name)),
                    false),
                3000);
            return true;
        }
        for (const auto& block : page.blocks) {
            if (block.id == id) {
                selectedAddressId_ = page.id;
                selectedBlockId_ = block.id;
                selectedRegisterId_.clear();
                selectedFieldId_.clear();
                openFieldsRegisterId_.clear();
                activeNavigationObjectId_ = block.id;
                lastCommandView_ =
                    hierarchyView_;
                refreshProject();
                addSelectedObjectToRecent();
                if (focusTarget) {
                    hierarchyView_->setFocus(
                        Qt::OtherFocusReason);
                }
                statusBar()->showMessage(
                    navigationMessage(
                        QStringLiteral(
                            "Located block %1")
                            .arg(
                                fromUtf8(
                                    block.name)),
                        false),
                    3000);
                return true;
            }
            for (const auto& reg : block.registers) {
                bool registerMatch = reg.id == id;
                std::string enumValueId;
                if (!registerMatch) {
                    const auto enumValue = std::ranges::find_if(
                        reg.enumValues, [&](const regmap::EnumValue& value) {
                            return value.id == id;
                        });
                    if (enumValue != reg.enumValues.end()) {
                        registerMatch = true;
                        enumValueId = enumValue->id;
                    }
                }
                std::string fieldId;
                const auto findFieldOwner =
                    [&](const auto& self, const std::vector<regmap::Field>& fields) -> bool {
                    for (const auto& field : fields) {
                        if (field.id == id) {
                            fieldId = field.id;
                            return true;
                        }
                        const auto enumValue = std::ranges::find_if(
                            field.enumValues, [&](const regmap::EnumValue& value) {
                                return value.id == id;
                            });
                        if (enumValue != field.enumValues.end()) {
                            fieldId = field.id;
                            enumValueId = enumValue->id;
                            return true;
                        }
                        if (self(self, field.members)) {
                            return true;
                        }
                    }
                    return false;
                };
                if (!registerMatch && !findFieldOwner(findFieldOwner, reg.fields)) {
                    continue;
                }

                selectedAddressId_ = page.id;
                selectedBlockId_ = block.id;
                selectedRegisterId_ = reg.id;
                const bool canOpenField =
                    !fieldId.empty() && !reg.reserved &&
                    reg.type == regmap::FieldType::structure;
                if (canOpenField) {
                    selectedFieldId_ = fieldId;
                    openFieldsRegisterId_ = reg.id;
                } else if (
                    !enumValueId.empty() &&
                    fieldId.empty() &&
                    (reg.type ==
                         regmap::FieldType::
                             boolean ||
                     reg.type ==
                         regmap::FieldType::
                             enumeration ||
                     !reg.enumValues.empty())) {
                    selectedFieldId_.clear();
                    openFieldsRegisterId_ =
                        reg.id;
                } else {
                    selectedFieldId_.clear();
                    openFieldsRegisterId_.clear();
                }
                const bool clearsTagFilter =
                    !selectedTagFilter_.empty() &&
                    std::ranges::find(
                        reg.tags,
                        selectedTagFilter_) ==
                        reg.tags.end();
                if (clearsTagFilter) {
                    selectedTagFilter_.clear();
                }
                activeNavigationObjectId_ = reg.id;
                if (!enumValueId.empty() &&
                    (fieldId.empty() ||
                     canOpenField)) {
                    fieldEditContextActive_ =
                        false;
                    lastCellTable_ =
                        enumView_;
                    lastCommandView_ =
                        enumView_;
                } else if (canOpenField) {
                    fieldEditContextActive_ =
                        true;
                    lastCellTable_ =
                        fieldView_;
                    lastCommandView_ =
                        fieldView_;
                } else {
                    fieldEditContextActive_ =
                        false;
                    lastCellTable_ =
                        registerView_;
                    lastCommandView_ =
                        registerView_;
                }
                refreshProject();
                selectRegister(reg.id);
                if (canOpenField) {
                    selectField(fieldId);
                } else if (!fieldId.empty() && registerView_->currentIndex().isValid()) {
                    const QModelIndex typeIndex =
                        registerModel_->index(registerView_->currentIndex().row(),
                                              registerTypeColumn);
                    registerView_->setCurrentIndex(typeIndex);
                    registerView_->scrollTo(typeIndex);
                    registerView_->setFocus(Qt::OtherFocusReason);
                }
                const bool canOpenEnum =
                    !enumValueId.empty() && (fieldId.empty() || canOpenField);
                if (canOpenEnum) {
                    for (int row = 0; row < enumModel_->rowCount(); ++row) {
                        const QModelIndex enumIndex =
                            enumModel_->index(row, enumNameColumn);
                        if (enumIndex.data(objectIdRole).toString().toUtf8().toStdString() !=
                            enumValueId) {
                            continue;
                        }
                        enumView_->setCurrentIndex(enumIndex);
                        enumView_->scrollTo(enumIndex);
                        WorkbenchControls::focusWhenVisible(enumView_, Qt::OtherFocusReason);
                        break;
                    }
                }
                if (canOpenEnum) {
                    fieldEditContextActive_ =
                        false;
                    lastCellTable_ =
                        enumView_;
                    lastCommandView_ =
                        enumView_;
                } else if (canOpenField) {
                    fieldEditContextActive_ =
                        true;
                    lastCellTable_ =
                        fieldView_;
                    lastCommandView_ =
                        fieldView_;
                } else {
                    fieldEditContextActive_ =
                        false;
                    lastCellTable_ =
                        registerView_;
                    lastCommandView_ =
                        registerView_;
                }
                updateEditActions();
                if (hierarchyHadFocus ||
                    focusTarget) {
                    if (canOpenEnum) {
                        WorkbenchControls::focusWhenVisible(enumView_,
                            Qt::OtherFocusReason);
                    } else if (
                        canOpenField) {
                        WorkbenchControls::focusWhenVisible(fieldView_,
                            Qt::OtherFocusReason);
                    } else {
                        registerView_->setFocus(
                            Qt::OtherFocusReason);
                    }
                }
                const std::string navigatedRegisterId =
                    reg.id;
                QTimer::singleShot(
                    0, this,
                    [this,
                     navigatedRegisterId,
                     canOpenEnum,
                     canOpenField] {
                        if (selectedRegisterId_ !=
                            navigatedRegisterId) {
                            return;
                        }
                        if (canOpenEnum) {
                            fieldEditContextActive_ =
                                false;
                            lastCellTable_ =
                                enumView_;
                            lastCommandView_ =
                                enumView_;
                        } else if (
                            canOpenField) {
                            fieldEditContextActive_ =
                                true;
                            lastCellTable_ =
                                fieldView_;
                            lastCommandView_ =
                                fieldView_;
                        } else {
                            fieldEditContextActive_ =
                                false;
                            lastCellTable_ =
                                registerView_;
                            lastCommandView_ =
                                registerView_;
                        }
                        updateEditActions();
                    });
                addSelectedObjectToRecent();
                QString located =
                    QStringLiteral("Located register %1").arg(fromUtf8(reg.name));
                if (!fieldId.empty()) {
                    if (const auto* field = findField(reg, fieldId)) {
                        located = QStringLiteral("Located field %1").arg(fromUtf8(field->name));
                    } else {
                        located = QStringLiteral("Located field");
                    }
                }
                if (canOpenEnum) {
                    if (const auto* enumValue =
                            regmap::findEnumValue(*workspace, enumValueId)) {
                        located = QStringLiteral("Located enum value %1")
                                      .arg(fromUtf8(enumValue->name));
                    }
                }
                if (!fieldId.empty() && !canOpenField) {
                    const auto* field = findField(reg, fieldId);
                    located =
                        QStringLiteral("Located register %1; set Type to field to edit %2")
                            .arg(fromUtf8(reg.name),
                                 field == nullptr ? QStringLiteral("this field")
                                                  : fromUtf8(field->name));
                }
                statusBar()->showMessage(
                    navigationMessage(
                        located,
                        clearsTagFilter),
                    fieldId.empty() ||
                            canOpenField
                        ? 3000
                        : 6000);
                return true;
            }
        }
    }
    return false;
}

void MainWindow::rebuildSearchResults()
{
    const QString nextQuery =
        globalSearchEdit_->text().trimmed();
    std::string previousTargetId;
    if (nextQuery == searchQuery_ &&
        searchResultIndex_ >= 0 &&
        static_cast<std::size_t>(
            searchResultIndex_) <
            searchResults_.size()) {
        previousTargetId =
            searchResults_[
                static_cast<std::size_t>(
                    searchResultIndex_)];
    }
    searchResults_.clear();
    searchResultLabels_.clear();
    searchResultIndex_ = -1;
    searchQuery_ = nextQuery;
    const auto* workspace = controller_.workspace();
    if (workspace == nullptr || searchQuery_.isEmpty()) {
        return;
    }

    if (!searchIndexValid_) {
        searchIndex_.clear();
        const auto addSearchEntry =
            [&](const std::string& id,
                const QString& label,
                const QStringList& values) {
            searchIndex_.push_back({id, label, values});
        };
        const auto addEnumValues =
            [&](const std::vector<regmap::EnumValue>& values,
                const QString& ownerPath) {
            for (const auto& value : values) {
                addSearchEntry(
                    value.id,
                    QStringLiteral(
                        "Enum · %1 / %2")
                        .arg(
                            ownerPath,
                            fromUtf8(
                                value.name)),
                    {fromUtf8(value.name),
                     fromUtf8(value.id),
                     fromUtf8(
                         value.value
                             .toHexString()),
                     fromUtf8(
                         value.description),
                     ownerPath});
            }
        };

        addSearchEntry(
            workspace->id,
            QStringLiteral("Workspace · %1")
                .arg(
                    fromUtf8(
                        workspace->name)),
            {fromUtf8(workspace->name),
             fromUtf8(workspace->id)});
        for (const auto& page : workspace->addressSpaces) {
            const QString pagePath =
                fromUtf8(page.name);
            addSearchEntry(
                page.id,
                QStringLiteral("Page · %1 @ %2")
                    .arg(pagePath, hex(page.baseAddress)),
                {fromUtf8(page.name),
                 fromUtf8(page.id),
                 hex(page.baseAddress),
                 fromUtf8(page.description)});
            for (const auto& block : page.blocks) {
                const QString blockPath =
                    QStringLiteral("%1 / %2")
                        .arg(
                            pagePath,
                            fromUtf8(
                                block.name));
                std::uint64_t blockAbsoluteAddress = 0;
                const bool blockAddressOverflow =
                    addOverflow(
                        page.baseAddress,
                        block.baseAddress,
                        blockAbsoluteAddress);
                const QString blockAddressText =
                    blockAddressOverflow
                        ? QStringLiteral("overflow")
                        : hex(blockAbsoluteAddress);
                addSearchEntry(
                    block.id,
                    QStringLiteral("Block · %1 @ %2")
                        .arg(blockPath, blockAddressText),
                    {fromUtf8(block.name),
                     fromUtf8(block.id),
                     hex(block.baseAddress),
                     blockAddressText,
                     fromUtf8(
                         block.description),
                     blockPath});
                for (const auto& reg : block.registers) {
                    std::uint64_t pageBlockAddress = 0;
                    std::uint64_t absoluteAddress = 0;
                    const bool addressOverflow =
                        addOverflow(page.baseAddress, block.baseAddress, pageBlockAddress) ||
                        addOverflow(pageBlockAddress, reg.offset, absoluteAddress);
                    QStringList registerValues{
                        fromUtf8(reg.name), fromUtf8(reg.id), hex(reg.offset),
                        addressOverflow ? QStringLiteral("overflow") : hex(absoluteAddress),
                        registerTypeText(reg), accessText(reg.access), tagsText(reg.tags),
                        fromUtf8(reg.description)};
                    const QString registerPath =
                        QStringLiteral(
                            "%1 / %2")
                            .arg(
                                blockPath,
                                fromUtf8(
                                    reg.name));
                    const QString registerAddressText =
                        addressOverflow
                            ? QStringLiteral("overflow")
                            : hex(absoluteAddress);
                    const QString registerResultPath =
                        QStringLiteral("%1 @ %2")
                            .arg(
                                registerPath,
                                registerAddressText);
                    registerValues.push_back(
                        registerPath);
                    addSearchEntry(
                        reg.id,
                        QStringLiteral(
                            "Register · %1")
                            .arg(
                                registerResultPath),
                        registerValues);
                    addEnumValues(
                        reg.enumValues,
                        registerResultPath);

                    const auto visitFields =
                        [&](const auto& self, const std::vector<regmap::Field>& fields,
                            const QString& parentPath) -> void {
                        for (const auto& field : fields) {
                            const QString path = parentPath.isEmpty()
                                ? fromUtf8(field.name)
                                : parentPath + QStringLiteral(".") + fromUtf8(field.name);
                            QStringList fieldValues{
                                fromUtf8(field.name), fromUtf8(field.id), path,
                                QString::number(field.msb), QString::number(field.lsb),
                                fieldTypeText(field), accessText(field.softwareAccess),
                                fromUtf8(field.description)};
                            const QString fieldPath =
                                QStringLiteral(
                                    "%1 / %2 @ %3")
                                    .arg(
                                        registerPath,
                                        path,
                                        registerAddressText);
                            fieldValues.push_back(
                                fieldPath);
                            addSearchEntry(
                                field.id,
                                QStringLiteral(
                                    "Field · %1")
                                    .arg(
                                        fieldPath),
                                fieldValues);
                            addEnumValues(
                                field.enumValues,
                                fieldPath);
                            self(self, field.members, path);
                        }
                    };
                    visitFields(visitFields, reg.fields, {});
                }
            }
        }
        searchIndexValid_ = true;
    }
    std::set<std::string> seen;
    std::vector<const SearchEntry*> exactMatches;
    std::vector<const SearchEntry*> partialMatches;
    exactMatches.reserve(searchIndex_.size());
    partialMatches.reserve(searchIndex_.size());
    for (const auto& entry : searchIndex_) {
        if (seen.contains(entry.id)) continue;
        const bool exact = std::ranges::any_of(entry.values, [&](const QString& value) {
            return value.compare(searchQuery_, Qt::CaseInsensitive) == 0;
        });
        const bool partial = exact || std::ranges::any_of(entry.values, [&](const QString& value) {
            return value.contains(searchQuery_, Qt::CaseInsensitive);
        });
        if (!partial) continue;
        seen.insert(entry.id);
        if (exact) {
            exactMatches.push_back(&entry);
        } else {
            partialMatches.push_back(&entry);
        }
    }
    searchResults_.reserve(exactMatches.size() + partialMatches.size());
    searchResultLabels_.reserve(exactMatches.size() + partialMatches.size());
    const auto append = [this](const SearchEntry* entry) {
        searchResults_.push_back(entry->id);
        searchResultLabels_.push_back(entry->label);
    };
    // Preserve the former front-insertion order without repeatedly moving all
    // previously collected results. Partial matches retain traversal order.
    for (auto it = exactMatches.rbegin(); it != exactMatches.rend(); ++it) append(*it);
    for (const auto* entry : partialMatches) append(entry);
    if (!previousTargetId.empty()) {
        const auto previousTarget =
            std::ranges::find(
                searchResults_,
                previousTargetId);
        if (previousTarget !=
            searchResults_.end()) {
            searchResultIndex_ =
                static_cast<int>(
                    std::distance(
                        searchResults_.begin(),
                        previousTarget));
        }
    }
}

void MainWindow::refreshSearchCompletion()
{
    if (searchCompletionModel_ == nullptr ||
        searchCompleter_ == nullptr ||
        globalSearchEdit_ == nullptr) {
        return;
    }
    rebuildSearchResults();
    searchCompletionModel_->clear();
    const std::size_t visibleCount =
        std::min<std::size_t>(
            searchResults_.size(),
            maximumVisibleSearchResults);
    for (std::size_t index = 0;
         index < visibleCount;
         ++index) {
        auto* result =
            new QStandardItem(
                searchResultLabels_[index]);
        result->setEditable(false);
        result->setData(
            fromUtf8(
                searchResults_[index]),
            objectIdRole);
        result->setToolTip(
            searchResultLabels_[index]);
        searchCompletionModel_->appendRow(
            result);
    }
    if (searchQuery_.isEmpty()) {
        searchResultLabel_->clear();
        searchResultLabel_->setProperty(
            "state", QStringLiteral("idle"));
        searchResultLabel_->style()->unpolish(
            searchResultLabel_);
        searchResultLabel_->style()->polish(
            searchResultLabel_);
        if (searchCompleter_->popup() !=
            nullptr) {
            searchCompleter_->popup()->hide();
        }
        return;
    }
    const bool hasMatches =
        !searchResults_.empty();
    if (allSearchResultsButton_) {
        allSearchResultsButton_->setVisible(hasMatches);
        allSearchResultsButton_->setText(QStringLiteral("All (%1)").arg(searchResults_.size()));
    }
    searchResultLabel_->setText(
        hasMatches
            ? (searchResultIndex_ >= 0
                   ? QStringLiteral(
                         "%1/%2")
                         .arg(
                             searchResultIndex_ +
                             1)
                         .arg(
                             searchResults_
                                 .size())
                   : (searchResults_.size() == 1
                   ? QStringLiteral(
                         "1 match")
                   : QStringLiteral(
                         "%1 matches")
                         .arg(
                             searchResults_
                                 .size())))
            : QStringLiteral("No matches"));
    searchResultLabel_->setProperty(
        "state",
        hasMatches
            ? QStringLiteral("matches")
            : QStringLiteral("empty"));
    searchResultLabel_->setToolTip(
        hasMatches
            ? QStringLiteral(
                  "Select a suggestion or open All Search Results.")
            : QStringLiteral(
                  "No object matches this text. Press Escape to clear the search."));
    searchResultLabel_->style()->unpolish(
        searchResultLabel_);
    searchResultLabel_->style()->polish(
        searchResultLabel_);
    searchCompleter_->setCompletionPrefix(
        QString{});
    if (visibleCount > 0 &&
        globalSearchEdit_->hasFocus()) {
        QRect popupRect =
            globalSearchEdit_->rect();
        popupRect.setWidth(
            std::max(
                460,
                globalSearchEdit_->width()));
        searchCompleter_->complete(
            popupRect);
    }
}

void MainWindow::runSearch()
{
    if (globalSearchEdit_->text().trimmed().isEmpty()) {
        globalSearchEdit_->setFocus();
        searchResultLabel_->clear();
        return;
    }
    if (searchQuery_ != globalSearchEdit_->text().trimmed() || searchResults_.empty()) {
        rebuildSearchResults();
    }
    if (searchResults_.empty()) {
        searchResultLabel_->setText(QStringLiteral("No matches"));
        searchResultLabel_->setProperty(
            "state", QStringLiteral("empty"));
        searchResultLabel_->style()->unpolish(
            searchResultLabel_);
        searchResultLabel_->style()->polish(
            searchResultLabel_);
        statusBar()->showMessage(QStringLiteral("No matching register-map object"), 3000);
        return;
    }

    const int count = static_cast<int>(searchResults_.size());
    const int targetIndex = (searchResultIndex_ + 1) % count;
    const std::string targetId =
        searchResults_[
            static_cast<std::size_t>(
                targetIndex)];
    static_cast<void>(navigateToObject(
        targetId));
    const auto refreshedTarget =
        std::ranges::find(
            searchResults_,
            targetId);
    searchResultIndex_ =
        refreshedTarget !=
                searchResults_.end()
        ? static_cast<int>(
              std::distance(
                  searchResults_.begin(),
                  refreshedTarget))
        : targetIndex;
    searchResultLabel_->setText(
        QStringLiteral("%1/%2").arg(searchResultIndex_ + 1).arg(count));
    searchResultLabel_->setProperty(
        "state", QStringLiteral("matches"));
    searchResultLabel_->style()->unpolish(
        searchResultLabel_);
    searchResultLabel_->style()->polish(
        searchResultLabel_);
}

void MainWindow::clearSearch()
{
    if (allSearchResultsButton_) allSearchResultsButton_->hide();
    globalSearchEdit_->clear();
    searchQuery_.clear();
    lastTypedSearchText_.clear();
    searchResults_.clear();
    searchResultLabels_.clear();
    searchCompletionModel_->clear();
    searchResultIndex_ = -1;
    searchResultLabel_->clear();
    searchResultLabel_->setProperty(
        "state", QStringLiteral("idle"));
    searchResultLabel_->style()->unpolish(
        searchResultLabel_);
    searchResultLabel_->style()->polish(
        searchResultLabel_);
    if (searchCompleter_->popup() != nullptr) {
        searchCompleter_->popup()->hide();
    }
    if (registerView_->currentIndex().isValid()) {
        registerView_->setFocus(Qt::ShortcutFocusReason);
    } else {
        hierarchyView_->setFocus(Qt::ShortcutFocusReason);
    }
    statusBar()->showMessage(
        QStringLiteral("Search cleared"),
        2000);
}

void MainWindow::copySelection()
{
    QWidget* focus = QApplication::focusWidget();
    if (auto* edit =
            commandTextEditor(
                focus,
                globalSearchEdit_,
                searchCompleter_)) {
        edit->copy();
        return;
    }
    if (focusUsesChoiceEditor(focus)) {
        return;
    }
    if (focusBelongsToWidgetOutsidePopup(focus, hierarchyView_)) {
        copyHierarchySelection();
        return;
    }
    QTableView* view = nullptr;
    for (QTableView* candidate :
         {registerView_, fieldView_, enumView_, problemsView_, generatedView_, diffView_}) {
        if (focusBelongsToWidgetOutsidePopup(focus, candidate)) {
            view = candidate;
            break;
        }
    }
    if (view == nullptr &&
        lastCommandView_ == hierarchyView_ &&
        hierarchyView_->isVisible() &&
        hierarchyView_->currentIndex()
            .isValid()) {
        copyHierarchySelection();
        return;
    }
    auto* rememberedTable =
        qobject_cast<QTableView*>(
            lastCommandView_);
    if (view == nullptr &&
        rememberedTable != nullptr &&
        rememberedTable->isVisible() &&
        (rememberedTable->currentIndex().isValid() ||
         (rememberedTable->selectionModel() != nullptr &&
          !rememberedTable->selectionModel()
               ->selectedIndexes()
               .empty()))) {
        view = rememberedTable;
    }
    if (view == nullptr) {
        statusBar()->showMessage(
            QStringLiteral(
                "Copy skipped: select cells or a Page / Block first"),
            4000);
        return;
    }
    QModelIndexList indexes = view->selectionModel()->selectedIndexes();
    if (view->currentIndex().isValid() &&
        !view->selectionModel()->isSelected(
            view->currentIndex())) {
        view->selectionModel()->select(
            view->currentIndex(),
            QItemSelectionModel::
                ClearAndSelect);
        indexes = {
            view->currentIndex()};
    }
    if (indexes.empty()) {
        if (view->currentIndex().isValid()) {
            indexes.push_back(view->currentIndex());
        } else {
            statusBar()->showMessage(QStringLiteral("Copy skipped: select at least one cell"),
                                     4000);
            return;
        }
    }
    bool excludedAddRow = false;
    bool excludedHiddenColumn = false;
    indexes.removeIf(
        [&](const QModelIndex& index) {
            if (index
                    .data(addRowRole)
                    .toBool()) {
                excludedAddRow = true;
                return true;
            }
            if (view->isColumnHidden(
                    index.column())) {
                excludedHiddenColumn =
                    true;
                return true;
            }
            return false;
        });
    if (indexes.empty()) {
        statusBar()->showMessage(
            excludedAddRow
                ? QStringLiteral(
                      "Copy skipped: the + row is an Add action. Select existing data cells instead.")
                : QStringLiteral(
                      "Copy skipped: select at least one visible data cell"),
            5000);
        return;
    }
    std::set<int> selectedRows;
    std::set<int> selectedColumns;
    for (const QModelIndex& index : indexes) {
        selectedRows.insert(
            index.row());
        selectedColumns.insert(
            index.column());
    }
    const std::vector<int> rows(
        selectedRows.begin(),
        selectedRows.end());
    const std::vector<int> columns(
        selectedColumns.begin(),
        selectedColumns.end());
    const auto consecutive =
        [](const std::vector<int>& values) {
            for (std::size_t index = 1;
                 index < values.size();
                 ++index) {
                if (values[index] !=
                    values[index - 1] + 1) {
                    return false;
                }
            }
            return true;
        };
    std::vector<int> visibleColumns;
    for (int column = 0;
         column <
         view->model()->columnCount();
         ++column) {
        if (!view->isColumnHidden(
                column)) {
            visibleColumns.push_back(
                column);
        }
    }
    const auto firstVisible =
        std::ranges::find(
            visibleColumns,
            columns.front());
    bool consecutiveVisibleColumns =
        firstVisible !=
            visibleColumns.end();
    if (consecutiveVisibleColumns) {
        const auto firstPosition =
            static_cast<std::size_t>(
                std::distance(
                    visibleColumns.begin(),
                    firstVisible));
        consecutiveVisibleColumns =
            firstPosition +
                columns.size() <=
            visibleColumns.size();
        for (std::size_t index = 0;
             consecutiveVisibleColumns &&
             index < columns.size();
             ++index) {
            consecutiveVisibleColumns =
                visibleColumns[
                    firstPosition +
                    index] ==
                columns[index];
        }
    }
    const qsizetype selectedArea =
        static_cast<qsizetype>(
            rows.size()) *
        static_cast<qsizetype>(
            columns.size());
    if (indexes.size() != selectedArea ||
        !consecutive(rows) ||
        !consecutiveVisibleColumns) {
        statusBar()->showMessage(
            QStringLiteral(
                "Copy skipped: select one cell or a contiguous rectangular range of visible cells"),
            5000);
        return;
    }
    QStringList lines;
    for (const int row : rows) {
        QStringList values;
        for (const int column :
             columns) {
            const QModelIndex index = view->model()->index(row, column);
            values << tabularCellText(
                index.data()
                    .toString());
        }
        lines << values.join('\t');
    }
    auto* mimeData = new QMimeData;
    mimeData->setText(lines.join('\n'));
    mimeData->setData(QString::fromLatin1(tableClipboardMimeType), QByteArrayLiteral("1"));
    QApplication::clipboard()->setMimeData(mimeData);
    QString message =
        QStringLiteral(
            "Copied %1 × %2 cells (%3 total)")
            .arg(rows.size())
            .arg(columns.size())
            .arg(indexes.size());
    QStringList exclusions;
    if (excludedAddRow) {
        exclusions.push_back(
            QStringLiteral(
                "+ row"));
    }
    if (excludedHiddenColumn) {
        exclusions.push_back(
            QStringLiteral(
                "hidden columns"));
    }
    if (!exclusions.isEmpty()) {
        message +=
            QStringLiteral(
                "; excluded %1")
                .arg(
                    exclusions.join(
                        QStringLiteral(
                            " and ")));
    }
    statusBar()->showMessage(
        message, 4000);
}

void MainWindow::pasteSelection()
{
    QWidget* focus = QApplication::focusWidget();
    if (auto* edit =
            commandTextEditor(
                focus,
                globalSearchEdit_,
                searchCompleter_)) {
        edit->paste();
        return;
    }
    if (focusUsesChoiceEditor(focus)) {
        return;
    }
    if (focusBelongsToWidgetOutsidePopup(focus, hierarchyView_)) {
        pasteHierarchySelection();
        return;
    }
    QTableView* view = nullptr;
    for (QTableView* candidate : {registerView_, fieldView_, enumView_}) {
        if (focusBelongsToWidgetOutsidePopup(focus, candidate)) {
            view = candidate;
            break;
        }
    }
    if (view == nullptr &&
        lastCommandView_ == hierarchyView_ &&
        hierarchyView_->isVisible() &&
        hierarchyView_->currentIndex()
            .isValid()) {
        pasteHierarchySelection();
        return;
    }
    auto* rememberedTable =
        qobject_cast<QTableView*>(
            lastCommandView_);
    if (view == nullptr &&
        rememberedTable != nullptr &&
        (rememberedTable ==
             registerView_ ||
         rememberedTable ==
             fieldView_ ||
         rememberedTable ==
             enumView_) &&
        rememberedTable->isVisible() &&
        (rememberedTable->currentIndex().isValid() ||
         (rememberedTable->selectionModel() != nullptr &&
          !rememberedTable->selectionModel()
               ->selectedIndexes()
               .empty()))) {
        view = rememberedTable;
    }
    if (view == nullptr) {
        statusBar()->showMessage(
            QStringLiteral(
                "Paste skipped: select a Register, Field, or Enum cell first"),
            4000);
        return;
    }
    QModelIndexList selected = view->selectionModel()->selectedIndexes();
    if (view->currentIndex().isValid() &&
        !view->selectionModel()->isSelected(view->currentIndex())) {
        view->selectionModel()->select(
            view->currentIndex(),
            QItemSelectionModel::
                ClearAndSelect);
        selected = {
            view->currentIndex()};
    }
    if (selected.empty() && !view->currentIndex().isValid()) {
        statusBar()->showMessage(QStringLiteral("Paste skipped: select at least one cell"),
                                 4000);
        return;
    }
    bool excludedAddRowTarget = false;
    bool excludedHiddenTarget = false;
    selected.removeIf(
        [&](const QModelIndex& index) {
            if (index
                    .data(addRowRole)
                    .toBool()) {
                excludedAddRowTarget =
                    true;
                return true;
            }
            if (view->isColumnHidden(
                    index.column())) {
                excludedHiddenTarget =
                    true;
                return true;
            }
            return false;
        });
    if (selected.empty()) {
        statusBar()->showMessage(
            excludedAddRowTarget
                ? QStringLiteral(
                      "Paste skipped: the + row is an Add action. Select existing data cells instead.")
                : QStringLiteral(
                      "Paste skipped: select at least one visible data cell"),
            5000);
        return;
    }

    const QMimeData* mimeData = QApplication::clipboard()->mimeData();
    const bool copiedFromWorkbenchTable =
        mimeData != nullptr &&
        mimeData->hasFormat(QString::fromLatin1(tableClipboardMimeType));
    if (
        mimeData == nullptr ||
        (!copiedFromWorkbenchTable &&
         !mimeData->hasText())) {
        statusBar()->showMessage(
            QStringLiteral(
                "Paste skipped: the clipboard contains no text"),
            4000);
        return;
    }
    QString clipboard = mimeData == nullptr ? QString{} : mimeData->text();
    clipboard.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    clipboard.replace('\r', '\n');
    TabularTextParseResult parsed;
    const bool hasTabularSeparators =
        clipboard.contains(
            QLatin1Char('\t')) ||
        clipboard.contains(
            QLatin1Char('\n'));
    if (!copiedFromWorkbenchTable &&
        !hasTabularSeparators) {
        parsed.rows.push_back(
            QStringList{clipboard});
    } else {
        parsed =
            parseTabularText(clipboard);
    }
    if (!parsed.error.isEmpty()) {
        statusBar()->showMessage(
            QStringLiteral(
                "Paste skipped: malformed tabular text (%1)")
                .arg(parsed.error),
            6000);
        return;
    }
    QList<QStringList>& rows =
        parsed.rows;
    if (!copiedFromWorkbenchTable &&
        !rows.empty() &&
        rows.back().size() == 1 &&
        rows.back().front().isEmpty()) {
        rows.removeLast();
    }
    if (rows.empty()) {
        statusBar()->showMessage(
            QStringLiteral(
                "Paste skipped: the clipboard text is empty"),
            4000);
        return;
    }

    struct PasteTarget {
        std::string objectId;
        std::string property;
        QString value;
        int row{0};
        int column{0};
        QString objectName;
        QString propertyName;
    };
    std::vector<PasteTarget> targets;
    std::size_t skipped = 0;
    QString firstSkipped;
    const auto recordSkipped = [&](QString reason) {
        ++skipped;
        if (firstSkipped.isEmpty()) {
            firstSkipped = std::move(reason);
        }
    };
    const auto appendTarget = [&](const QModelIndex& target, const QString& text) {
        if (!target.isValid()) {
            recordSkipped(
                QStringLiteral(
                    "source data extends beyond the visible table"));
            return;
        }
        if (target.data(addRowRole).toBool()) {
            recordSkipped(
                QStringLiteral("the + row is an Add action"));
            return;
        }
        const std::string objectId =
            target.data(objectIdRole).toString().toUtf8().toStdString();
        const std::string property =
            target.data(propertyRole).toString().toUtf8().toStdString();
        const QString objectName =
            view->model()->index(target.row(), 0).data().toString();
        const QString propertyName =
            view->model()->headerData(target.column(), Qt::Horizontal).toString();
        if (property.empty()) {
            recordSkipped(
                target.data(openFieldsRole).toBool()
                    ? QStringLiteral("%1 / %2 is an action, not an editable value")
                          .arg(objectName, propertyName)
                    : QStringLiteral("%1 / %2 is calculated or read-only")
                          .arg(objectName, propertyName));
            return;
        }
        if (objectId.empty()) {
            recordSkipped(
                QStringLiteral("%1 / %2 has no editable object")
                    .arg(objectName, propertyName));
            return;
        }
        const bool duplicate =
            std::ranges::any_of(targets, [&](const PasteTarget& existing) {
                return existing.objectId == objectId && existing.property == property;
            });
        if (!duplicate) {
            targets.push_back(PasteTarget{objectId, property, text, target.row(),
                                          target.column(), objectName, propertyName});
        }
    };

    const QStringList& firstCells =
        rows.front();
    const bool scalarClipboard = rows.size() == 1 && firstCells.size() == 1;
    int sourceColumnCount = 0;
    for (const QStringList& row :
         rows) {
        sourceColumnCount =
            std::max(
                sourceColumnCount,
                static_cast<int>(
                    row.size()));
    }
    QModelIndex pasteStart =
        selected.empty() ? view->currentIndex() : selected.front();
    std::vector<int> visibleColumns;
    for (int column = 0;
         column <
         view->model()->columnCount();
         ++column) {
        if (!view->isColumnHidden(
                column)) {
            visibleColumns.push_back(
                column);
        }
    }
    std::set<int> selectedRows;
    std::set<int> selectedColumns;
    for (const QModelIndex& index :
         selected) {
        selectedRows.insert(
            index.row());
        selectedColumns.insert(
            index.column());
    }
    const std::vector<int> rowsInSelection(
        selectedRows.begin(),
        selectedRows.end());
    const std::vector<int> columnsInSelection(
        selectedColumns.begin(),
        selectedColumns.end());
    const auto consecutive =
        [](const std::vector<int>& values) {
            for (std::size_t index = 1;
                 index < values.size();
                 ++index) {
                if (values[index] !=
                    values[index - 1] + 1) {
                    return false;
                }
            }
            return true;
        };
    const auto firstVisible =
        std::ranges::find(
            visibleColumns,
            columnsInSelection.front());
    bool consecutiveVisibleColumns =
        firstVisible !=
            visibleColumns.end();
    if (consecutiveVisibleColumns) {
        const auto firstPosition =
            static_cast<std::size_t>(
                std::distance(
                    visibleColumns.begin(),
                    firstVisible));
        consecutiveVisibleColumns =
            firstPosition +
                columnsInSelection.size() <=
            visibleColumns.size();
        for (std::size_t index = 0;
             consecutiveVisibleColumns &&
             index <
                 columnsInSelection.size();
             ++index) {
            consecutiveVisibleColumns =
                visibleColumns[
                    firstPosition +
                    index] ==
                columnsInSelection[index];
        }
    }
    const qsizetype selectedArea =
        static_cast<qsizetype>(
            rowsInSelection.size()) *
        static_cast<qsizetype>(
            columnsInSelection.size());
    const bool contiguousSelection =
        selected.size() ==
            selectedArea &&
        consecutive(rowsInSelection) &&
        consecutiveVisibleColumns;
    if (contiguousSelection) {
        pasteStart =
            view->model()->index(
                rowsInSelection.front(),
                columnsInSelection.front());
    }
    if (!scalarClipboard && selected.size() > 1 && !contiguousSelection) {
        statusBar()->showMessage(
            QStringLiteral(
                "Paste skipped: multi-cell data requires one cell or a contiguous "
                "rectangular target"),
            5000);
        return;
    }
    if (scalarClipboard && selected.size() > 1) {
        std::ranges::sort(selected, [](const QModelIndex& left, const QModelIndex& right) {
            return left.row() == right.row() ? left.column() < right.column()
                                            : left.row() < right.row();
        });
        for (const QModelIndex& target : selected) {
            appendTarget(target, firstCells.front());
        }
    } else {
        const auto startColumn =
            std::ranges::find(
                visibleColumns,
                pasteStart.column());
        const std::size_t
            startColumnPosition =
                startColumn ==
                        visibleColumns.end()
                    ? visibleColumns.size()
                    : static_cast<
                          std::size_t>(
                          std::distance(
                              visibleColumns
                                  .begin(),
                              startColumn));
        for (int rowOffset = 0; rowOffset < rows.size(); ++rowOffset) {
            const QStringList& cells =
                rows[rowOffset];
            for (int columnOffset = 0; columnOffset < cells.size(); ++columnOffset) {
                const std::size_t
                    targetColumnPosition =
                        startColumnPosition +
                        static_cast<
                            std::size_t>(
                            columnOffset);
                appendTarget(
                    targetColumnPosition <
                            visibleColumns
                                .size()
                        ? view->model()
                              ->index(
                                  pasteStart
                                          .row() +
                                      rowOffset,
                                  visibleColumns[
                                      targetColumnPosition])
                        : QModelIndex{},
                    cells[columnOffset]);
            }
        }
    }

    if (targets.empty() || skipped > 0) {
        QString message =
            targets.empty()
                ? QStringLiteral("Paste skipped: no editable target cells")
                : QStringLiteral(
                      "Paste cancelled: all cells must have editable targets; %1")
                      .arg(quantityLabel(
                          skipped,
                          QStringLiteral("invalid target"),
                          QStringLiteral("invalid targets")));
        if (!firstSkipped.isEmpty()) {
            message += QStringLiteral("; first invalid target: ") +
                firstSkipped;
        }
        statusBar()->showMessage(message, 6000);
        return;
    }

    const regmap::Workspace* currentWorkspace =
        controller_.workspace();
    if (currentWorkspace == nullptr) {
        statusBar()->showMessage(
            QStringLiteral(
                "Paste cancelled: open a project first"),
            5000);
        return;
    }

    setProperty("pasteFullStateComparisons", qulonglong(0));
    const auto sourceRevision = controller_.modelRevision();
    regmap::Workspace candidate =
        *currentWorkspace;
    std::size_t changed = 0;
    std::size_t unchanged = 0;
    QString firstRejected;
    QModelIndex firstRejectedIndex;
    for (const auto& target : targets) {
        const PropertyEditResult result =
            applyPropertyEdit(
                target.objectId,
                target.property,
                target.value,
                false,
                true,
                &candidate);
        switch (result.status) {
        case PropertyEditStatus::changed:
            ++changed;
            break;
        case PropertyEditStatus::unchanged:
            ++unchanged;
            break;
        case PropertyEditStatus::rejected:
            firstRejectedIndex =
                view->model()->index(
                    target.row,
                    target.column);
            firstRejected =
                QStringLiteral(
                    "%1 / %2 = \"%3\" (expected %4)")
                    .arg(
                        target.objectName,
                        target.propertyName,
                        target.value.isEmpty()
                            ? QStringLiteral("<empty>")
                            : target.value,
                        result.expectation);
            break;
        }
        if (firstRejectedIndex.isValid()) {
            break;
        }
    }
    if (firstRejectedIndex.isValid()) {
        view->selectionModel()->setCurrentIndex(
            firstRejectedIndex,
            QItemSelectionModel::NoUpdate);
        view->scrollTo(
            firstRejectedIndex,
            QAbstractItemView::PositionAtCenter);
        QString rejection =
            QStringLiteral(
                "Paste cancelled: no cells changed; first invalid value: %1")
                .arg(firstRejected);
        if (firstRejected.contains(
                QStringLiteral(
                    "individually confirmed Type change"))) {
            rejection +=
                QStringLiteral(
                    "; edit that Type cell individually so the destructive cleanup can be confirmed");
        }
        statusBar()->showMessage(
            rejection,
            8000);
        return;
    }
    auto prepared = controller_.prepareReplacement(std::move(candidate), sourceRevision);
    if (!prepared) {
        statusBar()->showMessage(QStringLiteral("Paste cancelled: the project changed; retry the paste"), 6000);
        return;
    }
    const auto& validatedCandidate = prepared->workspace();
    std::set<std::string, std::less<>> addressTargets;
    std::set<std::string, std::less<>> fieldGeometryTargets;
    std::set<std::string, std::less<>> numericRangeTargets;
    for (const auto& target : targets) {
        if (target.property == "offset" ||
            target.property == "width" ||
            target.property == "base" ||
            target.property == "size" ||
            target.property == "address_width") {
            addressTargets.insert(target.objectId);
        }
        if ((target.property == "msb" ||
             target.property == "field_width" ||
             target.property == "type") &&
            (regmap::findField(*currentWorkspace, target.objectId) != nullptr ||
             regmap::findField(validatedCandidate, target.objectId) != nullptr)) {
            fieldGeometryTargets.insert(target.objectId);
        }
        if (target.property == "minimum" ||
            target.property == "maximum" ||
            target.property == "range" ||
            target.property == "type") {
            numericRangeTargets.insert(target.objectId);
        }
    }
    const bool addressTargetsValid =
        std::ranges::all_of(
            addressTargets,
            [&](const std::string& id) {
                return addressEditDoesNotWorsen(
                    *currentWorkspace, validatedCandidate, id,
                    &controller_.modelDiagnostics(), &prepared->diagnostics());
            });
    const bool fieldGeometryTargetsValid =
        std::ranges::all_of(
            fieldGeometryTargets,
            [&](const std::string& id) {
                return fieldGeometryEditDoesNotWorsen(
                    *currentWorkspace, validatedCandidate, id,
                    &controller_.modelDiagnostics(), &prepared->diagnostics());
            });
    const bool numericRangeTargetsValid =
        std::ranges::all_of(
            numericRangeTargets,
            [&](const std::string& id) {
                return numericRangeEditDoesNotWorsen(
                    *currentWorkspace, validatedCandidate, id,
                    &controller_.modelDiagnostics(), &prepared->diagnostics());
            });
    if (!addressTargetsValid ||
        !fieldGeometryTargetsValid ||
        !numericRangeTargetsValid ||
        !workspaceEditDoesNotWorsen(
            *currentWorkspace,
            validatedCandidate, &controller_.modelDiagnostics(), &prepared->diagnostics())) {
        statusBar()->showMessage(
            QStringLiteral(
                "Paste cancelled: the combined values would introduce or replace a validation Problem; no cells changed"),
            8000);
        return;
    }

    const QModelIndex previousCurrent = view->currentIndex();
    QModelIndex restoredCurrent;
    QItemSelection pastedSelection;
    for (const auto& target : targets) {
        const QModelIndex index = view->model()->index(target.row, target.column);
        pastedSelection.select(index, index);
        if (target.row == previousCurrent.row() &&
            target.column == previousCurrent.column()) {
            restoredCurrent = index;
        }
    }
    if (!restoredCurrent.isValid()) {
        restoredCurrent = view->model()->index(targets.front().row, targets.front().column);
    }
    view->selectionModel()->select(pastedSelection, QItemSelectionModel::ClearAndSelect);
    view->selectionModel()->setCurrentIndex(
        restoredCurrent, QItemSelectionModel::NoUpdate);

    if (changed > 0) {
        const QScopedValueRollback editGuard(
            modelEditInProgress_, true);
        if (!controller_.commitPreparedEdit(
                QStringLiteral("Paste %1")
                    .arg(quantityLabel(
                        changed,
                        QStringLiteral("cell"),
                        QStringLiteral("cells"))),
                std::move(*prepared))) {
            statusBar()->showMessage(
                QStringLiteral(
                    "Paste cancelled: the combined values did not produce a valid project; no cells changed"),
                8000);
            return;
        }
    }

    QString message;
    const QString pasteShape =
        scalarClipboard &&
                selected.size() > 1
            ? QStringLiteral(
                  "1 × 1 source → %1 selected cells")
                  .arg(selected.size())
            : QStringLiteral(
                  "%1 × %2 source")
                  .arg(rows.size())
                  .arg(sourceColumnCount);
    if (changed == 0) {
        message = QStringLiteral(
                      "Paste made no changes (%1): %2 unchanged")
                      .arg(pasteShape)
                      .arg(unchanged);
    } else {
        message =
            QStringLiteral(
                "Paste complete (%1): %2 changed, %3 unchanged")
                .arg(pasteShape)
                .arg(changed)
                .arg(unchanged);
    }
    QStringList excludedTargets;
    if (excludedAddRowTarget) {
        excludedTargets.push_back(
            QStringLiteral(
                "+ row"));
    }
    if (excludedHiddenTarget) {
        excludedTargets.push_back(
            QStringLiteral(
                "hidden columns"));
    }
    if (!excludedTargets.isEmpty()) {
        message +=
            QStringLiteral(
                "; target selection excluded %1")
                .arg(
                    excludedTargets.join(
                        QStringLiteral(
                            " and ")));
    }
    if (changed > 0) {
        message += QStringLiteral("; Ctrl+Z restores this paste");
    }
    statusBar()->showMessage(message, 4000);
}

void MainWindow::copyHierarchySelection()
{
    const auto* workspace = controller_.workspace();
    const QModelIndex current = hierarchyView_->currentIndex();
    if (workspace == nullptr || !current.isValid()) {
        return;
    }

    const std::string objectId =
        current.data(objectIdRole).toString().toUtf8().toStdString();
    QByteArray kind;
    QString label;
    regmap::Workspace clipboardWorkspace;
    clipboardWorkspace.id = "clipboard-workspace";
    clipboardWorkspace.name = "Csrio Clipboard";
    if (const auto* page = regmap::findAddressSpace(*workspace, objectId)) {
        copiedPage_ = *page;
        copiedBlock_.reset();
        kind = QByteArrayLiteral("page");
        label = fromUtf8(page->name);
        clipboardWorkspace.addressSpaces.push_back(*page);
    } else if (const auto* block = regmap::findRegisterBlock(*workspace, objectId)) {
        copiedBlock_ = *block;
        copiedPage_.reset();
        kind = QByteArrayLiteral("block");
        label = fromUtf8(block->name);
        regmap::AddressSpace clipboardPage;
        clipboardPage.id = "clipboard-page";
        clipboardPage.name = "Clipboard Page";
        clipboardPage.addressWidth = 64;
        clipboardPage.blocks.push_back(*block);
        clipboardWorkspace.addressSpaces.push_back(std::move(clipboardPage));
    } else {
        statusBar()->showMessage(
            QStringLiteral("Select a Page or Register Block to copy"), 4000);
        return;
    }

    regmap::ProjectManifest clipboardManifest;
    clipboardManifest.workspaceId = clipboardWorkspace.id;
    clipboardManifest.workspaceName = clipboardWorkspace.name;
    const auto serialized =
        regmap::serializeProjectText(clipboardManifest, clipboardWorkspace);
    if (!serialized.text) {
        statusBar()->showMessage(
            QStringLiteral("Cannot copy the selected hierarchy object"), 5000);
        return;
    }

    auto* mimeData = new QMimeData;
    mimeData->setData(QString::fromLatin1(hierarchyClipboardMimeType), kind);
    mimeData->setData(
        QString::fromLatin1(hierarchyClipboardPayloadMimeType),
        QByteArray(serialized.text->data(),
                   static_cast<qsizetype>(serialized.text->size())));
    mimeData->setText(label);
    QApplication::clipboard()->setMimeData(mimeData);
    statusBar()->showMessage(
        QStringLiteral("Copied %1 %2")
            .arg(kind == QByteArrayLiteral("page") ? QStringLiteral("Page")
                                                   : QStringLiteral("Register Block"),
                 label),
        3000);
}

void MainWindow::pasteHierarchySelection()
{
    const auto* workspace = controller_.workspace();
    const QMimeData* mimeData = QApplication::clipboard()->mimeData();
    if (workspace == nullptr || mimeData == nullptr ||
        !mimeData->hasFormat(QString::fromLatin1(hierarchyClipboardMimeType))) {
        statusBar()->showMessage(
            QStringLiteral("Copy a Page or Register Block before pasting"), 4000);
        return;
    }

    const QModelIndex current = hierarchyView_->currentIndex();
    const std::string targetId =
        current.data(objectIdRole).toString().toUtf8().toStdString();
    const QByteArray kind =
        mimeData->data(QString::fromLatin1(hierarchyClipboardMimeType));

    std::optional<regmap::AddressSpace> clipboardPage;
    std::optional<regmap::RegisterBlock> clipboardBlock;
    if (mimeData->hasFormat(
            QString::fromLatin1(hierarchyClipboardPayloadMimeType))) {
        const QByteArray payload = mimeData->data(
            QString::fromLatin1(hierarchyClipboardPayloadMimeType));
        const auto loaded = regmap::loadWorkspaceFromProjectText(
            std::string_view(payload.constData(),
                             static_cast<std::size_t>(payload.size())),
            std::filesystem::path("Clipboard"));
        if (!loaded.workspace || loaded.workspace->addressSpaces.size() != 1) {
            statusBar()->showMessage(
                QStringLiteral(
                    "Cannot paste: the hierarchy clipboard data is invalid or incompatible"),
                6000);
            return;
        }
        if (kind == QByteArrayLiteral("page")) {
            clipboardPage = loaded.workspace->addressSpaces.front();
        } else if (kind == QByteArrayLiteral("block") &&
                   loaded.workspace->addressSpaces.front().blocks.size() == 1) {
            clipboardBlock =
                loaded.workspace->addressSpaces.front().blocks.front();
        } else {
            statusBar()->showMessage(
                QStringLiteral(
                    "Cannot paste: the hierarchy clipboard data is invalid or incompatible"),
                6000);
            return;
        }
    } else {
        clipboardPage = copiedPage_;
        clipboardBlock = copiedBlock_;
    }

    if (kind == QByteArrayLiteral("page") && clipboardPage) {
        std::size_t insertion = workspace->addressSpaces.size();
        if (const auto targetPage = pagePosition(*workspace, targetId)) {
            insertion = *targetPage + 1;
        } else if (const auto targetBlock = blockPosition(*workspace, targetId)) {
            insertion = targetBlock->page + 1;
        } else if (!targetId.empty() && targetId != workspace->id) {
            statusBar()->showMessage(QStringLiteral("Select the Workspace, a Page, or a Block"),
                                     4000);
            return;
        }

        regmap::AddressSpace copy = *clipboardPage;
        copy.name = uniqueCopiedName(copy.name, [&](const std::string& candidate) {
            return std::ranges::any_of(
                workspace->addressSpaces,
                [&](const regmap::AddressSpace& page) { return page.name == candidate; });
        });
        std::set<regmap::ObjectId, std::less<>> generatedIds;
        prepareCopiedPage(*workspace, copy, generatedIds);
        const std::string newId = copy.id;
        const QString label = fromUtf8(copy.name);
        if (controller_.editWorkspace(
                QStringLiteral("Paste page %1").arg(label),
                [insertion, copy = std::move(copy)](regmap::Workspace& candidate) mutable {
                    const auto position = candidate.addressSpaces.begin() +
                        static_cast<std::ptrdiff_t>(
                            std::min(insertion, candidate.addressSpaces.size()));
                    candidate.addressSpaces.insert(position, std::move(copy));
                })) {
            selectedAddressId_ = newId;
            selectedBlockId_.clear();
            selectedRegisterId_.clear();
            selectedFieldId_.clear();
            openFieldsRegisterId_.clear();
            refreshProject();
            statusBar()->showMessage(
                QStringLiteral("Pasted Page %1; Ctrl+Z to restore").arg(label), 5000);
        }
        return;
    }

    if (kind == QByteArrayLiteral("block") && clipboardBlock) {
        std::size_t pageIndex = 0;
        std::size_t insertion = 0;
        if (const auto targetBlock = blockPosition(*workspace, targetId)) {
            pageIndex = targetBlock->page;
            insertion = targetBlock->block + 1;
        } else if (const auto targetPage = pagePosition(*workspace, targetId)) {
            pageIndex = *targetPage;
            insertion = workspace->addressSpaces[pageIndex].blocks.size();
        } else {
            statusBar()->showMessage(
                QStringLiteral("Select a destination Page or Register Block"), 4000);
            return;
        }

        const std::string destinationPageId = workspace->addressSpaces[pageIndex].id;
        regmap::RegisterBlock copy = *clipboardBlock;
        copy.name = uniqueCopiedName(
            copy.name, [&](const std::string& candidate) {
                return std::ranges::any_of(
                    workspace->addressSpaces[pageIndex].blocks,
                    [&](const regmap::RegisterBlock& block) {
                        return block.name == candidate;
                    });
            });
        std::set<regmap::ObjectId, std::less<>> generatedIds;
        prepareCopiedBlock(*workspace, copy, generatedIds);
        const std::uint64_t originalBase = copy.baseAddress;
        const auto pasteBase =
            availableBlockBase(workspace->addressSpaces[pageIndex], copy);
        if (!pasteBase) {
            statusBar()->showMessage(
                QStringLiteral(
                    "Cannot paste Register Block %1: no non-overlapping Block Base "
                    "fits Page %2")
                    .arg(fromUtf8(copy.name),
                         fromUtf8(workspace->addressSpaces[pageIndex].name)),
                7000);
            return;
        }
        copy.baseAddress = *pasteBase;
        const std::string newId = copy.id;
        const QString label = fromUtf8(copy.name);
        const QString baseFeedback =
            originalBase == *pasteBase
                ? QStringLiteral(" at Base %1").arg(hex(*pasteBase))
                : QStringLiteral(" at Base %1 (adjusted from %2)")
                      .arg(hex(*pasteBase), hex(originalBase));
        if (controller_.editWorkspace(
                QStringLiteral("Paste register block %1").arg(label),
                [destinationPageId, insertion,
                 copy = std::move(copy)](regmap::Workspace& candidate) mutable {
                    if (auto* page =
                            regmap::findAddressSpace(candidate, destinationPageId)) {
                        const auto position = page->blocks.begin() +
                            static_cast<std::ptrdiff_t>(
                                std::min(insertion, page->blocks.size()));
                        page->blocks.insert(position, std::move(copy));
                    }
                })) {
            selectedAddressId_ = destinationPageId;
            selectedBlockId_ = newId;
            selectedRegisterId_.clear();
            selectedFieldId_.clear();
            openFieldsRegisterId_.clear();
            refreshProject();
            statusBar()->showMessage(
                QStringLiteral("Pasted Register Block %1%2; Ctrl+Z to restore")
                    .arg(label, baseFeedback),
                6000);
        }
        return;
    }

    statusBar()->showMessage(
        QStringLiteral("The copied hierarchy object is no longer available"), 4000);
}

void MainWindow::moveHierarchyObject(const std::string& sourceId,
                                     const std::string& targetId, int placementValue)
{
    const auto* workspace = controller_.workspace();
    if (workspace == nullptr || sourceId.empty() || sourceId == targetId) {
        return;
    }
    const auto placement = static_cast<HierarchyDropPlacement>(placementValue);

    if (const auto sourcePage = pagePosition(*workspace, sourceId)) {
        std::size_t insertion = workspace->addressSpaces.size();
        if (targetId == workspace->id || targetId.empty()) {
            insertion = workspace->addressSpaces.size();
        } else if (const auto targetPage = pagePosition(*workspace, targetId)) {
            insertion = *targetPage +
                (placement == HierarchyDropPlacement::aboveItem ? 0U : 1U);
        } else if (const auto targetBlock = blockPosition(*workspace, targetId)) {
            insertion = targetBlock->page +
                (placement == HierarchyDropPlacement::aboveItem ? 0U : 1U);
        } else {
            return;
        }
        std::size_t normalizedInsertion = insertion;
        if (normalizedInsertion > *sourcePage) {
            --normalizedInsertion;
        }
        if (normalizedInsertion == *sourcePage) {
            return;
        }

        const QString label = fromUtf8(workspace->addressSpaces[*sourcePage].name);
        if (controller_.editWorkspace(
                QStringLiteral("Move page %1").arg(label),
                [sourceId, insertion](regmap::Workspace& candidate) {
                    const auto source = pagePosition(candidate, sourceId);
                    if (!source) {
                        return;
                    }
                    regmap::AddressSpace moved =
                        std::move(candidate.addressSpaces[*source]);
                    candidate.addressSpaces.erase(
                        candidate.addressSpaces.begin() +
                        static_cast<std::ptrdiff_t>(*source));
                    std::size_t destination = insertion;
                    if (destination > *source) {
                        --destination;
                    }
                    destination = std::min(destination, candidate.addressSpaces.size());
                    candidate.addressSpaces.insert(
                        candidate.addressSpaces.begin() +
                            static_cast<std::ptrdiff_t>(destination),
                        std::move(moved));
                })) {
            selectedAddressId_ = sourceId;
            selectedBlockId_.clear();
            selectedRegisterId_.clear();
            selectedFieldId_.clear();
            openFieldsRegisterId_.clear();
            refreshProject();
            statusBar()->showMessage(
                QStringLiteral("Moved Page %1; Ctrl+Z to restore").arg(label), 5000);
        }
        return;
    }

    const auto sourceBlock = blockPosition(*workspace, sourceId);
    if (!sourceBlock) {
        return;
    }
    std::size_t destinationPage = 0;
    std::size_t insertion = 0;
    if (const auto targetBlock = blockPosition(*workspace, targetId)) {
        destinationPage = targetBlock->page;
        insertion = targetBlock->block +
            (placement == HierarchyDropPlacement::aboveItem ? 0U : 1U);
    } else if (const auto targetPage = pagePosition(*workspace, targetId)) {
        destinationPage = *targetPage;
        insertion = workspace->addressSpaces[destinationPage].blocks.size();
    } else {
        statusBar()->showMessage(
            QStringLiteral("Drop a Register Block onto a Page or another Block"), 4000);
        return;
    }

    std::size_t normalizedInsertion = insertion;
    if (sourceBlock->page == destinationPage &&
        normalizedInsertion > sourceBlock->block) {
        --normalizedInsertion;
    }
    if (sourceBlock->page == destinationPage &&
        normalizedInsertion == sourceBlock->block) {
        return;
    }

    const std::string destinationPageId =
        workspace->addressSpaces[destinationPage].id;
    const auto& movingBlock =
        workspace->addressSpaces[sourceBlock->page]
            .blocks[sourceBlock->block];
    const QString label = fromUtf8(movingBlock.name);
    const auto& destinationAddressSpace =
        workspace->addressSpaces[destinationPage];
    if (sourceBlock->page != destinationPage) {
        const auto duplicateName = std::ranges::find(
            destinationAddressSpace.blocks, movingBlock.name,
            &regmap::RegisterBlock::name);
        if (duplicateName != destinationAddressSpace.blocks.end()) {
            statusBar()->showMessage(
                QStringLiteral(
                    "Cannot move Register Block %1: Page %2 already contains "
                    "a Block with that name")
                    .arg(label, fromUtf8(destinationAddressSpace.name)),
                7000);
            return;
        }
        if (!blockPlacementAvailable(destinationAddressSpace, movingBlock)) {
            statusBar()->showMessage(
                QStringLiteral(
                    "Cannot move Register Block %1: Base %2 overlaps another "
                    "Block or does not fit Page %3. Edit Block Base or free the "
                    "destination range, then retry.")
                    .arg(label, hex(movingBlock.baseAddress),
                         fromUtf8(destinationAddressSpace.name)),
                8000);
            return;
        }
    }
    if (controller_.editWorkspace(
            QStringLiteral("Move register block %1").arg(label),
            [sourceId, destinationPageId, insertion](regmap::Workspace& candidate) {
                const auto source = blockPosition(candidate, sourceId);
                const auto destination = pagePosition(candidate, destinationPageId);
                if (!source || !destination) {
                    return;
                }
                regmap::RegisterBlock moved =
                    std::move(candidate.addressSpaces[source->page].blocks[source->block]);
                auto& sourceBlocks = candidate.addressSpaces[source->page].blocks;
                sourceBlocks.erase(sourceBlocks.begin() +
                                   static_cast<std::ptrdiff_t>(source->block));
                std::size_t destinationIndex = insertion;
                if (source->page == *destination &&
                    destinationIndex > source->block) {
                    --destinationIndex;
                }
                auto& destinationBlocks =
                    candidate.addressSpaces[*destination].blocks;
                destinationIndex =
                    std::min(destinationIndex, destinationBlocks.size());
                destinationBlocks.insert(
                    destinationBlocks.begin() +
                        static_cast<std::ptrdiff_t>(destinationIndex),
                    std::move(moved));
            })) {
        selectedAddressId_ = destinationPageId;
        selectedBlockId_ = sourceId;
        selectedRegisterId_.clear();
        selectedFieldId_.clear();
        openFieldsRegisterId_.clear();
        refreshProject();
        statusBar()->showMessage(
            QStringLiteral("Moved Register Block %1; Ctrl+Z to restore").arg(label),
            5000);
    }
}

bool MainWindow::isNavigationObject(const std::string& id) const
{
    return !id.empty() &&
        (findAddressSpace(id) != nullptr || findBlock(id) != nullptr ||
         findRegister(id) != nullptr);
}

QString MainWindow::navigationObjectLabel(const std::string& id) const
{
    const auto* workspace = controller_.workspace();
    if (workspace == nullptr) {
        return {};
    }
    for (const auto& page : workspace->addressSpaces) {
        if (page.id == id) {
            return QStringLiteral("Page - %1")
                .arg(fromUtf8(page.name));
        }
        for (const auto& block : page.blocks) {
            if (block.id == id) {
                return QStringLiteral("Block - %1 / %2")
                    .arg(
                        fromUtf8(page.name),
                        fromUtf8(block.name));
            }
            for (const auto& reg : block.registers) {
                if (reg.id == id) {
                    return QStringLiteral(
                               "Register - %1 / %2 / %3")
                        .arg(
                            fromUtf8(page.name),
                            fromUtf8(block.name),
                            fromUtf8(reg.name));
                }
            }
        }
    }
    return {};
}

void MainWindow::loadNavigationState()
{
    favoriteObjectIds_.clear();
    recentObjectIds_.clear();
    if (controller_.isUntitled()) return;
    const auto* workspace = controller_.workspace();
    const std::string workspaceId =
        workspace == nullptr ? navigationWorkspaceId_ : workspace->id;
    if (workspaceId.empty()) {
        return;
    }

    const QString base =
        navigationSettingsBase(
            controller_.manifestPath(),
            workspaceId);
    QSettings settings;
    const auto readIds = [&settings, &base](const QString& suffix) {
        std::vector<std::string> result;
        const QStringList values =
            settings.value(base + suffix).toStringList();
        result.reserve(static_cast<std::size_t>(values.size()));
        for (const QString& value : values) {
            result.push_back(value.toUtf8().toStdString());
        }
        return result;
    };
    favoriteObjectIds_ = readIds(QStringLiteral("/favorites"));
    recentObjectIds_ = readIds(QStringLiteral("/recent"));
    cleanupNavigationState();
}

void MainWindow::saveNavigationState() const
{
    if (controller_.isUntitled()) return;
    const auto* workspace = controller_.workspace();
    const std::string workspaceId =
        workspace == nullptr ? navigationWorkspaceId_ : workspace->id;
    if (workspaceId.empty()) {
        return;
    }
    const QString base =
        navigationSettingsBase(
            controller_.manifestPath(),
            workspaceId);
    const auto writeIds = [](const std::vector<std::string>& ids) {
        QStringList result;
        result.reserve(static_cast<qsizetype>(ids.size()));
        for (const auto& id : ids) {
            result.push_back(fromUtf8(id));
        }
        return result;
    };
    QSettings settings;
    settings.setValue(base + QStringLiteral("/favorites"),
                      writeIds(favoriteObjectIds_));
    settings.setValue(base + QStringLiteral("/recent"),
                      writeIds(recentObjectIds_));
    settings.sync();
}

void MainWindow::cleanupNavigationState()
{
    const auto cleanup = [this](std::vector<std::string>& ids,
                                std::size_t maximum) {
        std::set<std::string, std::less<>> seen;
        std::erase_if(ids, [this, &seen](const std::string& id) {
            return !isNavigationObject(id) || !seen.insert(id).second;
        });
        if (ids.size() > maximum) {
            ids.resize(maximum);
        }
    };
    cleanup(favoriteObjectIds_, std::numeric_limits<std::size_t>::max());
    cleanup(recentObjectIds_, maximumRecentObjectCount);
    if (!isNavigationObject(activeNavigationObjectId_)) {
        activeNavigationObjectId_.clear();
    }
}

void MainWindow::addSelectedObjectToRecent()
{
    if (!isNavigationObject(activeNavigationObjectId_)) {
        updateFavoritePresentation();
        return;
    }
    if (!recentObjectIds_.empty() &&
        recentObjectIds_.front() == activeNavigationObjectId_) {
        updateFavoritePresentation();
        return;
    }
    std::erase(recentObjectIds_, activeNavigationObjectId_);
    recentObjectIds_.insert(recentObjectIds_.begin(),
                            activeNavigationObjectId_);
    if (recentObjectIds_.size() > maximumRecentObjectCount) {
        recentObjectIds_.resize(maximumRecentObjectCount);
    }
    saveNavigationState();
    updateFavoritePresentation();
}

void MainWindow::toggleFavoriteObject()
{
    if (tableInteractionBlocked_ ||
        auxiliaryNavigationBlocked_ ||
        !commitActiveEditor()) {
        return;
    }
    if (!isNavigationObject(activeNavigationObjectId_)) {
        statusBar()->showMessage(
            QStringLiteral("Select a Page, Block, or Register first"), 5000);
        return;
    }
    const auto existing = std::ranges::find(
        favoriteObjectIds_, activeNavigationObjectId_);
    const bool removing = existing != favoriteObjectIds_.end();
    if (removing) {
        favoriteObjectIds_.erase(existing);
    } else {
        favoriteObjectIds_.push_back(activeNavigationObjectId_);
    }
    saveNavigationState();
    updateFavoritePresentation();
    rebuildQuickNavigationMenu();
    statusBar()->showMessage(
        QStringLiteral("%1 favorites: %2")
            .arg(removing ? QStringLiteral("Removed from")
                          : QStringLiteral("Added to"),
                 navigationObjectLabel(activeNavigationObjectId_)),
        4000);
}

void MainWindow::rebuildQuickNavigationMenu()
{
    if (quickNavigationMenu_ == nullptr) {
        return;
    }
    cleanupNavigationState();
    quickNavigationMenu_->clear();
    const auto addSection = [this](const QString& title,
                                   const std::vector<std::string>& ids) {
        QAction* heading = quickNavigationMenu_->addAction(title);
        heading->setEnabled(false);
        bool added = false;
        for (const auto& id : ids) {
            const QString label = navigationObjectLabel(id);
            if (label.isEmpty()) {
                continue;
            }
            QAction* action = quickNavigationMenu_->addAction(label);
            action->setObjectName(QStringLiteral("quickNavigationObjectAction"));
            action->setData(fromUtf8(id));
            connect(action, &QAction::triggered, this,
                    [this, id] {
                        if (!auxiliaryNavigationBlocked_ &&
                            commitActiveEditor()) {
                            static_cast<void>(
                                navigateToObject(
                                    id,
                                    true));
                        }
                    });
            added = true;
        }
        if (!added) {
            QAction* empty = quickNavigationMenu_->addAction(
                QStringLiteral("(None)"));
            empty->setEnabled(false);
        }
    };
    addSection(QStringLiteral("Favorites"), favoriteObjectIds_);
    quickNavigationMenu_->addSeparator();
    addSection(QStringLiteral("Recent"), recentObjectIds_);
    if (!recentObjectIds_.empty()) {
        quickNavigationMenu_->addSeparator();
        QAction* clear = quickNavigationMenu_->addAction(
            QStringLiteral("Clear Recent"));
        clear->setObjectName(QStringLiteral("clearRecentObjectsAction"));
        connect(clear, &QAction::triggered, this, [this] {
            const std::size_t clearedCount =
                recentObjectIds_.size();
            recentObjectIds_.clear();
            saveNavigationState();
            rebuildQuickNavigationMenu();
            updateFavoritePresentation();
            statusBar()->showMessage(
                clearedCount == 1
                    ? QStringLiteral(
                          "Cleared 1 recent object; Favorites were kept")
                    : QStringLiteral(
                          "Cleared %1 recent objects; Favorites were kept")
                          .arg(clearedCount),
                4000);
        });
    }
    saveNavigationState();
}

void MainWindow::updateFavoritePresentation()
{
    if (favoriteToggleButton_ == nullptr ||
        quickNavigationButton_ == nullptr ||
        toggleFavoriteAction_ == nullptr) {
        return;
    }
    const bool valid = isNavigationObject(activeNavigationObjectId_);
    const bool favorite = valid &&
        std::ranges::find(favoriteObjectIds_, activeNavigationObjectId_) !=
            favoriteObjectIds_.end();
    favoriteToggleButton_->setEnabled(valid);
    favoriteToggleButton_->setText(
        favorite ? QStringLiteral("\u2605") : QStringLiteral("\u2606"));
    favoriteToggleButton_->setToolTip(
        !valid
            ? QStringLiteral("Select a Page, Block, or Register")
            : (favorite
                   ? QStringLiteral("Remove %1 from Favorites")
                         .arg(navigationObjectLabel(activeNavigationObjectId_))
                   : QStringLiteral("Add %1 to Favorites")
                         .arg(navigationObjectLabel(activeNavigationObjectId_))));
    quickNavigationButton_->setEnabled(
        !favoriteObjectIds_.empty() || !recentObjectIds_.empty());
    const QString favoriteSummary =
        favoriteObjectIds_.size() == 1
            ? QStringLiteral(
                  "1 Favorite")
            : QStringLiteral(
                  "%1 Favorites")
                  .arg(
                      favoriteObjectIds_
                          .size());
    const QString recentSummary =
        recentObjectIds_.size() == 1
            ? QStringLiteral(
                  "1 recent object")
            : QStringLiteral(
                  "%1 recent objects")
                  .arg(
                      recentObjectIds_
                          .size());
    quickNavigationButton_->setToolTip(
        QStringLiteral(
            "Open %1 and %2 (Ctrl+K)")
            .arg(
                favoriteSummary,
                recentSummary));
    quickNavigationButton_->setAccessibleName(
        QStringLiteral(
            "Navigate: %1, %2")
            .arg(
                favoriteSummary,
                recentSummary));
    toggleFavoriteAction_->setEnabled(valid);
    toggleFavoriteAction_->setText(
        !valid
            ? QStringLiteral(
                  "Add Selected Object to Favorites")
            : (favorite
                   ? QStringLiteral(
                         "Remove Selected Object from Favorites")
                   : QStringLiteral(
                         "Add Selected Object to Favorites")));
    toggleFavoriteAction_->setToolTip(
        favoriteToggleButton_->toolTip());
}

bool MainWindow::fieldEditContext() const
{
    const auto* openRegister =
        findRegister(
            openFieldsRegisterId_);
    const bool fieldsAreOpen =
        openRegister != nullptr &&
        !openRegister->reserved &&
        openRegister->type ==
            regmap::FieldType::structure &&
        fieldView_ != nullptr &&
        fieldView_->isVisible();
    if (!fieldsAreOpen) {
        return false;
    }
    QWidget* focus =
        QApplication::focusWidget();
    if (focusBelongsToWidgetOutsidePopup(
            focus, enumView_)) {
        return false;
    }
    if (focusBelongsToWidgetOutsidePopup(
            focus, fieldPanel_)) {
        return true;
    }
    if (focusBelongsToWidgetOutsidePopup(
            focus, registerView_)) {
        return false;
    }
    return lastCellTable_ != enumView_ &&
        fieldEditContextActive_ &&
        fieldPanel_ != nullptr &&
        WorkbenchControls::panelRequestedVisible(fieldPanel_) &&
        fieldsAreOpen;
}

void MainWindow::refreshRangeClipboardState()
{
    registerRangeClipboardPresent_ =
        false;
    registerRangeClipboardValid_ =
        false;
    registerRangeClipboardCount_ =
        0;
    fieldRangeClipboardPresent_ =
        false;
    fieldRangeClipboardValid_ =
        false;
    fieldRangeClipboardCount_ =
        0;
    hierarchyClipboardPresent_ =
        false;
    hierarchyClipboardValid_ =
        false;
    hierarchyClipboardKind_
        .clear();

    const QMimeData* mimeData =
        QApplication::clipboard()
            ->mimeData();
    if (mimeData == nullptr) {
        return;
    }

    registerRangeClipboardPresent_ =
        mimeData->hasFormat(
            QString::fromLatin1(
                registerRangeClipboardMimeType));
    if (registerRangeClipboardPresent_) {
        const auto registers =
            registerRangeFromClipboard(
                mimeData);
        registerRangeClipboardValid_ =
            registers.has_value();
        registerRangeClipboardCount_ =
            registers
            ? registers->size()
            : 0;
    }

    fieldRangeClipboardPresent_ =
        mimeData->hasFormat(
            QString::fromLatin1(
                fieldRangeClipboardMimeType));
    if (fieldRangeClipboardPresent_) {
        const auto fields =
            fieldRangeFromClipboard(
                mimeData);
        fieldRangeClipboardValid_ =
            fields.has_value();
        fieldRangeClipboardCount_ =
            fields
            ? fields->size()
            : 0;
    }

    hierarchyClipboardPresent_ =
        mimeData->hasFormat(
            QString::fromLatin1(
                hierarchyClipboardMimeType));
    if (!hierarchyClipboardPresent_) {
        return;
    }
    hierarchyClipboardKind_ =
        mimeData->data(
            QString::fromLatin1(
                hierarchyClipboardMimeType));
    const bool supportedKind =
        hierarchyClipboardKind_ ==
            QByteArrayLiteral("page") ||
        hierarchyClipboardKind_ ==
            QByteArrayLiteral("block");
    if (!supportedKind) {
        return;
    }
    if (!mimeData->hasFormat(
            QString::fromLatin1(
                hierarchyClipboardPayloadMimeType))) {
        hierarchyClipboardValid_ =
            hierarchyClipboardKind_ ==
                    QByteArrayLiteral(
                        "page")
            ? copiedPage_.has_value()
            : copiedBlock_.has_value();
        return;
    }

    const QByteArray payload =
        mimeData->data(
            QString::fromLatin1(
                hierarchyClipboardPayloadMimeType));
    const auto loaded =
        regmap::loadWorkspaceFromProjectText(
            std::string_view(
                payload.constData(),
                static_cast<std::size_t>(
                    payload.size())),
            std::filesystem::path(
                "Clipboard"));
    if (!loaded.workspace ||
        loaded.workspace
                ->addressSpaces
                .size() != 1) {
        return;
    }
    hierarchyClipboardValid_ =
        hierarchyClipboardKind_ ==
                QByteArrayLiteral(
                    "page") ||
        (loaded.workspace
             ->addressSpaces
             .front()
             .blocks
             .size() == 1);
}

void MainWindow::updateEditActions()
{
    const bool hasWorkspace = controller_.workspace() != nullptr;
    const std::vector<std::string> registerIds =
        hasWorkspace ? selectedRegisterIds() : std::vector<std::string>{};
    const std::vector<std::string> fieldIds =
        hasWorkspace ? selectedFieldIds() : std::vector<std::string>{};
    const std::vector<std::string> enumValueIds =
        hasWorkspace
        ? selectedEnumValueIds()
        : std::vector<std::string>{};
    const auto* workspace =
        controller_.workspace();
    const auto* commonRegisterParent =
        workspace == nullptr
        ? nullptr
        : sharedRegisterParent(
              *workspace,
              registerIds);
    const auto* commonFieldParent =
        workspace == nullptr
        ? nullptr
        : sharedFieldParent(
              *workspace,
              fieldIds);
    const bool registersShareParent =
        registerIds.empty() ||
        commonRegisterParent !=
            nullptr;
    const bool fieldsShareParent =
        fieldIds.empty() ||
        commonFieldParent !=
            nullptr;
    const bool deletesAllCompoundMembers =
        workspace != nullptr &&
        commonFieldParent != nullptr &&
        fieldIds.size() > 1 &&
        fieldIds.size() ==
            commonFieldParent->size() &&
        parentFieldOf(
            *workspace,
            fieldIds.front()) !=
            nullptr;
    const std::size_t availableRegisterCopyCount =
        registerRangeClipboardPresent_
        ? (registerRangeClipboardValid_
               ? registerRangeClipboardCount_
               : 0U)
        : copiedRegisters_.size();
    const std::size_t availableFieldCopyCount =
        fieldRangeClipboardPresent_
        ? (fieldRangeClipboardValid_
               ? fieldRangeClipboardCount_
               : 0U)
        : copiedFields_.size();
    saveAction_->setEnabled(hasWorkspace);
    newProjectAction_->setToolTip(controller_.isUntitled()
        ? QStringLiteral("Choose a project file for this register map")
        : QStringLiteral("Start an untitled register map"));
    saveAction_->setToolTip(
        controller_.hasExternalProjectChange()
            ? QStringLiteral(
                  "The project changed on disk. Save will ask "
                  "which version to keep before writing.")
            : QStringLiteral(
                  "Save the Workbench model and refresh read-only outputs."));
    duplicateAction_->setEnabled(hasWorkspace);
    undoAction_->setEnabled(controller_.canUndo());
    redoAction_->setEnabled(controller_.canRedo());
    undoAction_->setText(controller_.canUndo()
                             ? QStringLiteral("Undo %1").arg(controller_.undoText())
                             : QStringLiteral("Undo"));
    redoAction_->setText(controller_.canRedo()
                             ? QStringLiteral("Redo %1").arg(controller_.redoText())
                             : QStringLiteral("Redo"));
    QString undoTip = QStringLiteral("%1 (%2)").arg(undoAction_->text(), undoAction_->shortcut().toString(QKeySequence::NativeText));
    if (controller_.historyTrimCount() > 0)
        undoTip += QStringLiteral("\nOldest history was discarded to keep undo storage bounded.");
    undoAction_->setToolTip(undoTip);
    redoAction_->setToolTip(QStringLiteral("%1 (%2)").arg(redoAction_->text(), redoAction_->shortcut().toString(QKeySequence::NativeText)));
    deleteAction_->setEnabled(hasWorkspace &&
                              (!selectedAddressId_.empty() || !selectedBlockId_.empty() ||
                               !selectedRegisterId_.empty() || !selectedFieldId_.empty()));
    QWidget* focus =
        QApplication::focusWidget();
    QLineEdit* focusedTextEditor =
        commandTextEditor(
            focus,
            globalSearchEdit_,
            searchCompleter_);
    const bool directHierarchyContext =
        focusBelongsToWidgetOutsidePopup(
            focus, hierarchyView_);
    const bool directRegisterContext =
        focusBelongsToWidgetOutsidePopup(
            focus, registerView_);
    const bool directEnumContext =
        focusBelongsToWidgetOutsidePopup(
            focus, enumView_);
    const bool directFieldContext =
        focusBelongsToWidgetOutsidePopup(
            focus, fieldPanel_) &&
        !directEnumContext;
    const bool directResultContext =
        focusBelongsToWidgetOutsidePopup(
            focus, problemsView_) ||
        focusBelongsToWidgetOutsidePopup(
            focus, generatedView_) ||
        focusBelongsToWidgetOutsidePopup(
            focus, diffView_);
    const bool textContext =
        focusedTextEditor != nullptr ||
        qobject_cast<QComboBox*>(focus) !=
            nullptr ||
        focusUsesChoiceEditor(focus);
    const bool useRememberedTable =
        !directHierarchyContext &&
        !directRegisterContext &&
        !directFieldContext &&
        !directEnumContext &&
        !directResultContext &&
        !textContext;
    const bool resultContext =
        directResultContext ||
        (useRememberedTable &&
         (lastCommandView_ ==
              problemsView_ ||
          lastCommandView_ ==
              generatedView_ ||
          lastCommandView_ ==
              diffView_) &&
         lastCommandView_->isVisible());
    const bool hierarchyContext =
        directHierarchyContext ||
        (useRememberedTable &&
         lastCommandView_ ==
             hierarchyView_ &&
         hierarchyView_->isVisible());
    const bool registerContext =
        directRegisterContext ||
        (useRememberedTable &&
         lastCommandView_ == registerView_ &&
         registerView_->isVisible());
    const bool enumContext =
        directEnumContext ||
        (useRememberedTable &&
         lastCommandView_ == enumView_ &&
         enumView_->isVisible());
    const bool fieldContext =
        !hierarchyContext &&
        !enumContext &&
        fieldEditContext();
    const bool registerAddContext =
        registerContext &&
        registerView_->currentIndex()
            .data(addRowRole)
            .toBool();
    const bool fieldAddContext =
        fieldContext &&
        fieldView_->currentIndex()
            .data(addRowRole)
            .toBool();
    const bool enumAddContext =
        enumContext &&
        enumView_->currentIndex()
            .data(addRowRole)
            .toBool();
    const auto selectedDataCellCount =
        [](QTableView* view,
           int identityColumn) {
            if (view == nullptr ||
                view->selectionModel() == nullptr ||
                view->model() == nullptr) {
                return qsizetype{0};
            }
            qsizetype count = 0;
            for (const QModelIndex& index :
                 view->selectionModel()
                     ->selectedIndexes()) {
                const QModelIndex identity =
                    view->model()->index(
                        index.row(),
                        identityColumn);
                if (!identity
                         .data(addRowRole)
                         .toBool()) {
                    ++count;
                }
            }
            return count;
        };
    const qsizetype registerCellCount =
        selectedDataCellCount(
            registerView_,
            registerNameColumn);
    const qsizetype fieldCellCount =
        selectedDataCellCount(
            fieldView_,
            fieldNameColumn);
    const qsizetype enumCellCount =
        selectedDataCellCount(
            enumView_,
            enumNameColumn);
    const auto cellSelectionSuffix =
        [](qsizetype count) {
            return count > 1
                ? QStringLiteral(" · %1 cells")
                      .arg(count)
                : QString{};
        };
    QString operationTarget =
        QStringLiteral("none");
    QString targetKind;
    if (registerAddContext) {
        operationTarget =
            QStringLiteral(
                "Add Register action");
    } else if (fieldAddContext) {
        operationTarget =
            QStringLiteral(
                "Add Field action");
    } else if (enumAddContext) {
        operationTarget =
            QStringLiteral(
                "Add Enum value action");
    } else if (fieldContext) {
        if (fieldIds.size() > 1) {
            const auto* reg =
                findRegister(
                    selectedRegisterId_);
            const auto* field =
                reg == nullptr
                    ? nullptr
                    : findField(
                          *reg,
                          selectedFieldId_);
            operationTarget =
                QStringLiteral(
                    "Field %1 · %2 Fields%3")
                    .arg(
                        field == nullptr
                            ? QStringLiteral(
                                  "selection")
                            : fromUtf8(
                                  field->name))
                    .arg(fieldIds.size())
                    .arg(
                        cellSelectionSuffix(
                            fieldCellCount));
            targetKind =
                QStringLiteral("Field");
        } else if (!selectedFieldId_.empty()) {
            const auto* reg =
                findRegister(
                    selectedRegisterId_);
            const auto* field =
                reg == nullptr
                ? nullptr
                : findField(
                      *reg,
                      selectedFieldId_);
            operationTarget =
                field == nullptr
                ? QStringLiteral("Field")
                : QStringLiteral("Field %1")
                      .arg(
                          fromUtf8(
                              field->name)) +
                      cellSelectionSuffix(
                          fieldCellCount);
            targetKind =
                QStringLiteral("Field");
        } else {
            operationTarget =
                QStringLiteral("Field details");
            targetKind =
                QStringLiteral("Field");
        }
    } else if (enumContext &&
               enumView_->currentIndex()
                   .isValid()) {
        const QString currentName =
            enumView_
                ->model()
                ->index(
                    enumView_
                        ->currentIndex()
                        .row(),
                    enumNameColumn)
                .data()
                .toString();
        operationTarget =
            enumValueIds.size() > 1
            ? QStringLiteral(
                  "Enum value %1 · %2 Enum values%3")
                  .arg(
                      currentName)
                  .arg(
                      enumValueIds
                          .size())
                  .arg(
                      cellSelectionSuffix(
                          enumCellCount))
            : QStringLiteral(
                  "Enum value %1")
                  .arg(
                      currentName);
        targetKind =
            QStringLiteral("Enum Value");
    } else if (hierarchyContext) {
        const QString label =
            navigationObjectLabel(
                activeNavigationObjectId_);
        operationTarget =
            label.isEmpty()
            ? QStringLiteral("Workspace")
            : label;
        if (!selectedBlockId_.empty()) {
            targetKind =
                QStringLiteral("Block");
        } else if (
            !selectedAddressId_.empty()) {
            targetKind =
                QStringLiteral("Page");
        } else {
            targetKind =
                QStringLiteral("Workspace");
        }
    } else if (registerContext &&
               registerIds.size() > 1) {
        const auto* reg =
            findRegister(
                selectedRegisterId_);
        operationTarget =
            QStringLiteral(
                "Register %1 · %2 Registers%3")
                .arg(
                    reg == nullptr
                        ? QStringLiteral(
                              "selection")
                        : fromUtf8(
                              reg->name))
                .arg(registerIds.size())
                .arg(
                    cellSelectionSuffix(
                        registerCellCount));
        targetKind =
            QStringLiteral("Register");
    } else if (registerContext &&
               !selectedRegisterId_.empty()) {
        const auto* reg =
            findRegister(
                selectedRegisterId_);
        operationTarget =
            reg == nullptr
            ? QStringLiteral("Register")
            : QStringLiteral("Register %1")
                  .arg(
                      fromUtf8(reg->name)) +
                  cellSelectionSuffix(
                      registerCellCount);
        targetKind =
            QStringLiteral("Register");
    } else if (!selectedRegisterId_.empty()) {
        const auto* reg =
            findRegister(
                selectedRegisterId_);
        operationTarget =
            reg == nullptr
            ? QStringLiteral("Register")
            : QStringLiteral("Register %1")
                  .arg(
                      fromUtf8(
                          reg->name));
        targetKind =
            QStringLiteral("Register");
    } else if (!selectedBlockId_.empty()) {
        const auto* block =
            findBlock(selectedBlockId_);
        operationTarget =
            block == nullptr
            ? QStringLiteral("Block")
            : QStringLiteral("Block %1")
                  .arg(
                      fromUtf8(
                          block->name));
        targetKind =
            QStringLiteral("Block");
    } else if (!selectedAddressId_.empty()) {
        const auto* page =
            findAddressSpace(
                selectedAddressId_);
        operationTarget =
            page == nullptr
            ? QStringLiteral("Page")
            : QStringLiteral("Page %1")
                  .arg(
                      fromUtf8(
                          page->name));
        targetKind =
            QStringLiteral("Page");
    }
    const auto updateBatchButton =
        [](QToolButton* button,
           std::size_t count,
           const QString& kind) {
            if (button == nullptr) {
                return;
            }
            const bool visible =
                count > 1;
            button->setVisible(
                visible);
            button->setEnabled(
                visible);
            button->setText(
                visible
                    ? QStringLiteral(
                          "Batch Edit (%1)")
                          .arg(count)
                    : QStringLiteral(
                          "Batch Edit"));
            button->setToolTip(
                visible
                    ? QStringLiteral(
                          "Edit shared properties of %1 selected %2 rows (Ctrl+Shift+E)")
                          .arg(count)
                          .arg(kind)
                    : QStringLiteral(
                          "Select two or more %1 rows to batch edit")
                          .arg(kind));
        };
    updateBatchButton(
        fieldBatchEditButton_,
        fieldView_ != nullptr &&
                fieldView_->isVisible()
            ? fieldIds.size()
            : 0U,
        QStringLiteral(
            "Field"));
    if (activeContextLabel_ != nullptr) {
        activeContextLabel_->setText(
            QStringLiteral("Selected: %1")
                .arg(operationTarget));
        activeContextLabel_->setToolTip(
            QStringLiteral(
                "Object and range commands currently target %1. Copy and paste use an active text editor before this selection.")
                .arg(operationTarget));
    }
    const bool registerDeleteContext =
        targetKind ==
        QStringLiteral("Register");
    deleteAction_->setText(
        registerDeleteContext &&
                registerIds.size() > 1
            ? QStringLiteral(
                  "Delete %1 Selected Registers and Compact Offsets")
                  .arg(
                      registerIds.size())
        : fieldContext &&
                fieldIds.size() > 1
            ? QStringLiteral(
                  "Delete %1 Selected Fields")
                  .arg(
                      fieldIds.size())
        : enumContext &&
                enumValueIds.size() > 1
            ? QStringLiteral(
                  "Delete %1 Selected Enum Values")
                  .arg(
                      enumValueIds.size())
        : registerDeleteContext
            ? QStringLiteral(
                  "Delete Current Register and Shift Following")
        : targetKind.isEmpty()
            ? QStringLiteral(
                  "Delete Current Object")
            : QStringLiteral(
                  "Delete Current %1")
                  .arg(targetKind));
    const bool multipleRowsSelected =
        (fieldContext &&
         fieldIds.size() > 1) ||
        (registerContext &&
         registerIds.size() > 1) ||
        (enumContext &&
         enumValueIds.size() > 1);
    const bool addActionContext =
        registerAddContext ||
        fieldAddContext ||
        enumAddContext;
    deleteAction_->setToolTip(
        addActionContext
            ? QStringLiteral(
                  "This is an Add action; no existing object is selected.")
        : (registerDeleteContext &&
           registerIds.size() > 1 &&
           !registersShareParent)
            ? QStringLiteral(
                  "Selected Registers span multiple Blocks. Open one Block and select rows within it before deleting.")
        : (fieldContext &&
           fieldIds.size() > 1 &&
           !fieldsShareParent)
            ? QStringLiteral(
                  "Selected Fields have different parents. Select rows within one Field container before deleting.")
        : (fieldContext &&
           deletesAllCompoundMembers)
            ? QStringLiteral(
                  "A compound Field must retain at least one Member. Keep one Member or delete the compound Field.")
        : (multipleRowsSelected
            ? (registerDeleteContext
                   ? QStringLiteral(
                         "Deletes all selected Registers from one Block and compacts movable surviving Offsets up to fixed-address boundaries. One confirmation and one Ctrl+Z cover the complete operation.")
                   : enumContext
                       ? QStringLiteral(
                             "Deletes all selected Enum values from the current Register or Field after checking Initial/Reset references. One confirmation and one Ctrl+Z cover the complete operation.")
                   : QStringLiteral(
                         "Deletes all selected Fields when they share one parent. One confirmation and one Ctrl+Z cover the complete operation."))
            : (registerDeleteContext
                   ? QStringLiteral(
                         "Deletes the current Register and shifts movable following Register offsets up to the next fixed address. A confirmation is shown first; Ctrl+Z restores the complete operation.")
                   : QStringLiteral(
                  "Deletes the current %1. Ctrl+Z restores it.")
                  .arg(
                      targetKind.isEmpty()
                          ? QStringLiteral(
                                "object")
                          : targetKind))));
    const bool canDeleteTarget =
        fieldContext
        ? (!fieldIds.empty() &&
           fieldsShareParent &&
           !deletesAllCompoundMembers)
        : (enumContext
               ? !enumValueIds.empty()
               : (hierarchyContext
                      ? (!selectedAddressId_.empty() ||
                         !selectedBlockId_.empty())
                      : (registerContext &&
                         !registerIds.empty() &&
                         registersShareParent)));
    deleteAction_->setEnabled(
        hasWorkspace &&
        canDeleteTarget);
    duplicateAction_->setText(
        fieldContext
        ? QStringLiteral(
              "Duplicate Current Field")
        : QStringLiteral(
              "Duplicate Current Register"));
    duplicateAction_->setToolTip(
        addActionContext
            ? QStringLiteral(
                  "Select an existing Register or Field before duplicating.")
        : (multipleRowsSelected
            ? QStringLiteral(
                  "Duplicates only the current row; the other selected rows remain selected.")
            : QStringLiteral(
                  "Duplicates the current complete Register or Field definition.")));
    duplicateAction_->setEnabled(
        hasWorkspace &&
        !enumContext &&
        (fieldContext
             ? !fieldIds.empty()
             : (registerContext &&
                !registerIds.empty())));
    const bool lineEditContext =
        focusedTextEditor != nullptr;
    QTableView* cellCommandView =
        nullptr;
    if (fieldContext) {
        cellCommandView =
            fieldView_;
    } else if (enumContext) {
        cellCommandView =
            enumView_;
    } else if (registerContext) {
        cellCommandView =
            registerView_;
    } else if (resultContext) {
        for (QTableView* candidate :
             {problemsView_,
              generatedView_,
              diffView_}) {
            if (focusBelongsToWidgetOutsidePopup(
                    focus,
                    candidate)) {
                cellCommandView =
                    candidate;
                break;
            }
        }
        if (cellCommandView ==
                nullptr) {
            cellCommandView =
                qobject_cast<
                    QTableView*>(
                    lastCommandView_);
        }
    }
    const bool resultCellContext =
        cellCommandView ==
            problemsView_ ||
        cellCommandView ==
            generatedView_ ||
        cellCommandView ==
            diffView_;
    const auto usableCellIndexes =
        [](QTableView* view) {
            QModelIndexList indexes;
            if (view == nullptr ||
                view->model() == nullptr ||
                view->selectionModel() ==
                    nullptr) {
                return indexes;
            }
            indexes =
                view->selectionModel()
                    ->selectedIndexes();
            if (view->currentIndex()
                    .isValid() &&
                !view->selectionModel()
                     ->isSelected(
                         view
                             ->currentIndex())) {
                indexes = {
                    view
                        ->currentIndex()};
            } else if (
                indexes.empty() &&
                view->currentIndex()
                    .isValid()) {
                indexes.push_back(
                    view
                        ->currentIndex());
            }
            indexes.removeIf(
                [view](
                    const QModelIndex&
                        index) {
                    return index
                               .data(
                                   addRowRole)
                               .toBool() ||
                        view->isColumnHidden(
                            index.column());
                });
            return indexes;
        };
    const QModelIndexList
        cellCommandIndexes =
            usableCellIndexes(
                cellCommandView);
    const bool hasCopyableCells =
        !cellCommandIndexes.empty();
    const bool hasEditablePasteCell =
        std::ranges::any_of(
            cellCommandIndexes,
            [](const QModelIndex&
                   index) {
                return !index
                            .data(
                                propertyRole)
                            .toString()
                            .isEmpty();
            });
    QString readOnlyPasteSummary;
    if (!cellCommandIndexes.empty() &&
        !hasEditablePasteCell &&
        cellCommandView != nullptr &&
        cellCommandView->model() !=
            nullptr) {
        const QModelIndex firstIndex =
            cellCommandIndexes.front();
        const QString objectName =
            firstIndex
                .siblingAtColumn(0)
                .data()
                .toString();
        const QString columnName =
            cellCommandView->model()
                ->headerData(
                    firstIndex.column(),
                    Qt::Horizontal)
                .toString();
        readOnlyPasteSummary =
            QStringLiteral(
                "%1 skipped: %2 · %3 is calculated or read-only")
                .arg(
                    cellCommandIndexes
                        .size())
                .arg(
                    objectName.isEmpty()
                        ? QStringLiteral(
                              "selected row")
                        : objectName,
                    columnName.isEmpty()
                        ? QStringLiteral(
                              "selected cell")
                        : columnName);
    }
    const QMimeData* ordinaryClipboard =
        QApplication::clipboard()
            ->mimeData();
    const bool clipboardHasText =
        ordinaryClipboard != nullptr &&
        ordinaryClipboard->hasText();
    const bool clipboardHasTableData =
        ordinaryClipboard != nullptr &&
        ordinaryClipboard->hasFormat(
            QString::fromLatin1(
                tableClipboardMimeType));
    const bool clipboardHasCompleteObject =
        registerRangeClipboardPresent_ ||
        fieldRangeClipboardPresent_ ||
        hierarchyClipboardPresent_;
    const bool cellClipboardUsable =
        clipboardHasText &&
        (clipboardHasTableData ||
         !clipboardHasCompleteObject);
    copyAction_->setText(
        lineEditContext
        ? QStringLiteral(
              "Copy Selected Text")
        : (hierarchyContext
        ? QStringLiteral(
              "Copy Selected %1")
              .arg(
                  targetKind.isEmpty()
                  ? QStringLiteral(
                        "Object")
                  : targetKind)
        : resultCellContext
        ? QStringLiteral(
              "Copy Selected Result Cells")
        : QStringLiteral(
              "Copy Selected Cells")));
    pasteAction_->setText(
        lineEditContext
        ? QStringLiteral(
              "Paste into Text")
        : (hierarchyContext
        ? (hierarchyClipboardValid_ &&
                   hierarchyClipboardKind_ ==
                       QByteArrayLiteral(
                           "page")
               ? QStringLiteral(
                     "Paste Page")
               : (hierarchyClipboardValid_ &&
                          hierarchyClipboardKind_ ==
                              QByteArrayLiteral(
                                  "block")
                      ? QStringLiteral(
                            "Paste Register Block")
                      : QStringLiteral(
                            "Paste Page / Block")))
        : resultCellContext
        ? QStringLiteral(
              "Paste Unavailable (Read-only Results)")
        : QStringLiteral(
              "Paste into Selected Cells")));
    const bool hierarchyCopyable =
        targetKind ==
            QStringLiteral("Page") ||
        targetKind ==
            QStringLiteral("Block");
    const bool hierarchyClipboardContext =
        hierarchyContext &&
        !lineEditContext;
    const std::string hierarchyTargetId =
        hierarchyView_ != nullptr &&
                hierarchyView_
                    ->currentIndex()
                    .isValid()
        ? hierarchyView_
              ->currentIndex()
              .data(objectIdRole)
              .toString()
              .toUtf8()
              .toStdString()
        : std::string{};
    const HierarchyPasteDestination
        hierarchyDestination =
            workspace != nullptr &&
                    hierarchyClipboardValid_
            ? hierarchyPasteDestination(
                  *workspace,
                  hierarchyTargetId,
                  hierarchyClipboardKind_)
            : HierarchyPasteDestination{};
    if (lineEditContext) {
        copyAction_->setEnabled(
            true);
        pasteAction_->setEnabled(
            clipboardHasText);
        copyAction_->setToolTip(
            QStringLiteral(
                "Copy selected text from the active editor"));
        pasteAction_->setToolTip(
            clipboardHasText
                ? QStringLiteral(
                      "Paste clipboard text into the active editor")
                : QStringLiteral(
                      "The clipboard contains no text"));
    } else if (
        hierarchyClipboardContext) {
        copyAction_->setEnabled(
            hierarchyCopyable);
        pasteAction_->setEnabled(
            hierarchyClipboardValid_ &&
            hierarchyDestination.valid);
        copyAction_->setToolTip(
            hierarchyCopyable
                ? QStringLiteral(
                      "Copy the complete selected %1, including all contained objects")
                      .arg(targetKind)
                : QStringLiteral(
                      "Select a Page or Register Block to copy"));
        pasteAction_->setToolTip(
            !hierarchyClipboardPresent_
                ? QStringLiteral(
                      "Copy a Page or Register Block first")
            : !hierarchyClipboardValid_
                ? QStringLiteral(
                      "The clipboard contains invalid or incompatible Page / Block data")
            : !hierarchyDestination.valid
                ? (hierarchyClipboardKind_ ==
                           QByteArrayLiteral(
                               "block")
                       ? QStringLiteral(
                             "Select a destination Page or Register Block")
                       : QStringLiteral(
                             "Select the Workspace, a Page, or a Register Block"))
                : QStringLiteral(
                      "Paste %1 %2")
                      .arg(
                          hierarchyClipboardKind_ ==
                                  QByteArrayLiteral(
                                      "page")
                              ? QStringLiteral(
                                    "Page")
                              : QStringLiteral(
                                    "Register Block"),
                          hierarchyDestination
                              .description));
    } else if (
        cellCommandView != nullptr) {
        copyAction_->setEnabled(
            hasCopyableCells);
        pasteAction_->setEnabled(
            !resultCellContext &&
            hasEditablePasteCell &&
            cellClipboardUsable);
        copyAction_->setToolTip(
            hasCopyableCells
                ? (resultCellContext
                       ? QStringLiteral(
                             "Copy selected cells from this read-only result table")
                       : QStringLiteral(
                             "Copy the selected visible data cells"))
                : addActionContext
                    ? QStringLiteral(
                          "The + row is an Add action; select one or more visible data cells to copy")
                : QStringLiteral(
                      "Select one or more visible data cells to copy"));
        pasteAction_->setToolTip(
            resultCellContext
                ? QStringLiteral(
                      "Problems, Generated outputs, and Diff results are read-only")
            : addActionContext
                ? QStringLiteral(
                      "The + row is an Add action; select at least one editable cell instead")
            : clipboardHasCompleteObject &&
                    !clipboardHasTableData
                ? QStringLiteral(
                      "The clipboard contains complete object definitions. Use Ctrl+Shift+V or the matching Paste Full command.")
            : !clipboardHasText
                ? QStringLiteral(
                      "The clipboard contains no text")
            : !hasEditablePasteCell
                ? (readOnlyPasteSummary
                           .isEmpty()
                       ? QStringLiteral(
                             "Select at least one editable cell; calculated and action cells are read-only")
                       : readOnlyPasteSummary)
                : QStringLiteral(
                      "Paste clipboard text into the selected editable cells"));
    } else {
        copyAction_->setEnabled(
            false);
        pasteAction_->setEnabled(
            false);
        copyAction_->setToolTip(
            QStringLiteral(
                "Select text, table cells, a Page, or a Register Block to copy"));
        pasteAction_->setToolTip(
            QStringLiteral(
                "Select an editable text or table target before pasting"));
    }
    const auto countLabel =
        [](std::size_t count,
           const QString& singular,
           const QString& plural) {
            return QStringLiteral("%1 %2")
                .arg(count)
                .arg(
                    count == 1
                        ? singular
                        : plural);
        };
    batchEditAction_->setEnabled(
        fieldContext
            ? fieldIds.size() >= 2
            : (registerContext &&
               registerIds.size() >= 2));
    batchEditAction_->setText(
        fieldContext
            ? QStringLiteral(
                  "Batch Edit Selected Fields...")
            : QStringLiteral(
                  "Batch Edit Selected Registers..."));
    if (fieldContext) {
        copyRangeAction_->setText(
            fieldIds.empty()
                ? QStringLiteral(
                      "Copy Full Field Range")
                : QStringLiteral("Copy %1")
                      .arg(countLabel(
                          fieldIds.size(),
                          QStringLiteral(
                              "Complete Field"),
                          QStringLiteral(
                              "Complete Fields"))));
        pasteRangeAction_->setText(
            availableFieldCopyCount == 0
                ? QStringLiteral(
                      "Paste Full Field Range")
                : QStringLiteral("Paste %1")
                      .arg(countLabel(
                          availableFieldCopyCount,
                          QStringLiteral(
                              "Complete Field"),
                          QStringLiteral(
                              "Complete Fields"))));
        copyRangeAction_->setEnabled(
            !fieldIds.empty() &&
            fieldsShareParent);
        const auto* destination =
            findRegister(
                openFieldsRegisterId_);
        const auto* destinationParent =
            destination == nullptr ||
                    selectedFieldId_
                        .empty()
            ? nullptr
            : parentFieldOf(
                  destination->fields,
                  selectedFieldId_);
        const QString destinationLabel =
            destinationParent != nullptr
            ? QStringLiteral(
                  "compound Field %1")
                  .arg(
                      fromUtf8(
                          destinationParent
                              ->name))
            : (destination != nullptr
                   ? QStringLiteral(
                         "Register %1")
                         .arg(
                             fromUtf8(
                                 destination
                                     ->name))
                   : QStringLiteral(
                         "the open Field container"));
        pasteRangeAction_->setEnabled(
            hasWorkspace &&
            availableFieldCopyCount != 0 &&
            destination != nullptr &&
            !destination->reserved &&
            destination->type ==
                regmap::FieldType::structure);
        copyRangeAction_->setToolTip(
            fieldsShareParent
                ? QStringLiteral(
                      "Copy complete selected Field definitions, including nested Fields and Enum values")
                : QStringLiteral(
                      "Select Fields with one common parent before copying complete definitions"));
        pasteRangeAction_->setToolTip(
            fieldRangeClipboardPresent_ &&
                    !fieldRangeClipboardValid_
                ? QStringLiteral(
                      "The clipboard contains an invalid or incompatible complete Field range")
            : availableFieldCopyCount == 0
                ? QStringLiteral(
                      "Copy a complete Field range first")
            : destination == nullptr ||
                    destination->reserved ||
                    destination->type !=
                        regmap::FieldType::
                            structure
                ? QStringLiteral(
                      "Open an editable field-type Register before pasting")
                : QStringLiteral(
                      "Paste %1 into %2")
                      .arg(
                          countLabel(
                              availableFieldCopyCount,
                              QStringLiteral(
                                  "Field"),
                              QStringLiteral(
                                  "Fields")),
                          destinationLabel));
    } else {
        copyRangeAction_->setText(
            registerIds.empty()
                ? QStringLiteral(
                      "Copy Full Register Range")
                : QStringLiteral("Copy %1")
                      .arg(countLabel(
                          registerIds.size(),
                          QStringLiteral(
                              "Complete Register"),
                          QStringLiteral(
                              "Complete Registers"))));
        pasteRangeAction_->setText(
            availableRegisterCopyCount == 0
                ? QStringLiteral(
                      "Paste Full Register Range")
                : QStringLiteral("Paste %1")
                      .arg(countLabel(
                          availableRegisterCopyCount,
                          QStringLiteral(
                              "Complete Register"),
                          QStringLiteral(
                              "Complete Registers"))));
        copyRangeAction_->setEnabled(
            registerContext &&
            !registerIds.empty() &&
            registersShareParent);
        const auto* registerDestination =
            workspace == nullptr
            ? nullptr
            : (!selectedRegisterId_
                       .empty()
                   ? registerBlockContaining(
                         *workspace,
                         selectedRegisterId_)
                   : findBlock(
                         selectedBlockId_));
        pasteRangeAction_->setEnabled(
            hasWorkspace &&
            registerContext &&
            availableRegisterCopyCount != 0 &&
            registerDestination !=
                nullptr);
        copyRangeAction_->setToolTip(
            registersShareParent
                ? QStringLiteral(
                      "Copy complete selected Register definitions, including Fields and Enum values")
                : QStringLiteral(
                      "Select Registers from one Block before copying complete definitions"));
        pasteRangeAction_->setToolTip(
            registerRangeClipboardPresent_ &&
                    !registerRangeClipboardValid_
                ? QStringLiteral(
                      "The clipboard contains an invalid or incompatible complete Register range")
            : availableRegisterCopyCount == 0
                ? QStringLiteral(
                      "Copy a complete Register range first")
            : registerDestination ==
                    nullptr
                ? QStringLiteral(
                      "Select a destination Register Block before pasting")
                : QStringLiteral(
                      "Paste %1 into Block %2")
                      .arg(
                          countLabel(
                              availableRegisterCopyCount,
                              QStringLiteral(
                                  "Register"),
                              QStringLiteral(
                                  "Registers")),
                          fromUtf8(
                              registerDestination
                                  ->name)));
    }
    toggleFixedAddressAction_->setEnabled(
        registerContext &&
        !registerIds.empty());
    std::size_t fixedCount = 0;
    if (hasWorkspace) {
        for (const auto& id :
             registerIds) {
            const auto* reg =
                regmap::findRegister(
                    *controller_.workspace(),
                    id);
            fixedCount +=
                reg != nullptr &&
                reg->addressFixed
                ? 1U
                : 0U;
        }
    }
    toggleFixedAddressAction_->setText(
        !registerIds.empty() &&
                fixedCount ==
                    registerIds.size()
            ? QStringLiteral(
                  "Make Selected Addresses Movable")
            : QStringLiteral(
                  "Fix Selected Addresses"));
    const auto* explicitBlock =
        findBlock(
            selectedBlockId_);
    const bool explicitCommonBlock =
        explicitBlock != nullptr &&
        commonRegisterParent != nullptr &&
        &explicitBlock->registers ==
            commonRegisterParent;
    std::vector<std::size_t>
        selectedRegisterRows;
    if (commonRegisterParent != nullptr) {
        const std::set<
            std::string,
            std::less<>>
            selectedIds(
                registerIds.begin(),
                registerIds.end());
        for (std::size_t row = 0;
             row <
             commonRegisterParent->size();
             ++row) {
            if (selectedIds.contains(
                    commonRegisterParent
                        ->at(row)
                        .id)) {
                selectedRegisterRows
                    .push_back(row);
            }
        }
    }
    const bool contiguousRegisters =
        !selectedRegisterRows.empty() &&
        std::adjacent_find(
            selectedRegisterRows.begin(),
            selectedRegisterRows.end(),
            [](std::size_t left,
               std::size_t right) {
                return right !=
                    left + 1U;
            }) ==
            selectedRegisterRows.end();
    const bool canReorderRegisters =
        registerContext &&
        !registerIds.empty() &&
        explicitCommonBlock &&
        selectedTagFilter_.empty() &&
        fixedCount == 0 &&
        contiguousRegisters;
    const bool canMoveUp =
        canReorderRegisters &&
        selectedRegisterRows.front() !=
            0;
    const bool canMoveDown =
        canReorderRegisters &&
        selectedRegisterRows.back() +
                1U <
            commonRegisterParent->size();
    moveRegistersUpAction_->setEnabled(
        canMoveUp);
    moveRegistersDownAction_->setEnabled(
        canMoveDown);
    QString reorderToolTip;
    if (!registerContext ||
        registerIds.empty()) {
        reorderToolTip =
            QStringLiteral(
                "Select one or more Registers to reorder");
    } else if (!explicitCommonBlock) {
        reorderToolTip =
            registersShareParent
            ? QStringLiteral(
                  "Open the selected Register Block before reordering Registers")
            : QStringLiteral(
                  "Selected Registers span multiple Blocks and cannot be reordered together");
    } else if (
        !selectedTagFilter_.empty()) {
        reorderToolTip =
            QStringLiteral(
                "Clear the Tag Filter before reordering Registers so hidden rows keep their positions");
    } else if (fixedCount != 0) {
        reorderToolTip =
            QStringLiteral(
                "Make all selected Register addresses movable before reordering");
    } else if (!contiguousRegisters) {
        reorderToolTip =
            QStringLiteral(
                "Keyboard reordering requires contiguous Register rows");
    } else {
        reorderToolTip =
            QStringLiteral(
                "Move the selected Registers while preserving fixed addresses");
    }
    moveRegistersUpAction_->setToolTip(
        canReorderRegisters &&
                !canMoveUp
            ? QStringLiteral(
                  "Selected Registers are already at the top")
            : reorderToolTip);
    moveRegistersDownAction_->setToolTip(
        canReorderRegisters &&
                !canMoveDown
            ? QStringLiteral(
                  "Selected Registers are already at the bottom")
            : reorderToolTip);
    updateOutputStatus();
}

void MainWindow::resizeEvent(
    QResizeEvent* event)
{
    QMainWindow::resizeEvent(event);
    updateResponsiveLayout();
    QTimer::singleShot(
        0, this,
        [this] {
            ensureSafeSplitterSizes();
        });
}

bool MainWindow::nativeEvent(const QByteArray& type, void* message, qintptr* result)
{
    if (WorkbenchControls::windowChromeNativeEvent(windowChrome_, type, message, result)) return true;
    return QMainWindow::nativeEvent(type, message, result);
}

void MainWindow::closeEvent(QCloseEvent* event)
{
    if (!commitActiveEditor()) {
        event->ignore();
        return;
    }
    if (!controller_.isDirty()) {
        controller_.finishPendingWorkbookSave();
        saveUiState();
        event->accept();
        emit closeAccepted();
        return;
    }

    const UnsavedChoice choice = promptUnsavedChanges(true);
    if (choice == UnsavedChoice::cancel) {
        statusBar()->showMessage(
            QStringLiteral(
                "Close cancelled · %1 kept")
                .arg(unsavedChangeSummary(controller_.savedChanges().size())),
            7000);
        event->ignore();
        return;
    }
    if (choice == UnsavedChoice::save) {
        if (!saveCurrentProject()) {
            event->ignore();
            return;
        }
        controller_.finishPendingWorkbookSave();
    } else {
        controller_.discardRecoveryDraft();
    }

    saveUiState();
    event->accept();
    emit closeAccepted();
}

void MainWindow::selectRegister(const std::string& id)
{
    for (int row = 0; row < registerModel_->rowCount(); ++row) {
        if (registerModel_->index(row, 0).data(objectIdRole).toString().toUtf8().toStdString() ==
            id) {
            registerView_->setCurrentIndex(registerModel_->index(row, 0));
            registerView_->scrollTo(registerModel_->index(row, 0));
            return;
        }
    }
}

void MainWindow::selectField(const std::string& id)
{
    for (int row = 0; row < fieldModel_->rowCount(); ++row) {
        if (fieldModel_->index(row, 0).data(objectIdRole).toString().toUtf8().toStdString() == id) {
            fieldView_->setCurrentIndex(fieldModel_->index(row, 0));
            fieldView_->scrollTo(fieldModel_->index(row, 0));
            return;
        }
    }
}

void MainWindow::beginHierarchyRename(const std::string& id)
{
    const std::filesystem::path manifestPath = controller_.manifestPath();
    QTimer::singleShot(0, this, [this, id, manifestPath] {
        const QModelIndex current = hierarchyView_->currentIndex();
        if (controller_.manifestPath() != manifestPath || !current.isValid() ||
            current.data(objectIdRole).toString().toUtf8().toStdString() != id) {
            return;
        }
        hierarchyView_->setFocus(Qt::OtherFocusReason);
        hierarchyView_->edit(current);
    });
}

void MainWindow::beginRegisterRename(const std::string& id)
{
    const std::filesystem::path manifestPath = controller_.manifestPath();
    QTimer::singleShot(0, this, [this, id, manifestPath] {
        if (controller_.manifestPath() != manifestPath) {
            return;
        }
        const QModelIndex current = registerView_->currentIndex();
        if (!current.isValid()) {
            return;
        }
        const QModelIndex name =
            registerModel_->index(current.row(), registerNameColumn);
        if (name.data(objectIdRole).toString().toUtf8().toStdString() != id) {
            return;
        }
        registerView_->setCurrentIndex(name);
        registerView_->scrollTo(name);
        registerView_->setFocus(Qt::OtherFocusReason);
        registerView_->edit(name);
    });
}

void MainWindow::beginFieldRename(const std::string& id)
{
    const std::string registerId = selectedRegisterId_;
    const std::filesystem::path manifestPath = controller_.manifestPath();
    QTimer::singleShot(0, this, [this, id, registerId, manifestPath] {
        if (registerId.empty() || controller_.workspace() == nullptr ||
            controller_.manifestPath() != manifestPath ||
            selectedRegisterId_ != registerId || openFieldsRegisterId_ != registerId) {
            return;
        }
        const auto* reg = findRegister(registerId);
        if (reg == nullptr || findField(*reg, id) == nullptr) {
            return;
        }
        const QModelIndex current = fieldView_->currentIndex();
        if (!current.isValid()) {
            return;
        }
        const QModelIndex name = fieldModel_->index(current.row(), fieldNameColumn);
        if (name.data(objectIdRole).toString().toUtf8().toStdString() != id) {
            return;
        }
        fieldView_->setCurrentIndex(name);
        fieldView_->scrollTo(name);
        WorkbenchControls::focusWhenVisible(fieldView_,Qt::OtherFocusReason);
        fieldView_->edit(name);
    });
}

void MainWindow::beginEnumRename(const std::string& id, const std::string& ownerId,
                                 bool fieldOwner)
{
    const std::filesystem::path manifestPath = controller_.manifestPath();
    const std::string registerId = selectedRegisterId_;
    const std::string fieldId = selectedFieldId_;
    const std::string fieldsRegisterId = openFieldsRegisterId_;
    QTimer::singleShot(
        0, this,
        [this, id, ownerId, fieldOwner, manifestPath, registerId, fieldId, fieldsRegisterId] {
            if (registerId.empty() || controller_.workspace() == nullptr ||
                controller_.manifestPath() != manifestPath ||
                selectedRegisterId_ != registerId || selectedFieldId_ != fieldId ||
                openFieldsRegisterId_ != fieldsRegisterId) {
                return;
            }
            const auto* reg = findRegister(registerId);
            if (reg == nullptr) {
                return;
            }
            const std::vector<regmap::EnumValue>* values = nullptr;
            if (fieldOwner) {
                if (fieldId != ownerId || fieldsRegisterId != registerId) {
                    return;
                }
                const auto* field = findField(*reg, ownerId);
                if (field == nullptr) {
                    return;
                }
                values = &field->enumValues;
            } else {
                if (reg->id != ownerId || !fieldId.empty()) {
                    return;
                }
                values = &reg->enumValues;
            }
            if (!std::ranges::any_of(*values, [&id](const regmap::EnumValue& value) {
                    return value.id == id;
                })) {
                return;
            }
            for (int row = 0; row < enumModel_->rowCount(); ++row) {
                const QModelIndex name = enumModel_->index(row, enumNameColumn);
                if (name.data(objectIdRole).toString().toUtf8().toStdString() != id) {
                    continue;
                }
                enumView_->setCurrentIndex(name);
                enumView_->scrollTo(name);
                WorkbenchControls::focusWhenVisible(enumView_,Qt::OtherFocusReason);
                enumView_->edit(name);
                return;
            }
        });
}

void MainWindow::openSource(const regmap::SourceLocation& source)
{
    if (source.empty()) {
        return;
    }
    if (!SourceNavigation::open(source)) {
        QMessageBox::warning(this, QStringLiteral("Open Source"),
                             QStringLiteral("Could not open source: %1").arg(sourceText(source)));
    }
}
