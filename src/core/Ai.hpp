#pragma once

#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

/// Work on a piece of text by a model of the Claude API of Anthropic. There is no official library of the API for C++, so
/// the requests are made here: POST /v1/messages, with the answer as a stream of events.
namespace treemd::ai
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
    /// The instructions for correcting a text; the user can replace them in the settings.
    extern const char* const CORRECTION_PROMPT;

    struct Request
    {
        std::string apiKey, model = DEFAULT_MODEL, effort = DEFAULT_EFFORT;
        std::string system;  ///< the instructions
        std::string message; ///< what they are about
        std::string url = "https://api.anthropic.com/v1/messages";
    };
    /// Corrects the language of @p text by the instructions @p prompt; those of CORRECTION_PROMPT if it is empty.
    [[nodiscard]] Request correction(const std::string& text, const std::string& prompt = {});
    /// Does with @p text what the user has written in @p instruction.
    [[nodiscard]] Request ownInstruction(const std::string& text, const std::string& instruction);

    [[nodiscard]] std::string requestBody(const Request& request);
    [[nodiscard]] std::vector<std::string> requestHeaders(const Request& request);

    struct Result
    {
        std::string text;
        std::string error; ///< what went wrong, for the user; empty if all is well
        [[nodiscard]] bool ok() const { return error.empty(); }
    };

    /// Reads the events of an answer as they come, in pieces of any size.
    class EventReader
    {
    public:
        void feed(std::string_view piece);
        /// After the last piece: the whole text, or why there is none. A text that is not complete is an error.
        [[nodiscard]] Result finish() const;
        [[nodiscard]] const std::string& text() const { return text_; }

    private:
        void event(const std::string& data);
        std::string line_, text_, error_, stopReason_;
        bool complete_ = false;
    };
    /// What an answer with an HTTP status other than 200 means.
    [[nodiscard]] std::string errorMessage(long status, std::string_view body);

    /// The result with the blanks and line breaks around it that the text had, and without tags or a fence of code that
    /// the model has put around it although the text had none.
    [[nodiscard]] std::string fitted(const std::string& result, const std::string& text);

    /// Sends the request and waits. @p progress gets the text so far; @p cancelled ends the work when it becomes true.
    [[nodiscard]] Result run(const Request& request, const std::function<void(const std::string& text)>& progress, const std::atomic<bool>& cancelled);

    /// Work that goes on in a thread of its own. Destroying the object cancels it.
    class Job
    {
    public:
        virtual ~Job() = default;
    };
    /// Runs a request without waiting. @p post carries the calls of @p progress and @p done over to the thread of the user
    /// interface; none of them comes any more after the job was destroyed there.
    [[nodiscard]] std::unique_ptr<Job> start(const Request& request, std::function<void(std::function<void()>)> post, std::function<void(const std::string& text)> progress,
                                             std::function<void(const Result&)> done);
}
