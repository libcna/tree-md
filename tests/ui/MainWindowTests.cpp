#include <unistd.h>

#include <chrono>
#include <thread>


#include <QClipboard>
#include <QListWidget>
#include <QSpinBox>
#include <QHelpEvent>
#include <QToolTip>
#include <QTreeWidget>

#include "WindowFixture.hpp"


#include "treemd/core/Help.hpp"
#include "treemd/core/Query.hpp"
#include "treemd/core/Inbox.hpp"
#include "treemd/core/Platform.hpp"
#include "treemd/ui/Clipboard.hpp"
#include "treemd/ui/Dialogs.hpp"
#include "treemd/ui/MarkdownView.hpp"
#include "treemd/ui/NoteTree.hpp"

using namespace treemd::core;
using namespace treemd::core::utils;
using namespace treemd::test;

using Titles = std::vector<std::string>;

TEST_F(WindowTest, StartsWithTheFirstNote)
{
    ASSERT_NE(window->currentPage(), nullptr);
    EXPECT_EQ(titleText(), "Welcome");
    EXPECT_EQ(tabs(), (Titles{"Welcome"}));
    EXPECT_TRUE(shows("Welcome to Tree MD")) << "the heading of the preview";
    EXPECT_EQ(str(window->windowTitle()), "Welcome – Tree MD");
}

TEST_F(WindowTest, ANewNoteIsWrittenAndSavedByItself)
{
    key(Qt::Key_N, ctrl());
    type("Můj zápis");
    key(Qt::Key_Return);
    type("- one");
    key(Qt::Key_Return);
    type("two");
    EXPECT_EQ(source(), "- one\n- two") << "Enter goes on with the list";
    EXPECT_TRUE(shows("Not saved yet"));
    wait(1200);
    EXPECT_TRUE(shows("Saved"));
    const auto note = store().note(page()->noteId());
    EXPECT_EQ(note->title, "Můj zápis");
    EXPECT_EQ(note->content, "- one\n- two");
    EXPECT_EQ(tabs(), (Titles{"Můj zápis"}));
}

TEST_F(WindowTest, TabsAreThereAgainAtTheNextStart)
{
    const Id a = add("A", "text a"), b = add("B", "text b"), c = add("C");
    show(a);
    show(b, true);
    show(c, true);
    show(b);
    page()->setMode(NotePage::Mode::Preview);
    page()->setDetailsShown(false);
    show(a);
    page()->setMode(NotePage::Mode::Edit);
    settle();
    append(" more");
    show(b);
    restart();

    EXPECT_EQ(tabs(), (Titles{"A", "B", "C"}));
    EXPECT_EQ(page()->noteId(), b) << "the tab that was shown";
    EXPECT_EQ(page()->mode(), NotePage::Mode::Preview);
    EXPECT_FALSE(page()->isDetailsShown());
    show(a);
    EXPECT_EQ(page()->mode(), NotePage::Mode::Edit);
    EXPECT_EQ(source(), "text a more");
}

TEST_F(WindowTest, DeletedNotesDoNotComeBackAsTabs)
{
    const Id a = add("A"), b = add("B");
    show(a);
    show(b, true);
    window->command(Host::Command::Trash, b);
    settle();
    EXPECT_EQ(tabs(), (Titles{"A"}));
    restart();
    EXPECT_EQ(tabs(), (Titles{"A"}));
}

TEST_F(WindowTest, TheTreeOpensNotes)
{
    const Id parent = add("Parent");
    const Id child = add("Child", {}, parent);
    clickText(window, "Child");
    EXPECT_EQ(page()->noteId(), child);
    EXPECT_EQ(tabs().size(), 1u) << "in the tab that is open";
    clickText(window, "Parent", ctrl());
    EXPECT_EQ(page()->noteId(), parent);
    EXPECT_EQ(tabs(), (Titles{"Child", "Parent"}));
}

TEST_F(WindowTest, ThePathLeadsToTheParents)
{
    const Id parent = add("Parent"), child = add("Child", {}, parent), leaf = add("Leaf", {}, child);
    show(leaf);
    const auto bar = styled<QWidget>(window, "breadcrumbs");
    for (const char* part : {"Notes", "Parent", "Child", "Leaf"})
        EXPECT_TRUE(find(bar, part)) << part;
    clickText(bar, "Parent");
    EXPECT_EQ(page()->noteId(), parent);
    EXPECT_FALSE(find(bar, "Leaf"));
    key(Qt::Key_F6); // to the tree
    key(Qt::Key_F6); // and back to the text
    key(Qt::Key_Left, alt());
    EXPECT_EQ(page()->noteId(), leaf);
    key(Qt::Key_Right, alt());
    EXPECT_EQ(page()->noteId(), parent);
}

TEST_F(WindowTest, SiblingsAreReordered)
{
    const Id a = add("A"), b = add("B");
    (void)a;
    show(b);
    key(Qt::Key_Up, alt());
    key(Qt::Key_Up, alt());
    Titles order;
    for (const auto& note : store().children(treeId(), std::nullopt))
        order.push_back(note.title);
    EXPECT_EQ(order, (Titles{"B", "Welcome", "A"}));

    // With the mouse: B on the lower edge of A.
    const auto cells = first<NoteTree>(window);
    const auto from = find(cells, "B"), to = find(cells, "A");
    ASSERT_TRUE(from && to);
    dropNote(b, to, to.box.height() / 2 - 2);
    order.clear();
    for (const auto& note : store().children(treeId(), std::nullopt))
        order.push_back(note.title);
    EXPECT_EQ(order, (Titles{"Welcome", "A", "B"}));
}

TEST_F(WindowTest, ANoteOfAnotherWindowIsNotMoved)
{
    const Id a = add("A"), b = add("B");
    const auto dropOnA = [&](const QMimeData& data) { return drop(data, find(first<NoteTree>(window), "A"), 0); };
    // Its number is that of B here, too.
    const auto foreign = first<NoteTree>(window)->contentOf({b});
    EXPECT_EQ(str(foreign->text()), "[[B]]") << "a field of any window takes the link";
    restart();
    EXPECT_FALSE(dropOnA(*foreign));
    EXPECT_FALSE(store().info(b)->parentId.has_value());

    QMimeData older; // as version 0.7.1 gives it
    older.setData("application/x-tree-md-note", QByteArray::number(static_cast<qlonglong>(b)));
    EXPECT_FALSE(dropOnA(older));
    EXPECT_FALSE(store().info(b)->parentId.has_value());

    EXPECT_TRUE(dropOnA(*first<NoteTree>(window)->contentOf({b})));
    EXPECT_EQ(store().info(b)->parentId, a);
}

TEST_F(WindowTest, ALinkOpensItsNote)
{
    const Id target = add("std::vector");
    show(add("A", "See [[std::vector]]."));
    clickText(page(), "std::vector");
    EXPECT_EQ(page()->noteId(), target);
}

TEST_F(WindowTest, AnAmbiguousLinkAsks)
{
    const Id parent = add("Parent");
    add("Same");
    const Id second = add("Same", {}, parent);
    show(add("A", "See [[Same]]."));
    answer([this](QWidget* pane) {
        EXPECT_TRUE(find(pane, "Notes / Same"));
        clickText(pane, "Notes / Parent / Same");
        clickText(pane, "Open");
    });
    clickText(preview(), "Same");
    EXPECT_EQ(page()->noteId(), second);
}

TEST_F(WindowTest, ALinkToTheOtherNoteOfTheSameNameDoesNotAsk)
{
    const Id parent = add("Parent"), other = add("copy on write", "the other one", parent);
    show(add("copy on write", "See [[copy on write|it]]."));
    clickText(page(), "it"); // a dialog would fail the test
    EXPECT_EQ(page()->noteId(), other);
}

TEST_F(WindowTest, ALinkToNothingOffersToCreateTheNote)
{
    show(add("A", "See [[New one]]."));
    const int before = store().noteCount();
    answerWith("Cancel");
    clickText(page(), "New one");
    EXPECT_EQ(store().noteCount(), before);
    // The link has put the name into the list of wanted notes already.
    answerWith("Create only");
    clickText(page(), "New one");
    EXPECT_EQ(titleText(), "New one");
    EXPECT_EQ(store().wantedNotes(treeId()).size(), 1u);
    // Without it there is only the one question.
    store().trashNote(page()->noteId());
    store().removeWanted(store().wantedNotes(treeId())[0].id);
    show(store().resolveLink("A").front().id);
    answerWith("Create");
    clickText(page(), "New one");
    EXPECT_EQ(titleText(), "New one");
}

TEST_F(WindowTest, WantedNotesAreAddedAndMade)
{
    add("std::vector");
    store().addAlias(add("Containers"), "std overview");
    menu("Wanted notes");
    settle();
    const auto name = field(window, "Name of a note to be made");
    ASSERT_NE(name, nullptr);
    type("std");
    EXPECT_TRUE(shows("Notes of this tree with similar names:"));
    EXPECT_TRUE(shows("std overview")) << "the alias by which it was found";
    type("::vector");
    EXPECT_TRUE(shows("There is a note of this name already."));
    answerWith("Cancel");
    key(Qt::Key_Return);
    EXPECT_TRUE(store().wantedNotes(treeId()).empty());
    EXPECT_EQ(str(name->text()), "std::vector") << "the user may write another one";
    name->selectAll();
    type("f(x) [draft]; a.b");
    EXPECT_TRUE(shows("No note of this tree is called so."));
    key(Qt::Key_Return);
    ASSERT_EQ(store().wantedNotes(treeId()).size(), 1u);
    EXPECT_EQ(str(name->text()), "");
    type("F(x) [draft]; a.b");
    EXPECT_TRUE(shows("This name is in the list already."));
    name->clear();
    settle();
    EXPECT_TRUE(shows("added by you"));
    clickText(window, "f(x) [draft]; a.b");
    clickText(window, "Create the note");
    settle();
    EXPECT_EQ(titleText(), "f(x) [draft]; a.b");
    EXPECT_TRUE(store().wantedNotes(treeId()).empty()) << "made from the list, so nobody asks";
}

TEST_F(WindowTest, ANoteIsWantedThoughAnotherOneIsCalledSo)
{
    const Id library = add("Library"), text = add("Text", "[[STL]] ");
    store().removeWanted(store().wantedNamed(treeId(), "STL")->id);
    store().addAlias(library, "STL");
    menu("Wanted notes");
    settle();
    const auto name = field(window, "Name of a note to be made");
    ASSERT_NE(name, nullptr);
    type("STL");
    EXPECT_TRUE(shows("A note has this name as an alias already."));
    answer([this, library](QWidget* dialog) {
        EXPECT_TRUE(find(dialog, "Do you want another note called 'STL'?"));
        EXPECT_TRUE(find(dialog, "'" + store().pathText(library) + "' has this name as an alias. Links to it lead there until the new note is made."));
        press(dialog, "Add to the list");
    });
    key(Qt::Key_Return);
    settle();
    ASSERT_TRUE(store().wantedNamed(treeId(), "STL"));
    EXPECT_EQ(str(name->text()), "");
    EXPECT_TRUE(shows("also an alias of 'Library'; added by you, linked in 1 note"));
    // It is there now, so nobody asks again.
    type("stl");
    EXPECT_TRUE(shows("This name is in the list already."));
    key(Qt::Key_Return);
    settle();
    EXPECT_EQ(store().wantedNotes(treeId()).size(), 1u);

    // Who writes a link is told where it leads.
    show(text);
    editor()->setFocus();
    editor()->moveCursor(QTextCursor::End);
    type("[[STL");
    settle();
    EXPECT_TRUE(shows("wanted note; leads to 'Library' for now"));
    key(Qt::Key_Escape);
    write("[[STL]]");

    // The note is made: not at all, beside the alias, and with it.
    const auto create = [this] {
        window->command(Host::Command::CreateWanted, store().wantedNamed(treeId(), "STL")->id);
        settle();
    };
    const int before = store().noteCount();
    answerWith("Cancel");
    create();
    EXPECT_EQ(store().noteCount(), before);
    ASSERT_TRUE(store().wantedNamed(treeId(), "STL"));
    answerWith("Create only");
    create();
    EXPECT_EQ(titleText(), "STL");
    EXPECT_EQ(store().aliases(library), std::vector<std::string>{"STL"});
    EXPECT_FALSE(store().wantedNamed(treeId(), "STL"));
    store().trashNote(page()->noteId());
    store().addWanted(treeId(), "STL", true);
    answer([this, library](QWidget* dialog) {
        EXPECT_TRUE(find(dialog, "'" + store().pathText(library) + "' has this name as an alias. If the alias is removed, links to the name lead to the new note. If it stays, they may ask which one is meant."));
        press(dialog, "Create and remove the alias");
    });
    create();
    EXPECT_EQ(titleText(), "STL");
    EXPECT_TRUE(store().aliases(library).empty());
    ASSERT_EQ(store().resolveLink("STL").size(), 1u);
    EXPECT_EQ(store().resolveLink("STL").front().id, page()->noteId());

    // Links lead to notes of all trees, so one of another tree is asked for, too.
    store().trashNote(page()->noteId());
    const Id elsewhere = store().createNote(store().createTree("Other tree").id, std::nullopt, "Shelf").id;
    store().addAlias(elsewhere, "STL");
    answer([this, elsewhere](QWidget* dialog) {
        EXPECT_TRUE(find(dialog, "'" + store().pathText(elsewhere) + "' has this name as an alias. If the alias is removed, links to the name lead to the new note. If it stays, they may ask which one is meant."));
        press(dialog, "Create and remove the alias");
    });
    create();
    EXPECT_EQ(titleText(), "STL");
    EXPECT_TRUE(store().aliases(elsewhere).empty());
    EXPECT_EQ(store().resolveLink("STL").size(), 1u);

    // A protected note keeps it.
    store().trashNote(page()->noteId());
    store().removeWanted(store().wantedNamed(treeId(), "STL")->id);
    store().addAlias(library, "STL");
    store().setProtected(library, true, false);
    store().addWanted(treeId(), "STL", true);
    answerWith("Create");
    create();
    EXPECT_EQ(titleText(), "STL");
    EXPECT_EQ(store().aliases(library), std::vector<std::string>{"STL"});
}

TEST_F(WindowTest, WantedNotesAreOrderedByNameOrTime)
{
    const auto put = [this](const std::string& name, const std::string& day) {
        store().addWanted(treeId(), name);
        store().database().run("UPDATE wanted_note SET created_at = ? WHERE title = ?", timeRange(day, nowMillis())->first, name);
    };
    put("Cherry", "2026-12-02");
    put("Apple", "2026-12-03");
    put("Banana", "2026-12-01");
    put("Damson", "2026-12-03");
    menu("Wanted notes");
    window->notesChanged();
    settle();
    const auto shown = [this] {
        std::vector<std::pair<double, std::string>> places;
        for (const std::string name : {"Apple", "Banana", "Cherry", "Damson"})
            if (const auto node = find(window, name))
                places.emplace_back(node.onScreen().y(), name);
        std::ranges::sort(places);
        std::string names;
        for (const auto& [y, name] : places)
            names += name[0];
        return names;
    };
    const auto choose = [this](const std::string& present, const std::string& wish) {
        const auto button = dynamic_cast<MenuButton*>(find(window, present).widget);
        ASSERT_NE(button, nullptr) << present;
        QAction* const item = actionOf(button->menu()->actions(), wish);
        ASSERT_NE(item, nullptr) << wish;
        item->trigger();
        settle();
    };
    EXPECT_EQ(shown(), "ABCD");
    EXPECT_TRUE(shows("added by you"));
    choose("By name", "Newest first");
    EXPECT_EQ(shown(), "ADCB") << "those of the same time by name";
    EXPECT_TRUE(shows("2026-12-01; added by you"));
    choose("Newest first", "Oldest first");
    EXPECT_EQ(shown(), "BCAD");
    restart();
    menu("Wanted notes");
    settle();
    EXPECT_EQ(shown(), "BCAD") << "it is remembered";
    choose("Oldest first", "By name");
    EXPECT_EQ(shown(), "ABCD");
}

TEST_F(WindowTest, ALinkWantsANoteAndItsNameTakesItAway)
{
    show(add("A"));
    append("See [[New one]] and [[Second]].");
    ASSERT_TRUE(window->saveAll());
    menu("Wanted notes");
    settle();
    EXPECT_TRUE(shows("linked in 1 note"));
    ASSERT_EQ(store().wantedNotes(treeId()).size(), 2u);
    wait(600); // for the preview

    // The link is followed: one question for both.
    answerWith("Create and remove from the list");
    clickText(page(), "New one");
    settle();
    EXPECT_EQ(titleText(), "New one");
    ASSERT_EQ(store().wantedNotes(treeId()).size(), 1u);

    // A title of that name asks; the list may keep it.
    const Id other = add("Other");
    answerWith("Keep it");
    window->renameNote(other, "second");
    settle();
    EXPECT_EQ(store().wantedNotes(treeId()).size(), 1u);
    window->renameNote(other, "Third");
    settle();

    // So does an alias.
    show(other);
    const auto alias = field(page(), "Add another name");
    ASSERT_NE(alias, nullptr);
    alias->setFocus();
    type("Second");
    answerWith("Remove from the list");
    key(Qt::Key_Return);
    settle();
    EXPECT_TRUE(store().wantedNotes(treeId()).empty());
    EXPECT_EQ(store().aliases(other), std::vector<std::string>{"Second"});
    EXPECT_TRUE(find(page(), "Second"));
    store().setProtected(other, true, false);
    page()->reload();
    settle();
    EXPECT_EQ(field(page(), "Add another name"), nullptr);
}

TEST_F(WindowTest, AnAliasThatAnotherNoteHasAsks)
{
    add("delta");
    const Id other = add("Other");
    show(other);
    const auto enter = [this](const std::string& name) {
        const auto alias = field(page(), "Add another name");
        alias->setFocus();
        alias->selectAll();
        type(name);
        key(Qt::Key_Return);
        settle();
    };
    answerWith("Cancel");
    enter("Delta");
    EXPECT_TRUE(store().aliases(other).empty());
    answerWith("Add the alias");
    enter("Delta");
    EXPECT_EQ(store().aliases(other), std::vector<std::string>{"Delta"});
    enter(newUuid());
    EXPECT_EQ(store().aliases(other).size(), 1u) << "told in the status line";
    enter("free");
    EXPECT_EQ(store().aliases(other).size(), 2u);
}

TEST_F(WindowTest, ATitleThatIsTheAliasOfAnotherNoteAsks)
{
    const Id other = add("Other"), mine = add("Mine");
    add("Source");
    store().addAlias(other, "delta");
    show(mine);
    const auto rename = [this](const std::string& name) {
        title()->setFocus();
        title()->selectAll();
        type(name);
        settle();
        key(Qt::Key_Return);
        settle();
    };
    answer([](QWidget* dialog) {
        EXPECT_TRUE(find(dialog, "Remove the alias 'delta' of another note?")) << textsIn(dialog);
        press(dialog, "Cancel");
    });
    rename("Delta");
    EXPECT_EQ(store().info(mine)->title, "Delta");
    EXPECT_EQ(store().aliases(other), Titles{"delta"});

    rename("Mine"); // nobody else is called so
    answerWith("Remove the alias");
    rename("DELTA");
    EXPECT_TRUE(store().aliases(other).empty());
    EXPECT_TRUE(shows("'Notes / Other' has lost the alias 'delta'."));

    // A protected one keeps it, and another title is nobody's fault.
    store().addAlias(other, "Fixed");
    store().setProtected(other, true, false);
    rename("Fixed");
    EXPECT_TRUE(shows("'Notes / Other' is called 'Fixed', too. Links to this name may ask which note is meant."));
    rename("Source");
    EXPECT_TRUE(shows("'Notes / Source' is called 'Source', too. Links to this name may ask which note is meant."));
}

TEST_F(WindowTest, NobodyIsAskedWhileATitleIsWritten)
{
    const Id other = add("Other"), mine = add("Mine");
    store().addAlias(other, "Del");
    show(mine);
    title()->setFocus();
    title()->selectAll();
    type("Del");
    key(Qt::Key_S, ctrl()); // stores it, and the field keeps the keys
    EXPECT_EQ(store().info(mine)->title, "Del");
    QTest::qWait(300);
    type("ta");
    key(Qt::Key_Return);
    QTest::qWait(300);
    EXPECT_EQ(store().info(mine)->title, "Delta");
    EXPECT_EQ(store().aliases(other), Titles{"Del"});
}

