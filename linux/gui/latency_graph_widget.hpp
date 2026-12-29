#pragma once

#include <QVector>
#include <QWidget>

class LatencyGraphWidget : public QWidget {
    Q_OBJECT

public:
    explicit LatencyGraphWidget(QWidget* parent = nullptr);

    void pushSample(double rttMs, double jitterMs, double lossPct, double txKbps, double rxKbps);
    void advance(float dt);
    void clearHistory();

    QSize sizeHint() const override { return {460, 168}; }
    QSize minimumSizeHint() const override { return {320, 152}; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    double rttMs_ = 0.0;
    double jitterMs_ = 0.0;
    double lossPct_ = 0.0;
    double txKbps_ = 0.0;
    double rxKbps_ = 0.0;
    float pulsePhase_ = 0.0f;
    QVector<double> rttHistory_;
    QVector<double> jitterHistory_;
};
