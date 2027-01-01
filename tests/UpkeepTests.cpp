#include <gtest/gtest.h>

#include "RemovedDirectory.hpp"
#include "treemd/core/Upkeep.hpp"
#include "treemd/core/utils/Utils.hpp"

using namespace treemd::core;
using namespace treemd::core::utils;

namespace
{
    class UpkeepTest : public ::testing::Test
    {
    protected:
        RemovedDirectory root{std::filesystem::temp_directory_path() / ("treemd-upkeep-" + newUuid())};
        Vault vault{root};
        Store& store = vault.store();
        Id tree = store.createTree("T").id;
        Id add(const std::string& title, const std::string& text)
        {
            const Id id = store.createNote(tree, std::nullopt, title).id;
            store.setContent(id, text);
            return id;
        }
    };
}

TEST_F(UpkeepTest, FindsWhatLeadsNowhere)
{
    const Id a = add("A", "[[B]] [[gone]] ![[used.png]] [f](attachment:two%20words.txt)");
    add("B", "");
    const Id c = add("C", "[[C]] alone");
    store.trashNote(add("D", "[[also gone]]"));
    for (const char* name : {"used.png", "two words.txt", "unused.txt", "lost.txt"})
        (void)vault.attachData(a, name, "x");
    std::filesystem::remove(*vault.attachmentFile(a, "lost.txt"));

    const auto report = checkLinks(vault);
    ASSERT_EQ(report.broken.size(), 1u);
    EXPECT_EQ(report.broken[0].source.id, a);
    EXPECT_EQ(report.broken[0].target, "gone");
    ASSERT_EQ(report.alone.size(), 1u);
    EXPECT_EQ(report.alone[0].id, c) << "a link to itself does not count";
    ASSERT_EQ(report.attachments.size(), 2u);
    EXPECT_EQ(report.attachments[0].attachment.fileName, "lost.txt");
    EXPECT_TRUE(report.attachments[0].missing);
    EXPECT_EQ(report.attachments[1].attachment.fileName, "unused.txt");
    EXPECT_FALSE(report.attachments[1].missing);
}

TEST_F(UpkeepTest, ReplacesInTheChosenNotes)
{
    const Id a = add("A", "first\nThe Colour of colours, ČERVENÁ"), b = add("B", "colour"), locked = add("C", "colour");
    store.setProtected(locked, true, false);
    ReplaceOptions options{"colour", "color"};
    EXPECT_EQ(replaceAll("The Colour of colours", options), "The color of colors");
    options.wholeWords = true;
    EXPECT_EQ(replaceAll("The Colour of colours", options), "The color of colours");
    options.matchCase = true;
    EXPECT_EQ(replaceAll("The Colour of colours, colour", options), "The Colour of colours, color");
    EXPECT_EQ(replaceAll("Je ČERVENÁ červená", {"červená", "modrá"}), "Je modrá modrá");
    EXPECT_EQ(replaceAll("aaa", {"a", "aa"}), "aaaaaa");
    EXPECT_EQ(replaceAll("aaa", {"", "x"}), "aaa");

    options = {"colour", "color"};
    const auto plan = planReplace(store, options);
    ASSERT_EQ(plan.hits.size(), 2u);
    EXPECT_EQ(plan.isProtected, 1);
    EXPECT_EQ(plan.hits[0].count, 2);
    EXPECT_EQ(plan.hits[0].before, "The Colour of colours, ČERVENÁ");
    EXPECT_EQ(plan.hits[0].after, "The color of colors, ČERVENÁ");
    EXPECT_EQ(store.note(b)->content, "colour") << "a plan changes nothing";

    EXPECT_EQ(applyReplace(store, options, {a}), 2);
    EXPECT_EQ(store.note(a)->content, "first\nThe color of colors, ČERVENÁ");
    EXPECT_EQ(store.note(b)->content, "colour");
    ASSERT_FALSE(store.versions(a).empty());
    EXPECT_EQ(store.versions(a)[0].content, "first\nThe Colour of colours, ČERVENÁ");
    // All or none.
    EXPECT_THROW(applyReplace(store, options, {b, locked}), ModelError);
    EXPECT_EQ(store.note(b)->content, "colour");
}

TEST_F(UpkeepTest, FindsLinksToHeadingsThatAreNotThere)
{
    add("B", "# One\n\n## Two\n\ntext");
    const Id a = add("A", "# Mine\n\n[[B#one]] [[B#One#Two]] [[#mine]] [[B#Three]] [[B#Three|again]] [[#Yours]] [[B#Two#One]]");
    const auto report = checkLinks(vault);
    std::vector<std::string> targets;
    for (const auto& each : report.broken)
    {
        EXPECT_EQ(each.source.id, a);
        targets.push_back(each.target);
    }
    EXPECT_EQ(targets, (std::vector<std::string>{"B › Three", "Yours", "B › Two#One"}));
}
