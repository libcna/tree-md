#include <gtest/gtest.h>

#include <algorithm>

#include "RemovedDirectory.hpp"
#include "treemd/core/Store.hpp"
#include "treemd/core/utils/Utils.hpp"
#include "treemd/core/WikiLink.hpp"

using namespace treemd::core;
using namespace treemd::core::utils;

namespace
{
    using Names = std::vector<std::string>;

    class NameTest : public ::testing::Test
    {
    protected:
        Store store{":memory:"};
        Id cpp = store.createTree("C++").id, work = store.createTree("Work").id;

        Id add(const std::string& title, const std::string& content = {}, Id tree = 0)
        {
            const Id id = store.createNote(tree == 0 ? cpp : tree, std::nullopt, title).id;
            store.setContent(id, content);
            return id;
        }
        Names wanted(Id tree = 0)
        {
            Names names;
            for (const auto& each : store.wantedNotes(tree == 0 ? cpp : tree))
                names.push_back(each.title);
            return names;
        }
        Id only(const std::string& target)
        {
            const auto found = store.resolveLink(target);
            EXPECT_EQ(found.size(), 1u) << target;
            return found.empty() ? 0 : found.front().id;
        }
    };
}

TEST_F(NameTest, AnAliasIsANameOfTheNote)
{
    const Id vector = add("std::vector", "dynamic array"), text = add("Text", "[[vec]] and [[Pole]]");
    EXPECT_TRUE(store.addAlias(vector, "  vec "));
    EXPECT_TRUE(store.addAlias(vector, "Dynamické pole"));
    EXPECT_FALSE(store.addAlias(vector, "VEC")) << "it has it already";
    EXPECT_FALSE(store.addAlias(vector, "STD::vector")) << "that is its title";
    EXPECT_FALSE(store.addAlias(vector, " "));
    EXPECT_EQ(store.aliases(vector), (Names{"vec", "Dynamické pole"}));
    EXPECT_EQ(only("vec"), vector);
    EXPECT_EQ(only("DYNAMICKÉ POLE"), vector);
    ASSERT_EQ(store.backlinks(vector).size(), 1u);
    EXPECT_EQ(store.backlinks(vector)[0].id, text);
    EXPECT_EQ(store.noteLinks(), (std::vector<std::pair<Id, Id>>{{text, vector}}));

    // It is found by it.
    const auto quick = store.quickFind("dynamicke");
    ASSERT_EQ(quick.size(), 1u);
    EXPECT_EQ(quick[0].alias, "Dynamické pole");
    EXPECT_EQ(store.quickFind("vector")[0].alias, "");
    EXPECT_TRUE(store.quickFind("vec", 50, work).empty());
    ASSERT_FALSE(store.search("vec").empty());
    EXPECT_EQ(store.search("vec")[0].note.id, vector);
    EXPECT_EQ(store.search("namicke").size(), 1u);
    EXPECT_EQ(store.linkTo(vector, "vec"), "[[std::vector|vec]]");

    store.setProtected(vector, true, false);
    EXPECT_THROW((void)store.addAlias(vector, "x"), ModelError);
    EXPECT_THROW(store.removeAlias(vector, "vec"), ModelError);
    store.setProtected(vector, false, false);
    store.removeAlias(vector, "Vec");
    EXPECT_EQ(store.aliases(vector), (Names{"Dynamické pole"}));
    EXPECT_TRUE(store.resolveLink("vec").empty());
}

