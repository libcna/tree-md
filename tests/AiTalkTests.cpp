#include <gtest/gtest.h>

#include <nlohmann/json.hpp>

#include "LocalServer.hpp"
#include "RemovedDirectory.hpp"
#include "core/AiTalk.hpp"
#include "core/Tasks.hpp"
#include "core/Util.hpp"
#include "core/Vault.hpp"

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
    ai::Result read(const std::string& events)
    {
        ai::EventReader reader(true);
        reader.feed(events);
        return reader.finish();
    }

    class AiTalkTest : public ::testing::Test
    {
    protected:
        RemovedDirectory root{std::filesystem::temp_directory_path() / ("treemd-talk-" + newUuid())};
        std::unique_ptr<Vault> vault = std::make_unique<Vault>(root / "vault");
        Store& store = vault->store();
        Id tree = store.createTree("Home").id, work = store.createTree("Work").id;
        ai::Ask reads = [this](const api::Request& request) { return api::answer(*vault, request, api::Access::Read); };
        ai::Ask writes = [this](const api::Request& request) { return api::answer(*vault, request, api::Access::Write); };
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
        std::string use(ai::Talk& talk, const std::string& name, const json& input)
        {
            ai::Result result;
            result.wantsTools = true;
            result.content = json::array({{{"type", "tool_use"}, {"id", "t" + std::to_string(++calls)}, {"name", name}, {"input", input}}}).dump();
            EXPECT_TRUE(talk.take(result)) << talk.error();
            const json last = json::parse(talk.request().messages).back();
            EXPECT_EQ(last["content"][0]["tool_use_id"], "t" + std::to_string(calls));
            failed = last["content"][0].value("is_error", false);
            return last["content"][0]["content"];
        }
        static bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }
        ai::Proposal& last(ai::Talk& talk) { return talk.proposals().back(); }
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
    const auto cost = [](const std::string& model) { return ai::Usage{{{model, 0, 0, 0, 1'000'000}}}.cost().value(); };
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
    ai::Talk talk(reads, {}, false);
    const auto send = [&] {
        auto request = talk.request();
        request.apiKey = "sk-test";
        request.url = server.url();
        return talk.take(ai::run(request, {}, GO));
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
    ai::Talk talk(reads, {}, false);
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
    Task task;
    task.title = "Water it";
    task.noteId = garden;
    task.treeId = tree;
    Tasks(store).save(task);
    EXPECT_TRUE(has(use(talk, "list_tasks", json::object()), "Water it"));

    // What makes no sense is told, and nothing else happens.
    for (const auto& [name, input] : std::vector<std::pair<std::string, json>>{{"search_notes", json::object()}, {"search_notes", {{"query", 5}}}, {"search_notes", {{"INVALID_JSON", "{"}}}, {"read_note", {{"note", "x"}}},
             {"read_note", {{"note", newUuid()}}}, {"read_note", {{"note", uuid(garden)}, {"first_line", 0}}}, {"delete_note", {{"note", uuid(garden)}}}, {"propose_title", {{"note", uuid(garden)}, {"title", "x"}, {"reason", "y"}}}})
    {
        use(talk, name, input);
        EXPECT_TRUE(failed) << name << " " << input.dump();
    }
    EXPECT_TRUE(talk.proposals().empty());

    // Of one tree only.
    ai::Talk home(reads, store.tree(tree)->uuid, false);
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
    ai::Talk talk(reads, {}, false);
    talk.question("One?");
    ai::Result broken;
    broken.error = "No connection.";
    EXPECT_FALSE(talk.take(broken));
    EXPECT_EQ(talk.error(), "No connection.");
    const std::string before = talk.request().messages;
    EXPECT_TRUE(talk.again());
    EXPECT_EQ(talk.error(), "");
    EXPECT_EQ(talk.request().messages, before);
    EXPECT_FALSE(talk.again()) << "there is no error now";
    ai::Result nothing;
    nothing.content = "[]";
    EXPECT_FALSE(talk.take(nothing));
    talk.question("Two?");
    EXPECT_EQ(talk.error(), "");
    EXPECT_EQ(json::parse(talk.request().messages).size(), 1u) << "two messages of the user cannot follow each other";
    // It does not go on for ever, and each use of a tool has its answer also then.
    ai::Result wish;
    wish.wantsTools = true;
    wish.content = R"([{"type":"tool_use","id":"a","name":"list_tasks","input":{}}])";
    int turns = 1;
    while (talk.take(wish))
        ++turns;
    EXPECT_EQ(turns, ai::Talk::MOST_STEPS);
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
    ai::Talk talk(reads, {}, true);
    talk.question("?");

    use(talk, "propose_tags", {{"note", uuid(garden)}, {"add", {"#food", "Plants"}}, {"remove", {"OLD", "none"}}, {"reason", "Because."}});
    ASSERT_FALSE(failed);
    EXPECT_EQ(last(talk).summary(), "Add the tag 'food' to 'Garden', remove 'OLD'");
    EXPECT_EQ(store.tags(garden), (std::vector<std::string>{"old", "plants"}));
    EXPECT_NE(ai::apply(last(talk), reads), "") << "not with the way that only reads";
    EXPECT_EQ(ai::apply(last(talk), writes), "");
    EXPECT_EQ(store.tags(garden), (std::vector<std::string>{"food", "plants"}));
    EXPECT_EQ(ai::takeBack(last(talk), writes), "");
    EXPECT_EQ(store.tags(garden), (std::vector<std::string>{"old", "plants"}));

    use(talk, "propose_title", {{"note", uuid(garden)}, {"title", "Vegetables"}, {"reason", "Better."}});
    EXPECT_EQ(ai::apply(last(talk), writes), "");
    EXPECT_EQ(store.note(a)->content, "[[Vegetables]]");
    EXPECT_EQ(ai::takeBack(last(talk), writes), "");
    EXPECT_EQ(store.note(a)->content, "[[Garden]]");

    const json change{{"note", uuid(garden)}, {"changes", {{{"old_text", "Tomatoes"}, {"new_text", "[[Tomatoes]]"}}, {{"old_text", "\nBeans, too."}, {"new_text", ""}}}}, {"reason", "A link."}};
    use(talk, "propose_text", change);
    EXPECT_TRUE(failed) << "it has not read the note";
    use(talk, "read_note", {{"note", uuid(garden)}});
    use(talk, "propose_text", change);
    ASSERT_FALSE(failed);
    ai::Proposal& text = last(talk);
    std::string problem;
    EXPECT_EQ(ai::textsOf(text, reads, problem)->second, "[[Tomatoes]] need water.\n");
    // The note may change meanwhile, as long as the passages are there.
    store.setContent(garden, "First.\nTomatoes need water.\nBeans, too.\n");
    EXPECT_EQ(ai::apply(text, writes), "");
    EXPECT_EQ(store.note(garden)->content, "First.\n[[Tomatoes]] need water.\n");
    EXPECT_FALSE(store.versions(garden).empty());
    store.setContent(garden, "Other.");
    EXPECT_NE(ai::takeBack(text, writes), "") << "what was written since is not lost";
    EXPECT_EQ(store.note(garden)->content, "Other.");
    text.state = ai::Proposal::State::Open;
    EXPECT_NE(ai::apply(text, writes), "");
    EXPECT_FALSE(ai::textsOf(text, reads, problem));

    use(talk, "propose_note", {{"title", "Overview"}, {"content", "- [[A]]"}, {"below", uuid(garden)}, {"reason", "To find it."}});
    ASSERT_FALSE(failed);
    EXPECT_EQ(store.children(tree, garden).size(), 0u);
    EXPECT_EQ(ai::apply(last(talk), writes), "");
    ASSERT_EQ(store.children(tree, garden).size(), 1u);
    EXPECT_EQ(ai::takeBack(last(talk), writes), "");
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

TEST_F(AiTalkTest, ALongNoteIsSplit)
{
    const Id book = add("Book", "Intro\n\n## One\n\nfirst\n\n## Two\n\nsecond\n\nEnd");
    ai::Talk talk(reads, {}, true);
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
    EXPECT_EQ(ai::textsOf(last(talk), reads, problem)->second, "Intro\n\n[[Part one]]\n\n[[Two]]\n\nEnd");
    EXPECT_EQ(ai::apply(last(talk), writes), "");
    EXPECT_EQ(store.note(book)->content, "Intro\n\n[[Part one]]\n\n[[Two]]\n\nEnd");
    const auto children = store.children(tree, book);
    ASSERT_EQ(children.size(), 2u);
    EXPECT_EQ(store.note(children[0].id)->content, "second\n") << "without the heading that is the title now";
    EXPECT_EQ(store.note(children[1].id)->content, "## One\n\nfirst\n");
    EXPECT_EQ(ai::takeBack(last(talk), writes), "");
    EXPECT_EQ(store.note(book)->content, "Intro\n\n## One\n\nfirst\n\n## Two\n\nsecond\n\nEnd");
    EXPECT_TRUE(store.children(tree, book).empty());

    // If the text cannot be changed, no new notes are left behind.
    last(talk).state = ai::Proposal::State::Open;
    const ai::Ask broken = [this](const api::Request& request) { return request.method == "PATCH" ? api::failure(412, "changed_meanwhile", "It was changed.") : writes(request); };
    EXPECT_EQ(ai::apply(last(talk), broken), "It was changed.");
    EXPECT_TRUE(store.children(tree, book).empty());
    EXPECT_EQ(last(talk).state, ai::Proposal::State::Open);
}

TEST_F(AiTalkTest, NumbersOfLinesAreThoseOfTheTextThatWasRead)
{
    const Id book = add("Book", "Intro\nfirst\nsecond");
    ai::Talk talk(reads, {}, true);
    talk.question("?");
    const json reading{{"note", uuid(book)}};
    const auto split = [&](int line) { return json{{"note", uuid(book)}, {"parts", {{{"title", "New"}, {"first_line", line}, {"last_line", line}}}}, {"reason", "x"}}; };
    use(talk, "read_note", reading);
    store.setContent(book, "Intro\nput above\nfirst\nsecond");
    use(talk, "propose_split", split(2));
    EXPECT_TRUE(failed) << "line 2 is another one now";
    // It reads and proposes at once, so the numbers are still those of before.
    ai::Result both;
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

TEST_F(AiTalkTest, ASplitIsTakenBackAsAWhole)
{
    const Id book = add("Book", "Intro\nfirst\nsecond");
    ai::Talk talk(reads, {}, true);
    talk.question("?");
    use(talk, "read_note", {{"note", uuid(book)}});
    use(talk, "propose_split", {{"note", uuid(book)}, {"parts", {{{"title", "One"}, {"first_line", 2}, {"last_line", 2}}, {{"title", "Two"}, {"first_line", 3}, {"last_line", 3}}}}, {"reason", "x"}});
    ASSERT_FALSE(failed);
    ASSERT_EQ(ai::apply(last(talk), writes), "");
    const std::string after = store.note(book)->content;
    const auto made = store.children(tree, book);
    ASSERT_EQ(made.size(), 2u);
    const auto isAsAfter = [&] { return store.note(book)->content == after && store.children(tree, book).size() == 2 && last(talk).state == ai::Proposal::State::Applied; };
    store.setProtected(made[1].id, true, false);
    EXPECT_NE(ai::takeBack(last(talk), writes), "");
    EXPECT_TRUE(isAsAfter());
    // Also if it is only seen while it is done.
    const ai::Ask hides = [this](const api::Request& request) {
        auto response = writes(request);
        if (request.method == "GET")
            for (auto at = response.body.find("\"protected\": true"); at != std::string::npos; at = response.body.find("\"protected\": true"))
                response.body.replace(at, 17, "\"protected\": false");
        return response;
    };
    EXPECT_EQ(ai::takeBack(last(talk), hides), "The note is protected.");
    EXPECT_TRUE(isAsAfter());
    store.setProtected(made[1].id, false, false);
    EXPECT_EQ(ai::takeBack(last(talk), writes), "");
    EXPECT_EQ(store.note(book)->content, "Intro\nfirst\nsecond");
    EXPECT_TRUE(store.children(tree, book).empty());
}

TEST_F(AiTalkTest, ANewNoteStaysIfTheUserHasMadeSomethingOfIt)
{
    const Id home = add("Home"), other = add("Other");
    ai::Talk talk(reads, {}, true);
    talk.question("?");
    const auto make = [&] {
        use(talk, "propose_note", {{"title", "New"}, {"content", "x"}, {"below", uuid(home)}, {"reason", "y"}});
        EXPECT_EQ(ai::apply(last(talk), writes), "");
        return store.infoByUuid(last(talk).made.at(0).note)->id;
    };
    const auto stays = [&](Id id) { return !ai::takeBack(last(talk), writes).empty() && !store.info(id)->deleted && last(talk).state == ai::Proposal::State::Applied; };
    Id note = make();
    (void)vault->attachData(note, "plan.txt", "the plan");
    EXPECT_TRUE(stays(note));
    note = make();
    Task task;
    task.title = "Do it";
    task.noteId = note;
    task.treeId = tree;
    Tasks(store).save(task);
    EXPECT_TRUE(stays(note));
    note = make();
    store.moveNote(note, tree, other);
    EXPECT_TRUE(stays(note));
    note = make();
    EXPECT_EQ(ai::takeBack(last(talk), writes), "");
    EXPECT_TRUE(store.info(note)->deleted);
}

TEST_F(AiTalkTest, WhatIsFoundInOneTreeIsNotCrowdedOutByAnother)
{
    for (int i = 0; i < 201; ++i)
        add("W" + std::to_string(i), "tomatoes", {}, work);
    add("Garden", "tomatoes");
    ai::Talk talk(reads, store.tree(tree)->uuid, false);
    talk.question("?");
    const std::string found = use(talk, "search_notes", {{"query", "tomatoes"}});
    EXPECT_TRUE(has(found, "Garden") && !has(found, "W1")) << found;
}

TEST_F(AiTalkTest, ClaudeCodeGetsTheConversationAsText)
{
    const Id soup = add("Soup", "Water and salt.\nCook it.\nEat it.");
    ai::Talk talk(reads, {}, true);
    talk.question("What is in the soup?", uuid(soup));
    auto request = talk.agentRequest();
    EXPECT_TRUE(has(request.message, "looking at the note 'Soup'")) << request.message;
    EXPECT_TRUE(request.message.ends_with("What is in the soup?"));
    EXPECT_FALSE(has(request.message, "<conversation>"));
    EXPECT_TRUE(has(request.tools, "propose_split"));
    EXPECT_TRUE(request.messages.empty());
    EXPECT_EQ(request.mostTurns, ai::Talk::MOST_STEPS);

    const json split{{"note", uuid(soup)}, {"reason", "R"}, {"parts", {{{"title", "Cooking"}, {"first_line", 2}, {"last_line", 3}}}}};
    const std::string note = json{{"note", uuid(soup)}}.dump();
    EXPECT_FALSE(talk.use(1, "read_note", note).isError);
    EXPECT_TRUE(talk.use(1, "propose_split", split.dump()).isError) << "it was asked for before the text was seen";
    EXPECT_EQ(talk.steps(), std::vector<std::string>{"Read 'Soup'"});
    const auto accepted = talk.use(2, "propose_split", split.dump());
    EXPECT_FALSE(accepted.isError) << accepted.text;
    EXPECT_EQ(talk.proposals().size(), 1u);
    EXPECT_TRUE(talk.use(2, "delete_note", note).isError);

    ai::Result answer;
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
    ai::Result broken;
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
    EXPECT_EQ(ai::withoutWebPictures("a ![x](https://example.org/a.png) b!"), "a [x](https://example.org/a.png) b!");
    EXPECT_EQ(ai::withoutWebPictures("Hello! ![[plan.png]]"), "Hello! ![[plan.png]]");
}
