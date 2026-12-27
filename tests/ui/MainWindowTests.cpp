#include <unistd.h>

#include <chrono>
#include <thread>

#include <CNAUI/scene/shape/MoveTo.hpp>
#include <CNAUI/scene/shape/Path.hpp>

#include "WindowFixture.hpp"

#include <CNAUI/scene/control/ComboBox.hpp>
#include <CNAUI/scene/control/DatePicker.hpp>
#include <CNAUI/scene/control/Spinner.hpp>
#include <CNAUI/scene/control/skin/TextAreaSkin.hpp>

#include "core/Help.hpp"
#include "core/Query.hpp"
#include "core/Inbox.hpp"
#include "core/Platform.hpp"
#include "ui/Dialogs.hpp"

using namespace treemd;
using namespace treemd::test;

using Titles = std::vector<std::string>;

TEST_F(WindowTest, StartsWithTheFirstNote)
{
    ASSERT_NE(window->currentPage(), nullptr);
    EXPECT_EQ(title()->getText(), "Welcome");
    EXPECT_EQ(tabs(), (Titles{"Welcome"}));
    EXPECT_TRUE(shows("Welcome to Tree MD")) << "the heading of the preview";
    EXPECT_EQ(stage->getTitle(), "Welcome – Tree MD");
}

TEST_F(WindowTest, ANewNoteIsWrittenAndSavedByItself)
{
    key(KeyCode::N, ctrl());
    type("Můj zápis");
    key(KeyCode::ENTER);
    type("- one");
    key(KeyCode::ENTER);
    type("two");
    EXPECT_EQ(editor()->getText(), "- one\n- two") << "Enter goes on with the list";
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
    frame();
    lookup<TextArea>(page(), ".editor")->appendText(" more");
    show(b);
    restart();

    EXPECT_EQ(tabs(), (Titles{"A", "B", "C"}));
    EXPECT_EQ(page()->noteId(), b) << "the tab that was shown";
    EXPECT_EQ(page()->mode(), NotePage::Mode::Preview);
    EXPECT_FALSE(page()->isDetailsShown());
    show(a);
    EXPECT_EQ(page()->mode(), NotePage::Mode::Edit);
    EXPECT_EQ(editor()->getText(), "text a more");
}

TEST_F(WindowTest, DeletedNotesDoNotComeBackAsTabs)
{
    const Id a = add("A"), b = add("B");
    show(a);
    show(b, true);
    window->command(Host::Command::Trash, b);
    frames(4);
    EXPECT_EQ(tabs(), (Titles{"A"}));
    restart();
    EXPECT_EQ(tabs(), (Titles{"A"}));
}

TEST_F(WindowTest, TheTreeOpensNotes)
{
    const Id parent = add("Parent");
    const Id child = add("Child", {}, parent);
    clickText(window->root(), "Child");
    EXPECT_EQ(page()->noteId(), child);
    EXPECT_EQ(tabs().size(), 1u) << "in the tab that is open";
    clickText(window->root(), "Parent", ctrl());
    EXPECT_EQ(page()->noteId(), parent);
    EXPECT_EQ(tabs(), (Titles{"Child", "Parent"}));
}

TEST_F(WindowTest, ThePathLeadsToTheParents)
{
    const Id parent = add("Parent"), child = add("Child", {}, parent), leaf = add("Leaf", {}, child);
    show(leaf);
    const auto bar = lookup<HBox>(window->root(), ".breadcrumbs");
    for (const char* part : {"Notes", "Parent", "Child", "Leaf"})
        EXPECT_NE(find(bar, part), nullptr) << part;
    clickText(bar, "Parent");
    EXPECT_EQ(page()->noteId(), parent);
    EXPECT_EQ(find(bar, "Leaf"), nullptr);
    key(KeyCode::F6); // to the tree
    key(KeyCode::F6); // and back to the text
    key(KeyCode::LEFT, alt());
    EXPECT_EQ(page()->noteId(), leaf);
    key(KeyCode::RIGHT, alt());
    EXPECT_EQ(page()->noteId(), parent);
}

TEST_F(WindowTest, SiblingsAreReordered)
{
    const Id a = add("A"), b = add("B");
    (void)a;
    show(b);
    key(KeyCode::UP, alt());
    key(KeyCode::UP, alt());
    Titles order;
    for (const auto& note : store().children(treeId(), std::nullopt))
        order.push_back(note.title);
    EXPECT_EQ(order, (Titles{"B", "Welcome", "A"}));

    // With the mouse: B on the lower edge of A.
    const auto cells = lookup<Region>(window->root(), ".side-bar");
    const auto from = find(cells, "B"), to = find(cells, "A");
    ASSERT_TRUE(from && to);
    const auto box = to->localToScreen(to->getLayoutBounds());
    drag(*from, {box.getCenterX(), box.getMaxY() - 2});
    order.clear();
    for (const auto& note : store().children(treeId(), std::nullopt))
        order.push_back(note.title);
    EXPECT_EQ(order, (Titles{"Welcome", "A", "B"}));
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
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        EXPECT_NE(find(pane, "Notes / Same"), nullptr);
        clickText(pane, "Notes / Parent / Same");
        clickText(pane, "Open");
    });
    clickText(page(), "Same");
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
    EXPECT_EQ(title()->getText(), "New one");
    EXPECT_EQ(store().wantedNotes(treeId()).size(), 1u);
    // Without it there is only the one question.
    store().trashNote(page()->noteId());
    store().removeWanted(store().wantedNotes(treeId())[0].id);
    show(store().resolveLink("A").front().id);
    answerWith("Create");
    clickText(page(), "New one");
    EXPECT_EQ(title()->getText(), "New one");
}

TEST_F(WindowTest, WantedNotesAreAddedAndMade)
{
    add("std::vector");
    store().addAlias(add("Containers"), "std overview");
    menu("Wanted notes");
    frames(3);
    const auto name = field(window->root(), "Name of a note to be made");
    ASSERT_NE(name, nullptr);
    type("std");
    EXPECT_TRUE(shows("Notes of this tree with similar names:"));
    EXPECT_TRUE(shows("std overview")) << "the alias by which it was found";
    type("::vector");
    EXPECT_TRUE(shows("There is a note of this name already."));
    key(KeyCode::ENTER);
    EXPECT_TRUE(store().wantedNotes(treeId()).empty());
    name->selectAll();
    type("f(x) [draft]; a.b");
    EXPECT_TRUE(shows("No note of this tree is called so."));
    key(KeyCode::ENTER);
    ASSERT_EQ(store().wantedNotes(treeId()).size(), 1u);
    EXPECT_EQ(name->getText(), "");
    type("F(x) [draft]; a.b");
    EXPECT_TRUE(shows("This name is in the list already."));
    name->clear();
    frames(3);
    EXPECT_TRUE(shows("added by you"));
    clickText(window->root(), "f(x) [draft]; a.b");
    clickText(window->root(), "Create the note");
    frames(3);
    EXPECT_EQ(title()->getText(), "f(x) [draft]; a.b");
    EXPECT_TRUE(store().wantedNotes(treeId()).empty()) << "made from the list, so nobody asks";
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
    frames(3);
    const auto shown = [this] {
        std::vector<std::pair<double, std::string>> places;
        for (const std::string name : {"Apple", "Banana", "Cherry", "Damson"})
            if (const auto node = find(window->root(), name))
                places.emplace_back(center(*node).getY(), name);
        std::ranges::sort(places);
        std::string names;
        for (const auto& [y, name] : places)
            names += name[0];
        return names;
    };
    const auto choose = [this](const std::string& present, const std::string& wish) {
        const auto button = std::dynamic_pointer_cast<MenuButton>(find(window->root(), present));
        ASSERT_NE(button, nullptr) << present;
        for (const auto& item : std::vector<MenuItemPtr>(button->getItems().asVector()))
            if (item->getText() == wish)
                item->fire();
        frames(3);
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
    frames(3);
    EXPECT_EQ(shown(), "BCAD") << "it is remembered";
    choose("Oldest first", "By name");
    EXPECT_EQ(shown(), "ABCD");
}

TEST_F(WindowTest, ALinkWantsANoteAndItsNameTakesItAway)
{
    show(add("A"));
    editor()->appendText("See [[New one]] and [[Second]].");
    ASSERT_TRUE(window->saveAll());
    menu("Wanted notes");
    frames(3);
    EXPECT_TRUE(shows("linked in 1 note"));
    ASSERT_EQ(store().wantedNotes(treeId()).size(), 2u);
    wait(600); // for the preview

    // The link is followed: one question for both.
    answerWith("Create and remove from the list");
    clickText(page(), "New one");
    frames(3);
    EXPECT_EQ(title()->getText(), "New one");
    ASSERT_EQ(store().wantedNotes(treeId()).size(), 1u);

    // A title of that name asks; the list may keep it.
    const Id other = add("Other");
    answerWith("Keep it");
    window->renameNote(other, "second");
    frames(4);
    EXPECT_EQ(store().wantedNotes(treeId()).size(), 1u);
    window->renameNote(other, "Third");
    frames(4);

    // So does an alias.
    show(other);
    const auto alias = field(page(), "Add another name");
    ASSERT_NE(alias, nullptr);
    alias->requestFocus();
    type("Second");
    answerWith("Remove from the list");
    key(KeyCode::ENTER);
    frames(4);
    EXPECT_TRUE(store().wantedNotes(treeId()).empty());
    EXPECT_EQ(store().aliases(other), std::vector<std::string>{"Second"});
    EXPECT_NE(find(page(), "Second"), nullptr);
    store().setProtected(other, true, false);
    page()->reload();
    frames(3);
    EXPECT_EQ(field(page(), "Add another name"), nullptr);
}

TEST_F(WindowTest, AnAliasThatAnotherNoteHasAsks)
{
    add("delta");
    const Id other = add("Other");
    show(other);
    const auto enter = [this](const std::string& name) {
        const auto alias = field(page(), "Add another name");
        alias->requestFocus();
        alias->selectAll();
        type(name);
        key(KeyCode::ENTER);
        frames(4);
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

TEST_F(WindowTest, TheNotesThatWantANoteAreShown)
{
    add("Text only", "missing");
    const Id first = add("First", "[[missing]]");
    show(add("Other"));
    menu("Wanted notes");
    window->command(Host::Command::ShowWantedLinks, store().wantedNamed(treeId(), "missing")->id);
    frames(3);
    EXPECT_EQ(page()->noteId(), first);
    const Id second = add("Second", "[[missing]]");
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        EXPECT_NE(find(pane, "Notes / First"), nullptr);
        clickText(pane, "Notes / Second");
        clickText(pane, "Open");
    });
    window->command(Host::Command::ShowWantedLinks, store().wantedNamed(treeId(), "missing")->id);
    frames(3);
    EXPECT_EQ(page()->noteId(), second);
}

TEST_F(WindowTest, RenamingChangesLinksAlsoInOpenTabsWithNewText)
{
    const Id target = add("Old"), source = add("Source", "[[Old]]");
    show(source);
    editor()->appendText(" and [[old|text]]"); // not saved yet
    show(target, true);
    title()->requestFocus();
    title()->selectAll();
    type("New");
    key(KeyCode::ENTER);
    EXPECT_EQ(store().note(source)->content, "[[New]] and [[New|text]]");
    show(source);
    EXPECT_EQ(editor()->getText(), "[[New]] and [[New|text]]");
}

TEST_F(WindowTest, SearchFollowsTheTyping)
{
    add("Alpha", "needle in a haystack");
    const Id hit = add("Beta", "another needle here");
    key(KeyCode::F, ctrl(true));
    frames(2);
    type("another need");
    wait(300);
    EXPECT_TRUE(shows("1 note"));
    key(KeyCode::ENTER);
    key(KeyCode::ENTER);
    EXPECT_EQ(page()->noteId(), hit);
}

TEST_F(WindowTest, TagsAreAddedShownAndSearched)
{
    const Id id = add("A");
    show(id);
    const auto add = field(page(), "Add a tag");
    add->requestFocus();
    type("stl, data types");
    key(KeyCode::ENTER);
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
    value->requestFocus();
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
    value->requestFocus();
    value->setText("done");
    key(KeyCode::ENTER);
    value->setText("draft");
    key(KeyCode::ENTER);
    EXPECT_EQ(store().properties(a)[0].value, "draft");
}

TEST_F(WindowTest, ARemovedPropertyStaysRemoved)
{
    const Id a = add("A");
    store().setProperty(a, "status", "draft");
    show(a);
    const auto value = fieldWith(page(), "draft");
    value->requestFocus();
    value->setText("done");
    // The cross in the row of the property.
    NodePtr remove;
    for (const auto& child : value->getParent()->childNodes())
        if (const auto button = std::dynamic_pointer_cast<Button>(child))
            remove = child;
    ASSERT_NE(remove, nullptr);
    click(*remove);
    frames(3);
    EXPECT_TRUE(store().properties(a).empty());
}

TEST_F(WindowTest, ATextThatCannotBeSavedIsNotLost)
{
    const Id a = add("A"), b = add("B");
    show(a);
    editor()->appendText("precious");
    store().database().execute("CREATE TEMP TRIGGER broken BEFORE UPDATE OF content ON note BEGIN SELECT RAISE(FAIL, 'disk full'); END");
    show(b);
    ASSERT_EQ(page()->noteId(), a) << "the page stays with the text that is only there";
    EXPECT_EQ(editor()->getText(), "precious");
    key(KeyCode::W, ctrl());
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
    host.filesDropped(center(*editor()), {(directory / "some [file].txt").string()});
    frames(3);
    const auto attachments = store().attachments(a);
    ASSERT_EQ(attachments.size(), 1u);
    EXPECT_EQ(editor()->getText(), "![[" + attachments[0].fileName + "]]");
    wait(300);
    opened.clear();
    clickText(lookup<Region>(page(), ".md-view"), attachments[0].fileName);
    ASSERT_EQ(opened.size(), 1u) << "the link in the preview leads to the file";
    EXPECT_EQ(opened[0], window->vault().attachmentFile(attachments[0]).string());
}

TEST_F(WindowTest, FindGoesForwardAndBack)
{
    show(add("A", "one two one two one"));
    editor()->positionCaret(0);
    key(KeyCode::F, ctrl());
    type("one");
    key(KeyCode::ENTER);
    EXPECT_EQ(editor()->getSelection().getStart(), 0);
    key(KeyCode::ENTER);
    EXPECT_EQ(editor()->getSelection().getStart(), 8);
    Modifiers shift;
    shift.shift = true;
    key(KeyCode::ENTER, shift);
    EXPECT_EQ(editor()->getSelection().getStart(), 0);
}

TEST_F(WindowTest, FindMarksThePlaceInThePreview)
{
    std::string text = "# One\n\n**one** and [one](https://example.org/one)\n\n- [ ] \xF0\x9F\x98\x80 one\n";
    for (int i = 0; i < 80; ++i)
        text += "\nParagraph " + std::to_string(i) + ".\n";
    text += "\nThe last ONE.\n";
    show(add("A", text));
    editor()->positionCaret(0);
    const auto view = lookup<MarkdownView>(page(), ".md-view");
    const auto scroll = lookup<ScrollPane>(page(), ".preview-scroll");
    page()->setMode(NotePage::Mode::Preview);
    frames(3);
    key(KeyCode::F, ctrl());
    frames(3);
    EXPECT_EQ(page()->mode(), NotePage::Mode::Preview) << "the reader stays where they read";
    type("one");
    key(KeyCode::ENTER);
    EXPECT_EQ(view->selection().text(), "One");
    EXPECT_NE(find(page(), "1 of 5"), nullptr) << "the address of the link is not among them";
    for (const char* expected : {"one", "one", "one", "ONE"})
    {
        EXPECT_EQ(scroll->getVvalue(), 0);
        key(KeyCode::ENTER);
        EXPECT_EQ(view->selection().text(), expected);
    }
    EXPECT_NE(find(page(), "5 of 5"), nullptr);
    EXPECT_GT(scroll->getVvalue(), 0.8) << "the place is in sight";
    key(KeyCode::ENTER);
    EXPECT_NE(find(page(), "1 of 5"), nullptr);
    EXPECT_LT(scroll->getVvalue(), 0.1);
    Modifiers shift;
    shift.shift = true;
    key(KeyCode::ENTER, shift);
    EXPECT_NE(find(page(), "5 of 5"), nullptr);
    type("x");
    key(KeyCode::ENTER);
    EXPECT_NE(find(page(), "Not found"), nullptr);
}

TEST_F(WindowTest, FindMarksThePlaceOnBothSides)
{
    show(add("A", "*one* two\n\none"));
    editor()->positionCaret(0);
    const auto view = lookup<MarkdownView>(page(), ".md-view");
    key(KeyCode::F, ctrl());
    type("one");
    key(KeyCode::ENTER);
    key(KeyCode::ENTER);
    EXPECT_EQ(editor()->getSelection().getStart(), 11);
    EXPECT_EQ(view->selection().text(), "one");
    page()->setMode(NotePage::Mode::Preview);
    frames(3);
    EXPECT_EQ(view->selection().text(), "one") << "it stays when the source goes away";
}

TEST_F(WindowTest, KeysFormatTheText)
{
    show(add("A", "word"));
    editor()->requestFocus();
    editor()->selectAll();
    key(KeyCode::B, ctrl());
    EXPECT_EQ(editor()->getText(), "**word**");
    key(KeyCode::Z, ctrl());
    EXPECT_EQ(editor()->getText(), "word");
    key(KeyCode::Y, ctrl());
    EXPECT_EQ(editor()->getText(), "**word**");
    key(KeyCode::H, ctrl());
    EXPECT_EQ(editor()->getText(), "# **word**");
    key(KeyCode::T, ctrl());
    EXPECT_EQ(editor()->getText(), "- [ ] # **word**");
}

TEST_F(WindowTest, ACheckBoxOfThePreviewChangesTheText)
{
    show(add("A", "- [ ] task"));
    click(*lookup<CheckBox>(page(), ".check-box"));
    EXPECT_EQ(editor()->getText(), "- [x] task");
}

TEST_F(WindowTest, AllModesShowTheNote)
{
    show(add("A", "# Heading\n\ntext"));
    for (int i = 0; i < 6; ++i)
    {
        key(KeyCode::E, ctrl());
        key(KeyCode::F4);
        const bool preview = page()->mode() != NotePage::Mode::Edit;
        EXPECT_EQ((lookup<Region>(page(), ".md-view") != nullptr && find(lookup<Region>(page(), ".md-view"), "Heading") != nullptr), preview) << i;
        if (preview)
        {
            const auto heading = find(page(), "Heading");
            EXPECT_GT(heading->localToScreen(heading->getLayoutBounds()).getWidth(), 20) << i;
        }
    }
}

TEST_F(WindowTest, ANewTreeIsShownAndHoldsNewNotes)
{
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        type("Work");
        clickText(pane, "OK");
    });
    window->command(Host::Command::NewTree);
    frames(4);
    ASSERT_EQ(store().trees().size(), 2u);
    key(KeyCode::N, ctrl());
    type("In Work");
    key(KeyCode::ENTER);
    EXPECT_EQ(store().pathText(page()->noteId()), "Work / In Work");
    // The path shows the other tree again.
    answerWith("Cancel");
    window->command(Host::Command::DeleteTree);
    frames(4);
    EXPECT_EQ(store().trees().size(), 2u);
}