TEST_F(NameTest, ANameOfSeveralNotesMeansEachOfThem)
{
    const Id a = add("Array"), b = add("std::array"), text = add("Text", "[[Array]]");
    store.addAlias(b, "Array");
    EXPECT_EQ(store.resolveLink("array").size(), 2u);
    EXPECT_EQ(store.linkTo(a), "[[" + store.info(a)->uuid + "|Array]]");
    // Nobody knows which one was meant, so the link stays.
    store.setTitle(a, "Field");
    EXPECT_EQ(store.note(text)->content, "[[Array]]");
    EXPECT_EQ(only("Array"), b);
    // An alias does not change with the title, and links by it stay.
    store.setTitle(b, "std::array<T, N>");
    EXPECT_EQ(only("Array"), b);
    EXPECT_EQ(store.note(text)->content, "[[Array]]");
    // A title that another note has as an alias is not good for links any more.
    add("Two", "[[Field]]");
    store.setTitle(a, "array");
    EXPECT_EQ(store.note(only("Two"))->content, "[[" + store.info(a)->uuid + "]]");
}

TEST_F(NameTest, AnAliasTakesNoLinkAway)
{
    const Id delta = add("delta"), other = add("Other"), third = add("Third"), text = add("Text", "[[Delta]]");
    ASSERT_EQ(only("Delta"), delta);
    store.addAlias(other, "Delta");
    const auto meant = store.resolveLink("Delta");
    ASSERT_EQ(meant.size(), 2u) << "it asks now";
    EXPECT_EQ(meant[0].id, delta);
    EXPECT_EQ(only("delta"), delta) << "exactly its title";
    EXPECT_EQ(store.backlinks(delta).size(), 1u);
    // Nor from another alias, whatever its case.
    store.addAlias(other, "Omega");
    ASSERT_EQ(only("OMEGA"), other);
    store.addAlias(third, "OMEGA");
    EXPECT_EQ(store.resolveLink("OMEGA").size(), 2u);
    // The link does not follow one of two.
    store.setTitle(delta, "epsilon");
    EXPECT_EQ(store.note(text)->content, "[[Delta]]");
    // A link by an identifier can mean only the note that has it.
    EXPECT_THROW((void)store.addAlias(other, store.info(delta)->uuid), ModelError);
    EXPECT_THROW((void)store.addAlias(other, newUuid()), ModelError);
}

TEST_F(NameTest, ALinkMeansAnotherNoteThanItsOwn)
{
    const Id here = add("copy on write", "see [[copy on write]]"), there = add("Copy On Write", {}, work), outside = add("Outside", "[[copy on write]] [[COPY ON WRITE]]");
    const auto ids = [](const std::vector<NoteInfo>& notes) {
        std::vector<Id> result;
        for (const auto& note : notes)
            result.push_back(note.id);
        return result;
    };
    using Ids = std::vector<Id>;
    // Also if the own title is written exactly so and that of the other one is not.
    EXPECT_EQ(ids(store.resolveLink("copy on write", here)), Ids{there});
    EXPECT_EQ(ids(store.resolveLink("copy on write", outside)), Ids{here});
    EXPECT_EQ(store.resolveLink("COPY ON WRITE", outside).size(), 2u) << "from elsewhere nobody knows";
    EXPECT_EQ(ids(store.backlinks(there)), (Ids{here, outside}));
    EXPECT_EQ(ids(store.backlinks(here)), Ids{outside});
    const auto lines = store.noteLinks();
    EXPECT_TRUE(std::ranges::contains(lines, std::pair(here, there)));
    EXPECT_FALSE(std::ranges::contains(lines, std::pair(here, here)));

    // A third one: now it has to ask, but not for itself.
    const Id third = add("Third");
    store.addAlias(third, "copy on write");
    EXPECT_EQ(store.resolveLink("copy on write", here).size(), 2u);
    store.removeAlias(third, "copy on write");

    // The link follows the note that it means, and stays when its own gets another title.
    store.setTitle(here, "This one");
    EXPECT_EQ(store.note(here)->content, "see [[copy on write]]");
    store.setTitle(here, "copy on write");
    store.setTitle(there, "COW");
    EXPECT_EQ(store.note(here)->content, "see [[COW]]");
    EXPECT_EQ(store.note(outside)->content, "[[" + store.info(here)->uuid + "]] [[COPY ON WRITE]]") << "the first one has followed the title there and back";

    // Without another one it is the note itself.
    const Id alone = add("Alone", "[[alone]]");
    EXPECT_EQ(ids(store.resolveLink("alone", alone)), Ids{alone});
    store.setTitle(alone, "Lonely");
    EXPECT_EQ(store.note(alone)->content, "[[Lonely]]");
}

