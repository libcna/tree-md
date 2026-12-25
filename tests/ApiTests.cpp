#include <gtest/gtest.h>

#include <chrono>
#include <fstream>
#include <future>
#include <sstream>
#include <thread>

#include <httplib.h>
#include <nlohmann/json.hpp>

#include "RemovedDirectory.hpp"
#include "core/ApiServer.hpp"
#include "core/ApiScript.hpp"
#include "core/Help.hpp"
#include "core/Settings.hpp"
#include "core/Tasks.hpp"
#include "core/Util.hpp"

using namespace treemd;
using nlohmann::json;

namespace
{
    class ApiTest : public ::testing::Test
    {
    protected:
        RemovedDirectory root{std::filesystem::temp_directory_path() / ("treemd-api-" + newUuid())};
        std::unique_ptr<Vault> vault = std::make_unique<Vault>(root / "vault");
        Store& store = vault->store();
        Tree tree = store.createTree("T");
        api::Response last;

        Note add(const std::string& title, const std::string& text = {}, std::optional<Id> parent = {})
        {
            const Id id = store.createNote(tree.id, parent, title).id;
            store.setContent(id, text);
            return *store.note(id);
        }
        /// The answer as JSON; the whole of it is in last.
        json ask(const std::string& method, const std::string& path, const std::string& body = {}, const std::string& ifMatch = {}, std::map<std::string, std::string> query = {},
                 api::Access access = api::Access::Write)
        {
            last = api::answer(*vault, {method, path, std::move(query), body, ifMatch}, access);
            return last.body.empty() ? json() : json::parse(last.body);
        }
        std::string code(const std::string& method, const std::string& path, const std::string& body = {}, const std::string& ifMatch = {}, std::map<std::string, std::string> query = {})
        {
            const json answer = ask(method, path, body, ifMatch, std::move(query));
            EXPECT_FALSE(last.changed && last.status >= 400);
            return std::to_string(last.status) + (answer.contains("error") ? " " + answer["error"]["code"].get<std::string>() : "");
        }
        std::string at(const NoteInfo& note, const std::string& behind = {}) { return "/notes/" + note.uuid + behind; }
        static std::vector<std::string> titles(const json& notes)
        {
            std::vector<std::string> result;
            for (const auto& note : notes)
                result.push_back(note["title"]);
            return result;
        }
    };
    using Titles = std::vector<std::string>;
}

TEST_F(ApiTest, NotesCanBeRead)
{
    const Note a = add("A", "see [[B]]"), b = add("B", "text", a.id);
    store.addTag(b.id, "Work");
    store.addAlias(b.id, "Second");
    store.setProperty(b.id, "z", "1");
    store.setProperty(b.id, "a", "2");
    (void)vault->attachData(b.id, "plan.txt", "a plan");

    EXPECT_EQ(ask("GET", "")["application"], "tree-md");
    EXPECT_EQ(ask("GET", "/")["notes"], 2);
    EXPECT_EQ(ask("GET", "/trees")["trees"][0]["id"], tree.uuid);
    EXPECT_EQ(ask("GET", "/trees/" + tree.uuid)["name"], "T");
    const json notes = ask("GET", "/trees/" + tree.uuid + "/notes")["notes"];
    EXPECT_EQ(titles(notes), (Titles{"A", "B"}));
    EXPECT_TRUE(notes[0]["parent"].is_null());
    EXPECT_EQ(notes[1]["parent"], a.uuid);
    EXPECT_FALSE(notes[1].contains("content"));

    const json note = ask("GET", at(b));
    EXPECT_EQ(last.revision.size(), 32u);
    EXPECT_EQ(note["content"], "text");
    EXPECT_EQ(note["path"], "T / A / B");
    EXPECT_EQ(note["tags"], json({"Work"}));
    EXPECT_EQ(note["aliases"], json({"Second"}));
    EXPECT_EQ(note["properties"], json({{"z", "1"}, {"a", "2"}}));
    EXPECT_LT(last.body.find("\"z\""), last.body.find("\"a\"")) << "in their order";
    EXPECT_EQ(note["linked_from"][0]["title"], "A");
    EXPECT_EQ(note["attachments"][0]["name"], "plan.txt");
    EXPECT_TRUE(note["updated"].get<std::string>().ends_with("Z"));
    ask("GET", "/attachments/" + note["attachments"][0]["id"].get<std::string>());
    EXPECT_EQ(last.status, 200);
    EXPECT_EQ(last.fileName, "plan.txt");
    EXPECT_EQ(std::filesystem::file_size(last.file), 6u);

    EXPECT_EQ(titles(ask("GET", "/notes", {}, {}, {{"title", "second"}})["notes"]), Titles{"B"});
    EXPECT_EQ(titles(ask("GET", "/notes", {}, {}, {{"tag", "work"}})["notes"]), Titles{"B"});
    EXPECT_EQ(titles(ask("GET", "/notes", {}, {}, {{"find", "a"}})["notes"]), Titles{"A"});
    EXPECT_EQ(ask("GET", "/notes", {}, {}, {{"limit", "1"}})["notes"].size(), 1u);
    const Tree other = store.createTree("Other");
    EXPECT_TRUE(ask("GET", "/notes", {}, {}, {{"tag", "work"}, {"tree", other.uuid}})["notes"].empty());
    const json hits = ask("GET", "/search", {}, {}, {{"q", "tex"}})["hits"];
    ASSERT_EQ(hits.size(), 1u);
    EXPECT_EQ(hits[0]["note"]["id"], b.uuid);
    EXPECT_EQ(hits[0]["snippet"], "text");
    EXPECT_EQ(ask("GET", "/tags")["tags"], json({{{"name", "Work"}, {"notes", 1}}}));

    EXPECT_EQ(code("GET", "/nothing"), "404 not_found");
    EXPECT_EQ(code("GET", "/notes/1"), "404 not_found");
    EXPECT_EQ(code("GET", "/notes/" + newUuid()), "404 not_found");
    EXPECT_EQ(code("GET", "/attachments/" + newUuid()), "404 not_found");
    EXPECT_EQ(code("GET", "/search"), "400 bad_request");
    EXPECT_EQ(code("GET", "/notes", {}, {}, {{"limit", "-1"}}), "400 bad_request");
    EXPECT_EQ(code("DELETE", "/trees/" + tree.uuid), "405 method_not_allowed") << "nothing is removed for good";
    EXPECT_EQ(last.allow, "GET, PATCH");
    EXPECT_FALSE(last.changed);
}