TEST_F(WindowTest, TheTrashGivesNotesBack)
{
    const Id a = add("A");
    window->command(Host::Command::Trash, a);
    frames(4);
    EXPECT_TRUE(store().info(a)->deleted);
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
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

    click(*editor());
    type("typed");
    key(KeyCode::BACK_SPACE);
    key(KeyCode::ENTER);
    key(KeyCode::B, ctrl());
    key(KeyCode::T, ctrl(true));
    key(KeyCode::Y, ctrl());
    key(KeyCode::Z, ctrl());
    click(*lookup<CheckBox>(page(), ".check-box"));
    frames(3);
    EXPECT_FALSE(lookup<CheckBox>(page(), ".check-box")->isSelected()) << "the box shows what the text says";
    click(*title());
    type("typed");
    key(KeyCode::ENTER);
    EXPECT_EQ(field(page(), "Add a tag"), nullptr);
    EXPECT_FALSE(fieldWith(page(), "draft")->isEditable());
    EXPECT_FALSE(shows("Attach…"));
    std::ofstream(directory / "file.txt") << "content";
    host.filesDropped(center(*editor()), {(directory / "file.txt").string()});
    frames(3);
    answerWith("OK"); // it says that the note is protected
    window->command(Host::Command::Trash, a);
    frames(4);
    wait(1500);

    EXPECT_EQ(editor()->getText(), "- [ ] task");
    const auto note = store().note(a);
    EXPECT_EQ(note->title, "A");
    EXPECT_EQ(note->content, "- [ ] task");
    EXPECT_FALSE(note->deleted);
    EXPECT_TRUE(store().attachments(a).empty());

    key(KeyCode::P, ctrl(true));
    EXPECT_FALSE(store().info(a)->isProtected);
    EXPECT_NE(field(page(), "Add a tag"), nullptr);
    click(*lookup<CheckBox>(page(), ".check-box"));
    EXPECT_EQ(editor()->getText(), "- [x] task");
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
    EXPECT_FALSE(std::dynamic_pointer_cast<ToggleButton>(find(page(), "Protected"))->isSelected()) << "the button has gone back";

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
    EXPECT_FALSE(editor()->isEditable());
    answerWith("Also the note below it");
    clickText(page(), "Protected");
    EXPECT_EQ(protectedNotes(), "000");
    EXPECT_TRUE(editor()->isEditable());
}

TEST_F(WindowTest, TextThatIsNotSavedYetIsSavedBeforeProtecting)
{
    const Id a = add("A");
    show(a);
    editor()->appendText("new");
    key(KeyCode::P, ctrl(true));
    EXPECT_TRUE(store().info(a)->isProtected);
    EXPECT_EQ(store().note(a)->content, "new");
}

TEST_F(WindowTest, ClosingAsksWhenATextCannotBeSaved)
{
    show(add("A"));
    editor()->appendText("precious");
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
    value->requestFocus();
    type("Robert");
    show(b);
    EXPECT_EQ(store().properties(a), (std::vector<Property>{{"author", "Robert"}}));
    EXPECT_TRUE(store().properties(b).empty());
}

TEST_F(WindowTest, TheListOfTreesCanBeOrdered)
{
    const Id second = store().createTree("Second").id;
    window->command(Host::Command::MoveTreeUp, second);
    frames(4);
    EXPECT_EQ(store().trees().front().id, second);
    window->command(Host::Command::MoveTreeUp, second);
    frames(4);
    window->command(Host::Command::MoveTreeDown, second);
    frames(4);
    EXPECT_EQ(store().trees().back().id, second);
}

TEST_F(WindowTest, ANoteMovesToAnotherTree)
{
    const Id a = add("A"), b = add("B", {}, a);
    const Id work = store().createTree("Work").id;
    show(a);
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        EXPECT_EQ(find(pane, "B"), nullptr) << "not below itself";
        clickText(pane, "Work");
        clickText(pane, "Move");
    });
    key(KeyCode::F7);
    frames(4);
    EXPECT_EQ(store().pathText(b), "Work / A / B");
    EXPECT_EQ(store().info(a)->treeId, work);
    EXPECT_NE(find(lookup<HBox>(window->root(), ".breadcrumbs"), "Work"), nullptr);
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
    editor()->replaceText(0, editor()->getLength(), "shared");
    show(b);
    editor()->requestFocus();
    key(KeyCode::Z, ctrl());
    EXPECT_EQ(editor()->getText(), "shared");
    wait(1200);
    EXPECT_EQ(store().note(b)->content, "shared");
}

TEST_F(WindowTest, ATitleThatCannotBeSavedIsNotLost)
{
    const Id a = add("A"), b = add("B");
    show(a);
    store().database().execute("CREATE TEMP TRIGGER broken BEFORE UPDATE OF title ON note BEGIN SELECT RAISE(FAIL, 'disk full'); END");
    title()->requestFocus();
    title()->selectAll();
    type("New title");
    editor()->requestFocus();
    frames(3);
    EXPECT_EQ(title()->getText(), "New title");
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
    editor()->appendText(" and a long text that has no room");
    store().database().execute("CREATE TEMP TRIGGER broken BEFORE UPDATE OF content ON note WHEN length(new.content) > 20 BEGIN SELECT RAISE(FAIL, 'disk full'); END");
    show(old, true);
    title()->requestFocus();
    title()->selectAll();
    type("New");
    key(KeyCode::ENTER);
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
    const auto value = fieldWith(page(), "draft"); // keeps the field alive, as the scene does
    value->requestFocus();
    frames(2);
    key(KeyCode::W, ctrl());
    frames(5);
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
    field(page(), "Value")->requestFocus();
    type("done");
    key(KeyCode::ENTER);
    frames(3);
    EXPECT_EQ(store().properties(a), (std::vector<Property>{{"status", "done"}}));
    EXPECT_NE(fieldWith(page(), "done"), nullptr);
}

TEST_F(WindowTest, AnOldCheckBoxDoesNotChangeAnotherTask)
{
    show(add("A", "- [ ] first\n- [ ] second"));
    editor()->insertText(0, "- [ ] new\n"); // the preview follows a moment later
    click(*lookup<CheckBox>(page(), ".check-box"));
    EXPECT_NE(editor()->getText().substr(0, 9), "- [x] new");
    wait(400);
    click(*lookup<CheckBox>(page(), ".check-box"));
    EXPECT_EQ(editor()->getText(), "- [x] new\n- [ ] first\n- [ ] second");
}

TEST_F(WindowTest, PicturesOfTheSameNameBelongToTheirNote)
{
    const Id a = add("A", "![[f.txt]]"), b = add("B", "![[f.txt]]");
    window->vault().attachData(a, "f.txt", "a");
    window->vault().attachData(b, "f.txt", "b");
    show(a);
    const auto before = find(lookup<Region>(page(), ".md-view"), "f.txt");
    show(b);
    EXPECT_NE(find(lookup<Region>(page(), ".md-view"), "f.txt"), before) << "the node of the other note is still shown";
}

TEST_F(WindowTest, NamesOfAttachmentsAreTakenLiterally)
{
    const Id a = add("A", "![[report%20final.pdf]]");
    const auto literal = window->vault().attachData(a, "report%20final.pdf", "1");
    window->vault().attachData(a, "report final.pdf", "2");
    show(a);
    clickText(lookup<Region>(page(), ".md-view"), "report%20final.pdf");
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
    key(KeyCode::LEFT, alt());
    EXPECT_NE(page()->noteId(), c);
}

TEST_F(WindowTest, ACommandMeansTheNoteThatWasShown)
{
    const Id a = add("A"), b = add("B");
    show(a);
    window->command(Host::Command::Trash);
    window->openNote(b, false);
    frames(4);
    EXPECT_TRUE(store().info(a)->deleted);
    EXPECT_FALSE(store().info(b)->deleted);
}

TEST_F(WindowTest, LongTypingWithoutAPauseIsSavedToo)
{
    const Id a = add("A");
    show(a);
    editor()->requestFocus();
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
    editor()->appendText("[[B]]");
    show(b);
    EXPECT_NE(find(page(), "Linked from"), nullptr);
    EXPECT_EQ(titlesOf(store().backlinks(b)), (Titles{"A"}));
    EXPECT_NE(find(lookup<Region>(page(), ".details"), "A"), nullptr);
}

TEST_F(WindowTest, TheDetailsShowTheNotesThatThisOneLinksTo)
{
    const Id a = add("A"), b = add("B"), c = add("C");
    show(a);
    const auto details = [&] { return lookup<Region>(page(), ".details"); };
    EXPECT_NE(find(details(), "Linked to"), nullptr);
    EXPECT_NE(find(details(), "No links to other notes."), nullptr);

    editor()->appendText("[[C]], [[B]], [[B]] and [[A]]");
    window->saveAll();
    frames(3);
    EXPECT_EQ(titlesOf(store().linkedNotes(a)), (Titles{"C", "B"}));
    EXPECT_NE(find(details(), "B"), nullptr); // though the note itself was changed
    EXPECT_EQ(find(details(), "No links to other notes."), nullptr);

    clickText(details(), "C");
    frames(3);
    EXPECT_EQ(page()->noteId(), c);
    EXPECT_NE(find(details(), "A"), nullptr); // linked from
    EXPECT_TRUE(store().linkedNotes(b).empty());
}

TEST_F(WindowTest, MentionsBecomeLinks)
{
    const Id soup = add("Red soup", "Basil, garlic and tomatoes. See the garden."), garden = add("Garden", "Here grows what red soup needs."), pizza = add("Pizza", "Basil, garlic and tomatoes.");
    show(soup);
    const auto details = [&] { return lookup<Region>(page(), ".details"); };
    EXPECT_EQ(find(details(), "Garden"), nullptr) << "closed at first";
    clickText(details(), "▸ Unlinked mentions");
    frames(3);
    EXPECT_NE(find(details(), "In this note"), nullptr);
    EXPECT_NE(find(details(), "In other notes"), nullptr);
    clickText(details(), "▸ Similar notes");
    frames(3);
    EXPECT_NE(find(details(), "Pizza"), nullptr);

    editor()->positionCaret(0);
    editor()->insertText(0, "New. "); // not stored yet
    clickText(details(), "Link");
    frames(4);
    EXPECT_EQ(editor()->getText(), "New. Basil, garlic and tomatoes. See the [[garden]].");
    EXPECT_EQ(titlesOf(store().linkedNotes(soup)), (Titles{"Garden"}));
    EXPECT_EQ(find(details(), "In this note"), nullptr);
    EXPECT_NE(find(details(), "In other notes"), nullptr);

    clickText(details(), "Link");
    frames(4);
    EXPECT_EQ(store().note(garden)->content, "Here grows what [[red soup]] needs.");
    EXPECT_EQ(titlesOf(store().backlinks(soup)), (Titles{"Garden"}));
    EXPECT_NE(find(details(), "None in this tree."), nullptr);

    show(pizza);
    frames(3);
    EXPECT_NE(find(details(), "▾ Similar notes"), nullptr) << "what was opened stays open";
    EXPECT_NE(find(details(), "Red soup"), nullptr);
}

