#include <gtest/gtest.h>

#include <chrono>
#include <cstring>
#include <mutex>
#include <thread>

#include "LocalServer.hpp"
#include "treemd/core/ai/Ai.hpp"
#include "treemd/core/Settings.hpp"
#include "treemd/core/utils/Utils.hpp"
#include "treemd/core/Vault.hpp"

using namespace treemd;
using treemd::test::Server;

namespace
{
    const std::string OK_HEAD = "HTTP/1.1 200 OK\r\ncontent-type: text/event-stream\r\nconnection: close\r\n\r\n";
    std::string delta(const std::string& text) { return "event: content_block_delta\ndata: {\"type\":\"content_block_delta\",\"index\":1,\"delta\":{\"type\":\"text_delta\",\"text\":\"" + text + "\"}}\n\n"; }
    const std::string END = "event: message_delta\ndata: {\"type\":\"message_delta\",\"delta\":{\"stop_reason\":\"end_turn\"},\"usage\":{\"output_tokens\":5}}\n\nevent: message_stop\ndata: {\"type\":\"message_stop\"}\n\n";
    const std::string THINKING = "event: message_start\ndata: {\"type\":\"message_start\",\"message\":{\"id\":\"m\"}}\n\nevent: ping\ndata: {\"type\": \"ping\"}\n\n"
                                 "event: content_block_delta\ndata: {\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":\"thinking_delta\",\"thinking\":\"secret\"}}\n\n";
    std::string failure(const std::string& status, const std::string& message)
    {
        return "HTTP/1.1 " + status + "\r\ncontent-type: application/json\r\nconnection: close\r\n\r\n{\"type\":\"error\",\"error\":{\"type\":\"x\",\"message\":\"" + message + "\"}}";
    }

    treemd::core::ai::Request request(const Server& server)
    {
        auto result = treemd::core::ai::correction("Ahoj svete");
        result.apiKey = "sk-test";
        result.url = server.url();
        return result;
    }
    const std::atomic<bool> GO = false;
}

TEST(Ai, TheRequestHasTheTextAndTheSettings)
{
    auto wanted = treemd::core::ai::correction("line \"one\"\nlinka dvě");
    wanted.apiKey = "sk-test";
    wanted.effort = "high";
    const std::string body = treemd::core::ai::requestBody(wanted);
    EXPECT_EQ(body.find("cache_control"), std::string::npos) << "nothing would read it again, and to write it costs more";
    EXPECT_NE(body.find(R"("model":"claude-opus-5-6")"), std::string::npos);
    EXPECT_NE(body.find(R"("output_config":{"effort":"high"})"), std::string::npos);
    EXPECT_NE(body.find(R"("stream":true)"), std::string::npos);
    EXPECT_NE(body.find(R"(line \"one\"\nlinka dvě)"), std::string::npos);
    EXPECT_NE(body.find("Never translate it"), std::string::npos);
    EXPECT_NE(body.find(R"("fallbacks":"default")"), std::string::npos);
    EXPECT_EQ(body.find("sk-test"), std::string::npos) << "the key is in the head only";

    wanted.model = "claude-haiku-5-5";
    EXPECT_EQ(treemd::core::ai::requestBody(wanted).find("fallbacks"), std::string::npos) << "this model has none";
    EXPECT_EQ(treemd::core::ai::requestHeaders(wanted).size(), 3u);

    const auto own = treemd::core::ai::ownInstruction("text", " Translate to English ");
    EXPECT_EQ(own.message, "<instruction>\nTranslate to English\n</instruction>\n\n<passage>\ntext\n</passage>");
    EXPECT_EQ(treemd::core::ai::correction("x", "My rules").system.substr(0, 8), "My rules");
    EXPECT_NO_THROW((void)treemd::core::ai::requestBody(treemd::core::ai::correction("broken \xff letter")));
}

