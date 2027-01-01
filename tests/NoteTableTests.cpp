#include <gtest/gtest.h>

#include <set>

#include "treemd/core/NoteTable.hpp"
#include "treemd/core/Query.hpp"
#include "treemd/core/Sources.hpp"
#include "treemd/core/Store.hpp"
#include "treemd/core/utils/Utils.hpp"

using namespace treemd::core;

namespace
{
    
    class NoteTableTest : public ::testing::Test
    {
    protected:
        Store store{":memory:"};
        Id tree = store.createTree("Garden").id, other = store.createTree("C++").id;
        Id garden = add("Garden"), trees = add("Trees", garden), apple = add("Apple", trees, "See [[Pear]] and [[Trees]]."), pear = add("Pear", trees), tool = add("Spade", garden, "for [[Apple]]");

        Id add(const std::string& title, std::optional<Id> parent = std::nullopt, const std::string& text = {}, Id in = 0)
        {
            const Id id = store.createNote(in == 0 ? tree : in, parent, title).id;
            store.setContent(id, text);
            return id;
        }
        std::string found(const std::string& query, Id here = 0)
        {
            std::set<std::string> titles;
            for (const auto& hit : store.search(query, 100, 0, here))
                EXPECT_TRUE(titles.insert(hit.note.title).second) << hit.note.title;
            return join({titles.begin(), titles.end()}, ",");
        }
        /// Rows by lines and cells by "|"; what stands below the table comes behind it.
        std::string made(const std::string& text, Id here = 0, const std::function<bool(Id)>& shown = {})
        {
            std::string result;
            for (const auto& block : notetable::make(store, text, here, shown).children)
            {
                if (block.kind != md::BlockKind::Table)
                    result += "(" + md::plainText(block.spans) + ")\n";
                for (const auto& row : block.children)
                {
                    std::vector<std::string> cells;
                    for (const auto& cell : row.children)
                        cells.push_back(md::plainText(cell.spans));
                    result += join(cells, "|") + "\n";
                }
            }
            return result;
        }
        static std::string join(const std::vector<std::string> &parts,
                                const char *separator) {
          return treemd::core::utils::join(parts, separator);
        }
    };
}

TEST(Query, ComparesAndSplits)
{
    EXPECT_LT(compareValues("9", "10"), 0);
    EXPECT_GT(compareValues("-1.5", "-2"), 0);
    EXPECT_EQ(compareValues(" 3.50", "3.5"), 0);
    EXPECT_LT(compareValues("2026-09-30", "2026-10-01"), 0);
    EXPECT_EQ(compareValues("Růže", "ruze"), 0);
    EXPECT_LT(compareValues("100", "a"), 0);
    EXPECT_FALSE(isNumber("1.2.3") || isNumber("-") || isNumber("") || isNumber("."));
    EXPECT_EQ(alternatives("a b OR \"c OR d\" OR e"), (std::vector<std::string>{"a b", "\"c OR d\"", "e"}));
    EXPECT_EQ(alternatives("OR a FOR ORB or b OR"), (std::vector<std::string>{"a FOR ORB or b"}));
    EXPECT_TRUE(alternatives(" OR ").empty());
    const auto unknown = parseQuery("tga:work std::vector http://x C:\\dir parent: 12:30 \"a:b\"", {}, 0).unknown;
    EXPECT_EQ(unknown, (std::vector<std::string>{"tga:work", "parent:"}));
}

TEST_F(NoteTableTest, TheSearchKnowsPlacesAndLinks)
{
    EXPECT_EQ(found("parent:garden"), "Spade,Trees");
    EXPECT_EQ(found("below:Garden"), "Apple,Pear,Spade,Trees");
    EXPECT_EQ(found("below:Garden -below:Trees"), "Spade,Trees");
    EXPECT_EQ(found("below:" + store.info(trees)->uuid), "Apple,Pear");
    EXPECT_EQ(found("links-to:apple"), "Spade");
    EXPECT_EQ(found("linked-from:apple"), "Pear,Trees");
    EXPECT_EQ(found("parent:nothing"), "");
    EXPECT_EQ(found("-parent:garden tree:garden"), "Apple,Garden,Pear") << "also a root, which has no parent";
    EXPECT_EQ(found("title:pea OR links-to:apple"), "Pear,Spade");
    EXPECT_EQ(found("title:pea OR title:pear"), "Pear");

    EXPECT_EQ(found("below:this", trees), "Apple,Pear");
    EXPECT_EQ(found("links-to:this", trees), "Apple");
    const Id vector = add("std::vector", std::nullopt, "", other);
    EXPECT_EQ(found("tree:this", vector), "std::vector");
    EXPECT_EQ(found("below:this"), "") << "without a note it is a name";

    store.trashNote(pear);
    EXPECT_EQ(found("below:trees"), "Apple");
    EXPECT_EQ(found("linked-from:apple"), "Trees");
}

