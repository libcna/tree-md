#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <iostream>
#include <random>

#include <gtest/gtest.h>

#include "treemd/core/Connections.hpp"
#include "treemd/core/Markdown.hpp"

using namespace treemd::core;

namespace
{
    class ConnectionsTest : public ::testing::Test
    {
    protected:
        Store store{":memory:"};
        Id tree = store.createTree("T").id;
        Id add(const std::string& title, const std::string& text = {}, Id in = 0)
        {
            const Id id = store.createNote(in != 0 ? in : tree, std::nullopt, title).id;
            store.setContent(id, text);
            return id;
        }
        /// "title: words" of each.
        static std::vector<std::string> shown(const std::vector<Mention>& mentions)
        {
            std::vector<std::string> result;
            for (const auto& each : mentions)
                result.push_back(each.note.title + ": " + each.phrase);
            return result;
        }
        std::vector<std::string> here(const std::string& text)
        {
            if (reader == 0)
                reader = add("The reader");
            store.setContent(reader, text);
            return shown(unlinkedMentions(store, reader).here);
        }
        std::string text(Id id) { return store.note(id)->content; }
        Id reader = 0;
    };
    using Shown = std::vector<std::string>;
}

TEST_F(ConnectionsTest, NamesAreFoundInATextAsWords)
{
    add("Red soup");
    add("Soup");
    store.addAlias(add("Kůň"), "mare");
    add("Copy-and-swap");
    EXPECT_EQ(here("A red  SOUP, a soup and a Soup."), (Shown{"Red soup: red  SOUP", "Soup: soup"})) << "each note once, the longest name first";
    EXPECT_EQ(here("Můj kun a Mare"), (Shown{"Kůň: kun"})) << "diacritics do not count, and an alias is a name";
    EXPECT_EQ(here("a mare"), (Shown{"Kůň: mare"}));
    EXPECT_EQ(here("copy and swap, „soup“ – **red-soup**"), (Shown{"Copy-and-swap: copy and swap", "Soup: soup", "Red soup: red-soup"}));
    EXPECT_EQ(here("soups, xsoup, soup_x, soup.txt, me@soup.cz, red\nsoup"), (Shown{"Soup: soup"})) << "only that of the last line is a word of its own";
    EXPECT_TRUE(here("The reader").empty()) << "not the note itself";
}

TEST_F(ConnectionsTest, WhatIsNoPlainTextIsLeftOut)
{
    add("Soup");
    EXPECT_TRUE(here("`soup` [[x|soup]] [soup](a.html) [soup][1] https://a.org/soup ![soup](x.png) <b title=\"soup\">x</b> <!-- soup -->\n\n```\nsoup\n```\n\n    soup\n\n[1]: soup").empty());
    EXPECT_EQ(here("[[Soup]] and soup"), Shown{}) << "it is linked already";
    EXPECT_EQ(here("# Soup\n\n| a |\n|---|\n| x |"), Shown{"Soup: Soup"});
}

TEST_F(ConnectionsTest, NamesOfPrograms)
{
    add("vector");
    add("std::vector");
    add("RAII");
    add("C++");
    add("operator<");
    EXPECT_EQ(here("std::vector"), Shown{"std::vector: std::vector"});
    EXPECT_EQ(here("vector::size, std::list, my::vector"), Shown{});
    EXPECT_EQ(here("raii"), Shown{}) << "capitals inside of a word count";
    EXPECT_EQ(here("RAII in C++-like code"), (Shown{"RAII: RAII", "C++: C++"}));
    EXPECT_EQ(here("operator<= is not operator< here"), Shown{"operator<: operator<"});
}

TEST_F(ConnectionsTest, OrdinaryWordsAreNoMentions)
{
    const Id value = add("value"), rare = add("value type");
    for (int i = 0; i < 20; ++i)
        add("N" + std::to_string(i), "Some value");
    EXPECT_EQ(here("The value of a value type"), Shown{"value type: value type"});
    const auto found = unlinkedMentions(store, value);
    EXPECT_TRUE(found.elsewhere.empty());
    EXPECT_EQ(found.tooCommon, Shown{"value"});
    EXPECT_EQ(shown(unlinkedMentions(store, rare).elsewhere), Shown{"The reader: value type"});
}

