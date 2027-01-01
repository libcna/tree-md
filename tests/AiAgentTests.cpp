#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <sstream>
#include <thread>

#include <nlohmann/json.hpp>

#include "RemovedDirectory.hpp"
#include "treemd/core/ai/AiAgent.hpp"
#include "treemd/core/ai/AiTalk.hpp"
#include "treemd/core/Platform.hpp"
#include "treemd/core/Process.hpp"
#include "treemd/core/Settings.hpp"
#include "treemd/core/utils/Utils.hpp"
#include "treemd/core/Vault.hpp"

using namespace treemd;
using json = nlohmann::ordered_json;

namespace
{
    void setVariable(const std::string& name, const std::string& value)
    {
#if defined(_WIN32)
        _putenv_s(name.c_str(), value.c_str());
#else
        value.empty() ? unsetenv(name.c_str()) : setenv(name.c_str(), value.c_str(), 1);
#endif
    }
    std::string variable(const char* name)
    {
        const char* value = std::getenv(name);
        return value != nullptr ? value : "";
    }
    std::string contentOf(const std::filesystem::path& file)
    {
        std::ifstream in(file, std::ios::binary);
        return {std::istreambuf_iterator<char>(in), {}};
    }

    // --- what the fake one says, in the form of Claude Code 2.1.358 -------------------------------------------------------------

    void say(const json& line) { std::cout << line.dump() << '\n' << std::flush; }
    void event(const json& data) { say({{"type", "stream_event"}, {"event", data}, {"parent_tool_use_id", nullptr}}); }
    void beginTurn() { event({{"type", "message_start"}, {"message", {{"model", "claude-opus-5-6"}, {"usage", {{"input_tokens", 100}}}}}}); }
    void words(const std::vector<std::string>& pieces)
    {
        event({{"type", "content_block_start"}, {"index", 0}, {"content_block", {{"type", "text"}, {"text", ""}}}});
        for (const auto& piece : pieces)
            event({{"type", "content_block_delta"}, {"index", 0}, {"delta", {{"type", "text_delta"}, {"text", piece}}}});
        event({{"type", "content_block_stop"}, {"index", 0}});
    }
    void endTurn(const std::string& reason)
    {
        event({{"type", "message_delta"}, {"delta", {{"stop_reason", reason}}}, {"usage", {{"output_tokens", 20}}}});
        event({{"type", "message_stop"}});
    }
    int end(const std::string& result, bool isError = false, json more = json::object())
    {
        json line{{"stop_reason", "end_turn"}, {"modelUsage", {{"claude-opus-5-6[1m]", {{"inputTokens", 200}, {"outputTokens", 40}, {"cacheReadInputTokens", 1000}, {"cacheCreationInputTokens", 0}}}}}, {"is_error", isError}, {"subtype", "success"}, {"type", "result"}};
        if (!result.empty())
            line["result"] = result;
        line.update(more);
        say(line);
        return isError ? 1 : 0;
    }
}

