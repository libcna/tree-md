#include <gtest/gtest.h>

#include "core/Query.hpp"
#include "core/Store.hpp"
#include "core/Util.hpp"

using namespace treemd;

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
