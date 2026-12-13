#include "handbook_fields.hpp"

#include "field_reset.hpp"
#include "handbook_palette.hpp"
#include "project_controller.hpp"
#include "regmap/core/model_tokens.hpp"
#include "workbench_controls.hpp"
#include "workbench_theme.hpp"

#include <QAbstractButton>
#include <QCheckBox>
#include <QFontMetrics>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QResizeEvent>
#include <QShortcut>
#include <QVBoxLayout>
#include <algorithm>
#include <array>
#include <climits>

namespace {
QString rangeText(quint64 high, quint64 low)
{
    return high == low ? QString::number(low) : QStringLiteral("%1:%2").arg(high).arg(low);
}

QLabel* label(const QString& text, QWidget* parent)
{
    auto* result = new QLabel(parent);
    result->setTextFormat(Qt::PlainText);
    result->setText(text);
    result->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    return result;
}

class FieldPick final : public QAbstractButton {
public:
    explicit FieldPick(QWidget* parent) : QAbstractButton(parent)
    {
        setFocusPolicy(Qt::StrongFocus);
        setCursor(Qt::PointingHandCursor);
        auto nameFont = WorkbenchTheme::monospaceFont();
        nameFont.setWeight(QFont::DemiBold);
        nameFont.setPixelSize(13);
        setFont(nameFont);
        QSizePolicy policy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        policy.setHeightForWidth(true);
        setSizePolicy(policy);
    }
    QSize sizeHint() const override { return {fontMetrics().horizontalAdvance(text()) + 4, fontMetrics().height() + 8}; }
    int heightForWidth(int width) const override
    {
        return fontMetrics().boundingRect(0, 0, std::max(1, width - 2), INT_MAX,
                                         Qt::TextWrapAnywhere, text()).height() + 8;
    }
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        const auto& t = HandbookPalette::current();
        if (hasFocus() && testAttribute(Qt::WA_KeyboardFocusChange)) {
            p.setPen(t.focus);
            p.drawRect(rect().adjusted(0, 0, -1, -1));
        }
        p.setPen(t.text);
        const QRect area = rect().adjusted(0, 0, -2, 0);
        p.drawText(area, Qt::AlignLeft | Qt::AlignVCenter | Qt::TextWrapAnywhere, text());
    }
};

// Each segment occupies its actual interval in the register, including unassigned bits.
class BitSegment final : public QAbstractButton {
public:
    BitSegment(const QString& fieldId, QWidget* parent) : QAbstractButton(parent), id(fieldId)
    {
        setFocusPolicy(id.isEmpty() ? Qt::NoFocus : Qt::StrongFocus);
        if (!id.isEmpty()) setCursor(Qt::PointingHandCursor);
        setAttribute(Qt::WA_Hover);
        setProperty("fieldId", id);
        setObjectName(QStringLiteral("handbookBit"));
    }
    QString id;
    quint64 high{}, low{};
    void paintEvent(QPaintEvent*) override
    {
        const auto& t = HandbookPalette::current();
        QPainter p(this);
        const QRect area = rect().adjusted(0, 0, width() > 2 ? -1 : 0, 0);
        if (id.isEmpty()) {
            p.fillRect(area, t.bar);
            p.setClipRect(area);
            p.setPen(t.rule);
            for (int x = -height(); x < width(); x += 5)
                p.drawLine(x, height(), x + height() / 2, 0);
        } else {
            p.fillRect(area, isChecked() ? t.active : underMouse() ? t.hoverBit : t.bit);
            if (isChecked()) p.fillRect(area.adjusted(0, height()-3, 0, 0), t.text);
        }
        if (hasFocus() && testAttribute(Qt::WA_KeyboardFocusChange)) {
            p.setPen(QPen(isChecked() ? t.onActive : t.focus, 2));
            p.drawRect(area.adjusted(2, 2, -3, -3));
        }
    }
    void nextCheckState() override {} // The navigation guard decides when selection changes.
};

