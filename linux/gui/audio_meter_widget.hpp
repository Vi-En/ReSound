#pragma once

#include <QWidget>

class AudioMeterWidget : public QWidget {
    Q_OBJECT

public:
    explicit AudioMeterWidget(QWidget* parent = nullptr);

    void setPeaks(float left, float right, float mic);
    void advance(float dt);
    void reset();

    QSize sizeHint() const override { return {420, 72}; }
    QSize minimumSizeHint() const override { return {260, 72}; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    struct ChannelState {
        float target = 0.0f;
        float smooth = 0.0f;
        float hold = 0.0f;
        float holdTimer = 0.0f;

        bool step(float dt);
        static float toNormalizedDb(float lin);
        static float toDb(float lin);
    };

    ChannelState chL_;
    ChannelState chR_;
    ChannelState chMic_;
};
