#include "workspace_header.hpp"
#include "workbench_theme.hpp"

#include <QEvent>
#include <QHBoxLayout>
#include <QIconEngine>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <algorithm>

namespace {
class WorkspaceIconEngine final : public QIconEngine {
public:
    explicit WorkspaceIconEngine(WorkspaceGlyph glyph) : glyph_(glyph) {}
    QIconEngine* clone() const override { return new WorkspaceIconEngine(glyph_); }
    QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State state) override
    {
        QPixmap result(size);
        result.fill(Qt::transparent);
        QPainter painter(&result);
        paint(&painter, result.rect(), mode, state);
        return result;
    }
    void paint(QPainter* painter, const QRect& rect, QIcon::Mode mode, QIcon::State) override
    {
        const auto& colors = WorkbenchTheme::currentTokens();
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        painter->translate(rect.center() + QPointF(0.5, 0.5));
        const qreal scale = qMin(rect.width(), rect.height()) / 20.0;
        painter->scale(scale, scale);
        painter->translate(-10, -10);
        painter->setPen(QPen(mode == QIcon::Disabled ? colors.mutedText : colors.text,
                             1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter->setBrush(Qt::NoBrush);
        QPainterPath outline;
        switch (glyph_) {
        case WorkspaceGlyph::folder:
            outline.moveTo(2, 16); outline.lineTo(2, 5); outline.quadTo(2, 3.5, 3.5, 3.5);
            outline.lineTo(8, 3.5); outline.lineTo(10, 6); outline.lineTo(16.5, 6);
            outline.lineTo(16.5, 8); outline.moveTo(2, 16); outline.lineTo(4.5, 8);
            outline.lineTo(18.5, 8); outline.lineTo(16, 16); outline.closeSubpath();
            break;
        case WorkspaceGlyph::page:
        case WorkspaceGlyph::newProject:
            outline.moveTo(4.5, 2); outline.lineTo(11.5, 2); outline.lineTo(16, 6.5);
            outline.lineTo(16, 18); outline.lineTo(4.5, 18); outline.closeSubpath();
            outline.moveTo(11.5, 2); outline.lineTo(11.5, 6.5); outline.lineTo(16, 6.5);
            if (glyph_ == WorkspaceGlyph::newProject) {
                outline.moveTo(7.5, 12); outline.lineTo(13, 12);
                outline.moveTo(10.25, 9.25); outline.lineTo(10.25, 14.75);
            }
            break;
        case WorkspaceGlyph::block:
            outline.addRoundedRect(QRectF(4.5, 4.5, 11, 11), 1.5, 1.5);
            for (int pin : {7, 10, 13}) {
                outline.moveTo(pin, 2); outline.lineTo(pin, 4.5);
                outline.moveTo(pin, 15.5); outline.lineTo(pin, 18);
                outline.moveTo(2, pin); outline.lineTo(4.5, pin);
                outline.moveTo(15.5, pin); outline.lineTo(18, pin);
            }
            break;
        case WorkspaceGlyph::search:
            outline.addEllipse(QRectF(2.5, 2.5, 10.5, 10.5));
            outline.moveTo(11.5, 11.5); outline.lineTo(17, 17);
            break;
        case WorkspaceGlyph::undo:
        case WorkspaceGlyph::redo:
            if (glyph_ == WorkspaceGlyph::redo) {
                painter->translate(20, 0);
                painter->scale(-1, 1);
            }
            outline.moveTo(7.5, 3.5); outline.lineTo(3, 8); outline.lineTo(7.5, 12.5);
            outline.moveTo(3, 8); outline.lineTo(11, 8); outline.cubicTo(16, 8, 17, 11, 17, 16);
            break;
        case WorkspaceGlyph::sun:
            outline.addEllipse(QRectF(6, 6, 8, 8));
            for (int angle = 0; angle < 360; angle += 45) {
                painter->save();
                painter->translate(10, 10);
                painter->rotate(angle);
                painter->drawLine(QPointF(0, -6), QPointF(0, -8.5));
                painter->restore();
            }
            break;
        case WorkspaceGlyph::moon:
            outline.moveTo(12, 2.5);
            outline.cubicTo(1, 3, 1.5, 17, 11, 17.5);
            outline.quadTo(15.5, 17.5, 18, 13);
            outline.cubicTo(10.5, 15, 7.5, 7, 12, 2.5);
            break;
        }
        painter->drawPath(outline);
        painter->restore();
    }
private:
    WorkspaceGlyph glyph_;
};
}

QIcon workspaceIcon(WorkspaceGlyph glyph)
{
    return QIcon(new WorkspaceIconEngine(glyph));
}

WorkspaceHeader::WorkspaceHeader(QWidget* tools, QWidget* search, QWidget* theme, QWidget* parent)
    : QWidget(parent), leading_(new QWidget(this)), search_(search), theme_(theme), document_(new QLabel(this))
{
    setObjectName(QStringLiteral("workspaceHeader"));
    auto* row = new QHBoxLayout(leading_);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(8);
    auto* icon = new QLabel(leading_);
    const auto updateIcon = [icon](const QIcon& image) {
        icon->setPixmap(image.pixmap(QSize(20, 20), icon->devicePixelRatioF()));
        icon->setVisible(!image.isNull());
    };
    updateIcon(parent->windowIcon());
    connect(parent, &QWidget::windowIconChanged, this, updateIcon);
    row->addWidget(icon);
    auto* name = new QLabel(QStringLiteral("Csrio"), leading_);
    name->setObjectName(QStringLiteral("workspaceBrand"));
    row->addWidget(name);
    row->addSpacing(6);
    row->addWidget(tools);
    search_->setParent(this);
    theme_->setParent(this);
    document_->setObjectName(QStringLiteral("workspaceDocument"));
    document_->setTextFormat(Qt::PlainText);
    document_->setAlignment(Qt::AlignCenter);
    document_->hide();
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

QSize WorkspaceHeader::sizeHint() const
{
    return {640, qMax(42, qMax(leading_->sizeHint().height(), search_->sizeHint().height()) + 8)};
}

void WorkspaceHeader::setDocument(const QString& name, const QString& path, bool modified)
{
    if (filename_ == name && modified_ == modified && document_->toolTip() == path) return;
    filename_ = name;
    modified_ = modified;
    document_->setToolTip(path);
    document_->setAccessibleName(filename_ + (modified ? QStringLiteral(" *") : QString{}));
    arrange();
}

bool WorkspaceHeader::event(QEvent* event)
{
    const bool handled = QWidget::event(event);
    if (event->type() == QEvent::Resize || event->type() == QEvent::Show ||
        event->type() == QEvent::LayoutRequest || event->type() == QEvent::FontChange)
        arrange();
    return handled;
}

void WorkspaceHeader::arrange()
{
    constexpr int margin = 10;
    const int leftWidth = leading_->sizeHint().width();
    leading_->setGeometry(margin, 0, leftWidth, height());
    const int start = margin + leftWidth + margin;
    const QSize themeSize = theme_->sizeHint();
    const int themeLeft = width() - margin - themeSize.width();
    theme_->setGeometry(themeLeft, (height() - themeSize.height()) / 2, themeSize.width(), themeSize.height());
    const int available = qMax(0, themeLeft - start - margin);
    const int fullWidth = window()->width();
    const int minimumSearch = qMax(150, search_->minimumSizeHint().width());
    const int documentReserve = filename_.isEmpty() ? 0 : std::clamp(available - minimumSearch, 0, 80);
    const int remaining = available - documentReserve;
    const int center = fullWidth / 2;
    const int centeredWidth = 2 * qMin(center - start, start + remaining - center);
    const int searchWidth = std::min({std::clamp(fullWidth / 3, 160, 520), remaining, qMax(minimumSearch, centeredWidth)});
    const int x = std::clamp((fullWidth - searchWidth) / 2, start, start + remaining - searchWidth);
    const int searchHeight = qMin(height(), search_->sizeHint().height());
    search_->setGeometry(x, (height() - searchHeight) / 2, searchWidth, searchHeight);
    const int documentStart = x + searchWidth + margin;
    const int documentWidth = qMax(0, themeLeft - documentStart - margin);
    document_->setGeometry(documentStart, 0, documentWidth, height());
    const auto suffix = modified_ ? QStringLiteral(" *") : QString{};
    const auto fm = document_->fontMetrics();
    document_->setText(fm.elidedText(filename_, Qt::ElideMiddle,
                                     qMax(0, documentWidth - fm.horizontalAdvance(suffix))) + suffix);
    document_->setVisible(!filename_.isEmpty() && documentWidth >= fm.horizontalAdvance(QStringLiteral("…") + suffix));
}
