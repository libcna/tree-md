#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>

#include "RemovedDirectory.hpp"
#include "treemd/core/Graph.hpp"
#include "treemd/core/utils/Utils.hpp"
#include "treemd/core/Vault.hpp"

using namespace treemd::core;
using namespace treemd::core::utils;

namespace
{
    class GraphTest : public ::testing::Test
    {
    protected:
        RemovedDirectory root{std::filesystem::temp_directory_path() / ("treemd-graph-" + newUuid())};
        Vault vault{root / "vault"};
        Store& store = vault.store();
        Id tree = store.createTree("T").id;
        Id add(const std::string& title, const std::string& text = {}, std::optional<Id> parent = {}, Id in = 0)
        {
            const Id id = store.createNote(in == 0 ? tree : in, parent, title).id;
            store.setContent(id, text);
            return id;
        }
        /// "a-b c-d": the lines by title.
        static std::set<std::string> lines(const NoteGraph& graph)
        {
            std::set<std::string> result;
            for (const auto& edge : graph.edges)
            {
                auto a = graph.nodes[static_cast<std::size_t>(edge.from)].title, b = graph.nodes[static_cast<std::size_t>(edge.to)].title;
                if (edge.isLink && b < a)
                    std::swap(a, b);
                result.insert(a + (edge.isLink ? "-" : ">") + b);
            }
            return result;
        }
        static double distance(const NoteGraph::Node& a, const NoteGraph::Node& b) { return std::hypot(a.x - b.x, a.y - b.y); }
    };
    using Lines = std::set<std::string>;
}

TEST_F(GraphTest, LinksBecomeLines)
{
    const Id a = add("a", "[[b]] [[B|x]] [[nowhere]] [[a]]"), b = add("b", "[[a]]"), c = add("c", "", a), d = add("d", "[[" + store.info(c)->uuid + "]]");
    const Id gone = add("gone", "[[a]]");
    store.trashNote(gone);
    const Id other = store.createTree("Other").id;
    const Id e = add("e", "[[d]]", {}, other);
    (void)b;
    (void)d;

    auto graph = noteGraph(store, {GraphWish::Scope::Tree, 0, tree});
    EXPECT_EQ(graph.nodes.size(), 4u);
    EXPECT_EQ(lines(graph), (Lines{"a-b", "c-d"}));
    graph = noteGraph(store, {GraphWish::Scope::Tree, 0, tree, true});
    EXPECT_EQ(lines(graph), (Lines{"a-b", "c-d", "a>c", "Root>a", "Root>b", "Root>d"}));
    EXPECT_EQ(std::ranges::count(graph.nodes, true, &NoteGraph::Node::isRoot), 1);
    EXPECT_EQ(graph.nodes.size(), 5u);
    graph = noteGraph(store, {GraphWish::Scope::All, 0, tree});
    EXPECT_EQ(graph.nodes.size(), 5u);
    EXPECT_EQ(lines(graph), (Lines{"a-b", "c-d", "d-e"}));
    graph = noteGraph(store, {GraphWish::Scope::Around, e});
    EXPECT_EQ(lines(graph), (Lines{"c-d", "d-e"}));
    EXPECT_TRUE(noteGraph(store, {GraphWish::Scope::Around, gone}).nodes.empty());

    graph = noteGraph(store, {GraphWish::Scope::All, a, tree, false, 2});
    EXPECT_EQ(graph.leftOut, 3);
    ASSERT_EQ(graph.nodes.size(), 2u);
    EXPECT_TRUE(graph.nodes[0].id == a || graph.nodes[1].id == a);
}

TEST_F(GraphTest, AroundANoteTheNearestStay)
{
    const Id middle = add("middle", "[[near]] [[hub]]");
    (void)add("near");
    (void)add("hub", "[[x]] [[y]] [[z]]");
    for (const char* title : {"x", "y", "z"})
        (void)add(title, "[[x]] [[y]] [[z]]");
    const auto graph = noteGraph(store, {GraphWish::Scope::Around, middle, tree, false, 3});
    EXPECT_EQ(graph.leftOut, 3);
    EXPECT_EQ(lines(graph), (Lines{"hub-middle", "middle-near"}));
}

