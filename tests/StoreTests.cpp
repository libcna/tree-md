#include <gtest/gtest.h>

#include <algorithm>

#include "treemd/core/Store.hpp"
#include "treemd/core/utils/Utils.hpp"

using namespace treemd::core;
using namespace treemd::core::utils;

namespace
{
    std::vector<std::string> titles(const std::vector<NoteInfo>& notes)
    {
        std::vector<std::string> result;
        for (const auto& note : notes)
            result.push_back(note.title);
        return result;
    }

    std::vector<std::string> titles(const std::vector<SearchHit>& hits)
    {
        std::vector<std::string> result;
        for (const auto& hit : hits)
            result.push_back(hit.note.title);
        return result;
    }

    using Titles = std::vector<std::string>;

    class StoreTest : public ::testing::Test
    {
    protected:
        Store store{":memory:"};
        Tree cpp = store.createTree("C++");
        Tree work = store.createTree("Work");

        Id add(const Tree& tree, std::optional<Id> parent, const std::string& title, const std::string& content = {})
        {
            const Id id = store.createNote(tree.id, parent, title).id;
            if (!content.empty())
                store.setContent(id, content);
            return id;
        }

        /// What the foreign keys and the index of words say about the database.
        void expectSound()
        {
            auto keys = store.database().query("PRAGMA foreign_key_check");
            EXPECT_FALSE(keys.step()) << "a foreign key is violated";
            EXPECT_NO_THROW(store.database().execute("INSERT INTO note_fts(note_fts) VALUES ('integrity-check')"));
            auto strays = store.database().query("SELECT count(*) FROM note c JOIN note p ON p.id = c.parent_id WHERE p.tree_id != c.tree_id");
            strays.step();
            EXPECT_EQ(strays.number(0), 0) << "a note has a parent in another tree";
        }
    };
}

TEST_F(StoreTest, TreesAreAFlatOrderedList)
{
    EXPECT_EQ(store.trees().size(), 2u);
    EXPECT_EQ(store.trees()[0].name, "C++");
    EXPECT_TRUE(isUuid(cpp.uuid));
    store.moveTree(work.id, 0);
    EXPECT_EQ(store.trees()[0].name, "Work");
    store.renameTree(work.id, "  Job ");
    EXPECT_EQ(store.tree(work.id)->name, "Job");
    EXPECT_THROW(store.createTree("  "), ModelError);
}

TEST_F(StoreTest, NotesFormATreeInsideTheirTree)
{
    const Id containers = add(cpp, std::nullopt, "Containers");
    const Id vector = add(cpp, containers, "std::vector");
    const Id map = add(cpp, containers, "std::map");
    const Id algorithms = add(cpp, std::nullopt, "Algorithms");

    EXPECT_EQ(titles(store.children(cpp.id, std::nullopt)), (Titles{"Containers", "Algorithms"}));
    EXPECT_EQ(titles(store.children(cpp.id, containers)), (Titles{"std::vector", "std::map"}));
    EXPECT_EQ(store.info(containers)->childCount, 2);
    EXPECT_EQ(titles(store.path(vector)), (Titles{"Containers", "std::vector"}));
    EXPECT_EQ(store.pathText(map), "C++ / Containers / std::map");
    EXPECT_EQ(store.treeNotes(cpp.id).size(), 4u);
    EXPECT_TRUE(store.children(work.id, std::nullopt).empty());
    EXPECT_EQ(store.info(algorithms)->position, 1);
    EXPECT_EQ(store.createNote(cpp.id, std::nullopt, "  ").title, "Untitled");
}

TEST_F(StoreTest, AParentMustBeInTheSameTree)
{
    const Id inCpp = add(cpp, std::nullopt, "In C++");
    const Id inWork = add(work, std::nullopt, "In Work");
    EXPECT_THROW(store.createNote(work.id, inCpp, "Child"), ModelError);
    EXPECT_THROW(store.moveNote(inWork, work.id, inCpp), ModelError);
    // The database refuses it too, whoever writes to it.
    EXPECT_THROW(
        {
            Transaction transaction(store.database());
            store.database().run("UPDATE note SET parent_id = ? WHERE id = ?", inCpp, inWork);
            transaction.commit();
        },
        SqlError);
    EXPECT_FALSE(store.info(inWork)->parentId.has_value());
    expectSound();
}

TEST_F(StoreTest, SiblingsCanBeReordered)
{
    const Id a = add(cpp, std::nullopt, "A");
    const Id b = add(cpp, std::nullopt, "B");
    const Id c = add(cpp, std::nullopt, "C");
    EXPECT_TRUE(store.moveAmongSiblings(c, -1));
    EXPECT_EQ(titles(store.children(cpp.id, std::nullopt)), (Titles{"A", "C", "B"}));
    EXPECT_TRUE(store.moveAmongSiblings(a, 1));
    EXPECT_EQ(titles(store.children(cpp.id, std::nullopt)), (Titles{"C", "A", "B"}));
    EXPECT_FALSE(store.moveAmongSiblings(c, -1));
    EXPECT_FALSE(store.moveAmongSiblings(b, 1));
    store.moveNote(b, cpp.id, std::nullopt, 0);
    EXPECT_EQ(titles(store.children(cpp.id, std::nullopt)), (Titles{"B", "C", "A"}));
    store.createNote(cpp.id, std::nullopt, "First", 0);
    EXPECT_EQ(titles(store.children(cpp.id, std::nullopt)), (Titles{"First", "B", "C", "A"}));
}