TEST_F(WindowTest, ACutRowShowsItsWholeText)
{
    const QFont font = window->font();
    const Row row{.lines = {{{"A name <b>", Run::Look::Bold}, {" and more"}}, {{"wanted by nobody", Run::Look::Small}}}, .end = "end", .snippet = {}};
    EXPECT_EQ(textOfCut(row, font, 1000), "");
    EXPECT_EQ(textOfCut(row, font, 90), "A name <b> and more\nwanted by nobody");
    EXPECT_EQ(str(tipOf("a <b>c</b>")), "<qt>a &lt;b&gt;c&lt;/b&gt;</qt>");
    EXPECT_EQ(str(tipOf("a & b")), "a & b");

    const std::string name = "A wanted note with a name that is so long that no panel at the side of a window has room for all of it, whatever its width is";
    store().addWanted(treeId(), name);
    menu("Wanted notes");
    window->notesChanged();
    settle();
    const Shown shown = find(first<WantedPanel>(window), name);
    ASSERT_TRUE(shown);
    QHelpEvent help(QEvent::ToolTip, shown.center(), shown.onScreen());
    QApplication::sendEvent(shown.widget, &help);
    EXPECT_TRUE(QToolTip::isVisible());
    EXPECT_NE(QToolTip::text().indexOf("whatever its width is"), -1);
    QToolTip::hideText();
}

TEST_F(WindowTest, TheNotesThatWantANoteAreShown)
{
    add("Text only", "missing");
    const Id first = add("First", "[[missing]]");
    show(add("Other"));
    menu("Wanted notes");
    window->command(Host::Command::ShowWantedLinks, store().wantedNamed(treeId(), "missing")->id);
    settle();
    EXPECT_EQ(page()->noteId(), first);
    const Id second = add("Second", "[[missing]]");
    answer([this](QWidget* pane) {
        EXPECT_TRUE(find(pane, "Notes / First"));
        clickText(pane, "Notes / Second");
        clickText(pane, "Open");
    });
    window->command(Host::Command::ShowWantedLinks, store().wantedNamed(treeId(), "missing")->id);
    settle();
    EXPECT_EQ(page()->noteId(), second);
}

TEST_F(WindowTest, RenamingChangesLinksAlsoInOpenTabsWithNewText)
{
    const Id target = add("Old"), other = add("Source", "[[Old]]");
    show(other);
    append(" and [[old|text]]"); // not saved yet
    show(target, true);
    title()->setFocus();
    title()->selectAll();
    type("New");
    key(Qt::Key_Return);
    EXPECT_EQ(store().note(other)->content, "[[New]] and [[New|text]]");
    show(other);
    EXPECT_EQ(source(), "[[New]] and [[New|text]]");
}

TEST_F(WindowTest, SearchFollowsTheTyping)
{
    add("Alpha", "needle in a haystack");
    const Id hit = add("Beta", "another needle here");
    key(Qt::Key_F, ctrl(true));
    settle();
    type("another need");
    wait(300);
    EXPECT_TRUE(shows("1 note"));
    key(Qt::Key_Return);
    key(Qt::Key_Return);
    EXPECT_EQ(page()->noteId(), hit);
}

TEST_F(WindowTest, TagsAreAddedShownAndSearched)
{
    const Id id = add("A");
    show(id);
    const auto add = field(page(), "Add a tag");
    add->setFocus();
    type("stl, data types");
    key(Qt::Key_Return);
    EXPECT_EQ(store().tags(id), (Titles{"data types", "stl"}));
    clickText(page(), "data types");
    wait(300);
    EXPECT_TRUE(shows("1 note")) << "a tag with a blank in its name is found";
}

TEST_F(WindowTest, AValueThatIsBeingTypedStaysWithItsNote)
{
    const Id a = add("A"), b = add("B");
    store().setProperty(a, "status", "draft");
    show(a);
    const auto value = fieldWith(page(), "draft");
    ASSERT_NE(value, nullptr);
    value->setFocus();
    value->setText("done");
    show(b); // by a key, a link or a menu: the field does not lose the focus before
    EXPECT_TRUE(store().properties(b).empty()) << "written into another note";
    ASSERT_EQ(store().properties(a).size(), 1u);
    EXPECT_EQ(store().properties(a)[0].value, "done");
}

TEST_F(WindowTest, AValueCanBeChangedBack)
{
    const Id a = add("A");
    store().setProperty(a, "status", "draft");
    show(a);
    const auto value = fieldWith(page(), "draft");
    value->setFocus();
    value->setText("done");
    key(Qt::Key_Return);
    value->setText("draft");
    key(Qt::Key_Return);
    EXPECT_EQ(store().properties(a)[0].value, "draft");
}

TEST_F(WindowTest, ARemovedPropertyStaysRemoved)
{
    const Id a = add("A");
    store().setProperty(a, "status", "draft");
    show(a);
    const auto value = fieldWith(page(), "draft");
    value->setFocus();
    value->setText("done");
    // The cross in the row of the property.
    const auto beside = value->parentWidget()->findChildren<QPushButton*>();
    ASSERT_FALSE(beside.isEmpty());
    click(beside.back());
    settle();
    EXPECT_TRUE(store().properties(a).empty());
}

TEST_F(WindowTest, ATextThatCannotBeSavedIsNotLost)
{
    const Id a = add("A"), b = add("B");
    show(a);
    append("precious");
    store().database().execute("CREATE TEMP TRIGGER broken BEFORE UPDATE OF content ON note BEGIN SELECT RAISE(FAIL, 'disk full'); END");
    show(b);
    ASSERT_EQ(page()->noteId(), a) << "the page stays with the text that is only there";
    EXPECT_EQ(source(), "precious");
    key(Qt::Key_W, ctrl());
    EXPECT_EQ(tabs(), (Titles{"A"}));
    store().database().execute("DROP TRIGGER broken");
    wait(6000);
    EXPECT_EQ(store().note(a)->content, "precious") << "it is tried again";
}

TEST_F(WindowTest, FilesThatAreDroppedAreAttached)
{
    const Id a = add("A");
    show(a);
    std::ofstream(directory / "some [file].txt") << "content";
    dropFiles(editor(), {(directory / "some [file].txt").string()});
    settle();
    const auto attachments = store().attachments(a);
    ASSERT_EQ(attachments.size(), 1u);
    EXPECT_EQ(source(), "![[" + attachments[0].fileName + "]]");
    wait(300);
    opened.clear();
    clickText(preview(), attachments[0].fileName);
    ASSERT_EQ(opened.size(), 1u) << "the link in the preview leads to the file";
    EXPECT_EQ(opened[0], window->vault().attachmentFile(attachments[0]).string());
}

TEST_F(WindowTest, FindGoesForwardAndBack)
{
    show(add("A", "one two one two one"));
    caretTo(0);
    key(Qt::Key_F, ctrl());
    type("one");
    key(Qt::Key_Return);
    EXPECT_EQ(selectionStart(), 0);
    key(Qt::Key_Return);
    EXPECT_EQ(selectionStart(), 8);
    key(Qt::Key_Return, Qt::ShiftModifier);
    EXPECT_EQ(selectionStart(), 0);
}

TEST_F(WindowTest, FindMarksThePlaceInThePreview)
{
    std::string text = "# One\n\n**one** and [one](https://example.org/one)\n\n- [ ] \xF0\x9F\x98\x80 one\n";
    for (int i = 0; i < 80; ++i)
        text += "\nParagraph " + std::to_string(i) + ".\n";
    text += "\nThe last ONE.\n";
    show(add("A", text));
    caretTo(0);
    const auto view = preview();
    const auto scroll = preview();
    page()->setMode(NotePage::Mode::Preview);
    settle();
    key(Qt::Key_F, ctrl());
    settle();
    EXPECT_EQ(page()->mode(), NotePage::Mode::Preview) << "the reader stays where they read";
    type("one");
    key(Qt::Key_Return);
    EXPECT_EQ(view->selectedText(), "One");
    EXPECT_TRUE(find(page(), "1 of 5")) << "the address of the link is not among them";
    for (const char* expected : {"one", "one", "one", "ONE"})
    {
        EXPECT_EQ(scrolled(scroll), 0);
        key(Qt::Key_Return);
        EXPECT_EQ(view->selectedText(), expected);
    }
    EXPECT_TRUE(find(page(), "5 of 5"));
    EXPECT_GT(scrolled(scroll), 0.8) << "the place is in sight";
    key(Qt::Key_Return);
    EXPECT_TRUE(find(page(), "1 of 5"));
    EXPECT_LT(scrolled(scroll), 0.1);
    key(Qt::Key_Return, Qt::ShiftModifier);
    EXPECT_TRUE(find(page(), "5 of 5"));
    type("x");
    key(Qt::Key_Return);
    EXPECT_TRUE(find(page(), "Not found"));
}

TEST_F(WindowTest, FindMarksThePlaceOnBothSides)
{
    show(add("A", "*one* two\n\none"));
    caretTo(0);
    const auto view = preview();
    key(Qt::Key_F, ctrl());
    type("one");
    key(Qt::Key_Return);
    key(Qt::Key_Return);
    EXPECT_EQ(selectionStart(), 11);
    EXPECT_EQ(view->selectedText(), "one");
    page()->setMode(NotePage::Mode::Preview);
    settle();
    EXPECT_EQ(view->selectedText(), "one") << "it stays when the source goes away";
}

TEST_F(WindowTest, KeysFormatTheText)
{
    show(add("A", "word"));
    editor()->setFocus();
    editor()->selectAll();
    key(Qt::Key_B, ctrl());
    EXPECT_EQ(source(), "**word**");
    key(Qt::Key_Z, ctrl());
    EXPECT_EQ(source(), "word");
    key(Qt::Key_Y, ctrl());
    EXPECT_EQ(source(), "**word**");
    key(Qt::Key_H, ctrl());
    EXPECT_EQ(source(), "# **word**");
    key(Qt::Key_T, ctrl());
    EXPECT_EQ(source(), "- [ ] # **word**");
}

TEST_F(WindowTest, ACheckBoxOfThePreviewChangesTheText)
{
    show(add("A", "- [ ] task"));
    clickCheckBox();
    EXPECT_EQ(source(), "- [x] task");
}

TEST_F(WindowTest, AllModesShowTheNote)
{
    show(add("A", "# Heading\n\ntext"));
    for (int i = 0; i < 6; ++i)
    {
        key(Qt::Key_E, ctrl());
        key(Qt::Key_F4);
        const bool isPreview = page()->mode() != NotePage::Mode::Edit;
        const Shown heading = find(preview(), "Heading");
        EXPECT_EQ(static_cast<bool>(heading), isPreview) << i;
        if (isPreview)
        {
            EXPECT_GT(heading.box.width(), 20) << i;
        }
    }
}

TEST_F(WindowTest, ANewTreeIsShownAndHoldsNewNotes)
{
    answer([this](QWidget* pane) {
        type("Work");
        clickText(pane, "OK");
    });
    window->command(Host::Command::NewTree);
    settle();
    ASSERT_EQ(store().trees().size(), 2u);
    key(Qt::Key_N, ctrl());
    type("In Work");
    key(Qt::Key_Return);
    EXPECT_EQ(store().pathText(page()->noteId()), "Work / In Work");
    // The path shows the other tree again.
    answerWith("Cancel");
    window->command(Host::Command::DeleteTree);
    settle();
    EXPECT_EQ(store().trees().size(), 2u);
}

TEST_F(WindowTest, TheTrashGivesNotesBack)
{
    const Id a = add("A");
    window->command(Host::Command::Trash, a);
    settle();
    EXPECT_TRUE(store().info(a)->deleted);
    answer([this](QWidget* pane) {
        clickText(pane, "A");
        clickText(pane, "Restore");
        clickText(pane, "Close");
    });
    EXPECT_TRUE(dialogs::showTrash(*window));
    EXPECT_FALSE(store().info(a)->deleted);
}

TEST_F(WindowTest, AProtectedNoteCannotBeEdited)
{
    const Id a = add("A", "- [ ] task");
    store().addTag(a, "stl");
    store().setProperty(a, "status", "draft");
    show(a);
    clickText(page(), "Protected");
    ASSERT_TRUE(store().info(a)->isProtected) << "without a question, as there are no notes below";

    click(editor());
    type("typed");
    key(Qt::Key_Backspace);
    key(Qt::Key_Return);
    key(Qt::Key_B, ctrl());
    key(Qt::Key_T, ctrl(true));
    key(Qt::Key_Y, ctrl());
    key(Qt::Key_Z, ctrl());
    clickCheckBox();
    settle();
    EXPECT_TRUE(preview()->getMarkdown().starts_with("- [ ]")) << "the box shows what the text says";
    click(title());
    type("typed");
    key(Qt::Key_Return);
    EXPECT_EQ(field(page(), "Add a tag"), nullptr);
    EXPECT_FALSE(fieldWith(page(), "draft")->isReadOnly() == false);
    EXPECT_FALSE(shows("Attach…"));
    std::ofstream(directory / "file.txt") << "content";
    dropFiles(editor(), {(directory / "file.txt").string()});
    settle();
    answerWith("OK"); // it says that the note is protected
    window->command(Host::Command::Trash, a);
    settle();
    wait(1500);

    EXPECT_EQ(source(), "- [ ] task");
    const auto note = store().note(a);
    EXPECT_EQ(note->title, "A");
    EXPECT_EQ(note->content, "- [ ] task");
    EXPECT_FALSE(note->deleted);
    EXPECT_TRUE(store().attachments(a).empty());

    key(Qt::Key_P, ctrl(true));
    EXPECT_FALSE(store().info(a)->isProtected);
    EXPECT_NE(field(page(), "Add a tag"), nullptr);
    clickCheckBox();
    EXPECT_EQ(source(), "- [x] task");
}

TEST_F(WindowTest, ProtectingAsksForTheNotesBelow)
{
    const Id parent = add("Parent"), child = add("Child", {}, parent), leaf = add("Leaf", {}, child);
    show(parent);
    const auto protectedNotes = [&] {
        std::string text;
        for (const Id id : {parent, child, leaf})
            text += store().info(id)->isProtected ? '1' : '0';
        return text;
    };

    answerWith("Cancel");
    clickText(page(), "Protected");
    EXPECT_EQ(protectedNotes(), "000");
    EXPECT_FALSE(qobject_cast<QPushButton*>(find(page(), "Protected").widget)->isChecked()) << "the button has gone back";

    answerWith("This note only");
    clickText(page(), "Protected");
    EXPECT_EQ(protectedNotes(), "100");
    answerWith("This note only");
    clickText(page(), "Protected");
    EXPECT_EQ(protectedNotes(), "000");

    answerWith("Also all 2 notes below it");
    clickText(page(), "Protected");
    EXPECT_EQ(protectedNotes(), "111");
    answerWith("This note only");
    clickText(page(), "Protected");
    EXPECT_EQ(protectedNotes(), "011");
    show(child);
    EXPECT_TRUE(editor()->isReadOnly());
    answerWith("Also the note below it");
    clickText(page(), "Protected");
    EXPECT_EQ(protectedNotes(), "000");
    EXPECT_FALSE(editor()->isReadOnly());
}

TEST_F(WindowTest, TextThatIsNotSavedYetIsSavedBeforeProtecting)
{
    const Id a = add("A");
    show(a);
    append("new");
    key(Qt::Key_P, ctrl(true));
    EXPECT_TRUE(store().info(a)->isProtected);
    EXPECT_EQ(store().note(a)->content, "new");
}

TEST_F(WindowTest, ClosingAsksWhenATextCannotBeSaved)
{
    show(add("A"));
    append("precious");
    store().database().execute("CREATE TEMP TRIGGER broken BEFORE UPDATE OF content ON note BEGIN SELECT RAISE(FAIL, 'disk full'); END");
    answerWith("Cancel");
    EXPECT_FALSE(window->mayClose());
    answerWith("Close anyway");
    EXPECT_TRUE(window->mayClose());
    store().database().execute("DROP TRIGGER broken");
    EXPECT_TRUE(window->mayClose()) << "without a question";
}

TEST_F(WindowTest, ANewPropertyIsKeptWithoutEnter)
{
    const Id a = add("A"), b = add("B");
    show(a);
    field(page(), "Key")->setText("author");
    const auto value = field(page(), "Value");
    value->setFocus();
    type("Robert");
    show(b);
    EXPECT_EQ(store().properties(a), (std::vector<Property>{{"author", "Robert"}}));
    EXPECT_TRUE(store().properties(b).empty());
}

TEST_F(WindowTest, TheListOfTreesCanBeOrdered)
{
    const Id second = store().createTree("Second").id;
    window->command(Host::Command::MoveTreeUp, second);
    settle();
    EXPECT_EQ(store().trees().front().id, second);
    window->command(Host::Command::MoveTreeUp, second);
    settle();
    window->command(Host::Command::MoveTreeDown, second);
    settle();
    EXPECT_EQ(store().trees().back().id, second);
}

TEST_F(WindowTest, ANoteMovesToAnotherTree)
{
    const Id a = add("A"), b = add("B", {}, a);
    const Id work = store().createTree("Work").id;
    show(a);
    answer([this](QWidget* pane) {
        EXPECT_FALSE(find(pane, "B")) << "not below itself";
        clickText(pane, "Work");
        clickText(pane, "Move");
    });
    key(Qt::Key_F7);
    settle();
    EXPECT_EQ(store().pathText(b), "Work / A / B");
    EXPECT_EQ(store().info(a)->treeId, work);
    EXPECT_TRUE(find(styled<QWidget>(window, "breadcrumbs"), "Work"));
}

TEST_F(WindowTest, OpenWebAddressesOnly)
{
    show(add("A", "[web](https://example.org) [bad](javascript:x) [gone](/no/such/file)"));
    clickText(page(), "web");
    clickText(page(), "bad");
    clickText(page(), "gone");
    EXPECT_EQ(opened, (Titles{"https://example.org"}));
}

// --- found by the review of 2026-12-23 ------------------------------------------------------------------------------

TEST_F(WindowTest, UndoStaysWithinTheNote)
{
    const Id a = add("A", "original"), b = add("B", "shared");
    show(a);
    write("shared");
    show(b);
    editor()->setFocus();
    key(Qt::Key_Z, ctrl());
    EXPECT_EQ(source(), "shared");
    wait(1200);
    EXPECT_EQ(store().note(b)->content, "shared");
}

TEST_F(WindowTest, ATitleThatCannotBeSavedIsNotLost)
{
    const Id a = add("A"), b = add("B");
    show(a);
    store().database().execute("CREATE TEMP TRIGGER broken BEFORE UPDATE OF title ON note BEGIN SELECT RAISE(FAIL, 'disk full'); END");
    title()->setFocus();
    title()->selectAll();
    type("New title");
    editor()->setFocus();
    settle();
    EXPECT_EQ(titleText(), "New title");
    show(b);
    EXPECT_EQ(page()->noteId(), a);
    answerWith("Cancel");
    EXPECT_FALSE(window->mayClose());
    store().database().execute("DROP TRIGGER broken");
    wait(6000);
    EXPECT_EQ(store().info(a)->title, "New title") << "it is tried again";
}

TEST_F(WindowTest, NothingIsRenamedWhileAnOpenTextCannotBeSaved)
{
    const Id old = add("Old"), source = add("Source", "[[Old]]");
    show(source);
    append(" and a long text that has no room");
    store().database().execute("CREATE TEMP TRIGGER broken BEFORE UPDATE OF content ON note WHEN length(new.content) > 20 BEGIN SELECT RAISE(FAIL, 'disk full'); END");
    show(old, true);
    title()->setFocus();
    title()->selectAll();
    type("New");
    key(Qt::Key_Return);
    EXPECT_EQ(store().info(old)->title, "Old");
    store().database().execute("DROP TRIGGER broken");
    wait(6000);
    wait(6000);
    EXPECT_EQ(store().info(old)->title, "New");
    EXPECT_EQ(store().note(source)->content, "[[New]] and a long text that has no room");
}

TEST_F(WindowTest, ATabWithAFocusedFieldCanBeClosed)
{
    const Id a = add("A");
    store().setProperty(a, "status", "draft");
    show(a);
    const QPointer<QLineEdit> value = fieldWith(page(), "draft");
    value->setFocus();
    settle();
    key(Qt::Key_W, ctrl());
    settle();
    if (value)
        value->setText("changed");
    EXPECT_EQ(window->currentPage(), nullptr);
    EXPECT_EQ(store().properties(a)[0].value, "draft");
}

TEST_F(WindowTest, AddingAPropertyThatIsThereChangesIt)
{
    const Id a = add("A");
    store().setProperty(a, "status", "draft");
    show(a);
    field(page(), "Key")->setText("status");
    field(page(), "Value")->setFocus();
    type("done");
    key(Qt::Key_Return);
    settle();
    EXPECT_EQ(store().properties(a), (std::vector<Property>{{"status", "done"}}));
    EXPECT_NE(fieldWith(page(), "done"), nullptr);
}

TEST_F(WindowTest, AnOldCheckBoxDoesNotChangeAnotherTask)
{
    show(add("A", "- [ ] first\n- [ ] second"));
    replaceSource(0, 0, "- [ ] new\n"); // the preview follows a moment later
    clickCheckBox();
    EXPECT_NE(source().substr(0, 9), "- [x] new");
    wait(400);
    clickCheckBox();
    EXPECT_EQ(source(), "- [x] new\n- [ ] first\n- [ ] second");
}

