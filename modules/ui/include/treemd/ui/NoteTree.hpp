#pragma once

#include <map>
#include <memory>

#include <QTreeWidget>

#include "treemd/ui/Widgets.hpp"

class QMenu;
class QMimeData;

namespace treemd::ui
{
    /// The panel at the left: a button that chooses the tree, and the notes of that tree as a tree view.
    /// Selecting a note shows it; the buttons below and the menu of a note move, add and remove notes. Several notes can be
    /// selected, which shows none of them: what can be done with many at once is done with all then.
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
        /// With several, the one that was chosen last.
        [[nodiscard]] std::optional<Id> selected() const;
        /// All that are selected, in the order of the tree.
        [[nodiscard]] std::vector<Id> selection() const;
        /// Shows the places of notes without opening them; several are selected.
        void reveal(const std::vector<Id>& notes);
        void focusTree();
        [[nodiscard]] bool hasTreeFocus() const;

        /// Where a note that is dragged on the row of another one goes.
        enum class Drop
        {
            Before,
            Into, ///< the last note below it
            Behind
        };
        void drop(const std::vector<Id>& moved, Id target, Drop where);
        /// Tells the user where notes are that were moved, and how to take it back.
        static void tellPlace(Host& host, const std::vector<Id>& moved);
        /// What notes are while they are dragged: links to them for a text, and their numbers for this panel.
        [[nodiscard]] std::unique_ptr<QMimeData> contentOf(const std::vector<Id>& notes) const;
        /// The notes that are dragged; none if they are not of this panel. In another window, which shows another vault, the
        /// numbers would mean other notes.
        [[nodiscard]] std::vector<Id> notesIn(const QMimeData& content) const;

    private:
        class View;
        void rebuildTreeMenu();
        void rebuildNotes();
        /// Selects several notes, as far as they are in this tree, without opening one.
        void selectAll(const std::vector<Id>& notes);
        void showNote(QTreeWidgetItem* item, const treemd::core::NoteInfo& note);
        /// The menu for a note, which is neither selected nor opened by it; or for all that are selected, if it is one of them.
        void showMenu(Id noteId, QPoint screen);
        void showMenuForAll(QPoint screen);
        /// For what is selected.
        void run(Host::Command command);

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
