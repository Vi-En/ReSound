#pragma once

#include <QString>
#include <QWidget>

class QrWidget : public QWidget {
    Q_OBJECT

public:
    explicit QrWidget(QWidget* parent = nullptr);
    void setText(const QString& text);
    QSize sizeHint() const override { return {190, 190}; }
    QSize minimumSizeHint() const override { return {140, 140}; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QString text_;
};
