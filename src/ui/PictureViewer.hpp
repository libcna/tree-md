#pragma once

#include <CNAUI/scene/image/Image.hpp>

#include "ui/Ui.hpp"

namespace treemd::ui
{
    /// Shows a picture as large as the window allows, over everything in it. A click or any key closes it.
    class PictureViewer : public StackPane
    {
    public:
        /// @p width is how wide the picture is by itself; a small one is not enlarged without end. @p closed gives the
        /// focus back.
        PictureViewer(std::shared_ptr<scene::image::Image> image, double width, std::function<void()> closed);
        /// Covers @p window, also when that gets another size.
        void showOver(Pane& window);

    private:
        void place();
        void close();
        std::shared_ptr<scene::image::Image> image_;
        double width_;
        std::function<void()> closed_;
        std::shared_ptr<Node> view_;
        Pane* window_ = nullptr;
        std::vector<util::ScopedSubscription> listeners_;
    };
}
