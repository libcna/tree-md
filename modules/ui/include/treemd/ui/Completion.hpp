#pragma once

#include "treemd/ui/Ui.hpp"

namespace treemd::ui
{
    /// A small list below the caret with what could be meant by the letters typed so far. It never has the focus: the
    /// editor hands it the keys it wants. It is a widget over the others in the window and no window of its own.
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
        /// coordinates of @p owner. Without choices the list is hidden.
        void show(QWidget& owner, const QRect& line, std::vector<Choice> choices);
        void hide();
        [[nodiscard]] bool isShown() const;
        /// The list, for as long as it is shown.
        [[nodiscard]] QWidget* widget() const;
        void move(int by);
        [[nodiscard]] const std::vector<Choice>& choices() const { return choices_; }
        [[nodiscard]] const Choice& chosen() const { return choices_[chosen_]; }

    private:
        class List;
        std::function<void(const Choice&)> choose_;
        std::vector<Choice> choices_;
        std::size_t chosen_ = 0;
        QPointer<List> list_;
    };
}