TEST_F(ApiTest, NotesAreMadeAndChanged)
{
    const std::string notes = "/trees/" + tree.uuid + "/notes";
    json made = ask("POST", notes, R"({"title": "New", "content": "Hello ž", "tags": ["x", "X"], "aliases": ["N"], "properties": {"b": "1", "a": "2"}, "favorite": true})");
    ASSERT_EQ(last.status, 201);
    EXPECT_TRUE(last.changed);
    EXPECT_EQ(last.location, "/notes/" + made["id"].get<std::string>());
    EXPECT_EQ(made["content"], "Hello ž");
    EXPECT_EQ(made["tags"], json({"x"}));
    EXPECT_EQ(made["favorite"], true);
    const NoteInfo note = *store.infoByUuid(made["id"].get<std::string>());
    const json child = ask("POST", notes, json{{"title", "Child"}, {"parent", note.uuid}, {"position", 0}}.dump());
    EXPECT_EQ(child["parent"], note.uuid);
    const Note linking = add("Linking", "[[New]]");

    // Only with the revision that is there.
    (void)ask("GET", at(note));
    const std::string seen = last.revision;
    EXPECT_EQ(code("PATCH", at(note), R"({"content": "x"})"), "428 revision_required");
    EXPECT_EQ(last.revision, seen);
    json changed = ask("PATCH", at(note), R"({"title": "Newer", "content": "Second", "tags": ["y"], "aliases": [], "properties": {"a": "3", "c": "4"}, "favorite": false})", "\"" + seen + "\"");
    ASSERT_EQ(last.status, 200) << last.body;
    EXPECT_NE(last.revision, seen);
    EXPECT_EQ(changed["title"], "Newer");
    EXPECT_EQ(changed["tags"], json({"y"}));
    EXPECT_TRUE(changed["aliases"].empty());
    EXPECT_EQ(changed["properties"], json({{"a", "3"}, {"c", "4"}}));
    EXPECT_EQ(changed["favorite"], false);
    EXPECT_EQ(store.note(linking.id)->content, "[[Newer]]");
    EXPECT_EQ(store.versions(note.id).front().content, "Hello ž") << "it can be brought back";
    EXPECT_EQ(code("PATCH", at(note), R"({"content": "Third"})", "\"" + seen + "\""), "412 changed_meanwhile");
    EXPECT_EQ(store.note(note.id)->content, "Second");
    EXPECT_EQ(code("PATCH", at(note), R"({"content": "Third"})", "*"), "200");
    EXPECT_EQ(store.versions(note.id).front().content, "Second") << "also a short while after the version before";

    (void)ask("POST", at(note, "/append"), R"({"text": "line"})");
    EXPECT_EQ(store.note(note.id)->content, "Third\nline");
    EXPECT_EQ(code("POST", at(note, "/append"), R"({"text": "line"})", "\"" + seen + "\""), "412 changed_meanwhile");

    // All or nothing.
    (void)ask("GET", at(note));
    const std::string before = last.body;
    EXPECT_EQ(code("PATCH", at(note), R"({"content": "lost", "tags": ["lost"], "aliases": [")" + newUuid() + R"("]})", "*"), "409 not_possible");
    EXPECT_EQ(code("PATCH", at(note), R"({"content": "lost", "favorite": 1})", "*"), "400 bad_request");
    (void)ask("GET", at(note));
    EXPECT_EQ(last.body, before);

    EXPECT_EQ(ask("POST", at(note, "/attachments"), std::string("a\0b", 3), {}, {{"name", "../x y.bin"}})["size"], 3);
    ASSERT_EQ(store.attachments(note.id).size(), 1u);
    EXPECT_EQ(store.attachments(note.id)[0].fileName.find('/'), std::string::npos);
    EXPECT_EQ(code("POST", at(note, "/attachments"), "x"), "400 bad_request");

    EXPECT_EQ(ask("POST", "/trees", R"({"name": "Second"})")["name"], "Second");
    EXPECT_EQ(ask("PATCH", last.location, R"({"name": "2nd", "position": 0})")["name"], "2nd");
    EXPECT_EQ(store.trees().front().name, "2nd");
}

TEST_F(ApiTest, NotesAreMovedAndThrownAway)
{
    const Note a = add("A"), b = add("B"), c = add("C", {}, b.id);
    const Tree other = store.createTree("Other");
    EXPECT_EQ(ask("POST", at(c, "/move"), json{{"parent", a.uuid}}.dump())["parent"], a.uuid);
    EXPECT_TRUE(ask("POST", at(c, "/move"), R"({"parent": null, "position": 0})")["parent"].is_null());
    EXPECT_EQ(titles(ask("GET", "/trees/" + tree.uuid + "/notes")["notes"]), (Titles{"C", "A", "B"}));
    EXPECT_EQ(ask("POST", at(c, "/move"), R"({"position": 1})")["parent"], nullptr);
    EXPECT_EQ(titles(ask("GET", "/trees/" + tree.uuid + "/notes")["notes"]), (Titles{"A", "C", "B"}));
    (void)ask("POST", at(c, "/move"), json{{"parent", a.uuid}}.dump());
    EXPECT_EQ(code("POST", at(a, "/move"), json{{"parent", c.uuid}}.dump()), "409 not_possible") << "below itself";
    EXPECT_EQ(ask("POST", at(a, "/move"), json{{"tree", other.uuid}}.dump())["tree"], other.uuid);
    EXPECT_EQ(store.info(c.id)->treeId, other.id);

    EXPECT_EQ(code("DELETE", at(a)), "204");
    EXPECT_TRUE(last.changed);
    EXPECT_TRUE(store.info(c.id)->deleted);
    EXPECT_EQ(titles(ask("GET", "/trash")["notes"]), Titles{"A"});
    EXPECT_EQ(ask("GET", at(a))["trashed"], true);
    EXPECT_EQ(code("DELETE", at(a)), "409 in_trash");
    EXPECT_EQ(code("PATCH", at(a), "{}", "*"), "409 in_trash");
    EXPECT_EQ(ask("POST", at(a, "/restore"))["trashed"], false);
    EXPECT_FALSE(store.info(c.id)->deleted);
    EXPECT_EQ(code("POST", at(a, "/restore")), "409 not_in_trash");
}

