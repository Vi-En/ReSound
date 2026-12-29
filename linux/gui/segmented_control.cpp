#include "segmented_control.hpp"

#include <QFontMetrics>
#include <QMouseEvent>
#include <QPainter>
#include <algorithm>

SegmentedControl::SegmentedControl(const QStringList& items, QWidget* parent)
    : QWidget(parent), items_(items) {
    setMouseTracking(true);
    setCursor(Qt::PointingHandCursor);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
}

void SegmentedControl::setItems(const QStringList& items) {
    items_ = items;
    currentIndex_ = items_.isEmpty() ? 0 : std::clamp(currentIndex_, 0, static_cast<int>(items_.size()) - 1);
    thumb_.snap(static_cast<float>(currentIndex_));
    updateGeometry();
    update();
}

void SegmentedControl::setCurrentIndex(int index, bool emitSignal) {
    if (items_.isEmpty()) return;
    const int clamped = std::clamp(index, 0, static_cast<int>(items_.size()) - 1);
    if (clamped == currentIndex_) return;
    currentIndex_ = clamped;
    thumb_.target = static_cast<float>(currentIndex_);
    if (!isVisible()) {
        thumb_.snap(thumb_.target);
    }
    update();
    if (emitSignal) {
        emit currentIndexChanged(currentIndex_);
    }
}

void SegmentedControl::advance(float dt) {
    if (thumb_.step(dt) && isVisible()) {
        update();
    }
}

QSize SegmentedControl::sizeHint() const {
    QFont f = font();
    f.setPointSizeF(9.5);
    f.setWeight(QFont::Medium);
    QFontMetrics fm(f);
    int maxW = 54;
    for (const auto& s : items_) {
        maxW = std::max(maxW, fm.horizontalAdvance(s) + 24);
    }
    return {maxW * std::max(1, static_cast<int>(items_.size())) + 6, 30};
}

QSize SegmentedControl::minimumSizeHint() const {
    return {std::max(1, static_cast<int>(items_.size())) * 46 + 6, 28};
}

int SegmentedControl::indexAtPos(const QPoint& pos) const {
    if (items_.isEmpty()) return -1;
    const float pad = 3.0f;
    const float segW = (static_cast<float>(width()) - pad * 2.0f) / static_cast<float>(items_.size());
    if (segW <= 1.0f) return -1;
    const int idx = static_cast<int>((static_cast<float>(pos.x()) - pad) / segW);
    return std::clamp(idx, 0, static_cast<int>(items_.size()) - 1);
}

void SegmentedControl::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton && isEnabled()) {
        const int idx = indexAtPos(event->pos());
        if (idx >= 0) {
            setCurrentIndex(idx, true);
        }
    }
    QWidget::mousePressEvent(event);
}

void SegmentedControl::mouseMoveEvent(QMouseEvent* event) {
    const int idx = indexAtPos(event->pos());
    if (idx != hoverIndex_) {
        hoverIndex_ = idx;
        update();
    }
    QWidget::mouseMoveEvent(event);
}

void SegmentedControl::enterEvent(QEnterEvent* event) {
    QWidget::enterEvent(event);
}

void SegmentedControl::leaveEvent(QEvent* event) {
    if (hoverIndex_ != -1) {
        hoverIndex_ = -1;
        update();
    }
    QWidget::leaveEvent(event);
}

void SegmentedControl::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const QRectF track(0.5, 0.5, width() - 1.0, height() - 1.0);
    p.setPen(QPen(QColor(255, 255, 255, 16), 1.0));
    p.setBrush(QColor("#2C2C2E"));
    p.drawRoundedRect(track, 8.0, 8.0);

    const int n = static_cast<int>(items_.size());
    if (n <= 0) return;

    const float pad = 3.0f;
    const float segW = (static_cast<float>(width()) - pad * 2.0f) / static_cast<float>(n);
    const float segH = static_cast<float>(height()) - pad * 2.0f;

    // Subtle hover affordance on inactive segment
    if (isEnabled() && hoverIndex_ >= 0 && hoverIndex_ != currentIndex_) {
        const QRectF hr(pad + hoverIndex_ * segW, pad, segW, segH);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(255, 255, 255, 12));
        p.drawRoundedRect(hr, 6.0, 6.0);
    }

    // Elevated spring-gliding active pill
    const QRectF thumbRect(pad + thumb_.value * segW, pad, segW, segH);
    p.setPen(QPen(QColor(255, 255, 255, 22), 0.75));
    p.setBrush(isEnabled() ? QColor("#444448") : QColor("#38383A"));
    p.drawRoundedRect(thumbRect, 6.0, 6.0);

    QFont f = font();
    f.setPointSizeF(9.5);
    p.setFont(f);

    for (int i = 0; i < n; ++i) {
        const QRectF sr(pad + i * segW, pad, segW, segH);
        const bool selected = (i == currentIndex_);
        f.setWeight(selected ? QFont::DemiBold : QFont::Normal);
        p.setFont(f);
        if (!isEnabled()) {
            p.setPen(QColor("#636366"));
        } else if (selected) {
            p.setPen(QColor("#F5F5F7"));
        } else {
            p.setPen(QColor("#98989D"));
        }
        p.drawText(sr, Qt::AlignCenter, items_[i]);
    }
}
