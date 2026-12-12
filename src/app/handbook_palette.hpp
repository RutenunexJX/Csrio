#pragma once

#include "workbench_theme.hpp"
#include "ElaPushButton.h"
#include <QEvent>
#include <QPainter>
#include <algorithm>

namespace HandbookPalette {
struct Colors {
    QColor paper, bar, text, muted, rule, focus, tint, active, onActive, warm, warmBackground;
    QColor bit, hoverBit, fieldSelection;
};
inline const Colors& colors(WorkbenchTheme::Mode mode)
{
    static const Colors light{
        0xfffefa, 0xf3f4ef, 0x182d30, 0x4e6061, 0xd6ddda, 0x12594f, 0xe6f1eb, 0x185b51,
        0xffffff, 0x825012, 0xf9efd9, 0x9eb9b3, 0x648f89, 0xf0f6f1};
    static const Colors dark{
        0x1b2022, 0x232a2b, 0xe8efed, 0xb4c3c3, 0x3e4d50, 0xaaece0, 0x253d38, 0x98d6c6,
        0x112923, 0xf0ca8c, 0x3c3322, 0x506c67, 0x709a8f, 0x21322f};
    return mode == WorkbenchTheme::Mode::dark ? dark : light;
}
inline const Colors& current() { return colors(WorkbenchTheme::currentMode()); }

inline int gutter(int width) { return std::clamp(qRound(width * .036), 12, 38); }

// Inline actions share the paper surface and keep a full-size hit target.
class TextButton final : public ElaPushButton {
public:
    enum Role { Tab, Link, Disclosure, Changes, Review, Done, Icon };
    TextButton(const QString& text, Role role, QWidget* parent)
        : ElaPushButton(text, parent), role_(role)
    {
        setMinimumHeight(0);
        setMaximumHeight(QWIDGETSIZE_MAX);
        auto f = parent->font();
        f.setPixelSize(role == Link || role == Changes || role == Disclosure ? 12 : 13);
        setFont(f);
        setFocusPolicy(Qt::StrongFocus);
        setCursor(Qt::PointingHandCursor);
        setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        setAttribute(Qt::WA_Hover);
        setAutoDefault(false);
    }
    QSize sizeHint() const override
    {
        auto f = font();
        if (role_ == Tab) f.setWeight(QFont::Bold);
        const QFontMetrics fm(f);
        const int padding = role_ == Tab ? 18 : role_ == Disclosure ? 21 : 10;
        const int h = role_ == Tab ? 36 : role_ == Link ? 24 : 29;
        return {std::max(30, fm.horizontalAdvance(text()) + padding), std::max(h, fm.height()+4)};
    }
    QSize minimumSizeHint() const override { return sizeHint(); }
protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        const auto& t = current();
        if (isEnabled() && (underMouse() || isDown())) p.fillRect(rect(), isDown() ? t.tint : t.bar);
        const bool tab = role_ == Tab && isChecked();
        const bool warm = role_ == Review || role_ == Done;
        p.setPen(warm ? t.warm : tab || role_ == Link ? t.focus : role_ == Changes ? t.text : t.muted);
        if (!isEnabled()) p.setOpacity(.48);
        auto f = font();
        if (tab) f.setWeight(QFont::Bold);
        if (role_ == Done || role_ == Link) f.setUnderline(true);
        if (role_ == Review) f.setPixelSize(20);
        p.setFont(f);
        QRect label = rect();
        if (role_ == Disclosure) {
            const QPoint center(7, height()/2);
            const QPolygon triangle = isChecked() ? QPolygon{{-4,-2},{4,-2},{0,3}}
                                                  : QPolygon{{-2,-4},{-2,4},{3,0}};
            p.setBrush(t.muted);
            p.drawPolygon(triangle.translated(center));
            label.adjust(14,0,0,0);
        }
        if (icon().isNull()) p.drawText(label, Qt::AlignCenter | Qt::TextSingleLine, text());
        else icon().paint(&p, QRect((width()-16)/2, (height()-16)/2, 16, 16));
        if (tab) p.fillRect(0, height()-2, width(), 2, t.active);
        if (role_ == Changes && property("reviewing").toBool()) {
            p.setRenderHint(QPainter::Antialiasing);
            p.setPen(t.warm);
            p.drawRoundedRect(QRectF(rect()).adjusted(.5, .5, -.5, -.5), 4, 4);
        }
        if (hasFocus() && testAttribute(Qt::WA_KeyboardFocusChange)) {
            p.setBrush(Qt::NoBrush);
            p.setPen(t.focus);
            p.drawRect(rect().adjusted(0,0,-1,-1));
        }
    }
private:
    Role role_;
};

// Ela uses a fixed, very pale disabled foreground. Keep native disabled semantics
// and paint just that state with the paper palette for readable review controls.
class DisabledButtonPaint final : public QObject {
public:
    using QObject::QObject;
    bool eventFilter(QObject* target, QEvent* event) override
    {
        auto* control = static_cast<QPushButton*>(target);
        if (event->type() != QEvent::Paint || control->isEnabled()) return false;
        const auto& t = current();
        QPainter p(control);
        p.setPen(t.muted);
        p.setFont(control->font());
        p.drawText(control->rect(), Qt::AlignCenter | Qt::TextHideMnemonic, control->text());
        return true;
    }
};

// Ela paints its buttons directly. Configure the control's two native palettes.
inline void button(QPushButton* control, QColor Colors::*surface = &Colors::paper,
                   QColor Colors::*ink = &Colors::text)
{
    auto* button = qobject_cast<ElaPushButton*>(control);
    if (!button) return;
    button->installEventFilter(new DisabledButtonPaint(button));
    const auto& l = colors(WorkbenchTheme::Mode::light);
    const auto& d = colors(WorkbenchTheme::Mode::dark);
    button->setLightDefaultColor(l.*surface);
    button->setDarkDefaultColor(d.*surface);
    const bool filled = surface == &Colors::active;
    button->setLightHoverColor(filled ? l.focus : l.tint);
    button->setDarkHoverColor(filled ? d.focus : d.tint);
    button->setLightPressColor(filled ? l.active : l.bit);
    button->setDarkPressColor(filled ? d.active : d.bit);
    button->setLightTextColor(l.*ink);
    button->setDarkTextColor(d.*ink);
}
} // namespace HandbookPalette
