#include "register_handbook.hpp"

#include "handbook_fields.hpp"
#include "handbook_palette.hpp"
#include "project_controller.hpp"
#include "regmap/core/model_tokens.hpp"
#include "workbench_controls.hpp"
#include "workbench_theme.hpp"
#include "ElaComboBox.h"

#include <QComboBox>
#include <QEvent>
#include <QHeaderView>
#include <QLabel>
#include <QPainter>
#include <QLayout>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QStyleOptionComboBox>
#include <QStyledItemDelegate>
#include <QTableWidget>
#include <QTimer>
#include <algorithm>
#include <limits>

namespace {
constexpr int disclosureX = 14;

class RegisterDetail final : public QWidget {
public:
    using QWidget::QWidget;
protected:
    void paintEvent(QPaintEvent* event) override
    {
        QWidget::paintEvent(event);
        QPainter painter(this);
        painter.setPen(QPen(HandbookPalette::current().muted, 1));
        const int y = 7 + fontMetrics().height() / 2;
        painter.drawPolyline(QPolygon{{disclosureX, 0}, {disclosureX, y}, {layout()->contentsMargins().left(), y}});
    }
};

class RegisterRowDelegate final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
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
        const bool context = expanded || item.state.testFlag(QStyle::State_Selected) || item.state.testFlag(QStyle::State_MouseOver);
        painter->fillRect(item.rect, context ? color.registerActive : color.registerBand);
        painter->setPen(color.rule);
        painter->drawLine(item.rect.bottomLeft(), item.rect.bottomRight());
        QRect textRect = item.rect.adjusted(6, 0, -6, 0);
        if (index.column() == 0) {
            const auto center = item.rect.topLeft() + QPoint(disclosureX, item.rect.height() / 2);
            painter->setRenderHint(QPainter::Antialiasing);
            painter->setPen(QPen(color.text, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            const QPolygon chevron = expanded ? QPolygon{{-4,-2}, {0,2}, {4,-2}}
                                              : QPolygon{{-2,-4}, {2,0}, {-2,4}};
            painter->drawPolyline(chevron.translated(center));

            auto typeFont = option.font;
            typeFont.setWeight(QFont::DemiBold);
            painter->setFont(typeFont);
            const QString type = QStringLiteral("REG");
            const QFontMetrics metrics(typeFont);
            const QRect badge(center.x() + 12, center.y() - (metrics.height() + 2) / 2,
                              metrics.horizontalAdvance(type) + 10, metrics.height() + 2);
            painter->setPen(color.muted);
            painter->setBrush(color.paper);
            painter->drawRoundedRect(badge, 2, 2);
            painter->setPen(color.text);
            painter->drawText(badge, Qt::AlignCenter, type);
            textRect.setLeft(badge.right() + 9);
            if (index.data(Qt::UserRole + 2).toBool()) {
                const QString changed = QObject::tr("Changed");
                const int width = metrics.horizontalAdvance(changed);
                if (textRect.width() > width + 45) {
                    painter->setPen(color.warm);
                    painter->drawText(textRect, Qt::AlignRight | Qt::AlignVCenter, changed);
                    textRect.setRight(textRect.right() - width - 8);
                }
            }
        }
        painter->setPen(index.column() == 1 || index.column() == 3 ? color.muted : color.text);
        painter->setFont(item.font);
        painter->drawText(textRect, Qt::AlignLeft | Qt::AlignVCenter,
                          QFontMetrics(item.font).elidedText(item.text, Qt::ElideRight, textRect.width()));
        if (item.state.testFlag(QStyle::State_HasFocus)) {
            painter->setPen(color.focus);
            painter->setBrush(Qt::NoBrush);
            painter->drawRect(item.rect.adjusted(1, 1, -2, -2));
        }
        painter->restore();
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
    body_->setContentsMargins(10, 6, 10, 6);
    body_->setSpacing(5);
    auto* heading = new QHBoxLayout;
    title_ = plainLabel(this);
    title_->setObjectName(QStringLiteral("handbookProject"));
    QFont headingFont = title_->font();
    headingFont.setBold(true);
    headingFont.setPointSizeF(headingFont.pointSizeF() + 1);
    title_->setFont(headingFont);
    title_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    heading->addWidget(title_, 1);
    changes_ = WorkbenchControls::pushButton({}, this);
    HandbookPalette::button(changes_, &HandbookPalette::Colors::paper, &HandbookPalette::Colors::warm);
    changes_->setObjectName(QStringLiteral("handbookChanges"));
    heading->addWidget(changes_);
    body_->addLayout(heading);

    auto* scope = new QHBoxLayout;
    pages_ = WorkbenchControls::comboBox(this);
    blocks_ = WorkbenchControls::comboBox(this);
    pages_->setObjectName(QStringLiteral("handbookPage"));
    blocks_->setObjectName(QStringLiteral("handbookBlock"));
    pages_->setAccessibleName(tr("Page"));
    blocks_->setAccessibleName(tr("Block"));
    for (auto* box : {pages_, blocks_}) {
        box->setSizeAdjustPolicy(QComboBox::AdjustToContents);
        box->setMinimumWidth(62);
        box->setMaximumWidth(220);
    }
    scope->addWidget(new QLabel(tr("Page"), this));
    scope->addWidget(pages_);
    scope->addSpacing(4);
    scope->addWidget(new QLabel(tr("Block"), this));
    blockStrip_ = new QWidget(this);
    blockButtons_ = new QHBoxLayout(blockStrip_);
    blockButtons_->setContentsMargins(0, 0, 0, 0);
    blockButtons_->setSpacing(3);
    scope->addWidget(blockStrip_);
    scope->addWidget(blocks_);
    scope->addStretch();
    base_ = WorkbenchControls::pushButton({}, this);
    HandbookPalette::button(base_);
    base_->setObjectName(QStringLiteral("handbookBlockBase"));
    base_->setCheckable(true);
    scope->addWidget(base_);
    body_->addLayout(scope);
    sources_ = plainLabel(this);
    sources_->setObjectName(QStringLiteral("handbookAddressSources"));
    sources_->setAlignment(Qt::AlignRight);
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
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Fixed);
    table_->horizontalHeader()->setStretchLastSection(false);
    table_->horizontalHeader()->setMinimumSectionSize(38);
    table_->verticalHeader()->hide();
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    table_->setShowGrid(false);
    table_->setWordWrap(false);
    table_->setFrameShape(QFrame::NoFrame);
    table_->setAlternatingRowColors(false);
    body_->addWidget(table_, 1);
    empty_ = plainLabel(this);
    body_->insertWidget(body_->indexOf(table_), empty_);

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
        "QWidget#handbookFieldGroup {background:%1; border:1px solid %5; border-left:2px solid %4;}"
        "QTableWidget#handbookRegisterList {background:%1; color:%2; border:0;}"
        "QTableWidget#handbookRegisterList QHeaderView::section {background:%3; color:%4;"
        "border:0; border-bottom:1px solid %5; padding:4px 6px; font-weight:500;}"
        "QLabel {color:%2; background:transparent;}"
        "QLabel#handbookFieldHeading,QLabel#handbookAddressSources,QLabel#handbookRegisterAddress {color:%4;}"
        "QWidget#handbookReview {background:%6;border:0;border-left:2px solid %7;}"
        "QLabel#handbookBaseline,QLabel#handbookFieldMark {color:%7;}"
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
bool RegisterHandbook::hasActiveEditor() const { return fields_ && fields_->editing(); }
bool RegisterHandbook::commitEditor() { return !fields_ || fields_->applyEditor(); }
void RegisterHandbook::requestNavigation(std::function<void()> next)
{
    if (fields_) fields_->requestNavigation(std::move(next));
    else if (next) next();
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
    if (!view_.explicitSelection.isEmpty() && !controller_->currentInspection().contains(view_.explicitSelection))
        view_.explicitSelection.clear();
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
    if (id == selectedObjectId() || page.isEmpty()) return;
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
        auto* button = WorkbenchControls::pushButton(str(b.name), blockStrip_);
        button->setObjectName(QStringLiteral("handbookBlockButton"));
        button->setProperty("blockId", id);
        button->setCheckable(true);
        button->setChecked(id == blockId());
        HandbookPalette::button(button, id == blockId() ? &HandbookPalette::Colors::bar : &HandbookPalette::Colors::paper);
        button->setToolTip(str(b.description));
        blockButtons_->addWidget(button);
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
    pages_->setEnabled(page);
    blocks_->setEnabled(block);
    base_->setVisible(block);
    base_->setChecked(pos.addressExpanded);
    if (block) {
        base_->setText(tr("Block base  %1  ▾").arg(address(page->baseAddress, block->baseAddress)));
        sources_->setText(tr("Page base  %1     Block offset  %2").arg(hex(page->baseAddress,8), hex(block->baseAddress,4)));
        sources_->setToolTip(str(block->description));
    }
    sources_->setVisible(block && pos.addressExpanded);
    title_->setText(ws ? str(ws->name) : tr("Register handbook"));
    const auto& changes = controller_->handbookChanges();
    changes_->setText(changes.size() == 1 ? tr("1 change") : tr("%1 changes").arg(changes.size()));
    changes_->setEnabled(!changes.empty());
    changes_->setToolTip(controller_->handbookBaselineLabel());
    const QString empty = !ws ? tr("Open or create a project") : !page ? tr("No pages") :
                          !block ? tr("No blocks on this page") : block->registers.empty() ? tr("No registers in this block") : QString{};
    empty_->setText(empty);
    empty_->setVisible(!empty.isEmpty());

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
    registerFont.setPointSizeF(registerFont.pointSizeF() + 2);
    registerFont.setWeight(QFont::Bold);
    const int registerHeight = std::max(42, QFontMetrics(registerFont).height() + 18);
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
        table_->setRowHeight(row, registerHeight);
        ++row;
        if (!open) continue;
        detailRow_ = row++;
        table_->setSpan(detailRow_, 0, 1, 4);
        detail_ = new RegisterDetail(table_);
        detail_->setObjectName(QStringLiteral("handbookRegisterDetail"));
        detail_->setAttribute(Qt::WA_StyledBackground);
        const QString groupName = tr("Fields of %1").arg(name);
        detail_->setAccessibleName(groupName);
        auto* detailLayout = new QVBoxLayout(detail_);
        detailLayout->setContentsMargins(52, 0, 8, 9);
        auto* group = new QWidget(detail_);
        group->setObjectName(QStringLiteral("handbookFieldGroup"));
        group->setAccessibleName(groupName);
        group->setAttribute(Qt::WA_StyledBackground);
        detailLayout->addWidget(group);
        auto* box = new QVBoxLayout(group);
        box->setContentsMargins(13, 7, 10, 5);
        box->setSpacing(4);
        box->setAlignment(Qt::AlignTop);
        auto* heading = new QHBoxLayout;
        heading->setSpacing(12);
        auto* fieldsTitle = plainLabel(group);
        fieldsTitle->setObjectName(QStringLiteral("handbookFieldsTitle"));
        fieldsTitle->setText(tr("Fields"));
        auto titleFont = fieldsTitle->font();
        titleFont.setWeight(QFont::Bold);
        fieldsTitle->setFont(titleFont);
        heading->addWidget(fieldsTitle);
        auto* valuesLabel = plainLabel(group);
        valuesLabel->setObjectName(QStringLiteral("handbookRegisterAddress"));
        valuesLabel->setWordWrap(true);
        valuesLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        const auto reset = r.resetValue ? str(r.resetValue->toHexString()) : QStringLiteral("—");
        valuesLabel->setText(tr("Address  %1       Reset  %2").arg(address(page->baseAddress, block->baseAddress, r.offset), reset));
        valuesLabel->setFont(WorkbenchTheme::monospaceFont());
        heading->addWidget(valuesLabel, 1);
        box->addLayout(heading);
        fields_ = new HandbookFields(*controller_, id, group);
        box->addWidget(fields_);
        fields_->selectField(pos.field);
        if (fields_->selectedField().isEmpty() && !r.fields.empty()) fields_->selectField(str(r.fields.front().id));
        pos.field = fields_->selectedField();
        fields_->setChangeMarks(fieldMarks);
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
    table_->setUpdatesEnabled(true);
    table_->verticalScrollBar()->setValue(scroll);
    announce();
}

void RegisterHandbook::renderReview(QWidget* bar, std::size_t index)
{
    const auto& changes = controller_->handbookChanges();
    const auto& change = changes.at(index);
    auto* box = new QGridLayout(bar);
    box->setContentsMargins(8, 5, 8, 6);
    box->setSpacing(4);
    bar->setAttribute(Qt::WA_StyledBackground);
    auto* delta = plainLabel(bar);
    delta->setObjectName(QStringLiteral("handbookDifference"));
    delta->setWordWrap(true);
    delta->setTextInteractionFlags(Qt::TextSelectableByMouse);
    delta->setText(change.differences.join('\n'));
    delta->setToolTip(change.path);
    box->addWidget(delta,0,0);
    box->setColumnStretch(0,1);

    auto* controls = new QHBoxLayout;
    const auto addAction = [&](const QString& text, const QString& name, const QString& accessible){
        auto* button = WorkbenchControls::pushButton(text, bar);
        HandbookPalette::button(button, &HandbookPalette::Colors::warmBackground, &HandbookPalette::Colors::warm);
        button->setObjectName(name);
        button->setAccessibleName(accessible);
        button->setToolTip(accessible);
        controls->addWidget(button);
        return button;
    };
    auto* prev = addAction(QStringLiteral("‹"), QStringLiteral("handbookPrevious"), tr("Previous change"));
    auto* picker = new ReviewChooser(bar);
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
    box->addLayout(controls,0,1,2,1);
    auto* baseline = plainLabel(bar);
    baseline->setObjectName(QStringLiteral("handbookBaseline"));
    const QString full = controller_->handbookBaselineLabel();
    const auto split = full.lastIndexOf(QStringLiteral(" · "));
    baseline->setText(tr("Compared with %1").arg(split >= 0 ? full.left(split + 3 + 19) : full));
    baseline->setToolTip(full);
    box->addWidget(baseline,1,0);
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
        const int bottom = top + bar->sizeHint().height();
        auto* scrollbar = table_->verticalScrollBar();
        if (offset + bar->sizeHint().height() + table_->rowHeight(detailRow_-1) < table_->viewport()->height())
            table_->scrollToItem(table_->item(detailRow_-1,0),QAbstractItemView::PositionAtTop);
        else if (bottom > table_->viewport()->height()) scrollbar->setValue(scrollbar->value() + bottom - table_->viewport()->height() + 6);
        else if (top < 0) scrollbar->setValue(scrollbar->value() + top - 4);
    }
}

void RegisterHandbook::resizeContent()
{
    const int width = table_->viewport()->width();
    const bool strip = this->width() > 560 && blocks_->count() > 0 && blocks_->count() <= 6 &&
        this->width() >= blockStrip_->sizeHint().width() + pages_->sizeHint().width() + base_->sizeHint().width() + 145;
    blockStrip_->setVisible(strip);
    blocks_->setVisible(!strip);
    const bool compact = width < 490;
    auto* header = table_->horizontalHeader();
    table_->setColumnHidden(2, compact);
    header->setSectionResizeMode(0,compact ? QHeaderView::Stretch : QHeaderView::Fixed);
    header->setSectionResizeMode(2,compact ? QHeaderView::Fixed : QHeaderView::Stretch);
    if (!compact) table_->setColumnWidth(0,std::clamp(width/3,130,340));
    table_->setColumnWidth(1,80);
    table_->setColumnWidth(3,64);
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
        fields_->prepareLayoutWidth(width - margins.left() - margins.right() - inner.left() - inner.right());
    }
    layout->activate();
    const int measured = layout->totalHeightForWidth(width);
    const int height = measured >= 0 ? measured : layout->totalSizeHint().height();
    if (table_->rowHeight(detailRow_) != height + 3) table_->setRowHeight(detailRow_, height + 3);
}

bool RegisterHandbook::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == table_->viewport() &&
        (event->type() == QEvent::Resize || event->type() == QEvent::Show))
        resizeContent();
    if (watched == table_) {
        if (event->type() == QEvent::KeyPress) table_->setProperty("keyboardActivation",true);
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
    resizeContent();
}
