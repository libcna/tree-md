// Several notes that are selected in the tree, and moves that are taken back.
#include <QMenuBar>
#include <QTreeWidget>

#include "WindowFixture.hpp"
#include "treemd/ui/NoteTree.hpp"

using namespace treemd;
using namespace treemd::test;

using Titles = std::vector<std::string>;

namespace
{
    class ManyNotesTest : public WindowTest
    {
    protected:
        [[nodiscard]] NoteTree* tree() const { return first<NoteTree>(window); }
        /// The titles of what is selected.
        [[nodiscard]] Titles chosen() const
        {
            Titles names;
            for (const Id id : tree()->selection())
                names.push_back(store().info(id)->title);
            return names;
        }
        /// "A(B C) D" for the notes of the first tree.
        std::string shape(std::optional<Id> parent = std::nullopt) const
        {
            std::string text;
            for (const auto& note : store().children(treeId(), parent))
                text += (text.empty() ? "" : " ") + note.title + (note.childCount > 0 ? "(" + shape(note.id) + ")" : "");
            return text;
        }
        void clickNote(const std::string& title, Qt::KeyboardModifiers modifiers = Qt::NoModifier) const { click(find(tree(), title), Qt::LeftButton, modifiers); }
        [[nodiscard]] static Qt::KeyboardModifiers shift() { return Qt::ShiftModifier; }

        Id a = 0, b = 0, c = 0, d = 0;
        void SetUp() override
        {
            WindowTest::SetUp();
            store().trashNote(store().children(treeId(), std::nullopt).front().id); // "Welcome"
            a = add("A"), b = add("B"), c = add("C"), d = add("D");
        }
    };
}

TEST_F(ManyNotesTest, NotesAreSelectedWithTheMouseAndTheKeys)
{
    clickNote("A");
    ASSERT_EQ(page()->noteId(), a);
    clickNote("C", shift());
    EXPECT_EQ(chosen(), (Titles{"A", "B", "C"}));
    EXPECT_EQ(page()->noteId(), a) << "several notes are not opened";
    clickNote("B", ctrl(true));
    EXPECT_EQ(chosen(), (Titles{"A", "C"}));
    clickNote("D", ctrl(true));
    EXPECT_EQ(chosen(), (Titles{"A", "C", "D"}));
    EXPECT_EQ(tabs(), (Titles{"A"})) << "Ctrl alone opens a tab";
    // What is selected stays through a refresh, though A is shown.
    window->notesChanged();
    settle();
    EXPECT_EQ(chosen(), (Titles{"A", "C", "D"}));
    key(Qt::Key_Escape);
    EXPECT_EQ(chosen(), (Titles{"D"}));
    EXPECT_EQ(page()->noteId(), d);

    key(Qt::Key_Up, shift());
    EXPECT_EQ(chosen(), (Titles{"C", "D"}));
    key(Qt::Key_A, ctrl());
    EXPECT_EQ(chosen(), (Titles{"A", "B", "C", "D"}));
    clickNote("B");
    EXPECT_EQ(chosen(), (Titles{"B"}));
    EXPECT_EQ(page()->noteId(), b);
    // Opened from elsewhere.
    clickNote("C", shift());
    show(d);
    EXPECT_EQ(chosen(), (Titles{"D"}));
    clickNote("C", shift());
    EXPECT_EQ(chosen(), (Titles{"C", "D"})) << "from the note that is shown, not from the last click";
    clickNote("A", shift());
    EXPECT_EQ(chosen(), (Titles{"A", "B", "C", "D"}));
    key(Qt::Key_End, shift());
    EXPECT_EQ(chosen(), (Titles{"D"}));
}

TEST_F(ManyNotesTest, WhatIsHiddenIsNotSelected)
{
    const Id x = add("X", {}, a);
    (void)x;
    clickNote("X");
    clickNote("C", shift());
    EXPECT_EQ(chosen(), (Titles{"X", "B", "C"}));
    store().setExpanded(a, false);
    first<QTreeWidget>(tree())->topLevelItem(0)->setExpanded(false);
    settle();
    EXPECT_EQ(chosen(), (Titles{"B", "C"}));
}

TEST_F(ManyNotesTest, AllAreMovedAndTakenBack)
{
    clickNote("B");
    clickNote("C", shift());
    key(Qt::Key_Up, alt());
    EXPECT_EQ(shape(), "B C A D");
    EXPECT_EQ(chosen(), (Titles{"B", "C"}));
    key(Qt::Key_Down, alt());
    key(Qt::Key_Right, alt());
    EXPECT_EQ(shape(), "A(B C) D");
    key(Qt::Key_Z, ctrl());
    EXPECT_EQ(shape(), "A B C D");
    EXPECT_EQ(chosen(), (Titles{"B", "C"}));
    key(Qt::Key_Z, ctrl());
    EXPECT_EQ(shape(), "B C A D");
    key(Qt::Key_Y, ctrl());
    key(Qt::Key_Z, ctrl(true));
    EXPECT_EQ(shape(), "A(B C) D");
    EXPECT_TRUE(find(tree(), "B")) << "A is open";
    for (int i = 0; i < 4; ++i)
        key(Qt::Key_Z, ctrl());
    EXPECT_EQ(shape(), "A B C D");
    EXPECT_TRUE(shows("No note was moved or deleted that could be brought back."));
}

