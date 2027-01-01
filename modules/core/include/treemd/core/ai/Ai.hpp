#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

/// Work on a piece of text by a model of the Claude API of Anthropic. There is no official library of the API for C++, so
/// the requests are made here: POST /v1/messages, with the answer as a stream of events.
namespace treemd::core::ai
{
    struct Model
    {
        const char* id;
        const char* name;
    };
    /// The models that are offered; any other identifier can be typed.
    inline constexpr Model MODELS[] = {{"claude-opus-5-6", "Claude Opus 5.6"}, {"claude-sonnet-5-6", "Claude Sonnet 5.6"}, {"claude-haiku-5-5", "Claude Haiku 5.5"}, {"claude-fable-5-2", "Claude Fable 5.2"}};
    inline constexpr const char* DEFAULT_MODEL = "claude-opus-5-6";
    /// How thoroughly the model works, from quick and cheap to slow and expensive.
    inline constexpr const char* EFFORTS[] = {"low", "medium", "high", "xhigh", "max"};
    inline constexpr const char* DEFAULT_EFFORT = "medium";
    struct Choice
    {
        std::string model, effort;
        friend bool operator==(const Choice&, const Choice&) = default;
    };
    /// The instructions for correcting a text; the user can replace them in the settings.
    extern const char* const CORRECTION_PROMPT;

    struct ToolAnswer
    {
        std::string text;
        bool isError = false;
    };
    /// Uses a tool; its input is JSON. What has the same @p turn was asked for at once, before Claude saw any of the answers.
    using ToolUse = std::function<ToolAnswer(int turn, const std::string& tool, const std::string& input)>;

    struct Request
    {
        std::string apiKey, model = DEFAULT_MODEL, effort = DEFAULT_EFFORT;
        std::string system;  ///< the instructions
        std::string message; ///< what they are about
        /// A conversation in place of @p message, as the API wants it in JSON, and the tools that Claude can use in it. The
        /// answer is not looked through for marks then, and may be the wish to use tools.
        std::string messages, tools;
        std::string url = "https://api.anthropic.com/v1/messages";

        /// Claude Code, a program on this computer, that works on the request in place of the API. It keeps the conversation
        /// with its tools itself: @p message has what was said before, @p messages is not used, and each use of one of the
        /// @p tools comes here, in the thread of the user interface. See AiAgent.hpp.
        std::string program;
        ToolUse useTool;
        /// The pages of PDFs that the user has added to the conversation, as a list of blocks in JSON. They come before @p message.
        std::string documents;
        int mostTurns = 0; ///< of a conversation
    };
    /// Corrects the language of @p text by the instructions @p prompt; those of CORRECTION_PROMPT if it is empty.
    [[nodiscard]] Request correction(const std::string& text, const std::string& prompt = {});
    /// Does with @p text what the user has written in @p instruction.
    [[nodiscard]] Request ownInstruction(const std::string& text, const std::string& instruction);
    /// The place in a note where a new text is to stand.
    struct Place
    {
        std::string title, before, after;
    };
    /// Writes a new text as the user says in @p instruction. Of the note, only the language of the code is told, if the
    /// place is in a block of code; with @p readsNote the title and the text are sent too, so that the new text fits in.
    [[nodiscard]] Request newText(const std::string& instruction, const Place& place, bool readsNote);

    [[nodiscard]] std::string requestBody(const Request& request);
    [[nodiscard]] std::vector<std::string> requestHeaders(const Request& request);

    /// What a request has used. The API tells the tokens and not the price, so that is worked out here.
    struct Usage
    {
        /// One for the model that was asked, and more if it has handed the request over to another one.
        struct Attempt
        {
            std::string model;
            std::int64_t input = 0, output = 0;          ///< tokens; what the model thinks counts as output
            std::int64_t cacheWritten = 0, cacheRead = 0; ///< further tokens of the input, with prices of their own
            bool byPlan = false; ///< it counts towards the limits of a Claude plan and has no price of its own
        };
        std::vector<Attempt> attempts;

