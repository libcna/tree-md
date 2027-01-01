#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "treemd/core/Store.hpp"

namespace treemd::core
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
        /// moved or removed in another way since; that change is forgotten then. Also a place among the same siblings that it got in
        /// another way is left to it.
        std::vector<Id> undo() { return go(done_, undone_, true); }
        /// Does again what was taken back last. Throws ModelError as undo() does, and if notes would go into the trash that did not
        /// the first time.
        std::vector<Id> redo() { return go(undone_, done_, false); }

    private:
        /// Where a note is. By UUIDs: the number of a note or a tree that is gone may be given to another one.
        struct Place
        {
            std::string note, title, tree, parent; ///< without a parent for a root
            bool isInTrash = false;
            bool isBelowProtected = false; ///< it may go back there, though no other note can be put below the parent
            /// All that have the same parent, with the note itself; none in the trash. The notes of a change share it.
            std::shared_ptr<const std::vector<std::string>> siblings;
            int index = 0; ///< in it
        };
        struct Change
        {
            std::string name;
            std::vector<Place> before, after;
            std::set<std::string> trashed; ///< those that went into the trash, with all that was below them
        };
        static constexpr std::size_t MOST = 100; ///< changes that are remembered
        [[nodiscard]] std::vector<Place> placesOf(const std::vector<Id>& notes);
        /// Whether the note stands before others that it stood behind, or the other way round. Notes that came or went do not count.
        [[nodiscard]] static bool hasOtherOrder(const Place& before, const Place& now);
        /// @p waiting are notes that are put after this one, and so are not where they belong yet.
        void put(const Place& place, const std::set<std::string>& waiting);
        bool record(const std::string& verb, const std::vector<Id>& notes, const std::function<void()>& change);
        std::vector<Id> go(std::vector<Change>& from, std::vector<Change>& to, bool isBack);

        Store& store_;
        std::vector<Change> done_, undone_;
    };
}