TEST_F(NameTest, NamesMayHaveSigns)
{
    for (const std::string title : {"operator[]", "f(x)", "{a; b}", "a.b-c;", "C#", "std::vector<int>", "a_b_c", "a*b*c", "~x & y", "\"quoted\"", "50 % (approx.)", "a/b", "[draft] plan", "a|b", "`code`", "<b>"})
    {
        const Id id = add(title, "text");
        EXPECT_EQ(store.info(id)->title, title);
        // A link to it leads to it, however it has to be written.
        const std::string link = store.linkTo(id);
        const auto found = scanWikiLinks("see " + link + " there");
        ASSERT_EQ(found.size(), 1u) << link;
        EXPECT_EQ(only(found[0].target), id) << link;
        EXPECT_EQ(store.quickFind(title).front().id, id) << title;
        EXPECT_TRUE(store.addAlias(id, "also " + title));
        EXPECT_EQ(only("also " + title), id);
        EXPECT_TRUE(store.addWanted(work, title));
    }
    EXPECT_EQ(wanted(work).size(), 16u);
}

TEST_F(NameTest, TheUserWantsNotes)
{
    add("There");
    store.addAlias(only("There"), "Other name");
    EXPECT_TRUE(store.addWanted(cpp, " std::map\n"));
    EXPECT_FALSE(store.addWanted(cpp, "STD::MAP"));
    EXPECT_TRUE(store.addWanted(work, "std::map")) << "each tree has its own";
    EXPECT_THROW((void)store.addWanted(cpp, " "), ModelError);
    EXPECT_THROW((void)store.addWanted(cpp, "there"), ModelError);
    EXPECT_THROW((void)store.addWanted(cpp, "other NAME"), ModelError);
    EXPECT_TRUE(store.addWanted(work, "There")) << "there is none in this tree";
    EXPECT_EQ(wanted(), (Names{"std::map"}));

    // A note that gets the name fulfils it, by its title or an alias, and only in its tree.
    const Id elsewhere = add("std::map", {}, work), note = add("Map");
    ASSERT_TRUE(store.wantedNamed(cpp, "STD::map").has_value());
    EXPECT_FALSE(store.wantedNamed(cpp, "std::map")->exists);
    EXPECT_TRUE(store.wantedNamed(work, "std::map")->exists);
    EXPECT_EQ(store.info(elsewhere)->treeId, work);
    store.addAlias(note, "Std::Map");
    EXPECT_TRUE(store.wantedNamed(cpp, "std::map")->exists) << "only the user takes it away";
    store.removeWanted(store.wantedNamed(cpp, "std::map")->id);
    EXPECT_TRUE(wanted().empty());

    store.addWanted(cpp, "std::set");
    const Note made = store.createWanted(store.wantedNotes(cpp)[0].id, note);
    EXPECT_EQ(store.pathText(made.id), "C++ / Map / std::set");
    EXPECT_TRUE(wanted().empty());
    EXPECT_THROW((void)store.createWanted(4711), ModelError);
    store.deleteTree(work);
}