TEST_F(ConnectionsTest, OtherNotesThatMentionThisOne)
{
    const Id soup = add("Soup");
    add("Red soup");
    add("B", "I like soup, and soup likes me.");
    add("A", "The first line.\nA long line that goes on and on for many words before it comes to the soup which is followed by many more words than fit.");
    add("Linked", "[[Soup]] and soup");
    add("Longer", "red soup");
    add("Elsewhere", "soup", store.createTree("Other").id);
    store.trashNote(add("Gone", "soup"));
    store.setProtected(add("Locked", "soup"), true, false);
    const Id secret = add("Secret", "soup");
    store.choosePassword("password");
    store.encrypt({secret});

    const auto found = unlinkedMentions(store, soup).elsewhere;
    ASSERT_EQ(shown(found), (Shown{"A: soup", "B: soup", "Locked: soup"}));
    EXPECT_EQ(found[0].before, "…on and on for many words before it comes to the ");
    EXPECT_EQ(found[0].after, " which is followed by many more words than fit.");
    EXPECT_EQ(found[1].before, "I like ");
    EXPECT_TRUE(found[1].canLink);
    EXPECT_FALSE(found[2].canLink);
    EXPECT_TRUE(unlinkedMentions(store, secret).here.empty());

    const auto few = unlinkedMentions(store, soup, 2);
    EXPECT_EQ(few.elsewhere.size(), 2u);
    EXPECT_TRUE(few.moreElsewhere);
    EXPECT_FALSE(few.moreHere);
}

TEST_F(ConnectionsTest, AMentionBecomesALink)
{
    const Id soup = add("Red soup"), horse = add("Kůň");
    store.addAlias(soup, "Broth");
    const Id a = add("A", "`red soup` and Red Soup, red soup"), b = add("B", "Broth"), c = add("C", "kun"), d = add("D", "| a | b |\n|---|---|\n| red-soup | x |");
    EXPECT_EQ(linkMention(store, a, soup), "Red Soup");
    EXPECT_EQ(text(a), "`red soup` and [[Red Soup]], red soup");
    EXPECT_EQ(store.versions(a).front().content, "`red soup` and Red Soup, red soup") << "it can be brought back";
    EXPECT_EQ(linkMention(store, b, soup), "Broth");
    EXPECT_EQ(text(b), "[[Broth]]");
    EXPECT_EQ(linkMention(store, c, horse), "kun");
    EXPECT_EQ(text(c), "[[Kůň|kun]]") << "what is read stays";
    EXPECT_EQ(linkMention(store, d, soup), "red-soup");
    const auto table = md::parse(text(d)).children.at(0);
    ASSERT_EQ(table.kind, md::BlockKind::Table);
    ASSERT_EQ(table.children.at(1).children.size(), 2u) << "the bar of the link does not end the cell";
    EXPECT_EQ(md::plainText(table.children.at(1).children[0].spans) + "|" + md::plainText(table.children.at(1).children[1].spans), "red-soup|x");
    for (const Id id : {a, b, d})
        EXPECT_EQ(store.linkedNotes(id).front().id, soup);
    EXPECT_EQ(linkMention(store, b, horse), std::nullopt);

    // Another note of this name, also in another tree: only the identifier tells which one is meant.
    (void)store.createNote(store.createTree("Other").id, std::nullopt, "Red soup");
    const Id e = add("E", "red soup");
    EXPECT_EQ(linkMention(store, e, soup), "red soup");
    EXPECT_EQ(text(e), "[[" + store.info(soup)->uuid + "|red soup]]");

    const Id locked = add("Locked", "red soup");
    store.setProtected(locked, true, false);
    EXPECT_THROW((void)linkMention(store, locked, soup), ModelError);
    EXPECT_EQ(text(locked), "red soup");
}

