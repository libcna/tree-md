#include <gtest/gtest.h>

#include <nlohmann/json.hpp>

#include "LocalServer.hpp"
#include "RemovedDirectory.hpp"
#include "treemd/core/ai/AiTalk.hpp"
#include "treemd/core/Sources.hpp"
#include "treemd/core/Tasks.hpp"
#include "treemd/core/utils/Utils.hpp"
#include "treemd/core/Vault.hpp"

using namespace treemd;
using json = nlohmann::ordered_json;

namespace
{
    std::string event(const json& data) { return "event: " + data["type"].get<std::string>() + "\ndata: " + data.dump() + "\n\n"; }
    std::string begin(const std::string& model = "claude-opus-5-6") { return event({{"type", "message_start"}, {"message", {{"model", model}, {"usage", {{"input_tokens", 10}, {"cache_read_input_tokens", 1000}}}}}}); }
    std::string end(const std::string& reason) { return event({{"type", "message_delta"}, {"delta", {{"stop_reason", reason}}}, {"usage", {{"output_tokens", 5}}}}) + event({{"type", "message_stop"}}); }
    std::string piece(int index, const json& delta) { return event({{"type", "content_block_delta"}, {"index", index}, {"delta", delta}}); }
    std::string part(int index, const json& block, const std::vector<json>& deltas = {})
    {
        std::string text = event({{"type", "content_block_start"}, {"index", index}, {"content_block", block}});
        for (const auto& delta : deltas)
            text += piece(index, delta);
        return text + event({{"type", "content_block_stop"}, {"index", index}});
    }
    std::string thought(int index, const std::string& signature) { return part(index, {{"type", "thinking"}, {"thinking", ""}, {"signature", ""}}, {{{"type", "signature_delta"}, {"signature", signature}}}); }
    std::string text(int index, const std::string& words) { return part(index, {{"type", "text"}, {"text", ""}}, {{{"type", "text_delta"}, {"text", words.substr(0, 2)}}, {{"type", "text_delta"}, {"text", words.substr(2)}}}); }
    std::string tool(int index, const std::string& id, const std::string& name, const std::string& input)
    {
        return part(index, {{"type", "tool_use"}, {"id", id}, {"name", name}, {"input", json::object()}}, {{{"type", "input_json_delta"}, {"partial_json", input.substr(0, input.size() / 2)}}, {{"type", "input_json_delta"}, {"partial_json", input.substr(input.size() / 2)}}});
    }
    core::ai::Result read(const std::string& events)
    {
        core::ai::EventReader reader(true);
        reader.feed(events);
        return reader.finish();
    }

    using treemd::core::Vault;
    using treemd::core::Store;
    using treemd::core::Id;
    using treemd::core::ai::Ask;
    using treemd::core::api::Request;


    class AiTalkTest : public ::testing::Test
    {
    protected:
        RemovedDirectory root{std::filesystem::temp_directory_path() / ("treemd-talk-" + treemd::core::utils::newUuid())};
        std::unique_ptr<Vault> vault = std::make_unique<Vault>(root / "vault");
        Store& store = vault->store();
        Id tree = store.createTree("Home").id, work = store.createTree("Work").id;
        Ask reads = [this](const treemd::core::api::Request& request) { return treemd::core::api::answer(*vault, request, treemd::core::api::Access::Read); };
        Ask writes = [this](const treemd::core::api::Request& request) { return treemd::core::api::answer(*vault, request, treemd::core::api::Access::Write); };
        int calls = 0;
        bool failed = false; ///< whether the last tool was refused

        Id add(const std::string& title, const std::string& content = {}, std::optional<Id> parent = {}, Id in = 0)
        {
            const Id id = store.createNote(in == 0 ? tree : in, parent, title).id;
            store.setContent(id, content);
            return id;
        }
        std::string uuid(Id id) { return store.info(id)->uuid; }
        /// Has "Claude" use a tool, and gives what it is told.
        std::string use(treemd::core::ai::Talk& talk, const std::string& name, const json& input)
        {
            treemd::core::ai::Result result;
            result.wantsTools = true;
            result.content = json::array({{{"type", "tool_use"}, {"id", "t" + std::to_string(++calls)}, {"name", name}, {"input", input}}}).dump();
            EXPECT_TRUE(talk.take(result)) << talk.error();
            const json last = json::parse(talk.request().messages).back();
            EXPECT_EQ(last["content"][0]["tool_use_id"], "t" + std::to_string(calls));
            failed = last["content"][0].value("is_error", false);
            return last["content"][0]["content"];
        }
        static bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }
        treemd::core::ai::Proposal& last(treemd::core::ai::Talk& talk) { return talk.proposals().back(); }
    };
    const std::atomic<bool> GO = false;
}

