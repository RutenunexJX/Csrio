#include "register_handbook.hpp"

#include "handbook_fields.hpp"
#include "handbook_palette.hpp"
#include "project_controller.hpp"
#include "regmap/core/model_tokens.hpp"
#include "workbench_controls.hpp"
#include "workbench_theme.hpp"
#include "ElaComboBox.h"

#include <QApplication>
#include <QComboBox>
#include <QEvent>
#include <QHeaderView>
#include <QLabel>
#include <QKeyEvent>
#include <QLineEdit>
#include <QPainter>
#include <QLayout>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollBar>
#include <QShortcut>
#include <QSignalBlocker>
#include <QStyleOptionComboBox>
#include <QStyledItemDelegate>
#include <QTableWidget>
#include <QToolTip>
#include <QTimer>
#include <algorithm>
#include <climits>
#include <limits>

namespace {
using HandbookPalette::TextButton;
constexpr int disclosureX = 14;
constexpr int nameInset = 28;

int wrapping(const QFontMetrics& metrics, const QString& text, int width)
{
    if (!text.contains(' ')) return Qt::TextWrapAnywhere;
    if (!text.contains('\n') && metrics.horizontalAdvance(text) <= width) return Qt::TextWordWrap;
    const auto bounds = metrics.boundingRect(0, 0, std::max(1, width), INT_MAX, Qt::TextWordWrap, text);
    return bounds.width() <= width ? Qt::TextWordWrap : Qt::TextWrapAnywhere;
}

int textHeight(const QFont& font, const QString& text, int width)
{
    const QFontMetrics metrics(font);
    if (!text.contains('\n') && metrics.horizontalAdvance(text) <= width) return metrics.height();
    return metrics.boundingRect(0, 0, std::max(1, width), INT_MAX, wrapping(metrics, text, width), text).height();
}

// Keep short diffs and navigation together. Let longer descriptions wrap
// only after using the available row, instead of QLabel's default line length.
class DifferenceLabel final : public QLabel {
public:
    using QLabel::QLabel;
    QSize sizeHint() const override
    {
        int naturalWidth = 0;
        for (const auto& line : text().split('\n'))
            naturalWidth = std::max(naturalWidth, fontMetrics().horizontalAdvance(line));
        return {naturalWidth + 2, heightForWidth(naturalWidth + 2)};
    }
};

class RegisterRowDelegate final : public QStyledItemDelegate {
public:
    explicit RegisterRowDelegate(QTableWidget* table) : QStyledItemDelegate(table), table_(table) {}

    static QFont markerFont(const QTableWidget* table)
    {
        auto font = table->font();
        font.setPixelSize(11);
        return font;
    }

    static int markerSpace(const QTableWidget* table)
    {
        return QFontMetrics(markerFont(table)).horizontalAdvance(QObject::tr("Changed")) + 8;
    }

    // In the narrow layout the purpose runs across the row below the three
    // remaining columns. Each cell paints just its slice of that same line.
    static int purposeHeight(const QTableWidget* table, int row)
    {
        if (!table->isColumnHidden(2)) return 0;
        const auto* purpose = table->item(row, 2);
        if (!purpose || purpose->text().isEmpty()) return 0;
        return textHeight(table->font(), purpose->text(), table->viewport()->width() - nameInset - 6) + 5;
    }