TEST_F(ApiTest, TasksAndReminders)
{
    const Note a = add("A");
    EXPECT_EQ(code("POST", "/tasks", R"({"title": "x"})"), "400 bad_request") << "it belongs to nothing";
    json task = ask("POST", "/tasks", json{{"title", " Water "}, {"note", a.uuid}, {"deadline", "2026-01-01"}, {"repeat_days", 7}, {"group", "home"}, {"asap", true}, {"description", "all\nof them"}}.dump());
    ASSERT_EQ(last.status, 201) << last.body;
    EXPECT_TRUE(last.changed);
    const std::string at = last.location;
    EXPECT_EQ(at, "/tasks/" + task["id"].get<std::string>());
    EXPECT_EQ(task["title"], "Water");
    EXPECT_EQ(task["tree"], tree.uuid);
    EXPECT_EQ(task["note"], a.uuid);
    EXPECT_EQ(task["note_title"], "A");
    EXPECT_EQ(task["overdue"], true);
    EXPECT_TRUE(task["done_at"].is_null());

    task = ask("POST", at + "/complete");
    EXPECT_EQ(task["done"], false) << "it comes again";
    EXPECT_GT(task["deadline"].get<std::string>(), today());
    EXPECT_FALSE(task["last_done_at"].is_null());
    task = ask("PATCH", at, R"({"deadline": null, "repeat_days": 0, "asap": false, "title": "Once"})");
    EXPECT_TRUE(task["deadline"].is_null());
    EXPECT_EQ(task["description"], "all\nof them") << "what is not named stays";
    EXPECT_EQ(ask("POST", at + "/complete")["done"], true);
    EXPECT_EQ(code("POST", at + "/complete"), "409 done_already");
    EXPECT_TRUE(ask("GET", "/tasks")["tasks"].empty());
    EXPECT_EQ(ask("GET", "/tasks", {}, {}, {{"done", "true"}})["tasks"].size(), 1u);
    EXPECT_EQ(ask("POST", at + "/reopen")["done"], false);

    const Tree other = store.createTree("Other");
    EXPECT_TRUE(ask("PATCH", at, json{{"tree", other.uuid}}.dump())["note"].is_null()) << "a tree instead of the note";
    EXPECT_EQ(ask("GET", "/tasks", {}, {}, {{"tree", other.uuid}, {"group", "home"}})["tasks"].size(), 1u);
    EXPECT_TRUE(ask("GET", "/tasks", {}, {}, {{"note", a.uuid}})["tasks"].empty());
    EXPECT_EQ(ask("GET", "/tasks")["groups"], json({"home"}));
    for (const char* body : {R"({"deadline": "2026-02-30"})", R"({"deadline": "soon"})", R"({"repeat_days": -1})", R"({"repeat_days": 99999})", R"({"asap": 1})", R"({"title": ""})", R"({"done": true})"})
        EXPECT_EQ(code("PATCH", at, body), "400 bad_request") << body;
    EXPECT_EQ(code("PATCH", at, json{{"note", newUuid()}}.dump()), "404 not_found");
    EXPECT_EQ(code("DELETE", at), "204");
    EXPECT_EQ(code("GET", at), "404 not_found");

    json reminder = ask("POST", this->at(a, "/reminders"), R"({"days": 3, "text": "look"})");
    ASSERT_EQ(last.status, 201) << last.body;
    const std::string reminds = last.location;
    EXPECT_EQ(reminder["note_title"], "A");
    EXPECT_EQ(reminder["is_due"], false);
    EXPECT_TRUE(ask("GET", "/reminders", {}, {}, {{"due", "true"}})["reminders"].empty());
    reminder = ask("PATCH", reminds, R"({"due": "2026-01-02T03:04:05.678Z"})");
    EXPECT_EQ(reminder["due"], "2026-01-02T03:04:05.000Z");
    EXPECT_EQ(reminder["is_due"], true);
    EXPECT_EQ(ask("GET", "/reminders", {}, {}, {{"due", "true"}})["reminders"].size(), 1u);
    EXPECT_EQ(ask("GET", this->at(a, "/reminders"))["reminders"][0]["text"], "look");
    for (const char* body : {R"({"due": "tomorrow"})", R"({"due": "2026-01-02 03:04:05Z"})", R"({"due": "2026-01-02T25:04:05Z"})", R"({"due": "2026-01-02T03:04:05+01:00"})", "{}"})
        EXPECT_EQ(code("PATCH", reminds, body), "400 bad_request") << body;
    EXPECT_EQ(code("POST", this->at(a, "/reminders"), R"({"days": 0})"), "400 bad_request");

    const json days = ask("GET", "/calendar", {}, {}, {{"from", "2026-01-01"}, {"to", "2026-01-31"}})["days"];
    EXPECT_EQ(days["2026-01-02"][0]["kind"], "reminder");
    EXPECT_EQ(days["2026-01-02"][0]["note"], a.uuid);
    EXPECT_EQ(code("GET", "/calendar", {}, {}, {{"from", "2026-01-01"}, {"to", "2028-01-31"}}), "400 bad_request");
    EXPECT_EQ(code("DELETE", reminds), "204");
    EXPECT_EQ(code("GET", reminds), "404 not_found");
    ask("POST", "/tasks", json{{"title", "x"}, {"tree", tree.uuid}}.dump(), {}, {}, api::Access::Read);
    EXPECT_EQ(last.status, 403);
}

TEST_F(ApiTest, EarlierStatesComeBack)
{
    const Note a = add("A", "one\ntwo"), b = add("B", "other");
    ask("PATCH", at(a), R"({"content": "one\nthree"})", "*");
    const json versions = ask("GET", at(a, "/versions"))["versions"];
    ASSERT_FALSE(versions.empty());
    const std::string number = std::to_string(versions[0]["id"].get<int>());
    const json version = ask("GET", at(a, "/versions/") + number);
    EXPECT_EQ(version["content"], "one\ntwo");
    EXPECT_EQ(version["since"], json::parse(R"([["same", "one"], ["removed", "two"], ["added", "three"]])"));
    EXPECT_EQ(code("GET", at(b, "/versions/") + number), "404 not_found") << "it is of another note";
    EXPECT_EQ(code("GET", at(a, "/versions/x")), "404 not_found");
    EXPECT_EQ(ask("POST", at(a, "/versions/") + number + "/restore")["content"], "one\ntwo");
    store.choosePassword("password");
    store.encrypt({a.id});
    EXPECT_EQ(code("GET", at(a, "/versions")), "403 encrypted");
    EXPECT_EQ(code("GET", at(a, "/versions/") + number), "403 encrypted");
}