TEST(Ai, TheAnswerComesInPieces)
{
    Server server({OK_HEAD + THINKING + delta("<tree-md-result>\\nAhoj, ") + delta("sv\\u011bte!\\n</tree-md-re") + delta("sult>") + END});
    std::string last;
    const auto result = core::ai::run(request(server), [&](const std::string& text) { last = text; }, GO);
    EXPECT_EQ(result.error, "");
    EXPECT_EQ(result.text, "Ahoj, světe!");
    EXPECT_EQ(last, "Ahoj, světe!");
    ASSERT_EQ(server.requests().size(), 1u);
    EXPECT_NE(server.requests()[0].find("x-api-key: sk-test\r\n"), std::string::npos);
    EXPECT_NE(server.requests()[0].find("anthropic-version: 2026-10-21\r\n"), std::string::npos);
}

TEST(Ai, ProblemsAreExplained)
{
    {
        Server server({failure("401 Unauthorized", "invalid x-api-key")});
        const auto result = treemd::core::ai::run(request(server), {}, GO);
        EXPECT_NE(result.error.find("API key was not accepted"), std::string::npos) << result.error;
        EXPECT_NE(result.error.find("invalid x-api-key"), std::string::npos);
    }
    {
        Server server({OK_HEAD + delta("half")});
        EXPECT_NE(core::ai::run(request(server), {}, GO).error.find("before the answer was complete"), std::string::npos);
    }
    {
        Server server({OK_HEAD + "data: {\"type\":\"message_delta\",\"delta\":{\"stop_reason\":\"refusal\"}}\n\ndata: {\"type\":\"message_stop\"}\n\n"});
        EXPECT_NE(core::ai::run(request(server), {}, GO).error.find("declined"), std::string::npos);
    }
    {
        Server server({OK_HEAD + delta("half") + "data: {\"type\":\"message_delta\",\"delta\":{\"stop_reason\":\"max_tokens\"}}\n\ndata: {\"type\":\"message_stop\"}\n\n"});
        EXPECT_NE(core::ai::run(request(server), {}, GO).error.find("cut off"), std::string::npos);
    }
    {
        Server server({OK_HEAD + "event: error\ndata: {\"type\":\"error\",\"error\":{\"type\":\"overloaded_error\",\"message\":\"Overloaded\"}}\n\n"});
        EXPECT_NE(treemd::core::ai::run(request(server), {}, GO).error.find("Overloaded"), std::string::npos);
    }
    auto plain = treemd::core::ai::correction("x");
    plain.url = "http://example.org/";
    EXPECT_FALSE(treemd::core::ai::run(plain, {}, GO).ok()) << "the key is never sent without encryption";
    plain.apiKey = "a\nb: c";
    EXPECT_FALSE(treemd::core::ai::run(plain, {}, GO).ok());
}

TEST(Ai, ABusyServerIsAskedAgain)
{
    Server server({failure("529 Overloaded", "busy"), OK_HEAD + delta("<tree-md-result>done</tree-md-result>") + END});
    EXPECT_EQ(treemd::core::ai::run(request(server), {}, GO).text, "done");
    EXPECT_EQ(server.requests().size(), 2u);
}

TEST(Ai, WorkCanBeCancelled)
{
    Server server({OK_HEAD + delta("half")}, true);
    std::mutex mutex;
    std::vector<std::function<void()>> posted;
    int calls = 0;
    const auto begin = std::chrono::steady_clock::now();
    auto job = treemd::core::ai::start(
        request(server),
        [&](std::function<void()> action) {
            const std::lock_guard lock(mutex);
            posted.push_back(std::move(action));
        },
        [&](const std::string&) { ++calls; }, [&](const treemd::core::ai::Result&) { ++calls; });
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    job.reset();
    for (int i = 0; i < 300; ++i)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        const std::lock_guard lock(mutex);
        if (!posted.empty())
            break;
    }
    const std::lock_guard lock(mutex);
    EXPECT_FALSE(posted.empty()) << "the thread has ended";
    for (const auto& action : posted)
        action();
    EXPECT_EQ(calls, 0) << "nobody is told any more";
    EXPECT_LT(std::chrono::steady_clock::now() - begin, std::chrono::seconds(4));
}