TEST_F(WindowTest, TheTrashIsEmptied)
{
    const Id a = add("A"), b = add("B"), kept = add("Kept");
    store().trashNote(a);
    store().trashNote(b);
    answer([this, a, b](const std::shared_ptr<scene::Parent>& pane) {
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
    key(KeyCode::N, ctrl(true));
    EXPECT_EQ(store().noteCount(), before);

    const auto cells = lookup<Region>(window->root(), ".side-bar");
    const auto from = find(cells, "B"), to = find(cells, "A");
    ASSERT_TRUE(from && to);
    drag(*from, center(*to));
    EXPECT_FALSE(store().info(b)->parentId.has_value());
    key(KeyCode::N, ctrl());
    EXPECT_EQ(store().noteCount(), before + 1) << "next to it is allowed";
}

TEST_F(WindowTest, AnEarlierStateComesBack)
{
    const Id a = add("A", "first line\nsecond line");
    show(a);
    editor()->replaceText(0, 10, "FIRST");
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        EXPECT_NE(find(pane, "− first line"), nullptr);
        EXPECT_NE(find(pane, "+ FIRST"), nullptr);
        EXPECT_NE(find(pane, "  second line"), nullptr);
        clickText(pane, "Restore this version");
    });
    key(KeyCode::H, ctrl(true));
    frames(4);
    EXPECT_EQ(editor()->getText(), "first line\nsecond line");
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
    key(KeyCode::G, ctrl(true));
    EXPECT_TRUE(aiRequests.empty()) << "nothing is selected";

    editor()->selectRange(11, 21);
    aiResult.text = "Hello, world.";
    aiResult.usage = {{{"claude-sonnet-5-6", 1000, 200, 0, 0}}};
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        EXPECT_NE(find(pane, "1000 tokens in, 200 out, about $0.0040 (claude-sonnet-5-6)"), nullptr);
        clickText(pane, "Cancel");
    });
    key(KeyCode::G, ctrl(true));
    EXPECT_EQ(editor()->getText(), "keep this. helo wrld. and this") << "nothing happens without a yes";
    EXPECT_TRUE(shows("Claude: 1000 tokens in, 200 out, about $0.0040 (claude-sonnet-5-6)")) << "it was paid for all the same";

    answerWith("Apply");
    key(KeyCode::G, ctrl(true));
    ASSERT_EQ(aiRequests.size(), 2u);
    EXPECT_EQ(aiRequests[1].apiKey, "sk-test");
    EXPECT_EQ(aiRequests[1].model, "claude-sonnet-5-6");
    EXPECT_EQ(aiRequests[1].effort, "low");
    EXPECT_EQ(aiRequests[1].message, "<passage>\nhelo wrld.\n</passage>") << "only what is selected is sent";
    EXPECT_EQ(editor()->getText(), "keep this. Hello, world. and this");
    EXPECT_EQ(editor()->getSelectedText(), "Hello, world.");
    key(KeyCode::Z, ctrl());
    EXPECT_EQ(editor()->getText(), "keep this. helo wrld. and this") << "one step back";
    EXPECT_EQ(store().versions(a).front().content, "keep this. helo wrld. and this");
}

TEST_F(WindowTest, ClaudeFollowsAnOwnInstruction)
{
    settings.aiKey = "sk-test";
    restart();
    show(add("A", "ahoj"));
    editor()->selectAll();
    aiResult.text = "hello";
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        type("Translate to English");
        clickText(pane, "Run");
    });
    answerWith("Apply");
    key(KeyCode::J, ctrl(true));
    ASSERT_EQ(aiRequests.size(), 1u);
    EXPECT_NE(aiRequests[0].message.find("Translate to English"), std::string::npos);
    EXPECT_EQ(editor()->getText(), "hello");
    EXPECT_EQ(settings.aiInstructions, (std::vector<std::string>{"Translate to English"})) << "for the next time";
}

TEST_F(WindowTest, ClaudeWritesANewTextWhereTheCaretIs)
{
    settings.aiKey = "sk-test";
    settings.aiEffort = "high";
    restart();
    const Id a = add("Horses", "First.\nLast.");
    show(a);
    editor()->selectRange(6, 6);
    aiResult.text = "- one\n- two";
    const std::string label = "Let Claude read this note, so that the text fits in";
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        type("A list of two");
        clickText(pane, "Run");
    });
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        EXPECT_EQ(find(pane, "Text before"), nullptr) << "nothing is replaced";
        clickText(pane, "Cancel");
    });
    key(KeyCode::G, ctrl());
    EXPECT_EQ(editor()->getText(), "First.\nLast.");

    answer([this, label](const std::shared_ptr<scene::Parent>& pane) {
        EXPECT_NE(find(pane, "A list of two"), nullptr) << "for the next time";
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
    EXPECT_EQ(editor()->getText(), "First.\n\n- one\n- two\n\nLast.");
    EXPECT_EQ(trim(editor()->getSelectedText()), "- one\n- two");
    EXPECT_EQ(settings.aiNewTexts, (std::vector<std::string>{"Two horses", "A list of two"}));
    EXPECT_TRUE(settings.aiReadsNote);
    EXPECT_TRUE(settings.aiInstructions.empty());
    key(KeyCode::Z, ctrl());
    EXPECT_EQ(editor()->getText(), "First.\nLast.") << "one step back";
    EXPECT_EQ(store().versions(a).front().content, "First.\nLast.");

    // A selected text stays.
    editor()->selectRange(0, 6);
    aiResult.text = "Second.";
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        type("x");
        clickText(pane, "Run");
    });
    answerWith("Apply");
    key(KeyCode::G, ctrl());
    EXPECT_EQ(editor()->getText(), "First. Second.\nLast.");

    store().setProtected(a, true, false);
    window->notesChanged();
    frames(3);
    key(KeyCode::G, ctrl());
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
    const auto boxes = [](const std::shared_ptr<scene::Parent>& pane) {
        std::vector<std::shared_ptr<ComboBox<std::string>>> found;
        for (const auto& node : pane->lookupAll(".combo-box"))
            if (const auto box = std::dynamic_pointer_cast<ComboBox<std::string>>(node))
                found.push_back(box);
        return found;
    };
    // Writes an instruction with the model and the effort that are seen first, and chooses others if they are given.
    const auto write = [&](KeyCode code, const Modifiers& modifiers, const std::string& seenModel, const std::string& seenEffort, const std::string& model, const std::string& effort, const std::string& button) {
        answer([=, this](const std::shared_ptr<scene::Parent>& pane) {
            type("Do it");
            const auto found = boxes(pane);
            EXPECT_EQ(found.size(), 2u);
            if (found.size() == 2)
            {
                EXPECT_EQ(found[0]->getEditor()->getText(), seenModel);
                EXPECT_EQ(found[1]->getValue(), seenEffort);
                if (!model.empty())
                    found[0]->getEditor()->setText(model);
                if (!effort.empty())
                    found[1]->getSelectionModel()->select(effort);
            }
            clickText(pane, button);
        });
        if (button == "Run")
            answerWith("Cancel"); // the result
        editor()->selectAll();
        key(code, modifiers);
    };
    const auto last = [this] { return aiRequests.empty() ? std::string() : aiRequests.back().model + " " + aiRequests.back().effort; };
    write(KeyCode::G, ctrl(), "claude-opus-5-6", "medium", "claude-haiku-5-5", "high", "Cancel");
    EXPECT_TRUE(aiRequests.empty());
    write(KeyCode::G, ctrl(), "claude-opus-5-6", "medium", "claude-haiku-5-5", "low", "Run");
    EXPECT_EQ(last(), "claude-haiku-5-5 low");
    write(KeyCode::J, ctrl(true), "claude-haiku-5-5", "low", "", "max", "Run");
    EXPECT_EQ(last(), "claude-haiku-5-5 max") << "the other form has it too";
    answerWith("Cancel");
    editor()->selectAll();
    key(KeyCode::G, ctrl(true));
    EXPECT_EQ(last(), "claude-haiku-5-5 max") << "and the correction, which asks nothing";
    EXPECT_EQ(settings.aiModel, "claude-opus-5-6") << "the settings stay";
    EXPECT_EQ(settings.aiEffort, "medium");

    restart();
    show(id);
    write(KeyCode::G, ctrl(), "claude-opus-5-6", "medium", "claude-sonnet-5-6", "", "Run");
    EXPECT_EQ(last(), "claude-sonnet-5-6 medium");
    // What is chosen in the settings later takes its place.
    Settings other = window->settings();
    other.aiEffort = "xhigh";
    window->setSettings(other);
    write(KeyCode::G, ctrl(), "claude-opus-5-6", "xhigh", "", "", "Run");
    EXPECT_EQ(last(), "claude-opus-5-6 xhigh");
}

TEST_F(WindowTest, ClaudeReadsAnEncryptedNoteOnlyWhenItIsSaidEachTime)
{
    settings.aiKey = "sk-test";
    settings.aiReadsNote = true;
    restart();
    const Id id = add("Diary", "hidden words");
    show(id);
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        field(pane, "Password")->setText("correct horse");
        field(pane, "The same again")->setText("correct horse");
        clickText(pane, "Encrypt");
    });
    key(KeyCode::X, ctrl(true));
    frames(5);
    ASSERT_TRUE(store().info(id)->isEncrypted);
    aiResult.text = "More.";
    const auto ask = [this](bool reads) {
        answer([this, reads](const std::shared_ptr<scene::Parent>& pane) {
            type("Something private");
            if (reads)
                clickText(pane, "Let Claude read this note, so that the text fits in");
            clickText(pane, "Run");
        });
    };
    ask(false);
    answerWith("Cancel"); // the result
    key(KeyCode::G, ctrl());
    ASSERT_EQ(aiRequests.size(), 1u);
    EXPECT_EQ(aiRequests[0].message.find("hidden"), std::string::npos);
    ask(true);
    answerWith("Cancel"); // the question whether to send it
    key(KeyCode::G, ctrl());
    EXPECT_EQ(aiRequests.size(), 1u);
    ask(true);
    answerWith("Send");
    answerWith("Cancel");
    key(KeyCode::G, ctrl());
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
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        EXPECT_NE(find(pane, "The API key was not accepted."), nullptr);
        EXPECT_TRUE(find(pane, "Apply")->isDisabled());
        clickText(pane, "Cancel");
    });
    key(KeyCode::G, ctrl(true));
    EXPECT_EQ(editor()->getText(), "text");

    store().setProtected(page()->noteId(), true, false);
    window->notesChanged();
    frames(3);
    editor()->selectAll();
    key(KeyCode::G, ctrl(true));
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
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        type("What is in the soup?");
        key(KeyCode::ENTER);
        frames(12);
        EXPECT_NE(find(pane, "What is in the soup?"), nullptr);
        EXPECT_NE(find(pane, "Read 'Soup'"), nullptr);
        EXPECT_NE(find(pane, "1000 tokens in, 100 out, about $0.0060 (claude-opus-5-6)"), nullptr);
        clickText(pane, "the soup");
    });
    menu("Ask Claude about your notes…");
    frames(4);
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
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        EXPECT_NE(find(pane, "the soup"), nullptr);
        type("Really?");
        clickText(pane, "Ask");
        frames(12);
        EXPECT_NE(find(pane, "No connection.\nPress Ask to try it once more, or write another question."), nullptr);
        clickText(pane, "Ask");
        frames(12);
        EXPECT_NE(find(pane, "Yes."), nullptr);
        clickText(pane, "New conversation");
        frames(3);
        EXPECT_EQ(find(pane, "Yes."), nullptr);
        type("a draft");
        clickText(pane, "Close");
    });
    key(KeyCode::F12);
    frames(4);
    ASSERT_EQ(aiRequests.size(), 4u);
    EXPECT_EQ(aiRequests[2].messages, aiRequests[3].messages);
    EXPECT_NE(aiRequests[2].messages.find("What is in the soup?"), std::string::npos);
}