TEST_F(ApiTest, WantedNotesSearchesAndTheRest)
{
    const Note a = add("A", "[[Later]]");
    const std::string wanted = "/trees/" + tree.uuid + "/wanted";
    json list = ask("GET", wanted)["wanted"];
    ASSERT_EQ(list.size(), 1u);
    EXPECT_EQ(list[0]["title"], "Later");
    EXPECT_EQ(list[0]["by_link"], true);
    EXPECT_EQ(ask("GET", "/wanted/" + list[0]["id"].get<std::string>())["linked_from"][0]["title"], "A");
    EXPECT_EQ(ask("POST", wanted, R"({"title": "Mine"})")["by_link"], false);
    const std::string mine = "/wanted/" + json::parse(last.body)["id"].get<std::string>();
    EXPECT_EQ(ask("POST", mine + "/create", json{{"parent", a.uuid}}.dump())["parent"], a.uuid);
    EXPECT_EQ(code("GET", mine), "404 not_found");
    EXPECT_EQ(code("DELETE", "/wanted/" + list[0]["id"].get<std::string>()), "204");
    EXPECT_EQ(code("POST", wanted, R"({"title": "A"})"), "409 not_possible");

    EXPECT_EQ(ask("POST", "/searches", R"({"name": "Week", "query": "changed:7d"})")["searches"].size(), 1u);
    const json kept = ask("GET", "/searches")["searches"][0];
    EXPECT_EQ(kept["query"], "changed:7d");
    EXPECT_EQ(code("DELETE", "/searches/" + kept["id"].get<std::string>()), "204");
    EXPECT_EQ(code("DELETE", "/searches/77"), "404 not_found");

    EXPECT_EQ(ask("POST", "/inbox", R"({"text": "Idea\nmore"})")["title"], "Idea");
    EXPECT_EQ(code("POST", "/inbox", R"({"text": " "})"), "400 bad_request");
    const json day = ask("POST", "/daily", R"({"day": "2026-12-24"})");
    EXPECT_EQ(last.status, 201);
    EXPECT_EQ(day["title"], "2026-12-24");
    EXPECT_EQ(ask("POST", "/daily", R"({"day": "2026-12-24"})")["id"], day["id"]);
    EXPECT_EQ(last.status, 200);
    EXPECT_FALSE(last.changed);
    EXPECT_EQ(code("POST", "/daily", R"({"day": "24.12."})"), "400 bad_request");

    const Note model = add("Meeting", "# {{title}}");
    store.addTag(model.id, "template");
    store.setProperty(model.id, "icon", "🌱");
    const json made = ask("POST", "/trees/" + tree.uuid + "/notes", json{{"title", "Monday"}, {"template", model.uuid}}.dump());
    EXPECT_EQ(made["content"], "# Monday");
    const json listed = ask("GET", "/trees/" + tree.uuid + "/notes");
    ASSERT_FALSE(listed["notes"].empty());
    for (const auto& note : listed["notes"])
        EXPECT_EQ(note.value("icon", ""), note["title"] == "Monday" || note["title"] == "Meeting" ? "🌱" : "");

    store.setFavorite(a.id, true);
    EXPECT_EQ(titles(ask("GET", "/notes", {}, {}, {{"favorite", "true"}})["notes"]), Titles{"A"});
    const Note twin = add("A");
    EXPECT_EQ(ask("GET", "/notes", {}, {}, {{"title", "A"}, {"from", twin.uuid}})["notes"].size(), 1u) << "a link never means its own note";
    EXPECT_EQ(ask("GET", at(a))["link"], "[[" + a.uuid + "|A]]");

    const json graph = ask("GET", "/graph", {}, {}, {{"scope", "tree"}, {"tree", tree.uuid}, {"parents", "true"}});
    EXPECT_GE(graph["nodes"].size(), 5u);
    EXPECT_EQ(std::ranges::count_if(graph["nodes"], [](const json& node) { return node["note"].is_null(); }), 1) << "the root";
    EXPECT_EQ(code("GET", "/graph"), "400 bad_request");

    const json mark = ask("GET", "/changes")["change"];
    EXPECT_EQ(ask("GET", "/changes")["change"], mark);
    store.setContent(a.id, "different");
    EXPECT_NE(ask("GET", "/changes")["change"], mark);
}

TEST_F(ApiTest, AnIdOfBeforeNeverMeansAnotherOne)
{
    const Tree second = store.createTree("Second");
    const auto want = [&](const Tree& in, const std::string& title) { return "/wanted/" + ask("POST", "/trees/" + in.uuid + "/wanted", json{{"title", title}}.dump())["id"].get<std::string>(); };
    const std::string missing = want(tree, "Missing");
    EXPECT_TRUE(isUuid(missing.substr(8)));
    const auto stamp = store.wantedNotes(tree.id)[0].createdAt;
    const Id number = store.wantedNotes(tree.id)[0].id;
    EXPECT_EQ(code("DELETE", missing), "204");
    // The same name at the same time, and the database gives the number again: it is another one all the same.
    const std::string another = want(second, "Missing");
    store.database().run("UPDATE wanted_note SET created_at = ?", stamp);
    ASSERT_EQ(store.wantedNotes(second.id)[0].id, number);
    EXPECT_EQ(code("GET", missing), "404 not_found");
    EXPECT_EQ(code("POST", missing + "/create"), "404 not_found");
    EXPECT_EQ(code("POST", missing + "/keep"), "404 not_found");
    EXPECT_EQ(code("DELETE", missing), "404 not_found");
    EXPECT_EQ(code("DELETE", "/wanted/" + std::to_string(number)), "404 not_found");
    EXPECT_EQ(ask("GET", another)["tree"], second.uuid);
    // One that a link has put there has an id of its own, too.
    add("Links", "[[One]] [[Two]]");
    std::set<std::string> ids;
    for (const auto& wanted : store.wantedNotes(tree.id))
        if (isUuid(wanted.uuid))
            ids.insert(wanted.uuid);
    EXPECT_EQ(ids.size(), 2u);

    const auto keep = [&](const std::string& name, const std::string& query) { return "/searches/" + ask("POST", "/searches", json{{"name", name}, {"query", query}}.dump())["searches"][0]["id"].get<std::string>(); };
    const std::string first = keep("Same", "x");
    EXPECT_EQ(keep("Same", "y"), first) << "the search has another text now, but it is the same one";
    EXPECT_EQ(code("DELETE", first), "204");
    const std::string next = keep("Same", "z");
    EXPECT_EQ(code("DELETE", first), "404 not_found");
    EXPECT_EQ(code("DELETE", next), "204");
}

TEST_F(ApiTest, TwoPropertiesOfOneNameAreRefused)
{
    const Note a = add("A");
    store.setProperty(a.id, "colour", "green");
    EXPECT_EQ(code("PATCH", at(a), R"({"properties": {"colour": "green", " colour": "Eve"}})", "*"), "400 bad_request");
    EXPECT_EQ(store.properties(a.id), (std::vector<Property>{{"colour", "green"}}));
}

TEST_F(ApiTest, AWantedNameCanBeKept)
{
    const Note a = add("A", "[[Later]] [[Never]]");
    const json list = ask("GET", "/trees/" + tree.uuid + "/wanted")["wanted"];
    ASSERT_EQ(list.size(), 2u);
    EXPECT_EQ(ask("POST", "/wanted/" + list[0]["id"].get<std::string>() + "/keep")["by_link"], false);
    EXPECT_TRUE(last.changed);
    store.setContent(a.id, "");
    const json after = ask("GET", "/trees/" + tree.uuid + "/wanted")["wanted"];
    ASSERT_EQ(after.size(), 1u) << "the other one goes with its last link";
    EXPECT_EQ(after[0]["title"], "Later");
    EXPECT_EQ(after[0]["id"], list[0]["id"]);
}

