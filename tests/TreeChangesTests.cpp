#include <gtest/gtest.h>

#include "treemd/core/Tasks.hpp"
#include "treemd/core/TreeChanges.hpp"

using namespace treemd::core;

namespace
{
    using Ids = std::vector<Id>;
    using Step = TreeChanges::Step;

    class TreeChangesTest : public ::testing::Test
    {
    protected:
        Store store{":memory:"};
        TreeChanges changes{store};
        Id one = store.createTree("One").id, two = store.createTree("Two").id;

        Id add(const std::string& title, std::optional<Id> parent = std::nullopt, Id tree = 0) { return store.createNote(tree == 0 ? one : tree, parent, title).id; }
        /// "A(B C) D" for the notes of a tree.
        std::string shape(Id tree, std::optional<Id> parent = std::nullopt)
        {
            std::string text;
            for (const auto& note : store.children(tree, parent))
                text += (text.empty() ? "" : " ") + note.title + (note.childCount > 0 ? "(" + shape(tree, note.id) + ")" : "");
            return text;
        }
        std::string shape() { return shape(one); }
    };
}

TEST_F(TreeChangesTest, AMoveIsTakenBackAndDoneAgain)
{
    const Id a = add("A"), b = add("B"), c = add("C"), x = add("X", a);
    EXPECT_TRUE(changes.undoName().empty());
    EXPECT_TRUE(changes.undo().empty());
    ASSERT_TRUE(changes.moveTo({b}, one, x));
    EXPECT_EQ(shape(), "A(X(B)) C");
    EXPECT_EQ(changes.undoName(), "move 'B'");
    ASSERT_TRUE(changes.moveTo({c}, one, std::nullopt, a));
    EXPECT_EQ(shape(), "C A(X(B))");
    EXPECT_EQ(changes.undo(), Ids{c});
    EXPECT_EQ(shape(), "A(X(B)) C");
    EXPECT_EQ(changes.redoName(), "move 'C'");
    EXPECT_EQ(changes.undo(), Ids{b});
    EXPECT_EQ(shape(), "A(X) B C");
    EXPECT_EQ(changes.redo(), Ids{b});
    EXPECT_EQ(changes.redo(), Ids{c});
    EXPECT_EQ(shape(), "C A(X(B))");
    EXPECT_TRUE(changes.redoName().empty());

    // What is new takes the place of what could be done again.
    changes.undo();
    EXPECT_TRUE(changes.move({a}, Step::Down));
    EXPECT_TRUE(changes.redoName().empty());
    // What changes nothing is no step.
    EXPECT_FALSE(changes.move({a}, Step::Down));
    EXPECT_FALSE(changes.moveTo({a}, one, std::nullopt));
    changes.undo();
    EXPECT_EQ(shape(), "A(X(B)) C");
}

TEST_F(TreeChangesTest, SeveralNotesKeepTheirOrder)
{
    const Id a = add("A"), b = add("B"), c = add("C"), d = add("D"), e = add("E");
    const Id x = add("X", b);
    // X goes with B, which it is below.
    EXPECT_EQ(changes.topmost({b, x, d}), (Ids{b, d}));
    ASSERT_TRUE(changes.moveTo({b, x, d}, one, std::nullopt, a));
    EXPECT_EQ(shape(), "B(X) D A C E");
    EXPECT_EQ(changes.undoName(), "move 2 notes");
    changes.undo();
    EXPECT_EQ(shape(), "A B(X) C D E");
    ASSERT_TRUE(changes.moveTo({a, c, e}, one, d));
    EXPECT_EQ(shape(), "B(X) D(A C E)");
    changes.undo();
    EXPECT_EQ(shape(), "A B(X) C D E");

    EXPECT_TRUE(changes.move({b, c}, Step::Up));
    EXPECT_EQ(shape(), "B(X) C A D E");
    EXPECT_FALSE(changes.move({b, c}, Step::Up)) << "both are at the top";
    EXPECT_TRUE(changes.move({b, c, e}, Step::Down));
    EXPECT_EQ(shape(), "A B(X) C D E") << "E is at the end and stays";
    EXPECT_TRUE(changes.move({b, c, e}, Step::Down));
    EXPECT_EQ(shape(), "A D B(X) C E");
    EXPECT_FALSE(changes.move({b, c, e}, Step::Down));
    changes.undo();
    EXPECT_TRUE(changes.move({b, c}, Step::Indent));
    EXPECT_EQ(shape(), "A(B(X) C) D E");
    EXPECT_TRUE(changes.move({b, c}, Step::Outdent));
    EXPECT_EQ(shape(), "A B(X) C D E");
    EXPECT_FALSE(changes.move({a, b}, Step::Indent)) << "there is none before them";
    EXPECT_FALSE(changes.move({a, e}, Step::Outdent));
    changes.undo();
    changes.undo();
    EXPECT_EQ(shape(), "A B(X) C D E");
}