TEST_F(StoreTest, NotesMoveWithEverythingBelowThem)
{
    const Id a = add(cpp, std::nullopt, "A");
    const Id b = add(cpp, a, "B");
    const Id c = add(cpp, b, "C");
    const Id target = add(work, std::nullopt, "Target");

    EXPECT_THROW(store.moveNote(a, cpp.id, c), ModelError) << "into its own descendant";
    EXPECT_THROW(store.moveNote(a, cpp.id, a), ModelError) << "into itself";

    store.moveNote(a, work.id, target);
    EXPECT_EQ(store.info(a)->treeId, work.id);
    EXPECT_EQ(store.info(c)->treeId, work.id);
    EXPECT_EQ(store.pathText(c), "Work / Target / A / B / C");
    EXPECT_TRUE(store.treeNotes(cpp.id).empty());
    expectSound();

    store.moveNote(b, cpp.id, std::nullopt);
    EXPECT_EQ(store.pathText(c), "C++ / B / C");
    expectSound();
}

TEST_F(StoreTest, IndentAndOutdentChangeTheLevel)
{
    const Id a = add(cpp, std::nullopt, "A");
    const Id b = add(cpp, std::nullopt, "B");
    const Id c = add(cpp, std::nullopt, "C");
    EXPECT_FALSE(store.indentNote(a)) << "no sibling before it";
    EXPECT_TRUE(store.indentNote(b));
    EXPECT_EQ(store.info(b)->parentId, a);
    EXPECT_TRUE(store.info(a)->expanded);
    EXPECT_EQ(titles(store.children(cpp.id, std::nullopt)), (Titles{"A", "C"}));
    EXPECT_TRUE(store.outdentNote(b));
    EXPECT_EQ(titles(store.children(cpp.id, std::nullopt)), (Titles{"A", "B", "C"}));
    EXPECT_FALSE(store.outdentNote(c));
}

TEST_F(StoreTest, TheTrashKeepsNotesUntilTheyArePurged)
{
    const Id a = add(cpp, std::nullopt, "A", "alpha text");
    const Id b = add(cpp, a, "B", "beta text");
    const Id other = add(cpp, std::nullopt, "Other");

    store.trashNote(a);
    EXPECT_EQ(titles(store.children(cpp.id, std::nullopt)), (Titles{"Other"}));
    EXPECT_EQ(titles(store.trash()), (Titles{"A"})) << "B went with A and is not listed on its own";
    EXPECT_TRUE(store.search("beta").empty());
    EXPECT_TRUE(store.info(b)->deleted);
    EXPECT_THROW(store.createNote(cpp.id, a, "Child of a deleted note"), ModelError);

    store.restoreNote(a);
    EXPECT_EQ(titles(store.children(cpp.id, a)), (Titles{"B"}));
    EXPECT_EQ(titles(store.search("beta")), (Titles{"B"}));

    // A note whose parent is gone comes back as a root.
    store.trashNote(b);
    store.trashNote(a);
    EXPECT_EQ(store.trash().size(), 2u);
    store.restoreNote(b);
    EXPECT_FALSE(store.info(b)->parentId.has_value());
    EXPECT_EQ(titles(store.children(cpp.id, std::nullopt)), (Titles{"Other", "B"}));

    const auto removed = store.emptyTrash();
    EXPECT_EQ(removed.size(), 1u);
    EXPECT_FALSE(store.info(a).has_value());
    EXPECT_TRUE(store.info(other).has_value());
    EXPECT_TRUE(store.trash().empty());
    expectSound();
}

TEST_F(StoreTest, TheTrashIsEmptiedOfNotesBelowEachOther)
{
    // Each went into the trash by itself, the lower ones first: the trash shows all three.
    const Id a = add(cpp, std::nullopt, "A"), b = add(cpp, a, "B"), c = add(cpp, b, "C");
    store.trashNote(c);
    store.trashNote(b);
    store.trashNote(a);
    ASSERT_EQ(store.trash().size(), 3u);
    EXPECT_EQ(store.emptyTrash().size(), 3u);
    EXPECT_TRUE(store.trash().empty());
    EXPECT_FALSE(store.info(c).has_value());
    expectSound();
}

TEST_F(StoreTest, DeletingATreeRemovesItsNotes)
{
    const Id a = add(cpp, std::nullopt, "A", "findme");
    add(cpp, a, "B");
    store.addTag(a, "gone");
    EXPECT_EQ(store.deleteTree(cpp.id).size(), 2u);
    EXPECT_EQ(store.noteCount(), 0);
    EXPECT_TRUE(store.search("findme").empty());
    EXPECT_TRUE(store.allTags().empty());
    expectSound();
}

TEST_F(StoreTest, TagsAreSharedAndCompareWithoutCase)
{
    const Id a = add(cpp, std::nullopt, "A");
    const Id b = add(cpp, std::nullopt, "B");
    EXPECT_TRUE(store.addTag(a, "#STL"));
    EXPECT_FALSE(store.addTag(a, "stl"));
    EXPECT_TRUE(store.addTag(b, "stl"));
    EXPECT_TRUE(store.addTag(b, "Žluťoučký"));
    EXPECT_FALSE(store.addTag(b, "žluťoučký"));
    EXPECT_FALSE(store.addTag(b, "  "));
    EXPECT_EQ(store.tags(a), (Titles{"STL"}));
    const auto all = store.allTags();
    ASSERT_EQ(all.size(), 2u);
    EXPECT_EQ(all[0].name, "STL");
    EXPECT_EQ(all[0].notes, 2);
    EXPECT_EQ(titles(store.notesWithTag("stl")), (Titles{"A", "B"}));
    store.removeTag(a, "Stl");
    store.removeTag(b, "STL");
    EXPECT_EQ(store.allTags().size(), 1u) << "a tag without notes is gone";
}