class BitRuler final : public QWidget {
public:
    BitRuler(const regmap::Register& reg, HandbookFields* owner) : QWidget(owner), widthBits_(reg.width)
    {
        setFixedHeight(22);
        setMinimumWidth(0);
        std::array<const regmap::Field*, 32> owners{};
        if (!widthBits_ || widthBits_ > owners.size()) return;
        const auto mapFields = [&](auto&& self, const std::vector<regmap::Field>& fields,
                                   quint64 base, quint64 containerWidth) -> void {
            for (const auto& field : fields) {
                if (field.msb < field.lsb || field.msb >= containerWidth) continue;
                for (auto bit = base + field.lsb; bit <= base + field.msb; ++bit)
                    owners[bit] = &field;
                self(self, field.members, base + field.lsb, field.width());
            }
        };
        mapFields(mapFields, reg.fields, 0, widthBits_);
        const auto segment = [&](const regmap::Field* field, quint64 low, quint64 high) {
            auto* b = new BitSegment(field ? QString::fromStdString(field->id) : QString{}, this);
            b->low = low;
            b->high = high;
            b->setCheckable(field != nullptr);
            const QString title = (field ? QString::fromStdString(field->name) : tr("Reserved"))
                                  + QStringLiteral(" [%1]").arg(rangeText(high, low));
            b->setAccessibleName(title);
            b->setToolTip(title);
            segments_.append(b);
            if (field) connect(b, &QAbstractButton::clicked, owner, [owner, b] { emit owner->fieldRequested(b->id); });
        };
        for (quint64 low = 0; low < widthBits_;) {
            auto high = low;
            while (high + 1 < widthBits_ && owners[high+1] == owners[low]) ++high;
            segment(owners[low], low, high);
            low = high+1;
        }
    }
    void select(const QString& id, quint64 low, quint64 high)
    {
        for (auto* b : segments_)
            b->setChecked(!id.isEmpty() && !b->id.isEmpty() && b->low >= low && b->high <= high);
    }
    void resizeEvent(QResizeEvent*) override
    {
        const auto pixels = static_cast<quint64>(width());
        for (auto* b : segments_) {
            const auto left = (widthBits_ - 1 - b->high) * pixels / widthBits_;
            const auto right = (widthBits_ - b->low) * pixels / widthBits_;
            b->setGeometry(static_cast<int>(left), 0, static_cast<int>(right - left), height());
        }
    }
private:
    quint64 widthBits_;
    QList<BitSegment*> segments_;
};
} // namespace