TEST_F(TreeChangesTest, AllOrNothing)
{
    const Id a = add("A"), b = add("B"), c = add("C"), x = add("X", c);
    EXPECT_THROW((void)changes.moveTo({a, c}, one, x), ModelError) << "C cannot go below itself";
    EXPECT_EQ(shape(), "A B C(X)");
    store.setProtected(b, true, false);
    EXPECT_THROW(changes.trash({a, b}), ModelError);
    EXPECT_THROW((void)changes.moveTo({a}, one, b), ModelError);
    EXPECT_EQ(shape(), "A B C(X)");
    EXPECT_TRUE(changes.undoName().empty());
}

TEST_F(TreeChangesTest, TheTrashIsTakenBackToo)
{
    const Id a = add("A"), b = add("B"), c = add("C"), d = add("D"), x = add("X", b);
    (void)a;
    (void)x;
    changes.trash({b, d});
    EXPECT_EQ(shape(), "A C");
    EXPECT_EQ(changes.undoName(), "delete 2 notes");
    // What was made meanwhile does not take their place.
    store.createNote(one, std::nullopt, "New", 0);
    changes.undo();
    EXPECT_EQ(shape(), "New A B(X) C D");
    changes.redo();
    EXPECT_EQ(shape(), "New A C");
    // Out of the trash for good: there is nothing to bring back, and it does not stand in the way of what was before.
    store.restoreNote(b);
    store.trashNote(b);
    store.purgeNote(b);
    EXPECT_THROW((void)changes.undo(), ModelError);
    EXPECT_TRUE(changes.undoName().empty());
    changes.move({c}, Step::Up);
    EXPECT_EQ(changes.undoName(), "move 'C'");
}

TEST_F(TreeChangesTest, AMoveToAnotherTreeIsTakenBack)
{
    const Id a = add("A"), x = add("X", a), there = add("There", std::nullopt, two);
    Task task;
    task.noteId = x;
    task.title = "Dig";
    const Id dig = Tasks(store).save(task);
    ASSERT_TRUE(changes.moveTo({a}, two, there));
    EXPECT_EQ(shape(two), "There(A(X))");
    EXPECT_EQ(Tasks(store).task(dig)->treeId, two);
    changes.undo();
    EXPECT_EQ(shape(), "A(X)");
    EXPECT_EQ(shape(two), "There");
    EXPECT_EQ(Tasks(store).task(dig)->treeId, one);

    // A tree that is gone, and another one that may have got its number.
    changes.moveTo({a}, two, std::nullopt);
    store.deleteTree(one);
    (void)store.createTree("Three");
    EXPECT_THROW((void)changes.undo(), ModelError);
    EXPECT_EQ(shape(two), "There A(X)");
}

TEST_F(TreeChangesTest, WhatWasMovedInAnotherWayStays)
{
    const Id a = add("A"), b = add("B"), c = add("C");
    changes.moveTo({c}, one, a);
    store.moveNote(c, one, b);
    EXPECT_THROW((void)changes.undo(), ModelError);
    EXPECT_EQ(shape(), "A B(C)");
    // The place below the same parent may be another one.
    changes.moveTo({c}, one, a);
    store.createNote(one, a, "New", 0);
    changes.undo();
    EXPECT_EQ(shape(), "A(New) B(C)");
}

TEST_F(TreeChangesTest, ANoteGoesBackBelowAProtectedOne)
{
    const Id a = add("A"), x = add("X", a), y = add("Y", a), b = add("B");
    store.setProtected(a, true, false);
    ASSERT_TRUE(changes.moveTo({x}, one, b));
    EXPECT_THROW((void)changes.moveTo({x}, one, a), ModelError);
    changes.undo();
    EXPECT_EQ(shape(), "A(X Y) B");
    // Not if it was protected only afterwards: nobody would expect that.
    store.setProtected(a, false, false);
    changes.moveTo({y}, one, b);
    store.setProtected(a, true, false);
    EXPECT_THROW((void)changes.undo(), ModelError);
    EXPECT_EQ(shape(), "A(X) B(Y)");
}

TEST_F(TreeChangesTest, WhatWasMadeMeanwhileIsNotDeletedAgain)
{
    const Id a = add("A"), b = add("B", a);
    changes.trash({a});
    changes.undo();
    const Id made = add("New", b);
    EXPECT_THROW((void)changes.redo(), ModelError) << "nobody has asked for the new one to go";
    EXPECT_EQ(shape(), "A(B(New))");
    EXPECT_TRUE(changes.redoName().empty());
    // Less than before may go.
    changes.trash({a});
    changes.undo();
    EXPECT_EQ(shape(), "A(B(New))");
    store.moveNote(made, one, std::nullopt);
    changes.redo();
    EXPECT_EQ(shape(), "New");
    changes.undo();
    EXPECT_EQ(shape(), "A(B) New");
}