        /// In US dollars by the list of prices of 2026-12-23, without what goes by a plan; nothing if a model is not in it.
        [[nodiscard]] std::optional<double> cost() const;
        /// "1234 tokens in, 567 out, about $0.0163 (claude-opus-5-6)"; empty if nothing is known.
        [[nodiscard]] std::string text() const;
    };

    struct Result
    {
        std::string text;
        std::string error; ///< what went wrong, for the user; empty if all is well
        Usage usage;       ///< also of an answer that cannot be used
        std::string content = {}; ///< in a conversation: the whole answer in JSON, as it has to be sent back with the next request
        bool wantsTools = false;  ///< in a conversation: it goes on with the results of the tools that the content names
        [[nodiscard]] bool ok() const { return error.empty(); }
    };

    /// A model may think aloud in its answer whatever it is told. So it has to put the result between two marks, and only
    /// what stands there is taken.
    inline constexpr const char* RESULT_BEGIN = "<tree-md-result>";
    inline constexpr const char* RESULT_END = "</tree-md-result>";
    /// What stands between the last pair of marks; nothing if there is none.
    [[nodiscard]] std::optional<std::string> resultIn(std::string_view answer);
    /// The same for an answer that is still being written: what is known of the result so far.
    [[nodiscard]] std::string partOfResult(std::string_view answer);

    /// Reads the events of an answer as they come, in pieces of any size.
    class EventReader
    {
    public:
        explicit EventReader(bool conversation = false) : conversation_(conversation) {}
        void feed(std::string_view piece);
        /// After the last piece: the result, or why there is none. An answer that is not complete is an error.
        [[nodiscard]] Result finish() const;
        /// The answer as it came, with all that the model has written around the result.
        [[nodiscard]] const std::string& text() const { return text_; }

    private:
        void event(const std::string& data);
        [[nodiscard]] Result outcome() const;
        [[nodiscard]] Result conversationOutcome() const;
        [[nodiscard]] std::string content() const;
        /// A part of the answer: a text, a thought, the use of a tool.
        struct Part
        {
            std::string type, head;                  ///< as it began, in JSON
            std::string text, thinking, signature, input; ///< what came for it in pieces
        };
        std::vector<Part> parts_;
        bool conversation_;
        [[nodiscard]] Usage usage() const;
        std::string line_, text_, error_, stopReason_;
        Usage::Attempt last_;                  ///< of the model that has given the answer
        std::vector<Usage::Attempt> attempts_; ///< all of them, if the answer names them
        bool complete_ = false;
    };
    /// What an answer with an HTTP status other than 200 means.
    [[nodiscard]] std::string errorMessage(long status, std::string_view body);

    /// The result with the blanks and line breaks around it that the text had, and without a fence of code that the model has
    /// put around it although the text had none.
    [[nodiscard]] std::string fitted(const std::string& result, const std::string& text);
    /// A new text without a fence that does not belong to it: one that says "markdown", or any in a block of code.
    [[nodiscard]] std::string unwrapped(const std::string& result, const Place& place);
    /// A new text with the blanks or line breaks that it needs at its place: paragraphs, lists and the like get lines of their own.
    [[nodiscard]] std::string placed(const std::string& text, const Place& place);

    /// Sends the request to the API and waits. @p progress gets the text so far; @p cancelled ends the work when it becomes true.
    [[nodiscard]] Result run(const Request& request, const std::function<void(const std::string& text)>& progress, const std::atomic<bool>& cancelled);

    /// Work that goes on in a thread of its own. Destroying the object cancels it.
    class Job
    {
    public:
        virtual ~Job() = default;
    };
    /// Runs a request without waiting, by the API or by the program that it names. @p post carries the calls of @p progress and @p done over to the thread of the user
    /// interface; none of them comes any more after the job was destroyed there.
    [[nodiscard]] std::unique_ptr<Job> start(const Request& request, std::function<void(std::function<void()>)> post, std::function<void(const std::string& text)> progress,
                                             std::function<void(const Result&)> done);
}
