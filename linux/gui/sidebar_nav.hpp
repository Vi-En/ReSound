#pragma once

#include "spring.hpp"

#include <QStringList>
#include <QWidget>

class SidebarNav : public QWidget {
    Q_OBJECT

public:
    explicit SidebarNav(QWidget* parent = nullptr);

    int currentIndex() const noexcept { return currentIndex_; }
    void setCurrentIndex(int index, bool emitSignal = false);
    void advance(float dt);

    QSize sizeHint() const override { return {196, 300}; }
    QSize minimumSizeHint() const override { return {180, 220}; }

signals:
    void currentIndexChanged(int index);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    int rowAtY(int y) const;
    void drawIcon(QPainter& p, int index, const QRectF& rect, const QColor& color) const;

    QStringList items_{"Overview", "Pairing", "Audio", "Network"};
    int currentIndex_ = 0;
    int hoverIndex_ = -1;
    resound_ui::SpringValue pillY_{0.0f, 440.0f};
};