TEST_F(WindowTest, PicturesOfTheSameNameBelongToTheirNote)
{
    const Id a = add("A", "![[f.txt]]"), b = add("B", "![[f.txt]]");
    window->vault().attachData(a, "f.txt", "a");
    window->vault().attachData(b, "f.txt", "b");
    show(a);
    show(b);
    clickText(preview(), "f.txt");
    EXPECT_EQ(opened, (Titles{window->vault().attachmentFile(b, "f.txt")->string()})) << "that of the other note is still shown";
}

TEST_F(WindowTest, NamesOfAttachmentsAreTakenLiterally)
{
    const Id a = add("A", "![[report%20final.pdf]]");
    const auto literal = window->vault().attachData(a, "report%20final.pdf", "1");
    window->vault().attachData(a, "report final.pdf", "2");
    show(a);
    clickText(preview(), "report%20final.pdf");
    EXPECT_EQ(opened, (Titles{window->vault().attachmentFile(literal).string()}));
}

TEST_F(WindowTest, BackDoesNotLeadToANoteThatTookTheNumberOfAnother)
{
    const Id a = add("A"), b = add("B");
    show(a);
    show(b);
    show(a);
    store().trashNote(b);
    window->vault().emptyTrash();
    const Id c = add("C");
    show(a);
    key(Qt::Key_Left, alt());
    EXPECT_NE(page()->noteId(), c);
}

TEST_F(WindowTest, ACommandMeansTheNoteThatWasShown)
{
    const Id a = add("A"), b = add("B");
    show(a);
    window->command(Host::Command::Trash);
    window->openNote(b, false);
    settle();
    EXPECT_TRUE(store().info(a)->deleted);
    EXPECT_FALSE(store().info(b)->deleted);
}

TEST_F(WindowTest, LongTypingWithoutAPauseIsSavedToo)
{
    const Id a = add("A");
    show(a);
    editor()->setFocus();
    for (int i = 0; i < 60; ++i)
    {
        type("x");
        wait(300);
    }
    EXPECT_GT(store().note(a)->content.size(), 20u);
}

TEST_F(WindowTest, BacklinksKnowTheTextOfOtherTabs)
{
    const Id a = add("A"), b = add("B");
    show(b);
    show(a, true);
    append("[[B]]");
    show(b);
    EXPECT_TRUE(find(page(), "Linked from"));
    EXPECT_EQ(titlesOf(store().backlinks(b)), (Titles{"A"}));
    EXPECT_TRUE(find(styled<QWidget>(page(), "details"), "A"));
}

TEST_F(WindowTest, TheDetailsShowTheNotesThatThisOneLinksTo)
{
    const Id a = add("A"), b = add("B"), c = add("C");
    show(a);
    const auto details = [&] { return styled<QWidget>(page(), "details"); };
    EXPECT_TRUE(find(details(), "Linked to"));
    EXPECT_TRUE(find(details(), "No links to other notes."));

    append("[[C]], [[B]], [[B]] and [[A]]");
    window->saveAll();
    settle();
    EXPECT_EQ(titlesOf(store().linkedNotes(a)), (Titles{"C", "B"}));
    EXPECT_TRUE(find(details(), "B")); // though the note itself was changed
    EXPECT_FALSE(find(details(), "No links to other notes."));

    clickText(details(), "C");
    settle();
    EXPECT_EQ(page()->noteId(), c);
    EXPECT_TRUE(find(details(), "A")); // linked from
    EXPECT_TRUE(store().linkedNotes(b).empty());
}

TEST_F(WindowTest, MentionsBecomeLinks)
{
    const Id soup = add("Red soup", "Basil, garlic and tomatoes. See the garden."), garden = add("Garden", "Here grows what red soup needs."), pizza = add("Pizza", "Basil, garlic and tomatoes.");
    show(soup);
    const auto details = [&] { return styled<QWidget>(page(), "details"); };
    EXPECT_FALSE(find(details(), "Garden")) << "closed at first";
    clickText(details(), "▸ Unlinked mentions");
    settle();
    EXPECT_TRUE(find(details(), "In this note"));
    EXPECT_TRUE(find(details(), "In other notes"));
    clickText(details(), "▸ Similar notes");
    settle();
    EXPECT_TRUE(find(details(), "Pizza"));

    caretTo(0);
    replaceSource(0, 0, "New. "); // not stored yet
    clickText(details(), "Link");
    settle();
    EXPECT_EQ(source(), "New. Basil, garlic and tomatoes. See the [[garden]].");
    EXPECT_EQ(titlesOf(store().linkedNotes(soup)), (Titles{"Garden"}));
    EXPECT_FALSE(find(details(), "In this note"));
    EXPECT_TRUE(find(details(), "In other notes"));

    clickText(details(), "Link");
    settle();
    EXPECT_EQ(store().note(garden)->content, "Here grows what [[red soup]] needs.");
    EXPECT_EQ(titlesOf(store().backlinks(soup)), (Titles{"Garden"}));
    EXPECT_TRUE(find(details(), "None in this tree."));

    show(pizza);
    settle();
    EXPECT_TRUE(find(details(), "▾ Similar notes")) << "what was opened stays open";
    EXPECT_TRUE(find(details(), "Red soup"));
}

TEST_F(WindowTest, TheTrashIsEmptied)
{
    const Id a = add("A"), b = add("B"), kept = add("Kept");
    store().trashNote(a);
    store().trashNote(b);
    answer([this, a, b](QWidget* pane) {
        clickText(pane, "A");
        answerWith("Delete");
        press(pane, "Delete for good");
        EXPECT_FALSE(store().info(a).has_value());
        answerWith("Cancel");
        press(pane, "Empty the trash");
        EXPECT_TRUE(store().info(b).has_value());
        answerWith("Delete all");
        press(pane, "Empty the trash");
        EXPECT_FALSE(store().info(b).has_value());
        clickText(pane, "Close");
    });
    EXPECT_TRUE(dialogs::showTrash(*window));
    EXPECT_FALSE(dialogs::isOpen());
    EXPECT_TRUE(store().info(kept).has_value());
}

TEST_F(WindowTest, NothingIsAddedBelowAProtectedNote)
{
    const Id a = add("A"), b = add("B");
    store().setProtected(a, true, false);
    show(a);
    const int before = store().noteCount();
    answerWith("OK"); // it says why
    key(Qt::Key_N, ctrl(true));
    EXPECT_EQ(store().noteCount(), before);

    const auto cells = first<NoteTree>(window);
    const auto from = find(cells, "B"), to = find(cells, "A");
    ASSERT_TRUE(from && to);
    dropNote(b, to, 0);
    EXPECT_FALSE(store().info(b)->parentId.has_value());
    key(Qt::Key_N, ctrl());
    EXPECT_EQ(store().noteCount(), before + 1) << "next to it is allowed";
}

TEST_F(WindowTest, AnEarlierStateComesBack)
{
    const Id a = add("A", "first line\nsecond line");
    show(a);
    replaceSource(0, 10, "FIRST");
    answer([this](QWidget* pane) {
        EXPECT_TRUE(find(pane, "− first line"));
        EXPECT_TRUE(find(pane, "+ FIRST"));
        EXPECT_TRUE(find(pane, "  second line"));
        clickText(pane, "Restore this version");
    });
    key(Qt::Key_H, ctrl(true));
    settle();
    EXPECT_EQ(source(), "first line\nsecond line");
    EXPECT_EQ(store().versions(a).front().content, "FIRST\nsecond line");
}

TEST_F(WindowTest, ClaudeCorrectsTheSelectedText)
{
    settings.aiKey = "sk-test";
    settings.aiModel = "claude-sonnet-5-6";
    settings.aiEffort = "low";
    restart();
    const Id a = add("A", "keep this. helo wrld. and this");
    show(a);
    key(Qt::Key_G, ctrl(true));
    EXPECT_TRUE(aiRequests.empty()) << "nothing is selected";

    selectSource(11, 21);
    aiResult.text = "Hello, world.";
    aiResult.usage = {{{"claude-sonnet-5-6", 1000, 200, 0, 0}}};
    answer([this](QWidget* pane) {
        EXPECT_TRUE(find(pane, "1000 tokens in, 200 out, about $0.0040 (claude-sonnet-5-6)"));
        clickText(pane, "Cancel");
    });
    key(Qt::Key_G, ctrl(true));
    EXPECT_EQ(source(), "keep this. helo wrld. and this") << "nothing happens without a yes";
    EXPECT_TRUE(shows("Claude: 1000 tokens in, 200 out, about $0.0040 (claude-sonnet-5-6)")) << "it was paid for all the same";

    answerWith("Apply");
    key(Qt::Key_G, ctrl(true));
    ASSERT_EQ(aiRequests.size(), 2u);
    EXPECT_EQ(aiRequests[1].apiKey, "sk-test");
    EXPECT_EQ(aiRequests[1].model, "claude-sonnet-5-6");
    EXPECT_EQ(aiRequests[1].effort, "low");
    EXPECT_EQ(aiRequests[1].message, "<passage>\nhelo wrld.\n</passage>") << "only what is selected is sent";
    EXPECT_EQ(source(), "keep this. Hello, world. and this");
    EXPECT_EQ(selectedSource(), "Hello, world.");
    key(Qt::Key_Z, ctrl());
    EXPECT_EQ(source(), "keep this. helo wrld. and this") << "one step back";
    EXPECT_EQ(store().versions(a).front().content, "keep this. helo wrld. and this");
}

TEST_F(WindowTest, ClaudeFollowsAnOwnInstruction)
{
    settings.aiKey = "sk-test";
    restart();
    show(add("A", "ahoj"));
    editor()->selectAll();
    aiResult.text = "hello";
    answer([this](QWidget* pane) {
        type("Translate to English");
        clickText(pane, "Run");
    });
    answerWith("Apply");
    key(Qt::Key_J, ctrl(true));
    ASSERT_EQ(aiRequests.size(), 1u);
    EXPECT_NE(aiRequests[0].message.find("Translate to English"), std::string::npos);
    EXPECT_EQ(source(), "hello");
    EXPECT_EQ(settings.aiInstructions, (std::vector<std::string>{"Translate to English"})) << "for the next time";
}

TEST_F(WindowTest, ClaudeWritesANewTextWhereTheCaretIs)
{
    settings.aiKey = "sk-test";
    settings.aiEffort = "high";
    restart();
    const Id a = add("Horses", "First.\nLast.");
    show(a);
    selectSource(6, 6);
    aiResult.text = "- one\n- two";
    const std::string label = "Let Claude read this note, so that the text fits in";
    answer([this](QWidget* pane) {
        type("A list of two");
        clickText(pane, "Run");
    });
    answer([this](QWidget* pane) {
        EXPECT_FALSE(find(pane, "Text before")) << "nothing is replaced";
        clickText(pane, "Cancel");
    });
    key(Qt::Key_G, ctrl());
    EXPECT_EQ(source(), "First.\nLast.");

    answer([this, label](QWidget* pane) {
        EXPECT_TRUE(find(pane, "A list of two")) << "for the next time";
        type("Two horses");
        clickText(pane, label);
        clickText(pane, "Run");
    });
    answerWith("Apply");
    menu("Write a new text here…");
    ASSERT_EQ(aiRequests.size(), 2u);
    EXPECT_EQ(aiRequests[0].message, "<instruction>\nA list of two\n</instruction>") << "the note is not sent";
    EXPECT_EQ(aiRequests[0].apiKey, "sk-test");
    EXPECT_EQ(aiRequests[0].effort, "high");
    EXPECT_NE(aiRequests[1].message.find("<title>\nHorses\n</title>\n\n<before>\nFirst.\n</before>\n\n<after>\n\nLast.\n</after>"), std::string::npos);
    EXPECT_EQ(source(), "First.\n\n- one\n- two\n\nLast.");
    EXPECT_EQ(trim(selectedSource()), "- one\n- two");
    EXPECT_EQ(settings.aiNewTexts, (std::vector<std::string>{"Two horses", "A list of two"}));
    EXPECT_TRUE(settings.aiReadsNote);
    EXPECT_TRUE(settings.aiInstructions.empty());
    key(Qt::Key_Z, ctrl());
    EXPECT_EQ(source(), "First.\nLast.") << "one step back";
    EXPECT_EQ(store().versions(a).front().content, "First.\nLast.");

    // A selected text stays.
    selectSource(0, 6);
    aiResult.text = "Second.";
    answer([this](QWidget* pane) {
        type("x");
        clickText(pane, "Run");
    });
    answerWith("Apply");
    key(Qt::Key_G, ctrl());
    EXPECT_EQ(source(), "First. Second.\nLast.");

    store().setProtected(a, true, false);
    window->notesChanged();
    settle();
    key(Qt::Key_G, ctrl());
    EXPECT_EQ(aiRequests.size(), 3u) << "nothing is written into a protected note";
}

TEST_F(WindowTest, AnotherModelForClaudeHoldsUntilTheEnd)
{
    settings.aiKey = "sk-test";
    settings.aiModel = "claude-opus-5-6";
    settings.aiEffort = "medium";
    restart();
    const Id id = add("A", "text");
    show(id);
    aiResult.text = "Hello";
    const auto boxes = [](QWidget* pane) {
        std::vector<QComboBox*> found;
        for (QComboBox* box : pane->findChildren<QComboBox*>())
            found.push_back(box);
        return found;
    };
    // Writes an instruction with the model and the effort that are seen first, and chooses others if they are given.
    const auto write = [&](Qt::Key code, Qt::KeyboardModifiers modifiers, const std::string& seenModel, const std::string& seenEffort, const std::string& model, const std::string& effort, const std::string& button) {
        answer([=, this](QWidget* pane) {
            type("Do it");
            const auto found = boxes(pane);
            EXPECT_EQ(found.size(), 2u);
            if (found.size() == 2)
            {
                EXPECT_EQ(str(found[0]->currentText()), seenModel);
                EXPECT_EQ(str(found[1]->currentText()), seenEffort);
                if (!model.empty())
                    found[0]->setEditText(qs(model));
                if (!effort.empty())
                    found[1]->setCurrentText(qs(effort));
            }
            clickText(pane, button);
        });
        if (button == "Run")
            answerWith("Cancel"); // the result
        editor()->selectAll();
        key(code, modifiers);
    };
    const auto last = [this] { return aiRequests.empty() ? std::string() : aiRequests.back().model + " " + aiRequests.back().effort; };
    write(Qt::Key_G, ctrl(), "claude-opus-5-6", "medium", "claude-haiku-5-5", "high", "Cancel");
    EXPECT_TRUE(aiRequests.empty());
    write(Qt::Key_G, ctrl(), "claude-opus-5-6", "medium", "claude-haiku-5-5", "low", "Run");
    EXPECT_EQ(last(), "claude-haiku-5-5 low");
    write(Qt::Key_J, ctrl(true), "claude-haiku-5-5", "low", "", "max", "Run");
    EXPECT_EQ(last(), "claude-haiku-5-5 max") << "the other form has it too";
    answerWith("Cancel");
    editor()->selectAll();
    key(Qt::Key_G, ctrl(true));
    EXPECT_EQ(last(), "claude-haiku-5-5 max") << "and the correction, which asks nothing";
    EXPECT_EQ(settings.aiModel, "claude-opus-5-6") << "the settings stay";
    EXPECT_EQ(settings.aiEffort, "medium");

    restart();
    show(id);
    write(Qt::Key_G, ctrl(), "claude-opus-5-6", "medium", "claude-sonnet-5-6", "", "Run");
    EXPECT_EQ(last(), "claude-sonnet-5-6 medium");
    // What is chosen in the settings later takes its place.
    Settings other = window->settings();
    other.aiEffort = "xhigh";
    window->setSettings(other);
    write(Qt::Key_G, ctrl(), "claude-opus-5-6", "xhigh", "", "", "Run");
    EXPECT_EQ(last(), "claude-opus-5-6 xhigh");
}

TEST_F(WindowTest, ClaudeReadsAnEncryptedNoteOnlyWhenItIsSaidEachTime)
{
    settings.aiKey = "sk-test";
    settings.aiReadsNote = true;
    restart();
    const Id id = add("Diary", "hidden words");
    show(id);
    answer([this](QWidget* pane) {
        field(pane, "Password")->setText("correct horse");
        field(pane, "The same again")->setText("correct horse");
        clickText(pane, "Encrypt");
    });
    key(Qt::Key_X, ctrl(true));
    settle();
    ASSERT_TRUE(store().info(id)->isEncrypted);
    aiResult.text = "More.";
    const auto ask = [this](bool reads) {
        answer([this, reads](QWidget* pane) {
            type("Something private");
            if (reads)
                clickText(pane, "Let Claude read this note, so that the text fits in");
            clickText(pane, "Run");
        });
    };
    ask(false);
    answerWith("Cancel"); // the result
    key(Qt::Key_G, ctrl());
    ASSERT_EQ(aiRequests.size(), 1u);
    EXPECT_EQ(aiRequests[0].message.find("hidden"), std::string::npos);
    ask(true);
    answerWith("Cancel"); // the question whether to send it
    key(Qt::Key_G, ctrl());
    EXPECT_EQ(aiRequests.size(), 1u);
    ask(true);
    answerWith("Send");
    answerWith("Cancel");
    key(Qt::Key_G, ctrl());
    ASSERT_EQ(aiRequests.size(), 2u);
    EXPECT_NE(aiRequests[1].message.find("hidden words"), std::string::npos);
    EXPECT_TRUE(settings.aiNewTexts.empty()) << "the settings are not encrypted";
    EXPECT_TRUE(settings.aiReadsNote) << "stays as it was for the other notes";
}

TEST_F(WindowTest, ClaudeChangesNothingWhenItFails)
{
    settings.aiKey = "sk-test";
    restart();
    show(add("A", "text"));
    editor()->selectAll();
    aiResult = {{}, "The API key was not accepted.", {}};
    answer([this](QWidget* pane) {
        EXPECT_TRUE(find(pane, "The API key was not accepted."));
        EXPECT_FALSE(find(pane, "Apply")->isEnabled());
        clickText(pane, "Cancel");
    });
    key(Qt::Key_G, ctrl(true));
    EXPECT_EQ(source(), "text");

    store().setProtected(page()->noteId(), true, false);
    window->notesChanged();
    settle();
    editor()->selectAll();
    key(Qt::Key_G, ctrl(true));
    EXPECT_EQ(aiRequests.size(), 1u) << "a protected note is not even sent";
}

TEST_F(WindowTest, ClaudeAnswersQuestionsAboutTheNotes)
{
    settings.aiKey = "sk-test";
    restart();
    const Id soup = add("Soup", "Water and salt."), a = add("A", "text");
    const std::string uuid = store().info(soup)->uuid;
    show(a);
    const auto wish = [](const std::string& tool, const std::string& input) {
        ai::Result result;
        result.wantsTools = true;
        result.content = R"([{"type":"tool_use","id":"t","name":")" + tool + R"(","input":)" + input + "}]";
        result.usage = {{{"claude-opus-5-6", 1000, 100, 0, 0}}};
        return result;
    };
    const auto say = [](const std::string& text) {
        ai::Result result;
        result.text = text;
        result.content = R"([{"type":"text","text":"x"}])";
        return result;
    };
    aiResults = {wish("read_note", R"({"note":")" + uuid + "\"}"), say("With salt: [[" + uuid + "|the soup]].")};
    answer([this](QWidget* pane) {
        type("What is in the soup?");
        key(Qt::Key_Return);
        settle();
        EXPECT_TRUE(find(pane, "What is in the soup?"));
        EXPECT_TRUE(find(pane, "Read 'Soup'"));
        EXPECT_TRUE(find(pane, "1000 tokens in, 100 out, about $0.0060 (claude-opus-5-6)"));
        clickText(pane, "the soup");
    });
    menu("Ask Claude about your notes…");
    settle();
    ASSERT_EQ(aiRequests.size(), 2u);
    EXPECT_EQ(aiRequests[0].apiKey, "sk-test");
    EXPECT_NE(aiRequests[0].messages.find("'A' (id "), std::string::npos) << "which note is open";
    EXPECT_EQ(aiRequests[0].messages.find("Water"), std::string::npos);
    EXPECT_NE(aiRequests[1].messages.find("Water and salt."), std::string::npos);
    EXPECT_EQ(page()->noteId(), soup) << "the link leads there";

    // The conversation is still there, and goes on; after an error the same is asked once more.
    ai::Result broken;
    broken.error = "No connection.";
    aiResults = {broken, say("Yes.")};
    answer([this](QWidget* pane) {
        EXPECT_TRUE(find(pane, "the soup"));
        type("Really?");
        clickText(pane, "Ask");
        settle();
        EXPECT_TRUE(find(pane, "No connection.\nPress Ask to try it once more, or write another question."));
        clickText(pane, "Ask");
        settle();
        EXPECT_TRUE(find(pane, "Yes."));
        clickText(pane, "New conversation");
        settle();
        EXPECT_FALSE(find(pane, "Yes."));
        type("a draft");
        clickText(pane, "Close");
    });
    key(Qt::Key_F12);
    settle();
    ASSERT_EQ(aiRequests.size(), 4u);
    EXPECT_EQ(aiRequests[2].messages, aiRequests[3].messages);
    EXPECT_NE(aiRequests[2].messages.find("What is in the soup?"), std::string::npos);
}