TEST_F(StoreTest, PropertiesKeepTheirOrder)
{
    const Id a = add(cpp, std::nullopt, "A");
    store.setProperty(a, "status", "draft");
    store.setProperty(a, "author", "Robert");
    store.setProperty(a, "status", "done");
    EXPECT_EQ(store.properties(a), (std::vector<Property>{{"status", "done"}, {"author", "Robert"}}));
    EXPECT_TRUE(store.renameProperty(a, "status", "state"));
    EXPECT_FALSE(store.renameProperty(a, "state", "author"));
    EXPECT_EQ(store.properties(a).front(), (Property{"state", "done"}));
    store.removeProperty(a, "state");
    EXPECT_EQ(store.properties(a).size(), 1u);
    EXPECT_THROW(store.setProperty(a, " ", "x"), ModelError);
}

TEST_F(StoreTest, FavoritesAreListedInTheOrderTheyWereChosen)
{
    const Id a = add(cpp, std::nullopt, "A");
    const Id b = add(work, std::nullopt, "B");
    store.setFavorite(b, true);
    store.setFavorite(a, true);
    store.setFavorite(b, true);
    EXPECT_EQ(titles(store.favorites()), (Titles{"B", "A"}));
    EXPECT_TRUE(store.info(a)->favorite);
    store.setFavorite(b, false);
    EXPECT_EQ(titles(store.favorites()), (Titles{"A"}));
    store.trashNote(a);
    EXPECT_TRUE(store.favorites().empty());
}

TEST_F(StoreTest, LinksResolveByTitleOrUuid)
{
    const Id vector = add(cpp, std::nullopt, "std::vector");
    const Id first = add(cpp, std::nullopt, "Notes");
    const Id second = add(work, std::nullopt, "Notes");
    const std::string uuid = store.info(vector)->uuid;

    EXPECT_EQ(store.resolveLink("std::vector").size(), 1u);
    EXPECT_EQ(store.resolveLink(" STD::Vector ").size(), 1u) << "without regard to case when no title is exactly that";
    EXPECT_EQ(store.resolveLink("Notes").size(), 2u) << "the application asks which one";
    EXPECT_TRUE(store.resolveLink("nothing").empty());
    ASSERT_EQ(store.resolveLink(uuid).size(), 1u);
    EXPECT_EQ(store.resolveLink(uuid)[0].id, vector);

    EXPECT_EQ(store.linkTo(vector), "[[std::vector]]");
    EXPECT_EQ(store.linkTo(first), "[[" + store.info(first)->uuid + "|Notes]]") << "an ambiguous title is linked by UUID";
    store.trashNote(second);
    EXPECT_EQ(store.linkTo(first), "[[Notes]]");
    store.trashNote(vector);
    EXPECT_TRUE(store.resolveLink(uuid).empty());
}

TEST_F(StoreTest, BacklinksFollowTheText)
{
    const Id vector = add(cpp, std::nullopt, "std::vector");
    const Id a = add(cpp, std::nullopt, "A", "See [[std::vector]] and `[[not a link]]`.");
    const Id b = add(work, std::nullopt, "B", "By id: [[" + store.info(vector)->uuid + "|the vector]]");
    add(work, std::nullopt, "C", "Nothing here.");
    EXPECT_EQ(titles(store.backlinks(vector)), (Titles{"A", "B"}));
    store.setContent(a, "No link any more.");
    EXPECT_EQ(titles(store.backlinks(vector)), (Titles{"B"}));
    store.trashNote(b);
    EXPECT_TRUE(store.backlinks(vector).empty());
}

TEST_F(StoreTest, RenamingANoteRewritesLinksToIt)
{
    const Id vector = add(cpp, std::nullopt, "std::vector");
    const Id a = add(cpp, std::nullopt, "A", "See [[std::vector]] and [[STD::VECTOR|the class]].");
    EXPECT_EQ(store.setTitle(vector, "vector").changed, 1);
    EXPECT_EQ(store.note(a)->content, "See [[vector]] and [[vector|the class]].");
    EXPECT_EQ(titles(store.backlinks(vector)), (Titles{"A"}));

    // A title that cannot stand in a link is linked by UUID.
    EXPECT_EQ(store.setTitle(vector, "a|b").changed, 1);
    const std::string uuid = store.info(vector)->uuid;
    EXPECT_EQ(store.note(a)->content, "See [[[[a|b]]]] and [[" + uuid + "|the class]].");
    EXPECT_EQ(titles(store.backlinks(vector)), (Titles{"A"}));

    // Links to a title that several notes share are left alone.
    const Id one = add(cpp, std::nullopt, "Same");
    add(work, std::nullopt, "Same");
    const Id c = add(cpp, std::nullopt, "C", "[[Same]]");
    EXPECT_EQ(store.setTitle(one, "Different").changed, 0);
    EXPECT_EQ(store.note(c)->content, "[[Same]]");
}

