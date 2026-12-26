#include <map>

#include <gtest/gtest.h>

#include <nlohmann/json.hpp>

#include "LocalServer.hpp"
#include "core/MemoryGalaxy.hpp"

using namespace treemd;
using nlohmann::json;

namespace
{
    json card(const std::string& id, const std::string& title, const std::string& content, const std::string& space = "s1")
    {
        return {{"public_id", id}, {"title", title}, {"content", content}, {"space_id", space}, {"disambiguation", ""}, {"is_deleted", false}, {"tags", json::array()}, {"aliases", json::array()}, {"sources", json::array()},
                {"created_at", "2026-12-21T13:07:29+00:00"}, {"updated_at", "2026-12-22T01:00:00+01:00"}, {"flash_cards", json::array({{{"question", "Q"}, {"answer", "A"}}})}};
    }
    std::string answer(const json& body, const std::string& status = "200 OK")
    {
        const std::string text = body.dump();
        return "HTTP/1.1 " + status + "\r\nContent-Type: application/json\r\nContent-Length: " + std::to_string(text.size()) + "\r\nConnection: close\r\n\r\n" + text;
    }
    const std::string LOCALITY = "20261221000001", LIST = "20261221000002", INDEX = "20261221000003", OR = "20261221000004", CONSTRUCTOR = "20261221000005";

    json exported()
    {
        json locality = card(LOCALITY, "cache locality", "See [[std::list " + LIST + "]], [[" + INDEX + "]] and\n\n| a | [[alternatives " + OR + "]] |\n|---|---|\n| [[" + OR + "]] | [[constructors " + CONSTRUCTOR + "]] |\n\n`[[x " + LIST + "]]`");
        locality["tags"] = json::array({{{"name", "key-word"}}});
        locality["aliases"] = json::array({{{"alias", "locality of reference"}}});
        locality["disambiguation"] = "memory";
        locality["sources"] = json::array({{{"public_id", "b"}, {"page", "42"}, {"chapter", "3"}}, {{"public_id", "b"}, {"page", "50"}, {"chapter", nullptr}}});
        json deleted = card("20261221000006", "gone", "");
        deleted["is_deleted"] = true;
        return {{"format", "x"}, {"sources", json::array({{{"public_id", "b"}, {"title", "A Tour"}, {"source_type", "Book"}, {"author", "B. S."}, {"url", ""}, {"description", ""}}, {{"public_id", "unused"}, {"title", "Unused"}, {"source_type", "Zine"}}})},
                {"cards", json::array({locality, card(LIST, "std::list", "[[Cache Locality " + LOCALITY + "]]"), card(INDEX, "std::map::operator[]", ""), card(OR, "||", ""), card(CONSTRUCTOR, "Constructor", ""), deleted, card("20261221000007", "elsewhere", "", "s2")})}};
    }

    class MemoryGalaxyTest : public ::testing::Test
    {
    protected:
        std::vector<std::string> below(std::optional<Id> parent)
        {
            std::vector<std::string> titles;
            for (const auto& note : store.children(tree, parent))
                titles.push_back(note.title);
            return titles;
        }
        Id called(const std::string& name) { return store.notesNamed(tree, name).at(0).id; }
        Store store{":memory:"};
        Id tree = store.createTree("T").id;
        Id home = store.createNote(tree, std::nullopt, "Home").id;
        const galaxy::Cards cards = galaxy::cardsIn(exported().dump(), "s1");
    };
}

TEST(MemoryGalaxy, GroupsAreTheFirstSigns)
{
    EXPECT_EQ(galaxy::groupOf("cache locality"), "cIMPORTMG");
    EXPECT_EQ(galaxy::groupOf("Constructor"), "cIMPORTMG");
    EXPECT_EQ(galaxy::groupOf("std::vector"), "vIMPORTMG");
    EXPECT_EQ(galaxy::groupOf("std::"), "sIMPORTMG");
    EXPECT_EQ(galaxy::groupOf("static"), "sIMPORTMG");
    EXPECT_EQ(galaxy::groupOf("#include"), "#IMPORTMG");
    EXPECT_EQ(galaxy::groupOf("[]"), "[IMPORTMG");
    EXPECT_EQ(galaxy::groupOf("Čas"), "čIMPORTMG");
}

