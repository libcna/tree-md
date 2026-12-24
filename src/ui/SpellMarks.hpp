#pragma once

#include "core/Spelling.hpp"
#include "ui/Ui.hpp"

namespace cnaui::scene::shape
{
    class Path;
}

namespace treemd::ui
{
    /// Underlines wrong words in a text area. It lies over the text area and has the same size; the mouse goes through it.
    class SpellMarks : public Pane, private Deferred
    {
    public:
        /// @p paste does what the item of the menu says; there the user chooses between it and the plain text.
        SpellMarks(Host& host, TextArea& editor, std::function<void()> paste);
        ~SpellMarks() override { retire(); }
        /// Marks nothing while it is off, as in protected notes.
        void setOn(bool on);
        /// Looks at the text again, in the next frame.
        void ask();
        /// Selects the next wrong word behind the caret and offers what could be meant; false if there is none.
        bool next();

    private:
        void update();
        [[nodiscard]] std::string wordAt(const WordPlace& place) const;
        /// The wrong word that the place in the text belongs to.
        [[nodiscard]] std::optional<WordPlace> mistakeAt(std::size_t place);
        void showMenu(const std::optional<WordPlace>& mistake, double screenX, double screenY);

        Host& host_;
        TextArea& editor_;
        std::function<void()> paste_;
        std::shared_ptr<scene::shape::Path> lines_;
        std::shared_ptr<ContextMenu> menu_;
        bool on_ = true, asked_ = false;
    };
}
