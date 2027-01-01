#include <gtest/gtest.h>

#include <chrono>
#include <fstream>
#include <sstream>
#include <thread>

#include <nlohmann/json.hpp>

#include "RemovedDirectory.hpp"
#include "treemd/core/ApiScript.hpp"
#include "treemd/core/Help.hpp"
#include "treemd/core/Templates.hpp"
#include "treemd/core/Inbox.hpp"
#include "treemd/core/Tasks.hpp"
#include "treemd/core/utils/Utils.hpp"

using namespace treemd;
using nlohmann::json;

namespace
{
    using treemd::core::Vault;
    using treemd::core::Store;
    using treemd::core::Tree;
    using treemd::core::Note;
    using treemd::core::Id;
    using treemd::core::NoteInfo;
    using treemd::core::Property;
    using treemd::core::Tasks;

    class ApiTest : public ::testing::Test
    {
    protected:
        RemovedDirectory root{std::filesystem::temp_directory_path() / ("treemd-api-" + core::utils::newUuid())};
        std::unique_ptr<Vault> vault = std::make_unique<Vault>(root / "vault");
        Store& store = vault->store();
        Tree tree = store.createTree("T");
        core::api::Response last;

        Note add(const std::string& title, const std::string& text = {}, std::optional<Id> parent = {})
        {
            const Id id = store.createNote(tree.id, parent, title).id;
            store.setContent(id, text);
            return *store.note(id);
        }
        /// The answer as JSON; the whole of it is in last.
        json ask(const std::string& method, const std::string& path, const std::string& body = {}, const std::string& ifMatch = {}, std::map<std::string, std::string> query = {},
                 core::api::Access access = core::api::Access::Write)
        {
            last = core::api::answer(*vault, {method, path, std::move(query), body, ifMatch}, access);
            return last.body.empty() ? json() : json::parse(last.body);
        }
        std::string code(const std::string& method, const std::string& path, const std::string& body = {}, const std::string& ifMatch = {}, std::map<std::string, std::string> query = {})
        {
            const json answer = ask(method, path, body, ifMatch, std::move(query));
            EXPECT_FALSE(last.changed && last.status >= 400);
            return std::to_string(last.status) + (answer.contains("error") ? " " + answer["error"]["code"].get<std::string>() : "");
        }
        std::string at(const core::NoteInfo& note, const std::string& behind = {}) { return "/notes/" + note.uuid + behind; }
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
    EXPECT_EQ(code("GET", "/notes/" + core::utils::newUuid()), "404 not_found");
    EXPECT_EQ(code("GET", "/attachments/" + core::utils::newUuid()), "404 not_found");
    EXPECT_EQ(code("GET", "/search"), "400 bad_request");
    EXPECT_EQ(code("GET", "/notes", {}, {}, {{"limit", "-1"}}), "400 bad_request");
    EXPECT_EQ(code("DELETE", "/trees/" + tree.uuid), "409 not_empty") << "no note is removed for good";
    EXPECT_EQ(code("PUT", "/trees/" + tree.uuid), "405 method_not_allowed");
    EXPECT_EQ(last.allow, "DELETE, GET, PATCH");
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

    // Who says what was seen does not write over anything else.
    (void)ask("GET", at(note));
    const std::string seen = last.revision;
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
    EXPECT_EQ(code("PATCH", at(note), R"({"content": "Third"})"), "200");
    EXPECT_EQ(store.versions(note.id).front().content, "Second") << "also a short while after the version before";

    (void)ask("POST", at(note, "/append"), R"({"text": "line"})");
    EXPECT_EQ(store.note(note.id)->content, "Third\nline");
    EXPECT_EQ(code("POST", at(note, "/append"), R"({"text": "line"})", "\"" + seen + "\""), "412 changed_meanwhile");