TEST(Ai, TheResultFitsIntoTheText)
{
    EXPECT_EQ(treemd::core::ai::fitted("Hello.\n", "\n  helo \n\n"), "\n  Hello. \n\n");
    EXPECT_EQ(treemd::core::ai::fitted("```markdown\n# Hello\n```", "# helo"), "# Hello");
    EXPECT_EQ(treemd::core::ai::fitted("```cpp\nint x;\n```", "```cpp\nint  x;\n```"), "```cpp\nint x;\n```") << "a block of code stays one";
}

TEST(Ai, ANewTextIsAskedForByTheInstruction)
{
    const treemd::core::ai::Place place{"Secret title", "before the place ", "after it"};
    auto request = treemd::core::ai::newText(" Write about horses ", place, false);
    EXPECT_EQ(request.message, "<instruction>\nWrite about horses\n</instruction>");
    EXPECT_EQ((request.system + request.message).find("Secret"), std::string::npos) << "nothing of the note is sent";
    EXPECT_EQ(request.system.find("block of code"), std::string::npos);
    request = treemd::core::ai::newText("Go on", place, true);
    EXPECT_EQ(request.message, "<instruction>\nGo on\n</instruction>\n\n<title>\nSecret title\n</title>\n\n<before>\nbefore the place \n</before>\n\n<after>\nafter it\n</after>");

    const auto toldOfCode = [](const std::string& before) { return treemd::core::ai::newText("x", {"", before, ""}, false).system.find("inside a block of code (cpp)") != std::string::npos; };
    EXPECT_TRUE(toldOfCode("text\n\n```cpp\n"));
    EXPECT_TRUE(toldOfCode("````cpp\nint x;\n```\n  in"));
    EXPECT_TRUE(toldOfCode("- a\n  ~~~ cpp\n  x")) << "in a list";
    EXPECT_FALSE(toldOfCode("```cpp")) << "still in the line of the fence";
    // The rest of that line belongs to the note, and so does a word that is no language.
    for (const std::string fence : {"```cpp project=Secret\n", "```Secret\n", "```{.cpp title=Secret}\n"})
    {
        const auto asked = treemd::core::ai::newText("x", {"", fence, ""}, false);
        EXPECT_EQ((asked.system + asked.message).find("ecret"), std::string::npos) << fence;
        EXPECT_NE(asked.system.find("inside a block of code"), std::string::npos) << fence;
    }
    EXPECT_FALSE(toldOfCode("```cpp\nint x;\n```\n"));
    EXPECT_FALSE(toldOfCode("```cpp\nint x;\n```"));
}

TEST(Ai, ANewTextLosesOnlyAFenceThatIsNotItsOwn)
{
    const treemd::core::ai::Place text{"", "a\n\n", ""}, code{"", "```cpp\n", "\n```\n"};
    EXPECT_EQ(treemd::core::ai::unwrapped("Hello\n", text), "Hello");
    EXPECT_EQ(treemd::core::ai::unwrapped("```cpp\nint x;\n```", text), "```cpp\nint x;\n```") << "a block of code was asked for";
    EXPECT_EQ(treemd::core::ai::unwrapped("```cpp\nint x;\n```", code), "int x;");
    EXPECT_EQ(treemd::core::ai::unwrapped("```markdown\n# A\n\n```cpp\nx\n```\n\nend\n```", text), "# A\n\n```cpp\nx\n```\n\nend");
    EXPECT_EQ(treemd::core::ai::unwrapped("```a\n1\n```\nand\n```b\n2\n```", code), "```a\n1\n```\nand\n```b\n2\n```") << "two blocks";
    EXPECT_EQ(treemd::core::ai::unwrapped("```cpp\nint x;", code), "```cpp\nint x;");
    EXPECT_EQ(treemd::core::ai::unwrapped("```", code), "```");
    EXPECT_EQ(treemd::core::ai::unwrapped("```cpp\n```", code), "");
}