TEST_F(WindowTest, ANoteGetsASource)
{
    const Id a = add("Hobbits", "They live in holes.");
    show(a);
    // Nothing is there yet: the source is made on the way.
    answer([this](QWidget* pane) {
        field(pane, "Find a source by its title, author or address")->setText("The Hobbit");
        answer([this](QWidget* inner) {
            EXPECT_TRUE(find(inner, "New source"));
            field(inner, "https://…")->setText("example.org");
            press(inner, "Create");
            settle();
            EXPECT_TRUE(find(inner, "The address of a source begins with https:// or http:// and has no blanks.")) << "the dialog stays and says why";
            field(inner, "https://…")->setText("https://example.org");
            press(inner, "Create");
        });
        press(pane, "New source…");
        settle();
        field(pane, "42 or 12–15; may stay empty")->setText("42");
        clickText(pane, "Add");
    });
    clickText(window, "Add a source…");
    settle();
    Sources sources(store());
    ASSERT_EQ(sources.of(a).size(), 1u);
    EXPECT_EQ(sources.of(a)[0].text(), "The Hobbit, p. 42");
    EXPECT_TRUE(shows("The Hobbit") && shows("p. 42"));

    // All sources: the one that is needed stays, and its note can be opened.
    const Id b = add("B", "text");
    show(b);
    answer([this](QWidget* pane) {
        EXPECT_TRUE(find(pane, "Choose a source."));
        const auto lists = pane->findChildren<QListWidget*>();
        ASSERT_EQ(lists.size(), 2);
        QListWidget* const list = lists[0];
        list->setCurrentRow(0);
        settle();
        EXPECT_TRUE(find(pane, "p. 42"));
        for (const char* const button : {"Remove", "OK"})
            answer([button](QWidget* inner) { press(inner, button); });
        press(pane, "Remove");
        settle();
        EXPECT_EQ(list->count(), 1);
        QListWidget* const notes = lists[1];
        notes->setCurrentRow(0);
        notes->setFocus();
        key(Qt::Key_Return);
    });
    menu("Sources…");
    settle();
    EXPECT_EQ(page()->noteId(), a);
}

TEST_F(WindowTest, ClaudeGetsTheChosenPagesOfAPdf)
{
    settings.aiKey = "sk-test";
    restart();
    std::filesystem::create_directories(directory / "disk");
    const auto file = directory / "disk" / "kniha č.pdf";
    std::ofstream(file, std::ios::binary) << "%PDF-1.4\n1 0 obj <</Type /Catalog /Pages 2 0 R>> endobj\n2 0 obj <</Kids [3 0 R 4 0 R 5 0 R]>> endobj\n3 0 obj <</Type /Page /A (one)>> endobj\n4 0 obj <</Type /Page /A (two)>> endobj\n5 0 obj "
                                             "<</Type /Page /A (three)>> endobj\n";
    std::ofstream(directory / "disk" / "x.pdf") << "no PDF";
    ai::Result said;
    said.text = "Nothing is missing.";
    said.content = R"([{"type":"text","text":"Nothing is missing."}])";
    aiResults = {said};
    answer([&](QWidget* pane) {
        answerWithPath(directory / "disk" / "x.pdf");
        answer([this](QWidget* error) {
            EXPECT_TRUE(find(error, "'x.pdf' cannot be used."));
            clickText(error, "OK");
        });
        clickText(pane, "Add a PDF…");
        settle();
        answerWithPath(file);
        answer([this](QWidget* choice) {
            EXPECT_TRUE(find(choice, "Which pages of 'kniha č.pdf'?")) << textsIn(choice);
            const auto pages = field(choice, "1-10, 15");
            EXPECT_EQ(str(pages->text()), "1-3");
            pages->setText("4");
            EXPECT_TRUE(find(choice, "There is no page 4; the PDF has 3.")) << textsIn(choice);
            clickText(choice, "Add");
            pages->setText("2-3");
            EXPECT_TRUE(find(choice, "2 pages, roughly 3 to 10 thousand tokens")) << textsIn(choice);
            clickText(choice, "Add");
        });
        clickText(pane, "Add a PDF…");
        settle();
        EXPECT_TRUE(find(pane, "kniha č.pdf, pages 2, 3 of 3")) << textsIn(pane);
        clickText(pane, "Ask"); // without a question it is proposed
        settle();
        EXPECT_TRUE(aiRequests.empty());
        EXPECT_NE(str(fieldArea(pane)->toPlainText()).find("propose changes"), std::string::npos);
        clickText(pane, "Ask");
        settle();
        EXPECT_TRUE(find(pane, "Nothing is missing."));
        EXPECT_FALSE(find(pane, "kniha č.pdf, pages 2, 3 of 3")) << "they went with the question";
        clickText(pane, "Close");
    });
    menu("Ask Claude about your notes…");
    settle();
    ASSERT_EQ(aiRequests.size(), 1u);
    const std::string& messages = aiRequests[0].messages;
    EXPECT_NE(messages.find(R"("type":"document","title":"kniha č.pdf, pages 2, 3 of 3")"), std::string::npos) << messages.substr(0, 500);
}

TEST_F(WindowTest, ProposalsOfClaudeAreAppliedOneByOne)
{
    settings.aiKey = "sk-test";
    restart();
    const Id a = add("Garden", "Tomatoes need water.");
    const std::string uuid = store().info(a)->uuid;
    show(a);
    ai::Result wish;
    wish.wantsTools = true;
    wish.content = R"([{"type":"tool_use","id":"1","name":"read_note","input":{"note":"ID"}},{"type":"tool_use","id":"2","name":"propose_tags","input":{"note":"ID","add":["plants"],"reason":"It is about plants."}},)"
                   R"({"type":"tool_use","id":"3","name":"propose_text","input":{"note":"ID","changes":[{"old_text":"Tomatoes","new_text":"[[Tomatoes]]"}],"reason":"A link."}}])";
    for (auto at = wish.content.find("ID"); at != std::string::npos; at = wish.content.find("ID"))
        wish.content.replace(at, 2, uuid);
    ai::Result end;
    end.text = "Two proposals.";
    end.content = R"([{"type":"text","text":"Two proposals."}])";
    aiResults = {wish, end};
    answer([this, a](QWidget* pane) {
        type("Propose something.");
        clickText(pane, "Ask");
        settle();
        EXPECT_TRUE(find(pane, "2 proposals wait for you"));
        EXPECT_TRUE(find(pane, "It is about plants."));
        EXPECT_TRUE(store().tags(a).empty());
        clickText(pane, "Refuse");
        settle();
        EXPECT_TRUE(find(pane, "Refused"));
        EXPECT_TRUE(find(pane, "Change the text of 'Garden'"));
        clickText(pane, "Apply"); // of the second one
        settle();
        EXPECT_EQ(source(), "[[Tomatoes]] need water.") << "seen in the window at once";
        clickText(pane, "Take it back");
        settle();
        EXPECT_EQ(source(), "Tomatoes need water.");
        clickText(pane, "Consider it again");
        settle();
        EXPECT_FALSE(find(pane, "Refused"));
        clickText(pane, "Consider it again"); // the second one, which was taken back
        settle();
        clickText(pane, "Apply all");
        settle();
        EXPECT_EQ(source(), "[[Tomatoes]] need water.");
        EXPECT_FALSE(store().tags(a).empty());
        clickText(pane, "Take all back");
        settle();
        EXPECT_EQ(source(), "Tomatoes need water.");
        EXPECT_TRUE(store().tags(a).empty());
        clickText(pane, "Consider it again"); // the first one
        settle();
        clickText(pane, "Apply");
        settle();
        clickText(pane, "Close");
    });
    key(Qt::Key_F12);
    settle();
    EXPECT_NE(aiRequests.at(0).tools.find("propose_split"), std::string::npos);
    EXPECT_EQ(store().tags(a), (std::vector<std::string>{"plants"}));
}

TEST_F(WindowTest, ClaudeCodeWorksInPlaceOfTheApi)
{
    settings.aiKey = "sk-test";
    settings.aiByProgram = true;
    settings.aiProgram = platform::programFile().string(); // any program: it is not started here
    restart();
    show(add("A", "text"));
    editor()->selectAll();
    aiResult.text = "Text.";
    answerWith("Apply");
    key(Qt::Key_G, ctrl(true));
    ASSERT_EQ(aiRequests.size(), 1u);
    EXPECT_EQ(aiRequests[0].program, settings.aiProgram);
    EXPECT_EQ(aiRequests[0].apiKey, "");
    EXPECT_EQ(source(), "Text.");

    // A question: the program uses the tools while it works.
    aiResult.text = "It is there.";
    aiResult.content = R"([{"type":"text","text":"It is there."}])";
    answer([this](QWidget* pane) {
        whileAi = [this, pane](const ai::Request& request) {
            const auto found = request.useTool(1, "find_notes", "{}");
            EXPECT_FALSE(found.isError);
            EXPECT_NE(found.text.find("\"title\":\"A\""), std::string::npos) << found.text;
            EXPECT_TRUE(find(pane, "Looked at the notes that were changed last…"));
        };
        fieldArea(pane)->setPlainText("Where?");
        clickText(pane, "Ask");
        ASSERT_EQ(aiRequests.size(), 2u);
        EXPECT_EQ(aiRequests[1].program, settings.aiProgram);
        EXPECT_NE(aiRequests[1].message.find("Where?"), std::string::npos);
        settle();
        EXPECT_TRUE(find(pane, "It is there."));
        clickText(pane, "Close");
    });
    key(Qt::Key_F12);
    EXPECT_EQ(aiRequests.size(), 2u);
}

TEST_F(WindowTest, TheSettingsLetClaudeCodeWork)
{
    settings.aiByProgram = true;
    settings.aiProgram = (directory / "nothing").string();
    restart();
    show(add("A", "text"));
    editor()->selectAll();
    aiResult.text = "Text.";
    answer([this](QWidget* pane) {
        EXPECT_TRUE(find(pane, "Claude Code was not found."));
        clickText(pane, "Settings…");
    });
    answer([this](QWidget* pane) {
        const auto key = field(pane, "sk-ant-…");
        EXPECT_FALSE(key->isEnabled());
        auto* const by = first<QComboBox>(pane, [](QComboBox* box) { return box->count() == 2 && box->itemText(0).startsWith("The Claude API"); });
        ASSERT_NE(by, nullptr);
        EXPECT_EQ(by->currentIndex(), 1);
        by->setCurrentIndex(0);
        EXPECT_TRUE(key->isEnabled());
        key->setText("sk-new");
        clickText(pane, "OK");
    });
    answerWith("Apply");
    key(Qt::Key_G, ctrl(true));
    EXPECT_FALSE(settings.aiByProgram);
    EXPECT_EQ(settings.aiKey, "sk-new");
    ASSERT_EQ(aiRequests.size(), 1u);
    EXPECT_EQ(aiRequests[0].program, "");
}

TEST_F(WindowTest, TheGraphRemembersParentsAndChildren)
{
    const Id parent = add("Parent");
    add("Child", {}, parent);
    show(parent);
    const auto look = [this](bool wanted, bool changes) {
        answer([this, wanted, changes](QWidget* pane) {
            const auto box = first<QCheckBox>(pane);
            EXPECT_EQ(box->isChecked(), wanted);
            if (changes)
                clickText(pane, "Parents and children");
            clickText(pane, "Close");
        });
        menu("Graph of notes…");
        settle();
    };
    EXPECT_FALSE(settings.graphParents);
    look(false, true);
    EXPECT_TRUE(settings.graphParents) << "it is stored";
    look(true, false);
    look(true, true);
    EXPECT_FALSE(settings.graphParents);
    look(false, false);
}

TEST_F(WindowTest, TheGraphRemembersWhatItShows)
{
    const Id note = add("A");
    show(note);
    const auto look = [this](int wanted, int next) {
        answer([this, wanted, next](QWidget* pane) {
            const auto scope = first<QComboBox>(pane);
            EXPECT_EQ(scope->currentIndex(), wanted);
            scope->setCurrentIndex(next);
            clickText(pane, "Close");
        });
        menu("Graph of notes…");
        settle();
    };
    look(0, 1);
    EXPECT_EQ(settings.graphScope, 1) << "it is stored";
    look(1, 2);
    look(2, 2);
    EXPECT_EQ(settings.graphScope, 2);
    store().trashNote(note); // now there is nothing to be around
    window->notesChanged();
    settle();
    look(0, 0);
    EXPECT_EQ(settings.graphScope, 2) << "the choice waits for the next note";
}

TEST_F(WindowTest, TheGraphGoesAsFarAroundTheNoteAsWanted)
{
    add("D");
    add("C", "[[D]]");
    add("B", "[[C]]");
    show(add("A", "[[B]]"));
    answer([this](QWidget* pane) {
        const auto depth = first<QSpinBox>(pane);
        EXPECT_FALSE(depth->isEnabled()) << "a whole tree has no depth";
        first<QComboBox>(pane)->setCurrentIndex(2); // around this note
        EXPECT_TRUE(depth->isEnabled());
        EXPECT_EQ(depth->value(), 2);
        EXPECT_TRUE(find(pane, "3 notes, 2 links"));
        depth->setValue(1);
        EXPECT_TRUE(find(pane, "2 notes, 1 link"));
        depth->setValue(3);
        EXPECT_TRUE(find(pane, "4 notes, 3 links"));
        clickText(pane, "Close");
    });
    menu("Graph of notes…");
    settle();
    EXPECT_EQ(settings.graphDepth, 3) << "it is stored";
    answer([this](QWidget* pane) {
        EXPECT_EQ(first<QSpinBox>(pane)->value(), 3);
        EXPECT_TRUE(find(pane, "4 notes, 3 links"));
        clickText(pane, "Close");
    });
    menu("Graph of notes…");
    settle();
}

TEST_F(WindowTest, TheGraphIsAroundTheSelectedNoteWhileASheetIsShown)
{
    add("B");
    show(add("A & C", "[[B]]"));
    menu("Sheets of this tree");
    settle();
    ASSERT_EQ(window->currentPage(), nullptr);
    answer([this](QWidget* pane) {
        const auto scope = first<QComboBox>(pane);
        ASSERT_EQ(scope->count(), 3);
        EXPECT_FALSE(find(pane, "A & C"));
        scope->setCurrentIndex(2);
        EXPECT_TRUE(find(pane, "A & C")) << "it tells which note is meant";
        EXPECT_TRUE(find(pane, "2 notes, 1 link"));
        EXPECT_TRUE(first<QSpinBox>(pane)->isEnabled());
        clickText(pane, "Close");
    });
    menu("Graph of notes…");
    settle();
    EXPECT_EQ(settings.graphScope, 2);
}

TEST_F(WindowTest, TheGraphAsksForTheNoteInTheMiddle)
{
    add("Far", "[[Near]]");
    add("Near", "[[Middle]]");
    add("Middle");
    add("Alone");
    const Id empty = store().createTree("Empty").id;
    window->notesChanged();
    settle();
    while (window->currentPage() != nullptr)
        key(Qt::Key_W, ctrl());
    first<NoteTree>(window)->showTree(empty); // where no note is selected
    settle();
    const auto pick = [this](const std::string& title) {
        answer([this, title](QWidget* list) {
            first<QLineEdit>(list)->setText(qs(title));
            settle();
            clickText(list, title.empty() ? "Cancel" : "Choose");
        });
    };
    answer([this, pick](QWidget* pane) {
        const auto scope = first<QComboBox>(pane);
        pick("");
        scope->setCurrentIndex(2);
        settle();
        EXPECT_EQ(scope->currentIndex(), 0) << "without a note nothing is around it";
        EXPECT_FALSE(first<QSpinBox>(pane)->isEnabled());
        EXPECT_EQ(settings.graphScope, 0);
        pick("Middle");
        scope->setCurrentIndex(2);
        settle();
        EXPECT_EQ(scope->currentIndex(), 2);
        EXPECT_TRUE(find(pane, "3 notes, 2 links"));
        pick("Alone");
        clickText(pane, "Middle");
        settle();
        EXPECT_TRUE(find(pane, "Alone"));
        EXPECT_TRUE(find(pane, "1 note, 0 links"));
        pick("");
        clickText(pane, "Alone");
        settle();
        EXPECT_TRUE(find(pane, "1 note, 0 links")) << "it stays";
        clickText(pane, "Close");
    });
    menu("Graph of notes…");
    settle();
    EXPECT_EQ(settings.graphScope, 2);
}

TEST_F(WindowTest, ClaudeAsksForItsKey)
{
    show(add("A", "text"));
    editor()->selectAll();
    aiResult.text = "Text.";
    answerWith("Settings…");
    answer([this](QWidget* pane) {
        field(pane, "sk-ant-…")->setText(" sk-new ");
        clickText(pane, "OK");
    });
    answerWith("Apply");
    key(Qt::Key_G, ctrl(true));
    EXPECT_EQ(settings.aiKey, "sk-new");
    ASSERT_EQ(aiRequests.size(), 1u);
    EXPECT_EQ(aiRequests[0].model, "claude-opus-5-6");
    EXPECT_EQ(source(), "Text.");
}

TEST_F(WindowTest, ANoteIsExportedAndOpened)
{
    const Id a = add("Parent", "text");
    add("Child", {}, a);
    answer([this](QWidget* pane) {
        EXPECT_TRUE(find(pane, "The web pages are ready."));
        clickText(pane, "Open");
    });
    window->exportTo({a}, directory);
    ASSERT_EQ(opened.size(), 1u);
    EXPECT_EQ(opened[0], (directory / "parent" / "index.html").string());
    EXPECT_TRUE(std::filesystem::exists(directory / "parent" / "pages" / "child.html"));
}

TEST_F(WindowTest, TheMenuOfTheTreeMeansTheNoteBelowThePointer)
{
    const Id a = add("A"), b = add("B");
    show(a);
    const auto cells = first<NoteTree>(window);
    askForMenu(find(cells, "B"));
    EXPECT_EQ(page()->noteId(), a) << "the menu does not open the note";
    EXPECT_EQ(tabs(), (Titles{"A"}));
    chooseFromMenu("Open in a new tab");
    settle();
    EXPECT_EQ(tabs(), (Titles{"A", "B"}));
    EXPECT_EQ(page()->noteId(), b);

    show(a);
    askForMenu(find(cells, "B"));
    chooseFromMenu("Favourite");
    settle();
    EXPECT_TRUE(store().info(b)->favorite);
    EXPECT_FALSE(store().info(a)->favorite);
    EXPECT_EQ(page()->noteId(), a);

    askForMenu(find(cells, "A"));
    chooseFromMenu("Open in a new tab");
    settle();
    EXPECT_TRUE(shows("'A' is open in this tab already.")) << "it says why nothing happens";
}

TEST_F(WindowTest, TheLookCanBeDark)
{
    show(add("A", "# one\n\ntext [[A]]"));
    const auto fill = [this](const std::string& text) { return formatInPreview(text).foreground().color(); };
    const auto lightText = fill("text ");
    key(Qt::Key_F8);
    EXPECT_TRUE(settings.dark) << "it is kept";
    EXPECT_NE(fill("text "), lightText);
    EXPECT_EQ(fill("one"), QColor(qs(Settings::DEFAULT_DARK_HEADING_COLORS[0])));
    restart();
    EXPECT_NE(fill("text "), lightText);
    key(Qt::Key_F8);
    EXPECT_EQ(fill("text "), lightText);
}

TEST_F(WindowTest, LinksAreSuggestedWhileTheyAreTyped)
{
    add("std::vector");
    add("std::map");
    show(add("A"));
    editor()->setFocus();
    type("see [[std");
    settle();
    const auto popup = [this] { return first<QWidget>(window, [](QWidget* each) { return hasClass(each, "completion") && each->isVisible(); }); };
    ASSERT_NE(popup(), nullptr);
    EXPECT_TRUE(find(popup(), "std::map"));
    EXPECT_TRUE(find(popup(), "std::vector"));
    type("::ve");
    settle();
    ASSERT_NE(popup(), nullptr);
    EXPECT_FALSE(find(popup(), "std::map")) << "the list follows the typing";
    key(Qt::Key_Return);
    EXPECT_EQ(source(), "see [[std::vector]]");
    type(" and");
    settle();
    EXPECT_EQ(source(), "see [[std::vector]] and") << "the typing goes on behind the link";
    EXPECT_EQ(popup(), nullptr);

    type(" [[");
    settle();
    ASSERT_NE(popup(), nullptr);
    key(Qt::Key_Escape);
    type("s");
    settle();
    EXPECT_EQ(popup(), nullptr) << "it stays closed for this link";
    key(Qt::Key_Return);
    EXPECT_EQ(source(), "see [[std::vector]] and [[s\n") << "Enter is a new line again";

    type("[[std::");
    settle();
    ASSERT_NE(popup(), nullptr);
    click(find(popup(), "std::map"));
    settle();
    EXPECT_EQ(source(), "see [[std::vector]] and [[s\n[[std::map]]") << "with the mouse too";
}

