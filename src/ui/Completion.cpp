#include "ui/Completion.hpp"

#include <algorithm>

namespace treemd::ui
{
    void Completion::show(Node& owner, const geometry::Bounds& line, std::vector<Choice> choices, const Settings& settings)
    {
        if (choices.empty() || owner.getScene() == nullptr)
        {
            hide();
            return;
        }
        choices_ = std::move(choices);
        chosen_ = 0;
        auto rows = std::make_shared<VBox>();
        rows->getStyleClass().add("completion");
        for (std::size_t i = 0; i < choices_.size(); ++i)
        {
            auto row = std::make_shared<HBox>(px(14), std::make_shared<Label>(choices_[i].title), styledLabel(choices_[i].detail, "dim small"));
            row->getStyleClass().add("completion-row");
            row->setAlignment(Pos::CENTER_LEFT);
            row->setOnMousePressed([this, i](MouseEvent& event) {
                event.consume();
                choose_(Choice(choices_[i]));
            });
            rows->getChildren().add(row);
        }
        auto popup = std::make_shared<stage::Popup>();
        popup->setAutoHide(true);
        popup->setHideOnEscape(false); // the editor has to know about it
        popup->getScene()->getStylesheets().setAll(stylesheet(settings)); // a popup has a scene of its own
        popup->getContent().add(rows);
        popup->getScene()->getRoot()->applyCss();

        // The list has to stay inside of the window: for a part beyond its edge CNAUI opens a window of the system, and
        // while there is one, the letters that the user types get lost.
        constexpr double SHADOW = 14;
        const double width = rows->prefWidth(-1), height = rows->prefHeight(-1);
        double x = line.getMinX(), y = line.getMaxY() + 3;
        if (y + height + SHADOW > owner.getScene()->getHeight() && line.getMinY() - 3 - height - SHADOW > 0)
            y = line.getMinY() - 3 - height;
        x = std::max(0.0, std::min(x, owner.getScene()->getWidth() - width - SHADOW));
        const geometry::Point2D place = owner.localToScreen(owner.sceneToLocal(geometry::Point2D(x, y)));

        hide();
        rows_ = std::move(rows);
        popup_ = std::move(popup);
        mark();
        popup_->show(owner, place.getX(), place.getY());
    }

    void Completion::hide()
    {
        if (popup_)
            popup_->hide();
        // What was clicked may be inside of it.
        application::Platform::runLater([popup = std::move(popup_)] {});
        popup_ = nullptr;
    }

    void Completion::move(int by)
    {
        const auto count = static_cast<int>(choices_.size());
        chosen_ = static_cast<std::size_t>((static_cast<int>(chosen_) + by + count) % count);
        mark();
    }

    void Completion::mark()
    {
        for (std::size_t i = 0; i < choices_.size(); ++i)
        {
            auto& classes = rows_->getChildren().get(static_cast<int>(i))->getStyleClass();
            classes.remove("completion-chosen");
            if (i == chosen_)
                classes.add("completion-chosen");
        }
    }
}