TEST_F(WindowTest, ANoteGetsASource)
{
    const Id a = add("Hobbits", "They live in holes.");
    show(a);
    // Nothing is there yet: the source is made on the way.
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        field(pane, "Find a source by its title, author or address")->setText("The Hobbit");
        answer([this](const std::shared_ptr<scene::Parent>& inner) {
            EXPECT_NE(find(inner, "New source"), nullptr);
            field(inner, "https://…")->setText("example.org");
            press(inner, "Create");
            frames(2);
            EXPECT_NE(find(inner, "The address of a source begins with https:// or http:// and has no blanks."), nullptr) << "the dialog stays and says why";
            field(inner, "https://…")->setText("https://example.org");
            press(inner, "Create");
        });
        press(pane, "New source…");
        frames(3);
        field(pane, "42 or 12–15; may stay empty")->setText("42");
        clickText(pane, "Add");
    });
    clickText(window->root(), "Add a source…");
    frames(3);
    Sources sources(store());
    ASSERT_EQ(sources.of(a).size(), 1u);
    EXPECT_EQ(sources.of(a)[0].text(), "The Hobbit, p. 42");
    EXPECT_TRUE(shows("The Hobbit") && shows("p. 42"));

    // All sources: the one that is needed stays, and its note can be opened.
    const Id b = add("B", "text");
    show(b);
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        EXPECT_NE(find(pane, "Choose a source."), nullptr);
        const auto lists = pane->lookupAll(".list-view");
        ASSERT_EQ(lists.size(), 2u);
        const auto list = std::dynamic_pointer_cast<ListView<std::shared_ptr<Source>>>(lists[0]);
        ASSERT_NE(list, nullptr);
        list->getSelectionModel()->select(0);
        frames(2);
        EXPECT_NE(find(pane, "p. 42"), nullptr);
        for (const char* const button : {"Remove", "OK"})
            answer([button](const std::shared_ptr<scene::Parent>& inner) { press(inner, button); });
        press(pane, "Remove");
        frames(2);
        EXPECT_EQ(list->getItems().size(), 1);
        const auto notes = std::dynamic_pointer_cast<ListView<std::shared_ptr<Citation>>>(lists[1]);
        ASSERT_NE(notes, nullptr);
        notes->getSelectionModel()->select(0);
        notes->requestFocus();
        key(KeyCode::ENTER);
    });
    menu("Sources…");
    frames(3);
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
    answer([&](const std::shared_ptr<scene::Parent>& pane) {
        answerWithPath(directory / "disk" / "x.pdf");
        answer([this](const std::shared_ptr<scene::Parent>& error) {
            EXPECT_NE(find(error, "'x.pdf' cannot be used."), nullptr);
            clickText(error, "OK");
        });
        clickText(pane, "Add a PDF…");
        frames(4);
        answerWithPath(file);
        answer([this](const std::shared_ptr<scene::Parent>& choice) {
            EXPECT_NE(find(choice, "Which pages of 'kniha č.pdf'?"), nullptr) << textsIn(choice);
            const auto pages = field(choice, "1-10, 15");
            EXPECT_EQ(pages->getText(), "1-3");
            pages->setText("4");
            EXPECT_NE(find(choice, "There is no page 4; the PDF has 3."), nullptr) << textsIn(choice);
            clickText(choice, "Add");
            pages->setText("2-3");
            EXPECT_NE(find(choice, "2 pages, roughly 3 to 10 thousand tokens"), nullptr) << textsIn(choice);
            clickText(choice, "Add");
        });
        clickText(pane, "Add a PDF…");
        frames(4);
        EXPECT_NE(find(pane, "kniha č.pdf, pages 2, 3 of 3"), nullptr) << textsIn(pane);
        clickText(pane, "Ask"); // without a question it is proposed
        frames(4);
        EXPECT_TRUE(aiRequests.empty());
        EXPECT_NE(fieldArea(pane)->getText().find("propose changes"), std::string::npos);
        clickText(pane, "Ask");
        frames(12);
        EXPECT_NE(find(pane, "Nothing is missing."), nullptr);
        EXPECT_EQ(find(pane, "kniha č.pdf, pages 2, 3 of 3"), nullptr) << "they went with the question";
        clickText(pane, "Close");
    });
    menu("Ask Claude about your notes…");
    frames(4);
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
    answer([this, a](const std::shared_ptr<scene::Parent>& pane) {
        type("Propose something.");
        clickText(pane, "Ask");
        frames(12);
        EXPECT_NE(find(pane, "2 proposals wait for you"), nullptr);
        EXPECT_NE(find(pane, "It is about plants."), nullptr);
        EXPECT_TRUE(store().tags(a).empty());
        clickText(pane, "Refuse");
        frames(3);
        EXPECT_NE(find(pane, "Refused"), nullptr);
        EXPECT_NE(find(pane, "Change the text of 'Garden'"), nullptr);
        clickText(pane, "Apply"); // of the second one
        frames(3);
        EXPECT_EQ(editor()->getText(), "[[Tomatoes]] need water.") << "seen in the window at once";
        clickText(pane, "Take it back");
        frames(3);
        EXPECT_EQ(editor()->getText(), "Tomatoes need water.");
        clickText(pane, "Consider it again");
        frames(3);
        EXPECT_EQ(find(pane, "Refused"), nullptr);
        clickText(pane, "Consider it again"); // the second one, which was taken back
        frames(3);
        clickText(pane, "Apply all");
        frames(3);
        EXPECT_EQ(editor()->getText(), "[[Tomatoes]] need water.");
        EXPECT_FALSE(store().tags(a).empty());
        clickText(pane, "Take all back");
        frames(3);
        EXPECT_EQ(editor()->getText(), "Tomatoes need water.");
        EXPECT_TRUE(store().tags(a).empty());
        clickText(pane, "Consider it again"); // the first one
        frames(3);
        clickText(pane, "Apply");
        frames(3);
        clickText(pane, "Close");
    });
    key(KeyCode::F12);
    frames(4);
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
    key(KeyCode::G, ctrl(true));
    ASSERT_EQ(aiRequests.size(), 1u);
    EXPECT_EQ(aiRequests[0].program, settings.aiProgram);
    EXPECT_EQ(aiRequests[0].apiKey, "");
    EXPECT_EQ(editor()->getText(), "Text.");

    // A question: the program uses the tools while it works.
    aiResult.text = "It is there.";
    aiResult.content = R"([{"type":"text","text":"It is there."}])";
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        whileAi = [this, pane](const ai::Request& request) {
            const auto found = request.useTool(1, "find_notes", "{}");
            EXPECT_FALSE(found.isError);
            EXPECT_NE(found.text.find("\"title\":\"A\""), std::string::npos) << found.text;
            EXPECT_NE(find(pane, "Looked at the notes that were changed last…"), nullptr);
        };
        lookup<TextArea>(pane, ".text-area")->setText("Where?");
        clickText(pane, "Ask");
        ASSERT_EQ(aiRequests.size(), 2u);
        EXPECT_EQ(aiRequests[1].program, settings.aiProgram);
        EXPECT_NE(aiRequests[1].message.find("Where?"), std::string::npos);
        frames(5);
        EXPECT_NE(find(pane, "It is there."), nullptr);
        clickText(pane, "Close");
    });
    key(KeyCode::F12);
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
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        EXPECT_NE(find(pane, "Claude Code was not found."), nullptr);
        clickText(pane, "Settings…");
    });
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        const auto key = field(pane, "sk-ant-…");
        EXPECT_TRUE(key->isDisabled());
        std::shared_ptr<ComboBox<std::string>> by;
        for (const auto& each : pane->lookupAll(".combo-box"))
            if (const auto box = std::dynamic_pointer_cast<ComboBox<std::string>>(each); box && box->getItems().size() == 2 && box->getItems().get(0).starts_with("The Claude API"))
                by = box;
        ASSERT_NE(by, nullptr);
        EXPECT_EQ(by->getSelectionModel()->getSelectedIndex(), 1);
        by->getSelectionModel()->select(0);
        EXPECT_FALSE(key->isDisabled());
        key->setText("sk-new");
        clickText(pane, "OK");
    });
    answerWith("Apply");
    key(KeyCode::G, ctrl(true));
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
        answer([this, wanted, changes](const std::shared_ptr<scene::Parent>& pane) {
            const auto box = lookup<CheckBox>(pane, ".check-box");
            EXPECT_EQ(box->isSelected(), wanted);
            if (changes)
                clickText(pane, "Parents and children");
            clickText(pane, "Close");
        });
        menu("Graph of notes…");
        frames(3);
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
        answer([this, wanted, next](const std::shared_ptr<scene::Parent>& pane) {
            const auto scope = lookup<ComboBox<std::string>>(pane, ".combo-box");
            EXPECT_EQ(scope->getSelectionModel()->getSelectedIndex(), wanted);
            scope->getSelectionModel()->select(next);
            clickText(pane, "Close");
        });
        menu("Graph of notes…");
        frames(3);
    };
    look(0, 1);
    EXPECT_EQ(settings.graphScope, 1) << "it is stored";
    look(1, 2);
    look(2, 2);
    EXPECT_EQ(settings.graphScope, 2);
    store().trashNote(note); // now there is nothing to be around
    window->notesChanged();
    frames(3);
    look(0, 0);
    EXPECT_EQ(settings.graphScope, 2) << "the choice waits for the next note";
}

TEST_F(WindowTest, ClaudeAsksForItsKey)
{
    show(add("A", "text"));
    editor()->selectAll();
    aiResult.text = "Text.";
    answerWith("Settings…");
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        field(pane, "sk-ant-…")->setText(" sk-new ");
        clickText(pane, "OK");
    });
    answerWith("Apply");
    key(KeyCode::G, ctrl(true));
    EXPECT_EQ(settings.aiKey, "sk-new");
    ASSERT_EQ(aiRequests.size(), 1u);
    EXPECT_EQ(aiRequests[0].model, "claude-opus-5-6");
    EXPECT_EQ(editor()->getText(), "Text.");
}

TEST_F(WindowTest, ANoteIsExportedAndOpened)
{
    const Id a = add("Parent", "text");
    add("Child", {}, a);
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        EXPECT_NE(find(pane, "The web pages are ready."), nullptr);
        clickText(pane, "Open");
    });
    window->exportTo(a, directory);
    ASSERT_EQ(opened.size(), 1u);
    EXPECT_EQ(opened[0], (directory / "parent" / "index.html").string());
    EXPECT_TRUE(std::filesystem::exists(directory / "parent" / "pages" / "child.html"));
}

TEST_F(WindowTest, TheMenuOfTheTreeMeansTheNoteBelowThePointer)
{
    const Id a = add("A"), b = add("B");
    show(a);
    const auto cells = lookup<Region>(window->root(), ".side-bar");
    click(*find(cells, "B"), MouseButton::SECONDARY);
    EXPECT_EQ(page()->noteId(), a) << "the menu does not open the note";
    EXPECT_EQ(tabs(), (Titles{"A"}));
    const auto menu = [this] { return host.layers().back()->getScene()->getRoot(); };
    clickText(menu(), "Open in a new tab");
    frames(4);
    EXPECT_EQ(tabs(), (Titles{"A", "B"}));
    EXPECT_EQ(page()->noteId(), b);

    show(a);
    click(*find(cells, "B"), MouseButton::SECONDARY);
    clickText(menu(), "Favourite");
    frames(4);
    EXPECT_TRUE(store().info(b)->favorite);
    EXPECT_FALSE(store().info(a)->favorite);
    EXPECT_EQ(page()->noteId(), a);

    click(*find(cells, "A"), MouseButton::SECONDARY);
    clickText(menu(), "Open in a new tab");
    frames(4);
    EXPECT_TRUE(shows("'A' is open in this tab already.")) << "it says why nothing happens";
}

TEST_F(WindowTest, TheLookCanBeDark)
{
    show(add("A", "# one\n\ntext [[A]]"));
    const auto fill = [this](const std::string& text) { return std::dynamic_pointer_cast<Text>(find(lookup<Region>(page(), ".md-view"), text))->getFill(); };
    const auto lightText = fill("text ");
    key(KeyCode::F8);
    EXPECT_TRUE(settings.dark) << "it is kept";
    EXPECT_NE(fill("text "), lightText);
    EXPECT_EQ(fill("one"), scene::paint::Paint(Color::web(Settings::DEFAULT_DARK_HEADING_COLORS[0])));
    restart();
    EXPECT_NE(fill("text "), lightText);
    key(KeyCode::F8);
    EXPECT_EQ(fill("text "), lightText);
}

TEST_F(WindowTest, LinksAreSuggestedWhileTheyAreTyped)
{
    add("std::vector");
    add("std::map");
    show(add("A"));
    editor()->requestFocus();
    type("see [[std");
    frames(3);
    const auto popup = [this] { return host.layers().empty() ? nullptr : lookup<VBox>(host.layers().back()->getScene()->getRoot(), ".completion"); };
    ASSERT_NE(popup(), nullptr);
    EXPECT_NE(find(popup(), "std::map"), nullptr);
    EXPECT_NE(find(popup(), "std::vector"), nullptr);
    type("::ve");
    frames(3);
    ASSERT_NE(popup(), nullptr);
    EXPECT_EQ(find(popup(), "std::map"), nullptr) << "the list follows the typing";
    key(KeyCode::ENTER);
    EXPECT_EQ(editor()->getText(), "see [[std::vector]]");
    type(" and");
    frames(3);
    EXPECT_EQ(editor()->getText(), "see [[std::vector]] and") << "the typing goes on behind the link";
    EXPECT_EQ(popup(), nullptr);

    type(" [[");
    frames(3);
    ASSERT_NE(popup(), nullptr);
    key(KeyCode::ESCAPE);
    type("s");
    frames(3);
    EXPECT_EQ(popup(), nullptr) << "it stays closed for this link";
    key(KeyCode::ENTER);
    EXPECT_EQ(editor()->getText(), "see [[std::vector]] and [[s\n") << "Enter is a new line again";

    type("[[std::");
    frames(3);
    ASSERT_NE(popup(), nullptr);
    click(*find(popup(), "std::map"));
    frames(3);
    EXPECT_EQ(editor()->getText(), "see [[std::vector]] and [[s\n[[std::map]]") << "with the mouse too";
}

TEST_F(WindowTest, LinksLeadToHeadings)
{
    std::string text = "# First\n";
    for (int i = 0; i < 80; ++i)
        text += "\nline\n";
    const Id b = add("Garden", text + "\n## Tomatoes [red]\n\nend");
    const Id a = add("A", "# Mine\n\n");
    show(a);
    editor()->requestFocus();
    editor()->end();
    type("[[Garden#t");
    frames(3);
    const auto popup = [this] { return host.layers().empty() ? nullptr : lookup<VBox>(host.layers().back()->getScene()->getRoot(), ".completion"); };
    ASSERT_NE(popup(), nullptr);
    EXPECT_NE(find(popup(), "Tomatoes red"), nullptr);
    EXPECT_NE(find(popup(), "First"), nullptr) << "it has a t, too";
    type("om");
    frames(3);
    key(KeyCode::ENTER);
    EXPECT_EQ(editor()->getText(), "# Mine\n\n[[Garden#Tomatoes red]]");
    type(" [[#");
    frames(3);
    ASSERT_NE(popup(), nullptr);
    key(KeyCode::ENTER);
    EXPECT_EQ(editor()->getText(), "# Mine\n\n[[Garden#Tomatoes red]] [[#Mine]]");
    wait(600);

    page()->setMode(NotePage::Mode::Split);
    frames(4);
    clickText(page(), "Garden › Tomatoes red");
    frames(6);
    EXPECT_EQ(page()->noteId(), b);
    EXPECT_EQ(editor()->getCaretPosition(), static_cast<int>(store().note(b)->content.find("Tomatoes [red]")));
    EXPECT_GT(editor()->getScrollTop(), 100);

    // One that is not there says so; the note is shown all the same.
    window->followLink(b, "A#Nothing", false);
    frames(6);
    EXPECT_EQ(page()->noteId(), a);
    EXPECT_TRUE(shows("'A' has no heading 'Nothing'."));
    // A note that is still to be made gets its own name only.
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        EXPECT_NE(find(pane, "Create the note 'New one'?"), nullptr);
        clickText(pane, "Create");
    });
    window->followLink(a, "New one#Part", false);
    frames(6);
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
    editor()->requestFocus();
    editor()->end();
    type("[[Note");
    frames(4);
    const auto& scene = *host.layers().back()->getScene();
    const auto popup = lookup<VBox>(scene.getRoot(), ".completion");
    ASSERT_NE(popup, nullptr);
    const auto box = popup->localToScreen(popup->getBoundsInLocal());
    const auto whole = window->root()->localToScreen(window->root()->getBoundsInLocal());
    EXPECT_LE(box.getMaxY(), whole.getMaxY()) << "a part outside would take the keyboard away";
    EXPECT_GE(box.getMinY(), whole.getMinY());
    EXPECT_LE(box.getMaxX(), whole.getMaxX());
}

TEST_F(WindowTest, APictureIsPasted)
{
    const Id a = add("A", "text ");
    show(a);
    editor()->requestFocus();
    editor()->end();
    scene::input::Clipboard::getSystemClipboard().clear();
    pasted.picture = "PNG";
    pasted.pictureExtension = ".png";
    key(KeyCode::V, ctrl());
    ASSERT_EQ(store().attachments(a).size(), 1u);
    const std::string name = store().attachments(a)[0].fileName;
    EXPECT_EQ(editor()->getText(), "text ![[" + name + "]]");
    EXPECT_TRUE(name.ends_with(".png"));

    scene::input::Clipboard::getSystemClipboard().setContent(scene::input::ClipboardContent().putString("words"));
    key(KeyCode::V, ctrl());
    EXPECT_EQ(editor()->getText(), "text ![[" + name + "]]words") << "text comes first";
    store().setProtected(a, true, false);
    window->notesChanged();
    frames(3);
    scene::input::Clipboard::getSystemClipboard().clear();
    key(KeyCode::V, ctrl());
    EXPECT_EQ(store().attachments(a).size(), 1u);
}

TEST_F(WindowTest, TheNoteOfTodayIsOneKeyAway)
{
    key(KeyCode::D, ctrl(true));
    frames(5);
    const Id day = page()->noteId();
    EXPECT_EQ(title()->getText().size(), 10u);
    type("written at once");
    show(add("A"));
    key(KeyCode::D, ctrl(true));
    frames(5);
    EXPECT_EQ(page()->noteId(), day);
    EXPECT_EQ(editor()->getText(), "written at once");
}