TEST_F(WindowTest, ANoteWhoseTitleWouldNotBeReadIsShownByItsUuid)
{
    const Id starred = add("*Stars*", "in the sky");
    show(add("Menu"));
    editor()->setFocus();
    type("![[Star");
    settle();
    key(Qt::Key_Return);
    settle();
    EXPECT_EQ(source(), "![[" + store().info(starred)->uuid + "]]") << "between these brackets, stars are still stars";
    wait(1200); // for the preview
    EXPECT_TRUE(find(preview(), "in the sky"));
    EXPECT_TRUE(find(preview(), "*Stars*"));
    // A link has no such trouble.
    editor()->selectAll();
    type("[[Star");
    settle();
    key(Qt::Key_Return);
    EXPECT_EQ(source(), "[[*Stars*]]");
}

TEST_F(WindowTest, NotesAreSuggestedToBeShownInPlace)
{
    const Id soup = add("Soup", "# Salt");
    const Id odd = add("Soup []");
    const Id menu = add("Menu");
    window->vault().attachData(menu, "soup.txt", "x");
    show(menu);
    editor()->setFocus();
    const auto popup = [this] { return first<QWidget>(window, [](QWidget* each) { return hasClass(each, "completion") && each->isVisible(); }); };
    type("![[sou");
    settle();
    ASSERT_NE(popup(), nullptr);
    EXPECT_TRUE(find(popup(), "soup.txt"));
    EXPECT_TRUE(find(popup(), "Soup []"));
    click(find(popup(), "Soup"));
    settle();
    EXPECT_EQ(source(), "![[Soup]]");
    type(" ![[Soup#");
    settle();
    ASSERT_NE(popup(), nullptr);
    key(Qt::Key_Return);
    EXPECT_EQ(source(), "![[Soup]] ![[Soup#Salt]]");
    type(" ![[Soup");
    settle();
    ASSERT_NE(popup(), nullptr);
    click(find(popup(), "Soup []"));
    settle();
    EXPECT_NE(source().find("![[" + store().info(odd)->uuid + "|Soup]]"), std::string::npos) << source() << ": a raw link cannot be shown in place";
    wait(1200);
    EXPECT_EQ(store().backlinks(soup).size(), 1u);
}

TEST_F(WindowTest, LinksLeadToHeadings)
{
    std::string text = "# First\n";
    for (int i = 0; i < 80; ++i)
        text += "\nline\n";
    const Id b = add("Garden", text + "\n## Tomatoes [red]\n\nend");
    const Id a = add("A", "# Mine\n\n");
    show(a);
    editor()->setFocus();
    editor()->moveCursor(QTextCursor::End);
    type("[[Garden#t");
    settle();
    const auto popup = [this] { return first<QWidget>(window, [](QWidget* each) { return hasClass(each, "completion") && each->isVisible(); }); };
    ASSERT_NE(popup(), nullptr);
    EXPECT_TRUE(find(popup(), "Tomatoes red"));
    EXPECT_TRUE(find(popup(), "First")) << "it has a t, too";
    type("om");
    settle();
    key(Qt::Key_Return);
    EXPECT_EQ(source(), "# Mine\n\n[[Garden#Tomatoes red]]");
    type(" [[#");
    settle();
    ASSERT_NE(popup(), nullptr);
    key(Qt::Key_Return);
    EXPECT_EQ(source(), "# Mine\n\n[[Garden#Tomatoes red]] [[#Mine]]");
    wait(600);

    page()->setMode(NotePage::Mode::Split);
    settle();
    clickText(page(), "Garden › Tomatoes red");
    settle();
    EXPECT_EQ(page()->noteId(), b);
    EXPECT_EQ(caret(), static_cast<int>(store().note(b)->content.find("Tomatoes [red]")));
    EXPECT_GT(sourceScrolled(), 100);

    // One that is not there says so; the note is shown all the same.
    window->followLink(b, "A#Nothing", false);
    settle();
    EXPECT_EQ(page()->noteId(), a);
    EXPECT_TRUE(shows("'A' has no heading 'Nothing'."));
    // A note that is still to be made gets its own name only.
    answer([this](QWidget* pane) {
        EXPECT_TRUE(find(pane, "Create the note 'New one'?"));
        clickText(pane, "Create");
    });
    window->followLink(a, "New one#Part", false);
    settle();
    EXPECT_EQ(page()->title(), "New one");
}

TEST_F(WindowTest, SuggestionsStayInsideOfTheWindow)
{
    for (int i = 0; i < 10; ++i)
        add("Note " + std::to_string(i));
    std::string text;
    for (int i = 0; i < 100; ++i)
        text += "line\n";
    show(add("A", text));
    editor()->setFocus();
    editor()->moveCursor(QTextCursor::End);
    type("[[Note");
    settle();
    QWidget* const popup = styled<QWidget>(window, "completion");
    ASSERT_NE(popup, nullptr);
    const QRect box(popup->mapToGlobal(QPoint(0, 0)), popup->size()), whole(window->mapToGlobal(QPoint(0, 0)), window->size());
    EXPECT_TRUE(whole.contains(box)) << "a part outside would not be seen";
}

TEST_F(WindowTest, APictureIsPasted)
{
    const Id a = add("A", "text ");
    show(a);
    editor()->setFocus();
    editor()->moveCursor(QTextCursor::End);
    QApplication::clipboard()->clear();
    pasted.picture = "PNG";
    pasted.pictureExtension = ".png";
    key(Qt::Key_V, ctrl());
    ASSERT_EQ(store().attachments(a).size(), 1u);
    const std::string name = store().attachments(a)[0].fileName;
    EXPECT_EQ(source(), "text ![[" + name + "]]");
    EXPECT_TRUE(name.ends_with(".png"));

    QApplication::clipboard()->setText("words");
    key(Qt::Key_V, ctrl());
    EXPECT_EQ(source(), "text ![[" + name + "]]words") << "text comes first";
    store().setProtected(a, true, false);
    window->notesChanged();
    settle();
    QApplication::clipboard()->clear();
    key(Qt::Key_V, ctrl());
    EXPECT_EQ(store().attachments(a).size(), 1u);
}

TEST_F(WindowTest, TheNoteOfTodayIsOneKeyAway)
{
    key(Qt::Key_D, ctrl(true));
    settle();
    const Id day = page()->noteId();
    EXPECT_EQ("Notes / Daily notes / " + today().substr(0, 4) + " / " + today().substr(5, 2) + " / " + today(), store().pathText(day));
    type("written at once");
    show(add("A"));
    key(Qt::Key_D, ctrl(true));
    settle();
    EXPECT_EQ(page()->noteId(), day);
    EXPECT_EQ(source(), "written at once");
}

TEST_F(WindowTest, ANoteIsMadeOfATemplate)
{
    answerWith("OK"); // it tells what a template is
    key(Qt::Key_U, ctrl(true));
    settle();
    const Id model = add("Meeting", "# {{title}}\n\nAgenda: {{cursor}}\n");
    store().addTag(model, "template");
    answerWith("Next");
    answer([this](QWidget* pane) {
        type("Team");
        clickText(pane, "OK");
    });
    key(Qt::Key_U, ctrl(true));
    settle();
    EXPECT_EQ(titleText(), "Team");
    type("budget");
    EXPECT_EQ(source(), "# Team\n\nAgenda: budget\n");
}

TEST_F(WindowTest, ANoteIsDuplicated)
{
    const Id id = add("Soup", "water");
    store().addTag(id, "hot");
    show(id);
    append(" and salt"); // not saved yet
    answer([this](QWidget* pane) {
        settle();
        EXPECT_EQ(str(field(pane, "Title")->text()), "Soup (copy)");
        type("Stew"); // in place of it
        key(Qt::Key_Return);
    });
    key(Qt::Key_F2, Qt::ShiftModifier);
    settle();
    EXPECT_EQ(titleText(), "Stew");
    EXPECT_EQ(source(), "water and salt");
    const Id copy = store().quickFind("Stew").front().id;
    EXPECT_TRUE(store().tags(copy).empty());
    // The two are separate from now on.
    append(" and leek");
    window->saveAll();
    EXPECT_EQ(store().note(id)->content, "water and salt");
    EXPECT_EQ(store().note(copy)->content, "water and salt and leek");

    show(id);
    answer([this](QWidget* pane) {
        clickText(pane, "Also its tags, properties and sources");
        clickText(pane, "Duplicate");
    });
    menu("Duplicate…");
    settle();
    EXPECT_EQ(titleText(), "Soup (copy)");
    EXPECT_EQ(store().tags(store().quickFind("Soup (copy)").front().id), (std::vector<std::string>{"hot"}));
    show(id);
    const int before = store().noteCount();
    answerWith("Cancel");
    menu("Duplicate…");
    settle();
    EXPECT_EQ(store().noteCount(), before);
}

TEST_F(WindowTest, LettersGrowAndShrink)
{
    show(add("A", "text"));
    const auto size = [this] { return formatInPreview("text").font().pixelSize(); };
    key(Qt::Key_Equal, ctrl());
    key(Qt::Key_Plus, ctrl());
    EXPECT_EQ(size(), 16);
    EXPECT_EQ(editor()->font().pixelSize(), 15);
    EXPECT_EQ(settings.previewFontSize, 16) << "it is kept";
    key(Qt::Key_Minus, ctrl());
    EXPECT_EQ(size(), 15);
    wheel(editor(), 40, ctrl());
    EXPECT_EQ(editor()->font().pixelSize(), 15);
    EXPECT_EQ(size(), 15) << "the wheel changes what is below the pointer";
}

TEST_F(WindowTest, FontsStayWhateverHappensToThePage)
{
    const Id first = add("A", "text"), second = add("B", "other");
    const auto check = [this](const char* when, int size) {
        SCOPED_TRACE(when);
        for (const QWidget* each : {static_cast<QWidget*>(editor()), editor()->viewport()}) // what stands there while there is no text is drawn with the font of the second
        {
            EXPECT_EQ(each->font().families().value(0), monospaceFamily());
            EXPECT_EQ(each->font().pixelSize(), size);
        }
        EXPECT_DOUBLE_EQ(editor()->tabStopDistance(), 8 * QFontMetricsF(editor()->font()).horizontalAdvance(' '));
        const auto buttons = page()->findChildren<QPushButton*>();
        const auto bold = std::ranges::find_if(buttons, [](const QPushButton* each) { return each->text() == "B"; });
        ASSERT_NE(bold, buttons.end());
        EXPECT_TRUE((*bold)->font().bold());
    };
    show(first);
    check("in the first tab", 13);
    window->openNote(second, true);
    settle();
    check("in a new tab", 13);
    Settings changed = window->settings();
    changed.dark = !changed.dark;
    window->setSettings(changed);
    settle();
    check("in the other look", 13);
    changed.scale = 200;
    changed.editorFontSize = 15;
    window->setSettings(changed);
    settle();
    check("twice as large", 30);
    changed.scale = 100;
    changed.editorFontSize = 13;
    window->setSettings(changed);
    show(first);
    show(second);
    check("small again", 13);
}

TEST_F(WindowTest, FoldersAreChosenAndMade)
{
    std::filesystem::create_directories(directory / "start" / "inner");
    std::ofstream(directory / "start" / "file.txt") << "x";
    answer([this](QWidget* pane) {
        EXPECT_TRUE(find(pane, "▸ inner"));
        EXPECT_FALSE(find(pane, "    file.txt")) << "only folders";
        answer([this](QWidget* question) {
            type("web");
            clickText(question, "OK");
        });
        press(pane, "New folder…");
        clickText(pane, "Select this folder");
    });
    const auto folder = dialogs::chooseFolder(*window, "Where?", directory / "start");
    ASSERT_TRUE(folder.has_value());
    EXPECT_EQ(*folder, std::filesystem::canonical(directory / "start") / "web");
    EXPECT_TRUE(std::filesystem::is_directory(*folder));

    answer([this](QWidget* pane) {
        EXPECT_FALSE(find(pane, "Choose")->isEnabled());
        clickText(pane, "    file.txt");
        clickText(pane, "Choose");
    });
    EXPECT_EQ(dialogs::chooseFiles(*window, "Which?", directory / "start").size(), 1u);
    answer([this](QWidget* pane) {
        auto* const place = first<QLineEdit>(pane);
        place->setFocus();
        place->setText("/no/such/folder");
        key(Qt::Key_Return);
        EXPECT_NE(textsIn(pane).find("folder' cannot be opened: "), std::string::npos) << "said here, not in a window of its own; why is said in the words of the system";
        clickText(pane, "Cancel");
    });
    EXPECT_FALSE(dialogs::chooseFolder(*window, "Where?", directory / "start").has_value());
}

#if !defined(_WIN32)
TEST_F(WindowTest, TheSettingsTellIfNothingCanPlayTheSound)
{
    const QByteArray path = qgetenv("PATH");
    const auto hint = [this] {
        bool isShown = false;
        answer([&isShown](QWidget* pane) {
            isShown = static_cast<bool>(find(pane, "A sound when a task is overdue or a reminder comes; it needs pw-play, paplay or aplay, and none is installed"));
            clickText(pane, "Cancel");
        });
        key(Qt::Key_Comma, ctrl());
        settle();
        return isShown;
    };
    setVariable("PATH", directory.string());
    EXPECT_TRUE(hint());
    std::ofstream(directory / "aplay") << "#!/bin/sh\n";
    std::filesystem::permissions(directory / "aplay", std::filesystem::perms::owner_all);
    EXPECT_FALSE(hint());
    qputenv("PATH", path);
}
#endif

TEST_F(WindowTest, TheWholeInterfaceGrows)
{
    show(add("A", "text"));
    const auto height = [this] { return find(page(), "Details")->height(); };
    const int before = height();
    answer([this](QWidget* pane) {
        pane->findChild<QSpinBox*>("scale")->setValue(200); // the first one
        clickText(pane, "OK");
    });
    key(Qt::Key_Comma, ctrl());
    settle();
    EXPECT_EQ(settings.scale, 200);
    EXPECT_NEAR(height(), 2 * before, 4);
    EXPECT_EQ(formatInPreview("text").font().pixelSize(), 28);
    settings.scale = 100;
    restart();
    EXPECT_NEAR(height(), before, 1);
}

TEST_F(WindowTest, BothSidesOfTheSplitViewScrollTogether)
{
    // Tall on one side and short on the other: a table of many short lines, then long paragraphs.
    std::string text = "# Start\n\n";
    for (int i = 0; i < 40; ++i)
        text += "<!-- a comment that the preview does not show -->\n\n";
    for (int i = 0; i < 40; ++i)
        text += "## Part " + std::to_string(i) + "\n\nWords of the part.\n\n";
    show(add("A", text));
    page()->setMode(NotePage::Mode::Split);
    settle();
    MarkdownView* const preview = this->preview();
    EXPECT_EQ(scrolled(preview), 0);
    const auto partInPreview = [&](const std::string& part) { return find(preview, part).box.top(); };
    const auto partInSource = [&](const std::string& part) {
        QTextCursor cursor(editor()->document());
        cursor.setPosition(static_cast<int>(text.find(part + "\n")));
        return editor()->cursorRect(cursor).top();
    };

    for (int i = 0; i < 200 && partInSource("Part 15") > 150; ++i)
        wheel(editor(), -40);
    EXPECT_GT(scrolled(preview), 0.1);
    EXPECT_NEAR(partInPreview("Part 15"), partInSource("Part 15"), 40) << "the same part is seen on both sides";
    wheelToEnd(editor(), true);
    EXPECT_NEAR(scrolled(preview), 1, 0.001) << "both reach the end";
    wheelToEnd(editor(), false);
    EXPECT_NEAR(scrolled(preview), 0, 0.001);

    wheelToEnd(preview, true);
    const double end = sourceScrolled();
    EXPECT_GT(end, 500) << "the preview leads the source too";
    wheel(preview, 300);
    EXPECT_LT(sourceScrolled(), end);
    const double place = scrolled(preview);
    settle();
    EXPECT_EQ(scrolled(preview), place) << "and nothing moves by itself";
    wheelToEnd(preview, false);
    EXPECT_NEAR(sourceScrolled(), 0, 0.5);
}

TEST_F(WindowTest, ANoteIsExportedAsMarkdown)
{
    const Id a = add("Parent", "to [[Child]] and [[Nobody]]");
    add("Child", {}, a);
    answer([this](QWidget* pane) {
        EXPECT_TRUE(find(pane, "The markdown files are ready."));
        clickText(pane, "Open");
    });
    window->exportTo({a}, directory, false);
    EXPECT_EQ(opened, (std::vector<std::string>{(directory / "Parent").string()}));
    EXPECT_TRUE(std::filesystem::exists(directory / "Parent" / "Child.md"));
}

TEST_F(WindowTest, MenusFollowTheLook)
{
    show(add("A"));
    const auto ground = [this] {
        // The menu itself, as it is painted: the colour of its ground.
        QMenu* const note = menuOf("&Note");
        note->popup(window->mapToGlobal(QPoint(20, 40)));
        settle();
        const QColor pixel = note->grab().toImage().pixelColor(note->width() - 6, note->height() / 2);
        note->close();
        settle();
        return pixel;
    };
    const QColor light = ground();
    EXPECT_GT(light.lightness(), 200);
    key(Qt::Key_F8);
    EXPECT_LT(ground().lightness(), 80);
    key(Qt::Key_F8);
    EXPECT_EQ(ground(), light) << "nothing of the dark look is left";
}

TEST_F(WindowTest, HeadingsLeadToTheirPlaces)
{
    std::string text;
    for (int i = 0; i < 30; ++i)
        text += "## Part " + std::to_string(i) + "\n\nWords.\n\nMore words.\n\n";
    show(add("A", text));
    page()->setMode(NotePage::Mode::Split);
    settle();
    const auto details = styled<QWidget>(page(), "contents-scroll");
    ASSERT_NE(details, nullptr);
    MarkdownView* const preview = this->preview();
    clickText(details, "Part 4");
    settle();
    EXPECT_EQ(caret(), static_cast<int>(text.find("Part 4")));
    EXPECT_GT(sourceScrolled(), 0);
    EXPECT_NEAR(find(preview, "Part 4").box.top(), 10, 25) << "in the preview too";

    page()->setMode(NotePage::Mode::Preview);
    settle();
    answer([this](QWidget* pane) {
        type("part 17");
        settle();
        clickText(pane, "Go");
    });
    key(Qt::Key_O, ctrl(true));
    settle();
    EXPECT_NEAR(find(preview, "Part 17").box.top(), 10, 25);

    page()->setMode(NotePage::Mode::Edit);
    write("# New\n");
    EXPECT_TRUE(waitFor([&] { return static_cast<bool>(find(details, "New")); })) << "the list follows the text";
    EXPECT_FALSE(find(details, "Part 4"));
}

TEST_F(WindowTest, ATaskComesOnCertainDays)
{
    const Id note = add("Garden");
    show(note);
    Tasks tasks(store());
    const auto combos = [](QWidget* pane) { return pane->findChildren<QComboBox*>(); };
    answer([&](QWidget* pane) {
        type("Bins");
        combos(pane)[0]->setCurrentText("Week on");
        EXPECT_TRUE(combos(pane)[1]->isVisible());
        EXPECT_FALSE(combos(pane)[2]->isVisible());
        combos(pane)[1]->setCurrentText("Monday");
        clickText(pane, "Create");
    });
    press(page(), "+ Task");
    settle();
    ASSERT_EQ(tasks.all(true).size(), 1u);
    Task made = tasks.all(true)[0];
    EXPECT_EQ(made.repeatOn, "monday");
    EXPECT_EQ(made.repeatDays, 0);
    EXPECT_EQ(weekdayOf(made.deadline), 0) << "the next Monday";
    EXPECT_TRUE(find(page(), "⟳ every Monday"));

    const auto edit = [&](std::function<void(QWidget*)> action) {
        answer(std::move(action));
        window->command(Host::Command::EditTask, made.id);
        settle();
        made = *tasks.task(made.id);
    };
    edit([&](QWidget* pane) {
        EXPECT_EQ(str(combos(pane)[0]->currentText()) + " " + str(combos(pane)[1]->currentText()), "Week on Monday");
        combos(pane)[0]->setCurrentText("Month on day");
        combos(pane)[2]->setCurrentText("31 (the last one)");
        clickText(pane, "Save");
    });
    EXPECT_EQ(made.repeatOn, "31");
    edit([&](QWidget* pane) {
        EXPECT_EQ(str(combos(pane)[2]->currentText()), "31 (the last one)");
        combos(pane)[0]->setCurrentText("Other…");
        pane->findChild<QSpinBox*>()->setValue(9);
        clickText(pane, "Save");
    });
    EXPECT_EQ(made.repeatOn + std::to_string(made.repeatDays), "9");
    edit([&](QWidget* pane) {
        EXPECT_EQ(str(combos(pane)[0]->currentText()), "Other…");
        EXPECT_EQ(pane->findChild<QSpinBox*>()->value(), 9);
        clickText(pane, "Save");
    });
    EXPECT_EQ(made.repeatDays, 9) << "nothing was changed";
    edit([&](QWidget* pane) {
        combos(pane)[0]->setCurrentText("Never");
        clickText(pane, "Save");
    });
    EXPECT_FALSE(made.repeats());
}