    static int rowHeight(const QTableWidget* table, int row)
    {
        int height = 38;
        for (int col = 0; col < 4; ++col) {
            if (table->isColumnHidden(col)) continue;
            const auto* cell = table->item(row, col);
            if (!cell) continue;
            int width = table->columnWidth(col) - (col == 0 ? nameInset + 6 : 12);
            if (col == 0 && cell->data(Qt::UserRole + 2).toBool()) width -= markerSpace(table);
            const auto font = col == 2 ? table->font() : cell->font().resolve(table->font());
            height = std::max(height, textHeight(font, cell->text(), width) + 16);
        }
        return height + purposeHeight(table, row);
    }

    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override
    {
        QStyleOptionViewItem item(option);
        initStyleOption(&item, index);
        const auto& color = HandbookPalette::current();
        if (!index.data(Qt::UserRole).isValid()) {
            painter->fillRect(item.rect, color.paper);
            return;
        }
        const bool expanded = index.data(Qt::UserRole + 1).toBool();
        painter->save();
        const bool hover = item.state.testFlag(QStyle::State_MouseOver);
        painter->fillRect(item.rect, expanded ? color.tint : hover ? color.bar : color.paper);
        if (!expanded) {
            painter->setPen(color.rule);
            painter->drawLine(item.rect.bottomLeft(), item.rect.bottomRight());
        } else if (index.column() == 0) {
            painter->fillRect(item.rect.left(), item.rect.top(), 3, item.rect.height(), color.active);
        }
        const int extra = purposeHeight(table_, index.row());
        if (extra) {
            painter->setClipRect(item.rect, Qt::IntersectClip);
            painter->setFont(table_->font());
            painter->setPen(color.text);
            const QRect purpose(nameInset, item.rect.bottom() - extra - 2,
                                table_->viewport()->width() - nameInset - 6, extra);
            const auto text = index.siblingAtColumn(2).data().toString();
            const int flags = static_cast<int>(Qt::AlignLeft | Qt::AlignTop)
                            | wrapping(table_->fontMetrics(), text, purpose.width());
            painter->drawText(purpose, flags, text);
        }
        QRect textRect = item.rect.adjusted(6, 0, -6, -extra);
        if (index.column() == 0) {
            const auto center = item.rect.topLeft() + QPoint(disclosureX, textRect.height() / 2);
            painter->setRenderHint(QPainter::Antialiasing);
            painter->setPen(QPen(color.muted, 1.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            const QPolygon chevron = expanded ? QPolygon{{-4,-2}, {0,2}, {4,-2}}
                                              : QPolygon{{-2,-4}, {2,0}, {-2,4}};
            painter->drawPolyline(chevron.translated(center));

            textRect.setLeft(item.rect.left() + nameInset);
            if (index.data(Qt::UserRole + 2).toBool()) {
                painter->setFont(markerFont(table_));
                painter->setPen(color.warm);
                const int width = textRect.width() - markerSpace(table_);
                const int offset = std::min(width, QFontMetrics(item.font).horizontalAdvance(item.text)) + 8;
                painter->drawText(textRect.adjusted(offset,0,0,0), Qt::AlignLeft | Qt::AlignVCenter, QObject::tr("Changed"));
                textRect.setWidth(width);
            }
        }
        painter->setPen(index.column() == 1 || index.column() == 3 ? color.muted : color.text);
        painter->setFont(item.font);
        const int flags = static_cast<int>(Qt::AlignLeft | Qt::AlignVCenter)
                        | wrapping(item.fontMetrics, item.text, textRect.width());
        painter->drawText(textRect, flags, item.text);
        if (item.state.testFlag(QStyle::State_HasFocus) && item.state.testFlag(QStyle::State_KeyboardFocusChange)) {
            painter->setPen(color.focus);
            painter->setBrush(Qt::NoBrush);
            painter->drawRect(item.rect.adjusted(1, 1, -2, -2));
        }
        painter->restore();
    }
private:
    QTableWidget* table_;
};

// Keep the closed selector inside the navigation row even when the popup
// contains very long names. The item text and object IDs stay intact.
class ScopeChooser final : public ElaComboBox {
public:
    explicit ScopeChooser(QWidget* parent) : ElaComboBox(parent)
    {
        setFont(qApp->font());
        setFocusPolicy(Qt::StrongFocus);
        setFixedHeight(WorkbenchTheme::metrics().compactControlHeight);
        setMinimumWidth(62);
        setMaximumWidth(220);
        WorkbenchControls::installToolTip(this);
    }
    QSize sizeHint() const override
    {
        return {std::clamp(fontMetrics().horizontalAdvance(currentText()) + 56, 62, 220), height()};
    }
protected:
    void initStyleOption(QStyleOptionComboBox* option) const override
    {
        ElaComboBox::initStyleOption(option);
        option->currentText = fontMetrics().elidedText(option->currentText, Qt::ElideMiddle,
                                                       std::max(1, width() - 48));
    }
    void paintEvent(QPaintEvent* event) override
    {
        ElaComboBox::paintEvent(event);
        if (hasFocus() && testAttribute(Qt::WA_KeyboardFocusChange)) {
            QPainter painter(this);
            painter.setPen(HandbookPalette::current().focus);
            painter.drawRoundedRect(rect().adjusted(1, 1, -2, -2), 4, 4);
        }
    }
};

class ReviewChooser final : public ElaComboBox {
public:
    using ElaComboBox::ElaComboBox;
    QSize sizeHint() const override
    {
        QStyleOptionComboBox option;
        initStyleOption(&option);
        const auto total = QString::number(std::max(1, count()));
        const auto& metrics = option.fontMetrics;
        int digit = 0;
        for (QChar ch : QStringLiteral("0123456789"))
            digit = std::max(digit, metrics.horizontalAdvance(ch));
        const int textWidth = digit * static_cast<int>(total.size())
            + metrics.horizontalAdvance(QStringLiteral(" / ") + total) + metrics.horizontalAdvance(u' ');
        auto size = style()->sizeFromContents(QStyle::CT_ComboBox, &option,
                                              QSize(textWidth, metrics.height()), this);
        size.setHeight(ElaComboBox::sizeHint().height());
        option.rect = QRect(QPoint{}, size);
        const auto label = style()->subControlRect(QStyle::CC_ComboBox, &option, QStyle::SC_ComboBoxEditField, this);
        const auto arrow = style()->subControlRect(QStyle::CC_ComboBox, &option, QStyle::SC_ComboBoxArrow, this);
        const int available = std::min(label.right() + 1, arrow.left()) - label.left();
        size.rwidth() += std::max(0, textWidth - available);
        return size;
    }
    QSize minimumSizeHint() const override { return sizeHint(); }
protected:
    void paintEvent(QPaintEvent*) override
    {
        const auto& t = HandbookPalette::current();
        QPainter p(this);
        p.setPen(t.warm);
        if (underMouse() || (hasFocus() && testAttribute(Qt::WA_KeyboardFocusChange)))
            p.drawRect(rect().adjusted(0,0,-1,-1));
        const QString number = QStringLiteral("%1 / %2").arg(currentIndex()+1).arg(count());
        p.drawText(rect().adjusted(0, 0, -12, 0), Qt::AlignCenter, number);
        const QPoint arrow((width() + fontMetrics().horizontalAdvance(number)) / 2 + 3, height() / 2);
        p.setBrush(t.warm);
        p.setPen(Qt::NoPen);
        p.drawPolygon(QPolygon{{-3,-2},{3,-2},{0,2}}.translated(arrow));
    }
    void initStyleOption(QStyleOptionComboBox* option) const override
    {
        ElaComboBox::initStyleOption(option);
        if (currentIndex() >= 0) option->currentText = QStringLiteral("%1 / %2").arg(currentIndex()+1).arg(count());
    }
};

QString str(const std::string& value) { return QString::fromStdString(value); }
QString hex(quint64 value, int digits = 1)
{
    return QStringLiteral("0x") + QString::number(value, 16).toUpper().rightJustified(digits, '0');
}

QString address(quint64 page, quint64 block, quint64 offset = 0)
{
    const auto max = std::numeric_limits<quint64>::max();
    if (page > max - block || page + block > max - offset) return QStringLiteral("Overflow");
    return hex(page + block + offset, 8);
}

template<class T>
const T* byId(const std::vector<T>& objects, const QString& key)
{
    const auto id = key.toStdString();
    const auto it = std::ranges::find(objects, id, &T::id);
    return it == objects.end() ? nullptr : &*it;
}

QLabel* plainLabel(QWidget* parent)
{
    auto* label = new QLabel(parent);
    label->setTextFormat(Qt::PlainText);
    return label;
}

void clearButtons(QLayout* layout)
{
    while (auto* item = layout->takeAt(0)) {
        if (auto* w = item->widget()) { w->hide(); w->deleteLater(); }
        delete item;
    }
}
} // namespace

RegisterHandbook::RegisterHandbook(ProjectController* controller, QWidget* parent)
    : QWidget(parent), controller_(controller), body_(new QVBoxLayout(this))
{
    setObjectName(QStringLiteral("registerHandbook"));
    setAttribute(Qt::WA_StyledBackground);
    setMinimumWidth(0);
    body_->setContentsMargins(12, 0, 12, 0);
    body_->setSpacing(0);
    changes_ = new TextButton({}, TextButton::Changes, this);
    changes_->setObjectName(QStringLiteral("handbookChanges"));
    scope_ = new QWidget(this);
    scopeLayout_ = new QBoxLayout(QBoxLayout::LeftToRight, scope_);
    scopeLayout_->setContentsMargins(0,3,0,3);
    selectors_ = new QHBoxLayout;
    scopeLayout_->addLayout(selectors_);
    scope_->setMinimumHeight(42);
    scope_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
    pages_ = new ScopeChooser(this);
    blocks_ = new ScopeChooser(this);
    pages_->setObjectName(QStringLiteral("handbookPage"));
    blocks_->setObjectName(QStringLiteral("handbookBlock"));
    pages_->setAccessibleName(tr("Page"));
    blocks_->setAccessibleName(tr("Block"));
    selectors_->addWidget(new QLabel(tr("Page"), this));
    selectors_->addWidget(pages_);
    selectors_->addSpacing(10);
    selectors_->addWidget(new QLabel(tr("Block"), this));
    blockStrip_ = new QWidget(this);
    blockButtons_ = new QHBoxLayout(blockStrip_);
    blockButtons_->setContentsMargins(0, 0, 0, 0);
    blockButtons_->setSpacing(3);
    selectors_->addWidget(blockStrip_);
    selectors_->addWidget(blocks_);
    scopeLayout_->setAlignment(selectors_, Qt::AlignLeft);
    base_ = new TextButton({}, TextButton::Disclosure, this);
    base_->setObjectName(QStringLiteral("handbookBlockBase"));
    base_->setCheckable(true);
    scopeActions_ = new QHBoxLayout;
    scopeActions_->addWidget(base_, 0, Qt::AlignLeft);
    scopeActions_->addStretch();
    addRegister_ = new TextButton(tr("+ Register"), TextButton::Link, scope_);
    addRegister_->setObjectName(QStringLiteral("handbookAddRegister"));
    addRegister_->setAccessibleName(tr("Add register to current block"));
    scopeActions_->addWidget(addRegister_);
    scopeMenu_ = new TextButton(tr("…"), TextButton::Icon, scope_);
    scopeMenu_->setObjectName(QStringLiteral("handbookScopeMenu"));
    scopeMenu_->setAccessibleName(tr("Page, block and range actions"));
    scopeMenu_->setToolTip(scopeMenu_->accessibleName());
    scopeActions_->addWidget(scopeMenu_);
    scopeLayout_->addLayout(scopeActions_, 1);
    connect(addRegister_, &QPushButton::clicked, this, [this] { request(Command::AddRegister, blockId()); });
    connect(scopeMenu_, &QPushButton::clicked, this, [this] {
        request(Command::Menu, blockId().isEmpty() ? view_.page : blockId(),
                scopeMenu_->mapToGlobal(QPoint(0, scopeMenu_->height())));
    });
    for (auto* combo : {pages_, blocks_}) {
        combo->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(combo, &QWidget::customContextMenuRequested, this, [this, combo](const QPoint& point) {
            request(Command::Menu, combo->currentData().toString(), combo->mapToGlobal(point));
        });
    }
    body_->addWidget(scope_);
    sources_ = plainLabel(this);
    sources_->setObjectName(QStringLiteral("handbookAddressSources"));
    sources_->setContentsMargins(0,0,0,6);
    sources_->setWordWrap(true);
    body_->addWidget(sources_);
    reviewHost_ = new QWidget(this);
    auto* fallback = new QVBoxLayout(reviewHost_);
    fallback->setContentsMargins(0,0,0,0);
    body_->addWidget(reviewHost_);

    table_ = new QTableWidget(this);
    table_->setItemDelegate(new RegisterRowDelegate(table_));
    table_->setObjectName(QStringLiteral("handbookRegisterList"));
    table_->setAccessibleName(tr("Registers"));
    table_->setColumnCount(4);
    table_->setHorizontalHeaderLabels({tr("Register"), tr("Offset"), tr("Purpose"), tr("Access")});
    table_->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    table_->horizontalHeader()->setHighlightSections(false);
    table_->horizontalHeader()->setFixedHeight(31);
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Fixed);
    table_->horizontalHeader()->setStretchLastSection(false);
    table_->horizontalHeader()->setMinimumSectionSize(38);
    table_->verticalHeader()->hide();
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setMouseTracking(true);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    table_->setShowGrid(false);
    table_->setWordWrap(false);
    table_->setFrameShape(QFrame::NoFrame);
    table_->setAlternatingRowColors(false);
    body_->addWidget(table_, 1);
    emptyActions_ = new QWidget(this);
    auto* actions = new QHBoxLayout(emptyActions_);
    actions->setContentsMargins(0, 18, 0, 18);
    actions->setSpacing(14);
    empty_ = plainLabel(emptyActions_);
    open_ = new TextButton(tr("Open project…"), TextButton::Link, emptyActions_);
    open_->setObjectName(QStringLiteral("handbookOpen"));
    first_ = new TextButton({}, TextButton::Link, emptyActions_);
    first_->setObjectName(QStringLiteral("handbookCreate"));
    actions->addWidget(empty_);
    actions->addWidget(open_);
    actions->addWidget(first_);
    actions->addStretch();
    body_->insertWidget(body_->indexOf(table_), emptyActions_);
    connect(open_, &QPushButton::clicked, this, &RegisterHandbook::openRequested);
    auto* insert = new QShortcut(QKeySequence(Qt::Key_Insert), emptyActions_);
    insert->setContext(Qt::WidgetWithChildrenShortcut);
    connect(insert, &QShortcut::activated, this, [this] {
        if (pages_->count() == 0) first_->click();
    });
    connect(first_, &QPushButton::clicked, this, [this] { request(Command::AddRegister, blockId()); });
    table_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(table_, &QWidget::customContextMenuRequested, this, [this](const QPoint& point) {
        const auto* item = table_->item(table_->rowAt(point.y()), 0);
        const auto id = item ? item->data(Qt::UserRole).toString() : blockId();
        if (!id.isEmpty()) request(Command::Menu, id, table_->viewport()->mapToGlobal(point));
    });