TEST_F(WindowTest, ANoteIsMadeOfATemplate)
{
    answerWith("OK"); // it tells what a template is
    key(KeyCode::U, ctrl(true));
    frames(3);
    const Id model = add("Meeting", "# {{title}}\n\nAgenda: {{cursor}}\n");
    store().addTag(model, "template");
    answerWith("Next");
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        type("Team");
        clickText(pane, "OK");
    });
    key(KeyCode::U, ctrl(true));
    frames(5);
    EXPECT_EQ(title()->getText(), "Team");
    type("budget");
    EXPECT_EQ(editor()->getText(), "# Team\n\nAgenda: budget\n");
}

TEST_F(WindowTest, ANoteIsDuplicated)
{
    const Id id = add("Soup", "water");
    store().addTag(id, "hot");
    show(id);
    editor()->appendText(" and salt"); // not saved yet
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        frames(2);
        EXPECT_EQ(field(pane, "Title")->getText(), "Soup (copy)");
        type("Stew"); // in place of it
        key(KeyCode::ENTER);
    });
    Modifiers shift;
    shift.shift = true;
    key(KeyCode::F2, shift);
    frames(5);
    EXPECT_EQ(title()->getText(), "Stew");
    EXPECT_EQ(editor()->getText(), "water and salt");
    const Id copy = store().quickFind("Stew").front().id;
    EXPECT_TRUE(store().tags(copy).empty());
    // The two are separate from now on.
    editor()->appendText(" and leek");
    window->saveAll();
    EXPECT_EQ(store().note(id)->content, "water and salt");
    EXPECT_EQ(store().note(copy)->content, "water and salt and leek");

    show(id);
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        clickText(pane, "Also its tags, properties and sources");
        clickText(pane, "Duplicate");
    });
    menu("Duplicate…");
    frames(5);
    EXPECT_EQ(title()->getText(), "Soup (copy)");
    EXPECT_EQ(store().tags(store().quickFind("Soup (copy)").front().id), (std::vector<std::string>{"hot"}));
    show(id);
    const int before = store().noteCount();
    answerWith("Cancel");
    menu("Duplicate…");
    frames(3);
    EXPECT_EQ(store().noteCount(), before);
}

TEST_F(WindowTest, LettersGrowAndShrink)
{
    show(add("A", "text"));
    const auto size = [this] { return std::dynamic_pointer_cast<Text>(find(lookup<Region>(page(), ".md-view"), "text"))->getFont().getSize(); };
    key(KeyCode::EQUALS, ctrl());
    key(KeyCode::ADD, ctrl());
    EXPECT_EQ(size(), 16);
    EXPECT_EQ(editor()->getFont().getSize(), 15);
    EXPECT_EQ(settings.previewFontSize, 16) << "it is kept";
    key(KeyCode::MINUS, ctrl());
    EXPECT_EQ(size(), 15);
    host.mouseMoved(center(*editor()));
    host.scrolled(center(*editor()), 0, 40, ctrl());
    frames(3);
    EXPECT_EQ(editor()->getFont().getSize(), 15);
    EXPECT_EQ(size(), 15) << "the wheel changes what is below the pointer";
}

TEST_F(WindowTest, FoldersAreChosenAndMade)
{
    std::filesystem::create_directories(directory / "start" / "inner");
    std::ofstream(directory / "start" / "file.txt") << "x";
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        EXPECT_NE(find(pane, "▸ inner"), nullptr);
        EXPECT_EQ(find(pane, "    file.txt"), nullptr) << "only folders";
        answer([this](const std::shared_ptr<scene::Parent>& question) {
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

    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        EXPECT_TRUE(find(pane, "Choose")->isDisabled());
        clickText(pane, "    file.txt");
        clickText(pane, "Choose");
    });
    EXPECT_EQ(dialogs::chooseFiles(*window, "Which?", directory / "start").size(), 1u);
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        const auto place = std::dynamic_pointer_cast<TextField>(pane->lookup(".text-field"));
        place->requestFocus();
        place->setText("/no/such/folder");
        key(KeyCode::ENTER);
        EXPECT_NE(textsIn(pane).find("folder' cannot be opened: "), std::string::npos) << "said here, not in a window of its own; why is said in the words of the system";
        clickText(pane, "Cancel");
    });
    EXPECT_FALSE(dialogs::chooseFolder(*window, "Where?", directory / "start").has_value());
}

TEST_F(WindowTest, TheWholeInterfaceGrows)
{
    show(add("A", "text"));
    const auto height = [this] { return std::dynamic_pointer_cast<Region>(find(page(), "Details"))->getHeight(); };
    const double before = height();
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        lookup<Spinner<int>>(pane, ".spinner")->getValueFactory()->setValue(200); // the first one
        clickText(pane, "OK");
    });
    key(KeyCode::COMMA, ctrl());
    frames(3);
    EXPECT_EQ(settings.scale, 200);
    EXPECT_NEAR(height(), 2 * before, 4);
    EXPECT_EQ(std::dynamic_pointer_cast<Text>(find(lookup<Region>(page(), ".md-view"), "text"))->getFont().getSize(), 28);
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
    frames(6);
    const auto preview = std::dynamic_pointer_cast<ScrollPane>(lookup<Region>(page(), ".preview-scroll"));
    ASSERT_NE(preview, nullptr);
    EXPECT_EQ(preview->getVvalue(), 0);
    const auto partInPreview = [&](const std::string& part) { return find(preview, part)->localToScene(geometry::Point2D(0, 0)).getY() - preview->localToScene(geometry::Point2D(0, 0)).getY(); };
    const auto partInSource = [&](const std::string& part) {
        const auto skin = std::dynamic_pointer_cast<scene::control::skin::TextAreaSkin>(editor()->getSkin());
        return skin->getCharacterBounds(static_cast<int>(text.find(part + "\n"))).getMinY();
    };
    const auto wheel = [this](Node& over, double by) {
        host.mouseMoved(center(over));
        host.scrolled(center(over), 0, by);
        frames(6);
    };

    for (int i = 0; i < 200 && partInSource("Part 15") > 150; ++i)
        wheel(*editor(), -40);
    EXPECT_GT(preview->getVvalue(), 0.1);
    EXPECT_NEAR(partInPreview("Part 15"), partInSource("Part 15"), 40) << "the same part is seen on both sides";
    wheel(*editor(), -100000);
    EXPECT_NEAR(preview->getVvalue(), 1, 0.001) << "both reach the end";
    wheel(*editor(), 100000);
    EXPECT_NEAR(preview->getVvalue(), 0, 0.001);

    wheel(*preview, -100000);
    const double end = editor()->getScrollTop();
    EXPECT_GT(end, 500) << "the preview leads the source too";
    wheel(*preview, 300);
    EXPECT_LT(editor()->getScrollTop(), end);
    const double place = preview->getVvalue();
    frames(10);
    EXPECT_EQ(preview->getVvalue(), place) << "and nothing moves by itself";
    wheel(*preview, 100000);
    EXPECT_NEAR(editor()->getScrollTop(), 0, 0.5);
}

TEST_F(WindowTest, ANoteIsExportedAsMarkdown)
{
    const Id a = add("Parent", "to [[Child]] and [[Nobody]]");
    add("Child", {}, a);
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        EXPECT_NE(find(pane, "The markdown files are ready."), nullptr);
        clickText(pane, "Open");
    });
    window->exportTo(a, directory, false);
    EXPECT_EQ(opened, (std::vector<std::string>{(directory / "Parent").string()}));
    EXPECT_TRUE(std::filesystem::exists(directory / "Parent" / "Child.md"));
}

TEST_F(WindowTest, MenusFollowTheLook)
{
    show(add("A"));
    const auto sheets = [this] {
        clickText(window->root(), "Note");
        frames(3);
        const auto found = host.layers().back()->getScene()->getStylesheets().asVector();
        key(KeyCode::ESCAPE);
        key(KeyCode::ESCAPE);
        frames(3);
        return found;
    };
    const auto light = sheets();
    ASSERT_EQ(light, (std::vector<std::string>{stylesheet(settings)}));
    key(KeyCode::F8);
    EXPECT_EQ(sheets(), (std::vector<std::string>{stylesheet(settings)}));
    key(KeyCode::F8);
    EXPECT_EQ(sheets(), light) << "nothing of the dark look is left";
}

TEST_F(WindowTest, HeadingsLeadToTheirPlaces)
{
    std::string text;
    for (int i = 0; i < 30; ++i)
        text += "## Part " + std::to_string(i) + "\n\nWords.\n\nMore words.\n\n";
    show(add("A", text));
    page()->setMode(NotePage::Mode::Split);
    frames(6);
    const auto details = lookup<Region>(page(), ".contents-scroll");
    ASSERT_NE(details, nullptr);
    const auto preview = std::dynamic_pointer_cast<ScrollPane>(lookup<Region>(page(), ".preview-scroll"));
    const auto top = [&](Node& node) { return node.localToScene(geometry::Point2D(0, 0)).getY() - preview->localToScene(geometry::Point2D(0, 0)).getY(); };
    clickText(details, "Part 4");
    frames(6);
    EXPECT_EQ(editor()->getCaretPosition(), static_cast<int>(text.find("Part 4")));
    EXPECT_GT(editor()->getScrollTop(), 0);
    EXPECT_NEAR(top(*find(preview, "Part 4")), 10, 25) << "in the preview too";

    page()->setMode(NotePage::Mode::Preview);
    frames(6);
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        type("part 17");
        frames(2);
        clickText(pane, "Go");
    });
    key(KeyCode::O, ctrl(true));
    frames(6);
    EXPECT_NEAR(top(*find(preview, "Part 17")), 10, 25);

    page()->setMode(NotePage::Mode::Edit);
    editor()->setText("# New\n");
    for (int i = 0; i < 40 && find(details, "New") == nullptr; ++i)
        frames(1);
    EXPECT_NE(find(details, "New"), nullptr) << "the list follows the text";
    EXPECT_EQ(find(details, "Part 4"), nullptr);
}

TEST_F(WindowTest, TasksAreWrittenAndTickedOff)
{
    const Id note = add("Garden");
    show(note);
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        type("Water the plants");
        lookup<DatePicker>(pane, ".date-picker")->getEditor()->setText("2020-01-01");
        const auto repeat = lookup<ComboBox<std::string>>(pane, ".combo-box");
        repeat->getSelectionModel()->select(1); // 30 days
        clickText(pane, "ASAP: as soon as possible");
        clickText(pane, "Create");
    });
    press(page(), "+ Task");
    frames(4);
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
    EXPECT_EQ(notified.size(), stage->isFocused() ? 0u : 1u);
    EXPECT_EQ(sounds, 1) << "it is heard once";
    EXPECT_NE(find(page(), "Water the plants"), nullptr) << "at its note";

    key(KeyCode::F9);
    const auto panel = lookup<Region>(window->root(), ".tasks-panel");
    ASSERT_NE(find(panel, "Water the plants"), nullptr);
    EXPECT_NE(find(panel, "Overdue (1)"), nullptr);
    click(*lookup<CheckBox>(panel, ".check-box"));
    frames(4);
    EXPECT_GE(tasks.all(true)[0].deadline, today()) << "it comes again";
    EXPECT_FALSE(shows("1 task overdue"));
    EXPECT_NE(find(panel, "Water the plants"), nullptr);
}

TEST_F(WindowTest, ATaskNeedsNoNoteAndARightDate)
{
    show(add("A"));
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        EXPECT_TRUE(find(pane, "Create")->isDisabled()) << "without a title";
        type("Think");
        lookup<DatePicker>(pane, ".date-picker")->getEditor()->setText("someday");
        clickText(pane, "Create");
        EXPECT_NE(find(pane, "The deadline is not a date. Choose one from the calendar."), nullptr);
        lookup<DatePicker>(pane, ".date-picker")->getEditor()->setText("");
        clickText(pane, "Create");
    });
    key(KeyCode::F9, ctrl());
    frames(4);
    Tasks tasks(store());
    ASSERT_EQ(tasks.all(false).size(), 1u);
    EXPECT_FALSE(tasks.all(false)[0].noteId.has_value());
    EXPECT_EQ(tasks.all(false)[0].deadline, "");
    const Id id = tasks.all(false)[0].id;
    answerWith("Delete");
    window->command(Host::Command::DeleteTask, id);
    frames(4);
    EXPECT_TRUE(tasks.all(true).empty());
}

TEST_F(WindowTest, RemindersStayUntilTheyAreSettled)
{
    const Id a = add("A"), b = add("B");
    show(a);
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        type("look again");
        clickText(pane, "Remind me");
    });
    key(KeyCode::Y, ctrl(true));
    frames(4);
    Tasks tasks(store());
    ASSERT_EQ(tasks.remindersOf(a).size(), 1u);
    const Reminder made = tasks.remindersOf(a)[0];
    EXPECT_EQ(made.days, 7);
    const auto bar = lookup<Region>(window->root(), ".reminder-bar");
    EXPECT_FALSE(bar->isVisible());
    const auto list = lookup<Region>(window->root(), ".tasks-panel");
    key(KeyCode::F9);
    EXPECT_NE(find(list, "Reminders (1)"), nullptr) << "also before its time has come";
    EXPECT_NE(find(list, "A"), nullptr);

    show(b);
    tasks.snooze(made.id, nowMillis() - 1); // the week is over
    window->checkDue();
    frames(3);
    ASSERT_TRUE(bar->isVisible());
    EXPECT_NE(find(bar, "look again"), nullptr);
    EXPECT_EQ(sounds, 1);
    restart();
    const auto again = lookup<Region>(window->root(), ".reminder-bar");
    EXPECT_TRUE(again->isVisible()) << "also after a new start";
    clickText(again, "A");
    frames(3);
    EXPECT_EQ(page()->noteId(), a);

    clickText(again, "Later");
    frames(3);
    clickText(host.layers().back()->getScene()->getRoot(), "In 3 days");
    frames(4);
    EXPECT_FALSE(again->isVisible());
    Tasks later(store());
    EXPECT_NEAR(static_cast<double>(later.remindersOf(a)[0].dueAt - nowMillis()), 3 * 86'400'000.0, 60'000);
    later.snooze(made.id, nowMillis() - 1);
    window->checkDue();
    frames(3);
    clickText(again, "Done");
    frames(4);
    EXPECT_FALSE(again->isVisible());
    EXPECT_TRUE(later.remindersOf(a).empty());
    EXPECT_EQ(find(lookup<Region>(window->root(), ".tasks-panel"), "Reminders (1)"), nullptr);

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
    editor()->setText("just written");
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
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        EXPECT_NE(find(pane, "The database is backed up."), nullptr);
        clickText(pane, "OK");
    });
    menu("Back up the database");
    frames(4);
    ASSERT_EQ(copies().size(), 1u);
    const std::string name = copies()[0].filename().string(), form = "tree-md-dddd-dd-dd-dddd.sqlite3";
    ASSERT_EQ(name.size(), form.size()) << name;
    for (std::size_t i = std::string("tree-md-").size(); i < form.size(); ++i)
        EXPECT_TRUE(form[i] == 'd' ? name[i] >= '0' && name[i] <= '9' : name[i] == form[i] || i > form.find('.')) << name;
    EXPECT_EQ(Store(copies()[0]).note(note)->content, "just written");
    // A second one in the same minute does not replace the first.
    answerWith("OK");
    menu("Back up the database");
    frames(4);
    EXPECT_EQ(copies().size(), 2u);

    if (mayWriteEverywhere())
        return;
    std::filesystem::permissions(folder, std::filesystem::perms::owner_write, std::filesystem::perm_options::remove);
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        EXPECT_NE(find(pane, "The database could not be backed up."), nullptr);
        clickText(pane, "OK");
    });
    menu("Back up the database");
    frames(4);
    std::filesystem::permissions(folder, std::filesystem::perms::owner_write, std::filesystem::perm_options::add);
    EXPECT_EQ(copies().size(), 2u);
}