TEST_F(TreeChangesTest, AnOrderThatWasMadeInAnotherWayStays)
{
    const Id a = add("A"), b = add("B"), c = add("C"), d = add("D");
    ASSERT_TRUE(changes.move({a}, Step::Down));
    store.moveAmongSiblings(a, 1);
    EXPECT_EQ(shape(), "B C A D");
    EXPECT_THROW((void)changes.undo(), ModelError);
    EXPECT_EQ(shape(), "B C A D");
    EXPECT_TRUE(changes.undoName().empty());
    // The same below another parent, and for what is done again.
    add("X", d);
    ASSERT_TRUE(changes.moveTo({a}, one, d));
    store.moveAmongSiblings(a, -1);
    EXPECT_THROW((void)changes.undo(), ModelError);
    EXPECT_EQ(shape(), "B C D(A X)");
    ASSERT_TRUE(changes.move({c}, Step::Up));
    changes.undo();
    store.moveAmongSiblings(c, 1);
    EXPECT_THROW((void)changes.redo(), ModelError);
    EXPECT_EQ(shape(), "B D(A X) C");

    // Others that come or go are no other order.
    ASSERT_TRUE(changes.move({c}, Step::Up));
    store.createNote(one, std::nullopt, "New", 1);
    store.trashNote(d);
    EXPECT_EQ(shape(), "B New C");
    changes.undo();
    EXPECT_EQ(shape(), "B C New") << "behind the nearest one that is left of those before it";
    changes.redo();
    changes.undo();
    EXPECT_EQ(shape(), "B C New");
    (void)b;
}

TEST_F(TreeChangesTest, ANoteWhoseNeighbourIsGoneDoesNotJump)
{
    const Id a = add("A"), b = add("B");
    add("C");
    ASSERT_TRUE(changes.move({a}, Step::Down));
    store.trashNote(b);
    changes.undo();
    EXPECT_EQ(shape(), "A C");
    changes.redo();
    EXPECT_EQ(shape(), "A C") << "it was never behind C";
}

TEST_F(TreeChangesTest, WhatCameBetweenDoesNotStopTheNextStep)
{
    const Id a = add("A");
    add("B");
    add("C");
    ASSERT_TRUE(changes.move({a}, Step::Down));
    store.createNote(one, std::nullopt, "New", 1);
    EXPECT_EQ(shape(), "B New A C");
    ASSERT_TRUE(changes.move({a}, Step::Down));
    EXPECT_EQ(shape(), "B New C A");
    for (int i = 0; i < 2; ++i)
    {
        changes.undo();
        EXPECT_EQ(shape(), "B New A C");
        changes.undo();
        EXPECT_EQ(shape(), "A B New C");
        changes.redo();
        EXPECT_EQ(shape(), "B New A C") << "as it was before that step was taken back";
        changes.redo();
        EXPECT_EQ(shape(), "B New C A");
    }
    // Also if it comes between two steps back.
    changes.undo();
    store.createNote(one, std::nullopt, "Newer", 2);
    EXPECT_EQ(shape(), "B New Newer A C");
    changes.undo();
    changes.redo();
    EXPECT_EQ(shape(), "B New Newer A C");
    changes.redo();
    changes.undo();
    changes.undo();
    EXPECT_EQ(shape(), "A B New Newer C");
}

TEST_F(TreeChangesTest, OthersInAnotherOrderAreAskedAll)
{
    // Not only the one that stood right before it: it stood behind both of them.
    const Id a = add("A"), b = add("B"), x = add("X"), c = add("C");
    ASSERT_TRUE(changes.move({x}, Step::Down));
    store.moveAmongSiblings(a, 1);
    EXPECT_EQ(shape(), "B A C X");
    changes.undo();
    EXPECT_EQ(shape(), "B A X C");
    changes.redo();
    EXPECT_EQ(shape(), "B A C X");
    changes.undo();
    // Where no place is right for all of them, it is right for the most.
    ASSERT_TRUE(changes.move({x}, Step::Down));
    store.moveNote(c, one, std::nullopt, 0);
    EXPECT_EQ(shape(), "C B A X");
    changes.undo();
    EXPECT_EQ(shape(), "C B A X");
    (void)b;
}

TEST_F(TreeChangesTest, SeveralNotesGoBackAmongOthersInAnotherOrder)
{
    const Id a = add("A"), b = add("B"), c = add("C"), d = add("D"), e = add("E"), there = add("There", std::nullopt, two);
    ASSERT_TRUE(changes.moveTo({b, d}, one, std::nullopt, a));
    EXPECT_EQ(shape(), "B D A C E");
    store.moveNote(e, one, std::nullopt, 2);
    EXPECT_EQ(shape(), "B D E A C");
    changes.undo();
    EXPECT_EQ(shape(), "E A B C D");
    changes.redo();
    EXPECT_EQ(shape(), "B D E A C");
    changes.undo();
    ASSERT_TRUE(changes.moveTo({a, b, d}, two, there));
    store.moveAmongSiblings(e, 1);
    EXPECT_EQ(shape(), "C E");
    changes.undo();
    EXPECT_EQ(shape(), "C E A B D") << "D was behind all of them, and the others right behind E";
    (void)c;
}