    connect(pages_, &QComboBox::activated, this, [this](int index) {
        const QString page = pages_->itemData(index).toString();
        pages_->setCurrentIndex(pages_->findData(view_.page));
        requestNavigation([this, page] { navigateTo(page, view_.lastBlock.value(page)); pages_->setFocus(); });
    });
    connect(blocks_, &QComboBox::activated, this, [this](int index) {
        const QString block = blocks_->itemData(index).toString();
        blocks_->setCurrentIndex(blocks_->findData(blockId()));
        requestNavigation([this, block] { navigateTo(view_.page, block); blocks_->setFocus(); });
    });
    connect(base_, &QPushButton::clicked, this, [this](bool expanded) {
        view_.positions[blockId()].addressExpanded = expanded;
        sources_->setVisible(expanded);
    });
    const auto toggleRegister = [this](int row) {
        const auto* item = table_->item(row, 0);
        if (!item) return;
        const QString id = item->data(Qt::UserRole).toString();
        requestNavigation([this, id] {
            rememberScroll();
            beforeReview_.reset();
            reviewId_.clear();
            view_.explicitSelection.clear();
            auto& pos = view_.positions[blockId()];
            pos.reg = pos.reg == id ? QString{} : id;
            pos.field.clear();
            render();
            for (int row = 0; row < table_->rowCount(); ++row) {
                const auto* cell = table_->item(row,0);
                if (cell && cell->data(Qt::UserRole) == id) { table_->setCurrentCell(row,0); break; }
            }
            table_->setFocus();
        });
    };
    connect(table_, &QTableWidget::cellClicked, this, [toggleRegister](int row, int){ toggleRegister(row); });
    // itemActivated handles the view's normal keyboard activation. Mouse clicks already toggle on release.
    connect(table_, &QTableWidget::itemActivated, this, [this, toggleRegister](QTableWidgetItem* item) {
        if (table_->property("keyboardActivation").toBool()) toggleRegister(item->row());
    });
    table_->installEventFilter(this);
    table_->viewport()->installEventFilter(this);
    connect(changes_, &QPushButton::clicked, this, [this] {
        requestNavigation([this] {
            if (beforeReview_) { finishReview(); return; }
            const auto& items = controller_->handbookChanges();
            if (items.empty()) return;
            rememberScroll();
            beforeReview_ = view_;
            auto it = std::ranges::find(items, selectedObjectId(), &HandbookChange::objectId);
            if (it == items.end()) it = std::ranges::find(items, blockId(), &HandbookChange::blockId);
            selectReview((it == items.end() ? items.front() : *it).objectId);
        });
    });
    auto queueRefresh = [this] {
        refreshPending_ = true;
        if (refreshQueued_) return;
        refreshQueued_ = true;
        QTimer::singleShot(0, this, [this] { refreshQueued_ = false; if (refreshPending_) refresh(); });
    };
    connect(controller_, &ProjectController::projectChanged, this, queueRefresh);
    connect(controller_, &ProjectController::comparisonChanged, this, queueRefresh);
    updatePaper();
    refresh();
}

void RegisterHandbook::updatePaper()
{
    const bool dark = WorkbenchTheme::currentMode() == WorkbenchTheme::Mode::dark;
    if (darkPaper_ == dark) return;
    darkPaper_ = dark;
    const auto& t = HandbookPalette::current();
    setStyleSheet(QStringLiteral(
        "QWidget#registerHandbook,QWidget#handbookRegisterDetail {background-color:%1;}"
        "QWidget#handbookRegisterDetail {border-bottom:1px solid %5;border-left:1px solid %5;}"
        "QWidget#handbookFieldGroup {background:%1;}"
        "QTableWidget#handbookRegisterList {background:%1; color:%2; border:0;}"
        "QTableWidget#handbookRegisterList QHeaderView::section {background:%3; color:%4;"
        "border:0; border-top:1px solid %5; border-bottom:1px solid %5; padding:4px 6px; font-size:12px; font-weight:400;}"
        "QTableWidget#handbookRegisterList QHeaderView::section:first {padding-left:28px;}"
        "QLabel {color:%2; background:transparent;}"
        "QLabel#handbookFieldHeading,QLabel#handbookAddressSources,QLabel#handbookRegisterAddress {color:%4;font-size:12px;}"
        "QWidget#handbookReview {background:%6;border:0;border-left:2px solid %7;}"
        "QLabel#handbookFieldMark {color:%7;font-size:11px;}"
        "QPlainTextEdit#handbookDescription {background:%1; color:%2; border:1px solid %5; padding:3px;}"
        "QPlainTextEdit#handbookDescription:focus {border:1px solid %8;}")
        .arg(t.paper.name(), t.text.name(), t.bar.name(), t.muted.name(),
             t.rule.name(), t.warmBackground.name(), t.warm.name(), t.focus.name()));
    update();
}

void RegisterHandbook::changeEvent(QEvent* event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::ApplicationPaletteChange || event->type() == QEvent::StyleChange)
        QTimer::singleShot(0, this, &RegisterHandbook::updatePaper);
}