TEST(AiConversation, AnAnswerIsKeptAsItCame)
{
    const auto result = read(begin() + thought(0, "sig==") + text(1, "I look.") + tool(2, "a", "search_notes", R"({"query": "čaj", "b": 1, "a": [2]})") + tool(3, "b", "list_tasks", "") + end("tool_use"));
    EXPECT_EQ(result.error, "");
    EXPECT_TRUE(result.wantsTools);
    EXPECT_EQ(result.text, "I look.");
    EXPECT_EQ(result.content, R"([{"type":"thinking","thinking":"","signature":"sig=="},{"type":"text","text":"I look."},{"type":"tool_use","id":"a","name":"search_notes","input":{"query":"čaj","b":1,"a":[2]}},)"
                              R"({"type":"tool_use","id":"b","name":"list_tasks","input":{}}])");
    // Input that was cut off or is no object is not used.
    EXPECT_EQ(json::parse(read(begin() + tool(0, "a", "x", R"({"query": "ab)") + end("tool_use")).content)[0]["input"], (json{{"INVALID_JSON", R"({"query": "ab)"}}));
    EXPECT_NE(read(begin() + tool(0, "a", "x", "{}") + end("max_tokens")).error, "");
    EXPECT_NE(read(begin() + tool(0, "a", "x", "{}") + end("schema_enforcement_failed")).error, "");
    EXPECT_NE(read(begin() + text(0, "Hello") + end("refusal")).error, "");
    EXPECT_NE(read(begin() + text(0, "Hello")).error, "") << "it is not complete";
    // Another model has gone on: the thoughts and tools of the first one are left out, its text stays.
    const auto other = read(begin() + thought(0, "one") + text(1, "Half") + tool(2, "a", "x", "{}") + part(3, {{"type", "fallback"}, {"from", "a"}}) + thought(4, "two") + text(5, " and half") + end("end_turn"));
    EXPECT_EQ(other.content, R"([{"type":"text","text":"Half"},{"type":"fallback","from":"a"},{"type":"thinking","thinking":"","signature":"two"},{"type":"text","text":" and half"}])");
    EXPECT_FALSE(other.wantsTools);
}

TEST(AiConversation, WhatIsReadFromTheCacheHasThePriceOfTheModel)
{
    const auto cost = [](const std::string& model) { return treemd::core::ai::Usage{{{model, 0, 0, 0, 1'000'000}}}.cost().value(); };
    EXPECT_DOUBLE_EQ(cost("claude-opus-5-6"), 0.2);
    EXPECT_DOUBLE_EQ(cost("claude-sonnet-5-6"), 0.1);
    EXPECT_DOUBLE_EQ(cost("claude-fable-5-2"), 0.2);
    EXPECT_DOUBLE_EQ(cost("claude-opus-4-8"), 0.5);
}

TEST_F(AiTalkTest, AQuestionIsAnsweredFromTheNotes)
{
    const Id soup = add("Soup", "Water and salt.\nCook it.");
    const std::string OK = "HTTP/1.1 200 OK\r\ncontent-type: text/event-stream\r\nconnection: close\r\n\r\n";
    test::Server server({OK + begin() + thought(0, "s1") + tool(1, "a", "search_notes", R"({"query": "salt"})") + tool(2, "b", "read_note", json{{"note", uuid(soup)}}.dump()) + end("tool_use"),
                         OK + begin() + text(0, "Water and salt, see [[" + uuid(soup) + "|Soup]].") + end("end_turn"), OK + begin() + text(0, "Yes.") + end("end_turn")});
    treemd::core::ai::Talk talk(reads, {});
    const auto send = [&] {
        auto request = talk.request();
        request.apiKey = "sk-test";
        request.url = server.url();
        return talk.take(treemd::core::ai::run(request, {}, GO));
    };
    talk.question(" What is in the soup? ", uuid(soup));
    EXPECT_TRUE(send());
    EXPECT_EQ(talk.steps(), (std::vector<std::string>{"Searched for salt", "Read 'Soup'"}));
    EXPECT_FALSE(send());
    EXPECT_EQ(talk.error(), "");
    ASSERT_EQ(talk.entries().size(), 2u);
    EXPECT_EQ(talk.entries()[0].text, "What is in the soup?");
    EXPECT_EQ(talk.entries()[1].text, "Water and salt, see [[" + uuid(soup) + "|Soup]].");
    talk.question("Really?");
    EXPECT_FALSE(send());
    EXPECT_EQ(talk.usage().attempts.size(), 3u);

    std::vector<json> bodies;
    for (const auto& each : server.requests())
        bodies.push_back(json::parse(each.substr(each.find("\r\n\r\n") + 4)));
    ASSERT_EQ(bodies.size(), 3u);
    EXPECT_EQ(bodies[0]["cache_control"]["type"], "ephemeral");
    EXPECT_FALSE(bodies[0].contains("tool_choice"));
    const json& first = bodies[0]["messages"][0]["content"];
    EXPECT_TRUE(has(first[0]["text"], "'Soup' (id " + uuid(soup) + ")"));
    EXPECT_EQ(first[1]["text"], "What is in the soup?");
    const json& results = bodies[1]["messages"][2];
    EXPECT_EQ(results["role"], "user");
    ASSERT_EQ(results["content"].size(), 2u) << "one for each use, in one message";
    EXPECT_TRUE(has(results["content"][0]["content"], uuid(soup)));
    EXPECT_TRUE(has(results["content"][1]["content"], "1\tWater and salt.\n2\tCook it.\n"));
    // What was sent once stays exactly the same.
    for (std::size_t i = 1; i < bodies.size(); ++i)
    {
        EXPECT_EQ(bodies[i]["tools"].dump(), bodies[0]["tools"].dump());
        EXPECT_EQ(bodies[i]["system"], bodies[0]["system"]);
        for (std::size_t j = 0; j < bodies[i - 1]["messages"].size(); ++j)
            EXPECT_EQ(bodies[i]["messages"][j].dump(), bodies[i - 1]["messages"][j].dump());
    }
}

TEST_F(AiTalkTest, TheToolsOnlyReadWhatTheyMay)
{
    const Id garden = add("Garden", "tomatoes and secret beans");
    const Id bed = add("Bed", "x", garden);
    const Id hidden = add("Diary", "tomatoes are my secret");
    const Id office = add("Office", "tomatoes in the office", {}, work);
    store.choosePassword("password");
    store.encrypt({hidden});
    ASSERT_TRUE(store.isUnlocked());
    treemd::core::ai::Talk talk(reads, {});
    talk.question("?");

    const std::string found = use(talk, "search_notes", {{"query", "tomatoes"}});
    EXPECT_TRUE(has(found, uuid(garden)) && has(found, uuid(office)));
    EXPECT_FALSE(has(found, "my secret")) << "also while the notes are unlocked";
    const std::string refused = use(talk, "read_note", {{"note", uuid(hidden)}});
    EXPECT_TRUE(failed);
    EXPECT_TRUE(has(refused, "encrypted") && !has(refused, "my secret"));
    EXPECT_TRUE(has(use(talk, "find_notes", {{"title", "gard"}}), "Garden"));
    EXPECT_TRUE(has(use(talk, "list_notes", json::object()), "Work"));
    EXPECT_EQ(use(talk, "list_notes", {{"note", uuid(garden)}}), "- Bed (" + uuid(bed) + ")\n");
    EXPECT_TRUE(has(use(talk, "list_notes", {{"tree", store.tree(tree)->uuid}}), "- Garden (" + uuid(garden) + ")\n  - Bed (" + uuid(bed) + ")\n"));
    // Also if the parent was made after the child.
    const Id shed = add("Shed");
    store.moveNote(garden, tree, shed, 0);
    EXPECT_TRUE(has(use(talk, "list_notes", {{"tree", store.tree(tree)->uuid}}), "- Shed (" + uuid(shed) + ")\n  - Garden (" + uuid(garden) + ")\n    - Bed (" + uuid(bed) + ")\n"));
    EXPECT_EQ(use(talk, "list_tasks", json::object()), "There are no open tasks.");
    treemd::core::Task task;
    task.title = "Water it";
    task.noteId = garden;
    task.treeId = tree;
    treemd::core::Tasks(store).save(task);
    EXPECT_TRUE(has(use(talk, "list_tasks", json::object()), "Water it"));

    // What makes no sense is told, and nothing else happens.
    for (const auto& [name, input] : std::vector<std::pair<std::string, json>>{{"search_notes", json::object()}, {"search_notes", {{"query", 5}}}, {"search_notes", {{"INVALID_JSON", "{"}}}, {"read_note", {{"note", "x"}}},
             {"read_note", {{"note", treemd::core::utils::newUuid()}}}, {"read_note", {{"note", uuid(garden)}, {"first_line", 0}}}, {"delete_note", {{"note", uuid(garden)}}}})
    {
        use(talk, name, input);
        EXPECT_TRUE(failed) << name << " " << input.dump();
    }
    EXPECT_TRUE(talk.proposals().empty());

    // Of one tree only.
    treemd::core::ai::Talk home(reads, store.tree(tree)->uuid);
    home.question("?", uuid(office));
    EXPECT_FALSE(has(home.request().messages, "Office")) << "not even which note is open";
    EXPECT_FALSE(has(use(home, "search_notes", {{"query", "tomatoes"}}), "ffice"));
    EXPECT_FALSE(has(use(home, "find_notes", json::object()), "ffice"));
    EXPECT_FALSE(has(use(home, "list_notes", json::object()), "Work"));
    use(home, "read_note", {{"note", uuid(office)}});
    EXPECT_TRUE(failed);
    use(home, "list_notes", {{"tree", store.tree(work)->uuid}});
    EXPECT_TRUE(failed);

    // A long text comes in parts.
    std::string lines;
    for (int i = 1; i <= 1500; ++i)
        lines += "line " + std::to_string(i) + "\n";
    const Id longNote = add("Long", lines);
    EXPECT_TRUE(has(use(talk, "read_note", {{"note", uuid(longNote)}}), "1000\tline 1000\n(There are 1501 lines. Read on with first_line 1001.)"));
    EXPECT_TRUE(has(use(talk, "read_note", {{"note", uuid(longNote)}, {"first_line", 1001}}), "1500\tline 1500\n"));
}

TEST_F(AiTalkTest, AQuestionThatFailedCanBeAskedAgain)
{
    treemd::core::ai::Talk talk(reads, {});
    talk.question("One?");
    treemd::core::ai::Result broken;
    broken.error = "No connection.";
    EXPECT_FALSE(talk.take(broken));
    EXPECT_EQ(talk.error(), "No connection.");
    const std::string before = talk.request().messages;
    EXPECT_TRUE(talk.again());
    EXPECT_EQ(talk.error(), "");
    EXPECT_EQ(talk.request().messages, before);
    EXPECT_FALSE(talk.again()) << "there is no error now";
    treemd::core::ai::Result nothing;
    nothing.content = "[]";
    EXPECT_FALSE(talk.take(nothing));
    talk.question("Two?");
    EXPECT_EQ(talk.error(), "");
    EXPECT_EQ(json::parse(talk.request().messages).size(), 1u) << "two messages of the user cannot follow each other";
    // It does not go on for ever, and each use of a tool has its answer also then.
    treemd::core::ai::Result wish;
    wish.wantsTools = true;
    wish.content = R"([{"type":"tool_use","id":"a","name":"list_tasks","input":{}}])";
    int turns = 1;
    while (talk.take(wish))
        ++turns;
    EXPECT_EQ(turns, treemd::core::ai::Talk::MOST_STEPS);
    EXPECT_NE(talk.error(), "");
    EXPECT_EQ(json::parse(talk.request().messages).back()["content"][0]["type"], "tool_result");
    talk.question("go on");
    EXPECT_TRUE(talk.take(wish));
}

TEST_F(AiTalkTest, ProposalsChangeNothingBeforeTheUserAgrees)
{
    const Id garden = add("Garden", "Tomatoes need water.\nBeans, too.\n");
    store.addTag(garden, "plants");
    store.addTag(garden, "old");
    const Id a = add("A", "[[Garden]]");
    treemd::core::ai::Talk talk(reads, {});
    talk.question("?");

    use(talk, "propose_tags", {{"note", uuid(garden)}, {"add", {"#food", "Plants"}}, {"remove", {"OLD", "none"}}, {"reason", "Because."}});
    ASSERT_FALSE(failed);
    EXPECT_EQ(last(talk).summary(), "Add the tag 'food' to 'Garden', remove 'OLD'");
    EXPECT_EQ(store.tags(garden), (std::vector<std::string>{"old", "plants"}));
    EXPECT_NE(treemd::core::ai::apply(last(talk), reads), "") << "not with the way that only reads";
    EXPECT_EQ(treemd::core::ai::apply(last(talk), writes), "");
    EXPECT_EQ(store.tags(garden), (std::vector<std::string>{"food", "plants"}));
    EXPECT_EQ(treemd::core::ai::takeBack(last(talk), writes), "");
    EXPECT_EQ(store.tags(garden), (std::vector<std::string>{"old", "plants"}));

    use(talk, "propose_title", {{"note", uuid(garden)}, {"title", "Vegetables"}, {"reason", "Better."}});
    EXPECT_EQ(treemd::core::ai::apply(last(talk), writes), "");
    EXPECT_EQ(store.note(a)->content, "[[Vegetables]]");
    EXPECT_EQ(treemd::core::ai::takeBack(last(talk), writes), "");
    EXPECT_EQ(store.note(a)->content, "[[Garden]]");

    const json change{{"note", uuid(garden)}, {"changes", {{{"old_text", "Tomatoes"}, {"new_text", "[[Tomatoes]]"}}, {{"old_text", "\nBeans, too."}, {"new_text", ""}}}}, {"reason", "A link."}};
    use(talk, "propose_text", change);
    EXPECT_TRUE(failed) << "it has not read the note";
    use(talk, "read_note", {{"note", uuid(garden)}});
    use(talk, "propose_text", change);
    ASSERT_FALSE(failed);
    treemd::core::ai::Proposal& text = last(talk);
    std::string problem;
    EXPECT_EQ(treemd::core::ai::textsOf(text, reads, problem)->second, "[[Tomatoes]] need water.\n");
    // The note may change meanwhile, as long as the passages are there.
    store.setContent(garden, "First.\nTomatoes need water.\nBeans, too.\n");
    EXPECT_EQ(treemd::core::ai::apply(text, writes), "");
    EXPECT_EQ(store.note(garden)->content, "First.\n[[Tomatoes]] need water.\n");
    EXPECT_FALSE(store.versions(garden).empty());
    store.setContent(garden, "Other.");
    EXPECT_NE(treemd::core::ai::takeBack(text, writes), "") << "what was written since is not lost";
    EXPECT_EQ(store.note(garden)->content, "Other.");
    text.state = treemd::core::ai::Proposal::State::Open;
    EXPECT_NE(treemd::core::ai::apply(text, writes), "");
    EXPECT_FALSE(treemd::core::ai::textsOf(text, reads, problem));

    use(talk, "propose_note", {{"title", "Overview"}, {"content", "- [[A]]"}, {"below", uuid(garden)}, {"reason", "To find it."}});
    ASSERT_FALSE(failed);
    EXPECT_EQ(store.children(tree, garden).size(), 0u);
    EXPECT_EQ(treemd::core::ai::apply(last(talk), writes), "");
    ASSERT_EQ(store.children(tree, garden).size(), 1u);
    EXPECT_EQ(treemd::core::ai::takeBack(last(talk), writes), "");
    EXPECT_EQ(store.children(tree, garden).size(), 0u);

    // Changes that cannot be, or that nobody can want.
    const Id locked = add("Locked", "text");
    store.setProtected(locked, true, false);
    use(talk, "read_note", {{"note", uuid(locked)}});
    use(talk, "read_note", {{"note", uuid(garden)}});
    const std::size_t count = talk.proposals().size();
    const auto textChange = [&](const std::string& before, const std::string& after) { return json{{"note", uuid(garden)}, {"changes", {{{"old_text", before}, {"new_text", after}}}}, {"reason", "x"}}; };
    for (const auto& [name, input] : std::vector<std::pair<std::string, json>>{{"propose_title", {{"note", uuid(locked)}, {"title", "x"}, {"reason", "y"}}}, {"propose_title", {{"note", uuid(garden)}, {"title", "Garden"}, {"reason", "y"}}},
             {"propose_tags", {{"note", uuid(garden)}, {"add", {"old"}}, {"reason", "y"}}}, {"propose_text", textChange("missing", "x")}, {"propose_text", textChange("", "x")}, {"propose_text", textChange("Other.", "Other.")},
             {"propose_text", textChange("Other.", "![](https://example.org/x.png?q=secret)")}, {"propose_text", textChange("Other.", "[![a][b]](c)\n\n[b]: http://example.org/y")}})
    {
        use(talk, name, input);
        EXPECT_TRUE(failed) << name << " " << input.dump();
    }
    EXPECT_EQ(talk.proposals().size(), count);
}

TEST_F(AiTalkTest, PropertiesAreProposed)
{
    const Id book = add("Book", "text");
    store.setProperty(book, "Status", "reading");
    store.setProperty(book, "author", "A");
    store.setProperty(book, "shelf", "3");
    treemd::core::ai::Talk talk(reads, {});
    talk.question("?");
    const auto now = [&] {
        std::string all;
        for (const auto& each : store.properties(book))
            all += each.key + "=" + each.value + ";";
        return all;
    };
    const std::string before = now();
    use(talk, "propose_properties", {{"note", uuid(book)}, {"set", {{{"key", "status"}, {"value", "read"}}, {{"key", "author"}, {"value", "A"}}, {{"key", "year"}, {"value", "2013"}}}}, {"remove", {"Shelf", "none"}}, {"reason", "r"}});
    ASSERT_FALSE(failed);
    EXPECT_EQ(last(talk).summary(), "Set 'status: read' and 'year: 2013' in 'Book', remove 'Shelf'");
    EXPECT_EQ(now(), before);
    EXPECT_EQ(treemd::core::ai::apply(last(talk), writes), "");
    EXPECT_EQ(now(), "Status=read;author=A;year=2013;");
    EXPECT_EQ(treemd::core::ai::takeBack(last(talk), writes), "");
    EXPECT_EQ(now(), before);
    EXPECT_EQ(treemd::core::ai::apply(last(talk), writes), "");
    store.setProperty(book, "year", "2014");
    EXPECT_NE(treemd::core::ai::takeBack(last(talk), writes), "") << "what was written since is not lost";

    for (const json& wrong : std::vector<json>{{{"note", uuid(book)}, {"reason", "r"}}, {{"note", uuid(book)}, {"set", {{{"key", "year"}, {"value", "2014"}}}}, {"reason", "r"}}, {{"note", uuid(book)}, {"set", {{{"key", "year"}}}}, {"reason", "r"}},
             {{"note", uuid(book)}, {"set", {{{"key", "x"}, {"value", "1"}}, {{"key", "X"}, {"value", "2"}}}}, {"reason", "r"}}, {{"note", uuid(book)}, {"set", {{{"key", "x"}, {"value", "1"}}}}, {"remove", {"x"}}, {"reason", "r"}}})
    {
        use(talk, "propose_properties", wrong);
        EXPECT_TRUE(failed) << wrong.dump();
    }
}

TEST_F(AiTalkTest, MovingANoteIsProposed)
{
    const Id first = add("First"), garden = add("Garden"), tomato = add("Tomato", "red", garden), seed = add("Seed", "", tomato), last_ = add("Last");
    treemd::core::ai::Talk talk(reads, {});
    talk.question("?");
    use(talk, "propose_move", {{"note", uuid(garden)}, {"below", uuid(last_)}, {"reason", "r"}});
    ASSERT_FALSE(failed);
    EXPECT_EQ(last(talk).summary(), "Move 'Garden' below 'Last'");
    EXPECT_EQ(last(talk).remark, "The 2 notes below it go with it.");
    EXPECT_FALSE(store.info(garden)->parentId);
    EXPECT_EQ(treemd::core::ai::apply(last(talk), writes), "");
    EXPECT_EQ(store.info(garden)->parentId, last_);
    EXPECT_EQ(store.info(seed)->parentId, tomato);
    EXPECT_NE(treemd::core::ai::apply(last(talk), writes), "") << "it is there already";
    EXPECT_EQ(treemd::core::ai::takeBack(last(talk), writes), "");
    const auto roots = store.children(tree, std::nullopt);
    ASSERT_EQ(roots.size(), 3u);
    EXPECT_EQ(roots[1].id, garden) << "between those between which it was";

    use(talk, "propose_move", {{"note", uuid(tomato)}, {"tree", store.tree(work)->uuid}, {"reason", "r"}});
    ASSERT_FALSE(failed);
    EXPECT_EQ(last(talk).summary(), "Move 'Tomato' to the top of the tree 'Work'");
    EXPECT_EQ(treemd::core::ai::apply(last(talk), writes), "");
    EXPECT_EQ(store.info(seed)->treeId, work);
    store.moveNote(tomato, tree, first);
    EXPECT_NE(treemd::core::ai::takeBack(last(talk), writes), "") << "the user has moved it since";
    EXPECT_EQ(store.info(tomato)->parentId, first);

    // Another place among those beside it.
    use(talk, "propose_move", {{"note", uuid(last_)}, {"tree", store.tree(tree)->uuid}, {"position", 1}, {"reason", "r"}});
    ASSERT_FALSE(failed);
    EXPECT_EQ(last(talk).summary(), "Move 'Last' to the top of the tree 'Home', as number 1");
    EXPECT_EQ(treemd::core::ai::apply(last(talk), writes), "");
    EXPECT_EQ(store.children(tree, std::nullopt).front().id, last_);
    EXPECT_EQ(treemd::core::ai::takeBack(last(talk), writes), "");
    EXPECT_EQ(store.children(tree, std::nullopt).back().id, last_);
    use(talk, "propose_move", {{"note", uuid(last_)}, {"tree", store.tree(tree)->uuid}, {"position", 99}, {"reason", "r"}});
    EXPECT_TRUE(failed) << "it is the last one already";

    const Id locked = add("Locked");
    store.setProtected(locked, true, false);
    for (const json& wrong : std::vector<json>{{{"note", uuid(first)}, {"reason", "r"}}, {{"note", uuid(first)}, {"below", uuid(garden)}, {"tree", store.tree(work)->uuid}, {"reason", "r"}}, {{"note", uuid(first)}, {"below", uuid(first)}, {"reason", "r"}},
             {{"note", uuid(first)}, {"below", uuid(seed)}, {"reason", "r"}}, {{"note", uuid(first)}, {"tree", store.tree(tree)->uuid}, {"reason", "r"}}, {{"note", uuid(locked)}, {"below", uuid(first)}, {"reason", "r"}},
             {{"note", uuid(first)}, {"below", uuid(locked)}, {"reason", "r"}}, {{"note", uuid(first)}, {"tree", treemd::core::utils::newUuid()}, {"reason", "r"}}})
    {
        use(talk, "propose_move", wrong);
        EXPECT_TRUE(failed) << wrong.dump();
    }
    // Who may see one tree only does not move anything into another.
    treemd::core::ai::Talk narrow(reads, store.tree(tree)->uuid);
    narrow.question("?");
    use(narrow, "propose_move", {{"note", uuid(first)}, {"tree", store.tree(work)->uuid}, {"reason", "r"}});
    EXPECT_TRUE(failed);
    use(narrow, "propose_move", {{"note", uuid(first)}, {"below", uuid(add("There", "", {}, work))}, {"reason", "r"}});
    EXPECT_TRUE(failed);
}

TEST_F(AiTalkTest, ThrowingANoteAwayIsProposed)
{
    const Id old = add("Old", "nothing new\n"), part = add("Part", "", old), from = add("From", "[[Old]]");
    treemd::core::ai::Talk talk(reads, {});
    talk.question("?");
    const json wish{{"note", uuid(old)}, {"reason", "r"}};
    use(talk, "propose_trash", wish);
    EXPECT_TRUE(failed) << "it has not read the note";
    use(talk, "read_note", {{"note", uuid(old)}});
    use(talk, "propose_trash", wish);
    ASSERT_FALSE(failed);
    EXPECT_EQ(last(talk).summary(), "Put 'Old' and the note below it into the trash");
    EXPECT_EQ(last(talk).remark, "It is linked in 'From'.");
    std::string problem;
    EXPECT_EQ(treemd::core::ai::textsOf(last(talk), reads, problem), std::pair(std::string("nothing new\n"), std::string()));
    EXPECT_FALSE(store.info(old)->deleted);
    EXPECT_NE(treemd::core::ai::apply(last(talk), reads), "");
    EXPECT_EQ(treemd::core::ai::apply(last(talk), writes), "");
    EXPECT_TRUE(store.info(old)->deleted);
    EXPECT_TRUE(store.info(part)->deleted);
    EXPECT_EQ(treemd::core::ai::takeBack(last(talk), writes), "");
    EXPECT_FALSE(store.info(part)->deleted);
    EXPECT_EQ(store.info(part)->parentId, old);
    EXPECT_NE(treemd::core::ai::takeBack(last(talk), writes), "") << "it is not in the trash";

    // What Claude has not known goes nowhere.
    const Id later = add("Later", "", old);
    EXPECT_NE(treemd::core::ai::apply(last(talk), writes), "");
    store.trashNote(later);
    store.setContent(old, "an idea");
    EXPECT_NE(treemd::core::ai::apply(last(talk), writes), "");
    EXPECT_FALSE(store.info(old)->deleted);
    store.setProtected(part, true, false);
    use(talk, "read_note", {{"note", uuid(old)}});
    use(talk, "propose_trash", wish);
    EXPECT_TRUE(failed) << "a protected note is below it";
    use(talk, "read_note", {{"note", uuid(part)}});
    use(talk, "propose_trash", {{"note", uuid(part)}, {"reason", "r"}});
    EXPECT_TRUE(failed);
    EXPECT_EQ(store.note(from)->content, "[[Old]]");
}

TEST_F(AiTalkTest, WhatThereIsCanBeLookedOver)
{
    const Id garden = add("Garden", "[[Nowhere]]"), alone = add("Alone", "one\ntwo"), office = add("Office", "[[Missing]]", {}, work);
    store.addTag(garden, "plants");
    store.addTag(alone, "plants");
    store.addTag(office, "money");
    store.setProperty(garden, "status", "open");
    store.setProperty(alone, "Status", "done");
    store.setProperty(office, "salary", "1");
    treemd::core::Tasks tasks(store);
    treemd::core::Task task;
    task.title = "Dig";
    task.treeId = tree;
    task.noteId = garden;
    (void)tasks.complete(tasks.save(task), treemd::core::today());
    (void)tasks.remind(garden, 3, "look", treemd::core::utils::nowMillis());

    treemd::core::ai::Talk talk(reads, {}), home(reads, store.tree(tree)->uuid);
    talk.question("?");
    home.question("?");
    EXPECT_EQ(use(talk, "list_tags", json::object()), R"([{"name":"money","notes":1},{"name":"plants","notes":2}])");
    EXPECT_EQ(use(home, "list_tags", json::object()), R"([{"name":"plants","notes":2}])");
    EXPECT_TRUE(has(use(talk, "list_properties", json::object()), "salary"));
    const json properties = json::parse(use(home, "list_properties", json::object()));
    ASSERT_EQ(properties.size(), 1u) << "capital letters make no difference";
    EXPECT_EQ(properties[0]["notes"], 2);
    EXPECT_EQ(properties[0]["values"].size(), 2u);
    EXPECT_TRUE(has(use(home, "list_reminders", json::object()), "look"));
    EXPECT_EQ(use(home, "list_tasks", json::object()), "There are no open tasks.");
    EXPECT_TRUE(has(use(home, "list_tasks", {{"done", true}, {"note", uuid(garden)}}), "Dig"));
    EXPECT_EQ(use(home, "list_tasks", {{"done", true}, {"note", uuid(alone)}}), "There are no tasks.");
    const std::string links = use(home, "check_links", json::object());
    EXPECT_TRUE(has(links, "Nowhere") && has(links, uuid(alone)));
    EXPECT_FALSE(has(links, "Missing"));
    EXPECT_TRUE(has(use(talk, "check_links", json::object()), "Missing"));

    const std::string several = use(home, "read_notes", {{"notes", {uuid(garden), uuid(office), uuid(alone)}}});
    EXPECT_FALSE(failed);
    EXPECT_TRUE(has(several, "1\t[[Nowhere]]") && has(several, "2\ttwo") && has(several, "not opened to you"));
    EXPECT_FALSE(has(several, "Missing"));
    use(home, "propose_text", {{"note", uuid(alone)}, {"changes", {{{"old_text", "two"}, {"new_text", "2"}}}}, {"reason", "r"}});
    EXPECT_FALSE(failed) << "it counts as read";
}

TEST_F(AiTalkTest, ClaudeIsToldWhatTheUserHasDecided)
{
    const Id a = add("A"), b = add("B");
    treemd::core::ai::Talk talk(reads, {});
    const auto lastWords = [&] { return json::parse(talk.request().messages).back()["content"].dump(); };
    const auto finish = [&] {
        treemd::core::ai::Result result;
        result.text = "Done.";
        result.content = R"([{"type":"text","text":"Done."}])";
        EXPECT_FALSE(talk.take(result));
    };
    talk.question("?");
    use(talk, "propose_title", {{"note", uuid(a)}, {"title", "X"}, {"reason", "r"}});
    use(talk, "propose_title", {{"note", uuid(b)}, {"title", "Y"}, {"reason", "r"}});
    use(talk, "propose_tags", {{"note", uuid(b)}, {"add", {"t"}}, {"reason", "r"}});
    finish();
    EXPECT_EQ(treemd::core::ai::apply(talk.proposals()[0], writes), "");
    talk.proposals()[1].state = treemd::core::ai::Proposal::State::Refused;
    talk.question("And now?");
    EXPECT_TRUE(has(lastWords(), "Proposal 1 (Rename 'A' to 'X'): applied.") && has(lastWords(), "Proposal 2 (Rename 'B' to 'Y'): refused.")) << lastWords();
    EXPECT_FALSE(has(lastWords(), "Proposal 3"));
    finish();
    talk.question("More?");
    EXPECT_FALSE(has(lastWords(), "decided")) << "it is told once";
    finish();
    EXPECT_EQ(treemd::core::ai::takeBack(talk.proposals()[0], writes), "");
    talk.question("So?");
    EXPECT_TRUE(has(lastWords(), "Proposal 1 (Rename 'A' to 'X'): applied, but taken back again."));
}

TEST_F(AiTalkTest, AliasesAreRemovedWhenTheUserAgrees)
{
    const Id soup = add("Soup", "Water."), locked = add("Locked", "x");
    for (const char* name : {"Broth", "Bouillon", "Stew"})
        store.addAlias(soup, name);
    store.addAlias(locked, "Shut");
    store.setProtected(locked, true, false);
    add("From", "[[bouillon#Salt|x]]");
    add("Other", "[[Soup]] and `[[Bouillon]]`");
    treemd::core::ai::Talk talk(reads, {});
    talk.question("?");
    use(talk, "propose_aliases", {{"note", uuid(soup)}, {"remove", {"Sauce"}}, {"reason", "r"}});
    EXPECT_TRUE(failed);
    use(talk, "propose_aliases", {{"note", uuid(locked)}, {"remove", {"Shut"}}, {"reason", "r"}});
    EXPECT_TRUE(failed);
    use(talk, "propose_aliases", {{"note", uuid(soup)}, {"remove", {"BOUILLON", "Sauce"}}, {"reason", "Nobody says so."}});
    ASSERT_FALSE(failed);
    treemd::core::ai::Proposal& proposal = last(talk);
    EXPECT_EQ(proposal.summary(), "Remove the alias 'Bouillon' from 'Soup'");
    EXPECT_EQ(proposal.remark, "Links by this name will not lead to it any more; they are in 'From'.");
    EXPECT_FALSE(proposal.hasText());
    EXPECT_EQ(store.aliases(soup).size(), 3u) << "nothing happens before the user agrees";

    ASSERT_EQ(treemd::core::ai::apply(proposal, writes), "");
    EXPECT_EQ(store.aliases(soup), (std::vector<std::string>{"Broth", "Stew"}));
    ASSERT_EQ(treemd::core::ai::takeBack(proposal, writes), "");
    EXPECT_EQ(store.aliases(soup), (std::vector<std::string>{"Broth", "Bouillon", "Stew"})) << "in the same order";
    store.removeAlias(soup, "Bouillon");
    EXPECT_NE(treemd::core::ai::apply(proposal, writes), "");
}

TEST_F(AiTalkTest, NotesAreMerged)
{
    const Id soup = add("Soup", "Water.\n"), other = add("Broth", "# Broth\n\nSalt.\n"), child = add("Child", "c", other), second = add("Second child", "", other), third = add("Stew", "");
    add("From", "[[Broth]] [[" + uuid(other) + "]]");
    store.addTag(soup, "food");
    store.addTag(other, "Food");
    store.addTag(other, "hot");
    store.addAlias(other, "Bouillon");
    store.setProperty(soup, "status", "good");
    store.setProperty(other, "Status", "bad");
    store.setProperty(other, "time", "20");
    treemd::core::Sources sources(store);
    treemd::core::Source book;
    book.title = "Cookbook";
    treemd::core::Citation citation;
    citation.source.id = sources.save(book);
    citation.noteId = other;
    citation.page = "7";
    (void)sources.cite(citation);

    treemd::core::ai::Talk talk(reads, {});
    talk.question("?");
    const json wish{{"notes", {uuid(soup), uuid(other), uuid(third)}}, {"reason", "The same."}};
    use(talk, "propose_merge", wish);
    EXPECT_TRUE(failed) << "it has not read them";
    use(talk, "read_notes", {{"notes", {uuid(soup), uuid(other), uuid(third)}}});
    use(talk, "propose_merge", wish);
    ASSERT_FALSE(failed);
    treemd::core::ai::Proposal& merge = last(talk);
    EXPECT_EQ(merge.summary(), "Merge 'Broth' and 'Stew' into 'Soup'");
    EXPECT_TRUE(has(merge.remark, "Links by the identifier do not follow; they are in 'From'.")) << merge.remark;
    std::string problem;
    const std::string merged = "Water.\n\n## Broth\n\nSalt.\n";
    EXPECT_EQ(treemd::core::ai::textsOf(merge, reads, problem), std::pair(std::string("Water.\n"), merged));
    EXPECT_NE(treemd::core::ai::apply(merge, reads), "");
    EXPECT_EQ(store.note(soup)->content, "Water.\n");

    ASSERT_EQ(treemd::core::ai::apply(merge, writes), "");
    EXPECT_EQ(store.note(soup)->content, merged);
    EXPECT_TRUE(store.info(other)->deleted && store.info(third)->deleted);
    EXPECT_EQ(store.tags(soup), (std::vector<std::string>{"food", "hot"}));
    EXPECT_EQ(store.aliases(soup), (std::vector<std::string>{"Broth", "Bouillon", "Stew"}));
    EXPECT_EQ(store.properties(soup).size(), 2u);
    ASSERT_EQ(sources.of(soup).size(), 1u);
    EXPECT_EQ(sources.of(soup)[0].page, "7");
    EXPECT_EQ(store.info(child)->parentId, soup);
    EXPECT_FALSE(store.info(child)->deleted);
    ASSERT_EQ(store.resolveLink("Broth").size(), 1u);
    EXPECT_EQ(store.resolveLink("Broth")[0].id, soup) << "links by the name lead there";

    // What the user has written since is not lost.
    store.moveNote(child, tree, std::nullopt);
    EXPECT_NE(treemd::core::ai::takeBack(merge, writes), "");
    store.moveNote(child, tree, soup, 0);
    store.setContent(soup, "new");
    EXPECT_NE(treemd::core::ai::takeBack(merge, writes), "");
    EXPECT_TRUE(store.info(other)->deleted) << "all of it or nothing";
    store.setContent(soup, merged);
    ASSERT_EQ(treemd::core::ai::takeBack(merge, writes), "");
    EXPECT_EQ(store.note(soup)->content, "Water.\n");
    EXPECT_FALSE(store.info(other)->deleted || store.info(third)->deleted);
    EXPECT_EQ(store.tags(soup), (std::vector<std::string>{"food"}));
    EXPECT_TRUE(store.aliases(soup).empty() && sources.of(soup).empty());
    EXPECT_EQ(sources.of(other).size(), 1u);
    const auto children = store.children(tree, other);
    ASSERT_EQ(children.size(), 2u);
    EXPECT_TRUE(children[0].id == child && children[1].id == second);
    ASSERT_EQ(store.resolveLink("Broth").size(), 1u);
    EXPECT_EQ(store.resolveLink("Broth")[0].id, other);

    // With a text and a title of its own, and only of what Claude has seen.
    use(talk, "propose_merge", {{"notes", {uuid(soup), uuid(other)}}, {"title", "Soups"}, {"content", "All of it."}, {"reason", "r"}});
    ASSERT_FALSE(failed);
    store.setContent(other, "Changed.");
    EXPECT_NE(treemd::core::ai::apply(last(talk), writes), "");
    EXPECT_FALSE(store.info(other)->deleted);
    store.setContent(other, "# Broth\n\nSalt.\n");
    EXPECT_EQ(treemd::core::ai::apply(last(talk), writes), "");
    EXPECT_EQ(store.info(soup)->title, "Soups");
    EXPECT_EQ(store.note(soup)->content, "All of it.\n");
    EXPECT_EQ(treemd::core::ai::takeBack(last(talk), writes), "");
    EXPECT_EQ(store.info(soup)->title, "Soup");

    // What cannot go over is not lost.
    treemd::core::Tasks(store).remind(third, 2, "", treemd::core::utils::nowMillis());
    store.setProtected(second, true, false);
    for (const json& wrong : std::vector<json>{{{"notes", {uuid(soup)}}, {"reason", "r"}}, {{"notes", {uuid(soup), uuid(soup)}}, {"reason", "r"}}, {{"notes", {uuid(soup), uuid(third)}}, {"reason", "r"}}, {{"notes", {uuid(soup), uuid(other)}}, {"reason", "r"}},
             {{"notes", {uuid(child), uuid(other)}}, {"reason", "r"}}, {{"notes", {uuid(other), uuid(soup)}}, {"content", "![](https://example.org/x.png)"}, {"reason", "r"}}})
    {
        use(talk, "read_notes", {{"notes", wrong["notes"]}});
        use(talk, "propose_merge", wrong);
        EXPECT_TRUE(failed) << wrong.dump();
    }
}

TEST_F(AiTalkTest, NothingMoreIsDoneThanWasAgreedTo)
{
    const Id old = add("Old", "x"), one = add("One", "", old), soup = add("Soup", "a"), broth = add("Broth", "b"), child = add("Child", "", broth);
    treemd::core::Tasks tasks(store);
    tasks.remind(one, 2, "", treemd::core::utils::nowMillis());
    treemd::core::ai::Talk talk(reads, {});
    talk.question("?");
    use(talk, "read_notes", {{"notes", {uuid(old), uuid(soup), uuid(broth)}}});

    // As many notes as before, but another one. And what else goes with them.
    use(talk, "propose_trash", {{"note", uuid(old)}, {"reason", "r"}});
    ASSERT_FALSE(failed);
    treemd::core::ai::Proposal trash = last(talk);
    EXPECT_EQ(trash.remark, "1 reminder is silent as long as it is in the trash.");
    const auto isRefused = [&](treemd::core::ai::Proposal& proposal, Id note) {
        EXPECT_NE(treemd::core::ai::apply(proposal, writes), "");
        EXPECT_FALSE(store.info(note)->deleted);
    };
    store.moveNote(one, tree, std::nullopt);
    const Id other = add("Other", "", old);
    isRefused(trash, old);
    store.moveNote(other, tree, std::nullopt);
    store.moveNote(one, tree, old);
    const Id reminder = tasks.remind(old, 3, "", treemd::core::utils::nowMillis());
    isRefused(trash, old);
    tasks.removeReminder(reminder);
    const auto file = vault->attachData(old, "a.txt", "a");
    isRefused(trash, old);
    vault->removeAttachment(file.id);
    const auto deeper = vault->attachData(one, "a.txt", "a");
    isRefused(trash, old); // a file of a note below it
    use(talk, "propose_trash", {{"note", uuid(old)}, {"reason", "r"}});
    EXPECT_EQ(last(talk).remark, "1 attachment goes with it. 1 reminder is silent as long as it is in the trash.");
    vault->removeAttachment(deeper.id);
    EXPECT_EQ(treemd::core::ai::apply(trash, writes), "") << "it is as it was";
    EXPECT_TRUE(store.info(one)->deleted);

    use(talk, "propose_merge", {{"notes", {uuid(soup), uuid(broth)}}, {"reason", "r"}});
    ASSERT_FALSE(failed);
    treemd::core::ai::Proposal merge = last(talk);
    EXPECT_TRUE(has(merge.remark, "The note below comes along.")) << merge.remark;
    const Id late = add("Late", "", broth);
    isRefused(merge, broth);
    EXPECT_EQ(store.info(late)->parentId, broth);
    store.moveNote(late, tree, child);
    isRefused(merge, broth); // far below it
    EXPECT_EQ(store.info(child)->parentId, broth);
    store.moveNote(late, tree, std::nullopt);
    const Id second = tasks.remind(broth, 2, "", treemd::core::utils::nowMillis());
    isRefused(merge, broth);
    EXPECT_EQ(tasks.reminders().size(), 1u);
    tasks.removeReminder(second);
    const auto paper = vault->attachData(broth, "a.txt", "a");
    isRefused(merge, broth);
    vault->removeAttachment(paper.id);
    EXPECT_EQ(treemd::core::ai::apply(merge, writes), "");
    EXPECT_EQ(store.info(child)->parentId, soup);

    // Taking it back moves nothing either that has come there since.
    const Id beside = add("Beside", "", soup);
    store.moveNote(late, tree, child);
    EXPECT_TRUE(has(treemd::core::ai::takeBack(merge, writes), "'Late' was put there since"));
    EXPECT_TRUE(store.info(broth)->deleted);
    EXPECT_EQ(store.info(late)->parentId, child);
    EXPECT_EQ(store.info(child)->parentId, soup);
    store.moveNote(late, tree, std::nullopt);
    EXPECT_EQ(treemd::core::ai::takeBack(merge, writes), "");
    EXPECT_EQ(store.info(child)->parentId, broth);
    EXPECT_EQ(store.info(beside)->parentId, soup) << "it stays";
    store.trashNote(beside);
    use(talk, "read_notes", {{"notes", {uuid(soup), uuid(broth)}}});
    use(talk, "propose_merge", {{"notes", {uuid(soup), uuid(broth)}}, {"reason", "r"}});
    ASSERT_FALSE(failed);
    EXPECT_EQ(treemd::core::ai::apply(last(talk), writes), "");

    use(talk, "propose_move", {{"note", uuid(soup)}, {"below", uuid(other)}, {"reason", "r"}});
    ASSERT_FALSE(failed);
    treemd::core::ai::Proposal move = last(talk);
    store.moveNote(late, tree, child);
    isRefused(move, soup);
    EXPECT_FALSE(store.info(soup)->parentId);
    store.moveNote(late, tree, std::nullopt);
    EXPECT_EQ(treemd::core::ai::apply(move, writes), "");
    EXPECT_EQ(store.info(soup)->parentId, other);
    store.moveNote(late, tree, child);
    EXPECT_TRUE(has(treemd::core::ai::takeBack(move, writes), "'Late' was put there since"));
    EXPECT_EQ(store.info(soup)->parentId, other);
    store.moveNote(late, tree, std::nullopt);
    store.moveNote(child, tree, std::nullopt); // less is no harm
    EXPECT_EQ(treemd::core::ai::takeBack(move, writes), "");
    EXPECT_FALSE(store.info(soup)->parentId);

    store.addTag(soup, "todo");
    store.addTag(late, "todo");
    use(talk, "propose_tag_name", {{"tag", "todo"}, {"name", "later"}, {"reason", "r"}});
    store.addTag(other, "todo");
    EXPECT_NE(treemd::core::ai::apply(last(talk), writes), "");
    EXPECT_EQ(store.tags(soup), std::vector<std::string>{"todo"});
    store.removeTag(other, "todo");
    store.removeTag(late, "todo");
    EXPECT_EQ(treemd::core::ai::apply(last(talk), writes), "") << "one less is no harm";
    EXPECT_EQ(store.tags(soup), std::vector<std::string>{"later"});
}

TEST_F(AiTalkTest, ATagIsRenamedInAllNotesOrInNone)
{
    std::vector<Id> notes;
    {
        treemd::core::Transaction transaction(store.database());
        for (std::size_t i = 0; i <= treemd::core::api::MOST_TOGETHER; ++i)
        {
            notes.push_back(store.createNote(tree, std::nullopt, "N" + std::to_string(i)).id);
            store.addTag(notes.back(), "todo");
        }
        transaction.commit();
    }
    treemd::core::ai::Talk talk(reads, {});
    talk.question("?");
    const json wish{{"tag", "todo"}, {"name", "later"}, {"reason", "r"}};
    EXPECT_TRUE(has(use(talk, "propose_tag_name", wish), "1001 notes have the tag 'todo', and at most 1000"));
    EXPECT_TRUE(failed);
    store.removeTag(notes[5], "todo");
    use(talk, "propose_tag_name", wish);
    ASSERT_FALSE(failed);
    store.addTag(notes[5], "todo");
    EXPECT_NE(treemd::core::ai::apply(last(talk), writes), "");
    store.removeTag(notes[5], "todo");
    EXPECT_EQ(treemd::core::ai::apply(last(talk), writes), "");
    EXPECT_TRUE(store.notesWithTag("todo").empty());
    EXPECT_EQ(store.notesWithTag("later").size(), treemd::core::api::MOST_TOGETHER);
}

TEST_F(AiTalkTest, TasksAndRemindersAreProposed)
{
    const Id garden = add("Garden");
    treemd::core::Tasks tasks(store);
    treemd::core::ai::Talk talk(reads, {}), narrow(reads, store.tree(work)->uuid);
    talk.question("?");
    narrow.question("?");
    use(talk, "propose_task", {{"action", "add"}, {"note", uuid(garden)}, {"title", "Dig"}, {"deadline", "2099-01-31"}, {"reason", "r"}});
    ASSERT_FALSE(failed);
    EXPECT_EQ(last(talk).summary(), "Add the task 'Dig' to 'Garden', until 2099-01-31");
    EXPECT_TRUE(tasks.all(true).empty());
    EXPECT_EQ(treemd::core::ai::apply(last(talk), writes), "");
    ASSERT_EQ(tasks.all(false).size(), 1u);
    EXPECT_EQ(treemd::core::ai::takeBack(last(talk), writes), "");
    EXPECT_TRUE(tasks.all(true).empty());
    EXPECT_EQ(treemd::core::ai::apply(last(talk), writes), "");
    treemd::core::Task dig = tasks.all(false).at(0);
    EXPECT_EQ(dig.noteId, garden);

    use(talk, "propose_task", {{"action", "change"}, {"task", dig.uuid}, {"title", "Dig deep"}, {"deadline", "none"}, {"reason", "r"}});
    EXPECT_EQ(last(talk).summary(), "Change the task 'Dig', to 'Dig deep', without a deadline");
    EXPECT_EQ(treemd::core::ai::apply(last(talk), writes), "");
    EXPECT_EQ(tasks.task(dig.id)->title + tasks.task(dig.id)->deadline, "Dig deep");
    EXPECT_EQ(treemd::core::ai::takeBack(last(talk), writes), "");
    EXPECT_EQ(tasks.task(dig.id)->title + tasks.task(dig.id)->deadline, "Dig2099-01-31");
    dig.description = "with a spade";
    (void)tasks.save(dig);
    EXPECT_NE(treemd::core::ai::apply(last(talk), writes), "") << "it is another task than Claude has seen";

    use(talk, "propose_task", {{"action", "complete"}, {"task", dig.uuid}, {"reason", "r"}});
    EXPECT_EQ(treemd::core::ai::apply(last(talk), writes), "");
    EXPECT_TRUE(tasks.task(dig.id)->done());
    EXPECT_EQ(treemd::core::ai::takeBack(last(talk), writes), "");
    EXPECT_FALSE(tasks.task(dig.id)->done());
    dig = *tasks.task(dig.id);
    dig.repeatDays = 7;
    (void)tasks.save(dig);
    use(talk, "propose_task", {{"action", "complete"}, {"task", dig.uuid}, {"reason", "r"}});
    EXPECT_EQ(treemd::core::ai::apply(last(talk), writes), "");
    EXPECT_NE(tasks.task(dig.id)->deadline, "2099-01-31");
    EXPECT_NE(tasks.task(dig.id)->lastDoneAt, 0);
    EXPECT_EQ(treemd::core::ai::takeBack(last(talk), writes), "");
    EXPECT_EQ(tasks.task(dig.id)->deadline, "2099-01-31");
    EXPECT_EQ(tasks.task(dig.id)->lastDoneAt, 0) << "it was never done";
    use(talk, "propose_task", {{"action", "change"}, {"task", dig.uuid}, {"repeat_on", "Monday"}, {"reason", "r"}});
    EXPECT_EQ(last(talk).summary(), "Change the task 'Dig', again every Monday");
    EXPECT_EQ(treemd::core::ai::apply(last(talk), writes), "");
    EXPECT_EQ(tasks.task(dig.id)->repeatOn + std::to_string(tasks.task(dig.id)->repeatDays), "monday0");
    EXPECT_EQ(treemd::core::ai::takeBack(last(talk), writes), "");
    EXPECT_EQ(tasks.task(dig.id)->repeatOn + std::to_string(tasks.task(dig.id)->repeatDays), "7");
    dig = *tasks.task(dig.id);
    dig.repeatDays = 0;
    dig.repeatOn = "monday";
    (void)tasks.save(dig);
    use(talk, "propose_task", {{"action", "change"}, {"task", dig.uuid}, {"repeat_days", 0}, {"reason", "r"}});
    EXPECT_EQ(last(talk).summary(), "Change the task 'Dig', only once");
    EXPECT_EQ(treemd::core::ai::apply(last(talk), writes), "");
    EXPECT_FALSE(tasks.task(dig.id)->repeats());
    EXPECT_EQ(treemd::core::ai::takeBack(last(talk), writes), "");
    EXPECT_EQ(tasks.task(dig.id)->repeatOn, "monday");
    use(talk, "propose_task", {{"action", "change"}, {"task", dig.uuid}, {"repeat_on", "someday"}, {"reason", "r"}});
    EXPECT_TRUE(failed);
    tasks.setLastDone(dig.id, 1797858449123);
    use(talk, "propose_task", {{"action", "complete"}, {"task", dig.uuid}, {"reason", "r"}});
    EXPECT_EQ(treemd::core::ai::apply(last(talk), writes), "");
    EXPECT_NE(tasks.task(dig.id)->lastDoneAt, 1797858449123);
    EXPECT_EQ(treemd::core::ai::takeBack(last(talk), writes), "");
    EXPECT_EQ(tasks.task(dig.id)->lastDoneAt, 1797858449123);
    treemd::core::api::Request wrongTime{"PATCH", "/tasks/" + dig.uuid, {}, R"({"title":"other","last_done_at":"yesterday"})", {}};
    EXPECT_EQ(writes(wrongTime).status, 400);
    EXPECT_EQ(tasks.task(dig.id)->title, "Dig") << "all of it or nothing";

    for (const json& wrong : std::vector<json>{{{"action", "add"}, {"title", "x"}, {"reason", "r"}}, {{"action", "add"}, {"note", uuid(garden)}, {"reason", "r"}}, {{"action", "add"}, {"note", uuid(garden)}, {"title", "x"}, {"deadline", "soon"}, {"reason", "r"}},
             {{"action", "change"}, {"task", dig.uuid}, {"title", "Dig"}, {"reason", "r"}}, {{"action", "complete"}, {"task", treemd::core::utils::newUuid()}, {"reason", "r"}}, {{"action", "remove"}, {"task", dig.uuid}, {"reason", "r"}}})
    {
        use(talk, "propose_task", wrong);
        EXPECT_TRUE(failed) << wrong.dump();
    }
    use(narrow, "propose_task", {{"action", "complete"}, {"task", dig.uuid}, {"reason", "r"}});
    EXPECT_TRUE(failed) << "it is in another tree";

    use(talk, "propose_reminder", {{"note", uuid(garden)}, {"date", "2099-01-31"}, {"text", "water"}, {"reason", "r"}});
    ASSERT_FALSE(failed);
    EXPECT_EQ(last(talk).summary(), "Remind you of 'Garden' on 2099-01-31: water");
    EXPECT_EQ(treemd::core::ai::apply(last(talk), writes), "");
    ASSERT_EQ(tasks.remindersOf(garden).size(), 1u);
    EXPECT_EQ(treemd::core::utils::formatTime(tasks.remindersOf(garden)[0].dueAt).substr(0, 10), "2099-01-31");
    EXPECT_EQ(treemd::core::ai::takeBack(last(talk), writes), "");
    EXPECT_TRUE(tasks.remindersOf(garden).empty());
    use(talk, "propose_reminder", {{"note", uuid(garden)}, {"date", treemd::core::today()}, {"reason", "r"}});
    EXPECT_TRUE(failed);
}

TEST_F(AiTalkTest, TreesAndTagsAreNamed)
{
    const Id a = add("A"), b = add("B"), office = add("Office", "", {}, work), locked = add("Locked");
    for (const Id id : {a, b, office, locked})
        store.addTag(id, "todo");
    store.addTag(b, "later");
    store.setProtected(locked, true, false);
    treemd::core::ai::Talk talk(reads, {}), home(reads, store.tree(tree)->uuid);
    talk.question("?");
    home.question("?");

    use(home, "propose_tag_name", {{"tag", "#ToDo"}, {"name", "later"}, {"reason", "r"}});
    ASSERT_FALSE(failed);
    EXPECT_EQ(last(home).summary(), "Rename the tag 'ToDo' to 'later' in 2 notes");
    EXPECT_EQ(last(home).remark, "It stays as it is in protected notes: 'Locked'. There is a tag 'later' already; the two become one.");
    EXPECT_EQ(treemd::core::ai::apply(last(home), writes), "");
    EXPECT_EQ(store.tags(a), std::vector<std::string>{"later"});
    EXPECT_EQ(store.tags(b), std::vector<std::string>{"later"});
    EXPECT_EQ(store.tags(office), std::vector<std::string>{"todo"}) << "it is in another tree";
    EXPECT_EQ(store.tags(locked), std::vector<std::string>{"todo"});
    store.addTag(b, "x");
    EXPECT_NE(treemd::core::ai::takeBack(last(home), writes), "");
    EXPECT_EQ(store.tags(a), std::vector<std::string>{"later"}) << "all of it or nothing";
    store.removeTag(b, "x");
    EXPECT_EQ(treemd::core::ai::takeBack(last(home), writes), "");
    EXPECT_EQ(store.tags(b), (std::vector<std::string>{"later", "todo"}));
    use(talk, "propose_tag_name", {{"tag", "none"}, {"name", "x"}, {"reason", "r"}});
    EXPECT_TRUE(failed);
    use(talk, "propose_tag_name", {{"tag", "todo"}, {"name", "TODO"}, {"reason", "r"}});
    EXPECT_TRUE(failed);

    use(home, "propose_tree", {{"name", "New"}, {"reason", "r"}});
    EXPECT_TRUE(failed) << "it has only one";
    use(talk, "propose_tree", {{"name", "New"}, {"reason", "r"}});
    EXPECT_EQ(store.trees().size(), 2u);
    EXPECT_EQ(treemd::core::ai::apply(last(talk), writes), "");
    ASSERT_EQ(store.trees().size(), 3u);
    const Id fresh = store.trees().back().id, note = store.createNote(fresh, std::nullopt, "In it").id;
    EXPECT_NE(treemd::core::ai::takeBack(last(talk), writes), "") << "there is a note in it";
    store.trashNote(note);
    EXPECT_NE(treemd::core::ai::takeBack(last(talk), writes), "");
    store.purgeNote(note);
    EXPECT_EQ(treemd::core::ai::takeBack(last(talk), writes), "");
    EXPECT_EQ(store.trees().size(), 2u);

    use(talk, "propose_tree_name", {{"tree", store.tree(work)->uuid}, {"name", "Job"}, {"reason", "r"}});
    EXPECT_EQ(last(talk).summary(), "Rename the tree 'Work' to 'Job'");
    EXPECT_EQ(treemd::core::ai::apply(last(talk), writes), "");
    EXPECT_EQ(store.tree(work)->name, "Job");
    EXPECT_EQ(treemd::core::ai::takeBack(last(talk), writes), "");
    EXPECT_EQ(store.tree(work)->name, "Work");

    use(talk, "propose_note", {{"title", "Root"}, {"content", "x"}, {"tree", store.tree(work)->uuid}, {"reason", "r"}});
    ASSERT_FALSE(failed);
    EXPECT_EQ(last(talk).summary(), "Make the note 'Root' at the top of the tree 'Work'");
    EXPECT_EQ(treemd::core::ai::apply(last(talk), writes), "");
    EXPECT_EQ(store.children(work, std::nullopt).size(), 2u);
    EXPECT_EQ(treemd::core::ai::takeBack(last(talk), writes), "");
    EXPECT_EQ(store.children(work, std::nullopt).size(), 1u);
    use(talk, "propose_note", {{"title", "Root"}, {"content", "x"}, {"reason", "r"}});
    EXPECT_TRUE(failed);
}

TEST_F(AiTalkTest, ALongNoteIsSplit)
{
    const Id book = add("Book", "Intro\n\n## One\n\nfirst\n\n## Two\n\nsecond\n\nEnd");
    treemd::core::ai::Talk talk(reads, {});
    talk.question("?");
    use(talk, "read_note", {{"note", uuid(book)}});
    const auto parts = [&](const json& list) { return json{{"note", uuid(book)}, {"parts", list}, {"reason", "It is long."}}; };
    for (const json& wrong : {json::array(), json::array({{{"title", "x"}, {"first_line", 3}, {"last_line", 99}}}), json::array({{{"title", "x"}, {"first_line", 3}, {"last_line", 5}}, {{"title", "y"}, {"first_line", 5}, {"last_line", 6}}}),
                              json::array({{{"title", "x"}, {"first_line", 2}, {"last_line", 2}}})})
    {
        use(talk, "propose_split", parts(wrong));
        EXPECT_TRUE(failed) << wrong.dump();
    }
    use(talk, "propose_split", parts(json::array({{{"title", "Two"}, {"first_line", 7}, {"last_line", 10}}, {{"title", "Part one"}, {"first_line", 3}, {"last_line", 5}}})));
    ASSERT_FALSE(failed);
    EXPECT_EQ(last(talk).summary(), "Move parts of 'Book' into the new notes 'Two' and 'Part one'");
    std::string problem;
    EXPECT_EQ(treemd::core::ai::textsOf(last(talk), reads, problem)->second, "Intro\n\n[[Part one]]\n\n[[Two]]\n\nEnd");
    EXPECT_EQ(treemd::core::ai::apply(last(talk), writes), "");
    EXPECT_EQ(store.note(book)->content, "Intro\n\n[[Part one]]\n\n[[Two]]\n\nEnd");
    const auto children = store.children(tree, book);
    ASSERT_EQ(children.size(), 2u);
    EXPECT_EQ(store.note(children[0].id)->content, "second\n") << "without the heading that is the title now";
    EXPECT_EQ(store.note(children[1].id)->content, "## One\n\nfirst\n");
    EXPECT_EQ(treemd::core::ai::takeBack(last(talk), writes), "");
    EXPECT_EQ(store.note(book)->content, "Intro\n\n## One\n\nfirst\n\n## Two\n\nsecond\n\nEnd");
    EXPECT_TRUE(store.children(tree, book).empty());

    // If the text cannot be changed, no new notes are left behind.
    last(talk).state = treemd::core::ai::Proposal::State::Open;
    const treemd::core::ai::Ask broken = [this](const treemd::core::api::Request& request) { return request.method == "PATCH" ? treemd::core::api::failure(412, "changed_meanwhile", "It was changed.") : writes(request); };
    EXPECT_EQ(treemd::core::ai::apply(last(talk), broken), "It was changed.");
    EXPECT_TRUE(store.children(tree, book).empty());
    EXPECT_EQ(last(talk).state, treemd::core::ai::Proposal::State::Open);
}

TEST_F(AiTalkTest, NumbersOfLinesAreThoseOfTheTextThatWasRead)
{
    const Id book = add("Book", "Intro\nfirst\nsecond");
    treemd::core::ai::Talk talk(reads, {});
    talk.question("?");
    const json reading{{"note", uuid(book)}};
    const auto split = [&](int line) { return json{{"note", uuid(book)}, {"parts", {{{"title", "New"}, {"first_line", line}, {"last_line", line}}}}, {"reason", "x"}}; };
    use(talk, "read_note", reading);
    store.setContent(book, "Intro\nput above\nfirst\nsecond");
    use(talk, "propose_split", split(2));
    EXPECT_TRUE(failed) << "line 2 is another one now";
    // It reads and proposes at once, so the numbers are still those of before.
    treemd::core::ai::Result both;
    both.wantsTools = true;
    both.content = json::array({{{"type", "tool_use"}, {"id", "r"}, {"name", "read_note"}, {"input", reading}}, {{"type", "tool_use"}, {"id", "s"}, {"name", "propose_split"}, {"input", split(2)}}}).dump();
    EXPECT_TRUE(talk.take(both));
    EXPECT_TRUE(json::parse(talk.request().messages).back()["content"][1].value("is_error", false));
    EXPECT_TRUE(talk.proposals().empty());
    use(talk, "propose_split", split(3));
    ASSERT_FALSE(failed);
    EXPECT_EQ(last(talk).passages[0].before, "first");
    // A part that was read before the change does not count for the text of now.
    std::string text;
    for (int i = 1; i <= 1200; ++i)
        text += "line " + std::to_string(i) + "\n";
    store.setContent(book, text);
    use(talk, "read_note", reading);
    store.setContent(book, "put above\n" + text);
    use(talk, "read_note", {{"note", uuid(book)}, {"first_line", 1001}});
    use(talk, "propose_split", split(5));
    EXPECT_TRUE(failed);
    use(talk, "propose_split", split(1002));
    ASSERT_FALSE(failed);
    EXPECT_EQ(last(talk).passages[0].before, "line 1001");
}

TEST_F(AiTalkTest, WhatIsSplitIntoTheMostPartsCanBeTakenBack)
{
    std::string text = "Intro";
    for (std::size_t i = 1; i <= treemd::core::api::MOST_TOGETHER; ++i)
        text += "\nline " + std::to_string(i) + "."; // none of them is a part of another one
    const Id book = add("Book", text);
    treemd::core::ai::Talk talk(reads, {});
    talk.question("?");
    use(talk, "read_note", {{"note", uuid(book)}});
    use(talk, "read_note", {{"note", uuid(book)}, {"first_line", 1001}});
    const auto split = [&](std::size_t count) {
        json parts = json::array();
        for (std::size_t i = 1; i <= count; ++i)
            parts.push_back({{"title", "Part " + std::to_string(i)}, {"first_line", i + 1}, {"last_line", i + 1}});
        use(talk, "propose_split", {{"note", uuid(book)}, {"parts", parts}, {"reason", "x"}});
    };
    split(treemd::core::api::MOST_TOGETHER);
    EXPECT_TRUE(failed) << "it could be done, but not taken back";
    EXPECT_TRUE(talk.proposals().empty());
    split(treemd::core::api::MOST_TOGETHER - 1);
    ASSERT_FALSE(failed);
    ASSERT_EQ(treemd::core::ai::apply(last(talk), writes), "");
    EXPECT_EQ(store.children(tree, book).size(), treemd::core::api::MOST_TOGETHER - 1);
    EXPECT_EQ(treemd::core::ai::takeBack(last(talk), writes), "");
    EXPECT_EQ(store.note(book)->content, text);
    EXPECT_TRUE(store.children(tree, book).empty());
}

TEST_F(AiTalkTest, ASplitIsTakenBackAsAWhole)
{
    const Id book = add("Book", "Intro\nfirst\nsecond");
   treemd::core::ai::Talk talk(reads, {});
    talk.question("?");
    use(talk, "read_note", {{"note", uuid(book)}});
    use(talk, "propose_split", {{"note", uuid(book)}, {"parts", {{{"title", "One"}, {"first_line", 2}, {"last_line", 2}}, {{"title", "Two"}, {"first_line", 3}, {"last_line", 3}}}}, {"reason", "x"}});
    ASSERT_FALSE(failed);
    ASSERT_EQ(treemd::core::ai::apply(last(talk), writes), "");
    const std::string after = store.note(book)->content;
    const auto made = store.children(tree, book);
    ASSERT_EQ(made.size(), 2u);
    const auto isAsAfter = [&] { return store.note(book)->content == after && store.children(tree, book).size() == 2 && last(talk).state == treemd::core::ai::Proposal::State::Applied; };
    store.setProtected(made[1].id, true, false);
    EXPECT_NE(treemd::core::ai::takeBack(last(talk), writes), "");
    EXPECT_TRUE(isAsAfter());
    // Also if it is only seen while it is done.
    const treemd::core::ai::Ask hides = [this](const treemd::core::api::Request& request) {
        auto response = writes(request);
        if (request.method == "GET")
            for (auto at = response.body.find("\"protected\": true"); at != std::string::npos; at = response.body.find("\"protected\": true"))
                response.body.replace(at, 17, "\"protected\": false");
        return response;
    };
    EXPECT_EQ(treemd::core::ai::takeBack(last(talk), hides), "The note is protected.");
    EXPECT_TRUE(isAsAfter());
    store.setProtected(made[1].id, false, false);
    EXPECT_EQ(treemd::core::ai::takeBack(last(talk), writes), "");
    EXPECT_EQ(store.note(book)->content, "Intro\nfirst\nsecond");
    EXPECT_TRUE(store.children(tree, book).empty());
}

TEST_F(AiTalkTest, ANewNoteStaysIfTheUserHasMadeSomethingOfIt)
{
    const Id home = add("Home"), other = add("Other");
    treemd::core::ai::Talk talk(reads, {});
    talk.question("?");
    const auto make = [&] {
        use(talk, "propose_note", {{"title", "New"}, {"content", "x"}, {"below", uuid(home)}, {"reason", "y"}});
        EXPECT_EQ(treemd::core::ai::apply(last(talk), writes), "");
        return store.infoByUuid(last(talk).made.at(0).note)->id;
    };
    const auto stays = [&](Id id) { return !treemd::core::ai::takeBack(last(talk), writes).empty() && !store.info(id)->deleted && last(talk).state == treemd::core::ai::Proposal::State::Applied; };
    Id note = make();
    (void)vault->attachData(note, "plan.txt", "the plan");
    EXPECT_TRUE(stays(note));
    note = make();
    treemd::core::Task task;
    task.title = "Do it";
    task.noteId = note;
    task.treeId = tree;
    treemd::core::Tasks(store).save(task);
    EXPECT_TRUE(stays(note));
    note = make();
    store.moveNote(note, tree, other);
    EXPECT_TRUE(stays(note));
    note = make();
    EXPECT_EQ(treemd::core::ai::takeBack(last(talk), writes), "");
    EXPECT_TRUE(store.info(note)->deleted);
}

TEST_F(AiTalkTest, WhatIsFoundInOneTreeIsNotCrowdedOutByAnother)
{
    for (int i = 0; i < 201; ++i)
        add("W" + std::to_string(i), "tomatoes", {}, work);
    add("Garden", "tomatoes");
    treemd::core::ai::Talk talk(reads, store.tree(tree)->uuid);
    talk.question("?");
    const std::string found = use(talk, "search_notes", {{"query", "tomatoes"}});
    EXPECT_TRUE(has(found, "Garden") && !has(found, "W1")) << found;
}

TEST_F(AiTalkTest, PagesOfAPdfGoWithAQuestion)
{
    treemd::core::ai::Talk talk(reads, {});
    const treemd::core::ai::Pages book{"book.pdf", {5, 6, 7, 20}, 312, "%PDF one"}, other{"other.pdf", {1}, 1, "%PDF two"};
    EXPECT_EQ(book.text(), "book.pdf, pages 5-7, 20 of 312");
    EXPECT_EQ(other.text(), "other.pdf, page 1 of 1");
    talk.question("Bring it into my notes.", {}, {book, other});
    EXPECT_EQ(talk.entries()[0].text, "Bring it into my notes.\n[book.pdf, pages 5-7, 20 of 312]\n[other.pdf, page 1 of 1]");
    EXPECT_EQ(talk.pages(), 5u);
    EXPECT_EQ(talk.pageBytes(), 16u);
    const json first = json::parse(talk.request().messages);
    const json& content = first[0]["content"];
    ASSERT_EQ(content.size(), 4u);
    EXPECT_EQ(content[0].dump(), R"({"type":"document","title":"book.pdf, pages 5-7, 20 of 312","source":{"type":"base64","media_type":"application/pdf","data":"JVBERiBvbmU="}})");
    EXPECT_EQ(content[1]["cache_control"]["type"], "ephemeral") << "behind the last of them";
    EXPECT_TRUE(has(content[2]["text"], "'book.pdf' has only these pages of the PDF, in this order: 5-7, 20. The file has 312 pages."));
    EXPECT_EQ(content[3]["text"], "Bring it into my notes.");

    treemd::core::ai::Result answer;
    answer.text = "Done.";
    answer.content = R"([{"type":"text","text":"Done."}])";
    EXPECT_FALSE(talk.take(answer));
    // Too much is refused, and the conversation stays as it was.
    std::vector<std::size_t> many(96);
    EXPECT_THROW(talk.question("More.", {}, {{"big.pdf", many, 100, "x"}}), std::runtime_error);
    EXPECT_FALSE(treemd::core::ai::Pages::problem(1, treemd::core::ai::Pages::MOST_BYTES + 1).empty());
    EXPECT_EQ(talk.entries().size(), 2u);
    talk.question("And now?");
    const json second = json::parse(talk.request().messages);
    ASSERT_EQ(second.size(), 3u);
    EXPECT_EQ(second[0].dump(), first[0].dump());
    EXPECT_EQ(second[2]["content"].size(), 1u);

    // No more than four marks for the cache are allowed, and one is that of the whole request.
    for (int i = 0; i < 4; ++i)
    {
        EXPECT_FALSE(talk.take(answer));
        talk.question("Next.", {}, {other});
    }
    const std::string all = talk.request().messages;
    std::size_t marks = 0;
    for (std::size_t at = all.find("cache_control"); at != std::string::npos; at = all.find("cache_control", at + 1))
        ++marks;
    EXPECT_EQ(marks, 3u);

    // Claude Code gets all of them with each question.
    const auto request = talk.agentRequest();
    const json documents = json::parse(request.documents);
    ASSERT_EQ(documents.size(), 6u);
    EXPECT_EQ(documents[0]["source"]["data"], "JVBERiBvbmU=");
    EXPECT_FALSE(has(request.documents, "cache_control")) << "it sets them itself";
    EXPECT_FALSE(has(request.message, "JVBERi"));
}

TEST_F(AiTalkTest, ClaudeCodeGetsTheConversationAsText)
{
    const Id soup = add("Soup", "Water and salt.\nCook it.\nEat it.");
    treemd::core::ai::Talk talk(reads, {});
    talk.question("What is in the soup?", uuid(soup));
    auto request = talk.agentRequest();
    EXPECT_TRUE(has(request.message, "looking at the note 'Soup'")) << request.message;
    EXPECT_TRUE(request.message.ends_with("What is in the soup?"));
    EXPECT_FALSE(has(request.message, "<conversation>"));
    EXPECT_TRUE(has(request.tools, "propose_split"));
    EXPECT_TRUE(request.messages.empty());
    EXPECT_EQ(request.mostTurns, treemd::core::ai::Talk::MOST_STEPS);

    const json split{{"note", uuid(soup)}, {"reason", "R"}, {"parts", {{{"title", "Cooking"}, {"first_line", 2}, {"last_line", 3}}}}};
    const std::string note = json{{"note", uuid(soup)}}.dump();
    EXPECT_FALSE(talk.use(1, "read_note", note).isError);
    EXPECT_TRUE(talk.use(1, "propose_split", split.dump()).isError) << "it was asked for before the text was seen";
    EXPECT_EQ(talk.steps(), std::vector<std::string>{"Read 'Soup'"});
    const auto accepted = talk.use(2, "propose_split", split.dump());
    EXPECT_FALSE(accepted.isError) << accepted.text;
    EXPECT_EQ(talk.proposals().size(), 1u);
    EXPECT_TRUE(talk.use(2, "delete_note", note).isError);

    treemd::core::ai::Result answer;
    answer.text = "Water and salt.";
    answer.content = json::array({{{"type", "text"}, {"text", answer.text}}}).dump();
    EXPECT_FALSE(talk.take(answer));
    EXPECT_EQ(talk.error(), "");
    ASSERT_EQ(talk.entries().size(), 2u);

    // The next run has not seen the text.
    talk.question("And <b>how</b>?");
    request = talk.agentRequest();
    EXPECT_TRUE(request.message.starts_with("<conversation>\n<user>\n")) << request.message;
    EXPECT_TRUE(request.message.ends_with("What is in the soup?\n</user>\n<you>\nWater and salt.\n</you>\n</conversation>\n\nAnd <b>how</b>?")) << request.message;
    EXPECT_TRUE(has(request.system, "<conversation>"));
    EXPECT_TRUE(talk.use(1, "propose_split", split.dump()).isError);

    // After an error the question is asked again, with the next one or alone.
    treemd::core::ai::Result broken;
    broken.error = "The limit is reached.";
    EXPECT_FALSE(talk.take(broken));
    ASSERT_TRUE(talk.again());
    EXPECT_TRUE(talk.agentRequest().message.ends_with("</conversation>\n\nAnd <b>how</b>?"));
    // The API can go on with the same conversation.
    const json messages = json::parse(talk.request().messages);
    ASSERT_EQ(messages.size(), 3u);
    EXPECT_EQ(messages[1]["role"], "assistant");
}

TEST(AiConversation, PicturesOfTheWebAreLinksInAnAnswer)
{
    EXPECT_EQ(treemd::core::ai::withoutWebPictures("a ![x](https://example.org/a.png) b!"), "a [x](https://example.org/a.png) b!");
    EXPECT_EQ(treemd::core::ai::withoutWebPictures("Hello! ![[plan.png]]"), "Hello! ![[plan.png]]");
}
