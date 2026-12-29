#pragma once

#include "spring.hpp"

#include <QStringList>
#include <QWidget>

class SegmentedControl : public QWidget {
    Q_OBJECT

public:
    explicit SegmentedControl(const QStringList& items = {}, QWidget* parent = nullptr);

    void setItems(const QStringList& items);
    int currentIndex() const noexcept { return currentIndex_; }
    void setCurrentIndex(int index, bool emitSignal = false);
    void advance(float dt);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

signals:
    void currentIndexChanged(int index);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;

private:
    int indexAtPos(const QPoint& pos) const;

    QStringList items_;
    int currentIndex_ = 0;
    int hoverIndex_ = -1;
    resound_ui::SpringValue thumb_{0.0f, 520.0f};
};
