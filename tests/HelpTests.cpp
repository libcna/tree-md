#include <gtest/gtest.h>

#include <fstream>
#include <set>

#include "RemovedDirectory.hpp"
#include "treemd/core/Help.hpp"
#include "treemd/core/Markdown.hpp"
#include "treemd/core/utils/Utils.hpp"
#include "treemd/core/WikiLink.hpp"

using namespace treemd::core;
using namespace treemd::core::utils;

namespace
{
    class HelpTest : public ::testing::Test
    {
    protected:
        RemovedDirectory root{std::filesystem::temp_directory_path() / ("treemd-help-" + newUuid())};
        Vault vault{root / "vault"};
        Store& store = vault.store();
    };
}

TEST_F(HelpTest, IsATreeWhoseLinksLeadToItsOwnNotes)
{
    const Tree mine = store.createTree("Mine");
    store.createNote(mine.id, std::nullopt, "Tasks"); // the user has a note of the same title
    const Id first = writeHelp(vault);
    const auto tree = helpTree(store);
    ASSERT_TRUE(tree.has_value());
    EXPECT_EQ(tree->name, "Tree MD");
    const auto notes = store.treeNotes(tree->id);
    EXPECT_EQ(notes.size(), helpPages().size());
    EXPECT_GE(notes.size(), 50u);
    EXPECT_EQ(notes.front().id, first);
    std::set<std::string> titles;
    for (const auto& note : notes)
    {
        EXPECT_TRUE(titles.insert(note.title).second) << note.title;
        EXPECT_FALSE(note.icon.empty()) << note.title;
        const std::string text = store.note(note.id)->content;
        for (const auto& link : scanWikiLinks(text))
        {
            const auto targets = store.resolveLink(link.target, note.id);
            ASSERT_EQ(targets.size(), 1u) << note.title << ": " << link.target;
            EXPECT_EQ(targets[0].treeId, tree->id) << note.title;
        }
        EXPECT_TRUE(note.id == first || !store.backlinks(note.id).empty()) << note.title << " is not linked from anywhere";
        const auto headings = md::outline(md::parse(text));
        ASSERT_FALSE(headings.empty()) << note.title;
        EXPECT_EQ(headings.front().level, 1) << note.title;
    }
    EXPECT_TRUE(store.wantedNotes(tree->id).empty());
}

TEST_F(HelpTest, TakesThePlaceOfTheTreeOfThisName)
{
    const Tree first = store.createTree("A");
    const Tree old = store.createTree("tree md"); // names are compared without regard to case
    const Tree last = store.createTree("Z");
    const Note own = store.createNote(old.id, std::nullopt, "Own");
    std::ofstream(root / "file.txt") << "x";
    const Attachment file = vault.attach(own.id, root / "file.txt");
    const auto path = vault.attachmentFile(file);
    ASSERT_TRUE(std::filesystem::exists(path));

    // Nothing happens if a note there is protected.
    store.setProtected(own.id, true, false);
    EXPECT_THROW(writeHelp(vault), ModelError);
    EXPECT_TRUE(store.info(own.id).has_value());
    EXPECT_TRUE(std::filesystem::exists(path));
    EXPECT_EQ(store.trees().size(), 3u);

    store.setProtected(own.id, false, false);
    writeHelp(vault);
    const auto trees = store.trees();
    ASSERT_EQ(trees.size(), 3u);
    EXPECT_EQ(trees[0].id, first.id);
    EXPECT_EQ(trees[1].name, "Tree MD");
    EXPECT_EQ(trees[2].id, last.id);
    EXPECT_FALSE(store.info(own.id).has_value());
    EXPECT_FALSE(std::filesystem::exists(path));
}
