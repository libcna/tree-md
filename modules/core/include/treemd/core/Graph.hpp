#pragma once

#include <string>
#include <vector>

#include "treemd/core/Store.hpp"

namespace treemd::core
{
    /// Notes and the links between them, with a place in the plane for each note.
    struct NoteGraph
    {
        struct Node
        {
            Id id = 0;
            Id treeId = 0;
            std::string title;
            int links = 0; ///< from it and to it
            double x = 0, y = 0;
            bool isRoot = false; ///< no note, but what the notes without a parent hang on: each tree has one, and its id is 0
        };
        struct Edge
        {
            int from = 0, to = 0;  ///< in nodes
            bool isLink = true;    ///< else the first is the parent of the second
        };
        std::vector<Node> nodes;
        std::vector<Edge> edges;
        int leftOut = 0; ///< notes that would be too many; those with the fewest links or, around a note, the farthest

        /// Moves the notes towards places where linked ones are near and the others apart. False once they rest.
        bool step();
        [[nodiscard]] bool isResting() const { return heat_ <= 0; }

    private:
        double heat_ = 1;
    };

    struct GraphWish
    {
        enum class Scope
        {
            Around, ///< a note, and those that are so many steps from it as depth says
            Tree,
            All
        };
        Scope scope = Scope::Tree;
        Id note = 0; ///< the one in the middle for Around; it is never left out
        Id tree = 0;
        bool parents = false; ///< also lines from parents to children, and from "Root" to the notes without a parent
        int most = 600;       ///< notes
        static constexpr int USUAL_DEPTH = 2, MOST_DEPTH = 20;
        /// For Around: 1 is the note with those that have a line to it, 2 also those that have one to these, and so on.
        int depth = USUAL_DEPTH;
    };
    [[nodiscard]] NoteGraph noteGraph(Store& store, const GraphWish& wish);
}
