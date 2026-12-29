#include "smooth_stack.hpp"
#include "spring.hpp"

#include <QGraphicsOpacityEffect>

SmoothStack::SmoothStack(QWidget* parent) : QStackedWidget(parent) {}

void SmoothStack::setCurrentIndexSmooth(int index) {
    if (index < 0 || index >= count() || index == currentIndex()) return;

    if (activeEffect_) {
        activeEffect_->setOpacity(1.0);
        activeEffect_ = nullptr;
    }

    setCurrentIndex(index);
    QWidget* w = currentWidget();
    if (!w) return;

    auto* eff = qobject_cast<QGraphicsOpacityEffect*>(w->graphicsEffect());
    if (!eff) {
        eff = new QGraphicsOpacityEffect(w);
        w->setGraphicsEffect(eff);
    }
    eff->setOpacity(0.0);
    activeEffect_ = eff;
    animProgress_ = 0.0f;
    animating_ = true;
}

void SmoothStack::advance(float dt) {
    if (!animating_ || !activeEffect_) return;
    animProgress_ += dt / 0.18f;
    if (animProgress_ >= 1.0f) {
        animProgress_ = 1.0f;
        activeEffect_->setOpacity(1.0);
        activeEffect_ = nullptr;
        animating_ = false;
        return;
    }
    activeEffect_->setOpacity(resound_ui::ease_out_cubic(animProgress_));
}