TEST_F(ApiTest, TheTitleOfBeforeCanBecomeAnAlias)
{
    const Note a = add("Old", "text"), b = add("B", "[[Old]]");
    store.addAlias(a.id, "Gone");
    const json changed = ask("PATCH", at(a), R"({"title": "New", "aliases": ["Old", "new"]})", "*");
    EXPECT_EQ(changed["title"], "New");
    EXPECT_EQ(changed["aliases"], json({"Old"}));
    const json back = ask("PATCH", at(a), R"({"title": "Old", "aliases": ["New"]})", "*");
    EXPECT_EQ(back["title"], "Old");
    EXPECT_EQ(back["aliases"], json({"New"}));
    EXPECT_EQ(store.resolveLink("new", b.id).size(), 1u);
}

TEST_F(ApiTest, AFavouriteIsAPartOfTheRevision)
{
    const Note a = add("A");
    ask("GET", at(a));
    const std::string seen = last.revision;
    EXPECT_EQ(code("PATCH", at(a), R"({"favorite": true})", seen), "200");
    EXPECT_NE(last.revision, seen);
    EXPECT_EQ(code("PATCH", at(a), R"({"favorite": false})", seen), "412 changed_meanwhile");
    EXPECT_TRUE(store.info(a.id)->favorite);
}

TEST_F(ApiTest, ARefusedNoteOfATemplateLeavesNoFiles)
{
    const Note model = add("Model", "text");
    (void)vault->attachData(model.id, "plan.txt", "a plan");
    const auto directories = [&] { return std::distance(std::filesystem::directory_iterator(vault->attachmentsDirectory()), std::filesystem::directory_iterator()); };
    ASSERT_EQ(directories(), 1);
    const std::string notes = "/trees/" + tree.uuid + "/notes";
    EXPECT_EQ(code("POST", notes, json{{"title", "N"}, {"template", model.uuid}, {"tags", "none"}}.dump()), "400 bad_request");
    EXPECT_EQ(code("POST", notes, json{{"title", "N"}, {"template", model.uuid}, {"aliases", {newUuid()}}}.dump()), "409 not_possible");
    EXPECT_EQ(directories(), 1);
    EXPECT_EQ(store.noteCount(), 1);
    EXPECT_EQ(ask("POST", notes, json{{"title", "N"}, {"template", model.uuid}}.dump())["attachments"].size(), 1u);
    EXPECT_EQ(directories(), 2);
}

TEST_F(ApiTest, MarkdownIsTakenApart)
{
    const std::string text = "# Žluť 🌱\n\n- [x] **done**\n\n```cpp\nint a;\n```\n\n|a|\n|-:|\n|[[B\\|b]]|\n";
    const json blocks = ask("POST", "/markdown", json{{"text", text}}.dump(), {}, {}, api::Access::Read)["blocks"];
    EXPECT_EQ(last.status, 200);
    EXPECT_FALSE(last.changed);
    ASSERT_EQ(blocks.size(), 4u) << blocks;
    EXPECT_EQ(blocks[0]["kind"], "heading");
    EXPECT_EQ(blocks[0]["level"], 1);
    const json& item = blocks[1]["blocks"][0];
    EXPECT_EQ(item["checked"], true);
    EXPECT_EQ(item["mark"], 14) << "as JavaScript counts: the emoji is two";
    EXPECT_EQ(blocks[2]["language"], "cpp");
    EXPECT_EQ(blocks[2]["pieces"][0], json::parse(R"(["type", "int"])"));
    const json& cell = blocks[3]["blocks"][1]["blocks"][0];
    EXPECT_EQ(cell["align"], "right");
    EXPECT_EQ(cell["spans"][0]["kind"], "note");
    EXPECT_EQ(cell["spans"][0]["target"], "B");
    const Note b = add("B");
    EXPECT_EQ(ask("POST", "/markdown", R"({"text": "[[B]] [[None]]"})")["notes"], json({{"B", {{{"id", b.uuid}, {"title", "B"}, {"path", "T / B"}}}}, {"None", json::array()}}));
    const Note other = add("B");
    EXPECT_EQ(ask("POST", "/markdown", R"({"text": "[[B]]"})")["notes"]["B"].size(), 2u);
    const json seen = ask("POST", "/markdown", json{{"text", "[[B]]"}, {"from", b.uuid}}.dump())["notes"]["B"];
    ASSERT_EQ(seen.size(), 1u) << "another note than its own";
    EXPECT_EQ(seen[0]["id"], other.uuid);
    EXPECT_EQ(ask("POST", "/markdown", R"({"html": "<h1>A</h1><p><b>x</b></p>"})")["text"], "# A\n\n**x**");
    EXPECT_TRUE(ask("POST", "/markdown", R"({"html": "x"})")["text"].is_null());
}

TEST_F(ApiTest, RequestsAsAText)
{
    const auto steps = api::readRequests("# a remark\n### tree\nPOST /trees HTTP/1.1\nContent-Type: application/json\n\n{\"name\": \"R \\\"x\\\"\"}\n\n"
                                         "### note\r\npost http://127.0.0.1:8737/api/v1/trees/{{tree.id}}/notes\r\n{\"title\": \"{{tree.name}}\",\r\n \"content\": \"{{date}} {{other.id}}\"}\r\n\n"
                                         "###\nPATCH /notes/{{note.id}}\nIf-Match: \"{{note.etag}}\"\n\n{\"content\": \"changed\"}\n###\nGET /search?q=changed%20tag%3Aa+b&limit=3\n");
    ASSERT_EQ(steps.size(), 4u);
    EXPECT_EQ(steps[0].name, "tree");
    EXPECT_EQ(steps[1].request.method, "POST");
    EXPECT_EQ(steps[1].request.path, "/trees/{{tree.id}}/notes");
    EXPECT_EQ(steps[3].request.query.at("q"), "changed tag:a b");
    EXPECT_EQ(api::written(steps[3].request), "GET /search?limit=3&q=changed%20tag:a%20b\n");
    for (const auto& step : steps) // what is written is read as the same
    {
        const auto again = api::readRequests(api::written(step.request));
        ASSERT_EQ(again.size(), 1u);
        EXPECT_EQ(again[0].request.path, step.request.path);
        EXPECT_EQ(again[0].request.query, step.request.query);
        EXPECT_EQ(again[0].request.ifMatch, step.request.ifMatch);
        EXPECT_EQ(again[0].request.body, step.request.body);
    }

    const auto here = [this](const api::Request& request) { return api::answer(*vault, request, api::Access::Write); };
    const auto outcomes = api::run(steps, here);
    ASSERT_EQ(outcomes.size(), 4u) << outcomes.back().response.body;
    EXPECT_EQ(outcomes[2].response.status, 200) << outcomes[2].response.body;
    EXPECT_EQ(json::parse(outcomes[1].response.body)["title"], "R \"x\"");
    EXPECT_EQ(json::parse(outcomes[1].response.body)["content"], "{{date}} {{other.id}}") << "what is no answer stays";
    EXPECT_TRUE(api::described(outcomes[1].response).starts_with("201 Created\nETag: \"")) << api::described(outcomes[1].response);

    // It stops at the first that fails.
    const auto failed = api::run(api::readRequests("### a\nGET /trees\n###\nGET /notes/{{a.trees.9.id}}\n###\nPOST /inbox\n\n{\"text\": \"x\"}"), here);
    ASSERT_EQ(failed.size(), 2u);
    EXPECT_EQ(failed[1].response.status, 400);
    EXPECT_NE(failed[1].response.body.find("trees.9.id"), std::string::npos);
    EXPECT_EQ(api::run(api::readRequests("### a\nGET /trees\n###\nGET /trees/{{a.trees.0.id}}"), here).back().response.status, 200);

    EXPECT_TRUE(api::readRequests(" \n### nothing\n").empty());
    for (const char* text : {"hello", "GET", "FETCH /trees", "GET /trees\nnonsense"})
        EXPECT_THROW((void)api::readRequests(text), std::runtime_error) << text;
}