    // All or nothing.
    (void)ask("GET", at(note));
    const std::string before = last.body;
    EXPECT_EQ(code("PATCH", at(note), R"({"content": "lost", "tags": ["lost"], "aliases": [")" + core::utils::newUuid() + R"("]})", "*"), "409 not_possible");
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

TEST_F(ApiTest, TagsAndPropertiesAreInTheHistory)
{
    const Note a = add("A", "text");
    store.setHistoryRules(60, 100);
    (void)ask("PATCH", at(a), R"({"tags": ["one"], "properties": {"x": "1"}})");
    (void)ask("PATCH", at(a), R"({"tags": ["two"], "properties": {"y": "2", "x": "3"}, "title": "B"})");
    const json versions = ask("GET", at(a, "/versions"))["versions"];
    ASSERT_EQ(versions.size(), 2u) << "each request is one step, also a short while after another one";
    const std::string number = std::to_string(versions[0]["id"].get<int>());
    const json version = ask("GET", at(a, "/versions/") + number);
    EXPECT_EQ(version["tags"], json({"one"}));
    EXPECT_EQ(version["properties"], (json{{"x", "1"}}));
    const json back = ask("POST", at(a, "/versions/") + number + "/restore");
    EXPECT_EQ(back["title"], "A");
    EXPECT_EQ(back["tags"], json({"one"}));
    EXPECT_EQ(back["properties"], (json{{"x", "1"}}));
    store.database().run("UPDATE note_version SET details = 0");
    EXPECT_TRUE(ask("GET", at(a, "/versions/") + number)["tags"].is_null());

    (void)ask("POST", "/trees/" + tree.uuid + "/notes", R"({"title": "New", "content": "c", "tags": ["t"], "properties": {"p": "1"}})");
    ASSERT_EQ(last.status, 201) << last.body;
    EXPECT_TRUE(ask("GET", last.location + "/versions")["versions"].empty()) << "half of a new note is no state";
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
    EXPECT_GT(task["deadline"].get<std::string>(), core::today());
    EXPECT_FALSE(task["last_done_at"].is_null());
    task = ask("PATCH", at, R"({"deadline": null, "repeat_days": 0, "asap": false, "title": "Once"})");
    EXPECT_TRUE(task["deadline"].is_null());
    EXPECT_EQ(task["description"], "all\nof them") << "what is not named stays";
    EXPECT_EQ(ask("POST", at + "/complete")["done"], true);
    EXPECT_EQ(code("POST", at + "/complete"), "409 done_already");
    EXPECT_TRUE(ask("GET", "/tasks")["tasks"].empty());
    EXPECT_EQ(ask("GET", "/tasks", {}, {}, {{"done", "true"}})["tasks"].size(), 1u);
    EXPECT_EQ(ask("POST", at + "/reopen")["done"], false);

    EXPECT_TRUE(task["repeat_on"].is_null());
    task = ask("PATCH", at, R"({"repeat_days": 7})");
    task = ask("PATCH", at, R"({"repeat_on": "Monday", "deadline": "2026-12-28"})");
    EXPECT_EQ(task["repeat_on"], "monday");
    EXPECT_EQ(task["repeat_days"], 0) << "one or the other";
    task = ask("PATCH", at, R"({"repeat_days": 0, "repeat_on": "31"})");
    EXPECT_EQ(task["repeat_on"], "31");
    task = ask("PATCH", at, R"({"title": "Once more"})");
    EXPECT_EQ(task["repeat_on"], "31");
    task = ask("PATCH", at, R"({"repeat_days": 0})");
    EXPECT_TRUE(task["repeat_on"].is_null()) << "0 is never";
    EXPECT_EQ(ask("POST", at + "/complete")["done"], true);
    task = ask("POST", at + "/reopen");
    task = ask("PATCH", at, R"({"repeat_on": "31"})");
    EXPECT_EQ(code("PATCH", at, R"({"repeat_days": 7, "repeat_on": "monday"})"), "400 bad_request");
    EXPECT_EQ(code("PATCH", at, R"({"repeat_on": "someday"})"), "400 bad_request");
    task = ask("PATCH", at, R"({"repeat_days": 30})");
    EXPECT_TRUE(task["repeat_on"].is_null());
    task = ask("PATCH", at, R"({"repeat_days": 0, "repeat_on": null, "deadline": null})");
    EXPECT_EQ(task["repeat_days"], 0);

    const Tree other = store.createTree("Other");
    EXPECT_TRUE(ask("PATCH", at, json{{"tree", other.uuid}}.dump())["note"].is_null()) << "a tree instead of the note";
    EXPECT_EQ(ask("GET", "/tasks", {}, {}, {{"tree", other.uuid}, {"group", "home"}})["tasks"].size(), 1u);
    EXPECT_TRUE(ask("GET", "/tasks", {}, {}, {{"note", a.uuid}})["tasks"].empty());
    EXPECT_EQ(ask("GET", "/tasks")["groups"], json({"home"}));
    for (const char* body : {R"({"deadline": "2026-02-30"})", R"({"deadline": "soon"})", R"({"repeat_days": -1})", R"({"repeat_days": 99999})", R"({"asap": 1})", R"({"title": ""})", R"({"done": true})"})
        EXPECT_EQ(code("PATCH", at, body), "400 bad_request") << body;
    EXPECT_EQ(code("PATCH", at, json{{"note", core::utils::newUuid()}}.dump()), "404 not_found");
    EXPECT_EQ(code("DELETE", at), "204");
    EXPECT_EQ(code("GET", at), "404 not_found");

    json reminder = ask("POST", this->at(a, "/reminders"), R"({"days": 3, "text": "look"})");
    ASSERT_EQ(last.status, 201) << last.body;
    const std::string reminds = last.location;
    EXPECT_EQ(reminder["note_title"], "A");
    EXPECT_EQ(reminder["is_due"], false);
    EXPECT_TRUE(ask("GET", "/reminders", {}, {}, {{"due", "true"}})["reminders"].empty());
    reminder = ask("PATCH", reminds, R"({"due": "2026-01-02T03:04:05.678Z"})");
    EXPECT_EQ(reminder["due"], "2026-01-02T03:04:05.678Z");
    for (const auto& [given, kept] : {std::pair("05Z", "05.000Z"), std::pair("05.7Z", "05.700Z"), std::pair("05.075Z", "05.075Z"), std::pair("05.12300Z", "05.123Z")})
        EXPECT_EQ(ask("PATCH", reminds, std::string(R"({"due": "2026-01-02T03:04:)") + given + "\"}")["due"], std::string("2026-01-02T03:04:") + kept);
    EXPECT_EQ(reminder["is_due"], true);
    EXPECT_EQ(ask("GET", "/reminders", {}, {}, {{"due", "true"}})["reminders"].size(), 1u);
    EXPECT_EQ(ask("GET", this->at(a, "/reminders"))["reminders"][0]["text"], "look");
    for (const char* body : {R"({"due": "tomorrow"})", R"({"due": "2026-01-02 03:04:05Z"})", R"({"due": "2026-01-02T25:04:05Z"})", R"({"due": "2026-01-02T03:04:05+01:00"})", R"({"due": "2026-01-02T03:04:00.xyzZ"})", R"({"due": "2026-01-02T03:04:00.Z"})", R"({"due": "2026-01-02T03:04:00.1234Z"})",
                             R"({"due": "2026-01-02T+3:04:00Z"})", R"({"due": "2026-01-02T 3:04:00Z"})", R"({"due": "2026-01-02T03:04:00ZZ"})", "{}"})
        EXPECT_EQ(code("PATCH", reminds, body), "400 bad_request") << body;
    EXPECT_EQ(code("POST", this->at(a, "/reminders"), R"({"days": 0})"), "400 bad_request");

    const json days = ask("GET", "/calendar", {}, {}, {{"from", "2026-01-01"}, {"to", "2026-01-31"}})["days"];
    EXPECT_EQ(days["2026-01-02"][0]["kind"], "reminder");
    EXPECT_EQ(days["2026-01-02"][0]["note"], a.uuid);
    EXPECT_EQ(code("GET", "/calendar", {}, {}, {{"from", "2026-01-01"}, {"to", "2028-01-31"}}), "400 bad_request");
    EXPECT_EQ(code("DELETE", reminds), "204");
    EXPECT_EQ(code("GET", reminds), "404 not_found");
    ask("POST", "/tasks", json{{"title", "x"}, {"tree", tree.uuid}}.dump(), {}, {}, core::api::Access::Read);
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
    EXPECT_EQ(code("POST", wanted, R"({"title": "A", "separate": false})"), "409 not_possible");
    EXPECT_EQ(code("POST", wanted, R"({"title": "A", "separate": "yes"})"), "400 bad_request");
    const json another = ask("POST", wanted, R"({"title": "A", "separate": true})");
    EXPECT_EQ(last.status, 201);
    EXPECT_EQ(another["exists"], true);
    EXPECT_EQ(code("DELETE", "/wanted/" + another["id"].get<std::string>()), "204");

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
    const json around = ask("GET", "/graph", {}, {}, {{"scope", "around"}, {"note", made["id"]}, {"depth", "20"}});
    EXPECT_EQ(around["nodes"].size(), 1u);
    for (const char* wrong : {"0", "21", "-1", "x"})
        EXPECT_EQ(ask("GET", "/graph", {}, {}, {{"scope", "around"}, {"note", made["id"]}, {"depth", wrong}})["error"]["code"], "bad_request") << wrong;

}

TEST_F(ApiTest, AnIdOfBeforeNeverMeansAnotherOne)
{
    const Tree second = store.createTree("Second");
    const auto want = [&](const Tree& in, const std::string& title) { return "/wanted/" + ask("POST", "/trees/" + in.uuid + "/wanted", json{{"title", title}}.dump())["id"].get<std::string>(); };
    const std::string missing = want(tree, "Missing");
    const auto stamp = store.wantedNotes(tree.id)[0].createdAt;
    const Id number = store.wantedNotes(tree.id)[0].id;
    EXPECT_EQ(code("DELETE", missing), "204");
    // The same name in the same tree at the same time.
    const std::string again = want(tree, "Missing");
    store.database().run("UPDATE wanted_note SET created_at = ?", stamp);
    EXPECT_NE(store.wantedNotes(tree.id)[0].id, number);
    EXPECT_EQ(code("DELETE", missing), "404 not_found");
    ASSERT_EQ(store.wantedNotes(tree.id).size(), 1u);
    store.removeWanted(store.wantedNotes(tree.id)[0].id);
    // The same by a link.
    const Note linking = add("Linking", "[[Missing]]");
    EXPECT_NE(store.wantedNotes(tree.id)[0].id, number);
    store.setContent(linking.id, "");
    // Version 0.5.0 gives the number again. It is another one all the same if it stands for something else.
    (void)want(second, "Missing");
    store.database().run("UPDATE wanted_note SET created_at = ?, id = ?", stamp, number);
    const std::string another = "/wanted/" + ask("GET", "/trees/" + second.uuid + "/wanted")["wanted"][0]["id"].get<std::string>();
    ASSERT_EQ(store.wantedNotes(second.id)[0].id, number);
    EXPECT_EQ(code("GET", missing), "404 not_found");
    EXPECT_EQ(code("POST", missing + "/create"), "404 not_found");
    EXPECT_EQ(code("POST", missing + "/keep"), "404 not_found");
    EXPECT_EQ(code("DELETE", missing), "404 not_found");
    EXPECT_EQ(code("DELETE", "/wanted/" + std::to_string(number)), "404 not_found");
    EXPECT_EQ(ask("GET", another)["tree"], second.uuid);
    // It is the same one as long as it is in the list.
    EXPECT_EQ("/wanted/" + ask("POST", another + "/keep")["id"].get<std::string>(), another);

    const auto keep = [&](const std::string& name, const std::string& query) { return "/searches/" + ask("POST", "/searches", json{{"name", name}, {"query", query}}.dump())["searches"][0]["id"].get<std::string>(); };
    const std::string first = keep("Same", "x");
    EXPECT_EQ(keep("Same", "x"), first);
    const Id kept = store.savedSearches()[0].id;
    EXPECT_EQ(code("DELETE", first), "204");
    const std::string twin = keep("Same", "x");
    EXPECT_NE(twin, first) << "another one, though nobody can tell them apart";
    EXPECT_EQ(code("DELETE", first), "404 not_found");
    EXPECT_EQ(code("DELETE", twin), "204");
    (void)keep("Same", "z");
    store.database().run("UPDATE saved_search SET id = ?", kept); // as 0.5.0 would number it
    const std::string next = "/searches/" + ask("GET", "/searches")["searches"][0]["id"].get<std::string>();
    EXPECT_EQ(code("DELETE", first), "404 not_found");
    EXPECT_EQ(code("DELETE", "/searches/" + std::to_string(kept)), "404 not_found");
    EXPECT_NE(keep("Same", "another text"), next) << "who has seen the text of before does not remove this one";
    EXPECT_EQ(code("DELETE", next), "404 not_found");
    EXPECT_EQ(code("DELETE", keep("Same", "another text")), "204");
}

TEST_F(ApiTest, NoRequestLeavesOutWhatWasSeen)
{
    const Note a = add("A", "first");
    ask("GET", at(a));
    const std::string seen = last.revision;
    const auto version = [&] { return std::to_string(store.versions(a.id).front().id); };
    store.setContent(a.id, "second");
    EXPECT_EQ(code("PATCH", at(a), R"({"content": "x"})", seen), "412 changed_meanwhile");
    EXPECT_EQ(code("POST", at(a, "/append"), R"({"text": "x"})", seen), "412 changed_meanwhile");
    EXPECT_EQ(code("POST", at(a, "/move"), R"({"position": 0})", seen), "412 changed_meanwhile");
    EXPECT_EQ(code("POST", at(a, "/attachments"), "x", seen, {{"name", "x.txt"}}), "412 changed_meanwhile");
    EXPECT_EQ(code("POST", at(a, "/reminders"), R"({"days": 1})", seen), "412 changed_meanwhile");
    EXPECT_EQ(code("PATCH", at(a), R"({"content": "third"})"), "200");
    EXPECT_EQ(code("POST", at(a, "/versions/" + version() + "/restore"), {}, seen), "412 changed_meanwhile");
    EXPECT_EQ(code("DELETE", at(a), {}, seen), "412 changed_meanwhile");
    EXPECT_TRUE(store.attachments(a.id).empty());
    EXPECT_TRUE(Tasks(store).remindersOf(a.id).empty());
    store.trashNote(a.id);
    EXPECT_EQ(code("POST", at(a, "/restore"), {}, seen), "412 changed_meanwhile");
    EXPECT_TRUE(store.info(a.id)->deleted);
    ask("GET", at(a));
    const std::string now = last.revision;
    EXPECT_EQ(code("POST", at(a, "/restore"), {}, now), "200");
    EXPECT_EQ(code("POST", at(a, "/attachments"), "x", "\"" + now + "\"", {{"name", "x.txt"}}), "201");

    // Where it cannot be compared with anything it is not passed over in silence.
    EXPECT_EQ(code("PATCH", "/trees/" + tree.uuid, R"({"name": "N"})", seen), "400 bad_request");
    EXPECT_EQ(code("POST", "/inbox", R"({"text": "x"})", seen), "400 bad_request");
    EXPECT_EQ(code("PATCH", "/trees/" + tree.uuid, R"({"name": "N"})", "*"), "200");
    EXPECT_EQ(code("GET", at(a), {}, seen), "200") << "reading does no harm";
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
    EXPECT_EQ(code("POST", notes, json{{"title", "N"}, {"template", model.uuid}, {"aliases", {core::utils::newUuid()}}}.dump()), "409 not_possible");
    EXPECT_EQ(directories(), 1);
    EXPECT_EQ(store.noteCount(), 1);
    EXPECT_EQ(ask("POST", notes, json{{"title", "N"}, {"template", model.uuid}}.dump())["attachments"].size(), 1u);
    EXPECT_EQ(directories(), 2);
}

TEST_F(ApiTest, RequestsAsAText)
{
    const auto steps = core::api::readRequests("# a remark\n### tree\nPOST /trees HTTP/1.1\nContent-Type: application/json\n\n{\"name\": \"R \\\"x\\\"\"}\n\n"
                                         "### note\r\npost trees/{{tree.id}}/notes\r\n{\"title\": \"{{tree.name}}\",\r\n \"content\": \"{{date}} {{other.id}}\"}\r\n\n"
                                         "###\nPATCH /notes/{{note.id}}\nIf-Match: \"{{note.etag}}\"\n\n{\"content\": \"changed\"}\n###\nGET /search?q=changed%20tag%3Aa+b&limit=3\n");
    ASSERT_EQ(steps.size(), 4u);
    EXPECT_EQ(steps[0].name, "tree");
    EXPECT_EQ(steps[1].request.method, "POST");
    EXPECT_EQ(steps[1].request.path, "/trees/{{tree.id}}/notes");
    EXPECT_EQ(steps[3].request.query.at("q"), "changed tag:a b");
    EXPECT_EQ(core::api::written(steps[3].request), "GET /search?limit=3&q=changed%20tag:a%20b\n");
    for (const auto& step : steps) // what is written is read as the same
    {
        const auto again = core::api::readRequests(core::api::written(step.request));
        ASSERT_EQ(again.size(), 1u);
        EXPECT_EQ(again[0].request.path, step.request.path);
        EXPECT_EQ(again[0].request.query, step.request.query);
        EXPECT_EQ(again[0].request.ifMatch, step.request.ifMatch);
        EXPECT_EQ(again[0].request.body, step.request.body);
    }

    const auto here = [this](const core::api::Request& request) { return core::api::answer(*vault, request, core::api::Access::Write); };
    const auto outcomes = core::api::run(steps, here);
    ASSERT_EQ(outcomes.size(), 4u) << outcomes.back().response.body;
    EXPECT_EQ(outcomes[2].response.status, 200) << outcomes[2].response.body;
    EXPECT_EQ(json::parse(outcomes[1].response.body)["title"], "R \"x\"");
    EXPECT_EQ(json::parse(outcomes[1].response.body)["content"], "{{date}} {{other.id}}") << "what is no answer stays";
    EXPECT_TRUE(core::api::described(outcomes[1].response).starts_with("201 Created\nETag: \"")) << core::api::described(outcomes[1].response);

    // It stops at the first that fails.
    const auto failed = core::api::run(core::api::readRequests("### a\nGET /trees\n###\nGET /notes/{{a.trees.9.id}}\n###\nPOST /inbox\n\n{\"text\": \"x\"}"), here);
    ASSERT_EQ(failed.size(), 2u);
    EXPECT_EQ(failed[1].response.status, 400);
    EXPECT_NE(failed[1].response.body.find("trees.9.id"), std::string::npos);
    EXPECT_EQ(core::api::run(core::api::readRequests("### a\nGET /trees\n###\nGET /trees/{{a.trees.0.id}}"), here).back().response.status, 200);

    // A revision that is asked for and is not there is no leave to write over anything.
    const Note a = add("A", "text"), empty = add("Empty");
    for (const std::string match : {"{{list.etag}}", "\"{{list.etag}}\"", "{{note.content}}"})
    {
        const auto refused = core::api::run(core::api::readRequests("### list\nGET /notes?title=A\n### note\nGET " + at(empty) + "\n### edit\nPATCH /notes/{{list.notes.0.id}}\nIf-Match: " + match + "\n\n{\"content\": \"over it\"}"), here);
        ASSERT_EQ(refused.size(), 3u);
        EXPECT_EQ(refused[2].response.status, 400) << match << refused[2].response.body;
    }
    EXPECT_EQ(store.note(a.id)->content, "text");
    EXPECT_THROW((void)core::api::readRequests("PATCH " + at(a) + "\nIf-Match:\n\n{\"content\": \"over it\"}"), std::runtime_error);

    EXPECT_TRUE(core::api::readRequests(" \n### nothing\n").empty());
    for (const char* text : {"hello", "GET", "FETCH /trees", "PUT /trees", "GET /trees\nnonsense"})
        EXPECT_THROW((void)core::api::readRequests(text), std::runtime_error) << text;
}

TEST_F(ApiTest, HitsAndPaths)
{
    const Note a = add("A"), b = store.createNote(tree.id, a.id, "B");
    store.setContent(b.id, "some salt here");
    EXPECT_EQ(ask("GET", "/search", {}, {}, {{"q", "salt"}})["hits"][0]["snippet"], "some salt here");
    EXPECT_EQ(ask("GET", at(b))["above"], json::array({{{"id", a.uuid}, {"title", "A"}}}));
    EXPECT_EQ(ask("GET", "/")["access"], "write");
}

TEST_F(ApiTest, ASearchCanBeKeptToATree)
{
    const Tree other = store.createTree("Other");
    for (int i = 0; i < 30; ++i)
        store.setContent(store.createNote(other.id, {}, "Salt " + std::to_string(i)).id, "salt");
    add("Soup", "salt is in it");
    EXPECT_EQ(ask("GET", "/search", {}, {}, {{"q", "salt"}, {"limit", "5"}})["hits"].size(), 5u);
    const json hits = ask("GET", "/search", {}, {}, {{"q", "salt"}, {"limit", "5"}, {"tree", tree.uuid}})["hits"];
    ASSERT_EQ(hits.size(), 1u);
    EXPECT_EQ(hits[0]["note"]["title"], "Soup");
    EXPECT_EQ(code("GET", "/search", {}, {}, {{"q", "salt"}, {"tree", core::utils::newUuid()}}), "404 not_found");
}

TEST_F(ApiTest, ChangesTogetherAreAllDoneOrNone)
{
    const Note a = add("A", "one"), b = add("B", "two"), c = add("C", "three");
    const auto part = [](const std::string& method, const NoteInfo& note, const json& body = nullptr, const std::string& seen = {}) {
        json result{{"method", method}, {"path", "/notes/" + note.uuid}};
        if (!body.is_null())
            result["body"] = body;
        if (!seen.empty())
            result["if_match"] = seen;
        return result;
    };
    const auto all = [](const json& list) { return json{{"requests", list}}.dump(); };
    const std::string seen = (ask("GET", at(a)), last.revision);
    store.setProtected(c.id, true, false);
    EXPECT_EQ(code("POST", "/together", all({part("PATCH", a, {{"content", "new"}}), part("DELETE", b), part("DELETE", c)})), "403 protected");
    EXPECT_EQ(code("POST", "/together", all({part("DELETE", b), part("PATCH", a, {{"content", "new"}}, "wrong")})), "412 changed_meanwhile");
    EXPECT_EQ(code("POST", "/together", all({part("DELETE", b), {{"method", "POST"}, {"path", "/daily"}}})), "400 bad_request");
    EXPECT_EQ(code("POST", "/together", all({part("DELETE", b), {{"method", "POST"}, {"path", "/together"}}})), "400 bad_request");
    EXPECT_EQ(code("POST", "/together", all(json::array())), "400 bad_request");
    EXPECT_EQ(code("POST", "/together", R"({"requests":[5]})"), "400 bad_request");
    EXPECT_EQ(store.note(a.id)->content, "one");
    EXPECT_FALSE(store.info(b.id)->deleted);
    EXPECT_TRUE(store.versions(a.id).empty()) << "nor is anything in the history";

    const json done = ask("POST", "/together", all({part("PATCH", a, {{"content", "new"}}, seen), part("DELETE", b)}));
    EXPECT_TRUE(last.changed);
    EXPECT_EQ(done["answers"][1]["status"], 204);
    ask("GET", at(a));
    EXPECT_EQ(done["answers"][0]["revision"], last.revision);
    EXPECT_EQ(store.note(a.id)->content, "new");
    EXPECT_TRUE(store.info(b.id)->deleted);
}

TEST_F(ApiTest, NotesAreMovedAndRestoredTogether)
{
    const Note a = add("A"), b = add("B"), c = add("C", {}, b.id);
    store.trashNote(a.id);
    const auto part = [](const std::string& method, const std::string& path, const json& body = json::object()) { return json{{"method", method}, {"path", path}, {"body", body}}; };
    const auto together = [](const json& list) { return json{{"requests", list}}.dump(); };
    EXPECT_EQ(code("POST", "/together", together({part("POST", at(a, "/restore")), part("POST", at(c, "/move"), {{"parent", c.uuid}})})), "409 not_possible");
    EXPECT_TRUE(store.info(a.id)->deleted) << "all of it or nothing";
    ask("POST", "/together", together({part("POST", at(a, "/restore")), part("POST", at(c, "/move"), {{"parent", a.uuid}, {"position", 0}}), part("DELETE", at(b))}));
    EXPECT_EQ(last.status, 200) << last.body;
    EXPECT_FALSE(store.info(a.id)->deleted);
    EXPECT_EQ(store.info(c.id)->parentId, a.id);
    EXPECT_TRUE(store.info(b.id)->deleted);
    EXPECT_EQ(code("POST", "/together", together({part("POST", at(a, "/attachments"))})), "400 bad_request") << "files cannot be brought back";
}

TEST_F(ApiTest, FilesFollowOnlyWhatIsDone)
{
    const Note a = add("A"), b = add("B");
    const auto file = vault->attachmentFile(vault->attachData(a.id, "plan.txt", "a plan"));
    const auto isWritable = [&file] { return (std::filesystem::status(file).permissions() & std::filesystem::perms::owner_write) != std::filesystem::perms::none; };
    store.trashNote(a.id);
    std::filesystem::permissions(file, std::filesystem::perms::owner_write, std::filesystem::perm_options::remove);
    const auto together = [&](const std::string& way) { return json{{"requests", {{{"method", "POST"}, {"path", at(a, "/restore")}}, {{"method", "POST"}, {"path", at(b, "/move")}, {"body", {{"parent", way}}}}}}}.dump(); };
    EXPECT_EQ(code("POST", "/together", together(b.uuid)), "409 not_possible");
    EXPECT_TRUE(store.info(a.id)->deleted);
    EXPECT_FALSE(isWritable()) << "the file has changed, although nothing was done";
    EXPECT_EQ(code("POST", "/together", together(a.uuid)), "200");
    EXPECT_TRUE(isWritable());
}

TEST_F(ApiTest, WhatIsInUseCanBeListed)
{
    const Tree other = store.createTree("Other");
    const Note a = add("A", "[[Nowhere]]"), b = add("B"), secret = add("Secret", "[[Hidden]]");
    const Id far = store.createNote(other.id, std::nullopt, "Far").id;
    store.addTag(a.id, "x");
    store.addTag(far, "y");
    store.setProperty(a.id, "status", "open");
    store.setProperty(b.id, "status", "open");
    store.setProperty(far, "size", "1");
    store.choosePassword("password");
    store.encrypt({secret.id});
    EXPECT_EQ(ask("GET", "/tags")["tags"].size(), 2u);
    EXPECT_EQ(ask("GET", "/tags", {}, {}, {{"tree", other.uuid}})["tags"], json::parse(R"([{"name":"y","notes":1}])"));
    EXPECT_EQ(ask("GET", "/properties", {}, {}, {{"tree", tree.uuid}})["properties"], json::parse(R"([{"name":"status","notes":2,"values":["open"]}])"));
    EXPECT_EQ(ask("GET", "/properties")["properties"].size(), 2u);
    const json links = ask("GET", "/links", {}, {}, {{"tree", tree.uuid}});
    ASSERT_EQ(links["broken"].size(), 1u) << links.dump();
    EXPECT_EQ(links["broken"][0]["target"], "Nowhere");
    EXPECT_EQ(links.dump().find("Hidden"), std::string::npos);
    EXPECT_EQ(links.dump().find("Far"), std::string::npos);
    EXPECT_NE(links["alone"].dump().find("\"B\""), std::string::npos);
}

TEST_F(ApiTest, OnlyAnEmptyTreeCanBeRemoved)
{
    const std::string at = "/trees/" + tree.uuid;
    const Note a = add("A", "[[Wanted]]");
    EXPECT_EQ(code("DELETE", at), "409 not_empty");
    store.trashNote(a.id);
    EXPECT_EQ(code("DELETE", at), "409 not_empty") << "a note of it is in the trash";
    store.purgeNote(a.id);
    ask("POST", "/tasks", json{{"title", "x"}, {"tree", tree.uuid}}.dump());
    const std::string task = last.location;
    EXPECT_EQ(code("DELETE", at), "409 not_empty");
    ask("DELETE", task);
    EXPECT_EQ(code("DELETE", at), "204");
    EXPECT_TRUE(store.trees().empty());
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
    const core::Attachment file = vault->attachData(a.id, "secret.txt", "x");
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
    EXPECT_EQ(code("HEAD", at(a)), "405 method_not_allowed");
    ask("PATCH", at(a), "{}", "*", {}, core::api::Access::Read);
    EXPECT_EQ(last.status, 403);
    ask("GET", at(a), {}, {}, {}, core::api::Access::Read);
    EXPECT_EQ(last.status, 200);
}

#ifndef _WIN32
TEST_F(ApiTest, NoFileIsShownThroughALink)
{
    const Note a = add("A");
    const core::Attachment file = vault->attachData(a.id, "x.txt", "x");
    std::ofstream(root / "outside.txt") << "outside";
    const auto path = vault->attachmentFile(file);
    std::filesystem::remove(path);
    EXPECT_EQ(code("GET", "/attachments/" + file.uuid), "404 file_missing");
    std::filesystem::create_symlink(root / "outside.txt", path);
    EXPECT_EQ(code("GET", "/attachments/" + file.uuid), "404 file_missing");
}
#endif

TEST_F(ApiTest, DailyNotesAndTheInboxStayInTheirTree)
{
    const Tree other = store.createTree("Other");
    const std::string here = R"(", "tree": ")" + tree.uuid + "\"}", there = R"(", "tree": ")" + other.uuid + "\"}";
    for (const auto& [path, body] : {std::pair<std::string, std::string>("/daily", R"({"day": "2026-12-24)"), std::pair<std::string, std::string>("/inbox", R"({"text": "Idea)")})
    {
        EXPECT_EQ(ask("POST", path, body + there)["tree"], other.uuid) << path;
        const int before = store.noteCount();
        EXPECT_EQ(code("POST", path, body + here), "409 elsewhere") << path;
        EXPECT_EQ(store.noteCount(), before);
        EXPECT_EQ(ask("POST", path, body + "\"}")["tree"], other.uuid) << "without a tree it is that one";
        EXPECT_LT(last.status, 300);
        EXPECT_EQ(code("POST", path, body + there), path == "/daily" ? "200" : "201");
        // When the note is gone, a new one can be made anywhere.
        store.trashNote((path == "/daily" ? dailyNotesParent(store) : inboxParent(store))->id);
        EXPECT_EQ(ask("POST", path, body + here)["tree"], tree.uuid) << path;
    }
}

TEST_F(ApiTest, ItTellsWhetherReplacedTextsAreKept)
{
    const Note note = add("N", "before");
    EXPECT_EQ(ask("GET", "/")["history"], true);
    (void)ask("PATCH", at(note), R"({"content": "after"})");
    EXPECT_EQ(ask("GET", at(note, "/versions"))["versions"].size(), 1u);
    store.setHistoryRules(10, 0);
    EXPECT_EQ(ask("GET", "/")["history"], false);
    (void)ask("PATCH", at(note), R"({"content": "last"})");
    EXPECT_TRUE(ask("GET", at(note, "/versions"))["versions"].empty()) << "the user does not want any to be kept";
}

TEST_F(ApiTest, AliasesStandInTheOrderOfTheRequest)
{
    const Note note = add("N");
    const auto put = [&](const json& aliases) { return ask("PATCH", at(note), json{{"aliases", aliases}}.dump(), "*")["aliases"]; };
    EXPECT_EQ(put({"A", "B", "C"}), json({"A", "B", "C"}));
    const std::string before = last.revision;
    (void)add("L", "[[B]] [[Wanted]]");
    EXPECT_EQ(put({"C", "B", "A"}), json({"C", "B", "A"}));
    EXPECT_NE(last.revision, before);
    EXPECT_EQ(ask("GET", at(note))["aliases"], json({"C", "B", "A"}));
    EXPECT_EQ(put({"b", "D", "C"}), json({"b", "D", "C"})) << "another spelling and a new one among them";
    EXPECT_EQ(store.wantedNotes(tree.id).size(), 1u) << "the link to B leads to the note all the time";
    EXPECT_EQ(put({"C", "c", "D", "n", "b"}), json({"C", "D", "b"})) << "one of the same twice, and the title";
    EXPECT_TRUE(store.addAlias(note.id, "E"));
    EXPECT_EQ(store.aliases(note.id), (Titles{"C", "D", "b", "E"}));
}

TEST_F(ApiTest, PropertiesStandInTheOrderOfTheRequest)
{
    const Note note = add("N");
    const auto put = [&](const std::string& properties) {
        (void)ask("PATCH", at(note), R"({"properties": )" + properties + "}", "*");
        EXPECT_EQ(last.status, 200);
        (void)ask("GET", at(note));
        return nlohmann::ordered_json::parse(last.body)["properties"].dump(); // the other json sorts them
    };
    EXPECT_EQ(put(R"({"zeta":"1","alpha":"2"})"), R"({"zeta":"1","alpha":"2"})");
    const std::string before = last.revision;
    EXPECT_EQ(put(R"({"alpha":"2","zeta":"1"})"), R"({"alpha":"2","zeta":"1"})");
    EXPECT_NE(last.revision, before);
    EXPECT_EQ(put(R"({"new":"3","zeta":"4","alpha":"2"})"), R"({"new":"3","zeta":"4","alpha":"2"})");
    EXPECT_EQ(put("{}"), "{}");
}
