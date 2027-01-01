#pragma once

#include <atomic>
#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <vector>

/// Asks a server. Nothing is told to it but what the question has, and the name "tree-md".
namespace treemd::core::http
{
    struct Question
    {
        std::string address;
        std::vector<std::string> headers;
        bool encryptedOnly = true;      ///< https:// alone, also after the server has sent us on
        std::size_t most = 1024 * 1024; ///< bytes of an answer; a longer one is an error
        std::string method = "GET";
        std::string body = {};
        bool follows = true;  ///< goes where the server sends us on. Not with a key in the headers: it is for one server only
        /// Seconds without a single byte after which it is given up; as long as something is moving it may take its time. 0: it has a
        /// minute for all.
        long silence = 0;
    };
    struct Answer
    {
        long status = 0;
        std::string body;
        std::string error; ///< why there is no answer
        long retryAfter = 0; ///< seconds after which the server wants to be asked again; 0 if it does not say
    };
    /// Waits for the answer, so it is for a thread of its own. Ends soon after @p cancelled is set.
    [[nodiscard]] Answer ask(const Question& question, const std::atomic<bool>& cancelled);
    /// Several questions to one server, for one thread at a time: the connection stays open between them.
    class Session
    {
    public:
        Session();
        ~Session();
        Session(const Session&) = delete;
        Session& operator=(const Session&) = delete;
        [[nodiscard]] Answer ask(const Question& question, const std::atomic<bool>& cancelled);

    private:
        void* handle_; ///< a CURL*
    };
    /// Asks without waiting. @p then gets the answer in a thread of its own.
    void inBackground(Question question, std::shared_ptr<const std::atomic<bool>> cancelled, std::function<void(Answer)> then);

    /// Something that a thread asks for. When it is destroyed, the answer is not wanted any more.
    class Job
    {
    public:
        virtual ~Job() = default;
    };
}
