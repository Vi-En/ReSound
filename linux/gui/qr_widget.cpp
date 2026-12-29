#include "qr_widget.hpp"

#include <QPainter>
#include <qrencode.h>

QrWidget::QrWidget(QWidget* parent) : QWidget(parent) {
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
}

void QrWidget::setText(const QString& text) {
    if (text_ != text) {
        text_ = text;
        update();
    }
}

void QrWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    p.setPen(QPen(QColor(255, 255, 255, 24), 1.0));
    p.setBrush(QColor("#F5F5F7"));
    p.drawRoundedRect(rect().adjusted(1, 1, -1, -1), 16, 16);

    if (text_.isEmpty()) {
        p.setPen(QColor("#636366"));
        p.drawText(rect(), Qt::AlignCenter, "No URI");
        return;
    }

    const QByteArray utf8 = text_.toUtf8();
    QRcode* qr = QRcode_encodeString(utf8.constData(), 0, QR_ECLEVEL_M, QR_MODE_8, 1);
    if (!qr) {
        p.setPen(QColor("#FF453A"));
        p.drawText(rect(), Qt::AlignCenter, "QR Error");
        return;
    }

    p.setRenderHint(QPainter::Antialiasing, false);
    const int margin = 16;
    const int avail = qMin(width(), height()) - margin * 2;
    const float cell = static_cast<float>(avail) / static_cast<float>(qr->width);
    const float ox = (width() - cell * qr->width) * 0.5f;
    const float oy = (height() - cell * qr->width) * 0.5f;

    p.setBrush(QColor("#161618"));
    for (int y = 0; y < qr->width; ++y) {
        for (int x = 0; x < qr->width; ++x) {
            if (qr->data[y * qr->width + x] & 1) {
                p.drawRect(QRectF(ox + x * cell, oy + y * cell, cell + 0.25f, cell + 0.25f));
            }
        }
    }

    QRcode_free(qr);
}