QString RegisterHandbook::blockId() const { return view_.lastBlock.value(view_.page); }

QString RegisterHandbook::selectedObjectId() const
{
    if (!view_.explicitSelection.isEmpty()) return view_.explicitSelection;
    const auto pos = view_.positions.value(blockId());
    if (!pos.field.isEmpty()) return pos.field;
    if (!pos.reg.isEmpty()) return pos.reg;
    if (!blockId().isEmpty()) return blockId();
    return view_.page.isEmpty() ? workspaceId_ : view_.page;
}

void RegisterHandbook::announce() { emit selectionChanged(selectedObjectId()); }
int RegisterHandbook::scrollPosition() const { return table_->verticalScrollBar()->value(); }
void RegisterHandbook::restoreScroll(int position) { table_->verticalScrollBar()->setValue(position); }

bool RegisterHandbook::hasActiveEditor() const
{
    return nameEditor_ || (fields_ && fields_->editing());
}

void RegisterHandbook::renameObject(const QString& id)
{
    if (hasActiveEditor()) return;
    auto* item = detailRow_ >= 1 ? table_->item(detailRow_ - 1, 0) : nullptr;
    if (controller_->workspace() && str(controller_->workspace()->id) == id) {
        nameEditor_ = new QLineEdit(str(controller_->workspace()->name), this);
        nameEditor_->setAccessibleName(tr("Project name"));
        nameEditor_->setPlaceholderText(tr("Project name"));
        body_->insertWidget(0, nameEditor_);
    } else if (item && item->data(Qt::UserRole).toString() == id) {
        auto* edit = new QLineEdit(item->text(), table_);
        edit->setAccessibleName(tr("Register name"));
        edit->setFont(item->font());
        edit->setMinimumWidth(1);
        table_->setCellWidget(detailRow_ - 1, 0, edit);
        nameEditor_ = edit;
    } else if (fields_) {
        nameEditor_ = fields_->nameEditor(id);
    }
    if (!nameEditor_) return;
    renameId_ = id;
    renameGeneration_ = controller_->modelRevision();
    nameEditor_->setObjectName(QStringLiteral("handbookName"));
    nameEditor_->installEventFilter(this);
    nameEditor_->show();
    nameEditor_->selectAll();
    nameEditor_->setFocus(Qt::OtherFocusReason);
    emit editorStateChanged();
    QTimer::singleShot(0, this, [this] {
        if (!nameEditor_ || !table_->viewport()->isAncestorOf(nameEditor_)) return;
        const auto top = nameEditor_->mapTo(table_->viewport(), QPoint(0, 0)).y();
        if (top < 0 || top + nameEditor_->height() > table_->viewport()->height())
            restoreScroll(scrollPosition() + top - 12);
    });
}

void RegisterHandbook::finishRename()
{
    nameEditor_->removeEventFilter(this);
    nameEditor_->disconnect(this);
    nameEditor_->hide();
    nameEditor_->deleteLater();
    nameEditor_.clear();
    renameId_.clear();
    refresh();
    table_->setFocus(Qt::OtherFocusReason);
    emit editorStateChanged();
}

bool RegisterHandbook::commitEditor()
{
    if (!nameEditor_) return !fields_ || fields_->applyEditor();
    if (nameEditor_->isModified()) {
        const auto error = renameGeneration_ == controller_->modelRevision() && applyName
            ? applyName(renameId_, nameEditor_->text()) : tr("The object changed. Cancel this rename and try again.");
        if (!error.isEmpty()) {
            nameEditor_->setToolTip(error);
            nameEditor_->setAccessibleDescription(error);
            nameEditor_->setFocus();
            nameEditor_->selectAll();
            QToolTip::showText(nameEditor_->mapToGlobal(nameEditor_->rect().bottomLeft()), error, nameEditor_);
            return false;
        }
    }
    finishRename();
    return true;
}

void RegisterHandbook::requestNavigation(std::function<void()> next)
{
    if (nameEditor_ && !commitEditor()) return;
    if (leaveTools && !leaveTools()) return;
    if (fields_) fields_->requestNavigation(std::move(next));
    else if (next) next();
}