TEST_F(NameTest, ANoteCanBeWantedBesideOneOfThisName)
{
    const Id there = add("Library"), text = add("Text", "[[STL]]");
    store.removeWanted(store.wantedNamed(cpp, "STL")->id);
    store.addAlias(there, "STL");
    EXPECT_THROW((void)store.addWanted(cpp, "stl"), ModelError);
    EXPECT_TRUE(store.addWanted(cpp, "STL", true));
    EXPECT_TRUE(store.wantedNamed(cpp, "STL")->exists);
    EXPECT_FALSE(store.addWanted(cpp, "STL")) << "it is in the list, so there is nothing to refuse";
    EXPECT_TRUE(store.addWanted(cpp, "library", true)) << "a title, too";
    // It stays whatever becomes of links and notes, and the link means the note that is there.
    store.setContent(text, "");
    store.trashNote(there);
    EXPECT_FALSE(store.wantedNamed(cpp, "STL")->exists);
    store.restoreNote(there);
    store.setContent(text, "[[STL]]");
    EXPECT_EQ(wanted(), (Names{"library", "STL"}));
    EXPECT_EQ(only("STL"), there);

    // Now both are called so.
    const Id made = store.createWanted(store.wantedNamed(cpp, "STL")->id).id;
    EXPECT_EQ(store.info(made)->title, "STL");
    EXPECT_EQ(store.aliases(there), (Names{"STL"}));
    EXPECT_EQ(store.resolveLink("STL").size(), 2u);
    EXPECT_EQ(wanted(), (Names{"library"}));
}

TEST_F(NameTest, AWantedNoteCanTakeTheAlias)
{
    const Id there = add("Library"), kept = add("Kept"), elsewhere = add("Elsewhere", {}, work), text = add("Text", "[[C#]] [[c#]]");
    for (const Id id : {there, kept, elsewhere})
        store.addAlias(id, "C#");
    store.addAlias(there, "other");
    store.setProtected(kept, true, false);
    store.addWanted(cpp, "C#", true);
    ASSERT_EQ(store.resolveLink("C#").size(), 3u);
    const Id made = store.createWanted(store.wantedNamed(cpp, "C#")->id, std::nullopt, Store::AT_END, true).id;
    EXPECT_EQ(store.aliases(there), (Names{"other"}));
    EXPECT_EQ(store.aliases(kept), (Names{"C#"})) << "protected";
    EXPECT_TRUE(store.aliases(elsewhere).empty()) << "links lead to notes of all trees";
    store.setProtected(kept, false, false);
    store.removeAlias(kept, "C#");
    EXPECT_EQ(only("C#"), made);
    ASSERT_EQ(store.backlinks(made).size(), 1u);
    EXPECT_EQ(store.backlinks(made)[0].id, text);
    EXPECT_TRUE(wanted().empty());
}

TEST_F(NameTest, TheNotesOfANameTellByWhichTheyHaveIt)
{
    const Id byAlias = add("Library"), byTitle = add("STL"), both = add("Both"), elsewhere = add("STL", {}, work);
    store.addAlias(byAlias, "Stl");
    store.addAlias(both, "stl");
    store.setTitle(both, "STL");
    const auto found = store.notesNamed(cpp, "stl");
    ASSERT_EQ(found.size(), 3u);
    EXPECT_EQ(found[0].id, byTitle);
    EXPECT_EQ(found[0].alias, "");
    EXPECT_EQ(found[1].id, both);
    EXPECT_EQ(found[1].alias, "") << "the title counts";
    EXPECT_EQ(found[2].id, byAlias);
    EXPECT_EQ(found[2].alias, "Stl");
    ASSERT_EQ(store.notesNamed(work, "stl").size(), 1u);
    EXPECT_EQ(store.notesNamed(work, "stl")[0].id, elsewhere);
}