TEST_F(ApiTest, HitsAndPathsForAWindow)
{
    const Note a = add("A"), b = store.createNote(tree.id, a.id, "B");
    store.setContent(b.id, "some salt here");
    EXPECT_EQ(ask("GET", "/search", {}, {}, {{"q", "salt"}})["hits"][0]["parts"], json::parse(R"([["some ", false], ["salt", true], [" here", false]])"));
    EXPECT_EQ(ask("GET", at(b))["above"], json::array({{{"id", a.uuid}, {"title", "A"}}}));
    EXPECT_EQ(ask("GET", "/")["access"], "write");
}

TEST_F(ApiTest, TheHelpIsMadeOnce)
{
    const json made = ask("POST", "/help");
    EXPECT_EQ(made["title"], "Start here");
    EXPECT_EQ(made["tree"], helpTree(store)->uuid);
    EXPECT_EQ(last.status, 201);
    EXPECT_EQ(code("POST", "/help"), "409 exists") << "nothing is removed for good";
}

TEST_F(ApiTest, ProtectedNotesStayAsTheyAre)
{
    const Note a = add("A", "text"), b = add("B", {}, a.id);
    store.setProtected(b.id, true, false);
    EXPECT_EQ(ask("GET", at(b))["protected"], true);
    for (const auto& [method, path, body] : std::vector<std::array<std::string, 3>>{{"PATCH", "", R"({"favorite": true})"}, {"DELETE", "", ""}, {"POST", "/append", R"({"text": "x"})"}, {"POST", "/move", R"({"parent": null})"}, {"POST", "/attachments", "x"}})
        EXPECT_EQ(code(method, at(b, path), body, "*", {{"name", "x"}}), "403 protected") << path;
    EXPECT_EQ(code("DELETE", at(a)), "409 not_possible") << "it is below this one";
    EXPECT_EQ(code("POST", "/trees/" + tree.uuid + "/notes", json{{"title", "x"}, {"parent", b.uuid}}.dump()), "403 protected");
    EXPECT_EQ(code("POST", at(add("C"), "/move"), json{{"parent", b.uuid}}.dump()), "403 protected");
    EXPECT_FALSE(store.info(a.id)->deleted);
}

TEST_F(ApiTest, TheTextOfAnEncryptedNoteIsNotGivenAway)
{
    const Note a = add("Diary", "the wombat sleeps");
    const Attachment file = vault->attachData(a.id, "secret.txt", "x");
    store.choosePassword("password");
    store.encrypt({a.id});
    ASSERT_TRUE(store.isUnlocked());
    ASSERT_EQ(store.note(a.id)->content, "the wombat sleeps");
    const json note = ask("GET", at(a));
    EXPECT_TRUE(note["content"].is_null());
    EXPECT_EQ(note["encrypted"], true);
    EXPECT_EQ(last.body.find("wombat"), std::string::npos);
    const std::string seen = last.revision;
    EXPECT_TRUE(ask("GET", "/search", {}, {}, {{"q", "wombat"}})["hits"].empty());
    EXPECT_EQ(code("GET", "/attachments/" + file.uuid), "403 encrypted");
    EXPECT_EQ(code("PATCH", at(a), R"({"content": "gone"})", "*"), "403 encrypted");
    EXPECT_EQ(code("POST", at(a, "/append"), R"({"text": "x"})"), "403 encrypted");
    EXPECT_EQ(store.note(a.id)->content, "the wombat sleeps");
    EXPECT_EQ(code("PATCH", at(a), R"({"tags": ["private"]})", seen), "200") << "tags are not encrypted";
    std::this_thread::sleep_for(std::chrono::milliseconds(3));
    (void)ask("GET", at(a));
    const std::string later = last.revision;
    store.setContent(a.id, "the wombat wakes");
    (void)ask("GET", at(a));
    EXPECT_NE(last.revision, later) << "a change is seen all the same";
}

TEST_F(ApiTest, WhatMakesNoSenseIsRefused)
{
    const Note a = add("A", "text");
    const std::string notes = "/trees/" + tree.uuid + "/notes";
    for (const char* body : {"", "[]", "{", "{}", R"({"title": ""})", R"({"title": "  "})", R"({"title": 1})", R"({"title": "a\nb"})", R"({"title": "a", "other": 1})", R"({"title": "a", "content": "\u0000"})", R"({"title": "a", "tags": "x"})",
                             R"({"title": "a", "position": -1})", R"({"title": "a", "position": 1.5})", R"({"title": "a", "properties": {"k": 1}})", R"({"title": "a", "properties": ["k"]})", "{\"title\": \"\xff\"}"})
        EXPECT_EQ(code("POST", notes, body), "400 bad_request") << body;
    EXPECT_EQ(code("POST", notes, R"({"title": "a", "parent": "x"})"), "404 not_found");
    EXPECT_EQ(code("PUT", at(a), "{}"), "405 method_not_allowed");
    EXPECT_EQ(store.treeNotes(tree.id).size(), 1u);
    ask("PATCH", at(a), "{}", "*", {}, api::Access::Read);
    EXPECT_EQ(last.status, 403);
    ask("GET", at(a), {}, {}, {}, api::Access::Read);
    EXPECT_EQ(last.status, 200);
}

