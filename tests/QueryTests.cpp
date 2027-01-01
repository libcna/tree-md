#include <gtest/gtest.h>

#include "treemd/core/Query.hpp"
#include "treemd/core/QueryParts.hpp"
#include "treemd/core/Store.hpp"
#include "treemd/core/utils/Utils.hpp"

using namespace treemd::core;
using namespace treemd::core::utils;

namespace
{
    std::string titles(const std::vector<SearchHit>& hits)
    {
        std::string text;
        for (const auto& hit : hits)
            text += (text.empty() ? "" : ",") + hit.note.title;
        return text;
    }

    class QueryTest : public ::testing::Test
    {
    protected:
        Store store{":memory:"};
        Id tree = store.createTree("Garden").id, other = store.createTree("C++").id;
        Id add(const std::string& title, Id in, const std::string& text = {})
        {
            const Id id = store.createNote(in, std::nullopt, title).id;
            store.setContent(id, text);
            return id;
        }
        void changedAt(Id id, std::int64_t time) { store.database().run("UPDATE note SET updated_at = ?1, created_at = ?1 WHERE id = ?2", time, id); }
    };
}

TEST(Query, TakesConditionsApart)
{
    const auto property = [](const std::string& name) { return name == "status"; };
    const auto query = parseQuery(R"(vector "random access" tag:"two words" -tag:#Old Status:"In Progress" std::vector http://x changed:soon tag:)", property, nowMillis());
    ASSERT_EQ(query.conditions.size(), 3u);
    EXPECT_EQ(query.conditions[0].value, "two words");
    EXPECT_TRUE(query.conditions[1].negated);
    EXPECT_EQ(query.conditions[1].value, "old");
    EXPECT_EQ(query.conditions[2].name + "=" + query.conditions[2].value, "status=in progress");
    std::string words;
    for (const auto& term : query.terms)
        words += "<" + term.text + ">";
    EXPECT_EQ(words, "<vector><random access><std::vector><http://x><changed:soon>");
}

TEST(Query, KnowsTimes)
{
    const std::int64_t day = 24LL * 3600 * 1000, now = nowMillis();
    EXPECT_EQ(timeRange("7d", now)->first, now - 7 * day);
    EXPECT_EQ(timeRange("2w", now)->first, now - 14 * day);
    const auto december = timeRange("2026-12", now);
    ASSERT_TRUE(december);
    EXPECT_EQ(formatTime(december->first), "2026-12-01 00:00");
    EXPECT_EQ(formatTime(december->second), "2027-01-01 00:00");
    EXPECT_EQ(formatTime(timeRange(">2026-12-24", now)->first), "2026-12-25 00:00");
    EXPECT_EQ(formatTime(timeRange(">=2026-12-24", now)->first), "2026-12-24 00:00");
    EXPECT_EQ(formatTime(timeRange("<2026", now)->second), "2026-01-01 00:00");
    const auto today = timeRange("today", now);
    EXPECT_TRUE(today->first <= now && now < today->second);
    for (const char* wrong : {"", "d", "x7d", "2026-13", "2026-1-40", "26", "tomorrow", "-3d", ">"})
        EXPECT_FALSE(timeRange(wrong, now)) << wrong;
}

