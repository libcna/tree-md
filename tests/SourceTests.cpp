#include <gtest/gtest.h>

#include <nlohmann/json.hpp>

#include "RemovedDirectory.hpp"
#include "treemd/core/Api.hpp"
#include "treemd/core/MarkdownExport.hpp"
#include "treemd/core/Sources.hpp"
#include "treemd/core/Templates.hpp"
#include "treemd/core/utils/Utils.hpp"
#include "treemd/core/Vault.hpp"

using namespace treemd::core;
using namespace treemd::core::utils;

using json = nlohmann::ordered_json;

namespace
{
    class SourceTest : public ::testing::Test
    {
    protected:
        RemovedDirectory root{std::filesystem::temp_directory_path() / ("treemd-sources-" + newUuid())};
        std::unique_ptr<Vault> vault = std::make_unique<Vault>(root / "vault");
        Store& store = vault->store();
        Sources sources{store};
        Id tree = store.createTree("Home").id;
        Id note = store.createNote(tree, std::nullopt, "Classes").id;

        Id book(const std::string& title, const std::string& author = {}, const std::string& year = {})
        {
            Source source;
            source.title = title;
            source.author = author;
            source.year = year;
            return sources.save(source);
        }
        Id cite(Id of, Id source, const std::string& page = {}, const std::string& chapter = {}, const std::string& remark = {})
        {
            Citation citation;
            citation.noteId = of;
            citation.source.id = source;
            citation.page = page;
            citation.chapter = chapter;
            citation.remark = remark;
            return sources.cite(citation);
        }
        std::string titles(const std::string& text)
        {
            std::string all;
            for (const auto& each : sources.all(text))
                all += each.title + ";";
            return all;
        }
        json ask(const std::string& method, const std::string& path, const json& body = nullptr, int status = 200)
        {
            const auto answer = api::answer(*vault, {method, path, {}, body.is_null() ? std::string() : body.dump(), {}}, api::Access::Write);
            EXPECT_EQ(answer.status, status) << method << " " << path << ": " << answer.body;
            return json::parse(answer.body.empty() ? "null" : answer.body);
        }
    };
}

TEST_F(SourceTest, ASourceIsKeptFoundAndChanged)
{
    Source source;
    source.title = "  Žlutá kniha ";
    source.kind = "Website";
    source.author = "J. Novák";
    source.year = "2013";
    source.url = "https://example.org/a?b=c";
    source.description = "about\nhorses";
    const Id id = sources.save(source);
    auto kept = sources.source(id).value();
    EXPECT_EQ(kept.title, "Žlutá kniha");
    EXPECT_EQ(kept.kind + "|" + kept.author + "|" + kept.year + "|" + kept.url + "|" + kept.description, "Website|J. Novák|2013|https://example.org/a?b=c|about\nhorses");
    EXPECT_EQ(kept.text(), "J. Novák: Žlutá kniha (2013)");
    EXPECT_EQ(sources.sourceByUuid(kept.uuid)->id, id);

    book("Another");
    EXPECT_EQ(titles(""), "Another;Žlutá kniha;");
    EXPECT_EQ(titles("novak ZLUTA"), "Žlutá kniha;");
    EXPECT_EQ(titles("horses 2013"), "Žlutá kniha;");
    EXPECT_EQ(titles("novak another"), "");

    kept.title = "Red";
    EXPECT_EQ(sources.save(kept), id);
    EXPECT_EQ(sources.source(id)->title, "Red");
    kept.title = " ";
    EXPECT_THROW(sources.save(kept), ModelError);
    kept.title = "x";
    kept.kind = "Rumour";
    EXPECT_THROW(sources.save(kept), ModelError);
    kept.kind = "Other";
    for (const char* wrong : {"javascript:alert(1)", "file:///etc/passwd", "https://", "http://a b", "example.org"})
    {
        kept.url = wrong;
        EXPECT_THROW(sources.save(kept), ModelError) << wrong;
    }
    kept.id = 999;
    kept.url.clear();
    EXPECT_THROW(sources.save(kept), ModelError);
    EXPECT_EQ(sources.source(id)->title, "Red") << "nothing of the wrong ones was taken";
}

TEST_F(SourceTest, ANoteRefersToPlacesInSources)
{
    const Id hobbit = book("The Hobbit", "J. R. R. Tolkien", "1937"), other = book("Web");
    const Id first = cite(note, hobbit, " 42 ", "3", " the ring ");
    cite(note, other);
    cite(note, hobbit, "12–15");
    const auto all = sources.of(note);
    ASSERT_EQ(all.size(), 3u) << "one source may be there several times";
    EXPECT_EQ(all[0].text() + "; " + all[0].remark, "J. R. R. Tolkien: The Hobbit (1937), p. 42, chapter 3; the ring");
    EXPECT_EQ(all[1].text(), "Web");
    EXPECT_EQ(all[2].place(), "p. 12–15");
    EXPECT_THROW(cite(note, hobbit, "42", "3"), ModelError) << "this place is there already";
    EXPECT_THROW(cite(note, 999), ModelError);
    EXPECT_THROW(cite(999, hobbit), std::exception);

    auto changed = all[0];
    changed.page = "43";
    changed.noteId = 999; // it stays with its note
    EXPECT_EQ(sources.cite(changed), first);
    EXPECT_EQ(sources.citation(first)->page, "43");
    EXPECT_EQ(sources.citation(first)->noteId, note);
    EXPECT_EQ(sources.source(hobbit)->notes, 1);
    EXPECT_EQ(sources.to(hobbit).size(), 2u);

    // The search finds the notes by the source.
    store.createNote(tree, std::nullopt, "Another");
    ASSERT_EQ(store.search("source:hobbit").size(), 1u);
    EXPECT_EQ(store.search("source:tolkien")[0].note.id, note);
    EXPECT_EQ(store.search("-source:tolkien").size(), store.search("changed:1d").size() - 1);

    sources.removeCitation(first);
    EXPECT_EQ(sources.of(note).size(), 2u);
}

