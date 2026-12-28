#pragma once

#include <map>
#include <memory>

#include <QTreeWidget>

#include "ui/Widgets.hpp"

class QMenu;
class QMimeData;

namespace treemd::ui
{
    /// The panel at the left: a button that chooses the tree, and the notes of that tree as a tree view.
    /// Selecting a note shows it; the buttons below and the menu of a note move, add and remove notes.
    class NoteTree : public QFrame
    {
    public:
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
        void focusTree();
        [[nodiscard]] bool hasTreeFocus() const;

        /// Where a note that is dragged on the row of another one goes.
        enum class Drop
        {
            Before,
            Into, ///< the last note below it
            Behind
        };
        void drop(Id moved, Id target, Drop where);
        /// What a note is while it is dragged: a link to it for a text, and its number for this panel.
        [[nodiscard]] std::unique_ptr<QMimeData> contentOf(Id note) const;
        /// The note that is dragged; 0 if it is none of this panel. In another window, which shows another vault, the number
        /// would mean another note.
        [[nodiscard]] Id noteIn(const QMimeData& content) const;

    private:
        class View;
        void rebuildTreeMenu();
        void rebuildNotes();
        void showNote(QTreeWidgetItem* item, const NoteInfo& note);
        /// The menu for a note, which is neither selected nor opened by it.
        void showMenu(Id noteId, QPoint screen);

        Host& host_;
        const QByteArray key_; ///< tells the notes that are dragged from this panel from those of others
        Id treeId_ = 0;
        std::function<void()> onTreeShown_;
        std::optional<Id> pointed_; ///< the note of the menu that is open
        bool syncing_ = false; ///< the selection is being changed by the program
        MenuButton* treeButton_ = nullptr;
        View* view_ = nullptr;
        std::map<Id, QTreeWidgetItem*> items_;
        std::vector<std::pair<Id, Id>> places_; ///< the notes that are shown, in their order, each with its parent
    };
}
