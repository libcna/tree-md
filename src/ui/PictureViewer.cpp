#include "ui/PictureViewer.hpp"

#include <algorithm>

#include <CNAUI/scene/image/ImageView.hpp>

namespace treemd::ui
{
    PictureViewer::PictureViewer(std::shared_ptr<scene::image::Image> image, double width, std::function<void()> closed) : image_(std::move(image)), width_(width), closed_(std::move(closed))
    {
        setManaged(false); // it lies over the parts of the window and takes no room from them
        getStyleClass().add("picture-viewer");
        setCursor(scene::Cursor::HAND);
        setFocusTraversable(true);
        auto view = std::make_shared<scene::image::ImageView>(image_);
        view->setPreserveRatio(true);
        view->setSmooth(true);
        view_ = view;
        getChildren().add(view);
        setOnMouseClicked([this](MouseEvent& event) {
            event.consume();
            close();
        });
        addEventFilter(scene::input::ScrollEvent::SCROLL, [](scene::input::ScrollEvent& event) { event.consume(); });
        addEventFilter(KeyEvent::KEY_PRESSED, [this](KeyEvent& event) {
            if (event.getCode().isModifierKey())
                return;
            event.consume();
            close();
        });
    }

    void PictureViewer::showOver(Pane& window)
    {
        window_ = &window;
        window.getChildren().add(shared_from_this());
        const auto changed = [this](const auto&, const double&, const double&) { place(); };
        listeners_.emplace_back(window.widthProperty().addListener(changed));
        listeners_.emplace_back(window.heightProperty().addListener(changed));
        place();
        requestFocus();
    }

    void PictureViewer::place()
    {
        const double width = window_->getWidth(), height = window_->getHeight(), margin = px(24);
        constexpr double MOST = 4; // times its own size: an icon stays recognizable
        const double ratio = image_->getHeight() / std::max(1.0, image_->getWidth());
        const double wide = std::max(1.0, std::min({width - 2 * margin, (height - 2 * margin) / std::max(ratio, 0.0001), width_ * MOST}));
        std::static_pointer_cast<scene::image::ImageView>(view_)->setFitWidth(wide);
        resizeRelocate(0, 0, width, height);
        requestLayout();
    }

    void PictureViewer::close()
    {
        if (window_ == nullptr)
            return;
        listeners_.clear();
        Pane* const window = std::exchange(window_, nullptr);
        // This may be what is called, so it goes a moment later.
        application::Platform::runLater([self = shared_from_this()] {});
        window->getChildren().remove(shared_from_this());
        if (closed_)
            closed_();
    }
}
