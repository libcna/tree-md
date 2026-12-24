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
#include "core/Settings.hpp"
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
    EXPECT_EQ(answer->get_header_value("Access-Control-Allow-Origin"), "");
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
