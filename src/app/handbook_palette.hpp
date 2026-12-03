#pragma once

#include "workbench_theme.hpp"
#include "ElaPushButton.h"
#include <QEvent>
#include <QPainter>

namespace HandbookPalette {
struct Colors {
    QColor paper, bar, text, muted, rule, focus, tint, active, onActive, warm, warmBackground;
    QColor bit, hoverBit, fieldSelection;
    QColor registerBand, registerActive;
};
inline const Colors& colors(WorkbenchTheme::Mode mode)
{
    static const Colors light{
        0xfffefa, 0xf3f4ef, 0x182d30, 0x4e6061, 0xd6ddda, 0x12594f, 0xe6f1eb, 0x185b51,
        0xffffff, 0x825012, 0xfaf6ec, 0xbac3c1, 0xa1afac, 0xf0f6f1, 0xeaf0f1, 0xd9e3e5};
    static const Colors dark{
        0x1b2022, 0x232a2b, 0xe8efed, 0xb4c3c3, 0x3e4d50, 0xaaece0, 0x253d38, 0x98d6c6,
        0x112923, 0xf0ca8c, 0x292720, 0x505b5c, 0x687575, 0x21322f, 0x2c363a, 0x3a484c};
    return mode == WorkbenchTheme::Mode::dark ? dark : light;
}
inline const Colors& current() { return colors(WorkbenchTheme::currentMode()); }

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
