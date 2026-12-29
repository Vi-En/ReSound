#pragma once

#include <QStackedWidget>

class QGraphicsOpacityEffect;

class SmoothStack : public QStackedWidget {
    Q_OBJECT

public:
    explicit SmoothStack(QWidget* parent = nullptr);

    void setCurrentIndexSmooth(int index);
    void advance(float dt);

private:
    float animProgress_ = 1.0f;
    bool animating_ = false;
    QGraphicsOpacityEffect* activeEffect_ = nullptr;
};
