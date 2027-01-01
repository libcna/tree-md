#pragma once

#include "treemd/ui/Ui.hpp"

namespace treemd::ui
{
    /// Shows a picture as large as the window allows, over everything in it. A click or any key closes it. It deletes itself then.
    class PictureViewer : public QWidget
    {
    public:
        /// Covers @p window, also when that gets another size. @p width is how wide the picture is by itself; a small one is not
        /// enlarged without end. @p closed gives the focus back.
        PictureViewer(QWidget* window, const QImage& image, double width, std::function<void()> closed);
        /// Where the picture is, in this widget.
        [[nodiscard]] QRect place() const;

    protected:
        bool event(QEvent* event) override;
        void paintEvent(QPaintEvent* event) override;
        void mousePressEvent(QMouseEvent* event) override;
        void mouseReleaseEvent(QMouseEvent* event) override;
        void wheelEvent(QWheelEvent* event) override;
        void keyPressEvent(QKeyEvent* event) override;
        bool eventFilter(QObject* watched, QEvent* event) override;

    private:
        void end();
        QImage image_;
        double width_;
        std::function<void()> closed_;
    };
}
