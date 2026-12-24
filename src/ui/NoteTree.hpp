#pragma once

#include <map>

#include "ui/Ui.hpp"

namespace treemd::ui
{
    /// The panel at the left: a button that chooses the tree, and the notes of that tree as a tree view.
    /// Selecting a note shows it; the buttons below and the menu of a note move, add and remove notes.
    class NoteTree : public VBox
    {
    public:
        using NotePtr = std::shared_ptr<NoteInfo>;
        using Item = std::shared_ptr<TreeItem<NotePtr>>;

        explicit NoteTree(Host& host);

        /// Reads the trees and the notes again and keeps what was selected.
        void reload();
        /// The tree whose notes are shown; 0 if the vault has no tree.
        [[nodiscard]] Id treeId() const { return treeId_; }
        void showTree(Id treeId);
        /// Called when the trees were read again or another one is shown.
        void setOnTreeShown(std::function<void()> action) { onTreeShown_ = std::move(action); }
        /// Selects a note, in whichever tree it is, without opening it again. Nothing is selected for an empty id.
        void select(std::optional<Id> noteId);
        [[nodiscard]] std::optional<Id> selected() const;
        void focusTree() { view_->requestFocus(); }

        /// Where a note that is dragged on the row of another one goes.
        enum class Drop
        {
            Before,
            Into, ///< the last note below it
            Behind
        };
        void drop(Id moved, Id target, Drop where);
        /// The menu that opens next means this note, whose row is @p cell. The note is neither selected nor opened.
        void pointAt(Id noteId, const std::shared_ptr<Node>& cell);

    private:
        void rebuildTreeMenu();
        void rebuildNotes();
        [[nodiscard]] std::shared_ptr<ContextMenu> noteMenu();

        Host& host_;
        Id treeId_ = 0;
        std::function<void()> onTreeShown_;
        std::optional<Id> pointed_, menuNote_; ///< for the next menu, and of the menu that is open
        std::weak_ptr<Node> pointedCell_;
        bool syncing_ = false; ///< the selection is being changed by the program
        std::shared_ptr<MenuButton> treeButton_;
        std::shared_ptr<TreeView<NotePtr>> view_;
        std::map<Id, Item> items_;
        std::vector<std::pair<Id, Id>> places_; ///< the notes that are shown, in their order, each with its parent
        std::vector<util::ScopedSubscription> watched_;
    };
}