TEST_F(SourceTest, ASourceThatIsNeededStays)
{
    const Id source = book("Book");
    cite(note, source);
    EXPECT_THROW(sources.remove(source), ModelError);
    store.trashNote(note);
    EXPECT_EQ(sources.source(source)->notes, 0);
    EXPECT_TRUE(sources.to(source).empty());
    EXPECT_THROW(sources.remove(source), ModelError) << "the note could come back";
    store.restoreNote(note);
    EXPECT_EQ(sources.of(note).size(), 1u);
    store.trashNote(note);
    store.purgeNote(note);
    sources.remove(source);
    EXPECT_FALSE(sources.source(source));
}

TEST_F(SourceTest, AProtectedNoteKeepsItsSources)
{
    const Id source = book("Book"), present = cite(note, source, "1");
    store.setProtected(note, true, false);
    EXPECT_THROW(cite(note, source, "2"), ModelError);
    auto changed = *sources.citation(present);
    changed.page = "3";
    EXPECT_THROW((void)sources.cite(changed), ModelError);
    EXPECT_THROW(sources.removeCitation(present), ModelError);
    EXPECT_EQ(sources.of(note)[0].page, "1");
}

TEST_F(SourceTest, ANoteOfATemplateHasItsSources)
{
    cite(note, book("Book"), "7");
    const auto made = createFromTemplate(*vault, note, tree, std::nullopt, "New", Store::AT_END, Moment::now());
    ASSERT_EQ(sources.of(made.id).size(), 1u);
    EXPECT_EQ(sources.of(made.id)[0].place(), "p. 7");
    EXPECT_EQ(sources.of(note).size(), 1u);
}

TEST_F(SourceTest, RequestsKnowSources)
{
    const std::string at = "/notes/" + store.info(note)->uuid;
    const auto made = ask("POST", "/sources", {{"title", "The Hobbit"}, {"author", "Tolkien"}, {"kind", "Book"}, {"url", "https://example.org"}}, 201);
    const std::string id = made["id"];
    ask("POST", "/sources", {{"author", "x"}}, 400);
    ask("POST", "/sources", {{"title", "x"}, {"kind", "Rumour"}}, 409);
    const auto before = ask("GET", at);
    EXPECT_TRUE(before["sources"].empty());
    const auto cited = ask("POST", at + "/sources", {{"source", id}, {"page", "42"}}, 201);
    EXPECT_EQ(cited["text"], "Tolkien: The Hobbit, p. 42");
    ask("POST", at + "/sources", {{"page", "42"}}, 400);
    ask("POST", at + "/sources", {{"source", newUuid()}}, 404);
    ask("PATCH", at + "/sources/" + cited["id"].get<std::string>(), {{"chapter", "2"}});
    EXPECT_EQ(ask("GET", at)["sources"][0]["text"], "Tolkien: The Hobbit, p. 42, chapter 2");
    EXPECT_EQ(ask("GET", at + "/sources")["sources"].size(), 1u);
    EXPECT_EQ(ask("GET", "/sources")["sources"][0]["notes"], 1);
    EXPECT_EQ(ask("GET", "/sources/" + id)["cited_by"][0]["title"], "Classes");
    EXPECT_EQ(ask("PATCH", "/sources/" + id, {{"year", "1937"}})["year"], "1937");
    ask("DELETE", "/sources/" + id, nullptr, 409);

    // Another note does not have it, and a protected one keeps it.
    const std::string other = "/notes/" + store.info(store.createNote(tree, std::nullopt, "Other").id)->uuid;
    ask("DELETE", other + "/sources/" + cited["id"].get<std::string>(), nullptr, 404);
    store.setProtected(note, true, false);
    ask("DELETE", at + "/sources/" + cited["id"].get<std::string>(), nullptr, 403);
    store.setProtected(note, false, false);

    // Who has read the note before does not change it unseen.
    const auto old = api::answer(*vault, {"GET", at, {}, {}, {}}, api::Access::Read).revision;
    ask("PATCH", at + "/sources/" + cited["id"].get<std::string>(), {{"page", "43"}});
    EXPECT_EQ(api::answer(*vault, {"DELETE", at + "/sources/" + cited["id"].get<std::string>(), {}, {}, old}, api::Access::Write).status, 412);
    ask("DELETE", at + "/sources/" + cited["id"].get<std::string>(), nullptr, 204);
    ask("DELETE", "/sources/" + id, nullptr, 204);
    EXPECT_TRUE(ask("GET", "/sources")["sources"].empty());
}