TEST_F(WindowTest, TheHistoryHasTagsAndProperties)
{
    store().setHistoryRules(0, 100);
    const Id note = add("Garden", "text");
    store().addTag(note, "green");
    store().setProperty(note, "size", "small");
    store().removeTag(note, "green");
    store().setProperty(note, "size", "large");
    show(note);
    answer([](QWidget* dialog) {
        const auto list = first<RowList>(dialog);
        ASSERT_EQ(list->count(), 4);
        EXPECT_TRUE(find(dialog, "− size: small"));
        EXPECT_TRUE(find(dialog, "+ size: large"));
        EXPECT_FALSE(find(dialog, "− Tags: green"));
        list->setCurrentRow(1);
        settle();
        EXPECT_TRUE(find(dialog, "− Tags: green"));
        press(dialog, "Restore this version");
    });
    key(Qt::Key_H, ctrl(true));
    settle();
    EXPECT_EQ(store().tags(note), Titles{"green"});
    EXPECT_EQ(store().properties(note), (std::vector<Property>{{"size", "small"}}));
    EXPECT_TRUE(find(page(), "green")) << "the details follow";
}

TEST_F(WindowTest, TasksAreWrittenAndTickedOff)
{
    const Id note = add("Garden");
    show(note);
    answer([this](QWidget* pane) {
        type("Water the plants");
        styled<QLineEdit>(pane, "date-picker")->setText("2020-01-01");
        const auto repeat = first<QComboBox>(pane);
        repeat->setCurrentIndex(1); // 30 days
        clickText(pane, "ASAP: as soon as possible");
        clickText(pane, "Create");
    });
    press(page(), "+ Task");
    settle();
    Tasks tasks(store());
    ASSERT_EQ(tasks.all(true).size(), 1u);
    const Task made = tasks.all(true)[0];
    EXPECT_EQ(made.title, "Water the plants");
    EXPECT_EQ(made.deadline, "2020-01-01");
    EXPECT_EQ(made.repeatDays, 30);
    EXPECT_TRUE(made.asap);
    EXPECT_EQ(made.noteId, note);
    EXPECT_TRUE(shows("1 task overdue"));
    EXPECT_EQ(sounds, 1);
    window->checkDue();
    EXPECT_EQ(notified.size(), window->isActiveWindow() ? 0u : 1u);
    EXPECT_EQ(sounds, 1) << "it is heard once";
    EXPECT_TRUE(find(page(), "Water the plants")) << "at its note";

    key(Qt::Key_F9);
    const auto panel = styled<QWidget>(window, "tasks-panel");
    ASSERT_TRUE(find(panel, "Water the plants"));
    EXPECT_TRUE(find(panel, "Overdue (1)"));
    click(first<QCheckBox>(panel));
    settle();
    EXPECT_GE(tasks.all(true)[0].deadline, today()) << "it comes again";
    EXPECT_FALSE(shows("1 task overdue"));
    EXPECT_TRUE(find(panel, "Water the plants"));
}

TEST_F(WindowTest, ATaskNeedsNoNoteAndARightDate)
{
    show(add("A"));
    answer([this](QWidget* pane) {
        EXPECT_FALSE(find(pane, "Create")->isEnabled()) << "without a title";
        type("Think");
        styled<QLineEdit>(pane, "date-picker")->setText("someday");
        clickText(pane, "Create");
        EXPECT_TRUE(find(pane, "The deadline is not a date. Choose one from the calendar."));
        styled<QLineEdit>(pane, "date-picker")->setText("");
        clickText(pane, "Create");
    });
    key(Qt::Key_F9, ctrl());
    settle();
    Tasks tasks(store());
    ASSERT_EQ(tasks.all(false).size(), 1u);
    EXPECT_FALSE(tasks.all(false)[0].noteId.has_value());
    EXPECT_EQ(tasks.all(false)[0].deadline, "");
    const Id id = tasks.all(false)[0].id;
    answerWith("Delete");
    window->command(Host::Command::DeleteTask, id);
    settle();
    EXPECT_TRUE(tasks.all(true).empty());
}

TEST_F(WindowTest, RemindersStayUntilTheyAreSettled)
{
    const Id a = add("A"), b = add("B");
    show(a);
    answer([this](QWidget* pane) {
        type("look again");
        clickText(pane, "Remind me");
    });
    key(Qt::Key_Y, ctrl(true));
    settle();
    Tasks tasks(store());
    ASSERT_EQ(tasks.remindersOf(a).size(), 1u);
    const Reminder made = tasks.remindersOf(a)[0];
    EXPECT_EQ(made.days, 7);
    const auto bar = styled<QWidget>(window, "reminder-bar");
    EXPECT_FALSE(bar->isVisible());
    const auto list = styled<QWidget>(window, "tasks-panel");
    key(Qt::Key_F9);
    EXPECT_TRUE(find(list, "Reminders (1)")) << "also before its time has come";
    EXPECT_TRUE(find(list, "A"));

    show(b);
    tasks.snooze(made.id, nowMillis() - 1); // the week is over
    window->checkDue();
    settle();
    ASSERT_TRUE(bar->isVisible());
    EXPECT_TRUE(find(bar, "look again"));
    EXPECT_EQ(sounds, 1);
    restart();
    const auto again = styled<QWidget>(window, "reminder-bar");
    EXPECT_TRUE(again->isVisible()) << "also after a new start";
    clickText(again, "A");
    settle();
    EXPECT_EQ(page()->noteId(), a);

    clickText(again, "Later");
    settle();
    chooseFromMenu("In 3 days");
    settle();
    EXPECT_FALSE(again->isVisible());
    Tasks later(store());
    EXPECT_NEAR(static_cast<double>(later.remindersOf(a)[0].dueAt - nowMillis()), 3 * 86'400'000.0, 60'000);
    later.snooze(made.id, nowMillis() - 1);
    window->checkDue();
    settle();
    clickText(again, "Done");
    settle();
    EXPECT_FALSE(again->isVisible());
    EXPECT_TRUE(later.remindersOf(a).empty());
    EXPECT_FALSE(find(styled<QWidget>(window, "tasks-panel"), "Reminders (1)"));

    settings.sound = false;
    restart();
    const int before = sounds;
    Tasks last(store());
    last.snooze(last.remind(a, 1, "", nowMillis()), 1);
    window->checkDue();
    EXPECT_EQ(sounds, before) << "silent if the user wants";
}

TEST_F(WindowTest, TheDatabaseIsBackedUpWithWhatWasJustWritten)
{
    const Id note = add("A");
    show(note);
    write("just written");
    const auto folder = window->vault().directory();
    const auto copies = [&folder] {
        std::vector<std::filesystem::path> files;
        for (const auto& entry : std::filesystem::directory_iterator(folder))
            if (entry.path().filename().string().starts_with("tree-md-"))
                files.push_back(entry.path());
        return files;
    };
    ASSERT_TRUE(copies().empty());
    // No question comes, only the message that it is done.
    answer([this](QWidget* pane) {
        EXPECT_TRUE(find(pane, "The database is backed up."));
        clickText(pane, "OK");
    });
    menu("Back up the database");
    settle();
    ASSERT_EQ(copies().size(), 1u);
    const std::string name = copies()[0].filename().string(), form = "tree-md-dddd-dd-dd-dddd.sqlite3";
    ASSERT_EQ(name.size(), form.size()) << name;
    for (std::size_t i = std::string("tree-md-").size(); i < form.size(); ++i)
        EXPECT_TRUE(form[i] == 'd' ? name[i] >= '0' && name[i] <= '9' : name[i] == form[i] || i > form.find('.')) << name;
    EXPECT_EQ(Store(copies()[0]).note(note)->content, "just written");
    // A second one in the same minute does not replace the first.
    answerWith("OK");
    menu("Back up the database");
    settle();
    EXPECT_EQ(copies().size(), 2u);

    if (mayWriteEverywhere())
        return;
    std::filesystem::permissions(folder, std::filesystem::perms::owner_write, std::filesystem::perm_options::remove);
    answer([this](QWidget* pane) {
        EXPECT_TRUE(find(pane, "The database could not be backed up."));
        clickText(pane, "OK");
    });
    menu("Back up the database");
    settle();
    std::filesystem::permissions(folder, std::filesystem::perms::owner_write, std::filesystem::perm_options::add);
    EXPECT_EQ(copies().size(), 2u);
}

TEST_F(WindowTest, TheWholeVaultIsBackedUpAndRestored)
{
    const Id note = add("Diary", "before");
    (void)window->vault().attachData(note, "plan.txt", "the plan");
    show(note);
    write("just written");
    std::filesystem::create_directories(directory / "disk");
    answerWithPath(directory / "disk", "Select this folder");
    answer([this](QWidget* pane) {
        EXPECT_TRUE(find(pane, "The whole vault is backed up."));
        clickText(pane, "OK");
    });
    menu("Back up the whole vault…");
    settle();
    const std::vector<std::filesystem::directory_entry> files{std::filesystem::directory_iterator(directory / "disk"), {}};
    ASSERT_EQ(files.size(), 1u);
    EXPECT_EQ(whyNoFullBackup(files[0]), "");

    answerWithPath(files[0]);
    answer([this](QWidget* pane) {
        fieldWith(pane, AppConfig::defaultVaultDirectory().parent_path().string())->setText(qs((directory / "vault").parent_path().string()));
        const auto name = field(pane, "Name");
        name->setText("vault");
        clickText(pane, "Restore");
        EXPECT_TRUE(find(pane, "There is a vault of this name already."));
        name->setText("restored");
        clickText(pane, "Restore");
    });
    answerWith("Open it");
    menu("Restore a full backup…");
    settle();
    ASSERT_EQ(switched, std::vector{directory / "restored"});
    Vault restored(directory / "restored");
    EXPECT_EQ(restored.store().note(note)->content, "just written");
    EXPECT_TRUE(restored.attachmentFile(note, "plan.txt"));

    // Another file is refused before a place is asked for.
    std::ofstream(directory / "disk" / "x.zip") << "no archive";
    answerWithPath(directory / "disk" / "x.zip");
    answer([this](QWidget* pane) {
        EXPECT_TRUE(find(pane, "The backup could not be restored."));
        clickText(pane, "OK");
    });
    menu("Restore a full backup…");
    settle();
}

TEST_F(WindowTest, LongWorkShowsHowFarItIsAndCanBeCancelled)
{
    dialogs::workPatience = std::chrono::milliseconds(0);
    std::atomic<bool> go = false;
    answer([&](QWidget* pane) {
        EXPECT_TRUE(find(pane, "Something long"));
        go = true;
        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(20);
        while (!find(pane, "1 kB of 4 kB") && std::chrono::steady_clock::now() < end)
            settle();
        EXPECT_TRUE(find(pane, "1 kB of 4 kB"));
        clickText(pane, "Cancel");
    });
    EXPECT_FALSE(dialogs::work(window, "Something long", [&go](const WorkProgress& progress, const std::atomic<bool>& cancelled) {
        while (!cancelled)
        {
            if (go)
                progress(1024, 4096);
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return false;
    }));
    dialogs::workPatience = std::chrono::minutes(1);
    EXPECT_TRUE(dialogs::work(window, "Short", [](const WorkProgress&, const std::atomic<bool>&) { return true; }));
    EXPECT_THROW(dialogs::work(window, "Broken", [](const WorkProgress&, const std::atomic<bool>&) -> bool { throw std::runtime_error("no"); }), std::runtime_error);
}

TEST_F(WindowTest, TheMenusSayWhetherTheyProtectOrUnprotect)
{
    const Id a = add("A"), b = add("B");
    show(a);
    const auto offers = [&](const std::string& text) {
        QMenu* const note = menuOf("&Note");
        note->popup(window->mapToGlobal(QPoint(20, 40)));
        settle();
        const bool result = std::ranges::any_of(note->actions(), [&](const QAction* item) { return str(item->text()) == text; });
        note->close();
        settle();
        return result;
    };
    EXPECT_TRUE(offers("Protect"));
    menu("Protect");
    settle();
    EXPECT_TRUE(store().info(a)->isProtected);
    EXPECT_TRUE(offers("Unprotect"));
    EXPECT_FALSE(offers("Protect"));

    // The menu of the tree is for the note below the pointer, not for the open one.
    const auto cells = first<NoteTree>(window);
    askForMenu(find(cells, "B"));
    chooseFromMenu("Protect");
    settle();
    EXPECT_TRUE(store().info(b)->isProtected);
    askForMenu(find(cells, "A"));
    chooseFromMenu("Unprotect");
    settle();
    EXPECT_FALSE(store().info(a)->isProtected);
    EXPECT_TRUE(offers("Protect"));
}

TEST_F(WindowTest, ASearchCanBeKept)
{
    store().setProperty(add("Carrots", "roots"), "status", "done");
    add("Beans", "green");
    window->searchFor("status:done");
    settle();
    const auto root = window;
    EXPECT_TRUE(shows("1 note"));
    answer([this](QWidget* pane) {
        first<QLineEdit>(pane)->setText("Finished");
        clickText(pane, "OK");
    });
    press(root, "Keep…");
    settle();
    ASSERT_EQ(store().savedSearches().size(), 1u);
    window->searchFor("");
    settle();
    clickText(root, "Finished");
    settle();
    EXPECT_EQ(str(field(root, "Search all notes")->text()), "status:done");
    EXPECT_TRUE(shows("1 note"));
}

TEST_F(WindowTest, ASearchIsPutTogetherFromConditions)
{
    const Id carrots = add("Carrots", "roots"), beans = add("Beans", "green roots");
    store().addTag(carrots, "garden");
    store().addTag(beans, "garden");
    store().setProperty(carrots, "status", "done");
    const auto root = window;
    const auto boxWith = [](QWidget* in, const std::string& item, const std::string& value) {
        return first<QComboBox>(in, [&](QComboBox* box) { return str(box->currentText()) == value && box->findText(qs(item)) >= 0; });
    };
    answer([&](QWidget* pane) {
        const auto text = field(pane, "Conditions as text");
        press(pane, "+ Condition");
        settle();
        const auto tag = boxWith(pane, "garden", "");
        ASSERT_NE(tag, nullptr);
        tag->setEditText("garden");
        EXPECT_EQ(str(text->text()), "tag:garden");
        // Another kind: the property has its values to choose from.
        press(pane, "+ Condition");
        settle();
        const auto kindsIn = [](QWidget* in) { return std::ranges::count_if(in->findChildren<QComboBox*>(), [](const QComboBox* box) { return box->currentText() == "Tag"; }); };
        EXPECT_EQ(kindsIn(pane), 2);
        text->setText("tag:garden -status:done roots");
        wait(300);
        EXPECT_TRUE(find(pane, "1 note fits.")) << textsIn(pane);
        const auto way = boxWith(pane, "is there", "is");
        ASSERT_NE(way, nullptr);
        way->setCurrentIndex(2);
        settle();
        EXPECT_EQ(str(text->text()), "roots tag:garden -status:*");
        press(pane, "+ Or");
        settle();
        const auto other = boxWith(pane, "garden", "");
        ASSERT_NE(other, nullptr);
        other->setEditText("two words");
        EXPECT_EQ(str(text->text()), "roots tag:garden -status:* OR tag:\"two words\"");
        EXPECT_EQ(str(field(pane, "A name, to keep this search")->text()), "");
        field(pane, "A name, to keep this search")->setText("Open");
        press(pane, "Search");
    });
    key(Qt::Key_F3, Qt::ShiftModifier);
    settle();
    EXPECT_EQ(str(field(root, "Search all notes")->text()), "roots tag:garden -status:* OR tag:\"two words\"");
    EXPECT_TRUE(shows("1 note"));
    ASSERT_EQ(store().savedSearches().size(), 1u);
    EXPECT_EQ(store().savedSearches()[0].name, "Open");

    // The kept one is changed, and gets another name.
    window->searchFor("");
    settle();
    answer([&](QWidget* pane) {
        EXPECT_NE(boxWith(pane, "Tag", "Words"), nullptr);
        field(pane, "Conditions as text")->setText("tag:garden");
        field(pane, "A name, to keep this search")->setText("Garden");
        press(pane, "Search");
    });
    press(root, "✎");
    settle();
    ASSERT_EQ(store().savedSearches().size(), 1u);
    EXPECT_EQ(store().savedSearches()[0].name, "Garden");
    EXPECT_EQ(store().savedSearches()[0].query, "tag:garden");
    EXPECT_TRUE(shows("2 notes"));
}

TEST_F(WindowTest, ATextIsReplacedInTheChosenNotes)
{
    const Id a = add("A", "one colour"), b = add("B", "two colours"), c = add("C", "nothing");
    show(a);
    append(", another colour"); // not saved yet
    answer([this](QWidget* pane) {
        field(pane, "Text to find")->setText("colour");
        field(pane, "Text to put in its place; empty removes it")->setText("color");
        wait(400);
        EXPECT_TRUE(find(pane, "3 places in 2 notes. 3 places in 2 notes will change."));
        EXPECT_TRUE(find(pane, "two colors"));
        clickText(pane, "B  (1)"); // not this one
        clickText(pane, "Replace");
    });
    key(Qt::Key_R, ctrl());
    settle();
    EXPECT_EQ(store().note(a)->content, "one color, another color");
    EXPECT_EQ(source(), "one color, another color");
    EXPECT_EQ(store().note(b)->content, "two colours");
    EXPECT_EQ(store().note(c)->content, "nothing");
}

TEST_F(WindowTest, LinksToNowhereAreListed)
{
    const Id a = add("A", "see [[nobody]]");
    add("B");
    answer([this](QWidget* pane) {
        EXPECT_TRUE(find(pane, "→  nobody"));
        clickText(pane, "A");
    });
    menu("Check links and attachments…");
    settle();
    EXPECT_EQ(page()->noteId(), a);
}

TEST_F(WindowTest, TabGoesThroughATable)
{
    const Id id = add("Table", "| a | b |\n|---|---|\n| 1 | 2 |");
    show(id);
    editor()->setFocus();
    caretTo(2);
    key(Qt::Key_Tab);
    EXPECT_EQ(source(), "| a   | b   |\n| --- | --- |\n| 1   | 2   |");
    EXPECT_EQ(selectedSource(), "b");
    key(Qt::Key_Tab);
    key(Qt::Key_Tab);
    key(Qt::Key_Tab);
    EXPECT_EQ(std::ranges::count(source(), '\n'), 3) << "a new row";
    menu("Delete the row");
    menu("Column to the right");
    EXPECT_EQ(source(), "| a   |     | b   |\n| --- | --- | --- |\n| 1   |     | 2   |");
    editor()->undo();
    EXPECT_EQ(source(), "| a   | b   |\n| --- | --- |\n| 1   | 2   |");
}

TEST_F(WindowTest, WrongWordsAreUnderlinedAndCorrected)
{
    const Id id = add("Words", "A beatiful kočka and `beatifull` Tremd.");
    show(id);
    caretTo(0);
    settle();
    const auto count = [&] {
        return std::ranges::count_if(editor()->extraSelections(), [](const QTextEdit::ExtraSelection& each) { return each.format.fontUnderline() || each.format.underlineStyle() != QTextCharFormat::NoUnderline; });
    };
    EXPECT_EQ(count(), 2);
    menu("Next spelling mistake");
    settle();
    EXPECT_EQ(selectedSource(), "beatiful");
    chooseFromMenu("beautiful");
    EXPECT_EQ(source(), "A beautiful kočka and `beatifull` Tremd.");
    settle();
    EXPECT_EQ(count(), 1);
    menu("Next spelling mistake");
    settle();
    chooseFromMenu("Add 'Tremd' to the dictionary");
    settle();
    EXPECT_EQ(count(), 0);
    EXPECT_TRUE(std::filesystem::exists(directory / "words.txt"));
}

TEST_F(WindowTest, NoTwoMenuItemsHaveTheSameKeys)
{
    std::map<std::string, std::string> seen;
    const std::function<void(const QList<QAction*>&)> look = [&](const QList<QAction*>& items) {
        for (const QAction* item : items)
        {
            const std::string keys = str(item->shortcut().toString());
            if (!keys.empty())
            {
                EXPECT_TRUE(seen.emplace(keys, str(item->text())).second) << keys << ": '" << str(item->text()) << "' and '" << seen[keys] << "'";
            }
            if (item->menu() != nullptr)
                look(item->menu()->actions());
        }
    };
    look(first<QMenuBar>(window)->actions());
    EXPECT_GT(seen.size(), 40u);
}

TEST_F(WindowTest, TheCalendarLeadsToTheNoteOfADay)
{
    Task task;
    task.treeId = store().trees().front().id;
    task.title = "Pay";
    task.deadline = today();
    Tasks(store()).save(task);
    answer([this](QWidget* pane) {
        EXPECT_TRUE(find(pane, "• Pay"));
        const auto sheet = styled<QWidget>(pane, "calendar");
        sheet->setFocus();
        key(Qt::Key_PageDown);
        settle();
        key(Qt::Key_PageUp);
        settle();
        key(Qt::Key_Return);
    });
    menu("Calendar…");
    settle();
    ASSERT_NE(page(), nullptr);
    EXPECT_EQ(page()->title(), today());
}

TEST_F(WindowTest, IdeasGoToTheInboxFromInsideAndOutside)
{
    answer([this](QWidget* pane) {
        fieldArea(pane)->setPlainText("An idea\nand more");
        clickText(pane, "Keep");
    });
    menu("Quick note for the Inbox…");
    settle();
    ASSERT_EQ(store().quickFind("An idea").size(), 1u);
    leaveForInbox(directory / "vault", "Left by another program");
    wait(2500);
    ASSERT_EQ(store().quickFind("Left by").size(), 1u);
    EXPECT_EQ(store().quickFind("Left by")[0].parentId, store().quickFind("An idea")[0].parentId);
    EXPECT_TRUE(shows("Left by another program"));
}

TEST_F(WindowTest, AnEncryptedNoteIsLockedAndUnlocked)
{
    const Id id = add("Diary", "the wombat sleeps");
    show(id);
    append(" well"); // not saved yet
    answer([this](QWidget* pane) {
        const auto first = field(pane, "Password"), again = field(pane, "The same again");
        first->setText("correct horse");
        again->setText("correct cow");
        clickText(pane, "Encrypt");
        settle();
        EXPECT_TRUE(find(pane, "The two passwords are not the same."));
        again->setText("correct horse");
        clickText(pane, "Encrypt");
    });
    // By the key, while a text area with selected text has the focus: it would cut the text.
    editor()->setFocus();
    editor()->selectAll();
    key(Qt::Key_X, ctrl(true));
    settle();
    EXPECT_TRUE(shows("🔑 Diary")) << "the tree shows it";
    EXPECT_TRUE(store().info(id)->isEncrypted);
    EXPECT_EQ(source(), "the wombat sleeps well");
    append(" tonight");
    window->command(Host::Command::Lock);
    settle();
    EXPECT_FALSE(find(page(), "the wombat sleeps well tonight"));
    EXPECT_TRUE(find(page(), "The text of this note is encrypted."));
    answer([this](QWidget* pane) {
        field(pane, "Password")->setText("wrong");
        clickText(pane, "Unlock");
        settle();
        EXPECT_TRUE(find(pane, "This is not the password."));
        field(pane, "Password")->setText("correct horse");
        clickText(pane, "Unlock");
    });
    press(page(), "Unlock…");
    settle();
    EXPECT_EQ(source(), "the wombat sleeps well tonight");
    editor()->undo();
    EXPECT_EQ(source(), "the wombat sleeps well tonight") << "nothing of the time before is kept";
    answer([this](QWidget* pane) { clickText(pane, "Store readable"); });
    menu("Encrypted");
    settle();
    EXPECT_FALSE(store().info(id)->isEncrypted);
}

TEST_F(WindowTest, AnotherVaultIsChosenFromTheList)
{
    answerWith("Cancel");
    menu("Open another vault…");
    settle();
    EXPECT_TRUE(switched.empty());
    answer([this](QWidget* pane) { clickText(pane, "Open"); });
    menu("Open another vault…");
    settle();
    EXPECT_EQ(switched, std::vector{directory / "vault"});
}

TEST_F(WindowTest, AForgottenPasswordIsReplaced)
{
    const Id id = add("Diary", "the wombat sleeps");
    store().choosePassword("correct horse");
    store().encrypt({id});
    store().lock();
    show(id);
    // From the question for the password to the new one.
    answer([this](QWidget* pane) {
        answer([this](QWidget* next) {
            field(next, "The new password")->setText("battery staple");
            field(next, "The new one again")->setText("battery staple");
            clickText(next, "Leave them encrypted");
        });
        clickText(pane, "Forgotten…");
    });
    press(page(), "Unlock…");
    settle();
    EXPECT_TRUE(store().isUnlocked());
    EXPECT_TRUE(find(page(), "The text of this note is encrypted with an earlier password."));
    // It comes back to mind.
    answer([this](QWidget* pane) {
        field(pane, "The earlier password")->setText("nonsense");
        clickText(pane, "Unlock");
        settle();
        EXPECT_TRUE(find(pane, "This password opens none of these notes."));
        field(pane, "The earlier password")->setText("correct horse");
        clickText(pane, "Unlock");
    });
    press(page(), "Unlock…");
    settle();
    EXPECT_EQ(source(), "the wombat sleeps");
}

TEST_F(WindowTest, TheMenuGetsItsKeysBeforeTheText)
{
    show(add("Text", "one two"));
    editor()->setFocus();
    selectSource(0, 3);
    bool shown = false;
    answer([&](QWidget* pane) {
        shown = true;
        clickText(pane, "Close");
    });
    key(Qt::Key_C, ctrl(true));
    settle();
    EXPECT_TRUE(shown) << "the calendar";
    EXPECT_EQ(selectedSource(), "one");
    key(Qt::Key_X, ctrl());
    EXPECT_EQ(source(), " two") << "the usual keys stay as they are";
}

TEST_F(WindowTest, ABlockOfCodeRunsAndAsks)
{
    Settings changed = window->settings();
#if defined(_WIN32)
    changed.runners = {{"ask", "main.bat", "", "cmd /d /q /c {source}"}};
    const std::string text = "Text\n\n```ask\n@set /p name=Name?\n@echo Hello %name%.\n```\n";
#else
    changed.runners = {{"ask", "main.sh", "", "sh {source}"}};
    const std::string text = "Text\n\n```ask\nprintf 'Name? '; read name; echo \"Hello $name.\"\n```\n";
#endif
    window->setSettings(changed);
    show(add("Code", text));
    const auto output = [this] { return styled<QPlainTextEdit>(page(), "run-output"); };
    // The program takes real time.
    const auto wait = [&](const std::function<bool()>& come) {
        for (int i = 0; i < 1500 && !come(); ++i)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(4));
            settle();
        }
        EXPECT_TRUE(come()) << str(output()->toPlainText());
    };
    const auto writes = [&](const std::string& wanted) { wait([&] { return str(output()->toPlainText()).find(wanted) != std::string::npos; }); };
    EXPECT_FALSE(shows("Run"));
    ASSERT_FALSE(preview()->codeBlocks().empty());
    pointAt(preview()->viewport(), preview()->codeBlocks().front().center());
    settle();
    press(page(), "Run");
    writes("Name?");
    EXPECT_TRUE(shows("Running…"));
    type("Ada"); // the field for the input has the focus
    key(Qt::Key_Return);
    writes("Hello Ada.");
    wait([&] { return !shows("Running…"); });

    // By the key, and stopped.
    editor()->setFocus();
    caretTo(static_cast<int>(text.find("name")));
    key(Qt::Key_F5);
    EXPECT_EQ(str(output()->toPlainText()).find("Hello"), std::string::npos) << "the terminal begins anew";
    writes("Name?");
    press(page(), "Stop");
    wait([&] { return shows("Stopped"); });
    press(page(), "Close");
    EXPECT_FALSE(output()->isVisible());
}