TEST_F(WindowTest, TheWholeVaultIsBackedUpAndRestored)
{
    const Id note = add("Diary", "before");
    (void)window->vault().attachData(note, "plan.txt", "the plan");
    show(note);
    editor()->setText("just written");
    std::filesystem::create_directories(directory / "disk");
    answerWithPath(directory / "disk", "Select this folder");
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        EXPECT_NE(find(pane, "The whole vault is backed up."), nullptr);
        clickText(pane, "OK");
    });
    menu("Back up the whole vault…");
    frames(4);
    const std::vector<std::filesystem::directory_entry> files{std::filesystem::directory_iterator(directory / "disk"), {}};
    ASSERT_EQ(files.size(), 1u);
    EXPECT_EQ(whyNoFullBackup(files[0]), "");

    answerWithPath(files[0]);
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        fieldWith(pane, AppConfig::defaultVaultDirectory().parent_path().string())->setText((directory / "vault").parent_path().string());
        const auto name = field(pane, "Name");
        name->setText("vault");
        clickText(pane, "Restore");
        EXPECT_NE(find(pane, "There is a vault of this name already."), nullptr);
        name->setText("restored");
        clickText(pane, "Restore");
    });
    answerWith("Open it");
    menu("Restore a full backup…");
    frames(4);
    ASSERT_EQ(switched, std::vector{directory / "restored"});
    Vault restored(directory / "restored");
    EXPECT_EQ(restored.store().note(note)->content, "just written");
    EXPECT_TRUE(restored.attachmentFile(note, "plan.txt"));

    // Another file is refused before a place is asked for.
    std::ofstream(directory / "disk" / "x.zip") << "no archive";
    answerWithPath(directory / "disk" / "x.zip");
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        EXPECT_NE(find(pane, "The backup could not be restored."), nullptr);
        clickText(pane, "OK");
    });
    menu("Restore a full backup…");
    frames(4);
}

TEST_F(WindowTest, LongWorkShowsHowFarItIsAndCanBeCancelled)
{
    dialogs::workPatience = std::chrono::milliseconds(0);
    std::atomic<bool> go = false;
    answer([&](const std::shared_ptr<scene::Parent>& pane) {
        EXPECT_NE(find(pane, "Something long"), nullptr);
        go = true;
        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(20);
        while (find(pane, "1 kB of 4 kB") == nullptr && std::chrono::steady_clock::now() < end)
            frame();
        EXPECT_NE(find(pane, "1 kB of 4 kB"), nullptr);
        clickText(pane, "Cancel");
    });
    EXPECT_FALSE(dialogs::work(*stage, "Something long", [&go](const WorkProgress& progress, const std::atomic<bool>& cancelled) {
        while (!cancelled)
        {
            if (go)
                progress(1024, 4096);
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return false;
    }));
    dialogs::workPatience = std::chrono::minutes(1);
    EXPECT_TRUE(dialogs::work(*stage, "Short", [](const WorkProgress&, const std::atomic<bool>&) { return true; }));
    EXPECT_THROW(dialogs::work(*stage, "Broken", [](const WorkProgress&, const std::atomic<bool>&) -> bool { throw std::runtime_error("no"); }), std::runtime_error);
}

TEST_F(WindowTest, TheMenusSayWhetherTheyProtectOrUnprotect)
{
    const Id a = add("A"), b = add("B");
    show(a);
    std::shared_ptr<Menu> noteMenu;
    for (const auto& each : lookup<MenuBar>(window->root(), ".menu-bar")->getMenus())
        if (each->getText() == "_Note" || each->getText() == "Note")
            noteMenu = each;
    ASSERT_NE(noteMenu, nullptr);
    const auto has = [](const auto& items, const std::string& text) { return std::ranges::any_of(items, [&text](const auto& item) { return item->getText() == text; }); };
    const auto offers = [&](const std::string& text) {
        noteMenu->show();
        frames(2);
        const bool result = has(noteMenu->getItems(), text);
        noteMenu->hide();
        frames(2);
        return result;
    };
    EXPECT_TRUE(offers("Protect"));
    menu("Protect");
    frames(3);
    EXPECT_TRUE(store().info(a)->isProtected);
    EXPECT_TRUE(offers("Unprotect"));
    EXPECT_FALSE(offers("Protect"));

    // The menu of the tree is for the note below the pointer, not for the open one.
    const auto cells = lookup<Region>(window->root(), ".side-bar");
    click(*find(cells, "B"), MouseButton::SECONDARY);
    chooseFromMenu("Protect");
    frames(3);
    EXPECT_TRUE(store().info(b)->isProtected);
    click(*find(cells, "A"), MouseButton::SECONDARY);
    chooseFromMenu("Unprotect");
    frames(3);
    EXPECT_FALSE(store().info(a)->isProtected);
    EXPECT_TRUE(offers("Protect"));
}

TEST_F(WindowTest, ASearchCanBeKept)
{
    store().setProperty(add("Carrots", "roots"), "status", "done");
    add("Beans", "green");
    window->searchFor("status:done");
    frames(3);
    const auto root = window->root();
    EXPECT_TRUE(shows("1 note"));
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        lookup<TextField>(pane, ".text-field")->setText("Finished");
        clickText(pane, "OK");
    });
    press(root, "Keep…");
    frames(3);
    ASSERT_EQ(store().savedSearches().size(), 1u);
    window->searchFor("");
    frames(3);
    clickText(root, "Finished");
    frames(3);
    EXPECT_EQ(field(root, "Search all notes")->getText(), "status:done");
    EXPECT_TRUE(shows("1 note"));
}

TEST_F(WindowTest, ASearchIsPutTogetherFromConditions)
{
    const Id carrots = add("Carrots", "roots"), beans = add("Beans", "green roots");
    store().addTag(carrots, "garden");
    store().addTag(beans, "garden");
    store().setProperty(carrots, "status", "done");
    const auto root = window->root();
    const auto boxWith = [](const NodePtr& in, const std::string& item, const std::string& value) {
        const std::function<std::shared_ptr<ComboBox<std::string>>(const NodePtr&)> search = [&](const NodePtr& node) -> std::shared_ptr<ComboBox<std::string>> {
            if (const auto box = std::dynamic_pointer_cast<ComboBox<std::string>>(node); box && box->getValue() == value && std::ranges::any_of(box->getItems().asVector(), [&](const auto& each) { return each == item; }))
                return box;
            for (const auto& child : node->childNodes())
                if (auto found = search(child))
                    return found;
            return nullptr;
        };
        return search(in);
    };
    answer([&](const std::shared_ptr<scene::Parent>& pane) {
        const auto text = field(pane, "Conditions as text");
        press(pane, "+ Condition");
        frames(3);
        const auto tag = boxWith(pane, "garden", "");
        ASSERT_NE(tag, nullptr);
        tag->getEditor()->setText("garden");
        EXPECT_EQ(text->getText(), "tag:garden");
        // Another kind: the property has its values to choose from.
        press(pane, "+ Condition");
        frames(3);
        const std::function<int(const NodePtr&)> kindsIn = [&](const NodePtr& node) {
            const auto box = std::dynamic_pointer_cast<ComboBox<std::string>>(node);
            int count = box && box->getValue() == "Tag" ? 1 : 0;
            for (const auto& child : node->childNodes())
                count += kindsIn(child);
            return count;
        };
        EXPECT_EQ(kindsIn(pane), 2);
        text->setText("tag:garden -status:done roots");
        wait(300);
        EXPECT_NE(find(pane, "1 note fits."), nullptr) << textsIn(pane);
        const auto way = boxWith(pane, "is there", "is");
        ASSERT_NE(way, nullptr);
        way->getSelectionModel()->select(2);
        frames(3);
        EXPECT_EQ(text->getText(), "roots tag:garden -status:*");
        press(pane, "+ Or");
        frames(3);
        const auto other = boxWith(pane, "garden", "");
        ASSERT_NE(other, nullptr);
        other->getEditor()->setText("two words");
        EXPECT_EQ(text->getText(), "roots tag:garden -status:* OR tag:\"two words\"");
        EXPECT_EQ(field(pane, "A name, to keep this search")->getText(), "");
        field(pane, "A name, to keep this search")->setText("Open");
        press(pane, "Search");
    });
    Modifiers shift;
    shift.shift = true;
    key(KeyCode::F3, shift);
    frames(5);
    EXPECT_EQ(field(root, "Search all notes")->getText(), "roots tag:garden -status:* OR tag:\"two words\"");
    EXPECT_TRUE(shows("1 note"));
    ASSERT_EQ(store().savedSearches().size(), 1u);
    EXPECT_EQ(store().savedSearches()[0].name, "Open");

    // The kept one is changed, and gets another name.
    window->searchFor("");
    frames(3);
    answer([&](const std::shared_ptr<scene::Parent>& pane) {
        EXPECT_NE(boxWith(pane, "Tag", "Words"), nullptr);
        field(pane, "Conditions as text")->setText("tag:garden");
        field(pane, "A name, to keep this search")->setText("Garden");
        press(pane, "Search");
    });
    press(root, "✎");
    frames(5);
    ASSERT_EQ(store().savedSearches().size(), 1u);
    EXPECT_EQ(store().savedSearches()[0].name, "Garden");
    EXPECT_EQ(store().savedSearches()[0].query, "tag:garden");
    EXPECT_TRUE(shows("2 notes"));
}

TEST_F(WindowTest, ATextIsReplacedInTheChosenNotes)
{
    const Id a = add("A", "one colour"), b = add("B", "two colours"), c = add("C", "nothing");
    show(a);
    editor()->appendText(", another colour"); // not saved yet
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        field(pane, "Text to find")->setText("colour");
        field(pane, "Text to put in its place; empty removes it")->setText("color");
        wait(400);
        EXPECT_NE(find(pane, "3 places in 2 notes. 3 places in 2 notes will change."), nullptr);
        EXPECT_NE(find(pane, "two colors"), nullptr);
        clickText(pane, "B  (1)"); // not this one
        clickText(pane, "Replace");
    });
    key(KeyCode::R, ctrl());
    frames(5);
    EXPECT_EQ(store().note(a)->content, "one color, another color");
    EXPECT_EQ(editor()->getText(), "one color, another color");
    EXPECT_EQ(store().note(b)->content, "two colours");
    EXPECT_EQ(store().note(c)->content, "nothing");
}

TEST_F(WindowTest, LinksToNowhereAreListed)
{
    const Id a = add("A", "see [[nobody]]");
    add("B");
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        EXPECT_NE(find(pane, "→  nobody"), nullptr);
        clickText(pane, "A");
    });
    menu("Check links and attachments…");
    frames(5);
    EXPECT_EQ(page()->noteId(), a);
}

TEST_F(WindowTest, TabGoesThroughATable)
{
    const Id id = add("Table", "| a | b |\n|---|---|\n| 1 | 2 |");
    show(id);
    editor()->requestFocus();
    editor()->positionCaret(2);
    key(KeyCode::TAB);
    EXPECT_EQ(editor()->getText(), "| a   | b   |\n| --- | --- |\n| 1   | 2   |");
    EXPECT_EQ(editor()->getSelectedText(), "b");
    key(KeyCode::TAB);
    key(KeyCode::TAB);
    key(KeyCode::TAB);
    EXPECT_EQ(std::ranges::count(editor()->getText(), '\n'), 3) << "a new row";
    menu("Delete the row");
    menu("Column to the right");
    EXPECT_EQ(editor()->getText(), "| a   |     | b   |\n| --- | --- | --- |\n| 1   |     | 2   |");
    editor()->undo();
    EXPECT_EQ(editor()->getText(), "| a   | b   |\n| --- | --- |\n| 1   | 2   |");
}

TEST_F(WindowTest, WrongWordsAreUnderlinedAndCorrected)
{
    const Id id = add("Words", "A beatiful kočka and `beatifull` Tremd.");
    show(id);
    editor()->positionCaret(0);
    frames(4);
    const auto count = [&] {
        int moves = 0;
        for (const auto& element : lookup<scene::shape::Path>(page(), ".spell-lines")->getElements())
            moves += std::dynamic_pointer_cast<scene::shape::MoveTo>(element) != nullptr;
        return moves;
    };
    EXPECT_EQ(count(), 2);
    menu("Next spelling mistake");
    frames(4);
    EXPECT_EQ(editor()->getSelectedText(), "beatiful");
    chooseFromMenu("beautiful");
    EXPECT_EQ(editor()->getText(), "A beautiful kočka and `beatifull` Tremd.");
    frames(3);
    EXPECT_EQ(count(), 1);
    menu("Next spelling mistake");
    frames(4);
    chooseFromMenu("Add 'Tremd' to the dictionary");
    frames(3);
    EXPECT_EQ(count(), 0);
    EXPECT_TRUE(std::filesystem::exists(directory / "words.txt"));
}

TEST_F(WindowTest, NoTwoMenuItemsHaveTheSameKeys)
{
    std::map<std::string, std::string> seen;
    const std::function<void(const collections::ObservableList<MenuItemPtr>&)> look = [&](const auto& items) {
        for (const auto& item : items)
        {
            const std::string keys = item->getAccelerator().getDisplayText();
            if (!keys.empty())
            {
                EXPECT_TRUE(seen.emplace(keys, item->getText()).second) << keys << ": '" << item->getText() << "' and '" << seen[keys] << "'";
            }
            if (const auto sub = std::dynamic_pointer_cast<Menu>(item))
                look(sub->getItems());
        }
    };
    for (const auto& each : lookup<MenuBar>(window->root(), ".menu-bar")->getMenus())
        look(each->getItems());
    EXPECT_GT(seen.size(), 40u);
}

TEST_F(WindowTest, TheCalendarLeadsToTheNoteOfADay)
{
    Task task;
    task.treeId = store().trees().front().id;
    task.title = "Pay";
    task.deadline = today();
    Tasks(store()).save(task);
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        EXPECT_NE(find(pane, "• Pay"), nullptr);
        const auto sheet = lookup<GridPane>(pane, ".calendar")->getParent();
        sheet->requestFocus();
        key(KeyCode::PAGE_DOWN);
        frames(3);
        key(KeyCode::PAGE_UP);
        frames(3);
        key(KeyCode::ENTER);
    });
    menu("Calendar…");
    frames(5);
    ASSERT_NE(page(), nullptr);
    EXPECT_EQ(page()->title(), today());
}

