#include "WindowFixture.hpp"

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

TEST_F(WindowTest, ALinkToNothingOffersToCreateTheNote)
{
    show(add("A", "See [[New one]]."));
    const int before = store().noteCount();
    answerWith("Cancel");
    clickText(page(), "New one");
    EXPECT_EQ(store().noteCount(), before);
    answerWith("Create");
    clickText(page(), "New one");
    EXPECT_EQ(title()->getText(), "New one");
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
        EXPECT_EQ(find(page(), "Heading") != nullptr, preview) << i;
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

TEST_F(WindowTest, ClaudeAsksForItsKey)
{
    ::unsetenv("ANTHROPIC_API_KEY");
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