TEST_F(WindowTest, AClickInTheGraphOpensTheNote)
{
    const Id other = add("Other", "nothing");
    const Id id = add("Alone here", "[[Other]]");
    show(id);
    // Two points; which is which is not known, so if the first is the note that is shown, the last is the other one.
    const auto choose = [&](bool last) {
        answer([this, last](QWidget* pane) {
            first<QComboBox>(pane)->setCurrentIndex(2); // around this note
            settle();
            EXPECT_TRUE(find(pane, "2 notes, 1 link"));
            for (int i = 0; i < 300; ++i)
                settle(); // until they rest
            const auto view = styled<QWidget>(pane, "graph");
            const std::vector<QPoint> points = clickable(view);
            ASSERT_FALSE(points.empty());
            const QPoint place = last ? points.back() : points.front();
            click(Shown{view, QRect(place, QSize(1, 1))});
        });
        menu("Graph of notes…");
        settle();
    };
    choose(false);
    if (window->currentPage()->noteId() == id)
        choose(true);
    EXPECT_EQ(window->currentPage()->noteId(), other);
}

TEST_F(WindowTest, TheRootInTheGraphIsNoNote)
{
    show(add("Only one"));
    answer([this](QWidget* pane) {
        first<QComboBox>(pane)->setCurrentIndex(2); // around this note
        clickText(pane, "Parents and children");
        EXPECT_TRUE(find(pane, "1 note, 0 links")) << "Root is not counted";
        for (int i = 0; i < 300; ++i)
            settle();
        const auto view = styled<QWidget>(pane, "graph");
        const std::vector<QPoint> points = clickable(view);
        ASSERT_FALSE(points.empty());
        EXPECT_LT(points.back().x() - points.front().x(), 40) << "only one point can be clicked";
        clickText(pane, "Close");
    });
    menu("Graph of notes…");
    settle();
}

namespace
{
    /// Requests to the internal API while the user is working in the window.
    class RequestTest : public WindowTest
    {
    protected:
        /// "200 {…}"; the ETag is in @c tag.
        std::string ask(const std::string& method, const std::string& path, const std::string& body = {}, const std::string& ifMatch = {}, api::Access access = api::Access::Write)
        {
            const auto answer = window->request({method, path, {}, body, ifMatch}, access);
            tag = answer.revision;
            settle();
            return std::to_string(answer.status) + " " + answer.body;
        }
        std::string tag;
        std::string at(Id id) { return "/notes/" + store().info(id)->uuid; }
    };
}

TEST_F(RequestTest, ChangesTogetherDoNotWriteOverTypedTextEither)
{
    const Id a = add("Open", "first"), b = add("Other", "second");
    show(a);
    ASSERT_TRUE(startsWith(ask("GET", at(a)), "200"));
    const auto both = [&](const std::string& seen) {
        return R"({"requests": [{"method": "DELETE", "path": ")" + at(b) + R"("}, {"method": "PATCH", "path": ")" + at(a) + R"(", "if_match": ")" + seen + R"(", "body": {"content": "over it"}}]})";
    };
    for (const std::string& seen : {tag, std::string("*")})
    {
        append(" typed");
        EXPECT_TRUE(startsWith(ask("POST", "/together", both(seen)), "412"));
        EXPECT_FALSE(store().info(b)->deleted);
    }
    EXPECT_EQ(source(), "first typed typed");
    EXPECT_TRUE(startsWith(ask("POST", "/together", both("*")), "200")) << "nothing is being typed now";
    EXPECT_EQ(source(), "over it");
    EXPECT_TRUE(store().info(b)->deleted);
}

TEST_F(RequestTest, ItsChangesAreShownAndTypedTextIsNotLost)
{
    const Id a = add("Shared", "first");
    show(a);
    ASSERT_TRUE(startsWith(ask("GET", at(a)), "200"));
    const std::string seen = tag;
    append(" typed"); // not saved yet
    EXPECT_TRUE(startsWith(ask("PATCH", at(a), R"({"content": "over it"})", seen), "412")) << "what is being typed counts";
    EXPECT_EQ(source(), "first typed");
    EXPECT_EQ(store().note(a)->content, "first typed");

    // One that does not say what it has seen does not write over it either.
    for (const std::string match : {"", "*"})
    {
        append("!");
        EXPECT_TRUE(startsWith(ask("PATCH", at(a), R"({"content": "over it"})", match), "412"));
    }
    EXPECT_EQ(store().note(a)->content, "first typed!!");
    EXPECT_EQ(source(), "first typed!!");
    write("first typed");

    append(" more");
    EXPECT_TRUE(startsWith(ask("POST", at(a) + "/append", R"({"text": "from the script"})"), "200"));
    EXPECT_EQ(source(), "first typed more\nfrom the script");
    append("!");
    EXPECT_TRUE(page()->finish());
    EXPECT_EQ(store().note(a)->content, "first typed more\nfrom the script!") << "the window goes on from there";
    EXPECT_TRUE(shows("Changed by a request."));

    // The title too, also while its field has the focus.
    page()->focusTitle();
    EXPECT_TRUE(startsWith(ask("PATCH", at(a), R"({"title": "Renamed"})", "*"), "200"));
    settle();
    editor()->setFocus();
    settle();
    EXPECT_EQ(store().info(a)->title, "Renamed");
    EXPECT_TRUE(shows("Renamed"));

    const std::string made = ask("POST", "/trees/" + store().trees().front().uuid + "/notes", R"({"title": "Made outside"})");
    EXPECT_TRUE(startsWith(made, "201"));
    settle();
    EXPECT_TRUE(shows("Made outside")) << "in the tree";

    EXPECT_TRUE(startsWith(ask("DELETE", at(a)), "204"));
    settle();
    EXPECT_TRUE(window->currentPage() == nullptr || window->currentPage()->noteId() != a) << "its tab is closed";
}

TEST_F(RequestTest, ATitleThatIsBeingWrittenIsNotLost)
{
    const Id parent = add("Parent"), a = add("Shared", "first", parent), other = add("Other");
    show(a);
    const auto field = title();
    page()->focusTitle();
    field->setText("My draft");
    for (const std::string body : {R"({"title": "Other editor"})", R"({"properties": {"a": "b"}})"})
        EXPECT_TRUE(startsWith(ask("PATCH", at(a), body, "*"), "503"));
    EXPECT_TRUE(startsWith(ask("DELETE", at(parent)), "503")) << "the note would go with it";
    EXPECT_TRUE(startsWith(ask("POST", at(a) + "/append", R"({"text": "more"})"), "200")) << "nothing of the title";
    EXPECT_TRUE(startsWith(ask("PATCH", at(other), R"({"title": "Another"})", "*"), "200"));
    EXPECT_EQ(str(field->text()), "My draft");
    EXPECT_EQ(store().info(a)->title, "Shared") << "half a title is not stored";
    ASSERT_TRUE(startsWith(ask("GET", at(a)), "200"));
    const std::string seen = tag;
    editor()->setFocus();
    settle();
    EXPECT_EQ(store().info(a)->title, "My draft");
    EXPECT_TRUE(startsWith(ask("PATCH", at(a), R"({"title": "Other editor"})", seen), "412"));
    EXPECT_TRUE(startsWith(ask("PATCH", at(a), R"({"title": "Other editor"})", "*"), "200"));
    settle();
    EXPECT_EQ(str(field->text()), "Other editor");
}

TEST_F(RequestTest, WhatIsBeingTypedInTheDetailsStays)
{
    const Id a = add("Shared"), other = add("Other");
    store().setProperty(a, "colour", "red");
    show(a);
    const auto valueOf = [this](const std::string& key) -> QLineEdit* {
        // The fields of a property stand beside each other.
        const auto all = page()->findChildren<QLineEdit*>();
        for (int i = 0; i + 1 < all.size(); ++i)
            if (str(all[i]->text()) == key)
                return all[i + 1];
        return nullptr;
    };
    int count = 0;
    const auto change = [&] {
        EXPECT_TRUE(startsWith(ask("PATCH", at(other), R"({"content": "text )" + std::to_string(++count) + R"("})", "*"), "200"));
        settle();
    };
    for (const std::string prompt : {"Add a tag", "Add another name", "Key", "Value"})
    {
        SCOPED_TRACE(prompt);
        const auto before = field(page(), prompt);
        before->setFocus();
        type("unfinshed");
        before->setCursorPosition(5);
        change();
        const auto after = field(page(), prompt);
        ASSERT_NE(after, nullptr);
        EXPECT_TRUE(after->hasFocus());
        type("i"); // goes on where the caret was
        EXPECT_EQ(str(after->text()), "unfinished");
        after->clear();
    }
    // Also where the focus is no more, all at once.
    field(page(), "Add a tag")->setText("one, two");
    field(page(), "Add another name")->setText("half a na");
    field(page(), "Key")->setText("auth");
    editor()->setFocus();
    change();
    EXPECT_EQ(str(field(page(), "Add a tag")->text()), "one, two");
    EXPECT_EQ(str(field(page(), "Add another name")->text()), "half a na");
    EXPECT_EQ(str(field(page(), "Key")->text()), "auth");
    EXPECT_TRUE(editor()->hasFocus());
    EXPECT_TRUE(store().tags(a).empty());
    EXPECT_TRUE(store().aliases(a).empty());

    // A value that is there already: half of it is not stored, and the rest is typed into the same field.
    valueOf("colour")->setFocus();
    valueOf("colour")->selectAll();
    type("gre");
    change();
    EXPECT_EQ(store().properties(a), (std::vector<Property>{{"colour", "red"}}));
    type("en");
    EXPECT_EQ(str(valueOf("colour")->text()), "green");
    editor()->setFocus();
    settle();
    EXPECT_EQ(store().properties(a), (std::vector<Property>{{"colour", "green"}}));
    // What is stored counts then, not what was typed before.
    EXPECT_TRUE(startsWith(ask("PATCH", at(a), R"({"properties": {"colour": "blue"}})", "*"), "200"));
    settle();
    EXPECT_EQ(str(valueOf("colour")->text()), "blue");

    // Nothing of it comes into another note.
    show(other);
    EXPECT_EQ(str(field(page(), "Add a tag")->text()), "");
    EXPECT_EQ(str(field(page(), "Key")->text()), "");
}

TEST_F(RequestTest, OnlyReadingCanBeAllowed)
{
    const Id a = add("Shared", "first");
    show(a);
    append(" typed");
    EXPECT_NE(ask("GET", at(a), {}, {}, api::Access::Read).find("first typed"), std::string::npos) << "what is being typed can be read";
    EXPECT_TRUE(startsWith(ask("POST", at(a) + "/append", R"({"text": "x"})", {}, api::Access::Read), "403"));
    EXPECT_TRUE(startsWith(ask("DELETE", at(a), {}, {}, api::Access::Read), "403"));
    EXPECT_EQ(store().note(a)->content, "first typed");
    EXPECT_EQ(source(), "first typed");
}

TEST_F(WindowTest, TheHelpIsWrittenAsATree)
{
    menu("Make the help tree 'Tree MD'…");
    settle();
    const auto tree = helpTree(store());
    ASSERT_TRUE(tree.has_value());
    EXPECT_TRUE(shows("Trees and notes"));
    ASSERT_NE(page(), nullptr);
    EXPECT_EQ(store().info(page()->noteId())->title, "Start here");
    const Id own = store().createNote(tree->id, std::nullopt, "My own note").id;
    show(own);

    // It is there now, so the user is asked first.
    answer([this](QWidget* pane) { clickText(pane, "Cancel"); });
    menu("Make the help tree 'Tree MD'…");
    settle();
    EXPECT_TRUE(store().info(own).has_value());
    EXPECT_EQ(helpTree(store())->id, tree->id);

    answer([this](QWidget* pane) { clickText(pane, "Overwrite the tree"); });
    menu("Make the help tree 'Tree MD'…");
    settle();
    EXPECT_FALSE(store().info(own).has_value());
    EXPECT_NE(helpTree(store())->uuid, tree->uuid);
    EXPECT_EQ(store().info(page()->noteId())->title, "Start here") << "the tab of the note that is gone is closed";
}

TEST_F(WindowTest, TheConsoleOfTheInternalApi)
{
    const Id a = add("Mine", "first");
    show(a);
    append(" typed"); // counts as written
    const auto shown = [](QWidget* pane) { return str(styled<QPlainTextEdit>(pane, "api-answer")->toPlainText()); };
    answer([&, this](QWidget* pane) {
        click(find(pane, "Send"));
        EXPECT_TRUE(startsWith(shown(pane), "200 OK\n")) << shown(pane);
        const auto examples = dynamic_cast<MenuButton*>(find(pane, "Examples").widget);
        ASSERT_NE(examples, nullptr);
        actionOf(examples->menu()->actions(), "Add a text to its end")->trigger();
        settle();
        clickText(pane, "Add to the several requests");
        clickText(pane, "Send");
        EXPECT_TRUE(startsWith(shown(pane), "### POST /notes/" + store().info(a)->uuid + "/append\n200 OK\n")) << shown(pane);
        clickText(pane, "Close");
    });
    menu("Internal API…");
    settle();
    EXPECT_EQ(store().note(a)->content, "first typed\nOne more line.");
    EXPECT_EQ(source(), "first typed\nOne more line.");

    // What was written is there again.
    answer([&, this](QWidget* pane) {
        clickText(pane, "Send");
        clickText(pane, "Close");
    });
    menu("Internal API…");
    settle();
    EXPECT_EQ(store().note(a)->content, "first typed\nOne more line.\nOne more line.");
}

