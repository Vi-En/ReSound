#include "sidebar_nav.hpp"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <algorithm>

namespace {
constexpr int kTopPad = 14;
constexpr int kRowH = 38;
constexpr int kRowGap = 4;
constexpr int kSidePad = 12;
} // namespace

SidebarNav::SidebarNav(QWidget* parent) : QWidget(parent) {
    setMouseTracking(true);
    setCursor(Qt::PointingHandCursor);
    setFixedWidth(196);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
    pillY_.snap(static_cast<float>(kTopPad));
}

void SidebarNav::setCurrentIndex(int index, bool emitSignal) {
    const int clamped = std::clamp(index, 0, static_cast<int>(items_.size()) - 1);
    if (clamped == currentIndex_) return;
    currentIndex_ = clamped;
    pillY_.target = static_cast<float>(kTopPad + currentIndex_ * (kRowH + kRowGap));
    if (!isVisible()) pillY_.snap(pillY_.target);
    update();
    if (emitSignal) {
        emit currentIndexChanged(currentIndex_);
    }
}

void SidebarNav::advance(float dt) {
    if (pillY_.step(dt) && isVisible()) {
        update();
    }
}

int SidebarNav::rowAtY(int y) const {
    for (int i = 0; i < items_.size(); ++i) {
        const int top = kTopPad + i * (kRowH + kRowGap);
        if (y >= top && y <= top + kRowH) {
            return i;
        }
    }
    return -1;
}

void SidebarNav::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        const int row = rowAtY(event->pos().y());
        if (row >= 0) {
            setCurrentIndex(row, true);
        }
    }
    QWidget::mousePressEvent(event);
}

void SidebarNav::mouseMoveEvent(QMouseEvent* event) {
    const int row = rowAtY(event->pos().y());
    if (row != hoverIndex_) {
        hoverIndex_ = row;
        update();
    }
    QWidget::mouseMoveEvent(event);
}

void SidebarNav::leaveEvent(QEvent* event) {
    if (hoverIndex_ != -1) {
        hoverIndex_ = -1;
        update();
    }
    QWidget::leaveEvent(event);
}

void SidebarNav::drawIcon(QPainter& p, int index, const QRectF& r, const QColor& color) const {
    p.save();
    p.setPen(QPen(color, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);

    const qreal cx = r.center().x();
    const qreal cy = r.center().y();

    switch (index) {
        case 0: { // Overview: minimal acoustic pulse waveform
            QPainterPath path;
            path.moveTo(r.left() + 1, cy);
            path.lineTo(r.left() + 4.5, cy);
            path.lineTo(cx - 2, r.top() + 3);
            path.lineTo(cx + 2, r.bottom() - 3);
            path.lineTo(r.right() - 4.5, cy);
            path.lineTo(r.right() - 1, cy);
            p.drawPath(path);
            break;
        }
        case 1: { // Pairing: minimal QR corner finder squares
            p.drawRoundedRect(QRectF(r.left() + 2, r.top() + 2, 5.5, 5.5), 1.2, 1.2);
            p.drawRoundedRect(QRectF(r.right() - 7.5, r.top() + 2, 5.5, 5.5), 1.2, 1.2);
            p.drawRoundedRect(QRectF(r.left() + 2, r.bottom() - 7.5, 5.5, 5.5), 1.2, 1.2);
            p.setBrush(color);
            p.setPen(Qt::NoPen);
            p.drawRect(QRectF(r.right() - 6.5, r.bottom() - 6.5, 2.5, 2.5));
            p.drawRect(QRectF(r.right() - 3.5, r.bottom() - 3.5, 2.0, 2.0));
            break;
        }
        case 2: { // Audio: minimal equalizer bars
            p.drawLine(QPointF(r.left() + 3.5, r.bottom() - 3), QPointF(r.left() + 3.5, r.top() + 7));
            p.drawLine(QPointF(cx, r.bottom() - 3), QPointF(cx, r.top() + 2.5));
            p.drawLine(QPointF(r.right() - 3.5, r.bottom() - 3), QPointF(r.right() - 3.5, r.top() + 5.5));
            break;
        }
        case 3: { // Network: local shield outline
            QPainterPath shield;
            shield.moveTo(cx, r.top() + 1.5);
            shield.lineTo(r.right() - 2.5, r.top() + 4.5);
            shield.lineTo(r.right() - 3.0, cy + 2.0);
            shield.quadTo(cx, r.bottom() - 0.5, cx, r.bottom() - 1.5);
            shield.quadTo(cx, r.bottom() - 0.5, r.left() + 3.0, cy + 2.0);
            shield.lineTo(r.left() + 2.5, r.top() + 4.5);
            shield.closeSubpath();
            p.drawPath(shield);
            break;
        }
        default:
            break;
    }

    p.restore();
}

void SidebarNav::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    p.fillRect(rect(), QColor("#1C1C1E"));
    p.setPen(QPen(QColor(255, 255, 255, 16), 1.0));
    p.drawLine(width() - 1, 0, width() - 1, height());

    // Hover background
    if (hoverIndex_ >= 0 && hoverIndex_ != currentIndex_) {
        const float hy = static_cast<float>(kTopPad + hoverIndex_ * (kRowH + kRowGap));
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(255, 255, 255, 10));
        p.drawRoundedRect(QRectF(kSidePad, hy, width() - kSidePad * 2, kRowH), 8.0, 8.0);
    }

    // Spring-gliding active selection pill
    p.setPen(QPen(QColor(255, 255, 255, 14), 0.75));
    p.setBrush(QColor("#2C2C2E"));
    p.drawRoundedRect(QRectF(kSidePad, pillY_.value, width() - kSidePad * 2, kRowH), 8.0, 8.0);

    QFont f = font();
    f.setPointSizeF(10.0);
    for (int i = 0; i < items_.size(); ++i) {
        const float y = static_cast<float>(kTopPad + i * (kRowH + kRowGap));
        const bool selected = (i == currentIndex_);
        const QColor fg = selected ? QColor("#F5F5F7") : QColor("#98989D");
        const QColor iconCol = selected ? QColor("#0A84FF") : QColor("#8E8E93");

        drawIcon(p, i, QRectF(kSidePad + 11, y + 10, 18, 18), iconCol);
        f.setWeight(selected ? QFont::DemiBold : QFont::Normal);
        p.setFont(f);
        p.setPen(fg);
        p.drawText(QRectF(kSidePad + 38, y, width() - kSidePad * 2 - 42, kRowH),
                   Qt::AlignVCenter | Qt::AlignLeft, items_[i]);
    }
}