TEST_F(NameTest, LinksWantNotes)
{
    const Id there = add("There"), text = add("Text", "[[There]] [[std::map]] [[STD::map|again]] ![[picture.png]] `[[code]]`");
    EXPECT_EQ(wanted(), (Names{"std::map"}));
    EXPECT_TRUE(store.wantedNotes(cpp)[0].byLink);
    EXPECT_EQ(store.wantedNotes(cpp)[0].links, 1);
    const Id second = add("Second", "[[std::map]] [[" + newUuid() + "]]");
    EXPECT_EQ(store.wantedNotes(cpp)[0].links, 2);

    // What was half written goes again, and with the last link the name.
    store.setContent(text, "[[std::m]]");
    EXPECT_EQ(wanted(), (Names{"std::m", "std::map"}));
    store.setContent(text, "[[std::multimap]]");
    EXPECT_EQ(wanted(), (Names{"std::map", "std::multimap"}));
    store.setContent(second, "");
    EXPECT_EQ(wanted(), (Names{"std::multimap"}));
    // Unless the user wants it.
    EXPECT_FALSE(store.addWanted(cpp, "std::multimap"));
    store.setContent(text, "nothing");
    EXPECT_EQ(wanted(), (Names{"std::multimap"}));

    // The same when the user has kept it.
    store.setContent(text, "[[kept]]");
    store.keepWanted(store.wantedNamed(cpp, "kept")->id);
    store.setContent(text, "nothing");
    ASSERT_TRUE(store.wantedNamed(cpp, "kept").has_value());
    store.removeWanted(store.wantedNamed(cpp, "kept")->id);

    // What the user has removed does not come back with the next letter.
    store.setContent(text, "[[gone]]");
    store.removeWanted(store.wantedNotes(cpp)[0].id);
    store.setContent(text, "[[gone]] and more");
    EXPECT_EQ(wanted(), (Names{"std::multimap"}));

    // The tree counts, also when the link leads to a note of another one.
    add("Abroad", {}, work);
    store.setContent(text, "[[Abroad]]");
    EXPECT_EQ(wanted(), (Names{"Abroad", "std::multimap"}));
    store.moveNote(text, work, std::nullopt);
    EXPECT_EQ(wanted(), (Names{"std::multimap"}));
    store.setContent(text, "[[There]]");
    EXPECT_EQ(wanted(work), (Names{"There"}));
    store.trashNote(text);
    EXPECT_TRUE(wanted(work).empty());
    store.restoreNote(text);
    EXPECT_EQ(wanted(work), (Names{"There"}));

    // Links that follow a new title want nothing.
    store.setContent(second, "[[There]]");
    store.setTitle(there, "Here");
    EXPECT_EQ(store.note(second)->content, "[[Here]]");
    EXPECT_EQ(wanted(), (Names{"std::multimap"}));
}

TEST_F(NameTest, ALinkThatFollowsATitleOfAnotherTreeWantsTheNewName)
{
    const Id old = add("Old", {}, work), text = add("Text", "[[Old]]");
    ASSERT_EQ(wanted(), (Names{"Old"}));
    store.setTitle(old, "New");
    EXPECT_EQ(store.note(text)->content, "[[New]]");
    EXPECT_EQ(wanted(), (Names{"New"}));
    EXPECT_TRUE(wanted(work).empty());
    // One that the user has kept stays beside it.
    store.keepWanted(store.wantedNamed(cpp, "New")->id);
    store.setTitle(old, "Newer");
    EXPECT_EQ(wanted(), (Names{"New", "Newer"}));
}

TEST_F(NameTest, ANameThatIsGoneIsWantedIfALinkNeedsIt)
{
    const Id note = add("Note"), text = add("Text", "[[alias]] [[Note]]");
    ASSERT_EQ(wanted(), (Names{"alias"}));
    store.addAlias(note, "Alias");
    store.addAlias(note, "unused");
    store.removeWanted(store.wantedNamed(cpp, "alias")->id);
    store.removeAlias(note, "unused");
    EXPECT_TRUE(wanted().empty());
    store.removeAlias(note, "Alias");
    EXPECT_EQ(wanted(), (Names{"alias"}));
    // In the trash, and back.
    store.trashNote(note);
    EXPECT_EQ(wanted(), (Names{"alias", "Note"}));
    store.restoreNote(note);
    EXPECT_EQ(wanted(), (Names{"alias"}));
    // To another tree, and back.
    store.moveNote(note, work, std::nullopt);
    EXPECT_EQ(wanted(), (Names{"alias", "Note"}));
    store.moveNote(note, cpp, std::nullopt);
    EXPECT_EQ(wanted(), (Names{"alias"}));
    // A link that cannot follow a new title, as its note is protected.
    store.setProtected(text, true, false);
    store.setTitle(note, "Renamed");
    EXPECT_EQ(wanted(), (Names{"alias", "Note"}));
    // Both notes at once: nothing links any more.
    store.setProtected(text, false, false);
    store.trashNote(text);
    EXPECT_TRUE(wanted().empty());
}