TEST(Query, IsTakenIntoPartsAndWrittenAgain)
{
    using Kind = QueryPart::Kind;
    const auto isProperty = [](const std::string& name) { return name == "status" || name == "year" || name == "title" || name == "changed"; };
    const auto parts = queryParts(R"(tag:"two words" soup "red soup" -status:do* year:>=2020 OR changed:7D -has:Links is:favorite)", isProperty);
    ASSERT_EQ(parts.size(), 2u);
    EXPECT_EQ(parts[0], (std::vector<QueryPart>{{.kind = Kind::Words, .value = "soup \"red soup\""}, {.kind = Kind::Tag, .value = "two words"}, {.kind = Kind::Property, .negated = true, .name = "status", .way = 1, .value = "do"},
                                                {.kind = Kind::Property, .name = "year", .way = 4, .value = "2020"}}));
    EXPECT_EQ(parts[1], (std::vector<QueryPart>{{.kind = Kind::Changed, .way = 0, .value = "7"}, {.kind = Kind::Has, .negated = true, .value = "links"}, {.kind = Kind::Is, .value = "favourite"}}));
    EXPECT_EQ(queryText(parts), R"(soup "red soup" tag:"two words" -status:do* year:>=2020 OR changed:7d -has:links is:favourite)");

    // What is written means the same as what was read, and stays as it is from then on.
    const auto same = [&](const std::string& text) {
        constexpr std::int64_t NOW = 1'700'000'000'000;
        const std::string again = queryText(queryParts(text, isProperty));
        EXPECT_EQ(queryText(queryParts(again, isProperty)), again) << text;
        const auto before = alternatives(text), after = alternatives(again);
        ASSERT_EQ(before.size(), after.size()) << text << " -> " << again;
        for (std::size_t i = 0; i < before.size(); ++i)
        {
            const Query a = parseQuery(before[i], isProperty, NOW), b = parseQuery(after[i], isProperty, NOW);
            ASSERT_EQ(a.terms.size(), b.terms.size()) << text << " -> " << again;
            for (std::size_t t = 0; t < a.terms.size(); ++t)
                EXPECT_TRUE(a.terms[t].text == b.terms[t].text && a.terms[t].phrase == b.terms[t].phrase) << text << " -> " << again;
            ASSERT_EQ(a.conditions.size(), b.conditions.size()) << text << " -> " << again;
            for (std::size_t c = 0; c < a.conditions.size(); ++c)
            {
                const auto &x = a.conditions[c], &y = b.conditions[c];
                EXPECT_TRUE(x.kind == y.kind && x.negated == y.negated && x.name == y.name && x.value == y.value && x.prefix == y.prefix && x.comparison == y.comparison && x.from == y.from && x.to == y.to) << text << " -> " << again;
            }
        }
    };
    for (const char* text : {"", "soup", "std::vector http://x tga:work", "\"open", "property.title:x title:x", "property.changed:7d changed:today changed:yesterday created:2026-12 changed:>2026-12-01 created:<=2025 -changed:3w changed:1y changed:2m",
                             "status:* status:x* status:> status:<3 -status:\"in progress\" status:\"in p*\"", "parent:\"My note\" below:this links-to:a#b linked-from:0b9f6c1e-5a52-4d0e-9a53-0c1f5a2e7d11", "tree:c++ source:hobbit alias:x has:backlinks",
                             "is:protected -is:encrypted", "a OR b c OR -tag:d", "tag: has:nonsense is:x", "\"a OR b\" OR c", "tag:#work"})
        same(text);

    // What is not whole yet is left out.
    EXPECT_EQ(queryText({{{.kind = Kind::Tag}}, {{.kind = Kind::Words, .value = " a "}, {.kind = Kind::Property, .value = "x"}, {.kind = Kind::Created, .way = 5}}}), "a");
    EXPECT_EQ(queryText({{{.kind = Kind::Words, .value = "\"a b"}, {.kind = Kind::Tag, .value = "x\"y"}}}), "\"a b\" tag:\"x y\"");
    EXPECT_EQ(queryText({{{.kind = Kind::Property, .name = "status", .way = 2, .value = "left over"}}}), "status:*");
    EXPECT_TRUE(canAskForProperty("due-date") && !canAskForProperty("due date") && !canAskForProperty("a:b") && !canAskForProperty(""));
}

TEST_F(QueryTest, PropertiesTreesAndTimesKeepOnlySomeNotes)
{
    const Id carrots = add("Carrots", tree, "orange roots"), beans = add("Beans", tree, "green"), vector = add("std::vector", other, "roots of a tree");
    store.setProperty(carrots, "Status", "Done");
    store.setProperty(beans, "Status", "not done");
    store.addTag(beans, "climbs");
    store.setFavorite(vector, true);
    EXPECT_EQ(titles(store.search("status:done")), "Carrots");
    EXPECT_EQ(titles(store.search("status:not*")), "Beans");
    EXPECT_EQ(titles(store.search("status:*")), "Beans,Carrots");
    EXPECT_EQ(titles(store.search("-status:*")), "std::vector");
    EXPECT_EQ(titles(store.search("roots tree:gar")), "Carrots");
    EXPECT_EQ(titles(store.search("tree:garden -tag:climbs")), "Carrots");
    EXPECT_EQ(titles(store.search("is:favourite")), "std::vector");
    EXPECT_EQ(titles(store.search("std::vector")), "std::vector") << "a colon alone makes no condition";

    const std::int64_t day = 24LL * 3600 * 1000, now = nowMillis();
    changedAt(carrots, now - 3 * day);
    changedAt(beans, now - 30 * day);
    EXPECT_EQ(titles(store.search("changed:7d")), "std::vector,Carrots") << "the last one first";
    EXPECT_EQ(titles(store.search("changed:7d tree:garden")), "Carrots");
    EXPECT_EQ(titles(store.search("-created:7d")), "Beans");
}

TEST_F(QueryTest, SearchesCanBeKept)
{
    EXPECT_TRUE(store.savedSearches().empty());
    store.saveSearch(" This week ", "changed:7d");
    store.saveSearch("Open", "status:open");
    store.saveSearch("This week", "changed:1w");
    ASSERT_EQ(store.savedSearches().size(), 2u);
    EXPECT_EQ(store.savedSearches()[0].query, "changed:1w");
    EXPECT_THROW(store.saveSearch("", "x"), ModelError);
    store.removeSavedSearch(store.savedSearches()[0].id);
    EXPECT_EQ(store.savedSearches()[0].name, "Open");
}