void RegisterHandbook::request(Command command, const QString& id, const QPoint& point)
{
    requestNavigation([this, command, id, point] {
        emit commandRequested(command, id, point);
    });
}

void RegisterHandbook::bindMenu(QWidget* widget, const QString& id)
{
    widget->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(widget, &QWidget::customContextMenuRequested, this, [this, widget, id](const QPoint& point) {
        request(Command::Menu, id, widget->mapToGlobal(point));
    });
}

void RegisterHandbook::rememberScroll()
{
    if (!blockId().isEmpty()) view_.positions[blockId()].scroll = table_->verticalScrollBar()->value();
}

void RegisterHandbook::navigateTo(const QString& page, const QString& block)
{
    rememberScroll();
    reviewId_.clear();
    beforeReview_.reset();
    view_.explicitSelection.clear();
    view_.page = page;
    view_.lastBlock[view_.page] = block;
    render();
}

void RegisterHandbook::refresh()
{
    if (hasActiveEditor()) { refreshPending_ = true; return; }
    refreshPending_ = false;
    rememberScroll();
    const auto* ws = controller_->workspace();
    const auto id = ws ? str(ws->id) : QString{};
    const auto path = QString::fromStdWString(controller_->manifestPath().wstring());
    if (workspaceId_ != id || (!projectPath_.isEmpty() && projectPath_ != path)) {
        view_ = {};
        beforeReview_.reset();
        reviewId_.clear();
    }
    workspaceId_ = id;
    projectPath_ = path;
    if (!view_.explicitSelection.isEmpty()) {
        const auto& objects = controller_->currentInspection();
        const auto selected = objects.constFind(view_.explicitSelection);
        if (selected == objects.cend()) {
            view_.explicitSelection.clear();
        } else if (selected->kind == "block") {
            // A move or its undo can put the selected block under a different page.
            view_.page = selected->properties.value("parent").toString();
            view_.lastBlock[view_.page] = view_.explicitSelection;
        }
    }
    if (beforeReview_) {
        const auto& changes = controller_->handbookChanges();
        if (changes.empty()) { finishReview(); return; }
        const auto it = std::ranges::find(changes, reviewId_, &HandbookChange::objectId);
        if (it == changes.end()) {
            selectReview(changes[std::min(reviewOrdinal_, changes.size()-1)].objectId);
            return;
        }
        reviewOrdinal_ = static_cast<std::size_t>(it - changes.begin());
        if (view_.page != it->pageId || blockId() != it->blockId ||
            (!it->registerId.isEmpty() && view_.positions.value(blockId()).reg != it->registerId)) {
            selectReview(it->objectId);
            return;
        }
    }
    render();
}

void RegisterHandbook::selectReview(const QString& key, const QString& focus)
{
    const auto& changes = controller_->handbookChanges();
    const auto it = std::ranges::find(changes, key, &HandbookChange::objectId);
    if (it == changes.end()) { if (!changes.empty()) selectReview(changes.front().objectId, focus); else finishReview(); return; }
    reviewId_ = it->objectId;
    view_.explicitSelection.clear();
    reviewOrdinal_ = static_cast<std::size_t>(it - changes.begin());
    view_.page = it->pageId;
    view_.lastBlock[view_.page] = it->blockId;
    auto& pos = view_.positions[it->blockId];
    pos.initialized = true;
    pos.reg = it->registerId;
    pos.field = it->fieldId;
    render();
    focusInReview(focus);
}

void RegisterHandbook::finishReview()
{
    if (beforeReview_) view_ = *beforeReview_;
    beforeReview_.reset();
    reviewId_.clear();
    render();
    (changes_->isEnabled() ? static_cast<QWidget*>(changes_) : pages_)->setFocus();
}

void RegisterHandbook::locateObject(const QString& id)
{
    const auto& inspection = controller_->currentInspection();
    if (!inspection.contains(id)) return;
    QString page, block, reg, field;
    QString cur = id;
    for (auto it = inspection.constFind(cur); it != inspection.cend(); it = inspection.constFind(cur)) {
        const auto& object = it.value();
        if (object.kind == "address-space") page = cur;
        if (object.kind == "block") block = cur;
        if (object.kind == "register") reg = cur;
        if (object.kind == "field" && field.isEmpty()) field = cur;
        const QString parent = object.properties.value("parent").toString();
        if (parent == cur) break;
        cur = parent;
    }
    if (id == selectedObjectId()) return;
    if (page.isEmpty()) {
        if (id == workspaceId_) {
            view_.explicitSelection = id;
            announce();
        }
        return;
    }
    requestNavigation([this, page, block, reg, field, id] {
        rememberScroll();
        reviewId_.clear();
        beforeReview_.reset();
        view_.explicitSelection = id;
        view_.page = page;
        if (!block.isEmpty()) view_.lastBlock[page] = block;
        if (!reg.isEmpty()) {
            auto& pos = view_.positions[block];
            pos.initialized = true; pos.reg = reg; pos.field = field;
        }
        render();
        if (detailRow_ >= 0) table_->scrollToItem(table_->item(detailRow_-1,0), QAbstractItemView::PositionAtTop);
    });
}