TEST(Ai, ANewTextGetsTheRoomItNeeds)
{
    const auto whole = [](const std::string& before, const std::string& text, const std::string& after) { return before + treemd::core::ai::placed(text, {"", before, after}) + after; };
    EXPECT_EQ(whole("", "Hello.", ""), "Hello.");
    EXPECT_EQ(whole("One.", "Two.", "Three."), "One. Two. Three.");
    EXPECT_EQ(whole("One ", "two", " three"), "One two three");
    EXPECT_EQ(whole("(", "two", ")"), "(two)");
    EXPECT_EQ(whole("One", ", two", ""), "One, two");
    EXPECT_EQ(whole("k\u016f\u0148", "\u010dern\u00fd", "\u017elut\u00fd"), "k\u016f\u0148 \u010dern\u00fd \u017elut\u00fd");
    EXPECT_EQ(whole("One", "a\n\nb", "two"), "One\n\na\n\nb\n\ntwo");
    EXPECT_EQ(whole("One\n", "# A", "\ntwo"), "One\n\n# A\n\ntwo");
    EXPECT_EQ(whole("One\n\n", "a\n\nb", "\n\ntwo"), "One\n\na\n\nb\n\ntwo") << "there is enough";
    EXPECT_EQ(whole("\n", "- a\n- b", "\n"), "\n- a\n- b\n");
    EXPECT_EQ(whole("- a\n", "- b\n- c", "\n- d"), "- a\n- b\n- c\n- d") << "one list";
    EXPECT_EQ(whole("text\n", "| a |\n|---|", ""), "text\n\n| a |\n|---|");
    EXPECT_EQ(whole("```\na\n", "b\nc", "```\n"), "```\na\nb\nc\n```\n") << "no empty lines in code";
    EXPECT_EQ(whole("```\n", "b", "```\n"), "```\nb\n```\n") << "the fence stays in a line of its own";
    EXPECT_EQ(whole("```\nf(", "x", ")\n```\n"), "```\nf(x)\n```\n");
}

TEST(Ai, SettingsOfSeveralLinesAreKept)
{
    const auto file = std::filesystem::temp_directory_path() / ("treemd-config-" + treemd::core::utils::newUuid());
    treemd::core::Settings settings;
    settings.aiKey = "sk-ant-x";
    settings.aiEffort = "low";
    settings.aiCorrectionPrompt = "one\ntwo \\n three";
    for (int i = 0; i < 12; ++i)
        settings.rememberInstruction("instruction " + std::to_string(i));
    settings.rememberInstruction("instruction 5\nmore");
    settings.rememberInstruction("instruction 11");
    settings.rememberNewText("a text\nof two lines");
    settings.aiReadsNote = true;
    {
        treemd::core::AppConfig config(file);
        settings.write(config);
        EXPECT_TRUE(config.save());
    }
    const treemd::core::Settings read = treemd::core::Settings::read(treemd::core::AppConfig(file));
    EXPECT_EQ(read, settings);
    ASSERT_EQ(read.aiInstructions.size(), 10u);
    EXPECT_EQ(read.aiInstructions[0], "instruction 11");
    std::filesystem::remove(file);
}