TEST_F(WindowTest, TheConsoleWarnsIfTheHistoryIsOff)
{
    const auto warns = [this] {
        bool found = false;
        answer([&found, this](QWidget* pane) {
            found = static_cast<bool>(find(pane, "The history is switched off (Settings, History). A text that a request replaces cannot be brought back."));
            clickText(pane, "Close");
        });
        menu("Internal API…");
        settle();
        return found;
    };
    EXPECT_FALSE(warns());
    settings.historyCount = 0;
    restart();
    EXPECT_TRUE(warns());
}

TEST_F(RequestTest, ATaskOfItIsShown)
{
    const Id a = add("Shared", "first");
    show(a);
    EXPECT_TRUE(startsWith(ask("POST", "/tasks", "{\"title\": \"From the script\", \"note\": \"" + store().info(a)->uuid + "\"}"), "201"));
    settle();
    EXPECT_TRUE(shows("From the script")) << "in the details of the note";
}

TEST_F(WindowTest, ANewVersionIsTold)
{
    // Not switched on: nobody is asked.
    EXPECT_TRUE(updateQuestions.empty());
    menu("Look for a new version…");
    settle();
    ASSERT_EQ(updateQuestions.size(), 1u);
    answer([this](QWidget* pane) {
        EXPECT_TRUE(find(pane, "This is the newest version."));
        clickText(pane, "OK");
    });
    updateQuestions[0]({update::Release{appVersion(), std::string(update::PAGES) + "x", ""}, ""});
    settle();
    Settings changed = window->settings();
    changed.updates = true;
    changed.updatesChecked = 0;
    window->setSettings(changed);
    window->lookForUpdateIfDue();
    ASSERT_EQ(updateQuestions.size(), 2u);
    updateQuestions[1]({std::nullopt, "no net"}); // is not told
    updateQuestions[1]({update::Release{"999.0.0", std::string(update::PAGES) + "releases/tag/v999.0.0", "- new things"}, ""});
    settle();
    EXPECT_TRUE(shows("Version 999.0.0 is there"));
    window->lookForUpdateIfDue();
    EXPECT_EQ(updateQuestions.size(), 2u) << "once a day";
    answer([this](QWidget* pane) { clickText(pane, "Open its page"); });
    press(window, "Version 999.0.0 is there");
    settle();
    ASSERT_FALSE(opened.empty());
    EXPECT_EQ(opened.back(), std::string(update::PAGES) + "releases/tag/v999.0.0");
}

TEST_F(WindowTest, APartOfAPageIsPastedAsMarkdown)
{
    const auto copied = [this](const std::string& text, const std::string& html) {
        QApplication::clipboard()->setText(qs(text));
        pasted.html = html;
    };
    const Id id = add("A", "before");
    show(id);
    editor()->setFocus();
    editor()->moveCursor(QTextCursor::End);
    copied("T\na\nb", "<h2>T</h2><ul><li>a</li><li><a href='https://a.org'>b</a></li></ul>");
    key(Qt::Key_V, ctrl());
    EXPECT_EQ(trim(source()), "before\n\n## T\n\n- a\n- [b](https://a.org)");
    editor()->undo();
    EXPECT_EQ(source(), "before");
    editor()->moveCursor(QTextCursor::End);
    key(Qt::Key_V, ctrl(true));
    EXPECT_EQ(source(), "beforeT\na\nb") << "the plain text";

    write("x ");
    editor()->moveCursor(QTextCursor::End);
    copied("bold", "<b>bold</b>");
    key(Qt::Key_V, ctrl());
    EXPECT_EQ(source(), "x **bold**") << "in the line";
    write("```\n\n```");
    caretTo(4);
    key(Qt::Key_V, ctrl());
    EXPECT_EQ(source(), "```\nbold\n```") << "code stays code";

    write("");
    copied("a\tb*\n1\t2\n", "");
    key(Qt::Key_V, ctrl());
    EXPECT_EQ(trim(source()), "| a   | b\\* |\n| --- | --- |\n| 1   | 2   |");
    write("");
    copied("name;price\nbread;1,5", "");
    menu("From the clipboard");
    EXPECT_EQ(trim(source()), "| name  | price |\n| ----- | ----- |\n| bread | 1,5   |");
}

TEST_F(WindowTest, RecentlyOpenedNotesAreOneKeyAway)
{
    const Id a = add("A"), b = add("B"), c = add("C");
    show(a);
    show(b);
    show(c);
    answerWith("Open");
    key(Qt::Key_J, ctrl());
    settle();
    EXPECT_EQ(page()->noteId(), b) << "the one before is chosen already";
    answerWith("Open");
    key(Qt::Key_J, ctrl());
    settle();
    EXPECT_EQ(page()->noteId(), c) << "and back";
    store().trashNote(b);
    restart();
    answer([this](QWidget* pane) {
        EXPECT_FALSE(find(pane, "B")) << "in the trash";
        EXPECT_TRUE(find(pane, "A")) << "known after a new start";
        clickText(pane, "Open");
    });
    menu("Recently opened…");
    settle();
    EXPECT_EQ(page()->noteId(), a);
}

TEST_F(WindowTest, ANoteGetsAnIconAndAColour)
{
    const Id a = add("A");
    show(a);
    answer([this](QWidget* pane) {
        field(pane, "An emoji, or nothing")->setText("too long");
        settle();
        EXPECT_TRUE(find(pane, "The icon is one emoji, or one or two letters."));
        field(pane, "An emoji, or nothing")->setText("ab");
        field(pane, "A name, #rrggbb, or nothing")->setText("blue");
        settle();
        clickText(pane, "OK");
    });
    menu("Icon and colour…");
    settle();
    QTreeWidgetItem* const row = first<QTreeWidget>(window)->findItems("A", Qt::MatchExactly | Qt::MatchRecursive).value(0);
    ASSERT_NE(row, nullptr);
    EXPECT_EQ(row->data(0, Qt::UserRole + 1).toString(), "ab") << "in the tree";
    EXPECT_EQ(store().treeNotes(treeId()).back().color, "blue");
    ASSERT_EQ(store().properties(a).size(), 2u);
    ASSERT_NE(fieldWith(page(), "blue"), nullptr) << "among the properties of the note";
}

TEST_F(WindowTest, TheVaultIsChecked)
{
    const Id a = add("A"), b = add("B");
    const auto lost = window->vault().attachData(a, "lost.txt", "x");
    show(b);
    answer([this](QWidget* pane) {
        EXPECT_TRUE(find(pane, "The vault is sound."));
        clickText(pane, "Close");
    });
    menu("Check the vault…");
    settle();
    std::filesystem::remove(window->vault().attachmentFile(lost));
    answer([this](QWidget* pane) {
        EXPECT_TRUE(find(pane, "lost.txt"));
        EXPECT_TRUE(find(pane, "its file is missing"));
        clickText(pane, "A");
    });
    menu("Check the vault…");
    settle();
    EXPECT_EQ(page()->noteId(), a);
}

TEST_F(WindowTest, TwoNotesSideBySide)
{
    const auto sides = [this] {
        std::vector<TabWidget*> found;
        for (QTabWidget* pane : {sideAt(0), sideAt(1)})
            if (pane->isVisible())
                found.push_back(dynamic_cast<TabWidget*>(pane));
        return found;
    };
    const auto names = [](const TabWidget* pane) {
        std::string text;
        for (int i = 0; i < pane->count(); ++i)
            text += pane->title(i) + " ";
        return text;
    };
    const Id a = add("A", "text of a"), b = add("B", "to [[A]]"), c = add("C", "text of c");
    show(a);
    EXPECT_EQ(sides().size(), 1u);
    window->command(Host::Command::OpenBeside, b);
    settle();
    ASSERT_EQ(sides().size(), 2u);
    EXPECT_EQ(names(sides()[0]), "A ");
    EXPECT_EQ(names(sides()[1]), "B ");
    EXPECT_EQ(page()->noteId(), b) << "the new one is active";
    EXPECT_EQ(page()->mode(), NotePage::Mode::Preview);
    EXPECT_FALSE(page()->isDetailsShown());
    EXPECT_TRUE(find(sides()[0], "Split"));
    EXPECT_FALSE(hasClass(sides()[0], "active-side"));
    EXPECT_TRUE(hasClass(sides()[1], "active-side"));

    // A click at the left makes that side the active one, and notes are opened there.
    click(title());
    click(sides()[0]);
    EXPECT_EQ(page()->noteId(), a);
    show(c);
    EXPECT_EQ(names(sides()[0]), "C ");
    EXPECT_EQ(names(sides()[1]), "B ");
    // What is open at the other side is shown there, not twice.
    show(b);
    EXPECT_EQ(page()->noteId(), b);
    EXPECT_EQ(names(sides()[0]), "C ");
    show(a, true);
    EXPECT_EQ(names(sides()[1]), "B A ");

    // After a new start everything is as before.
    restart();
    ASSERT_EQ(sides().size(), 2u);
    EXPECT_EQ(names(sides()[0]), "C ");
    EXPECT_EQ(names(sides()[1]), "B A ");
    EXPECT_EQ(page()->noteId(), a);
    EXPECT_TRUE(window->saveAll());

    // Moved by the key; the last one takes the right side away with it.
    key(Qt::Key_B, ctrl(true));
    settle();
    EXPECT_EQ(names(sides()[0]), "C A ");
    EXPECT_EQ(page()->noteId(), a);
    show(b);
    key(Qt::Key_W, ctrl());
    settle();
    ASSERT_EQ(sides().size(), 1u);
    EXPECT_EQ(page()->noteId(), a);
    EXPECT_EQ(names(sides()[0]), "C A ");
    EXPECT_TRUE(page()->isDetailsShown()) << "as before there were two sides";
}

TEST_F(WindowTest, TheLeftSideIsNeverTheEmptyOne)
{
    const Id a = add("A"), b = add("B");
    show(a);
    // A note alone cannot be at both sides, so another one is asked for.
    answer([this](QWidget* pane) {
        field(pane, "Type a part of the title")->setText("B");
        settle();
        clickText(pane, "Choose");
    });
    key(Qt::Key_B, ctrl(true));
    settle();
    EXPECT_EQ(page()->noteId(), b);
    show(a);
    key(Qt::Key_W, ctrl());
    settle();
    EXPECT_EQ(page()->noteId(), b);
    EXPECT_EQ(tabs(), std::vector<std::string>{"B"});
    // Both sides disappear with their notes.
    window->command(Host::Command::OpenBeside, a);
    settle();
    store().trashNote(a);
    store().trashNote(b);
    window->notesChanged();
    settle();
    EXPECT_EQ(window->currentPage(), nullptr);
    EXPECT_TRUE(shows("No note is open. Choose one at the left, or press Ctrl+P."));
    const Id c = add("C");
    show(c);
    EXPECT_EQ(page()->noteId(), c);
}

TEST_F(WindowTest, ReplacingLeavesOutWhatWasLeftOut)
{
    const Id a = add("Alpha", "one colour"), b = add("Beta", "two colours");
    answer([this](QWidget* pane) {
        const auto replacement = field(pane, "Text to put in its place; empty removes it");
        field(pane, "Text to find")->setText("colour");
        replacement->setText("colr");
        wait(400);
        EXPECT_TRUE(find(pane, "2 places in 2 notes. 2 places in 2 notes will change."));
        replacement->setText("col");
        clickText(pane, "Beta  (1)"); // before the new text is shown
        EXPECT_FALSE(find(pane, "Replace")->isEnabled());
        wait(400);
        EXPECT_TRUE(find(pane, "Replace")->isEnabled());
        EXPECT_TRUE(find(pane, "2 places in 2 notes. 1 place in 1 note will change."));
        replacement->setText("color");
        wait(400);
        EXPECT_TRUE(find(pane, "one color"));
        EXPECT_TRUE(find(pane, "2 places in 2 notes. 1 place in 1 note will change."));
        qobject_cast<QCheckBox*>(find(pane, "Match case").widget)->click();
        wait(400);
        EXPECT_TRUE(find(pane, "2 places in 2 notes. 1 place in 1 note will change.")) << "also after a new search";
        clickText(pane, "Replace");
    });
    menu("Replace in many notes…");
    EXPECT_EQ(store().note(a)->content, "one color");
    EXPECT_EQ(store().note(b)->content, "two colours");
}

TEST_F(WindowTest, ReplacingDoesNotTouchWhatIsNotListed)
{
    settings.historyCount = 0;
    restart();
    for (int i = 0; i < 301; ++i)
        store().setContent(store().createNote(treeId(), std::nullopt, "N" + std::to_string(i)).id, "colour");
    window->notesChanged();
    const auto left = [this] {
        int count = 0;
        for (const auto& note : store().treeNotes(treeId()))
            count += store().note(note.id)->content == "colour";
        return count;
    };
    for (const bool others : {false, true})
    {
        answer([this, others](QWidget* pane) {
            field(pane, "Text to find")->setText("colour");
            field(pane, "Text to put in its place; empty removes it")->setText("colour ");
            // So many lines take their time, and they are seen later than what is said above them.
            ASSERT_TRUE(waitFor([pane] { return static_cast<bool>(find(pane, "Change the other note, too, which is not listed here")); }));
            EXPECT_TRUE(find(pane, "301 places in 301 notes. 300 places in 300 notes will change. The settings keep no earlier states, so this cannot be taken back."));
            if (others)
                qobject_cast<QCheckBox*>(find(pane, "Change the other note, too, which is not listed here").widget)->click();
            press(pane, "Replace");
        });
        menu("Replace in many notes…");
        EXPECT_EQ(left(), others ? 0 : 1);
    }
}

TEST_F(WindowTest, ReplacingLeavesOutWhatIsNotListedAnyMore)
{
    for (int i = 0; i < 302; ++i)
        store().setContent(store().createNote(treeId(), std::nullopt, "N" + std::to_string(i)).id, "colour");
    const Id last = add("Last", "colour of leaves");
    answer([this](QWidget* pane) {
        field(pane, "Text to put in its place; empty removes it")->setText("color");
        field(pane, "Text to find")->setText("colour of");
        ASSERT_TRUE(waitFor([pane] { return static_cast<bool>(find(pane, "Last  (1)")); }));
        clickText(pane, "Last  (1)");
        field(pane, "Text to find")->setText("colour");
        ASSERT_TRUE(waitFor([pane] { return static_cast<bool>(find(pane, "One more note, which you have left out, is not listed here.")); }));
        EXPECT_FALSE(find(pane, "Last  (1)"));
        const auto others = qobject_cast<QCheckBox*>(find(pane, "Change the 2 other notes, too, which are not listed here").widget);
        ASSERT_NE(others, nullptr);
        others->click();
        EXPECT_TRUE(find(pane, "303 places in 303 notes. 302 places in 302 notes will change."));
        press(pane, "Replace");
    });
    menu("Replace in many notes…");
    EXPECT_EQ(store().note(last)->content, "colour of leaves");
    int left = 0;
    for (const auto& note : store().treeNotes(treeId()))
        left += store().note(note.id)->content == "colour";
    EXPECT_EQ(left, 0);
}

TEST_F(WindowTest, SettingsThatCannotBeWrittenAreTold)
{
    const std::string told = "The settings hold now, but their file could not be written. It is tried again when Tree MD ends.";
    Settings changed = settings;
    changed.historyCount = 7;
    window->setSettings(changed);
    settle();
    EXPECT_FALSE(shows(told));
    canSave = false;
    changed.historyCount = 8;
    window->setSettings(changed);
    settle();
    EXPECT_TRUE(shows(told));
}

TEST_F(WindowTest, RawLinksAreSuggested)
{
    add("||", "");
    show(add("A", ""));
    editor()->setFocus();
    type("[[[[|");
    settle();
    key(Qt::Key_Return);
    EXPECT_EQ(source(), "[[[[||]]]]");
    EXPECT_EQ(caret(), 10);
}

TEST_F(WindowTest, TheWholeRowOfTheTreeIsTheNote)
{
    const Id a = add("A"), b = add("B");
    show(b);
    auto* const tree = first<QTreeWidget>(window);
    EXPECT_EQ(tree->horizontalScrollBar()->maximum(), 0) << "all titles are short";
    const auto besides = [&] { return Shown{tree->viewport(), QRect(tree->viewport()->width() - 6, find(tree, "A").box.top(), 4, find(tree, "A").box.height())}; };
    click(besides());
    EXPECT_EQ(page()->noteId(), a);

    show(b);
    askForMenu(besides());
    chooseFromMenu("Protect");
    EXPECT_TRUE(store().info(a)->isProtected) << "the menu is the one of the note in this row";
    EXPECT_FALSE(store().info(b)->isProtected);

    add("A title that has far more letters than there is room for in the panel beside the notes, and so has to be moved to be read");
    settle();
    EXPECT_GT(tree->horizontalScrollBar()->maximum(), 0);
}

TEST_F(WindowTest, OnlyAClickThatOpensANoteGivesTheKeysToTheTree)
{
    const Id a = add("A"), b = add("B");
    show(b);
    const auto cells = first<NoteTree>(window);
    editor()->setFocus();
    askForMenu(find(cells, "A"));
    key(Qt::Key_Escape);
    EXPECT_TRUE(editor()->hasFocus()) << "what is typed after the menu goes where it went before it";
    type("x");
    key(Qt::Key_Delete);
    EXPECT_EQ(source(), "x");
    EXPECT_TRUE(store().info(b)) << "it is not in the trash";

    click(find(cells, "A"));
    EXPECT_EQ(page()->noteId(), a);
    EXPECT_TRUE(cells->hasTreeFocus());
}

TEST_F(WindowTest, TheFrameOfAMenuIsWholeAtEveryScaleOfTheScreen)
{
    for (const double scale : {1.0, 1.25, 1.5, 1.75, 2.0})
        for (int rows = 1; rows <= 8; ++rows)
        {
            QMenu menu;
            for (int i = 0; i < rows; ++i)
                menu.addAction("An entry");
            menu.ensurePolished();
            menu.resize(menu.sizeHint());
            QImage seen((QSizeF(menu.size()) * scale).toSize(), QImage::Format_RGB32);
            seen.setDevicePixelRatio(scale);
            seen.fill(Qt::magenta);
            menu.render(&seen);
            const auto isLine = [&](QPoint from, QPoint step) {
                for (int i = 0; i < 3; ++i, from += step)
                    if (seen.pixel(from) == theme().boxBorder.rgb())
                        return true;
                return false;
            };
            const int right = seen.width() - 1, bottom = seen.height() - 1;
            EXPECT_TRUE(isLine({right / 2, 0}, {0, 1})) << "above, " << rows << " rows at " << scale;
            EXPECT_TRUE(isLine({right / 2, bottom}, {0, -1})) << "below, " << rows << " rows at " << scale;
            EXPECT_TRUE(isLine({0, bottom / 2}, {1, 0})) << "left, " << rows << " rows at " << scale;
            EXPECT_TRUE(isLine({right, bottom / 2}, {-1, 0})) << "right, " << rows << " rows at " << scale;
        }
}

TEST_F(WindowTest, ALongTextOfOneLineIsNotCutOff)
{
    std::string text = "word";
    while (text.size() < 40000)
        text += " word";
    const Id a = add(text, "content"), b = add("B");
    store().setProperty(a, "key", text);
    show(a);
    for (const QLineEdit* each : window->findChildren<QLineEdit*>())
        EXPECT_GT(each->maxLength(), 32767) << str(each->placeholderText());
    editor()->setFocus();
    type("x");
    key(Qt::Key_S, ctrl());
    show(b);
    EXPECT_TRUE(store().info(a)->title == text) << store().info(a)->title.size() << " letters are left of the title";
    ASSERT_EQ(store().properties(a).size(), 1u);
    EXPECT_TRUE(store().properties(a)[0].value == text) << store().properties(a)[0].value.size() << " letters are left of the property";
}

#if !defined(_WIN32)
TEST_F(WindowTest, AFileIsAttachedWhoseNameIsNoUtf8)
{
    const std::filesystem::path file = directory / "a\xFF b.txt";
    std::ofstream(file) << "content";
    EXPECT_EQ(urlOf(file.string()).toEncoded().right(13), "/a%FF%20b.txt") << "the program of the system gets the name as it is";
    const Id a = add("A");
    show(a);
    dropFiles(editor(), {file});
    EXPECT_EQ(store().attachments(a).size(), 1u);

    QMimeData shorter;
    shorter.setData("text/uri-list", "file:/some/b%20c.txt\r\n");
    EXPECT_EQ(filesOf(shorter), std::vector<std::filesystem::path>{"/some/b c.txt"});
}
#endif