void RegisterHandbook::render()
{
    const auto* ws = controller_->workspace();
    const auto* page = ws ? byId(ws->addressSpaces, view_.page) : nullptr;
    if (!page && ws && !ws->addressSpaces.empty()) page = &ws->addressSpaces.front();
    view_.page = page ? str(page->id) : QString{};
    const auto* block = page ? byId(page->blocks, blockId()) : nullptr;
    if (!block && page && !page->blocks.empty()) block = &page->blocks.front();
    view_.lastBlock[view_.page] = block ? str(block->id) : QString{};
    auto& pos = view_.positions[blockId()];
    const auto* reg = block ? byId(block->registers, pos.reg) : nullptr;
    if (!reg && block && (!pos.initialized || !pos.reg.isEmpty()) && !block->registers.empty()) reg = &block->registers.front();
    pos.initialized = true;
    pos.reg = reg ? str(reg->id) : QString{};
    if (!reg) pos.field.clear();

    const QSignalBlocker pageSignals(pages_), blockSignals(blocks_);
    pages_->clear();
    if (ws) for (const auto& p : ws->addressSpaces) pages_->addItem(str(p.name), str(p.id));
    pages_->setCurrentIndex(pages_->findData(view_.page));
    blocks_->clear();
    clearButtons(blockButtons_);
    if (page) for (const auto& b : page->blocks) {
        const QString id = str(b.id);
        blocks_->addItem(str(b.name), id);
        if (page->blocks.size() > 6) continue;
        auto* button = new TextButton(str(b.name), TextButton::Tab, blockStrip_);
        button->setObjectName(QStringLiteral("handbookBlockButton"));
        button->setProperty("blockId", id);
        button->setCheckable(true);
        button->setChecked(id == blockId());
        button->setToolTip(str(b.description));
        blockButtons_->addWidget(button);
        bindMenu(button, id);
        connect(button, &QPushButton::clicked, this, [this, id, button] {
            button->setChecked(id == blockId());
            if (blockId() == id) return;
            requestNavigation([this, id] {
                navigateTo(view_.page, id);
                for (auto* pick : blockStrip_->findChildren<QPushButton*>())
                    if (pick->isVisible() && pick->property("blockId").toString() == id) pick->setFocus();
            });
        });
    }
    blocks_->setCurrentIndex(blocks_->findData(blockId()));
    for (auto* combo : {pages_, blocks_}) {
        combo->setToolTip(combo->currentText());
        combo->updateGeometry();
        for (int i = 0; i < combo->count(); ++i)
            combo->setItemData(i, combo->itemText(i), Qt::ToolTipRole);
    }
    pages_->setEnabled(page);
    blocks_->setEnabled(block);
    base_->setVisible(block);
    base_->setChecked(pos.addressExpanded);
    if (block) {
        base_->setText(tr("Block base  %1").arg(address(page->baseAddress, block->baseAddress)));
        sources_->setText(tr("Page base  %1     Block offset  %2").arg(hex(page->baseAddress,8), hex(block->baseAddress,4)));
        sources_->setToolTip(str(block->description));
    }
    sources_->setVisible(block && pos.addressExpanded);
    const auto& changes = controller_->handbookChanges();
    changes_->setText(changes.size() == 1 ? tr("1 change") : tr("%1 changes").arg(changes.size()));
    changes_->setEnabled(!changes.empty());
    changes_->setProperty("reviewing", beforeReview_.has_value());
    changes_->update();
    changes_->setToolTip(controller_->handbookBaselineLabel());
    scope_->setVisible(page);
    emptyActions_->setVisible(!block || block->registers.empty());
    empty_->setVisible(page);
    empty_->setText(block ? tr("No registers in this block") : tr("No blocks on this page"));
    open_->setVisible(!page);
    first_->setVisible(ws);
    first_->setText(tr("Add first register"));
    addRegister_->setVisible(block && !block->registers.empty());
    setFocusProxy(page ? static_cast<QWidget*>(table_) : open_);

    reviewLayout_ = nullptr;
    clearButtons(reviewHost_->layout());
    reviewHost_->hide();
    const auto anchor = std::ranges::find(changes, reviewId_, &HandbookChange::objectId);
    const bool reviewing = beforeReview_ && anchor != changes.end();
    const int count = block ? int(block->registers.size()) : 0;
    QSet<QString> changedRegs;
    QHash<QString, QString> fieldMarks;
    for (const auto& c : changes) {
        if (c.blockId != blockId()) continue;
        changedRegs.insert(c.registerId);
        if (c.registerId == pos.reg && !c.fieldId.isEmpty())
            fieldMarks.insert(c.fieldId, c.differences.value(0).startsWith("Added") ? tr("Added") : tr("Changed"));
    }
    const int scroll = pos.scroll;
    table_->setUpdatesEnabled(false);
    fields_ = nullptr;
    detail_ = nullptr;
    detailRow_ = -1;
    table_->clearSpans();
    table_->setRowCount(0);
    table_->setRowCount(count + int(reg != nullptr));
    auto registerFont = WorkbenchTheme::monospaceFont();
    registerFont.setPixelSize(14);
    registerFont.setWeight(QFont::Bold);
    measuredWidth_ = -1;
    int row = 0;
    for (std::size_t index = 0; block && index < block->registers.size(); ++index) {
        const auto& r = block->registers[index];
        const QString id = str(r.id);
        const QString purpose = str(r.description);
        const bool open = reg == &r;
        const QString name = str(r.name);
        const bool markChanged = !open && changedRegs.contains(id);
        const QStringList values{name, hex(r.offset, 2), purpose, str(std::string(regmap::toString(r.access))).toUpper()};
        for (int col = 0; col < values.size(); ++col) {
            auto* cell = new QTableWidgetItem(values[col]);
            cell->setData(Qt::UserRole, id);
            cell->setToolTip(values[col]);
            if (col == 0) {
                cell->setFont(registerFont);
                cell->setData(Qt::AccessibleTextRole, tr("Register %1").arg(name));
                QString state = open ? tr("Expanded") : tr("Collapsed");
                if (markChanged) state += tr(", changed");
                cell->setData(Qt::AccessibleDescriptionRole, state);
                cell->setToolTip(tr("Register %1 (%2)").arg(name, state));
                cell->setData(Qt::UserRole + 2, markChanged);
            } else if (col != 2) {
                cell->setFont(WorkbenchTheme::monospaceFont());
            }
            cell->setData(Qt::UserRole + 1, open);
            table_->setItem(row, col, cell);
        }
        ++row;
        if (!open) continue;
        detailRow_ = row++;
        table_->setSpan(detailRow_, 0, 1, 4);
        detail_ = new QWidget(table_);
        detail_->setObjectName(QStringLiteral("handbookRegisterDetail"));
        detail_->setAttribute(Qt::WA_StyledBackground);
        const QString groupName = tr("Fields of %1").arg(name);
        detail_->setAccessibleName(groupName);
        auto* detailLayout = new QVBoxLayout(detail_);
        detailLayout->setSizeConstraint(QLayout::SetNoConstraint);
        auto* group = new QWidget(detail_);
        group->setObjectName(QStringLiteral("handbookFieldGroup"));
        group->setAccessibleName(groupName);
        group->setAttribute(Qt::WA_StyledBackground);
        detailLayout->addWidget(group);
        auto* box = new QVBoxLayout(group);
        box->setContentsMargins(0, 0, 0, 0);
        box->setSpacing(6);
        box->setAlignment(Qt::AlignTop);
        auto* valuesLabel = plainLabel(group);
        valuesLabel->setObjectName(QStringLiteral("handbookRegisterAddress"));
        valuesLabel->setWordWrap(true);
        QString reset = r.resetValue ? str(r.resetValue->toHexString()) : QStringLiteral("—");
        if (r.resetValue && r.width <= 32 && reset.startsWith("0x"))
            reset = "0x" + reset.mid(2).rightJustified((r.width + 3) / 4, '0');
        valuesLabel->setText(tr("Address %1    Reset %2").arg(address(page->baseAddress, block->baseAddress, r.offset), reset));
        valuesLabel->setFont(WorkbenchTheme::monospaceFont());
        auto* properties = new QHBoxLayout;
        properties->setObjectName(QStringLiteral("registerPropertiesLayout"));
        properties->setSpacing(2);
        properties->addWidget(valuesLabel, 1, Qt::AlignVCenter);
        auto* actions = new QHBoxLayout;
        actions->setSpacing(8);
        actions->setAlignment(Qt::AlignLeft);
        properties->addLayout(actions);
        auto* edit = new TextButton(tr("Edit register"), TextButton::Link, group);
        edit->setObjectName(QStringLiteral("handbookEditRegister"));
        connect(edit, &QPushButton::clicked, this, [this, id] { request(Command::Properties, id); });
        actions->addWidget(edit);
        if (!r.reserved) {
            auto* add = new TextButton(tr("+ Field"), TextButton::Link, group);
            add->setObjectName(QStringLiteral("handbookAddField"));
            connect(add, &QPushButton::clicked, this, [this, id] { request(Command::AddField, id); });
            actions->addWidget(add);
        }
        auto* more = new TextButton(tr("…"), TextButton::Icon, group);
        more->setObjectName(QStringLiteral("handbookRegisterMenu"));
        more->setAccessibleName(tr("Register actions"));
        more->setToolTip(more->accessibleName());
        connect(more, &QPushButton::clicked, this, [this, more, id] {
            request(Command::Menu, id, more->mapToGlobal(QPoint(0, more->height())));
        });
        actions->addWidget(more);
        box->addLayout(properties);
        fields_ = new HandbookFields(*controller_, id, group);
        box->addWidget(fields_);
        fields_->selectField(pos.field);
        if (fields_->selectedField().isEmpty() && !r.fields.empty()) fields_->selectField(str(r.fields.front().id));
        pos.field = fields_->selectedField();
        fields_->setChangeMarks(fieldMarks);
        connect(fields_, &HandbookFields::menuRequested, this, [this](const QString& field, const QPoint& point) {
            request(Command::Menu, field, point);
        });
        connect(fields_, &HandbookFields::fieldRequested, this, [this, id](const QString& field) {
            requestNavigation([this, id, field] {
                auto& pos = view_.positions[blockId()];
                if (!fields_ || pos.reg != id) return;
                view_.explicitSelection.clear();
                fields_->selectField(field);
                pos.field = fields_->selectedField();
                announce();
            });
        });
        connect(fields_, &HandbookFields::editorStateChanged, this, [this] {
            emit editorStateChanged();
            QTimer::singleShot(0, this, [this] {
                if (refreshPending_ && !hasActiveEditor()) refresh();
                else resizeDetail();
            });
        });
        table_->setCellWidget(detailRow_, 0, detail_);
        detail_->installEventFilter(this);
        fields_->installEventFilter(this);
    }
    if (reviewing) {
        auto* bar = new QWidget;
        bar->setObjectName(QStringLiteral("handbookReview"));
        renderReview(bar, static_cast<std::size_t>(anchor-changes.begin()));
        if (fields_ && !anchor->registerId.isEmpty() && anchor->registerId == pos.reg) {
            fields_->setReviewWidget(anchor->fieldId, bar);
        } else {
            reviewHost_->layout()->addWidget(bar);
            reviewHost_->show();
        }
    }
    resizeContent();
    if (detailRow_ > 0) table_->setCurrentCell(detailRow_ - 1, 0);
    table_->setUpdatesEnabled(true);
    table_->verticalScrollBar()->setValue(scroll);
    announce();
}