class HandbookFields::Row final : public QWidget {
public:
    explicit Row(HandbookFields* parent) : QWidget(parent), grid(new QGridLayout(this))
    {
        grid->setContentsMargins(7, 3, 7, 3);
        grid->setHorizontalSpacing(8);
        grid->setVerticalSpacing(4);
        setAttribute(Qt::WA_Hover);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
    }
    void position(int width)
    {
        const bool compact = width < 620;
        const bool tight = width < 400;
        grid->setContentsMargins(tight ? 5 : 7, 3, tight ? 5 : 7, 3);
        grid->setHorizontalSpacing(tight ? 4 : 8);
        grid->setColumnMinimumWidth(0, compact ? 70 : width * 24 / 100 - 8);
        grid->setColumnStretch(0, compact ? 1 : 0);
        grid->setColumnMinimumWidth(1, std::max(bitsWidth, tight ? 32 : 38));
        grid->setColumnMinimumWidth(2, tight ? 44 : 50);
        grid->setColumnMinimumWidth(3, std::max(resetWidth, tight ? 43 : 57));
        grid->setColumnStretch(4, compact ? 0 : 1);
        if (pick) {
            int available = grid->columnMinimumWidth(0);
            if (compact) {
                available = width - grid->contentsMargins().left() - grid->contentsMargins().right();
                for (int i = 1; i <= 3; ++i)
                    available -= grid->columnMinimumWidth(i) + grid->horizontalSpacing();
            }
            const int need = pick->sizeHint().width() + identity->contentsMargins().left()
                           + tools->sizeHint().width() + identity->spacing();
            identity->setDirection(need > available ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
        }
        if (inlineEditor) positionActions(width);
        if (compact != compact_ || !positioned_) {
            grid->removeWidget(meaning);
            if (compact && pick) grid->addWidget(meaning, 1, 0, 1, 4);
            else grid->addWidget(meaning, 0, 4);
            meaning->setVisible((pick || !compact) && !inlineEditor);
            if (inlineEditor) placeEditor(compact);
            compact_ = compact;
            positioned_ = true;
        }
    }
    void positionActions(int width)
    {
        const auto outer = grid->contentsMargins();
        const auto inner = inlineEditor->layout()->contentsMargins();
        int available = width - outer.left() - outer.right() - inner.left() - inner.right();
        if (width >= 620)
            for (int i = 0; i < 3; ++i)
                available -= grid->columnMinimumWidth(i) + grid->horizontalSpacing();
        int needed = 0;
        for (int i = 0; i < actions->count(); ++i)
            needed += actions->itemAt(i)->sizeHint().width() + actions->spacing();
        actions->setDirection(needed > available ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
    }
    void placeEditor(bool compact)
    {
        grid->removeWidget(inlineEditor);
        resetCaption->setVisible(compact);
        descriptionCaption->setVisible(compact);
        if (compact) grid->addWidget(inlineEditor, 1, 0, 1, 4);
        else grid->addWidget(inlineEditor, 0, 3, 1, 2);
    }
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        const auto& t = HandbookPalette::current();
        p.fillRect(rect(), pick && underMouse() ? t.bar : t.paper);
        if (selected) {
            p.fillRect(rect(), t.fieldSelection);
            p.fillRect(0, 0, 2, height(), t.active);
        }
        p.setPen(t.rule);
        p.drawLine(0, height()-1, width(), height()-1);
    }
    void mouseReleaseEvent(QMouseEvent* event) override
    {
        if (pick && event->button() == Qt::LeftButton)
            emit static_cast<HandbookFields*>(parentWidget())->fieldRequested(id);
        QWidget::mouseReleaseEvent(event);
    }
    QGridLayout* grid;
    int bitsWidth{}, resetWidth{};
    QBoxLayout *identity{}, *actions{};
    QHBoxLayout* tools{};
    FieldPick* pick{};
    QPushButton* edit{};
    QLabel* mark{};
    QLabel* meaning{};
    QLabel* reset{};
    QLabel* resetCaption{};
    QLabel* descriptionCaption{};
    QWidget* inlineEditor{};
    QString id;
    quint64 lsb{}, msb{};
    bool selected{};
private:
    bool compact_{}, positioned_{};
};

HandbookFields::HandbookFields(ProjectController& controller, const QString& registerId, QWidget* parent)
    : QWidget(parent), controller_(controller), registerId_(registerId), layout_(new QVBoxLayout(this))
{
    setObjectName(QStringLiteral("handbookFields"));
    layout_->setContentsMargins(0, 0, 0, 0);
    layout_->setSpacing(0);
    layout_->setAlignment(Qt::AlignTop);
    const auto* workspace = controller_.workspace();
    const auto* reg = workspace ? regmap::findRegister(*workspace, registerId.toStdString()) : nullptr;
    if (!reg) return;

    auto* bitLine = new QHBoxLayout;
    bitLine->setContentsMargins(0, 0, 0, 5);
    bitLine->setSpacing(5);
    bitLine->addWidget(new QLabel(QString::number(reg->width ? reg->width - 1 : 0), this));
    ruler_ = new BitRuler(*reg, this);
    bitLine->addWidget(ruler_, 1);
    bitLine->addWidget(new QLabel(QStringLiteral("0"), this));
    layout_->addLayout(bitLine);

    if (reg->fields.empty()) {
        layout_->addWidget(label(tr("No fields defined"), this));
        return;
    }
    heading_ = new Row(this);
    heading_->setMinimumHeight(28);
    const QStringList titles{tr("Field"), tr("Bits"), tr("Access"), tr("Reset"), tr("Description")};
    for (int i = 0; i < titles.size(); ++i) {
        auto* title = label(titles[i], heading_);
        title->setObjectName(QStringLiteral("handbookFieldHeading"));
        heading_->grid->addWidget(title, 0, i);
        if (i == 4) heading_->meaning = title;
    }
    layout_->addWidget(heading_);
    const auto add = [&](auto&& self, const std::vector<regmap::Field>& fields, quint64 parentLsb,
                         const QString& parentName, int depth) -> void {
        for (const auto& field : fields) {
            auto* row = new Row(this);
            row->setMinimumHeight(30);
            row->lsb = parentLsb + field.lsb;
            row->msb = parentLsb + field.msb;
            row->id = QString::fromStdString(field.id);
            row->setProperty("fieldId", row->id);
            row->setObjectName(QStringLiteral("handbookFieldRow"));
            auto* identity = row->identity = new QBoxLayout(QBoxLayout::LeftToRight);
            identity->setContentsMargins(std::min(depth, 4)*9, 0, 0, 0);
            identity->setSpacing(3);
            row->pick = new FieldPick(row);
            const QString name = QString::fromStdString(field.name);
            const QString path = parentName + QStringLiteral(" / ") + name;
            row->pick->setText(name);
            row->pick->setMaximumWidth(row->pick->sizeHint().width());
            row->pick->setObjectName(QStringLiteral("handbookFieldPick"));
            row->pick->setProperty("fieldId", row->id);
            row->pick->setToolTip(path);
            row->pick->setAccessibleName(path);
            identity->addWidget(row->pick, 1);
            auto* tools = row->tools = new QHBoxLayout;
            tools->setSpacing(3);
            row->mark = new QLabel(row);
            row->mark->setObjectName(QStringLiteral("handbookFieldMark"));
            row->mark->hide();
            tools->addWidget(row->mark);
            row->edit = new HandbookPalette::TextButton(tr("Edit"), HandbookPalette::TextButton::Link, row);
            row->edit->setObjectName(QStringLiteral("handbookEdit"));
            row->edit->setAccessibleName(tr("Edit %1").arg(path));
            row->edit->hide();
            tools->addWidget(row->edit);
            tools->addStretch();
            identity->addLayout(tools);
            row->grid->addLayout(identity, 0, 0);
            auto* bits = label(rangeText(row->msb, row->lsb), row);
            auto* access = label(QString::fromStdString(std::string(regmap::toString(field.softwareAccess))).toUpper(), row);
            row->reset = label(QStringLiteral("—"), row);
            for (auto* value : {bits, access, row->reset})
                value->setFont(WorkbenchTheme::monospaceFont());
            if (reg->resetValue && reg->width <= 32 && row->msb < reg->width && field.msb >= field.lsb)
                row->reset->setText(QString::fromStdString(reg->resetValue->slice(row->lsb, field.width()).toHexString()));
            row->reset->setToolTip(row->reset->text());
            row->reset->setWordWrap(true);
            heading_->bitsWidth = std::max(heading_->bitsWidth, bits->fontMetrics().horizontalAdvance(bits->text()) + 1);
            heading_->resetWidth = std::max(heading_->resetWidth, row->reset->fontMetrics().horizontalAdvance(row->reset->text()) + 1);
            row->grid->addWidget(bits, 0, 1);
            row->grid->addWidget(access, 0, 2);
            row->grid->addWidget(row->reset, 0, 3);
            row->meaning = label(QString::fromStdString(field.description), row);
            row->meaning->setWordWrap(true);
            layout_->addWidget(row);
            rows_.insert(row->id, row);
            connect(row->pick, &QAbstractButton::clicked, this, [this, row] { emit fieldRequested(row->id); });
            row->setContextMenuPolicy(Qt::CustomContextMenu);
            connect(row, &QWidget::customContextMenuRequested, this, [this, row](const QPoint& pos) {
                emit menuRequested(row->id, row->mapToGlobal(pos));
            });
            connect(row->edit, &QPushButton::clicked, this, &HandbookFields::beginEdit);
            self(self, field.members, row->lsb, path, depth + 1);
        }
    };
    const auto& inspection = controller_.currentInspection();
    const auto location = inspection.constFind(registerId);
    add(add, reg->fields, 0, location == inspection.cend() ? QString::fromStdString(reg->name) : location->path, 0);
    for (auto* row : rows_) {
        row->bitsWidth = heading_->bitsWidth;
        row->resetWidth = heading_->resetWidth;
    }
    prepareLayoutWidth(width());
}

QLineEdit* HandbookFields::nameEditor(const QString& fieldId)
{
    auto* row = rows_.value(fieldId);
    if (!row || editing()) return nullptr;
    auto* edit = new QLineEdit(row->pick->text(), row);
    edit->setAccessibleName(tr("Field name"));
    edit->setMinimumWidth(1);
    row->pick->hide();
    row->edit->hide();
    row->identity->insertWidget(0, edit, 1);
    return edit;
}

void HandbookFields::selectField(const QString& fieldId)
{
    if (editing() && fieldId != selected_) return;
    for (auto* row : rows_) {
        row->selected = row->id == fieldId;
        row->edit->setVisible(row->selected && !editing());
        if (preparedWidth_ > 0) row->position(preparedWidth_);
        row->update();
    }
    selected_ = rows_.contains(fieldId) ? fieldId : QString{};
    if (!ruler_) return;
    auto* row = rows_.value(selected_);
    static_cast<BitRuler*>(ruler_)->select(selected_, row ? row->lsb : 0, row ? row->msb : 0);
}

QWidget* HandbookFields::requestAdjacentField(int step)
{
    const auto* row = rows_.value(selected_);
    if (!row) return nullptr;
    // The vertical layout follows document order, including nested fields.
    const int index = layout_->indexOf(row) + step;
    if (index < 0 || index >= layout_->count()) return nullptr;
    auto* next = dynamic_cast<Row*>(layout_->itemAt(index)->widget());
    if (!next || next == heading_) return nullptr;
    const QPointer<QWidget> target(next);
    emit fieldRequested(next->id);
    return target;
}

void HandbookFields::editDescription()
{
    beginEdit();
    if (description_) {
        description_->setFocus(Qt::ShortcutFocusReason);
        description_->selectAll();
    }
}

void HandbookFields::setChangeMarks(const QHash<QString, QString>& marks)
{
    for (auto* row : rows_) {
        const auto mark = marks.value(row->id);
        row->mark->setText(mark);
        row->mark->setVisible(!mark.isEmpty());
        if (preparedWidth_ > 0) row->position(preparedWidth_);
    }
}

void HandbookFields::setReviewWidget(const QString& fieldId, QWidget* widget)
{
    if (review_) {
        layout_->removeWidget(review_);
        review_->hide();
        if (review_ != widget) review_->setParent(nullptr);
    }
    review_ = widget;
    if (!widget) return;
    auto* row = rows_.value(fieldId);
    layout_->insertWidget(row ? layout_->indexOf(row) + 1 : layout_->count(), widget);
    widget->show();
}

void HandbookFields::prepareLayoutWidth(int width)
{
    const auto margins = layout_->contentsMargins();
    const int rowWidth = std::max(1, width - margins.left() - margins.right());
    if (preparedWidth_ == rowWidth) return;
    preparedWidth_ = rowWidth;
    if (heading_) heading_->position(rowWidth);
    for (auto* row : rows_) row->position(rowWidth);
    layout_->invalidate();
    updateGeometry();
}

void HandbookFields::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    prepareLayoutWidth(event->size().width());
}