TEST(Ai, ThePriceIsWorkedOutFromTheTokens)
{
    const std::string start = "data: {\"type\":\"message_start\",\"message\":{\"model\":\"claude-opus-5-6\",\"usage\":{\"input_tokens\":1000,\"output_tokens\":1}}}\n\n";
    const auto end = [](const std::string& usage) { return "data: {\"type\":\"message_delta\",\"delta\":{\"stop_reason\":\"end_turn\"},\"usage\":" + usage + "}\n\ndata: {\"type\":\"message_stop\"}\n\n"; };
    {
        treemd::core::ai::EventReader reader;
        reader.feed(start + delta("x") + end("{\"output_tokens\":500}"));
        const auto usage = reader.finish().usage;
        ASSERT_TRUE(usage.cost().has_value());
        EXPECT_NEAR(*usage.cost(), 0.014, 1e-9) << "1000 at 4 and 500 at 20 dollars for a million";
        EXPECT_EQ(usage.text(), "1000 tokens in, 500 out, about $0.0140 (claude-opus-5-6)");
    }
    {
        // Another model has taken over: every attempt has the price of its model.
        treemd::core::ai::EventReader reader;
        reader.feed(start + delta("x") +
                    end("{\"input_tokens\":1000,\"output_tokens\":300,\"iterations\":[{\"type\":\"message\",\"model\":\"claude-opus-5-6\",\"input_tokens\":1000,\"output_tokens\":100},"
                        "{\"type\":\"fallback_message\",\"model\":\"claude-opus-4-8\",\"input_tokens\":1000,\"output_tokens\":300}]}"));
        const auto usage = reader.finish().usage;
        EXPECT_NEAR(*usage.cost(), 0.006 + 0.0125, 1e-9);
        EXPECT_EQ(usage.text(), "2000 tokens in, 400 out, about $0.0185 (claude-opus-5-6, claude-opus-4-8)");
    }
    {
        treemd::core::ai::EventReader reader;
        reader.feed(start);
        EXPECT_FALSE(reader.finish().ok());
        EXPECT_FALSE(reader.finish().usage.attempts.empty()) << "what was not finished is paid for too";
    }
    EXPECT_EQ((treemd::core::ai::Usage{{{"claude-new-9", 10, 20, 0, 0}}}.text()), "10 tokens in, 20 out, price not known (claude-new-9)");
    EXPECT_EQ((treemd::core::ai::Usage{{{"claude-haiku-5-5", 100, 100, 0, 0}}}.text()), "100 tokens in, 100 out, less than $0.0001 (claude-haiku-5-5)");
    EXPECT_NEAR(*(treemd::core::ai::Usage{{{"claude-haiku-5-5", 200'000, 1000, 0, 0}}}.cost()), 0.1 + 0.0025, 1e-9);
    EXPECT_NEAR(*(treemd::core::ai::Usage{{{"claude-haiku-4-5-20251001", 1000, 0, 0, 0}}}.cost()), 0.001, 1e-9);
    EXPECT_EQ(treemd::core::ai::Usage{}.text(), "");
}

TEST(Ai, WhatStandsAroundTheResultIsLeftOut)
{
    // A model that thinks aloud, names the marks, writes a draft, and only then gives the result.
    const std::string answer = "<passage> is the wrapper; the instruction says translate. The result goes into <tree-md-result>.\n\n\"A draft.\"\n\nKeep the meaning.\n\n"
                               "<tree-md-result>\nThe translated text.\n\nWith two paragraphs.\n</tree-md-result>\nI hope this helps!";
    EXPECT_EQ(treemd::core::ai::resultIn(answer), "The translated text.\n\nWith two paragraphs.");
    EXPECT_EQ(treemd::core::ai::resultIn("just some words"), std::nullopt);
    EXPECT_EQ(treemd::core::ai::resultIn("<tree-md-result>never closed"), std::nullopt);

    EXPECT_EQ(treemd::core::ai::partOfResult("I am thinking"), "") << "nothing of that is shown";
    EXPECT_EQ(treemd::core::ai::partOfResult("x <tree-md-result>\nThe tr"), "The tr");
    EXPECT_EQ(treemd::core::ai::partOfResult("x <tree-md-result>\nDone\n</tree-m"), "Done");

    Server server({OK_HEAD + delta("Here is my answer without any marks.") + END});
    const auto result = treemd::core::ai::run(request(server), {}, GO);
    EXPECT_FALSE(result.ok()) << "rather nothing than words that do not belong into the note";
    EXPECT_EQ(result.text, "");
}