TEST_F(NameTest, WhatIsInTheTrashAlreadyWantsNothingAgain)
{
    const Id parent = add("Parent");
    const auto child = [&](const std::string& name, const std::string& content = {}) {
        const Id id = store.createNote(cpp, parent, name).id;
        store.setContent(id, content);
        return id;
    };
    add("Text", "[[Child]] [[missing]]");
    const auto remove = [&](const std::string& name) { store.removeWanted(store.wantedNamed(cpp, name).value().id); };
    // One child goes before its parent. It has the name and a link that the user does not want in the list.
    store.trashNote(child("Child", "[[missing]]"));
    ASSERT_EQ(wanted(), (Names{"Child", "missing"}));
    remove("Child");
    remove("missing");
    store.trashNote(parent);
    EXPECT_TRUE(wanted().empty()) << "the parent goes";
    store.restoreNote(parent);
    EXPECT_TRUE(wanted().empty()) << "the parent comes back, the child does not";
    store.moveNote(parent, work, std::nullopt);
    EXPECT_TRUE(wanted().empty()) << "the parent goes to another tree";
    EXPECT_TRUE(wanted(work).empty()) << "a link in the trash wants nothing there";
    store.moveNote(parent, cpp, std::nullopt);
    // A child that goes with its parent still does.
    child("Second");
    add("More", "[[Second]]");
    store.trashNote(parent);
    EXPECT_EQ(wanted(), (Names{"Second"}));
    store.restoreNote(parent);
    EXPECT_TRUE(wanted().empty());
}

TEST_F(NameTest, TheNotesWithALinkAreThoseOfTheTree)
{
    const Id first = add("First", "[[+++]]"), second = add("second", "x [[+++|label]] [[+++]]");
    add("Only the text", "+++");
    add("Abroad", "[[+++]]", work);
    store.trashNote(add("Thrown away", "[[+++]]"));
    const auto links = store.wantedNamed(cpp, "+++");
    ASSERT_TRUE(links.has_value());
    EXPECT_EQ(links->links, 2);
    const auto notes = store.wantedBy(links->id);
    ASSERT_EQ(notes.size(), 2u);
    EXPECT_EQ(notes[0].id, first);
    EXPECT_EQ(notes[1].id, second);
}

TEST_F(NameTest, AnEncryptedTextGivesNoNamesAway)
{
    const Id diary = add("Diary", "[[the secret place]]");
    ASSERT_EQ(wanted().size(), 1u);
    store.choosePassword("x");
    store.encrypt({diary});
    EXPECT_TRUE(wanted().empty());
    store.setContent(diary, "[[another one]]");
    EXPECT_TRUE(wanted().empty());
    store.decrypt({diary});
    EXPECT_EQ(wanted(), (Names{"another one"}));
}