void HandbookFields::beginEdit()
{
    auto* row = rows_.value(selected_);
    if (editing() || !row || !controller_.workspace()) return;
    const auto* reg = regmap::findRegister(*controller_.workspace(), registerId_.toStdString());
    if (!reg) return;
    const auto* field = regmap::findField(*controller_.workspace(), selected_.toStdString());
    if (!field) return;
    editRevision_ = controller_.modelRevision();
    originalDescription_ = QString::fromStdString(field->description);
    const bool fits = reg->width <= 32 && row->msb >= row->lsb && row->msb < reg->width;
    originalReset_ = reg->resetValue && fits
        ? QString::fromStdString(reg->resetValue->slice(row->lsb, field->width()).toHexString()) : QString{};
    editor_ = new QWidget(row);
    editor_->setObjectName(QStringLiteral("handbookEditor"));
    row->inlineEditor = editor_;
    auto* box = new QGridLayout(editor_);
    box->setContentsMargins(3, 3, 3, 6);
    box->setColumnStretch(1, 1);
    reset_ = WorkbenchControls::lineEdit(editor_);
    reset_->setObjectName(QStringLiteral("handbookReset"));
    reset_->setAccessibleName(tr("Reset value"));
    reset_->setText(originalReset_);
    reset_->setMaximumWidth(75);
    reset_->setPlaceholderText(tr("Reset"));
    reset_->setEnabled(fits);
    description_ = new QPlainTextEdit(editor_);
    description_->setObjectName(QStringLiteral("handbookDescription"));
    description_->setAccessibleName(tr("Description"));
    description_->setTabChangesFocus(true);
    description_->setPlaceholderText(tr("Description"));
    description_->setFixedHeight(std::max(45, 2*description_->fontMetrics().lineSpacing()+10));
    description_->setPlainText(originalDescription_);
    initialEditorText_ = description_->document()->toRawText();
    row->resetCaption = label(tr("Reset"), editor_);
    row->descriptionCaption = label(tr("Description"), editor_);
    row->resetCaption->setObjectName(QStringLiteral("handbookFieldHeading"));
    row->descriptionCaption->setObjectName(QStringLiteral("handbookFieldHeading"));
    row->resetCaption->setBuddy(reset_);
    row->descriptionCaption->setBuddy(description_);
    box->addWidget(row->resetCaption, 0, 0);
    box->addWidget(row->descriptionCaption, 0, 1);
    box->addWidget(reset_, 1, 0, Qt::AlignTop);
    box->addWidget(description_, 1, 1);
    if (!reg->resetValue && fits && field->width() != reg->width) {
        initializeReset_ = WorkbenchControls::checkBox(tr("Set remaining register reset bits to zero"), editor_);
        initializeReset_->setObjectName(QStringLiteral("handbookInitializeReset"));
        initializeReset_->hide();
        box->addWidget(initializeReset_, 2, 0, 1, 2);
    }
    error_ = label({}, editor_);
    error_->setWordWrap(true);
    error_->setObjectName(QStringLiteral("handbookFieldError"));
    error_->setStyleSheet(QStringLiteral("color:%1").arg(WorkbenchTheme::currentTokens().error.name()));
    error_->hide();
    box->addWidget(error_, 3, 0, 1, 2);
    auto* actions = row->actions = new QBoxLayout(QBoxLayout::LeftToRight);
    apply_ = WorkbenchControls::pushButton(tr("Apply"), editor_);
    cancel_ = WorkbenchControls::pushButton(tr("Cancel"), editor_);
    stay_ = WorkbenchControls::pushButton(tr("Keep editing"), editor_);
    HandbookPalette::button(apply_, &HandbookPalette::Colors::active, &HandbookPalette::Colors::onActive);
    HandbookPalette::button(cancel_);
    HandbookPalette::button(stay_);
    apply_->setObjectName(QStringLiteral("handbookApply"));
    cancel_->setObjectName(QStringLiteral("handbookCancel"));
    stay_->setObjectName(QStringLiteral("handbookKeepEditing"));
    stay_->hide();
    actions->addWidget(apply_);
    actions->addWidget(cancel_);
    actions->addWidget(stay_);
    actions->addStretch();
    box->addLayout(actions, 4, 0, 1, 2);
    row->reset->hide();
    row->meaning->hide();
    row->edit->hide();
    row->placeEditor(preparedWidth_ < 620);
    editor_->show();
    row->position(preparedWidth_);
    connect(apply_, &QPushButton::clicked, this, [this] { resolveNavigation(true); });
    connect(cancel_, &QPushButton::clicked, this, [this] { resolveNavigation(false); });
    auto* applyKeys = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Return), editor_);
    applyKeys->setContext(Qt::WidgetWithChildrenShortcut);
    connect(applyKeys, &QShortcut::activated, apply_, &QPushButton::click);
    apply_->setToolTip(tr("Apply (Ctrl+Enter)"));
    connect(stay_, &QPushButton::clicked, this, [this] {
        clearPending();
        (reset_->isEnabled() ? static_cast<QWidget*>(reset_) : static_cast<QWidget*>(description_))->setFocus();
    });
    const auto changed = [this] {
        error_->hide();
        if (initializeReset_) initializeReset_->setVisible(!reset_->text().trimmed().isEmpty());
    };
    connect(reset_, &QLineEdit::textChanged, this, changed);
    connect(description_, &QPlainTextEdit::textChanged, this, changed);
    if (reset_->isEnabled()) { reset_->setFocus(); reset_->selectAll(); }
    else description_->setFocus();
    emit editorStateChanged();
}