TEST_F(StoreTest, SearchFindsWordsPrefixesAndTitles)
{
    add(cpp, std::nullopt, "std::vector", "A dynamic array. Elements are stored contiguously.");
    add(cpp, std::nullopt, "std::map", "A sorted associative container of keys and values.");
    add(work, std::nullopt, "Schůzka", "Příliš žluťoučký kůň úpěl ďábelské ódy.");

    EXPECT_EQ(titles(store.search("contiguously")), (Titles{"std::vector"}));
    EXPECT_EQ(titles(store.search("contig")), (Titles{"std::vector"})) << "the start of a word";
    EXPECT_EQ(titles(store.search("sorted keys")), (Titles{"std::map"})) << "all words";
    EXPECT_TRUE(store.search("sorted array").empty());
    EXPECT_EQ(titles(store.search("std::vector")), (Titles{"std::vector"}));
    EXPECT_EQ(titles(store.search("zlutoucky KUN")), (Titles{"Schůzka"})) << "without case and diacritics";
    EXPECT_EQ(titles(store.search("\"dynamic array\"")), (Titles{"std::vector"}));
    EXPECT_TRUE(store.search("\"array dynamic\"").empty());
    EXPECT_EQ(titles(store.search("ector")), (Titles{"std::vector"})) << "inside of a word of a title";
    EXPECT_EQ(titles(store.search("schuz")), (Titles{"Schůzka"}));
    EXPECT_TRUE(store.search("").empty());
    EXPECT_EQ(titles(store.search("::")), (Titles{"std::map", "std::vector"})) << "no word, but a part of titles";
    EXPECT_NO_THROW((void)store.search("\" AND OR ( * ^"));

    const auto hits = store.search("contiguously");
    ASSERT_EQ(hits.size(), 1u);
    EXPECT_NE(hits[0].snippet.find("\x01" "contiguously" "\x02"), std::string::npos) << hits[0].snippet;

    // The title counts more than the text.
    add(cpp, std::nullopt, "Other", "This text mentions the map once.");
    EXPECT_EQ(store.search("map").front().note.title, "std::map");
    // A title that is exactly the query comes first, however often the words are elsewhere.
    add(cpp, std::nullopt, "std::vector std::vector", "std::vector std::vector std::vector");
    EXPECT_EQ(store.search("STD::vector").front().note.title, "std::vector");
}

TEST_F(StoreTest, SearchCanBeLimitedToATag)
{
    const Id a = add(cpp, std::nullopt, "A", "common word");
    const Id b = add(cpp, std::nullopt, "B", "common word");
    store.addTag(a, "stl");
    store.addTag(b, "other");
    EXPECT_EQ(titles(store.search("common tag:stl")), (Titles{"A"}));
    EXPECT_EQ(titles(store.search("tag:STL")), (Titles{"A"}));
    EXPECT_EQ(store.search("common").size(), 2u);
}

TEST_F(StoreTest, QuickFindLooksAtTitles)
{
    add(cpp, std::nullopt, "std::vector");
    add(cpp, std::nullopt, "Vector math");
    add(cpp, std::nullopt, "Řada čísel");
    EXPECT_EQ(titles(store.quickFind("vec")), (Titles{"Vector math", "std::vector"})) << "titles that start with it come first";
    EXPECT_EQ(titles(store.quickFind("rada cis")), (Titles{"Řada čísel"}));
    EXPECT_EQ(store.quickFind("").size(), 3u);
    EXPECT_TRUE(store.quickFind("100%").empty());
}

TEST_F(StoreTest, SettingsAreKept)
{
    EXPECT_EQ(store.setting("tabs", "none"), "none");
    store.setSetting("tabs", "a,b");
    store.setSetting("tabs", "a,b,c");
    EXPECT_EQ(store.setting("tabs"), "a,b,c");
}

TEST(Store, AFileKeepsEverything)
{
    const auto file = std::filesystem::temp_directory_path() / ("treemd-store-" + newUuid() + ".sqlite3");
    Id id = 0;
    {
        Store store(file);
        const Tree tree = store.createTree("T");
        id = store.createNote(tree.id, std::nullopt, "Kept").id;
        store.setContent(id, "text");
    }
    {
        Store store(file);
        ASSERT_TRUE(store.note(id).has_value());
        EXPECT_EQ(store.note(id)->content, "text");
        EXPECT_EQ(titles(store.search("text")), (Titles{"Kept"}));
    }
    for (const char* suffix : {"", "-wal", "-shm"})
        std::filesystem::remove(file.string() + suffix);
}

TEST_F(StoreTest, NothingOfAProtectedNoteCanBeChanged)
{
    const Id a = add(cpp, std::nullopt, "A", "text");
    store.addTag(a, "tag");
    store.setProperty(a, "key", "value");
    const Attachment file = store.addAttachment(a, "file.txt", 1);
    store.setProtected(a, true, false);
    EXPECT_TRUE(store.info(a)->isProtected);

    EXPECT_THROW(store.setTitle(a, "B"), ModelError);
    EXPECT_THROW(store.setContent(a, "other"), ModelError);
    EXPECT_THROW(store.addTag(a, "other"), ModelError);
    EXPECT_THROW(store.removeTag(a, "tag"), ModelError);
    EXPECT_THROW(store.setProperty(a, "key", "other"), ModelError);
    EXPECT_THROW(store.removeProperty(a, "key"), ModelError);
    EXPECT_THROW(store.renameProperty(a, "key", "other"), ModelError);
    EXPECT_THROW(store.addAttachment(a, "other.txt", 1), ModelError);
    EXPECT_THROW(store.removeAttachment(file.id), ModelError);
    EXPECT_THROW(store.trashNote(a), ModelError);
    EXPECT_THROW(store.deleteTree(cpp.id), ModelError);

    const auto note = store.note(a);
    EXPECT_EQ(note->title, "A");
    EXPECT_EQ(note->content, "text");
    EXPECT_EQ(store.tags(a), (Titles{"tag"}));
    EXPECT_EQ(store.properties(a), (std::vector<Property>{{"key", "value"}}));
    EXPECT_EQ(store.attachments(a).size(), 1u);

    // What does not change the note itself is allowed.
    EXPECT_NO_THROW(store.setFavorite(a, true));
    EXPECT_NO_THROW(store.setExpanded(a, true));
    EXPECT_NO_THROW(store.moveNote(a, work.id, std::nullopt));
    // No new note directly below it, neither made nor moved there; deeper down that is no matter of this note.
    store.setProtected(a, false, false);
    const Id one = add(work, a, "One"), two = add(work, a, "Two"), other = add(work, std::nullopt, "Other");
    store.setProtected(a, true, false);
    EXPECT_THROW(add(work, a, "Child"), ModelError);
    EXPECT_THROW(store.moveNote(other, work.id, a), ModelError);
    EXPECT_NO_THROW(store.moveAmongSiblings(two, -1));
    EXPECT_NO_THROW(add(work, one, "Grandchild"));
    EXPECT_THROW(store.indentNote(other), ModelError) << "below the protected note before it";

    store.setProtected(a, false, false);
    EXPECT_NO_THROW(store.setContent(a, "other"));
}