TEST_F(NameTest, ALinkToAHeadingIsALinkToItsNote)
{
    const Id garden = add("Garden", "# Tomatoes\n\n## Water [daily]\n");
    const Id a = add("A", "[[Garden#Tomatoes]] [[garden#water daily|water]] [[#Here]] [[Shed#Tools]]");
    EXPECT_EQ(only("Garden#Tomatoes"), garden);
    EXPECT_EQ(store.readLink("Garden#Tomatoes"), (LinkReading{"Garden", "Tomatoes"}));
    ASSERT_EQ(store.backlinks(garden).size(), 1u);
    for (const auto& each : store.noteLinks())
        EXPECT_EQ(each, std::pair(a, garden));
    EXPECT_EQ(wanted(), (Names{"Shed"})) << "the note is wanted, not its heading";
    EXPECT_EQ(store.resolveLink("#Here", a).size(), 1u);
    EXPECT_TRUE(store.resolveLink("#Here").empty());

    // The links follow a new title and keep their headings.
    EXPECT_EQ(store.setTitle(garden, "Yard").changed, 1);
    EXPECT_EQ(store.note(a)->content, "[[Yard#Tomatoes]] [[Yard#water daily|water]] [[#Here]] [[Shed#Tools]]");
    // By the identifier if the name also is that of another note, or if the whole would be too long.
    const std::string uuid = store.info(garden)->uuid;
    const std::string longName = std::string(95, 'x');
    store.setTitle(garden, longName);
    EXPECT_EQ(store.note(a)->content, "[[" + uuid + "#Tomatoes]] [[" + uuid + "#water daily|water]] [[#Here]] [[Shed#Tools]]");
    EXPECT_EQ(store.backlinks(garden).size(), 1u);
    EXPECT_EQ(store.targetOf(garden, "Tomatoes"), uuid + "#Tomatoes");
    store.setTitle(garden, "Garden");
    EXPECT_EQ(store.targetOf(garden, "Water [daily]"), "Garden#Water daily");
    EXPECT_EQ(store.targetOf(garden, std::string(95, 'y')), "") << "no link can have it";
    add("garden");
    EXPECT_EQ(store.targetOf(garden, "Tomatoes"), "Garden#Tomatoes") << "exactly this name";
    add("Garden");
    EXPECT_EQ(store.targetOf(garden, "Tomatoes"), uuid + "#Tomatoes");
}

TEST_F(NameTest, ANewTitleLeadsNoLinkToAHeadingToAnotherNote)
{
    const Id original = add("Original", "# Details\n\n# Other"), other = add("Renamed#Details");
    const Id a = add("A", "[[Original#Details]] [[Original#Other]] [[Original]]");
    const std::string uuid = store.info(original)->uuid;
    store.setTitle(original, "Renamed");
    EXPECT_EQ(store.note(a)->content, "[[" + uuid + "#Details]] [[Renamed#Other]] [[Renamed]]");
    EXPECT_EQ(store.backlinks(original).size(), 1u);
    EXPECT_TRUE(store.backlinks(other).empty());
    // Its own title of before is no other note, but an alias stays and would mean the whole note.
    const Id c = add("New#Part", "# Part"), b = add("B", "[[New#Part#Part]]");
    store.setTitle(c, "New");
    EXPECT_EQ(store.note(b)->content, "[[New#Part]]");
    store.setTitle(c, "Old");
    store.addAlias(c, "New#Part");
    store.setTitle(c, "New");
    EXPECT_EQ(store.note(b)->content, "[[" + store.info(c)->uuid + "#Part]]");
}

TEST_F(NameTest, ATitleWithANumberSignGoesBeforeAHeading)
{
    const Id c = add("C", "# .NET");
    const Id a = add("A", "[[C#.NET]] [[C# basics]] [[#top]]");
    EXPECT_EQ(only("C#.NET"), c);
    EXPECT_EQ(wanted(), (Names{"C# basics"}));
    // As soon as a note has the whole name, the link means it; and the heading again when that one is gone.
    const auto check = [&](Id net) {
        EXPECT_EQ(only("C#.NET"), net);
        EXPECT_EQ(store.backlinks(net).size(), 1u);
        EXPECT_EQ(store.backlinks(c).size(), 0u);
    };
    const auto gone = [&] {
        EXPECT_EQ(only("C#.NET"), c);
        EXPECT_EQ(store.backlinks(c).size(), 1u);
        EXPECT_EQ(wanted(), (Names{"C# basics"}));
    };
    const Id net = add("C#.NET");
    check(net);
    store.trashNote(net);
    gone();
    store.restoreNote(net);
    check(net);
    store.setTitle(net, "Other", false);
    gone();
    store.addAlias(net, "c#.net");
    check(net);
    store.removeAlias(net, "C#.net");
    gone();
    store.setTitle(net, "C#.NET");
    check(net);
    EXPECT_EQ(store.setTitle(net, "Dot#Net").changed, 1);
    EXPECT_EQ(store.note(a)->content, "[[Dot#Net]] [[C# basics]] [[#top]]");
    EXPECT_EQ(store.backlinks(net).size(), 1u);
    // In another tree that is deleted.
    store.setContent(a, "[[C#x]]");
    add("C#x", {}, work);
    EXPECT_EQ(store.backlinks(c).size(), 0u);
    (void)store.deleteTree(work);
    EXPECT_EQ(store.backlinks(c).size(), 1u);
    // Also a name that begins with the sign.
    store.setContent(a, "[[#top]]");
    const Id top = add("#top");
    EXPECT_EQ(store.backlinks(top).size(), 1u);
}