void RegisterHandbook::renderReview(QWidget* bar, std::size_t index)
{
    const auto& changes = controller_->handbookChanges();
    const auto& change = changes.at(index);
    auto* box = new QBoxLayout(QBoxLayout::LeftToRight, bar);
    reviewLayout_ = box;
    box->setContentsMargins(8, 4, 8, 4);
    box->setSpacing(4);
    bar->setAttribute(Qt::WA_StyledBackground);
    auto* delta = new DifferenceLabel(bar);
    delta->setTextFormat(Qt::PlainText);
    delta->setObjectName(QStringLiteral("handbookDifference"));
    delta->setWordWrap(true);
    delta->setTextInteractionFlags(Qt::TextSelectableByMouse);
    delta->setText(change.differences.join('\n'));
    delta->setToolTip(change.path + '\n' + controller_->handbookBaselineLabel());
    delta->setMinimumWidth(1);
    box->addWidget(delta);

    auto* controls = new QHBoxLayout;
    controls->setSpacing(2);
    const auto addAction = [&](const QString& text, const QString& name, const QString& accessible){
        auto* button = new TextButton(text, name == "handbookDone" ? TextButton::Done : TextButton::Review, bar);
        button->setObjectName(name);
        button->setAccessibleName(accessible);
        button->setToolTip(accessible);
        controls->addWidget(button);
        return button;
    };
    auto* prev = addAction(QStringLiteral("‹"), QStringLiteral("handbookPrevious"), tr("Previous change"));
    auto* picker = new ReviewChooser(bar);
    picker->setFixedHeight(std::max(28, picker->fontMetrics().height() + 6));
    picker->setObjectName(QStringLiteral("handbookChangePicker"));
    picker->setAccessibleName(tr("Jump to a change"));
    picker->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    picker->setMinimumContentsLength(6);
    picker->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    picker->view()->setMinimumWidth(std::clamp(width()-60, 180, 450));
    for (std::size_t i=0; i<changes.size(); ++i) {
        picker->addItem(QStringLiteral("%1 / %2   %3").arg(i+1).arg(changes.size()).arg(changes[i].path), changes[i].objectId);
        picker->setItemData(static_cast<int>(i), changes[i].path, Qt::ToolTipRole);
    }
    picker->setToolTip(change.path);
    picker->setCurrentIndex(static_cast<int>(index));
    controls->addWidget(picker,1);
    auto* next = addAction(QStringLiteral("›"), QStringLiteral("handbookNext"), tr("Next change"));
    auto* done = addAction(tr("Done"), QStringLiteral("handbookDone"), tr("Finish review"));
    const auto link = [this](QPushButton* button, const QString& target) {
        button->setEnabled(!target.isEmpty());
        connect(button, &QPushButton::clicked, this, [this, target, name=button->objectName()] {
            requestNavigation([this,target,name] { selectReview(target,name); });
        });
    };
    link(prev, index > 0 ? changes[index-1].objectId : QString{});
    link(next, index+1 < changes.size() ? changes[index+1].objectId : QString{});
    connect(picker, &QComboBox::activated, this, [this,picker,index](int selected) {
        const QString key = picker->itemData(selected).toString();
        picker->setCurrentIndex(static_cast<int>(index));
        requestNavigation([this,key] { selectReview(key,QStringLiteral("handbookChangePicker")); });
    });
    connect(done, &QPushButton::clicked, this, [this] { requestNavigation([this]{ finishReview(); }); });
    controls->addStretch();
    box->addLayout(controls);
    box->addStretch();
}

