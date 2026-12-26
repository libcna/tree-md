#pragma once

#include <atomic>
#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <vector>

/// Reads something public from a server. Nothing is told to it but the address and the name "tree-md".
namespace treemd::http
{
    struct Question
    {
        std::string address;
        std::vector<std::string> headers;
        bool encryptedOnly = true;      ///< https:// alone, also after the server has sent us on
        std::size_t most = 1024 * 1024; ///< bytes of an answer; a longer one is an error
    };
    struct Answer
    {
        long status = 0;
        std::string body;
        std::string error; ///< why there is no answer
    };
    /// Waits for the answer, so it is for a thread of its own. Ends soon after @p cancelled is set.
    [[nodiscard]] Answer get(const Question& question, const std::atomic<bool>& cancelled);
    /// Asks without waiting. @p then gets the answer in a thread of its own; in a browser, where there is none, between two frames.
    void inBackground(Question question, std::shared_ptr<const std::atomic<bool>> cancelled, std::function<void(Answer)> then);

    /// Something that a thread asks for. When it is destroyed, the answer is not wanted any more.
    class Job
    {
    public:
        virtual ~Job() = default;
    };
}
