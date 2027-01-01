#pragma once

#include "treemd/core/Spelling.hpp"
#include "treemd/ui/Ui.hpp"

class QMenu;
class QPlainTextEdit;

namespace treemd::ui
{
    using core::WordPlace;
    
    /// Underlines wrong words in a text field, and makes its menu: with what could be meant, and what can be done with the text.
    class SpellMarks : public QObject
    {
    public:
        /// @p paste does what the item of the menu says; there the user chooses between it and the plain text. The marks belong to
        /// the editor.
        SpellMarks(Host& host, QPlainTextEdit& editor, std::function<void()> paste);
        /// Marks nothing while it is off, as in protected notes.
        void setOn(bool on);
        /// Looks at the text again, after the present event.
        void ask();
        /// Selects the next wrong word behind the caret and offers what could be meant; false if there is none.
        bool next();

    protected:
        bool eventFilter(QObject* watched, QEvent* event) override;

    private:
        void update();
        [[nodiscard]] std::string wordAt(const WordPlace& place) const;
        /// The wrong word that the place in the text belongs to; a place is a byte.
        [[nodiscard]] std::optional<WordPlace> mistakeAt(std::size_t place);
        void showMenu(const std::optional<WordPlace>& mistake, QPoint screen);

        Host& host_;
        QPlainTextEdit& editor_;
        std::function<void()> paste_;
        QMenu* menu_;
        bool on_ = true, asked_ = false;
    };
}