void HandbookFields::clearPending()
{
    pending_ = {};
    if (!editing()) return;
    apply_->setText(tr("Apply"));
    cancel_->setText(tr("Cancel"));
    stay_->hide();
    rows_.value(selected_)->positionActions(preparedWidth_);
}

QString HandbookFields::editedDescription() const
{
    // QTextDocument normalizes line breaks, and toPlainText also folds non-breaking spaces.
    auto text = description_->document()->toRawText();
    if (text == initialEditorText_) return originalDescription_;
    return text.replace(QChar::ParagraphSeparator, QLatin1Char('\n'));
}

void HandbookFields::requestNavigation(std::function<void()> continuation)
{
    if (!continuation) return;
    if (editing() && (reset_->text() != originalReset_ ||
                      editedDescription() != originalDescription_)) {
        pending_ = std::move(continuation);
        apply_->setText(tr("Apply && continue"));
        cancel_->setText(tr("Discard && continue"));
        stay_->show();
        rows_.value(selected_)->positionActions(preparedWidth_);
        apply_->setFocus();
        return;
    }
    cancelEditor();
    continuation();
}

void HandbookFields::resolveNavigation(bool apply)
{
    // Keep the destination through a validation failure. The next valid click consumes it.
    const auto resume = pending_;
    if (apply) {
        if (!applyEditor()) return;
    } else {
        cancelEditor();
    }
    if (resume) resume();
}