TEST(MemoryGalaxy, LinksGetTheNamesOfCards)
{
    const std::string TWICE = "20261221130999";
    const std::map<std::string, galaxy::Target> targets{{LIST, {"std::list", "u"}}, {OR, {"||", "u"}}, {CONSTRUCTOR, {"constructor", "u"}}, {INDEX, {std::string(120, 'x'), "0b9f6c1e-5a52-4d0e-9a53-0c1f5a2e7d11"}}, {TWICE, {"twice", "5d1b7a52-0c5e-4f7e-8f43-6c2f0b0f9a01", false}}};
    const auto with = [&](const std::string& text) { return galaxy::withNames(text, targets); };
    EXPECT_EQ(with("[[std::list " + LIST + "]], [[" + LIST + "]]"), "[[std::list]], [[std::list]]");
    EXPECT_EQ(with("a [[constructors " + CONSTRUCTOR + "]]."), "a [[constructor]] (constructors).");
    EXPECT_EQ(with("[[|| " + OR + "]] [[or " + OR + "]]"), "[[[[||]]]] [[[[||]]]] (or)");
    EXPECT_EQ(with("[[" + INDEX + "]]"), "[[0b9f6c1e-5a52-4d0e-9a53-0c1f5a2e7d11]]");
    EXPECT_EQ(with("[[twice " + TWICE + "]] [[two " + TWICE + "]]"), "[[5d1b7a52-0c5e-4f7e-8f43-6c2f0b0f9a01]] [[5d1b7a52-0c5e-4f7e-8f43-6c2f0b0f9a01]] (two)");
    EXPECT_EQ(with("[[lost 20200101000000]] [[20200101000000]]"), "[[lost]] (20200101000000) [[20200101000000]]");
    const std::string untouched = "[[# new]] `[[std::list " + LIST + "]]`\n\n```\n[[" + LIST + "]]\n```\n[[a" + LIST + "]] [x](y)  \n";
    EXPECT_EQ(with(untouched), untouched);
}

TEST(MemoryGalaxy, TheAddressIsMadeOfItsParts)
{
    const auto url = [](const std::string& address, const std::string& port) { return galaxy::Server{address, port, ""}.url(); };
    EXPECT_EQ(url("http://127.0.0.1", "8000"), "http://127.0.0.1:8000");
    EXPECT_EQ(url(" localhost/ ", "80"), "http://localhost:80");
    EXPECT_EQ(url("https://example.org/galaxy/", "444"), "https://example.org:444/galaxy");
    EXPECT_EQ(url("http://127.0.0.1:8000", ""), "http://127.0.0.1:8000");
    EXPECT_THROW((void)url("http://127.0.0.1:8000", "8000"), std::runtime_error);
    EXPECT_THROW((void)url("ftp://x", "1"), std::runtime_error);
    EXPECT_THROW((void)url("http://x", "70000"), std::runtime_error);
    EXPECT_THROW((void)url("http://x", "8o"), std::runtime_error);
}

