#pragma once

#include <CNAUI/stage/Popup.hpp>

#include "ui/Ui.hpp"

namespace treemd::ui
{
    /// A small list below the caret with what could be meant by the letters typed so far. It never has the focus: the
    /// editor hands it the keys it wants.
    class Completion
    {
    public:
        struct Choice
        {
            std::string title, detail;
            std::string insertion; ///< what is written into the text
        };
        /// @p choose is called when a line is clicked.
        explicit Completion(std::function<void(const Choice&)> choose) : choose_(std::move(choose)) {}
        ~Completion() { hide(); }
        /// Shows the choices below the line that is being written, or above it if there is no room. @p line is in the
        /// coordinates of the scene. Without choices the list is hidden.
        void show(Node& owner, const geometry::Bounds& line, std::vector<Choice> choices, const Settings& settings);
        void hide();
        [[nodiscard]] bool isShown() const { return popup_ && popup_->isShowing(); }
        void move(int by);
        [[nodiscard]] const std::vector<Choice>& choices() const { return choices_; }
        [[nodiscard]] const Choice& chosen() const { return choices_[chosen_]; }

    private:
        void mark();
        std::function<void(const Choice&)> choose_;
        std::vector<Choice> choices_;
        std::size_t chosen_ = 0;
        std::shared_ptr<stage::Popup> popup_;
        std::shared_ptr<VBox> rows_;
    };
}