#ifndef _WIN32
TEST_F(ApiTest, NoFileIsShownThroughALink)
{
    const Note a = add("A");
    const Attachment file = vault->attachData(a.id, "x.txt", "x");
    std::ofstream(root / "outside.txt") << "outside";
    const auto path = vault->attachmentFile(file);
    std::filesystem::remove(path);
    EXPECT_EQ(code("GET", "/attachments/" + file.uuid), "404 file_missing");
    std::filesystem::create_symlink(root / "outside.txt", path);
    EXPECT_EQ(code("GET", "/attachments/" + file.uuid), "404 file_missing");
}
#endif

TEST(ApiToken, OnlyAFingerprintIsKept)
{
    const auto [token, secret] = api::newToken(" a|b\nc ", api::Access::Write);
    EXPECT_EQ(token.name, "a|b c");
    EXPECT_EQ(secret.size(), 71u);
    EXPECT_NE(api::newToken("x", api::Access::Read).second, secret);
    const std::string line = api::written(token);
    EXPECT_EQ(line.find(secret.substr(7)), std::string::npos);
    EXPECT_EQ(api::readToken(line), token);
    const std::vector<api::Token> tokens{api::newToken("other", api::Access::Read).first, token};
    EXPECT_EQ(api::tokenOf(tokens, secret), &tokens[1]);
    for (const std::string& wrong : {std::string(), secret.substr(1), secret + "0", token.fingerprint})
        EXPECT_EQ(api::tokenOf(tokens, wrong), nullptr);
    for (const char* bad : {"", "read", "read|1|abc|x", "admin|1|0000000000000000000000000000000000000000000000000000000000000000|x"})
        EXPECT_FALSE(api::readToken(bad).has_value()) << bad;

    RemovedDirectory directory{std::filesystem::temp_directory_path() / ("treemd-token-" + newUuid())};
    std::filesystem::create_directories(directory / "");
    Settings settings;
    settings.apiOn = true;
    settings.apiPort = 9000;
    settings.apiTokens = tokens;
    {
        AppConfig config(directory / "config");
        settings.write(config);
        ASSERT_TRUE(config.save());
    }
    EXPECT_EQ(Settings::read(AppConfig(directory / "config")), settings);
    EXPECT_FALSE(Settings().apiOn);
}

namespace
{
    /// The server with a thread for the notes, as tree-md --serve has it.
    class ApiServerTest : public ApiTest
    {
    protected:
        std::pair<api::Token, std::string> reader = api::newToken("reader", api::Access::Read), writer = api::newToken("writer", api::Access::Write);
        std::mutex mutex;
        std::vector<std::function<void()>> calls;
        std::atomic<bool> ends = false, sleeps = false;
        std::unique_ptr<api::Server> server;
        std::thread notes;
        void SetUp() override
        {
            server = std::make_unique<api::Server>(
                0, std::vector{reader.first, writer.first},
                [this](std::function<void()> call) {
                    const std::lock_guard lock(mutex);
                    calls.push_back(std::move(call));
                },
                [this](const api::Request& request, const api::Token& token) { return api::answer(*vault, request, token.access); });
            notes = std::thread([this] {
                while (!ends)
                {
                    std::vector<std::function<void()>> some;
                    if (!sleeps)
                    {
                        const std::lock_guard lock(mutex);
                        some.swap(calls);
                    }
                    for (const auto& call : some)
                        call();
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                }
            });
        }
        void TearDown() override
        {
            ends = true;
            notes.join();
            server.reset();
        }
        [[nodiscard]] httplib::Client client(const std::string& secret) const
        {
            httplib::Client result("127.0.0.1", server->port());
            result.set_bearer_token_auth(secret);
            return result;
        }
        static std::string root(const std::string& path) { return api::ROOT + path; }
    };
}