TEST_F(NoteTableTest, TheSearchKnowsWhatNotesHave)
{
    store.addTag(apple, "fruit");
    store.addAlias(apple, "Malus domestica");
    store.setProperty(apple, "Height", "9");
    store.setProperty(pear, "Height", "10.5");
    store.setProperty(tool, "Height", "tall");
    store.setProperty(tool, "title", "Sir");
    Sources sources(store);
    Source book;
    book.title = "Trees of the world";
    Citation citation;
    citation.noteId = pear;
    citation.source.id = sources.save(book);
    sources.cite(citation);
    EXPECT_EQ(found("has:tags"), "Apple");
    EXPECT_EQ(found("has:aliases"), "Apple");
    EXPECT_EQ(found("alias:domest"), "Apple");
    EXPECT_EQ(found("has:sources"), "Pear");
    EXPECT_EQ(found("has:properties -has:tags"), "Pear,Spade");
    EXPECT_EQ(found("has:children"), "Garden,Trees");
    EXPECT_EQ(found("-has:parent"), "Garden");
    EXPECT_EQ(found("has:links"), "Apple,Spade");
    EXPECT_EQ(found("tree:garden -has:backlinks"), "Garden,Spade");
    EXPECT_EQ(found("has:attachments OR has:tasks OR has:reminders"), "");
    EXPECT_EQ(found("height:>9"), "Pear") << "as numbers, and not what is none";
    EXPECT_EQ(found("height:>=9"), "Apple,Pear");
    EXPECT_EQ(found("height:<10"), "Apple");
    EXPECT_EQ(found("height:>b"), "Spade");
    EXPECT_EQ(found("title:sir"), "") << "the title of the note is meant";
    EXPECT_EQ(found("property.title:sir"), "Spade");
}

TEST_F(NoteTableTest, HasTheColumnsAndTheOrderThatAreWritten)
{
    store.addTag(apple, "fruit");
    store.addTag(apple, "sweet");
    store.setProperty(apple, "Height", "9");
    store.setProperty(pear, "height", "10");
    EXPECT_EQ(made("below:trees\ncolumns: title, tags, height as How tall, parent, linked-from\nsort: height desc"),
              "Title|Tags|How tall|Parent|Linked from\n"
              "Pear||10|Trees|Apple\n"
              "Apple|fruit, sweet|9|Trees|Spade\n");
    EXPECT_EQ(made("tree:garden\ncolumns: title, path, children\nsort: height, children desc"),
              "Title|Path|Children\n"
              "Apple|Garden › Trees|\n"
              "Pear|Garden › Trees|\n"
              "Garden||Trees, Spade\n"
              "Trees|Garden|Apple, Pear\n"
              "Spade|Garden|\n")
        << "who has no height comes last";
    EXPECT_EQ(made("below:this\nColumns: title, tree\nlimit: 1", trees), "Title|Tree\nApple|Garden\n(The first 1 of 2 notes.)\n");
    const std::string plain = made("title:apple");
    EXPECT_EQ(plain.substr(0, 19), "Title|Tags|Changed\n");

    const auto table = notetable::make(store, "title:apple\ncolumns: title, links", 0);
    const auto& cells = table.children.at(0).children.at(1).children;
    ASSERT_EQ(cells.at(0).spans.size(), 1u);
    EXPECT_EQ(cells[0].spans[0].kind, md::SpanKind::WikiLink);
    EXPECT_EQ(cells[0].spans[0].target, store.info(apple)->uuid);
    EXPECT_EQ(cells.at(1).spans.size(), 3u) << "two links and what is between them";
}

TEST_F(NoteTableTest, EveryLineHasToFit)
{
    add("Apple pie", std::nullopt, "", other);
    EXPECT_EQ(made("tree:garden\ntitle:apple OR title:pear\ncolumns: title"), "Title\nApple\nPear\n");
    EXPECT_EQ(made("title:apple OR title:pear\ncolumns: title\ntree:garden OR title:pie\n-links-to:trees"), "Title\nApple pie\nPear\n");
    EXPECT_EQ(notetable::read("a \"b\nc OR d").query, "a \"b\" c OR a \"b\" d");
    std::string many;
    for (int i = 0; i < 30; ++i)
        many += "title:a OR title:p\n";
    EXPECT_NE(made(many).find("too many OR"), std::string::npos);
    EXPECT_EQ(made("tree:garden OR parent:x\ntitle:pear OR title:spade OR parent:x\ncolumns: title"), "Title\nPear\nSpade\n(No note is called 'x'.)\n") << "said once";
}

TEST_F(NoteTableTest, SaysWhatIsWrong)
{
    EXPECT_EQ(made("").substr(0, 13), "(Write which ");
    EXPECT_EQ(made("columns: title").substr(0, 13), "(Write which ");
    EXPECT_EQ(made("tag:nobody"), "(No note fits.)\n");
    EXPECT_EQ(made("parent:Gardn"), "(No note fits.)\n(No note is called 'Gardn'.)\n");
    EXPECT_EQ(made("tga:work"), "(No note fits.)\n('tga:work' is no condition, as no note has a property of this name; it is searched for as a word.)\n");
    EXPECT_EQ(made("title:apple\ncolumns: title\nlimit: many"), "Title\nApple\n('limit: many' is no number of rows.)\n");
    for (const char* odd : {"limit: 0", "limit: 99999999999999999999", "limit: -1", "columns: ,, ", "sort: desc", "sort: ,", "OR", "\"", ":", "columns", "title:", "-", "a\nb\"c", "columns: as x"})
        made(odd);
}

TEST_F(NoteTableTest, WhatIsNotShownIsNowhere)
{
    const auto shown = [this](Id id) { return id == trees || id == apple; };
    EXPECT_EQ(made("tree:garden\ncolumns: title, path, parent, children, links, linked-from, tree", 0, shown),
              "Title|Path|Parent|Children|Links|Linked from|Tree\n"
              "Apple|Trees|Trees||Trees||\n"
              "Trees|||Apple||Apple|\n");
}
