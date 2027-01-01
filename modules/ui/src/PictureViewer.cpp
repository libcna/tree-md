#include "treemd/ui/PictureViewer.hpp"

#include <algorithm>

#include <QKeyEvent>
#include <QPainter>
#include <QWheelEvent>

namespace treemd::ui
{
    PictureViewer::PictureViewer(QWidget* window, const QImage& image, double width, std::function<void()> closed) : QWidget(window), image_(image), width_(width), closed_(std::move(closed))
    {
        setClass(this, "picture-viewer");
        setCursor(Qt::PointingHandCursor);
        setFocusPolicy(Qt::StrongFocus);
        window->installEventFilter(this);
        setGeometry(window->rect());
        show();
        raise();
        setFocus();
    }

    QRect PictureViewer::place() const
    {
        const double margin = px(24);
        constexpr double MOST = 4; // times its own size: an icon stays recognizable
        const double ratio = image_.height() / std::max(1.0, static_cast<double>(image_.width()));
        const double wide = std::max(1.0, std::min({width() - 2 * margin, (height() - 2 * margin) / std::max(ratio, 0.0001), width_ * MOST})), high = std::max(1.0, wide * ratio);
        return QRectF((width() - wide) / 2, (height() - high) / 2, wide, high).toRect();
    }

    void PictureViewer::paintEvent(QPaintEvent*)
    {
        QPainter painter(this);
        painter.fillRect(rect(), QColor(16, 18, 22, 224));
        const QRect box = place();
        const QSize size = (QSizeF(box.size()) * devicePixelRatioF()).toSize();
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        if (size.width() < image_.width()) // made smaller from all of its pixels, not only from some
            painter.drawImage(box, image_.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
        else
            painter.drawImage(box, image_);
    }

    void PictureViewer::end()
    {
        if (isHidden())
            return;
        parentWidget()->removeEventFilter(this);
        hide();
        deleteLater(); // this may be what is called
        if (closed_)
            std::exchange(closed_, {})();
    }

    void PictureViewer::mousePressEvent(QMouseEvent* event) { event->accept(); }
    void PictureViewer::mouseReleaseEvent(QMouseEvent* event)
    {
        event->accept();
        end();
    }
    void PictureViewer::wheelEvent(QWheelEvent* event) { event->accept(); }

    bool PictureViewer::event(QEvent* event)
    {
        // The keys of the menu do nothing behind the picture; they close it as all others do.
        if (event->type() == QEvent::ShortcutOverride)
        {
            event->accept();
            return true;
        }
        return QWidget::event(event);
    }

    void PictureViewer::keyPressEvent(QKeyEvent* event)
    {
        event->accept();
        switch (event->key())
        {
        case Qt::Key_Shift:
        case Qt::Key_Control:
        case Qt::Key_Alt:
        case Qt::Key_AltGr:
        case Qt::Key_Meta: return;
        default: end();
        }
    }

    bool PictureViewer::eventFilter(QObject* watched, QEvent* event)
    {
        if (watched == parentWidget() && event->type() == QEvent::Resize)
            setGeometry(parentWidget()->rect());
        return QWidget::eventFilter(watched, event);
    }
}