void RegisterHandbook::focusInReview(const QString& focus)
{
    QWidget* owner = fields_ && !reviewHost_->isVisibleTo(this) ? static_cast<QWidget*>(fields_) : reviewHost_;
    auto* bar = owner->findChild<QWidget*>(QStringLiteral("handbookReview"));
    if (!bar) return;
    auto* button = bar->findChild<QWidget*>(focus.isEmpty() ? QStringLiteral("handbookChangePicker") : focus);
    if (!button || !button->isEnabled()) button = bar->findChild<QWidget*>(QStringLiteral("handbookDone"));
    if (button) button->setFocus(Qt::OtherFocusReason);
    if (detail_ && detail_->isAncestorOf(bar)) {
        resizeDetail();
        const auto region = table_->visualRect(table_->model()->index(detailRow_,0));
        const int offset = bar->mapTo(detail_, QPoint{}).y();
        const int top = region.top() + offset;
        const int barHeight = std::max(bar->height(), bar->heightForWidth(bar->width()));
        const int bottom = top + barHeight;
        auto* scrollbar = table_->verticalScrollBar();
        if (offset + barHeight + table_->rowHeight(detailRow_-1) < table_->viewport()->height())
            table_->scrollToItem(table_->item(detailRow_-1,0),QAbstractItemView::PositionAtTop);
        else if (bottom > table_->viewport()->height()) scrollbar->setValue(scrollbar->value() + bottom - table_->viewport()->height() + 6);
        else if (top < 0) scrollbar->setValue(scrollbar->value() + top - 4);
    }
}

void RegisterHandbook::resizeContent()
{
    const int width = table_->viewport()->width();
    const bool strip = this->width() > 560 && blocks_->count() > 0 && blocks_->count() <= 6 &&
        width >= blockStrip_->sizeHint().width() + pages_->sizeHint().width() + scopeActions_->sizeHint().width() + 160;
    blockStrip_->setVisible(strip);
    blocks_->setVisible(!strip);
    selectors_->setSpacing(width < 410 ? 5 : 8);
    const bool stack = selectors_->sizeHint().width() + scopeActions_->sizeHint().width() + 18 > width;
    scopeLayout_->setDirection(stack ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
    scopeLayout_->setSpacing(stack ? 3 : 18);
    scope_->setFixedHeight(stack ? scopeLayout_->sizeHint().height() : std::max(42, scopeLayout_->sizeHint().height()));
    if (!base_->isHidden()) {
        const int inset = stack ? 14 : selectors_->sizeHint().width() + 32;
        sources_->setContentsMargins(std::clamp(inset, 0, std::max(0, width - 320)), 0, 0, 6);
    }
    const bool compact = width < 490;
    if (width > 0 && measuredWidth_ != width) {
        measuredWidth_ = width;
        const int offset = compact ? 63 : std::max(72, (width - 60) * 11 / 100 + 8);
        const int access = compact ? 58 : 66;
        const int name = compact ? width - offset - access : std::max(160, (width - 60) * 27 / 100 + 4);
        table_->setColumnHidden(2, compact);
        table_->setColumnWidth(0, name);
        table_->setColumnWidth(1, offset);
        if (!compact) table_->setColumnWidth(2, width - offset - access - name);
        table_->setColumnWidth(3, access);
        for (int row = 0; row < table_->rowCount(); ++row) {
            if (row == detailRow_) continue;
            const int height = RegisterRowDelegate::rowHeight(table_, row);
            if (table_->rowHeight(row) != height) table_->setRowHeight(row, height);
        }
    }
    if (detail_)
        detail_->layout()->setContentsMargins(compact ? 8 : nameInset, 11, compact ? 3 : 10, 10);
    if (reviewLayout_) {
        const int need = reviewLayout_->itemAt(0)->widget()->sizeHint().width()
                       + reviewLayout_->itemAt(1)->sizeHint().width() + 20;
        const int available = reviewHost_->isHidden() ? width - (compact ? 12 : 39) : width;
        reviewLayout_->setDirection(need > available ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
    }
    resizeDetail();
}

void RegisterHandbook::resizeDetail()
{
    if (!detail_ || detailRow_ < 0) return;
    const int width = std::max(1,table_->viewport()->width()-1);
    auto* layout = detail_->layout();
    if (fields_) {
        const auto margins = layout->contentsMargins();
        const auto inner = fields_->parentWidget()->layout()->contentsMargins();
        const int available = width - margins.left() - margins.right() - inner.left() - inner.right();
        auto* properties = detail_->findChild<QBoxLayout*>(QStringLiteral("registerPropertiesLayout"));
        if (properties)
            properties->setDirection(available < 530 ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
        fields_->prepareLayoutWidth(available);
    }
    layout->activate();
    const int measured = layout->totalHeightForWidth(width);
    const int height = measured >= 0 ? measured : layout->totalSizeHint().height();
    if (table_->rowHeight(detailRow_) != height + 3) table_->setRowHeight(detailRow_, height + 3);
}

bool RegisterHandbook::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == nameEditor_ && event->type() == QEvent::KeyPress) {
        const auto key = static_cast<QKeyEvent*>(event)->key();
        if (key == Qt::Key_Escape) {
            finishRename();
            return true;
        }
        if (key == Qt::Key_Return || key == Qt::Key_Enter) {
            // Committing returns focus to the table. Do not activate the row a second time.
            commitEditor();
            return true;
        }
    }
    if (watched == table_->viewport() &&
        (event->type() == QEvent::Resize || event->type() == QEvent::Show))
        resizeContent();
    if (watched == table_) {
        if (event->type() == QEvent::KeyPress) {
            table_->setProperty("keyboardActivation",true);
            const auto* key = static_cast<QKeyEvent*>(event);
            if (key->modifiers() == Qt::NoModifier && !hasActiveEditor()) {
                const bool inField = fields_ && !fields_->selectedField().isEmpty() &&
                    fields_->selectedField() == selectedObjectId();
                if (key->key() == Qt::Key_F2) {
                    if (inField) {
                        requestNavigation([this] { if (fields_) fields_->editDescription(); });
                    } else if (auto* item = table_->item(table_->currentRow(), 0)) {
                        const QString id = item->data(Qt::UserRole).toString();
                        locateObject(id);
                        renameObject(id);
                    }
                    return true;
                }
                if (key->key() == Qt::Key_Up || key->key() == Qt::Key_Down) {
                    const int step = key->key() == Qt::Key_Down ? 1 : -1;
                    if (inField) {
                        if (auto* row = fields_->requestAdjacentField(step)) {
                            const int y = row->mapTo(table_->viewport(), QPoint()).y();
                            if (y < 0 || y + row->height() > table_->viewport()->height())
                                restoreScroll(scrollPosition() + y - 12);
                            return true;
                        }
                    }
                    for (int row = table_->currentRow() + step; row >= 0 && row < table_->rowCount(); row += step) {
                        if (auto* item = table_->item(row, 0)) {
                            locateObject(item->data(Qt::UserRole).toString());
                            break;
                        }
                    }
                    return true;
                }
            }
        }
        else if (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::KeyRelease)
            table_->setProperty("keyboardActivation",false);
    }
    if ((watched == detail_ || watched == fields_) && event->type() == QEvent::LayoutRequest)
        QTimer::singleShot(0,this,[this]{ resizeDetail(); });
    return QWidget::eventFilter(watched,event);
}

void RegisterHandbook::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    const int margin = HandbookPalette::gutter(event->size().width());
    body_->setContentsMargins(margin, 0, margin, 0);
    resizeContent();
}