TEST_F(ApiServerTest, OnlyATokenOpensIt)
{
    EXPECT_EQ(server->address(), "http://127.0.0.1:" + std::to_string(server->port()) + "/api/v1");
    httplib::Client nobody("127.0.0.1", server->port());
    auto answer = nobody.Get(root("/trees"));
    ASSERT_TRUE(answer);
    EXPECT_EQ(answer->status, 401);
    EXPECT_EQ(answer->get_header_value("WWW-Authenticate"), "Bearer");
    EXPECT_EQ(answer->body.find("tree-md"), std::string::npos);
    EXPECT_EQ(client("treemd_wrong").Get(root("/trees"))->status, 401);
    EXPECT_EQ(client(reader.second).Get(root("/trees"))->status, 200);
    EXPECT_EQ(client(reader.second).Post(root("/trees"), R"({"name": "x"})", "application/json")->status, 403);
    EXPECT_EQ(client(writer.second).Post(root("/trees"), R"({"name": "x"})", "application/json")->status, 201);
    EXPECT_EQ(client(writer.second).Get("/")->status, 404);
    EXPECT_EQ(client(writer.second).Get("/api/v10")->status, 404);
    // A page of another address that leads here.
    answer = client(writer.second).Get(root("/trees"), httplib::Headers{{"Host", "evil.example:" + std::to_string(server->port())}});
    ASSERT_TRUE(answer);
    EXPECT_EQ(answer->status, 403);
    // A browser asks first whether a page may send the token; without one nobody learns anything.
    answer = nobody.Options(root("/trees"), httplib::Headers{{"Origin", "null"}, {"Access-Control-Request-Method", "PATCH"}, {"Access-Control-Request-Headers", "authorization, if-match"}});
    ASSERT_TRUE(answer);
    EXPECT_EQ(answer->status, 204);
    EXPECT_EQ(answer->get_header_value("Access-Control-Allow-Origin"), "*");
    EXPECT_NE(answer->get_header_value("Access-Control-Allow-Headers").find("Authorization"), std::string::npos);
    EXPECT_EQ(answer->get_header_value("Access-Control-Allow-Credentials"), "");
    EXPECT_TRUE(answer->body.empty());
    EXPECT_EQ(nobody.Options(root("/trees"))->status, 401);
    EXPECT_EQ(client(reader.second).Post(root("/markdown"), R"({"text": "# x"})", "application/json")->status, 200) << "changes nothing";
    EXPECT_THROW(api::Server(server->port(), {writer.first}, [](const auto&) {}, [](const auto&, const auto&) { return api::Response{}; }), std::runtime_error) << "nobody shares the port";
}

TEST_F(ApiServerTest, NotesTravelByHttp)
{
    auto http = client(writer.second);
    // As "curl -d" sends it, and longer than a form may be.
    const std::string text(20'000, 'x');
    auto answer = http.Post(root("/trees/" + tree.uuid + "/notes"), json{{"title", "N"}, {"content", text}}.dump(), "application/x-www-form-urlencoded");
    ASSERT_TRUE(answer);
    ASSERT_EQ(answer->status, 201) << answer->body;
    const std::string address = answer->get_header_value("Location"), tag = answer->get_header_value("ETag");
    EXPECT_TRUE(startsWith(address, root("/notes/")));
    answer = http.Get(address);
    EXPECT_EQ(json::parse(answer->body)["content"], text);
    EXPECT_EQ(answer->get_header_value("ETag"), tag);
    EXPECT_EQ(answer->get_header_value("Content-Type"), "application/json");
    EXPECT_EQ(answer->get_header_value("Cache-Control"), "no-store");
    EXPECT_EQ(http.Patch(address, httplib::Headers{{"If-Match", tag}}, R"({"content": "new"})", "application/json")->status, 200);
    EXPECT_EQ(http.Patch(address, httplib::Headers{{"If-Match", tag}}, R"({"content": "newer"})", "application/json")->status, 412);

    std::string file(300'000, '\0');
    for (std::size_t i = 0; i < file.size(); ++i)
        file[i] = static_cast<char>(i * 7);
    answer = http.Post(address + "/attachments?name=pl%C3%A1n%202.bin", file, "application/octet-stream");
    ASSERT_EQ(answer->status, 201) << answer->body;
    EXPECT_EQ(json::parse(answer->body)["name"], "plán 2.bin");
    answer = http.Get(answer->get_header_value("Location"));
    ASSERT_TRUE(answer);
    EXPECT_EQ(answer->body, file);
    EXPECT_EQ(answer->get_header_value("Content-Disposition"), "attachment; filename*=UTF-8''pl%C3%A1n%202.bin");
    answer = http.Post(address + "/attachments?name=empty", "", "text/plain");
    ASSERT_EQ(answer->status, 201) << answer->body;
    EXPECT_EQ(http.Get(answer->get_header_value("Location"))->body, "");

    EXPECT_EQ(http.Delete(address)->status, 204);
    EXPECT_EQ(http.Post(address + "/restore")->status, 200);
    EXPECT_EQ(http.Get(root("/search?q=N&limit=5"))->status, 200);
    EXPECT_EQ(http.Post(root("/trees"), httplib::UploadFormDataItems{{"name", "x", "", ""}})->status, 415);
    EXPECT_TRUE(json::parse(http.Put(address, "{}", "application/json")->body).contains("error"));
}

TEST_F(ApiServerTest, ManyAskAtOnceAndNothingIsLost)
{
    const Note note = add("Log");
    std::vector<std::thread> threads;
    std::atomic<int> refused = 0;
    for (int i = 0; i < 6; ++i)
        threads.emplace_back([&] {
            for (int k = 0; k < 15; ++k)
                if (const auto answer = client(writer.second).Post(root("/notes/" + note.uuid + "/append"), R"({"text": "line"})", "application/json"); !answer || answer->status != 200)
                    ++refused;
        });
    for (auto& thread : threads)
        thread.join();
    EXPECT_EQ(refused, 0);
    const json read = json::parse(client(reader.second).Get(root("/notes/" + note.uuid))->body);
    EXPECT_EQ(std::ranges::count(read["content"].get<std::string>(), '\n'), 89);
}

TEST_F(ApiServerTest, TheEndDoesNotWaitForAnybody)
{
    // One that is connected and says nothing, and one whose request is not looked at any more.
    const int port = server->port();
    sleeps = true;
#ifndef _WIN32
    const int silent = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = htons(static_cast<std::uint16_t>(port));
    to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    ASSERT_EQ(connect(silent, reinterpret_cast<const sockaddr*>(&to), sizeof to), 0);
    ASSERT_EQ(send(silent, "GET /api", 8, 0), 8);
#endif
    auto waiting = std::async(std::launch::async, [http = std::make_shared<httplib::Client>("127.0.0.1", port), secret = writer.second] {
        http->set_bearer_token_auth(secret);
        return http->Post(root("/trees"), R"({"name": "late"})", "application/json");
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    const auto begun = std::chrono::steady_clock::now();
    server.reset();
    EXPECT_LT(std::chrono::steady_clock::now() - begun, std::chrono::seconds(1));
    const auto answer = waiting.get();
    ASSERT_TRUE(answer);
    EXPECT_EQ(answer->status, 503);
    sleeps = false;
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    EXPECT_FALSE(httplib::Client("127.0.0.1", port).Get("/"));
    ends = true;
    notes.join();
    EXPECT_EQ(store.trees().size(), 1u) << "what was refused is not done later";
    notes = std::thread([] {});
#ifndef _WIN32
    close(silent);
#endif
}

TEST(ApiServe, ServesAVaultWithoutAWindow)
{
    RemovedDirectory root{std::filesystem::temp_directory_path() / ("treemd-serve-" + newUuid())};
    std::atomic<bool> stop = false;
    std::ostringstream out;
    const auto [token, secret] = api::newToken("x", api::Access::Write);
    EXPECT_THROW(api::serve(root / "missing", 0, {token}, stop, out), std::runtime_error);
    EXPECT_FALSE(std::filesystem::exists(root / "missing")) << "no vault is made";
    std::filesystem::create_directories(root / "old");
    std::filesystem::copy_file(std::filesystem::path(TREEMD_TEST_DATA) / "vault-0.1.0.sqlite3", root / "old" / "tree-md.sqlite3");
    EXPECT_THROW(api::serve(root / "old", 0, {token}, stop, out), std::runtime_error);
    EXPECT_EQ(Vault::look(root / "old").kind, VaultState::Kind::Older) << "nor upgraded";
    (void)Vault(root / "vault").store().createTree("T");
    EXPECT_THROW(api::serve(root / "vault", 0, {}, stop, out), std::runtime_error);
    {
        const Vault open(root / "vault");
        EXPECT_THROW(api::serve(root / "vault", 0, {token}, stop, out), ModelError);
    }
    // A port that was free a moment ago.
    int port = 0;
    {
        port = api::Server(0, {token}, [](const auto&) {}, [](const auto&, const auto&) { return api::Response{}; }).port();
    }
    auto done = std::async(std::launch::async, [&] { api::serve(root / "vault", port, {token}, stop, out); });
    httplib::Client http("127.0.0.1", port);
    http.set_bearer_token_auth(secret);
    httplib::Result answer;
    for (int i = 0; i < 100 && !(answer = http.Get("/api/v1/trees")); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    ASSERT_TRUE(answer);
    EXPECT_EQ(json::parse(answer->body)["trees"][0]["name"], "T");
    stop = true;
    done.get();
    EXPECT_NE(out.str().find(std::to_string(port)), std::string::npos);
}
