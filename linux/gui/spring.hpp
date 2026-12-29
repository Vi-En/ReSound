#pragma once

#include <QColor>
#include <algorithm>
#include <cmath>

namespace resound_ui {

// Critically-damped spring integrator for smooth, overshoot-free 60 fps motion.
struct SpringValue {
    float value = 0.0f;
    float velocity = 0.0f;
    float target = 0.0f;
    float stiffness = 420.0f;

    explicit SpringValue(float initial = 0.0f, float k = 420.0f) noexcept
        : value(initial), target(initial), stiffness(k) {}

    void snap(float v) noexcept {
        value = v;
        target = v;
        velocity = 0.0f;
    }

    // Returns true if still moving.
    bool step(float dt) noexcept {
        const float clamped_dt = std::clamp(dt, 0.0005f, 0.05f);
        const float omega = std::sqrt(stiffness);
        const float disp = value - target;
        const float accel = -stiffness * disp - 2.0f * omega * velocity;
        velocity += accel * clamped_dt;
        value += velocity * clamped_dt;

        if (std::fabs(value - target) < 0.001f && std::fabs(velocity) < 0.005f) {
            value = target;
            velocity = 0.0f;
            return false;
        }
        return true;
    }

    bool settled() const noexcept {
        return std::fabs(value - target) < 0.001f && std::fabs(velocity) < 0.005f;
    }
};

inline float exp_smooth(float current, float target, float half_life_s, float dt) noexcept {
    if (half_life_s <= 0.0f) return target;
    const float k = 1.0f - std::pow(0.5f, std::clamp(dt, 0.0f, 0.05f) / half_life_s);
    return current + (target - current) * k;
}

inline QColor lerp_color(const QColor& a, const QColor& b, float t) noexcept {
    const float u = std::clamp(t, 0.0f, 1.0f);
    return QColor::fromRgbF(
        a.redF() + (b.redF() - a.redF()) * u,
        a.greenF() + (b.greenF() - a.greenF()) * u,
        a.blueF() + (b.blueF() - a.blueF()) * u,
        a.alphaF() + (b.alphaF() - a.alphaF()) * u);
}

inline float ease_out_cubic(float t) noexcept {
    const float u = std::clamp(t, 0.0f, 1.0f) - 1.0f;
    return u * u * u + 1.0f;
}

} // namespace resound_ui
