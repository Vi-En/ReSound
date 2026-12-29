#include "audio_meter_widget.hpp"
#include "spring.hpp"

#include <QLinearGradient>
#include <QPainter>
#include <algorithm>
#include <cmath>

float AudioMeterWidget::ChannelState::toDb(float lin) {
    if (lin <= 0.0005f) return -60.0f;
    return std::clamp(20.0f * std::log10(lin), -60.0f, 0.0f);
}

float AudioMeterWidget::ChannelState::toNormalizedDb(float lin) {
    return (toDb(lin) + 60.0f) / 60.0f;
}

bool AudioMeterWidget::ChannelState::step(float dt) {
    const float prevS = smooth;
    const float prevH = hold;

    // Fast attack, smooth CoreAudio-like ballistic release
    const float hl = (target > smooth) ? 0.012f : 0.14f;
    smooth = resound_ui::exp_smooth(smooth, target, hl, dt);

    if (smooth >= hold) {
        hold = smooth;
        holdTimer = 0.65f;
    } else if (holdTimer > 0.0f) {
        holdTimer -= dt;
    } else {
        hold = resound_ui::exp_smooth(hold, smooth, 0.18f, dt);
    }

    return std::fabs(smooth - prevS) > 0.0008f || std::fabs(hold - prevH) > 0.0008f;
}

AudioMeterWidget::AudioMeterWidget(QWidget* parent) : QWidget(parent) {
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setFixedHeight(72);
}

void AudioMeterWidget::setPeaks(float left, float right, float mic) {
    chL_.target = std::clamp(left, 0.0f, 1.0f);
    chR_.target = std::clamp(right, 0.0f, 1.0f);
    chMic_.target = std::clamp(mic, 0.0f, 1.0f);
}

void AudioMeterWidget::advance(float dt) {
    const bool a = chL_.step(dt);
    const bool b = chR_.step(dt);
    const bool c = chMic_.step(dt);
    if ((a || b || c) && isVisible()) {
        update();
    }
}

void AudioMeterWidget::reset() {
    chL_ = {};
    chR_ = {};
    chMic_ = {};
    update();
}

void AudioMeterWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const int labelW = 48;
    const int dbW = 54;
    const int barX = labelW + 4;
    const int barW = std::max(40, width() - barX - dbW - 8);

    auto drawRow = [&](int y, const QString& label, const ChannelState& st) {
        QFont lf = font();
        lf.setPointSizeF(9.0);
        lf.setWeight(QFont::Medium);
        p.setFont(lf);
        p.setPen(QColor("#98989D"));
        p.drawText(QRect(0, y, labelW, 16), Qt::AlignVCenter | Qt::AlignLeft, label);

        const QRectF track(barX, y + 4, barW, 8);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor("#2C2C2E"));
        p.drawRoundedRect(track, 4.0, 4.0);

        const float norm = ChannelState::toNormalizedDb(st.smooth);
        const float holdNorm = ChannelState::toNormalizedDb(st.hold);

        if (norm > 0.005f) {
            QLinearGradient grad(track.left(), 0, track.right(), 0);
            grad.setColorAt(0.00, QColor("#30D158"));
            grad.setColorAt(0.75, QColor("#30D158"));
            grad.setColorAt(0.88, QColor("#FF9F0A"));
            grad.setColorAt(1.00, QColor("#FF453A"));
            p.setBrush(grad);
            p.drawRoundedRect(QRectF(track.left(), track.top(), track.width() * norm, track.height()), 4.0, 4.0);
        }

        // Peak-hold tick mark
        if (holdNorm > 0.02f) {
            const float hx = static_cast<float>(track.left() + track.width() * holdNorm);
            p.setBrush(holdNorm > 0.90f ? QColor("#FF453A") : QColor("#F5F5F7"));
            p.drawRoundedRect(QRectF(hx - 1.0f, track.top() - 1.0, 2.0, track.height() + 2.0), 1.0, 1.0);
        }

        // Tabular dBFS readout
        const float db = ChannelState::toDb(st.smooth);
        QFont df = font();
        df.setPointSizeF(8.5);
        df.setFamilies({"JetBrains Mono", "SF Mono", "DejaVu Sans Mono", "monospace"});
        p.setFont(df);
        p.setPen(db > -3.0f ? QColor("#FF453A") : QColor("#636366"));
        const QString dbText = (db <= -59.5f) ? QString("-∞ dB") : QString("%1 dB").arg(db, 0, 'f', 1);
        p.drawText(QRect(barX + barW + 8, y, dbW, 16), Qt::AlignVCenter | Qt::AlignRight, dbText);
    };

    drawRow(6, "Out L", chL_);
    drawRow(28, "Out R", chR_);
    drawRow(50, "Mic", chMic_);
}