TEST(MemoryGalaxy, IsAskedWithTheToken)
{
    test::Server server({answer({{"data", json::array({{{"id", "s1"}, {"name", "C++"}}})}}), answer(exported()), answer({{"error", "x"}}, "401 Unauthorized")});
    const std::string address = server.url().substr(0, server.url().find("/v1"));
    const galaxy::Server where{address, "", " mg_secret "};
    const auto spaces = galaxy::spaces(where, false);
    ASSERT_EQ(spaces.size(), 1u);
    EXPECT_EQ(spaces[0].name, "C++");
    EXPECT_EQ(galaxy::cards(where, "s1", false).cards.size(), 5u);
    EXPECT_THROW((void)galaxy::spaces(where, false), std::runtime_error);
    EXPECT_THROW((void)galaxy::spaces({address, "", ""}, false), std::runtime_error) << "it is not asked without one";
    const auto requests = server.requests();
    ASSERT_EQ(requests.size(), 3u);
    EXPECT_TRUE(requests[0].starts_with("GET /api/v1/spaces HTTP"));
    EXPECT_NE(requests[0].find("Authorization: Bearer mg_secret\r\n"), std::string::npos);
    EXPECT_TRUE(requests[1].starts_with("GET /api/v1/export/json HTTP"));
    EXPECT_THROW((void)galaxy::cardsIn("[]", "s1"), std::runtime_error);
    EXPECT_THROW((void)galaxy::cardsIn("<html>", "s1"), std::runtime_error);
}

TEST_F(MemoryGalaxyTest, CardsBecomeNotes)
{
    const Id mine = store.createNote(tree, std::nullopt, "constructor").id;
    const auto plan = galaxy::look(store, cards);
    EXPECT_EQ(plan.made, 5);
    EXPECT_EQ(plan.groups, 4);
    EXPECT_EQ(plan.twice, (std::vector<std::string>{"Constructor"}));
    EXPECT_TRUE(below(home).empty());

    const auto done = galaxy::bring(store, home, cards);
    EXPECT_EQ(done.made, 5);
    EXPECT_EQ(done.groups, 4);
    EXPECT_EQ(done.twice.size(), 1u);
    EXPECT_EQ(below(home), (std::vector<std::string>{"cIMPORTMG", "lIMPORTMG", "mIMPORTMG", "|IMPORTMG"}));
    EXPECT_EQ(below(called("cIMPORTMG")), (std::vector<std::string>{"cache locality", "Constructor"}));
    const Id locality = called("cache locality"), list = called("std::list");
    const Note note = *store.note(locality);
    EXPECT_EQ(note.content, "See [[std::list]], [[[[std::map::operator[]]]]] and\n\n| a | [[[[||]]]] (alternatives) |\n|---|---|\n| [[[[||]]]] | [[Constructor]] (constructors) |\n\n`[[x " + LIST + "]]`");
    EXPECT_EQ(store.note(list)->content, "[[cache locality]]") << "only the case was another one";
    EXPECT_EQ(note.createdAt, 1797858449000);
    EXPECT_EQ(note.updatedAt, 1797897600000);
    EXPECT_EQ(store.aliases(locality), (std::vector<std::string>{"locality of reference"}));
    EXPECT_EQ(store.search("tag:key-word").size(), 1u);
    EXPECT_EQ(store.search("memory-galaxy-id:" + LIST).size(), 1u);
    EXPECT_EQ(store.search("disambiguation:memory").size(), 1u);
    EXPECT_TRUE(store.versions(locality).empty());
    // The links lead where they did.
    EXPECT_EQ(store.backlinks(list).size(), 1u);
    EXPECT_EQ(store.backlinks(called("||")).size(), 1u);
    EXPECT_EQ(store.backlinks(called("std::map::operator[]")).size(), 1u);
    EXPECT_EQ(store.resolveLink("Constructor", locality).size(), 1u) << "the one that is written exactly so";
    EXPECT_TRUE(store.wantedNotes(tree).empty());
    Sources sources(store);
    ASSERT_EQ(sources.all().size(), 1u) << "none that no card has";
    const auto places = sources.of(locality);
    ASSERT_EQ(places.size(), 2u);
    EXPECT_EQ(places[0].page, "42");
    EXPECT_EQ(places[0].chapter, "3");
    EXPECT_EQ(places[1].page, "50");
    EXPECT_EQ(store.note(mine)->content, "");
}