int fakeClaude(int argc, char** argv, const std::string& scene)
{
    const std::string prompt{std::istreambuf_iterator<char>(std::cin), {}};
    const std::vector<std::string> arguments(argv + 1, argv + argc);
    const auto after = [&](const std::string& option) {
        const auto found = std::ranges::find(arguments, option);
        return found == arguments.end() || found + 1 == arguments.end() ? std::string("missing") : *(found + 1);
    };
    json record{{"arguments", arguments}, {"prompt", prompt}, {"system", contentOf(after("--system-prompt-file"))}, {"directory", std::filesystem::current_path().string()}, {"key", variable("ANTHROPIC_API_KEY")}, {"connectors", variable("ENABLE_CLAUDEAI_MCP_SERVERS")}};
    const auto keep = [&] { std::ofstream(variable("TREEMD_FAKE_RECORD"), std::ios::binary) << record.dump(); };
    keep();
    if (scene == "old")
    {
        std::cerr << "error: unknown option '--setting-sources'" << std::endl;
        return 1;
    }
    say({{"type", "system"}, {"subtype", "init"}, {"apiKeySource", scene == "console" ? "/login managed key" : "none"}});
    std::cout << "a line that is no JSON\n";
    if (scene == "login")
        return end("Not logged in · Please run /login", true, {{"modelUsage", json::object()}});
    if (scene == "limit")
        return end("You've hit your 5-hour limit · resets 2pm (Europe/Prague)", true, {{"modelUsage", json::object()}});
    if (scene == "turns")
        return end("", true, {{"subtype", "error_max_turns"}, {"errors", {"Reached maximum number of turns (1)"}}});
    if (scene == "hang")
    {
        beginTurn();
        words({"<tree-md-result>begun"});
        std::this_thread::sleep_for(std::chrono::seconds(60));
        return 0;
    }
    beginTurn();
    if (scene == "long")
    {
        words({"<tree-md-result>The first half,"});
        endTurn("max_tokens");
        beginTurn();
        words({" the second half.</tree-md-result>"});
        endTurn("end_turn");
        return end(" the second half.</tree-md-result>");
    }
    if (scene != "tools")
    {
        words({"I think. <tree-md-", "result>Hello ", "wörld", "</tree-md-result>"});
        endTurn("end_turn");
        return end("I think. <tree-md-result>Hello wörld</tree-md-result>");
    }

    // As Claude Code does it: it starts the server and speaks with it, a line for each request.
    const json server = json::parse(contentOf(after("--mcp-config"))).at("mcpServers").at("notes");
    std::vector<std::string> command{server.at("command").get<std::string>()};
    for (const auto& each : server.at("args"))
        command.push_back(each.get<std::string>());
    treemd::core::Process process(command, std::filesystem::current_path(), treemd::core::Process::Quiet{});
    std::string waiting;
    const auto ask = [&](int id, const std::string& method, const json& parameters) {
        process.write(json{{"jsonrpc", "2.0"}, {"id", id}, {"method", method}, {"params", parameters}}.dump() + "\n");
        for (int i = 0; i < 5000; ++i)
        {
            waiting += process.read();
            if (const auto line = waiting.find('\n'); line != std::string::npos)
            {
                const json answer = json::parse(waiting.substr(0, line));
                waiting.erase(0, line + 1);
                return answer;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        return json{{"error", "no answer"}};
    };
    record["discover"] = ask(0, "server/discover", json::object());
    record["initialize"] = ask(1, "initialize", {{"protocolVersion", "2025-11-25"}});
    process.write("{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\"}\n");
    record["list"] = ask(2, "tools/list", json::object());
    words({"Let me look."});
    endTurn("tool_use");
    record["first"] = ask(3, "tools/call", {{"name", "read_note"}, {"arguments", {{"note", "a\nb"}}}});
    record["second"] = ask(4, "tools/call", {{"name", "wrong"}, {"arguments", json::object()}});
    beginTurn();
    record["third"] = ask(5, "tools/call", {{"name", "read_note"}, {"arguments", {{"note", "c"}}}});
    words({"The roof ", "is red."});
    endTurn("end_turn");
    process.closeInput();
    for (int i = 0; i < 2000 && !process.exitCode(); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    record["ended"] = process.exitCode().value_or(-1000);
    keep();
    return end("The roof is red.");
}

namespace
{
    class AgentTest : public ::testing::Test
    {
    protected:
        void SetUp() override
        {
            std::filesystem::create_directory(directory);
            setVariable("TREEMD_FAKE_RECORD", (directory / "record.json").string());
            before = variable("ANTHROPIC_API_KEY");
            setVariable("ANTHROPIC_API_KEY", "sk-must-not-be-used");
        }
        void TearDown() override
        {
            setVariable("TREEMD_FAKE_CLAUDE", "");
            setVariable("TREEMD_FAKE_RECORD", "");
            setVariable("ANTHROPIC_API_KEY", before);
        }
        treemd::core::ai::Result run(const std::string& scene, treemd::core::ai::Request request, const treemd::core::ai::ToolUse& use = {})
        {
            setVariable("TREEMD_FAKE_CLAUDE", scene);
            request.program = treemd::core::platform::programFile().string();
            auto result = treemd::core::ai::runAgent(request, use, [this](const std::string& text) { told.push_back(text); }, cancelled);
            setVariable("TREEMD_FAKE_CLAUDE", "");
            record = json::parse(contentOf(directory / "record.json"), nullptr, false);
            return result;
        }
        RemovedDirectory directory{std::filesystem::temp_directory_path() / ("treemd-agent-tests-" + treemd::core::utils::newUuid())};
        std::string before;
        std::vector<std::string> told;
        std::atomic<bool> cancelled = false;
        json record;
    };
}

TEST_F(AgentTest, AProgramCorrectsAText)
{
    treemd::core::ai::Request request = treemd::core::ai::correction("Helo \"wörld\"\n\n- a", "Correct it, says the user.");
    request.effort = "low";
    const auto result = run("text", request);
    EXPECT_EQ(result.error, "");
    EXPECT_EQ(result.text, "Hello wörld");
    EXPECT_EQ(told.back(), "Hello wörld");
    EXPECT_EQ(result.usage.text(), "1200 tokens in (1000 of them from the cache), 40 out, from your Claude plan (claude-opus-5-6)");

    EXPECT_EQ(record["prompt"], request.message) << "over the input, where other users of the computer do not see it";
    EXPECT_EQ(record["system"], request.system);
    const std::string arguments = record["arguments"].dump();
    EXPECT_EQ(arguments.find("Helo"), std::string::npos);
    EXPECT_EQ(arguments.find("says the user"), std::string::npos);
    EXPECT_NE(arguments.find(R"("--tools","","--strict-mcp-config","--setting-sources","")"), std::string::npos) << arguments;
    EXPECT_NE(arguments.find(R"("--model","claude-opus-5-6","--effort","low")"), std::string::npos) << arguments;
    EXPECT_EQ(arguments.find("--mcp-config"), std::string::npos);
    EXPECT_EQ(arguments.find("--bare"), std::string::npos) << "it would leave out the sign-in";
    EXPECT_EQ(record["key"], "") << "it would be billed";
    EXPECT_EQ(record["connectors"], "false");
    EXPECT_FALSE(std::filesystem::exists(record["directory"].get<std::string>())) << "nothing is left behind";
}

TEST_F(AgentTest, ItsToolsComeBackToTreeMd)
{
    treemd::core::ai::Request request;
    request.system = "Look at the notes.";
    request.message = "What about the roof?";
    request.tools = R"([{"name":"read_note","description":"Reads","input_schema":{"type":"object"},"eager_input_streaming":true}])";
    request.mostTurns = 7;
    std::vector<std::string> used;
    const std::string large(300'000, 'x');
    const auto result = run("tools", request, [&](int turn, const std::string& tool, const std::string& input) {
        used.push_back(std::to_string(turn) + " " + tool + " " + input);
        return tool == "wrong" ? treemd::core::ai::ToolAnswer{"There is no such tool.", true} : treemd::core::ai::ToolAnswer{"ě\n" + large, false};
    });
    EXPECT_EQ(result.error, "");
    EXPECT_EQ(result.text, "The roof is red.") << "without what was said before the tools were used";
    EXPECT_FALSE(result.wantsTools);
    EXPECT_EQ(result.content, R"([{"type":"text","text":"The roof is red."}])");
    EXPECT_EQ(told.back(), "The roof is red.");
    EXPECT_EQ(used, (std::vector<std::string>{R"(1 read_note {"note":"a\nb"})", "1 wrong {}", R"(2 read_note {"note":"c"})"}));

    EXPECT_TRUE(record["discover"].contains("error"));
    EXPECT_EQ(record["initialize"]["result"]["protocolVersion"], "2025-11-25");
    EXPECT_EQ(record["list"]["result"]["tools"][0]["name"], "read_note");
    EXPECT_EQ(record["list"]["result"]["tools"][0]["inputSchema"]["type"], "object");
    EXPECT_EQ(record["first"]["result"]["content"][0]["text"], "ě\n" + large);
    EXPECT_EQ(record["first"]["result"]["isError"], false);
    EXPECT_EQ(record["second"]["result"]["isError"], true);
    EXPECT_EQ(record["third"]["id"], 5);
    EXPECT_EQ(record["ended"], 0);
    const std::string arguments = record["arguments"].dump();
    EXPECT_NE(arguments.find(R"("--allowedTools","mcp__notes","--max-turns","7")"), std::string::npos) << arguments;
}

TEST_F(AgentTest, PagesOfPdfsComeBeforeTheQuestion)
{
    auto request = treemd::core::ai::correction("a");
    request.message = "What is \"this\"?\nSay it.";
    const std::string data(3'000'000, 'A'); // more than a pipe takes at once
    request.documents = json::array({{{"type", "document"}, {"source", {{"type", "base64"}, {"media_type", "application/pdf"}, {"data", data}}}}}).dump();
    EXPECT_EQ(run("text", request).error, "");
    const std::string arguments = record["arguments"].dump();
    EXPECT_NE(arguments.find(R"("-p","--input-format","stream-json","--output-format","stream-json")"), std::string::npos) << arguments;
    const std::string prompt = record["prompt"].get<std::string>();
    EXPECT_EQ(prompt.find('\n'), prompt.size() - 1) << "one line for the message";
    const json message = json::parse(prompt);
    EXPECT_EQ(message["type"], "user");
    const json& content = message["message"]["content"];
    ASSERT_EQ(content.size(), 2u);
    EXPECT_EQ(content[0]["source"]["data"].get<std::string>().size(), data.size());
    EXPECT_EQ(content[1]["text"], request.message);
}

TEST_F(AgentTest, ErrorsAreExplained)
{
    const auto request = treemd::core::ai::correction("a");
    EXPECT_NE(run("login", request).error.find("is not signed in. Start 'claude' in a terminal"), std::string::npos);
    EXPECT_EQ(run("limit", request).error, "Claude Code says: You've hit your 5-hour limit · resets 2pm (Europe/Prague)");
    EXPECT_NE(run("turns", request).error.find("many times without coming to an answer"), std::string::npos);
    const std::string old = run("old", request).error;
    EXPECT_NE(old.find("unknown option"), std::string::npos) << old;
    EXPECT_NE(old.find("claude update"), std::string::npos) << old;

    treemd::core::ai::Request other = request;
    other.model = "a & b";
    EXPECT_NE(run("text", other).error.find("no model with the name 'a & b'"), std::string::npos);
    other.program = (directory / "missing").string();
    other.model = "claude-opus-5-6";
    EXPECT_NE(treemd::core::ai::runAgent(other, {}, {}, cancelled).error.find("Claude Code cannot be used: "), std::string::npos);
}

TEST_F(AgentTest, ALongAnswerInTwoPartsIsOne) { EXPECT_EQ(run("long", treemd::core::ai::correction("a")).text, "The first half, the second half."); }

TEST_F(AgentTest, AnAccountOfTheConsoleIsBilled)
{
    const std::string used = run("console", treemd::core::ai::correction("a")).usage.text();
    EXPECT_NE(used.find("about $"), std::string::npos) << used;
    EXPECT_EQ(used.find("plan"), std::string::npos) << used;
}

TEST_F(AgentTest, ItIsStoppedAtOnce)
{
    std::thread later([this] {
        std::this_thread::sleep_for(std::chrono::milliseconds(700));
        cancelled = true;
    });
    const auto begin = std::chrono::steady_clock::now();
    EXPECT_EQ(run("hang", treemd::core::ai::correction("a")).error, "Cancelled.");
    EXPECT_LT(std::chrono::steady_clock::now() - begin, std::chrono::seconds(20));
    later.join();
}

TEST_F(AgentTest, TheProgramIsFound)
{
#if defined(_WIN32)
    const std::string ending = ".exe";
#else
    const std::string ending;
#endif
    const auto program = directory / ("some-claude" + ending);
    std::ofstream(program) << "x";
    std::filesystem::permissions(program, std::filesystem::perms::owner_all);
    EXPECT_EQ(treemd::core::ai::findAgent(program.string()), program.string());
    EXPECT_EQ(treemd::core::ai::findAgent((directory / "nothing").string()), "");
    EXPECT_EQ(treemd::core::ai::findAgent("some-claude"), "");
    const std::string path = variable("PATH");
    setVariable("PATH", directory.string());
    EXPECT_EQ(treemd::core::ai::findAgent(" some-claude "), program.string());
    setVariable("PATH", path);
#if !defined(_WIN32)
    std::filesystem::permissions(program, std::filesystem::perms::owner_read);
    EXPECT_EQ(treemd::core::ai::findAgent(program.string()), "") << "it cannot be started";
#endif
}

TEST_F(AgentTest, TheSettingsSayWhoIsAsked)
{
    treemd::core::Settings settings;
    settings.aiKey = "sk-x";
    EXPECT_TRUE(settings.hasClaude());
    treemd::core::ai::Request request;
    settings.address(request);
    EXPECT_EQ(request.apiKey + "|" + request.program, "sk-x|");

    settings.aiByProgram = true;
    settings.aiProgram = treemd::core::platform::programFile().string();
    settings.graphParents = true;
    settings.graphScope = 2;
    settings.graphDepth = 5;
    EXPECT_TRUE(settings.hasClaude());
    request = {};
    settings.address(request);
    EXPECT_EQ(request.apiKey + "|" + request.program, "|" + settings.aiProgram) << "the key is not used beside it";
    {
        treemd::core::AppConfig config(directory / "config");
        settings.write(config);
        ASSERT_TRUE(config.save());
    }
    EXPECT_EQ(treemd::core::Settings::read(treemd::core::AppConfig(directory / "config")), settings);
    settings.aiProgram = (directory / "nothing").string();
    EXPECT_FALSE(settings.hasClaude());
}

TEST(AgentUsage, APlanHasNoPrice)
{
    treemd::core::ai::Usage usage{{{"claude-opus-5-6", 1'000'000, 0, 0, 0, false}, {"claude-opus-5-6", 5'000'000, 10, 0, 0, true}}};
    EXPECT_EQ(usage.text(), "6000000 tokens in, 10 out, about $4.0000 and the rest from your Claude plan (claude-opus-5-6)");
}

TEST(AgentTools, AnAnswerThatCannotBeReadYetIsWaitedFor)
{
    const RemovedDirectory directory(std::filesystem::temp_directory_path() / ("treemd-tools-" + treemd::core::utils::newUuid()));
    const std::filesystem::path path = directory;
    std::filesystem::create_directories(path);
    std::ofstream(path / "tools.json") << "[]";
    const auto file = path / "answer-000001.json";
    std::ofstream(file).close(); // it is there, but what is in it is not
    std::jthread later([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        std::ofstream(file) << R"({"text":"The roof is red.","isError":false})";
    });
    std::istringstream in(R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"read_note","arguments":{}}})" "\n");
    std::ostringstream out;
    treemd::core::ai::serveTools(path, in, out);
    const auto answer = json::parse(out.str());
    EXPECT_EQ(answer["result"]["content"][0]["text"], "The roof is red.");
    EXPECT_EQ(answer["result"]["isError"], false);
    EXPECT_FALSE(std::filesystem::exists(file));
}