TEST_F(ManyNotesTest, AllAreDragged)
{
    show(a);
    EXPECT_TRUE(drop(*tree()->contentOf({b, d}), find(tree(), "A"), 0));
    EXPECT_EQ(shape(), "A(B D) C");
    EXPECT_TRUE(shows("2 notes are below Notes / A now. Ctrl+Z in the tree takes it back."));
    clickNote("C");
    key(Qt::Key_Z, ctrl());
    EXPECT_EQ(shape(), "A B C D");
    const Shown top = find(tree(), "A");
    EXPECT_TRUE(drop(*tree()->contentOf({b, d}), top, 2 - top.box.height() / 2));
    EXPECT_EQ(shape(), "B D A C");
    EXPECT_FALSE(drop(*tree()->contentOf({b, d}), find(tree(), "D"), 0)) << "not onto one of them";
    EXPECT_EQ(shape(), "B D A C");
    EXPECT_EQ(str(tree()->contentOf({b, d})->text()), "[[B]]\n[[D]]");
}

TEST_F(ManyNotesTest, AllGoIntoTheTrashAndBack)
{
    add("X", {}, b);
    clickNote("B");
    clickNote("C", shift());
    clickNote("X", ctrl(true));
    clickNote("X", ctrl(true));
    answer([](QWidget* dialog) {
        EXPECT_TRUE(find(dialog, "Move 2 notes to the trash?"));
        EXPECT_TRUE(find(dialog, "The notes below them go with them. They can be restored from the trash."));
        press(dialog, "Cancel");
    });
    key(Qt::Key_Delete);
    EXPECT_EQ(shape(), "A B(X) C D");
    answerWith("Move to the trash");
    key(Qt::Key_Delete);
    EXPECT_EQ(shape(), "A D");
    clickNote("D");
    QAction* const undo = actionOf(first<QMenuBar>(window)->actions(), "Undo: delete 2 notes");
    ASSERT_NE(undo, nullptr);
    undo->trigger();
    settle();
    EXPECT_EQ(shape(), "A B(X) C D");
    EXPECT_EQ(chosen(), (Titles{"B", "C"}));

    // One without notes below it is not asked for, and comes back as well.
    show(d);
    clickNote("D");
    key(Qt::Key_Delete);
    EXPECT_EQ(shape(), "A B(X) C");
    clickNote("A");
    key(Qt::Key_Z, ctrl());
    EXPECT_EQ(shape(), "A B(X) C D");
    EXPECT_TRUE(shows("Taken back: delete 'D'. It is at Notes / D."));
    EXPECT_EQ(page()->noteId(), a) << "it is not opened";
}

TEST_F(ManyNotesTest, TheMenuIsForAllThatAreSelected)
{
    store().addTag(b, "old");
    clickNote("B");
    clickNote("C", shift());
    askForMenu(find(tree(), "C"));
    ASSERT_NE(openMenu(), nullptr);
    EXPECT_NE(actionOf(openMenu()->actions(), "2 notes"), nullptr);
    answer([](QWidget* dialog) {
        type("old, new thing");
        press(dialog, "OK");
    });
    chooseFromMenu("Add tags…");
    EXPECT_EQ(store().tags(b), (Titles{"new thing", "old"}));
    EXPECT_EQ(store().tags(c), (Titles{"new thing", "old"}));
    EXPECT_TRUE(shows("2 notes have new tags."));

    askForMenu(find(tree(), "C"));
    std::filesystem::create_directories(directory / "web");
    answerWithPath(directory / "web", "Select this folder");
    answer([](QWidget* dialog) {
        EXPECT_TRUE(find(dialog, "The web pages are ready."));
        press(dialog, "Cancel");
    });
    chooseFromMenu("Export as web pages…");
    EXPECT_TRUE(std::filesystem::exists(directory / "web" / "notes" / "pages" / "b.html"));
    EXPECT_FALSE(std::filesystem::exists(directory / "web" / "notes" / "pages" / "a.html"));

    // Beside them the menu is that of the note.
    askForMenu(find(tree(), "A"));
    ASSERT_NE(openMenu(), nullptr);
    EXPECT_EQ(actionOf(openMenu()->actions(), "2 notes"), nullptr);
    openMenu()->close();
}

TEST_F(ManyNotesTest, AProtectedNoteStopsAll)
{
    store().setProtected(c, true, false);
    clickNote("B");
    clickNote("C", shift());
    answer([](QWidget* dialog) {
        EXPECT_TRUE(find(dialog, "That did not work."));
        press(dialog, "OK");
    });
    key(Qt::Key_Delete);
    EXPECT_EQ(shape(), "A B C D");
}

TEST_F(ManyNotesTest, SeveralNotesGoToAnotherTree)
{
    const Id work = store().createTree("Work").id;
    window->notesChanged();
    settle();
    clickNote("B");
    clickNote("C", shift());
    answer([](QWidget* pane) {
        EXPECT_TRUE(find(pane, "Where should the 2 notes go? They become the last ones there."));
        clickText(pane, "Work");
        clickText(pane, "Move");
    });
    key(Qt::Key_F7);
    settle();
    EXPECT_EQ(shape(), "A D");
    EXPECT_EQ(tree()->treeId(), work);
    EXPECT_EQ(chosen(), (Titles{"B", "C"}));
    key(Qt::Key_Z, ctrl());
    settle();
    EXPECT_EQ(shape(), "A B C D");
    EXPECT_EQ(tree()->treeId(), treeId());
    EXPECT_EQ(chosen(), (Titles{"B", "C"}));
}