TEST_F(WindowTest, IdeasGoToTheInboxFromInsideAndOutside)
{
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        lookup<TextArea>(pane, ".text-area")->setText("An idea\nand more");
        clickText(pane, "Keep");
    });
    menu("Quick note for the Inbox…");
    frames(5);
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
    editor()->appendText(" well"); // not saved yet
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        const auto first = field(pane, "Password"), again = field(pane, "The same again");
        first->setText("correct horse");
        again->setText("correct cow");
        clickText(pane, "Encrypt");
        frames(2);
        EXPECT_NE(find(pane, "The two passwords are not the same."), nullptr);
        again->setText("correct horse");
        clickText(pane, "Encrypt");
    });
    // By the key, while a text area with selected text has the focus: it would cut the text.
    editor()->requestFocus();
    editor()->selectAll();
    key(KeyCode::X, ctrl(true));
    frames(5);
    EXPECT_TRUE(shows("🔑 Diary")) << "the tree shows it";
    EXPECT_TRUE(store().info(id)->isEncrypted);
    EXPECT_EQ(editor()->getText(), "the wombat sleeps well");
    editor()->appendText(" tonight");
    window->command(Host::Command::Lock);
    frames(5);
    EXPECT_EQ(find(page(), "the wombat sleeps well tonight"), nullptr);
    EXPECT_NE(find(page(), "The text of this note is encrypted."), nullptr);
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        field(pane, "Password")->setText("wrong");
        clickText(pane, "Unlock");
        frames(2);
        EXPECT_NE(find(pane, "This is not the password."), nullptr);
        field(pane, "Password")->setText("correct horse");
        clickText(pane, "Unlock");
    });
    press(page(), "Unlock…");
    frames(5);
    EXPECT_EQ(editor()->getText(), "the wombat sleeps well tonight");
    editor()->undo();
    EXPECT_EQ(editor()->getText(), "the wombat sleeps well tonight") << "nothing of the time before is kept";
    answer([this](const std::shared_ptr<scene::Parent>& pane) { clickText(pane, "Store readable"); });
    menu("Encrypted");
    frames(5);
    EXPECT_FALSE(store().info(id)->isEncrypted);
}

TEST_F(WindowTest, AnotherVaultIsChosenFromTheList)
{
    answerWith("Cancel");
    menu("Open another vault…");
    frames(4);
    EXPECT_TRUE(switched.empty());
    answer([this](const std::shared_ptr<scene::Parent>& pane) { clickText(pane, "Open"); });
    menu("Open another vault…");
    frames(4);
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
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        answer([this](const std::shared_ptr<scene::Parent>& next) {
            field(next, "The new password")->setText("battery staple");
            field(next, "The new one again")->setText("battery staple");
            clickText(next, "Leave them encrypted");
        });
        clickText(pane, "Forgotten…");
    });
    press(page(), "Unlock…");
    frames(5);
    EXPECT_TRUE(store().isUnlocked());
    EXPECT_NE(find(page(), "The text of this note is encrypted with an earlier password."), nullptr);
    // It comes back to mind.
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        field(pane, "The earlier password")->setText("nonsense");
        clickText(pane, "Unlock");
        frames(2);
        EXPECT_NE(find(pane, "This password opens none of these notes."), nullptr);
        field(pane, "The earlier password")->setText("correct horse");
        clickText(pane, "Unlock");
    });
    press(page(), "Unlock…");
    frames(5);
    EXPECT_EQ(editor()->getText(), "the wombat sleeps");
}

TEST_F(WindowTest, TheMenuGetsItsKeysBeforeTheText)
{
    show(add("Text", "one two"));
    editor()->requestFocus();
    editor()->selectRange(0, 3);
    bool shown = false;
    answer([&](const std::shared_ptr<scene::Parent>& pane) {
        shown = true;
        clickText(pane, "Close");
    });
    key(KeyCode::C, ctrl(true));
    frames(5);
    EXPECT_TRUE(shown) << "the calendar";
    EXPECT_EQ(editor()->getSelectedText(), "one");
    key(KeyCode::X, ctrl());
    EXPECT_EQ(editor()->getText(), " two") << "the usual keys stay as they are";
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
    const auto output = [this] { return lookup<TextArea>(page(), ".run-output"); };
    // The program takes real time.
    const auto wait = [&](const std::function<bool()>& come) {
        for (int i = 0; i < 1500 && !come(); ++i)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(4));
            frames(3);
        }
        EXPECT_TRUE(come()) << output()->getText();
    };
    const auto writes = [&](const std::string& wanted) { wait([&] { return output()->getText().find(wanted) != std::string::npos; }); };
    EXPECT_FALSE(shows("Run"));
    host.mouseMoved(center(*lookup<scene::Parent>(page(), ".md-code-block")));
    frames(2);
    press(page(), "Run");
    writes("Name?");
    EXPECT_TRUE(shows("Running…"));
    type("Ada"); // the field for the input has the focus
    key(KeyCode::ENTER);
    writes("Hello Ada.");
    wait([&] { return !shows("Running…"); });

    // By the key, and stopped.
    editor()->requestFocus();
    editor()->positionCaret(static_cast<int>(text.find("name")));
    key(KeyCode::F5);
    EXPECT_EQ(output()->getText().find("Hello"), std::string::npos) << "the terminal begins anew";
    writes("Name?");
    press(page(), "Stop");
    wait([&] { return shows("Stopped"); });
    press(page(), "Close");
    EXPECT_FALSE(output()->getParent()->isVisible());
}

TEST_F(WindowTest, AClickInTheGraphOpensTheNote)
{
    const Id other = add("Other", "nothing");
    const Id id = add("Alone here", "[[Other]]");
    show(id);
    // Two points; which is which is not known, so if the first is the note that is shown, the last is the other one.
    const auto choose = [&](bool last) {
        answer([this, last](const std::shared_ptr<scene::Parent>& pane) {
            lookup<ComboBox<std::string>>(pane, ".combo-box")->getSelectionModel()->select(2); // around this note
            frames(2);
            EXPECT_NE(find(pane, "2 notes, 1 link"), nullptr);
            for (int i = 0; i < 300; ++i)
                frame(); // until they rest
            const auto view = lookup<Pane>(pane, ".graph");
            const auto bounds = view->localToScene(view->getBoundsInLocal());
            std::vector<geometry::Point2D> points;
            for (double x = bounds.getMinX() + 3; x < bounds.getMaxX(); x += 6)
                for (double y = bounds.getMinY() + 3; y < bounds.getMaxY(); y += 6)
                    if (host.mouseMoved({x, y}); view->getCursor() == scene::Cursor::HAND)
                        points.push_back({x, y});
            ASSERT_FALSE(points.empty());
            click(last ? points.back() : points.front());
        });
        menu("Graph of notes…");
        frames(5);
    };
    choose(false);
    if (window->currentPage()->noteId() == id)
        choose(true);
    EXPECT_EQ(window->currentPage()->noteId(), other);
}

TEST_F(WindowTest, TheRootInTheGraphIsNoNote)
{
    show(add("Only one"));
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        lookup<ComboBox<std::string>>(pane, ".combo-box")->getSelectionModel()->select(2); // around this note
        clickText(pane, "Parents and children");
        EXPECT_NE(find(pane, "1 note, 0 links"), nullptr) << "Root is not counted";
        for (int i = 0; i < 300; ++i)
            frame();
        const auto view = lookup<Pane>(pane, ".graph");
        const auto bounds = view->localToScene(view->getBoundsInLocal());
        double first = 1e9, last = 0;
        for (double x = bounds.getMinX() + 3; x < bounds.getMaxX(); x += 6)
            for (double y = bounds.getMinY() + 3; y < bounds.getMaxY(); y += 6)
                if (host.mouseMoved({x, y}); view->getCursor() == scene::Cursor::HAND)
                {
                    first = std::min(first, x);
                    last = std::max(last, x);
                }
        EXPECT_LT(last - first, 40) << "only one point can be clicked";
        clickText(pane, "Close");
    });
    menu("Graph of notes…");
    frames(5);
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
            frames(2);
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
        editor()->appendText(" typed");
        EXPECT_TRUE(startsWith(ask("POST", "/together", both(seen)), "412"));
        EXPECT_FALSE(store().info(b)->deleted);
    }
    EXPECT_EQ(editor()->getText(), "first typed typed");
    EXPECT_TRUE(startsWith(ask("POST", "/together", both("*")), "200")) << "nothing is being typed now";
    EXPECT_EQ(editor()->getText(), "over it");
    EXPECT_TRUE(store().info(b)->deleted);
}

TEST_F(RequestTest, ItsChangesAreShownAndTypedTextIsNotLost)
{
    const Id a = add("Shared", "first");
    show(a);
    ASSERT_TRUE(startsWith(ask("GET", at(a)), "200"));
    const std::string seen = tag;
    editor()->appendText(" typed"); // not saved yet
    EXPECT_TRUE(startsWith(ask("PATCH", at(a), R"({"content": "over it"})", seen), "412")) << "what is being typed counts";
    EXPECT_EQ(editor()->getText(), "first typed");
    EXPECT_EQ(store().note(a)->content, "first typed");

    // One that does not say what it has seen does not write over it either.
    for (const std::string match : {"", "*"})
    {
        editor()->appendText("!");
        EXPECT_TRUE(startsWith(ask("PATCH", at(a), R"({"content": "over it"})", match), "412"));
    }
    EXPECT_EQ(store().note(a)->content, "first typed!!");
    EXPECT_EQ(editor()->getText(), "first typed!!");
    editor()->setText("first typed");

    editor()->appendText(" more");
    EXPECT_TRUE(startsWith(ask("POST", at(a) + "/append", R"({"text": "from the script"})"), "200"));
    EXPECT_EQ(editor()->getText(), "first typed more\nfrom the script");
    editor()->appendText("!");
    EXPECT_TRUE(page()->finish());
    EXPECT_EQ(store().note(a)->content, "first typed more\nfrom the script!") << "the window goes on from there";
    EXPECT_TRUE(shows("Changed by a request."));

    // The title too, also while its field has the focus.
    page()->focusTitle();
    EXPECT_TRUE(startsWith(ask("PATCH", at(a), R"({"title": "Renamed"})", "*"), "200"));
    frames(3);
    editor()->requestFocus();
    frames(3);
    EXPECT_EQ(store().info(a)->title, "Renamed");
    EXPECT_TRUE(shows("Renamed"));

    const std::string made = ask("POST", "/trees/" + store().trees().front().uuid + "/notes", R"({"title": "Made outside"})");
    EXPECT_TRUE(startsWith(made, "201"));
    frames(3);
    EXPECT_TRUE(shows("Made outside")) << "in the tree";

    EXPECT_TRUE(startsWith(ask("DELETE", at(a)), "204"));
    frames(3);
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
    EXPECT_EQ(field->getText(), "My draft");
    EXPECT_EQ(store().info(a)->title, "Shared") << "half a title is not stored";
    ASSERT_TRUE(startsWith(ask("GET", at(a)), "200"));
    const std::string seen = tag;
    editor()->requestFocus();
    frames(3);
    EXPECT_EQ(store().info(a)->title, "My draft");
    EXPECT_TRUE(startsWith(ask("PATCH", at(a), R"({"title": "Other editor"})", seen), "412"));
    EXPECT_TRUE(startsWith(ask("PATCH", at(a), R"({"title": "Other editor"})", "*"), "200"));
    frames(3);
    EXPECT_EQ(field->getText(), "Other editor");
}

TEST_F(RequestTest, WhatIsBeingTypedInTheDetailsStays)
{
    const Id a = add("Shared"), other = add("Other");
    store().setProperty(a, "colour", "red");
    show(a);
    const auto valueOf = [this](const std::string& key) -> std::shared_ptr<TextField> {
        // The fields of a property stand beside each other.
        const auto all = page()->lookupAll(".text-field");
        for (auto each = all.begin(); each != all.end(); ++each)
            if (const auto found = std::dynamic_pointer_cast<TextField>(*each); found && found->getText() == key)
                return std::dynamic_pointer_cast<TextField>(*std::next(each));
        return nullptr;
    };
    int count = 0;
    const auto change = [&] {
        EXPECT_TRUE(startsWith(ask("PATCH", at(other), R"({"content": "text )" + std::to_string(++count) + R"("})", "*"), "200"));
        frames(3);
    };
    for (const std::string prompt : {"Add a tag", "Add another name", "Key", "Value"})
    {
        SCOPED_TRACE(prompt);
        const auto before = field(page(), prompt);
        before->requestFocus();
        type("unfinshed");
        before->selectRange(5, 5);
        change();
        const auto after = field(page(), prompt);
        ASSERT_NE(after, nullptr);
        EXPECT_TRUE(after->isFocused());
        type("i"); // goes on where the caret was
        EXPECT_EQ(after->getText(), "unfinished");
        after->clear();
    }
    // Also where the focus is no more, all at once.
    field(page(), "Add a tag")->setText("one, two");
    field(page(), "Add another name")->setText("half a na");
    field(page(), "Key")->setText("auth");
    editor()->requestFocus();
    change();
    EXPECT_EQ(field(page(), "Add a tag")->getText(), "one, two");
    EXPECT_EQ(field(page(), "Add another name")->getText(), "half a na");
    EXPECT_EQ(field(page(), "Key")->getText(), "auth");
    EXPECT_TRUE(editor()->isFocused());
    EXPECT_TRUE(store().tags(a).empty());
    EXPECT_TRUE(store().aliases(a).empty());

    // A value that is there already: half of it is not stored, and the rest is typed into the same field.
    valueOf("colour")->requestFocus();
    valueOf("colour")->selectAll();
    type("gre");
    change();
    EXPECT_EQ(store().properties(a), (std::vector<Property>{{"colour", "red"}}));
    type("en");
    EXPECT_EQ(valueOf("colour")->getText(), "green");
    editor()->requestFocus();
    frames(3);
    EXPECT_EQ(store().properties(a), (std::vector<Property>{{"colour", "green"}}));
    // What is stored counts then, not what was typed before.
    EXPECT_TRUE(startsWith(ask("PATCH", at(a), R"({"properties": {"colour": "blue"}})", "*"), "200"));
    frames(3);
    EXPECT_EQ(valueOf("colour")->getText(), "blue");

    // Nothing of it comes into another note.
    show(other);
    EXPECT_EQ(field(page(), "Add a tag")->getText(), "");
    EXPECT_EQ(field(page(), "Key")->getText(), "");
}

TEST_F(RequestTest, OnlyReadingCanBeAllowed)
{
    const Id a = add("Shared", "first");
    show(a);
    editor()->appendText(" typed");
    EXPECT_NE(ask("GET", at(a), {}, {}, api::Access::Read).find("first typed"), std::string::npos) << "what is being typed can be read";
    EXPECT_TRUE(startsWith(ask("POST", at(a) + "/append", R"({"text": "x"})", {}, api::Access::Read), "403"));
    EXPECT_TRUE(startsWith(ask("DELETE", at(a), {}, {}, api::Access::Read), "403"));
    EXPECT_EQ(store().note(a)->content, "first typed");
    EXPECT_EQ(editor()->getText(), "first typed");
}