TEST_F(StoreTest, ProtectionCanIncludeTheNotesBelow)
{
    const Id a = add(cpp, std::nullopt, "A"), b = add(cpp, a, "B"), c = add(cpp, b, "C"), gone = add(cpp, a, "Gone"), other = add(cpp, std::nullopt, "Other");
    store.trashNote(gone);
    EXPECT_EQ(store.descendantCount(a), 2) << "without those in the trash";
    EXPECT_EQ(store.descendantCount(c), 0);

    store.setProtected(a, true, false);
    EXPECT_FALSE(store.info(b)->isProtected);
    store.setProtected(a, true, true);
    EXPECT_TRUE(store.info(b)->isProtected);
    EXPECT_TRUE(store.info(c)->isProtected);
    EXPECT_FALSE(store.info(other)->isProtected);
    EXPECT_FALSE(store.info(gone)->isProtected) << "the trash can still be emptied";
    EXPECT_NO_THROW((void)store.emptyTrash());

    store.setProtected(a, false, false);
    EXPECT_TRUE(store.info(c)->isProtected);
    EXPECT_THROW(store.trashNote(a), ModelError) << "a protected note below would go with it";
    EXPECT_FALSE(store.info(a)->deleted);
    store.setProtected(a, false, true);
    EXPECT_FALSE(store.info(c)->isProtected);
    EXPECT_NO_THROW(store.trashNote(a));
}

TEST_F(StoreTest, ProtectedNotesKeepTheirLinksWhenANoteIsRenamed)
{
    const Id target = add(cpp, std::nullopt, "Target");
    const Id open = add(cpp, std::nullopt, "Open", "[[Target]]"), locked = add(cpp, std::nullopt, "Locked", "[[Target]]");
    store.setProtected(locked, true, false);
    const auto result = store.setTitle(target, "New");
    EXPECT_EQ(result.changed, 1);
    EXPECT_EQ(result.untouched, 1);
    EXPECT_EQ(store.note(open)->content, "[[New]]");
    EXPECT_EQ(store.note(locked)->content, "[[Target]]");
}

TEST_F(StoreTest, RenamingToATitleThatIsTakenKeepsLinksUnambiguous)
{
    const Id target = add(cpp, std::nullopt, "Target"), source = add(cpp, std::nullopt, "Source", "[[Target]]");
    add(work, std::nullopt, "Taken");
    store.setTitle(target, "Taken");
    const auto links = store.resolveLink(store.info(target)->uuid);
    EXPECT_EQ(store.note(source)->content, "[[" + store.info(target)->uuid + "]]");
    ASSERT_EQ(links.size(), 1u);
    EXPECT_EQ(links[0].id, target);
}

TEST_F(StoreTest, TagsWithBlanksCanBeSearched)
{
    store.addTag(add(cpp, std::nullopt, "A", "common"), "two words");
    add(cpp, std::nullopt, "B", "common");
    EXPECT_EQ(titles(store.search("tag:\"two words\"")), (Titles{"A"}));
    EXPECT_EQ(titles(store.search("common TAG:\"Two Words\"")), (Titles{"A"}));
    EXPECT_NO_THROW((void)store.search("tag:\"open"));
}

TEST_F(StoreTest, NamesWithSignsOfALinkHaveRawLinks)
{
    const Id brackets = add(cpp, std::nullopt, "[]"), index = add(cpp, std::nullopt, "std::map::operator[]"), plain = add(cpp, std::nullopt, "or");
    EXPECT_EQ(store.linkTo(brackets), "[[[[[]]]]]");
    EXPECT_EQ(store.linkTo(index), "[[[[std::map::operator[]]]]]");
    EXPECT_EQ(store.linkTo(index, "the index"), "[[" + store.info(index)->uuid + "|the index]]") << "a raw link has no other text";
    const Id source = add(cpp, std::nullopt, "Source", store.linkTo(brackets) + " " + store.linkTo(index) + " [[or]] [[or|either]] [[[[missing | one]]]]");
    ASSERT_EQ(store.backlinks(brackets).size(), 1u);
    ASSERT_EQ(store.backlinks(index).size(), 1u);
    ASSERT_EQ(store.resolveLink("[[[]]]", source).size(), 1u);
    ASSERT_EQ(store.wantedNotes(cpp.id).size(), 1u);
    EXPECT_EQ(store.wantedNotes(cpp.id)[0].title, "missing | one");
    // New titles are followed to and fro.
    store.setTitle(plain, "||");
    store.setTitle(brackets, "brackets");
    EXPECT_EQ(store.note(source)->content, "[[brackets]] [[[[std::map::operator[]]]]] [[[[||]]]] [[" + store.info(plain)->uuid + "|either]] [[[[missing | one]]]]");
    EXPECT_EQ(store.backlinks(plain).size(), 1u);
}

TEST_F(StoreTest, LongTitlesAreLinkedByUuid)
{
    const Id a = add(cpp, std::nullopt, std::string(101, 'x'));
    EXPECT_EQ(store.linkTo(a).substr(2, 36), store.info(a)->uuid);
    EXPECT_EQ(store.linkTo(add(cpp, std::nullopt, std::string(100, 'y'))).substr(2, 100), std::string(100, 'y'));
}