TEST(HeadingLinks, ThoseOfAnOlderVersionAreReadAnewAtTheStart)
{
    RemovedDirectory root{std::filesystem::temp_directory_path() / ("treemd-heads-" + newUuid())};
    std::filesystem::create_directories(root);
    const auto file = root / "notes.sqlite3";
    Id tree = 0, note = 0;
    {
        Store store(file);
        tree = store.createTree("T").id;
        note = store.createNote(tree, std::nullopt, "Note").id;
        const Id a = store.createNote(tree, std::nullopt, "A").id;
        store.setContent(a, "[[Note#One]]");
        // What 0.5.1 would have kept of this text.
        store.database().run("UPDATE link SET target = 'Note#One', target_key = 'note#one' WHERE source_id = ?", a);
        store.database().run("INSERT INTO wanted_note(id, tree_id, title, title_key, by_link, created_at) VALUES (77, ?, 'Note#One', 'note#one', 1, 0)", tree);
    }
    Store store(file);
    EXPECT_EQ(store.backlinks(note).size(), 1u);
    EXPECT_TRUE(store.wantedNotes(tree).empty());
}

TEST(NumberTest, NoNumberIsGivenTwiceAlsoAfterANewStart)
{
    const RemovedDirectory root{std::filesystem::temp_directory_path() / ("treemd-numbers-" + newUuid())};
    std::filesystem::create_directories(root);
    const std::string file = (root / "tree-md.sqlite3").string();
    // Numbers that are ahead of the clock: many were made at once, or the clock was put back.
    const Id ahead = nowMillis() + 1'000'000'000;
    Id tree = 0, note = 0, search = 0, wanted = 0, linked = 0;
    {
        Store store(file);
        tree = store.createTree("C++").id;
        note = store.createNote(tree, std::nullopt, "Linking").id;
        store.saveSearch("Before", "x");
        store.database().run("UPDATE saved_search SET id = ?", ahead);
        store.saveSearch("Same", "x");
        search = store.savedSearches().back().id;
        EXPECT_GT(search, ahead);
        for (const auto& each : store.savedSearches())
            store.removeSavedSearch(each.id);

        store.addWanted(tree, "Before");
        store.database().run("UPDATE wanted_note SET id = ?", ahead + 1000);
        store.addWanted(tree, "Same");
        wanted = store.wantedNamed(tree, "Same")->id;
        EXPECT_GT(wanted, ahead + 1000);
        store.setContent(note, "[[Linked]]");
        linked = store.wantedNamed(tree, "Linked")->id;
        EXPECT_GT(linked, wanted);
        store.setContent(note, "");
        for (const auto& each : store.wantedNotes(tree))
            store.removeWanted(each.id);
        ASSERT_TRUE(store.savedSearches().empty() && store.wantedNotes(tree).empty());
    }
    {
        Store store(file);
        store.saveSearch("Same", "x");
        EXPECT_GT(store.savedSearches().back().id, search);
        store.setContent(note, "[[Linked]]");
        EXPECT_GT(store.wantedNamed(tree, "Linked")->id, linked);
        store.addWanted(tree, "Same");
        EXPECT_GT(store.wantedNamed(tree, "Same")->id, linked);
    }
}