TEST_F(WindowTest, TheHelpIsWrittenAsATree)
{
    menu("Make the help tree 'Tree MD'…");
    frames(5);
    const auto tree = helpTree(store());
    ASSERT_TRUE(tree.has_value());
    EXPECT_TRUE(shows("Trees and notes"));
    ASSERT_NE(page(), nullptr);
    EXPECT_EQ(store().info(page()->noteId())->title, "Start here");
    const Id own = store().createNote(tree->id, std::nullopt, "My own note").id;
    show(own);

    // It is there now, so the user is asked first.
    answer([this](const std::shared_ptr<scene::Parent>& pane) { clickText(pane, "Cancel"); });
    menu("Make the help tree 'Tree MD'…");
    frames(5);
    EXPECT_TRUE(store().info(own).has_value());
    EXPECT_EQ(helpTree(store())->id, tree->id);

    answer([this](const std::shared_ptr<scene::Parent>& pane) { clickText(pane, "Overwrite the tree"); });
    menu("Make the help tree 'Tree MD'…");
    frames(5);
    EXPECT_FALSE(store().info(own).has_value());
    EXPECT_NE(helpTree(store())->uuid, tree->uuid);
    EXPECT_EQ(store().info(page()->noteId())->title, "Start here") << "the tab of the note that is gone is closed";
}

TEST_F(WindowTest, TheConsoleOfTheInternalApi)
{
    const Id a = add("Mine", "first");
    show(a);
    editor()->appendText(" typed"); // counts as written
    const auto shown = [](const std::shared_ptr<scene::Parent>& pane) { return lookup<TextArea>(pane, ".api-answer")->getText(); };
    answer([&, this](const std::shared_ptr<scene::Parent>& pane) {
        click(*find(pane, "Send"));
        EXPECT_TRUE(startsWith(shown(pane), "200 OK\n")) << shown(pane);
        const auto examples = std::dynamic_pointer_cast<MenuButton>(find(pane, "Examples"));
        ASSERT_NE(examples, nullptr);
        itemOf(examples->getItems(), "Add a text to its end")->fire();
        frames(2);
        clickText(pane, "Add to the several requests");
        clickText(pane, "Send");
        EXPECT_TRUE(startsWith(shown(pane), "### POST /notes/" + store().info(a)->uuid + "/append\n200 OK\n")) << shown(pane);
        clickText(pane, "Close");
    });
    menu("Internal API…");
    frames(5);
    EXPECT_EQ(store().note(a)->content, "first typed\nOne more line.");
    EXPECT_EQ(editor()->getText(), "first typed\nOne more line.");

    // What was written is there again.
    answer([&, this](const std::shared_ptr<scene::Parent>& pane) {
        clickText(pane, "Send");
        clickText(pane, "Close");
    });
    menu("Internal API…");
    frames(5);
    EXPECT_EQ(store().note(a)->content, "first typed\nOne more line.\nOne more line.");
}

TEST_F(WindowTest, TheConsoleWarnsIfTheHistoryIsOff)
{
    const auto warns = [this] {
        bool found = false;
        answer([&found, this](const std::shared_ptr<scene::Parent>& pane) {
            found = find(pane, "The history is switched off (Settings, History). A text that a request replaces cannot be brought back.") != nullptr;
            clickText(pane, "Close");
        });
        menu("Internal API…");
        frames(5);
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
    frames(3);
    EXPECT_TRUE(shows("From the script")) << "in the details of the note";
}

TEST_F(WindowTest, ANewVersionIsTold)
{
    // Not switched on: nobody is asked.
    EXPECT_TRUE(updateQuestions.empty());
    menu("Look for a new version…");
    frames(3);
    ASSERT_EQ(updateQuestions.size(), 1u);
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        EXPECT_NE(find(pane, "This is the newest version."), nullptr);
        clickText(pane, "OK");
    });
    updateQuestions[0]({update::Release{appVersion(), std::string(update::PAGES) + "x", ""}, ""});
    frames(5);
    Settings changed = window->settings();
    changed.updates = true;
    changed.updatesChecked = 0;
    window->setSettings(changed);
    window->lookForUpdateIfDue();
    ASSERT_EQ(updateQuestions.size(), 2u);
    updateQuestions[1]({std::nullopt, "no net"}); // is not told
    updateQuestions[1]({update::Release{"999.0.0", std::string(update::PAGES) + "releases/tag/v999.0.0", "- new things"}, ""});
    frames(3);
    EXPECT_TRUE(shows("Version 999.0.0 is there"));
    window->lookForUpdateIfDue();
    EXPECT_EQ(updateQuestions.size(), 2u) << "once a day";
    answer([this](const std::shared_ptr<scene::Parent>& pane) { clickText(pane, "Open its page"); });
    press(window->root(), "Version 999.0.0 is there");
    frames(5);
    ASSERT_FALSE(opened.empty());
    EXPECT_EQ(opened.back(), std::string(update::PAGES) + "releases/tag/v999.0.0");
}

TEST_F(WindowTest, APartOfAPageIsPastedAsMarkdown)
{
    const auto copied = [this](const std::string& text, const std::string& html) {
        scene::input::Clipboard::getSystemClipboard().setContent(scene::input::ClipboardContent().putString(text));
        pasted.html = html;
    };
    const Id id = add("A", "before");
    show(id);
    editor()->requestFocus();
    editor()->end();
    copied("T\na\nb", "<h2>T</h2><ul><li>a</li><li><a href='https://a.org'>b</a></li></ul>");
    key(KeyCode::V, ctrl());
    EXPECT_EQ(trim(editor()->getText()), "before\n\n## T\n\n- a\n- [b](https://a.org)");
    editor()->undo();
    EXPECT_EQ(editor()->getText(), "before");
    editor()->end();
    key(KeyCode::V, ctrl(true));
    EXPECT_EQ(editor()->getText(), "beforeT\na\nb") << "the plain text";

    editor()->setText("x ");
    editor()->end();
    copied("bold", "<b>bold</b>");
    key(KeyCode::V, ctrl());
    EXPECT_EQ(editor()->getText(), "x **bold**") << "in the line";
    editor()->setText("```\n\n```");
    editor()->positionCaret(4);
    key(KeyCode::V, ctrl());
    EXPECT_EQ(editor()->getText(), "```\nbold\n```") << "code stays code";

    editor()->setText("");
    copied("a\tb*\n1\t2\n", "");
    key(KeyCode::V, ctrl());
    EXPECT_EQ(trim(editor()->getText()), "| a   | b\\* |\n| --- | --- |\n| 1   | 2   |");
    editor()->setText("");
    copied("name;price\nbread;1,5", "");
    menu("From the clipboard");
    EXPECT_EQ(trim(editor()->getText()), "| name  | price |\n| ----- | ----- |\n| bread | 1,5   |");
}

TEST_F(WindowTest, RecentlyOpenedNotesAreOneKeyAway)
{
    const Id a = add("A"), b = add("B"), c = add("C");
    show(a);
    show(b);
    show(c);
    answerWith("Open");
    key(KeyCode::J, ctrl());
    frames(3);
    EXPECT_EQ(page()->noteId(), b) << "the one before is chosen already";
    answerWith("Open");
    key(KeyCode::J, ctrl());
    frames(3);
    EXPECT_EQ(page()->noteId(), c) << "and back";
    store().trashNote(b);
    restart();
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        EXPECT_EQ(find(pane, "B"), nullptr) << "in the trash";
        EXPECT_NE(find(pane, "A"), nullptr) << "known after a new start";
        clickText(pane, "Open");
    });
    menu("Recently opened…");
    frames(3);
    EXPECT_EQ(page()->noteId(), a);
}

TEST_F(WindowTest, ANoteGetsAnIconAndAColour)
{
    const Id a = add("A");
    show(a);
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        field(pane, "An emoji, or nothing")->setText("too long");
        frames(2);
        EXPECT_NE(find(pane, "The icon is one emoji, or one or two letters."), nullptr);
        field(pane, "An emoji, or nothing")->setText("ab");
        field(pane, "A name, #rrggbb, or nothing")->setText("blue");
        frames(2);
        clickText(pane, "OK");
    });
    menu("Icon and colour…");
    frames(5);
    EXPECT_TRUE(shows("ab")) << "in the tree";
    EXPECT_EQ(store().treeNotes(treeId()).back().color, "blue");
    ASSERT_EQ(store().properties(a).size(), 2u);
    ASSERT_NE(fieldWith(page(), "blue"), nullptr) << "among the properties of the note";
}

TEST_F(WindowTest, TheVaultIsChecked)
{
    const Id a = add("A"), b = add("B");
    const auto lost = window->vault().attachData(a, "lost.txt", "x");
    show(b);
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        EXPECT_NE(find(pane, "The vault is sound."), nullptr);
        clickText(pane, "Close");
    });
    menu("Check the vault…");
    frames(3);
    std::filesystem::remove(window->vault().attachmentFile(lost));
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        EXPECT_NE(find(pane, "lost.txt"), nullptr);
        EXPECT_NE(find(pane, "its file is missing"), nullptr);
        clickText(pane, "A");
    });
    menu("Check the vault…");
    frames(5);
    EXPECT_EQ(page()->noteId(), a);
}

TEST_F(WindowTest, TwoNotesSideBySide)
{
    const auto sides = [this] {
        std::vector<std::shared_ptr<TabPane>> found;
        const std::function<void(const NodePtr&)> walk = [&](const NodePtr& node) {
            if (const auto pane = std::dynamic_pointer_cast<TabPane>(node); pane && pane->getStyleClass().contains("notes-side"))
                found.push_back(pane);
            for (const auto& child : node->childNodes())
                walk(child);
        };
        walk(window->root());
        return found;
    };
    const auto names = [](const std::shared_ptr<TabPane>& pane) {
        std::string text;
        for (const auto& tab : pane->getTabs())
            text += tab->getText() + " ";
        return text;
    };
    const Id a = add("A", "text of a"), b = add("B", "to [[A]]"), c = add("C", "text of c");
    show(a);
    EXPECT_EQ(sides().size(), 1u);
    window->command(Host::Command::OpenBeside, b);
    frames(5);
    ASSERT_EQ(sides().size(), 2u);
    EXPECT_EQ(names(sides()[0]), "A ");
    EXPECT_EQ(names(sides()[1]), "B ");
    EXPECT_EQ(page()->noteId(), b) << "the new one is active";
    EXPECT_EQ(page()->mode(), NotePage::Mode::Preview);
    EXPECT_FALSE(page()->isDetailsShown());
    EXPECT_NE(find(sides()[0], "Split"), nullptr);
    EXPECT_FALSE(sides()[0]->getStyleClass().contains("active-side"));
    EXPECT_TRUE(sides()[1]->getStyleClass().contains("active-side"));

    // A click at the left makes that side the active one, and notes are opened there.
    click(*title());
    click(center(*sides()[0]));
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
    key(KeyCode::B, ctrl(true));
    frames(5);
    EXPECT_EQ(names(sides()[0]), "C A ");
    EXPECT_EQ(page()->noteId(), a);
    show(b);
    key(KeyCode::W, ctrl());
    frames(5);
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
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        field(pane, "Type a part of the title")->setText("B");
        frames(2);
        clickText(pane, "Choose");
    });
    key(KeyCode::B, ctrl(true));
    frames(5);
    EXPECT_EQ(page()->noteId(), b);
    show(a);
    key(KeyCode::W, ctrl());
    frames(5);
    EXPECT_EQ(page()->noteId(), b);
    EXPECT_EQ(tabs(), std::vector<std::string>{"B"});
    // Both sides disappear with their notes.
    window->command(Host::Command::OpenBeside, a);
    frames(5);
    store().trashNote(a);
    store().trashNote(b);
    window->notesChanged();
    frames(5);
    EXPECT_EQ(window->currentPage(), nullptr);
    EXPECT_TRUE(shows("No note is open. Choose one at the left, or press Ctrl+P."));
    const Id c = add("C");
    show(c);
    EXPECT_EQ(page()->noteId(), c);
}

TEST_F(WindowTest, ReplacingLeavesOutWhatWasLeftOut)
{
    const Id a = add("Alpha", "one colour"), b = add("Beta", "two colours");
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        const auto replacement = field(pane, "Text to put in its place; empty removes it");
        field(pane, "Text to find")->setText("colour");
        replacement->setText("colr");
        wait(400);
        EXPECT_NE(find(pane, "2 places in 2 notes. 2 places in 2 notes will change."), nullptr);
        replacement->setText("col");
        clickText(pane, "Beta  (1)"); // before the new text is shown
        EXPECT_TRUE(find(pane, "Replace")->isDisabled());
        wait(400);
        EXPECT_FALSE(find(pane, "Replace")->isDisabled());
        EXPECT_NE(find(pane, "2 places in 2 notes. 1 place in 1 note will change."), nullptr);
        replacement->setText("color");
        wait(400);
        EXPECT_NE(find(pane, "one color"), nullptr);
        EXPECT_NE(find(pane, "2 places in 2 notes. 1 place in 1 note will change."), nullptr);
        std::dynamic_pointer_cast<CheckBox>(find(pane, "Match case"))->fire();
        wait(400);
        EXPECT_NE(find(pane, "2 places in 2 notes. 1 place in 1 note will change."), nullptr) << "also after a new search";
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
        answer([this, others](const std::shared_ptr<scene::Parent>& pane) {
            field(pane, "Text to find")->setText("colour");
            field(pane, "Text to put in its place; empty removes it")->setText("colour ");
            wait(400);
            EXPECT_NE(find(pane, "301 places in 301 notes. 300 places in 300 notes will change. The settings keep no earlier states, so this cannot be taken back."), nullptr);
            if (others)
                std::dynamic_pointer_cast<CheckBox>(find(pane, "Change the other note, too, which is not listed here"))->fire();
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
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        field(pane, "Text to put in its place; empty removes it")->setText("color");
        field(pane, "Text to find")->setText("colour of");
        wait(400);
        clickText(pane, "Last  (1)");
        field(pane, "Text to find")->setText("colour");
        wait(400);
        EXPECT_EQ(find(pane, "Last  (1)"), nullptr);
        EXPECT_NE(find(pane, "One more note, which you have left out, is not listed here."), nullptr);
        const auto others = std::dynamic_pointer_cast<CheckBox>(find(pane, "Change the 2 other notes, too, which are not listed here"));
        ASSERT_NE(others, nullptr);
        others->fire();
        EXPECT_NE(find(pane, "303 places in 303 notes. 302 places in 302 notes will change."), nullptr);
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
    frames(2);
    EXPECT_FALSE(shows(told));
    canSave = false;
    changed.historyCount = 8;
    window->setSettings(changed);
    frames(2);
    EXPECT_TRUE(shows(told));
}

TEST(GivenFiles, CopiesGoAwayWithThem)
{
    namespace fs = std::filesystem;
    const auto folder = fs::temp_directory_path() / ("treemd-given-" + newUuid());
    fs::create_directories(folder);
    std::ofstream(folder / "a.txt") << "a";
    {
        ui::dialogs::Given files({folder / "a.txt"}, {folder});
        const ui::dialogs::Given kept = std::move(files);
        EXPECT_TRUE(files.empty());
        EXPECT_EQ(kept.front(), folder / "a.txt");
        { const ui::dialogs::Given dropped = ui::dialogs::given({folder / "a.txt"}); }
        EXPECT_TRUE(fs::exists(folder / "a.txt")) << "outside of a browser the file is that of the user";
    }
    EXPECT_FALSE(fs::exists(folder));
}

TEST_F(WindowTest, RawLinksAreSuggested)
{
    add("||", "");
    show(add("A", ""));
    editor()->requestFocus();
    type("[[[[|");
    frames(3);
    key(KeyCode::ENTER);
    EXPECT_EQ(editor()->getText(), "[[[[||]]]]");
    EXPECT_EQ(editor()->getCaretPosition(), 10);
}
