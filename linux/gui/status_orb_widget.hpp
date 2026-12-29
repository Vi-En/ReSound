#pragma once

#include <QWidget>

class StatusOrbWidget : public QWidget {
    Q_OBJECT

public:
    explicit StatusOrbWidget(QWidget* parent = nullptr);

    void setState(bool running, bool connected, float audioEnergy);
    void advance(float dt);

    QSize sizeHint() const override { return {46, 46}; }
    QSize minimumSizeHint() const override { return {46, 46}; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    bool running_ = false;
    bool connected_ = false;
    float targetEnergy_ = 0.0f;
    float energy_ = 0.0f;
    float phase_ = 0.0f;
    float connectBlend_ = 0.0f;
    float runBlend_ = 0.0f;
};
