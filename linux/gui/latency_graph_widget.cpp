#include "latency_graph_widget.hpp"

#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <algorithm>
#include <cmath>

LatencyGraphWidget::LatencyGraphWidget(QWidget* parent) : QWidget(parent) {
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setFixedHeight(168);
}

void LatencyGraphWidget::pushSample(double rttMs, double jitterMs, double lossPct,
                                    double txKbps, double rxKbps) {
    rttMs_ = rttMs;
    jitterMs_ = jitterMs;
    lossPct_ = lossPct;
    txKbps_ = txKbps;
    rxKbps_ = rxKbps;

    rttHistory_.push_back(rttMs);
    jitterHistory_.push_back(jitterMs);
    constexpr int kMaxSamples = 90;
    if (rttHistory_.size() > kMaxSamples) rttHistory_.pop_front();
    if (jitterHistory_.size() > kMaxSamples) jitterHistory_.pop_front();
    if (isVisible()) update();
}

void LatencyGraphWidget::advance(float dt) {
    pulsePhase_ += dt * 3.0f;
    if (pulsePhase_ > 6.2831853f) pulsePhase_ -= 6.2831853f;
    if (!rttHistory_.isEmpty() && isVisible()) {
        update();
    }
}

void LatencyGraphWidget::clearHistory() {
    rttHistory_.clear();
    jitterHistory_.clear();
    rttMs_ = jitterMs_ = lossPct_ = txKbps_ = rxKbps_ = 0.0;
    update();
}

void LatencyGraphWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    // Top metric tiles
    struct Tile {
        QString label;
        QString value;
        QColor accent;
    };
    const QVector<Tile> tiles = {
        {"RTT", QString("%1 ms").arg(rttMs_, 0, 'f', 1), QColor("#0A84FF")},
        {"JITTER", QString("%1 ms").arg(jitterMs_, 0, 'f', 1), QColor("#30D158")},
        {"LOSS", QString("%1%").arg(lossPct_, 0, 'f', 1), lossPct_ > 1.0 ? QColor("#FF453A") : QColor("#98989D")},
        {"THROUGHPUT", QString("%1 / %2 kbps").arg(txKbps_, 0, 'f', 0).arg(rxKbps_, 0, 'f', 0), QColor("#98989D")},
    };

    const qreal gap = 10.0;
    const qreal tileH = 44.0;
    const qreal totalW = width();
    const qreal tileW = (totalW - gap * (tiles.size() - 1)) / tiles.size();

    QFont lf = font();
    lf.setPointSizeF(8.0);
    lf.setWeight(QFont::DemiBold);
    QFont vf = font();
    vf.setPointSizeF(11.0);
    vf.setWeight(QFont::DemiBold);
    vf.setFamilies({"JetBrains Mono", "SF Mono", "DejaVu Sans Mono", "monospace"});

    for (qsizetype i = 0; i < tiles.size(); ++i) {
        const QRectF r(i * (tileW + gap), 0, tileW, tileH);
        p.setPen(QPen(QColor(255, 255, 255, 14), 1.0));
        p.setBrush(QColor("#1C1C1E"));
        p.drawRoundedRect(r, 9.0, 9.0);

        p.setFont(lf);
        p.setPen(QColor("#8E8E93"));
        p.drawText(r.adjusted(10, 6, -8, -22), Qt::AlignLeft | Qt::AlignVCenter, tiles[i].label);

        p.setFont(vf);
        p.setPen(tiles[i].accent == QColor("#98989D") ? QColor("#F5F5F7") : tiles[i].accent);
        p.drawText(r.adjusted(10, 20, -8, -4), Qt::AlignLeft | Qt::AlignVCenter, tiles[i].value);
    }

    // Spline chart area
    const QRectF chart(0.5, 56.5, width() - 1.0, height() - 57.0);
    p.setPen(QPen(QColor(255, 255, 255, 14), 1.0));
    p.setBrush(QColor("#1C1C1E"));
    p.drawRoundedRect(chart, 10.0, 10.0);

    const QRectF plot = chart.adjusted(12, 18, -12, -12);
    double maxVal = 15.0;
    for (double v : rttHistory_) maxVal = std::max(maxVal, v * 1.25);
    for (double v : jitterHistory_) maxVal = std::max(maxVal, v * 1.25);

    // Subtle horizontal gridlines
    p.setPen(QPen(QColor(255, 255, 255, 12), 1.0, Qt::DashLine));
    for (int g = 0; g <= 2; ++g) {
        const qreal gy = plot.top() + plot.height() * g * 0.5;
        p.drawLine(QPointF(plot.left(), gy), QPointF(plot.right(), gy));
    }

    // Scale label
    QFont sf = font();
    sf.setPointSizeF(8.0);
    p.setFont(sf);
    p.setPen(QColor("#636366"));
    p.drawText(QRectF(plot.left(), chart.top() + 3, 90, 14), Qt::AlignLeft | Qt::AlignVCenter,
               QString("%1 ms").arg(maxVal, 0, 'f', 0));
    p.setPen(QColor("#0A84FF"));
    p.drawText(QRectF(plot.right() - 96, chart.top() + 3, 42, 14), Qt::AlignRight | Qt::AlignVCenter, "RTT");
    p.setPen(QColor("#30D158"));
    p.drawText(QRectF(plot.right() - 48, chart.top() + 3, 48, 14), Qt::AlignRight | Qt::AlignVCenter, "Jitter");

    auto buildSmoothPath = [&](const QVector<double>& series) -> QPair<QPainterPath, QPointF> {
        QPainterPath path;
        QPointF lastPt;
        const qsizetype n = series.size();
        if (n < 2) return {path, lastPt};

        QVector<QPointF> pts;
        pts.reserve(n);
        for (qsizetype i = 0; i < n; ++i) {
            const qreal x = plot.left() + plot.width() * static_cast<qreal>(i) /
                                              static_cast<qreal>(std::max<qsizetype>(1, n - 1));
            const qreal norm = std::clamp(series[i] / maxVal, 0.0, 1.0);
            const qreal y = plot.bottom() - plot.height() * norm;
            pts.push_back({x, y});
        }

        path.moveTo(pts[0]);
        for (qsizetype i = 0; i < n - 1; ++i) {
            const QPointF p1 = pts[i];
            const QPointF p2 = pts[i + 1];
            const qreal cx = (p1.x() + p2.x()) * 0.5;
            path.cubicTo(QPointF(cx, p1.y()), QPointF(cx, p2.y()), p2);
        }
        return {path, pts.last()};
    };

    if (rttHistory_.size() >= 2) {
        const auto [rttPath, lastRtt] = buildSmoothPath(rttHistory_);
        QPainterPath fillPath = rttPath;
        fillPath.lineTo(plot.right(), plot.bottom());
        fillPath.lineTo(plot.left(), plot.bottom());
        fillPath.closeSubpath();

        QLinearGradient area(0, plot.top(), 0, plot.bottom());
        area.setColorAt(0.0, QColor(10, 132, 255, 64));
        area.setColorAt(1.0, QColor(10, 132, 255, 0));
        p.setPen(Qt::NoPen);
        p.setBrush(area);
        p.drawPath(fillPath);

        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor("#0A84FF"), 1.9, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPath(rttPath);

        // Breathing live endpoint dot
        const float glow = 0.5f + 0.5f * std::sin(pulsePhase_);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(10, 132, 255, static_cast<int>(60 + glow * 70)));
        p.drawEllipse(lastRtt, 5.0 + glow * 2.5, 5.0 + glow * 2.5);
        p.setBrush(QColor("#0A84FF"));
        p.drawEllipse(lastRtt, 3.0, 3.0);
    }

    if (jitterHistory_.size() >= 2) {
        const auto [jitPath, lastJit] = buildSmoothPath(jitterHistory_);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor("#30D158"), 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPath(jitPath);
        Q_UNUSED(lastJit);
    }
}