TEST_F(ConnectionsTest, SimilarNotesShareSeldomWordsAndTags)
{
    const Id a = add("Tomato soup", "Cook tomatoes with basil and the garlic."), b = add("Pizza", "Dough, tomatoes, basil, garlic."), c = add("Garden", "Basil grows in the sun.");
    add("Car", "The wheels and the engine.");
    const Id tagged = add("Bread", "Flour.");
    store.addTag(a, "food");
    store.addTag(tagged, "Food");
    const Id linked = add("Tomato", "tomatoes basil garlic [[Tomato soup]]");
    add("Elsewhere", "tomatoes basil garlic", store.createTree("Other").id);

    const auto found = similarNotes(store, a);
    std::vector<Id> ids;
    for (const auto& each : found)
        ids.push_back(each.note.id);
    EXPECT_NE(std::ranges::find(ids, b), ids.end());
    EXPECT_NE(std::ranges::find(ids, tagged), ids.end());
    EXPECT_EQ(std::ranges::find(ids, linked), ids.end()) << "a link connects them already";
    EXPECT_EQ(std::ranges::find(ids, c), ids.end()) << "one word alone is chance";
    EXPECT_EQ(ids.size(), 2u);
    for (const auto& each : found)
        if (each.note.id == b)
        {
            auto words = each.words;
            std::ranges::sort(words);
            EXPECT_EQ(words, (Shown{"basil", "garlic", "tomatoes"}));
        }
        else
            EXPECT_EQ(each.tags, Shown{"food"});
    EXPECT_TRUE(similarNotes(store, add("Empty")).empty());
    EXPECT_EQ(similarNotes(store, a, 1).size(), 1u);
}

TEST_F(ConnectionsTest, TheTextOfAnEncryptedNoteIsNotCompared)
{
    const Id a = add("A", "tomatoes basil garlic");
    add("B", "tomatoes basil garlic");
    EXPECT_EQ(similarNotes(store, a).size(), 1u);
    store.choosePassword("password");
    store.encrypt({a});
    EXPECT_TRUE(similarNotes(store, a).empty());
}

/// Not a check but a measurement, on many notes of made-up words.
TEST_F(ConnectionsTest, DISABLED_Speed)
{
    std::mt19937 random(5);
    std::vector<std::string> words;
    for (int i = 0; i < 30000; ++i)
        words.push_back("w" + std::string(1, static_cast<char>('a' + i % 26)) + std::to_string(i));
    const auto word = [&] { return words[static_cast<std::size_t>(std::pow(30000.0, std::uniform_real_distribution<>(0, 1)(random))) % words.size()]; };
    std::vector<Id> notes;
    Transaction transaction(store.database());
    for (int i = 0; i < 20000; ++i)
    {
        std::string content;
        for (int k = 0; k < 250; ++k)
            content += word() + " ";
        notes.push_back(add(word() + " " + word(), content));
    }
    const Id sign = add("w<"), other = add("Other");
    store.addAlias(other, words[0]);
    for (const Id id : notes)
        if (id % 2 == 0)
            store.setContent(id, store.note(id)->content + " w and `w<`");
    notes[0] = sign; // its word is in half of the notes, but only as a part of code
    transaction.commit();
    for (const auto& [name, run] : std::vector<std::pair<std::string, std::function<void(Id)>>>{{"mentions", [&](Id id) { (void)unlinkedMentions(store, id); }}, {"similar", [&](Id id) { (void)similarNotes(store, id); }}})
    {
        std::vector<double> times;
        for (std::size_t i = 0; i < 30; ++i)
        {
            const auto begin = std::chrono::steady_clock::now();
            run(notes[i * 600]);
            times.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count());
        }
        std::sort(times.begin(), times.end());
        std::cout << name << ": median " << times[15] << " ms, worst " << times.back() << " ms\n";
    }
}