void HandbookFields::cancelEditor()
{
    if (!editing()) return;
    auto* row = rows_.value(selected_);
    clearPending();
    editor_->hide();
    row->grid->removeWidget(editor_);
    editor_->deleteLater();
    row->inlineEditor = editor_ = nullptr;
    row->resetCaption = row->descriptionCaption = nullptr;
    reset_ = nullptr;
    description_ = nullptr;
    initializeReset_ = nullptr;
    row->reset->show();
    row->meaning->show();
    row->edit->show();
    row->edit->setFocus();
    emit editorStateChanged();
}

bool HandbookFields::applyEditor()
{
    if (!editing()) return true;
    const auto fail = [this](const QString& message) {
        error_->setText(message);
        error_->show();
        if (reset_->isEnabled()) reset_->setFocus();
        return false;
    };
    if (!controller_.workspace() || editRevision_ != controller_.modelRevision())
        return fail(tr("The project changed during this edit. Discard the edit and reopen the field."));
    const auto* ws = controller_.workspace();
    const auto* reg = regmap::findRegister(*ws, registerId_.toStdString());
    auto* row = rows_.value(selected_);
    if (!reg || !row) return fail(tr("This field is no longer present."));
    const auto text = reset_->text().trimmed();
    const auto description = editedDescription();
    auto nextReset = reg->resetValue;
    if (text != originalReset_) {
        const bool fullWidth = row->lsb == 0 && row->msb+1 == reg->width;
        if (text.isEmpty()) {
            if (!fullWidth) return fail(tr("A partial field cannot clear the containing register's reset value."));
            nextReset.reset();
        } else {
            const auto parsed = regmap::UnsignedValue::parse(text.toStdString());
            if (!parsed || row->msb < row->lsb || row->msb >= reg->width ||
                !parsed->fitsInBits(row->msb - row->lsb + 1))
                return fail(tr("Enter an unsigned reset value that fits bits [%1].").arg(rangeText(row->msb, row->lsb)));
            if (initializeReset_ && !initializeReset_->isChecked())
                return fail(tr("The register has no reset value. Confirm how to initialize its remaining bits."));
            nextReset = reg->resetValue.value_or(regmap::UnsignedValue{}).replacingSlice(
                row->lsb, row->msb - row->lsb + 1, *parsed);
        }
    }
    if (nextReset == reg->resetValue && originalDescription_ == description) {
        cancelEditor();
        return true;
    }
    const auto registerKey = registerId_.toStdString();
    const auto fieldKey = selected_.toStdString();
    const auto registerWidth = reg->width;
    auto candidate = controller_.prepareEdit([&](regmap::Workspace& target) {
        auto* owner = regmap::findRegister(target, registerKey);
        auto* field = regmap::findField(target, fieldKey);
        if (!owner || !field) return;
        if (owner->resetValue != nextReset) {
            owner->resetValue = nextReset;
            regmap::ui::refreshRegisterFieldResets(*owner);
        }
        field->description = description.toStdString();
    });
    if (!candidate) return fail(tr("The project changed. Reopen the field and retry."));
    const auto& existing = controller_.modelDiagnostics();
    for (const auto& d : candidate->diagnostics()) {
        if (d.severity == regmap::DiagnosticSeverity::error &&
            std::ranges::find(existing, d) == existing.end())
            return fail(QString::fromStdString(d.code + " " + d.message));
    }
    if (!controller_.commitPreparedEdit(tr("Edit field %1").arg(row->pick->text()), std::move(*candidate)))
        return fail(tr("Could not apply the field edit to the current revision."));
    row->meaning->setText(description);
    for (auto* sibling : rows_) {
        if (nextReset && registerWidth <= 32 && sibling->msb >= sibling->lsb && sibling->msb < registerWidth) {
            sibling->reset->setText(QString::fromStdString(nextReset->slice(sibling->lsb, sibling->msb-sibling->lsb+1).toHexString()));
        } else sibling->reset->setText(QStringLiteral("—"));
        sibling->reset->setToolTip(sibling->reset->text());
    }
    cancelEditor();
    return true;
}