TEST(Store, VaultsOfTheFirstFormatAreUpgraded)
{
    const auto file = std::filesystem::temp_directory_path() / ("treemd-store-" + newUuid() + ".sqlite3");
    Id id = 0, source = 0;
    {
        Store store(file);
        const Tree tree = store.createTree("T");
        id = store.createNote(tree.id, std::nullopt, "Žluťoučký kůň").id;
        source = store.createNote(tree.id, std::nullopt, "Source").id;
        store.setContent(source, "[[žluťoučký KŮŇ]]");
        // As the first format was.
        store.database().execute("DROP TABLE sheet_chart; DROP TABLE sheet_cell; DROP TABLE sheet_column; DROP TABLE sheet; DROP TABLE note_source; DROP TABLE source; DROP TABLE wanted_note; DROP TABLE note_alias; DROP TABLE saved_search; ALTER TABLE note DROP COLUMN secret; DROP TABLE task; DROP TABLE reminder; DROP TABLE note_version_detail; DROP TABLE note_version; DROP INDEX note_title_key; ALTER TABLE note DROP COLUMN title_key; ALTER TABLE note DROP COLUMN protected; PRAGMA user_version = 1;");
    }
    const std::filesystem::path copy = file.string() + ".v1.bak";
    std::filesystem::create_directories(copy / "in the way");
    EXPECT_THROW(Store{file}, ModelError) << "no upgrade without a copy";
    {
        Database untouched(file);
        auto version = untouched.query("PRAGMA user_version");
        version.step();
        EXPECT_EQ(version.number(0), 1);
    }
    std::filesystem::remove_all(copy);
    {
        Store store(file);
        ASSERT_TRUE(store.upgradeBackup().has_value());
        EXPECT_EQ(*store.upgradeBackup(), copy);
        {
            Database old(copy);
            auto row = old.query("SELECT (SELECT user_version FROM pragma_user_version), (SELECT count(*) FROM note), (SELECT content FROM note WHERE id = ?)", source);
            row.step();
            EXPECT_EQ(row.number(0), 1);
            EXPECT_EQ(row.number(1), 2);
            EXPECT_EQ(row.text(2), "[[žluťoučký KŮŇ]]");
        }
        ASSERT_EQ(store.resolveLink("žluťoučký kůň").size(), 1u);
        EXPECT_FALSE(store.info(id)->isProtected);
        EXPECT_EQ(titles(store.backlinks(id)), (Titles{"Source"}));
        EXPECT_EQ(titles(store.search("zlutoucky")), (Titles{"Žluťoučký kůň", "Source"}));
        EXPECT_EQ(store.setTitle(id, "Kůň").changed, 1);
        EXPECT_EQ(store.note(source)->content, "[[Kůň]]");
    }
    {
        // The copy is a vault that can be used, and one that is up to date is not copied.
        Store again(file);
        EXPECT_FALSE(again.upgradeBackup().has_value());
        Store fromCopy(copy);
        EXPECT_EQ(fromCopy.info(id)->title, "Žluťoučký kůň");
        again.database().execute("PRAGMA user_version = 99");
    }
    EXPECT_THROW(Store{file}, ModelError) << "a newer format is not touched";
    for (const char* suffix : {"", "-wal", "-shm", ".v1.bak", ".v1.bak-wal", ".v1.bak-shm", ".v1.bak.v1.bak"})
        std::filesystem::remove(file.string() + suffix);
}

TEST_F(StoreTest, OnlyNotesOfTheTrashThatAreNotProtectedArePurged)
{
    const Id a = add(cpp, std::nullopt, "A"), b = add(cpp, a, "B");
    EXPECT_THROW((void)store.purgeNote(a), ModelError) << "not in the trash";
    store.trashNote(a);
    // As a vault from elsewhere may be; any number but 0 means protected.
    store.database().run("UPDATE note SET protected = 2 WHERE id = ?", b);
    EXPECT_TRUE(store.info(b)->isProtected);
    EXPECT_THROW((void)store.purgeNote(a), ModelError);
    EXPECT_THROW((void)store.emptyTrash(), ModelError);
    store.restoreNote(a);
    EXPECT_THROW(store.trashNote(b), ModelError);
    EXPECT_THROW(store.setContent(b, "x"), ModelError);
    EXPECT_THROW((void)store.deleteTree(cpp.id), ModelError);
}

TEST_F(StoreTest, RenamingLeavesCodeAlone)
{
    const Id old = add(cpp, std::nullopt, "Old");
    const std::string text = "text [[Old]]\n\n    [[Old]] indented\n\n> ```\n> [[Old]] quoted\n> ```\n\n<!-- [[Old]] comment -->\n\n- item\n\n    [[Old]] in the item\n";
    const Id source = add(cpp, std::nullopt, "Source", text);
    store.setTitle(old, "New");
    EXPECT_EQ(store.note(source)->content, "text [[New]]\n\n    [[Old]] indented\n\n> ```\n> [[Old]] quoted\n> ```\n\n<!-- [[Old]] comment -->\n\n- item\n\n    [[New]] in the item\n");
}

TEST_F(StoreTest, TitlesThatDifferInCaseOnlyAreToldApart)
{
    const Id upper = add(cpp, std::nullopt, "Example"), lower = add(cpp, std::nullopt, "example");
    const Id source = add(cpp, std::nullopt, "Source", "[[Example]] [[EXAMPLE]]");
    ASSERT_EQ(store.resolveLink("Example").size(), 1u);
    const Id other = add(cpp, std::nullopt, "Other", "[[Example]]");
    (void)other;
    EXPECT_EQ(titles(store.backlinks(upper)), (Titles{"Other", "Source"}));
    EXPECT_EQ(titles(store.backlinks(lower)), (Titles{"Source"})) << "only the link that may mean both";
    store.setTitle(upper, "Renamed");
    EXPECT_EQ(store.note(source)->content, "[[Renamed]] [[EXAMPLE]]") << "a link that means one note follows it";
}