TEST_F(GraphTest, TheDepthTellsHowFarAroundGoes)
{
    const Id a = add("a", "[[b]]"), below = add("below", "", a);
    (void)add("b", "[[c]]");
    (void)add("c", "[[d]]");
    (void)add("d", "[[a]] [[e]]");
    (void)add("e", "[[f]]");
    (void)add("f");
    const auto around = [&](Id note, int depth, bool parents = false) { return lines(noteGraph(store, {.scope = GraphWish::Scope::Around, .note = note, .parents = parents, .depth = depth})); };
    EXPECT_EQ(around(a, 1), (Lines{"a-b", "a-d"})) << "links to it count as those from it";
    EXPECT_EQ(around(a, 2), (Lines{"a-b", "a-d", "b-c", "c-d", "d-e"}));
    EXPECT_EQ(around(a, 3), (Lines{"a-b", "a-d", "b-c", "c-d", "d-e", "e-f"}));
    EXPECT_EQ(around(a, GraphWish::MOST_DEPTH), around(a, 3)) << "there is nothing farther away";
    // A line to a parent is a step, too, if these are shown.
    EXPECT_EQ(around(below, 2), Lines{});
    EXPECT_EQ(around(below, 1, true), (Lines{"Root>a", "a>below"}));
    EXPECT_EQ(around(below, 2, true), (Lines{"Root>a", "Root>b", "Root>d", "a>below", "a-b", "a-d"}));
}

TEST_F(GraphTest, NotesWithoutAParentHangOnTheRootOfTheirTree)
{
    const Id top = add("top"), child = add("child", "", top), below = add("below", "", child), other = store.createTree("Other").id;
    (void)store.createTree("Empty");
    (void)add("second");
    const Id abroad = add("abroad", "", {}, other);
    auto graph = noteGraph(store, {GraphWish::Scope::All, 0, tree, true});
    EXPECT_EQ(lines(graph), (Lines{"Root of T>top", "Root of T>second", "Root of Other>abroad", "top>child", "child>below"}));
    // It is no step from one note to another.
    graph = noteGraph(store, {GraphWish::Scope::Around, top, tree, true});
    EXPECT_EQ(lines(graph), (Lines{"Root>top", "top>child", "child>below"}));
    graph = noteGraph(store, {GraphWish::Scope::Around, abroad, tree, true});
    EXPECT_EQ(lines(graph), (Lines{"Root>abroad"}));
    // A note whose parent is left out does not hang on it, and it is not counted.
    graph = noteGraph(store, {GraphWish::Scope::Around, below, tree, true, 2});
    EXPECT_EQ(lines(graph), (Lines{"child>below"}));
    EXPECT_EQ(graph.leftOut, 1);
    graph = noteGraph(store, {GraphWish::Scope::Tree, 0, tree, true, 4});
    EXPECT_EQ(graph.leftOut, 0);
    EXPECT_EQ(graph.nodes.size(), 5u);
    while (graph.step())
    {
    }
    for (std::size_t i = 0; i < graph.nodes.size(); ++i)
        for (std::size_t j = i + 1; j < graph.nodes.size(); ++j)
            EXPECT_GT(distance(graph.nodes[i], graph.nodes[j]), 15);
}

TEST_F(GraphTest, LinkedNotesComeNearAndTheOthersApart)
{
    // Two groups without a link between them.
    for (const char* group : {"x", "y"})
        for (int i = 0; i < 6; ++i)
            add(group + std::to_string(i), i == 0 ? "" : std::string("[[") + group + "0]]");
    auto graph = noteGraph(store, {GraphWish::Scope::Tree, 0, tree});
    auto same = graph;
    int steps = 1;
    while (graph.step())
        ++steps;
    EXPECT_LT(steps, 1000);
    EXPECT_TRUE(graph.isResting());
    double linked = 0, others = 0;
    int pairs = 0;
    for (const auto& edge : graph.edges)
        linked += distance(graph.nodes[static_cast<std::size_t>(edge.from)], graph.nodes[static_cast<std::size_t>(edge.to)]) / static_cast<double>(graph.edges.size());
    for (std::size_t i = 0; i < graph.nodes.size(); ++i)
        for (std::size_t j = i + 1; j < graph.nodes.size(); ++j)
        {
            EXPECT_GT(distance(graph.nodes[i], graph.nodes[j]), 15) << "none lies on another";
            others += distance(graph.nodes[i], graph.nodes[j]);
            ++pairs;
        }
    EXPECT_LT(linked, others / pairs * 0.8);
    while (same.step())
    {
    }
    EXPECT_EQ(same.nodes.front().x, graph.nodes.front().x) << "the same picture each time";
    NoteGraph none;
    EXPECT_FALSE(none.step());
}
