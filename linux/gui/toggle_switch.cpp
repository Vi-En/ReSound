#include "toggle_switch.hpp"

#include <QMouseEvent>
#include <QPainter>

ToggleSwitch::ToggleSwitch(bool checked, QWidget* parent)
    : QWidget(parent), checked_(checked), pos_(checked ? 1.0f : 0.0f, 560.0f) {
    setCursor(Qt::PointingHandCursor);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
}

void ToggleSwitch::setChecked(bool checked, bool emitSignal) {
    if (checked_ == checked) return;
    checked_ = checked;
    pos_.target = checked_ ? 1.0f : 0.0f;
    if (!isVisible()) {
        pos_.snap(pos_.target);
    }
    update();
    if (emitSignal) {
        emit toggled(checked_);
    }
}

void ToggleSwitch::advance(float dt) {
    if (pos_.step(dt) && isVisible()) {
        update();
    }
}

void ToggleSwitch::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton && isEnabled()) {
        setChecked(!checked_, true);
    }
    QWidget::mousePressEvent(event);
}

void ToggleSwitch::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const float t = pos_.value;
    const QColor offTrack("#3A3A3D");
    const QColor onTrack = isEnabled() ? QColor("#30D158") : QColor("#2C5E3B");
    const QColor track = resound_ui::lerp_color(offTrack, onTrack, t);

    const QRectF r(0.5, 0.5, width() - 1.0, height() - 1.0);
    p.setPen(Qt::NoPen);
    p.setBrush(track);
    p.drawRoundedRect(r, r.height() * 0.5, r.height() * 0.5);

    const float thumbD = static_cast<float>(height()) - 4.0f;
    const float maxX = static_cast<float>(width()) - thumbD - 2.0f;
    const float x = 2.0f + (maxX - 2.0f) * t;
    p.setBrush(isEnabled() ? QColor("#F5F5F7") : QColor("#98989D"));
    p.drawEllipse(QRectF(x, 2.0f, thumbD, thumbD));
}