TEST(Store, OtherDatabasesAreRefused)
{
    const auto file = std::filesystem::temp_directory_path() / ("treemd-store-" + newUuid() + ".sqlite3");
    const auto clean = [&] {
        for (const char* suffix : {"", "-wal", "-shm"})
            std::filesystem::remove(file.string() + suffix);
    };
    {
        Database other(file);
        other.execute("CREATE TABLE something (id INTEGER)");
    }
    EXPECT_THROW(Store{file}, std::exception) << "a database of another program";
    {
        Database other(file);
        auto tables = other.query("SELECT count(*) FROM sqlite_master WHERE type = 'table'");
        tables.step();
        EXPECT_EQ(tables.number(0), 1) << "nothing was written into it";
    }
    clean();
    {
        Store store(file);
        store.database().execute("DROP TABLE note_property");
    }
    EXPECT_THROW(Store{file}, std::exception) << "a damaged one";
    clean();
}

TEST_F(StoreTest, EarlierStatesAreKept)
{
    store.setHistoryRules(0, 3);
    const Id a = add(cpp, std::nullopt, "A", "one");
    EXPECT_TRUE(store.versions(a).empty()) << "an empty new note is no state to come back to";
    store.setContent(a, "two");
    store.setContent(a, "two");
    store.setTitle(a, "B");
    ASSERT_EQ(store.versions(a).size(), 2u);
    EXPECT_EQ(store.versions(a)[0].content, "two");
    EXPECT_EQ(store.versions(a)[0].title, "A");
    EXPECT_EQ(store.versions(a)[1].content, "one");

    store.restoreVersion(store.versions(a)[1].id);
    EXPECT_EQ(store.note(a)->content, "one");
    EXPECT_EQ(store.note(a)->title, "A");
    EXPECT_EQ(store.versions(a)[0].content, "two") << "what was there before is not lost";
    EXPECT_EQ(store.versions(a)[0].title, "B");
    EXPECT_EQ(titles(store.search("one")), (Titles{"A"})) << "the search knows it";

    for (int i = 0; i < 10; ++i)
        store.setContent(a, std::to_string(i));
    EXPECT_EQ(store.versions(a).size(), 3u) << "only the newest ones";
    EXPECT_EQ(store.versions(a)[0].content, "8");
    EXPECT_THROW(store.restoreVersion(12345), ModelError);

    store.setProtected(a, true, false);
    EXPECT_THROW(store.restoreVersion(store.versions(a)[0].id), ModelError);
    store.setProtected(a, false, false);
    store.trashNote(a);
    (void)store.emptyTrash();
    auto rest = store.database().query("SELECT count(*) FROM note_version");
    rest.step();
    EXPECT_EQ(rest.number(0), 0);
}

TEST_F(StoreTest, NotEveryChangeMakesAVersion)
{
    const Id a = add(cpp, std::nullopt, "A", "one");
    for (const char* text : {"two", "three", "four"})
        store.setContent(a, text);
    ASSERT_EQ(store.versions(a).size(), 1u);
    EXPECT_EQ(store.versions(a)[0].content, "one") << "the state before the writing began";
    store.database().execute("UPDATE note_version SET kept_at = kept_at - 11 * 60 * 1000");
    store.setContent(a, "five");
    ASSERT_EQ(store.versions(a).size(), 2u);
    EXPECT_EQ(store.versions(a)[0].content, "four");
    store.keepVersion(a);
    EXPECT_EQ(store.versions(a)[0].content, "five") << "in any case";
    store.keepVersion(a);
    EXPECT_EQ(store.versions(a).size(), 3u) << "but not twice";
}

TEST_F(StoreTest, TagsAndPropertiesHaveAHistory)
{
    using Tags = std::vector<std::string>;
    using Properties = std::vector<Property>;
    store.setHistoryRules(0, 100);
    const Id a = add(cpp, std::nullopt, "A");
    EXPECT_TRUE(store.addTag(a, "one"));
    EXPECT_TRUE(store.versions(a).empty()) << "an empty new note is no state to come back to";
    EXPECT_FALSE(store.addTag(a, "ONE"));
    store.removeTag(a, "none");
    EXPECT_TRUE(store.versions(a).empty()) << "nothing has changed";
    store.setProperty(a, "x", "1");
    store.setProperty(a, "x", "1");
    ASSERT_EQ(store.versions(a).size(), 1u);
    EXPECT_TRUE(store.versions(a)[0].hasDetails);
    EXPECT_EQ(store.versions(a)[0].tags, (Tags{"one"}));
    EXPECT_TRUE(store.versions(a)[0].properties.empty());
    store.setProperty(a, "b", "2");
    store.setContent(a, "text");
    store.removeTag(a, "one");
    store.addTag(a, "two");
    store.removeProperty(a, "x");
    EXPECT_TRUE(store.renameProperty(a, "b", "c"));
    const auto versions = store.versions(a);
    ASSERT_EQ(versions.size(), 7u);
    EXPECT_EQ(versions[0].properties, (Properties{{"b", "2"}}));
    EXPECT_EQ(versions[3].content, "text");
    EXPECT_EQ(versions[3].tags, (Tags{"one"}));
    EXPECT_EQ(versions[3].properties, (Properties{{"x", "1"}, {"b", "2"}}));
    for (std::size_t i = 1; i < versions.size(); ++i)
        EXPECT_GE(versions[i - 1].writtenAt, versions[i].writtenAt);

    // All of it comes back as one step, in the order of then.
    store.restoreVersion(versions[3].id);
    EXPECT_EQ(store.tags(a), (Tags{"one"}));
    EXPECT_EQ(store.properties(a), (Properties{{"x", "1"}, {"b", "2"}}));
    EXPECT_EQ(store.versions(a).size(), 8u);
    EXPECT_EQ(store.versions(a)[0].tags, (Tags{"two"}));
    EXPECT_EQ(store.versions(a)[0].properties, (Properties{{"c", "2"}}));
    store.restoreVersion(store.versions(a)[0].id);
    EXPECT_EQ(store.tags(a), (Tags{"two"}));
    EXPECT_EQ(store.properties(a), (Properties{{"c", "2"}}));

    // Icon and colour are one change.
    const auto before = store.versions(a).size();
    store.setLook(a, "🌲", "red");
    EXPECT_EQ(store.versions(a).size(), before + 1);
    store.setLook(a, "🌲", "red");
    EXPECT_EQ(store.versions(a).size(), before + 1);

    // A version of before format 10 does not know them, so they stay.
    store.database().run("DELETE FROM note_version_detail");
    store.database().run("UPDATE note_version SET details = 0");
    const auto old = store.versions(a).back();
    EXPECT_FALSE(old.hasDetails);
    store.restoreVersion(old.id);
    EXPECT_EQ(store.note(a)->content, "");
    EXPECT_EQ(store.tags(a), (Tags{"two"}));
    EXPECT_EQ(store.properties(a).size(), 3u);
    {
        const Store::HistoryPause pause(store, a);
        store.setProperty(a, "quiet", "yes");
        store.setContent(a, "quiet");
    }
    EXPECT_EQ(store.versions(a)[0].content, "text");
    store.trashNote(a);
    store.purgeNote(a);
    auto left = store.database().query("SELECT count(*) FROM note_version_detail");
    left.step();
    EXPECT_EQ(left.number(0), 0);
    expectSound();
}