TEST_F(MemoryGalaxyTest, WhatIsHereIsNotImportedAgain)
{
    (void)galaxy::bring(store, home, cards);
    store.setTitle(called("std::list"), "lists");
    store.trashNote(called("cache locality"));
    const auto again = galaxy::bring(store, home, cards);
    EXPECT_EQ(again.made, 1) << "what is in the trash comes anew";
    EXPECT_EQ(again.there, 4);
    EXPECT_EQ(again.groups, 0);
    EXPECT_TRUE(store.note(called("cache locality"))->content.starts_with("See [[lists]] (std::list),"));
    EXPECT_EQ(Sources(store).all().size(), 1u);
}

TEST_F(MemoryGalaxyTest, AllCardsComeOrNone)
{
    galaxy::Cards broken = cards;
    broken.cards.back().places.push_back({"unknown", "", ""});
    EXPECT_THROW((void)galaxy::bring(store, home, broken), ModelError);
    EXPECT_TRUE(below(home).empty());
    store.setProtected(home, true, false);
    EXPECT_THROW((void)galaxy::bring(store, home, cards), ModelError);
    store.setProtected(home, false, false);
    EXPECT_TRUE(below(home).empty());
    EXPECT_TRUE(Sources(store).all().empty());
}

TEST_F(MemoryGalaxyTest, LinksToCardsOfTheSameNameKeepTheirTargets)
{
    galaxy::Cards some;
    const auto card = [&some](const std::string& id, const std::string& title, const std::string& content = {}, const std::vector<std::string>& aliases = {}) {
        galaxy::Card made;
        made.id = id;
        made.title = title;
        made.content = content;
        made.aliases = aliases;
        some.cards.push_back(made);
    };
    card("20260101000001", "Tree", "of data");
    card("20260101000002", "Tree", "in a wood");
    card("20260101000003", "Links", "[[Tree 20260101000001]] [[Tree 20260101000002]] [[oak 20260101000004]]");
    card("20260101000004", "Oak");
    card("20260101000005", "Quercus", "", {"Oak"});
    card("20260101000006", "Summary", "[[Summary 20260101000006]] [[summary 20260101000007]]");
    card("20260101000007", "summary", "[[summary 20260101000007]] [[Summary 20260101000006]]");
    card("20260101000008", "Alone", "[[Alone 20260101000008]]");
    (void)galaxy::bring(store, home, some);
    const Id links = called("Links");
    const auto found = scanWikiLinks(store.note(links)->content);
    ASSERT_EQ(found.size(), 3u) << store.note(links)->content;
    std::vector<std::string> texts;
    for (const auto& link : found)
    {
        const auto notes = store.resolveLink(link.target, links);
        ASSERT_EQ(notes.size(), 1u) << link.target;
        texts.push_back(notes.front().title + ": " + store.note(notes.front().id)->content);
    }
    EXPECT_EQ(texts, (std::vector<std::string>{"Tree: of data", "Tree: in a wood", "Oak: "})) << "an alias is a name, too";

    // Names that differ in a capital only, and links of a card to itself.
    std::map<std::string, Id> notes;
    for (const auto& note : store.treeNotes(tree))
        notes[note.title] = note.id;
    const auto leadsTo = [&](const std::string& from) {
        std::vector<Id> ids;
        for (const auto& link : scanWikiLinks(store.note(notes.at(from))->content))
            for (const auto& note : store.resolveLink(link.target, notes.at(from)))
                ids.push_back(note.id);
        return ids;
    };
    EXPECT_EQ(leadsTo("Summary"), (std::vector<Id>{notes.at("Summary"), notes.at("summary")}));
    EXPECT_EQ(leadsTo("summary"), (std::vector<Id>{notes.at("summary"), notes.at("Summary")}));
    EXPECT_TRUE(store.note(notes.at("summary"))->content.ends_with(" [[Summary]]")) << "the name is enough for others";
    EXPECT_EQ(leadsTo("Alone"), std::vector<Id>{notes.at("Alone")});
    EXPECT_EQ(store.note(notes.at("Alone"))->content, "[[Alone]]");
}
