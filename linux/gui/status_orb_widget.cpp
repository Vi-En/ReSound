#include "status_orb_widget.hpp"
#include "spring.hpp"

#include <QPainter>
#include <cmath>

StatusOrbWidget::StatusOrbWidget(QWidget* parent) : QWidget(parent) {
    setFixedSize(46, 46);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
}

void StatusOrbWidget::setState(bool running, bool connected, float audioEnergy) {
    running_ = running;
    connected_ = connected;
    targetEnergy_ = std::clamp(audioEnergy, 0.0f, 1.0f);
}

void StatusOrbWidget::advance(float dt) {
    phase_ += dt * (connected_ ? 2.4f : 1.5f);
    if (phase_ > 6.2831853f) phase_ -= 6.2831853f;

    const float prevE = energy_;
    const float prevR = runBlend_;
    const float prevC = connectBlend_;

    energy_ = resound_ui::exp_smooth(energy_, targetEnergy_, 0.06f, dt);
    runBlend_ = resound_ui::exp_smooth(runBlend_, running_ ? 1.0f : 0.0f, 0.14f, dt);
    connectBlend_ = resound_ui::exp_smooth(connectBlend_, connected_ ? 1.0f : 0.0f, 0.16f, dt);

    const bool active = running_ || std::fabs(energy_ - prevE) > 0.002f ||
                        std::fabs(runBlend_ - prevR) > 0.002f ||
                        std::fabs(connectBlend_ - prevC) > 0.002f;
    if (active && isVisible()) {
        update();
    }
}

void StatusOrbWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const QPointF c(width() * 0.5, height() * 0.5);
    const QColor idleCol("#636366");
    const QColor listenCol("#0A84FF");
    const QColor liveCol("#30D158");

    QColor coreCol = resound_ui::lerp_color(idleCol, listenCol, runBlend_);
    coreCol = resound_ui::lerp_color(coreCol, liveCol, connectBlend_);

    const float breath = 0.5f + 0.5f * std::sin(phase_);

    // Subtle concentric audio-reactive ring when running
    if (runBlend_ > 0.02f) {
        const float outerR = 13.0f + breath * 4.5f + energy_ * 5.0f;
        QColor ringCol = coreCol;
        ringCol.setAlphaF((0.18f + energy_ * 0.22f) * runBlend_);
        p.setPen(Qt::NoPen);
        p.setBrush(ringCol);
        p.drawEllipse(c, outerR, outerR);

        const float midR = 10.0f + breath * 2.0f + energy_ * 2.5f;
        QColor midCol = coreCol;
        midCol.setAlphaF((0.26f + energy_ * 0.20f) * runBlend_);
        p.setBrush(midCol);
        p.drawEllipse(c, midR, midR);
    } else {
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(255, 255, 255, 10));
        p.drawEllipse(c, 16.0, 16.0);
    }

    // Core indicator dot
    p.setBrush(coreCol);
    p.setPen(QPen(QColor(255, 255, 255, 36), 1.0));
    p.drawEllipse(c, 7.5, 7.5);
}