TEST_F(StoreTest, TheFirstTagAfterAnUpgradeCanBeTakenBack)
{
    // What was kept up to version 0.7.3 does not tell the tags, so it cannot stand for a note without any.
    const Id a = add(cpp, std::nullopt, "A");
    store.setContent(a, "text");
    store.keepVersion(a);
    store.database().run("UPDATE note_version SET details = 0");
    store.addTag(a, "one");
    ASSERT_EQ(store.versions(a).size(), 2u);
    EXPECT_TRUE(store.versions(a)[0].hasDetails);
    EXPECT_TRUE(store.versions(a)[0].tags.empty());
    EXPECT_EQ(store.versions(a)[0].content, "text");
    store.addTag(a, "two");
    EXPECT_EQ(store.versions(a).size(), 2u) << "from then on as always";
    store.restoreVersion(store.versions(a)[0].id);
    EXPECT_TRUE(store.tags(a).empty());
}

TEST(Store, ACopyOfTheDatabaseIsWholeAndReplacesNothing)
{
    const auto directory = std::filesystem::temp_directory_path() / ("treemd-backup-" + newUuid());
    std::filesystem::create_directories(directory);
    {
        Store store(directory / "tree-md.sqlite3");
        const Id note = store.createNote(store.createTree("T").id, std::nullopt, "Kůň").id;
        store.setContent(note, "one");
        const auto first = store.backUpInto(directory, "copy");
        store.setContent(note, "two");
        const auto second = store.backUpInto(directory, "copy");
        EXPECT_EQ(first, directory / "copy.sqlite3");
        EXPECT_EQ(second, directory / "copy-2.sqlite3");
        EXPECT_EQ(Store(first).note(note)->content, "one");
        Store copy(second);
        EXPECT_EQ(copy.note(note)->content, "two");
        EXPECT_EQ(copy.search("kun").size(), 1u);
        EXPECT_ANY_THROW(store.backUpInto(directory / "missing", "copy"));
        EXPECT_FALSE(std::filesystem::exists(directory / "copy.sqlite3.new"));
    }
    std::filesystem::remove_all(directory);
}

TEST(Store, TheTreeKnowsIconsAndColours)
{
    Store store(":memory:");
    const Id tree = store.createTree("T").id, a = store.createNote(tree, std::nullopt, "A").id, b = store.createNote(tree, std::nullopt, "B").id;
    store.setProperty(b, "Icon", "x");
    store.setLook(a, " \U0001F525 ", "red");
    store.setLook(b, "y", "");
    const auto notes = store.treeNotes(tree);
    EXPECT_EQ(notes[0].icon, "\U0001F525");
    EXPECT_EQ(notes[0].color, "red");
    EXPECT_EQ(notes[1].icon, "y");
    EXPECT_EQ(notes[1].color, "");
    ASSERT_EQ(store.properties(b).size(), 1u);
    EXPECT_EQ(store.properties(b)[0].key, "Icon") << "the key stays as it was written";
    store.setLook(a, "", "");
    EXPECT_TRUE(store.properties(a).empty());
    EXPECT_TRUE(Store::isLook("Color"));
    EXPECT_FALSE(Store::isLook("colours"));
}

TEST(StoreHistory, AVersionThatComesBackLeavesTheHistoryOfOtherNotes)
{
    Store store(":memory:");
    store.setHistoryRules(0, 100);
    const Id tree = store.createTree("T").id, a = store.createNote(tree, std::nullopt, "Old").id, b = store.createNote(tree, std::nullopt, "B").id;
    store.setContent(a, "text");
    store.setTitle(a, "New");
    store.setContent(b, "see [[New]]");
    const auto versions = store.versions(a);
    const auto old = std::ranges::find_if(versions, [](const Version& each) { return each.title == "Old"; });
    ASSERT_NE(old, versions.end());
    store.restoreVersion(old->id);
    EXPECT_EQ(store.note(b)->content, "see [[Old]]");
    ASSERT_FALSE(store.versions(b).empty()) << "its text was changed, too";
    EXPECT_EQ(store.versions(b)[0].content, "see [[New]]");
}
