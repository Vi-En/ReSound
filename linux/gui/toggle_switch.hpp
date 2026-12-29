#pragma once

#include "spring.hpp"

#include <QWidget>

class ToggleSwitch : public QWidget {
    Q_OBJECT

public:
    explicit ToggleSwitch(bool checked = false, QWidget* parent = nullptr);

    bool isChecked() const noexcept { return checked_; }
    void setChecked(bool checked, bool emitSignal = false);
    void advance(float dt);

    QSize sizeHint() const override { return {42, 24}; }
    QSize minimumSizeHint() const override { return {42, 24}; }

signals:
    void toggled(bool checked);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;

private:
    bool checked_ = false;
    resound_ui::SpringValue pos_{0.0f, 560.0f};
};
