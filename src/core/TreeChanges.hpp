#pragma once

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "core/Store.hpp"

namespace treemd
{
    /// Moves notes in the trees and puts them into the trash, one or many at once, and takes that back step by step. What was
    /// done is remembered as long as this object lives, and not in the vault.
    ///
    /// Notes that are given together are done together or not at all. Those below another one of them go with it, and the
    /// others keep their order; they are to be given in that of the tree.
    class TreeChanges
    {
    public:
        explicit TreeChanges(Store& store) : store_(store) {}

        enum class Step
        {
            Up,
            Down,
            Indent, ///< below the sibling before them
            Outdent ///< behind their parent
        };
        /// By one place. A note that has no place to go to stays. False if none has moved.
        bool move(const std::vector<Id>& notes, Step step);
        /// Before one of the notes below @p parentId, or to the end of them. Throws ModelError as Store::moveNote() does.
        bool moveTo(const std::vector<Id>& notes, Id treeId, std::optional<Id> parentId, std::optional<Id> before = std::nullopt);
        /// Throws ModelError if one of the notes is protected.
        void trash(const std::vector<Id>& notes);
        /// Those that are not below another one of them.
        [[nodiscard]] std::vector<Id> topmost(const std::vector<Id>& notes);

        /// What undo() would take back, such as "move 'Title'"; empty if there is nothing.
        [[nodiscard]] std::string undoName() const { return done_.empty() ? std::string() : done_.back().name; }
        [[nodiscard]] std::string redoName() const { return undone_.empty() ? std::string() : undone_.back().name; }
        /// Takes the last change back and returns its notes. Throws ModelError if that cannot be done, as one of the notes was
        /// moved or removed in another way since; that change is forgotten then.
        std::vector<Id> undo() { return go(done_, undone_, true); }
        /// Does again what was taken back last.
        std::vector<Id> redo() { return go(undone_, done_, false); }

    private:
        /// Where a note is. By UUIDs: the number of a note or a tree that is gone may be given to another one.
        struct Place
        {
            std::string note, title, tree, parent; ///< without a parent for a root
            bool isInTrash = false;
            bool isBelowProtected = false; ///< it may go back there, though no other note can be put below the parent
            std::optional<Id> behind;      ///< the sibling before it
            int index = 0;                 ///< among its siblings
        };
        struct Change
        {
            std::string name;
            std::vector<Place> before, after;
        };
        static constexpr std::size_t MOST = 100; ///< changes that are remembered
        [[nodiscard]] Place placeOf(Id note);
        void put(const Place& place);
        bool record(const std::string& verb, const std::vector<Id>& notes, const std::function<void()>& change);
        std::vector<Id> go(std::vector<Change>& from, std::vector<Change>& to, bool isBack);

        Store& store_;
        std::vector<Change> done_, undone_;
    };
}
