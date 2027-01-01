#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "treemd/core/Http.hpp"

/// What Tree MD needs of the interface of GitHub: files, commits and branches of one repository. No program git is needed.
/// https://docs.github.com/en/rest/git
namespace treemd::core::github
{
    inline constexpr const char* SERVER = "https://api.github.com";

    /// "owner/name" of an address as it is copied from the browser or from a page of GitHub; nothing if it is none.
    [[nodiscard]] std::optional<std::string> repositoryOf(std::string_view address);

    /// What GitHub has refused, or why it cannot be reached, in words for the user.
    class Failure : public std::runtime_error
    {
    public:
        Failure(const std::string& message, long status) : std::runtime_error(message), status_(status) {}
        [[nodiscard]] long status() const { return status_; } ///< 0 if there was no answer

    private:
        long status_;
    };
    /// Is thrown when the user does not want to wait any more.
    struct Cancelled
    {
    };

    /// How a question gets to the server.
    using Ask = std::function<http::Answer(const http::Question&, const std::atomic<bool>&)>;
    /// http::Session, for one thread at a time.
    [[nodiscard]] Ask askServer();
    /// What askServer() gives instead if it is not empty: the tests have a server of their own.
    extern Ask otherServer;

    /// How long to wait before a question is asked again; three times as long the next time.
    extern std::chrono::milliseconds pause;

    struct File
    {
        std::string path;
        std::string hash;
        std::uint64_t size = 0;
    };
    /// A file for a commit: one that GitHub has already, or a text.
    struct NewFile
    {
        std::string path;
        std::string hash;
        std::string text = {}; ///< if there is no hash
    };

    /// All functions wait for the answer, so they are for a thread of their own. They throw Failure and Cancelled.
    class Repository
    {
    public:
        /// @p cancelled has to exist as long as this.
        Repository(std::string name, std::string token, Ask ask, const std::atomic<bool>& cancelled);

        struct Description
        {
            bool isPrivate = false;
            std::string branch; ///< the usual one, such as "main"
        };
        [[nodiscard]] Description describe();
        /// The commit at the end of a branch; nothing if there is no such branch, as in an empty repository.
        [[nodiscard]] std::optional<std::string> commitOf(const std::string& branch);
        [[nodiscard]] std::string treeOf(const std::string& commit);
        /// The files of a commit or a tree, those in its folders included.
        [[nodiscard]] std::vector<File> files(const std::string& tree);
        [[nodiscard]] std::string read(const std::string& hash);

        /// The first commit of an empty repository, which can be made in this way only.
        void begin(const std::string& path, const std::string& text, const std::string& message);
        /// These three only store something; nobody sees it before a branch leads to it. They give its hash.
        [[nodiscard]] std::string addText(const std::string& text);
        [[nodiscard]] std::string addTree(const std::vector<NewFile>& files, const std::string& base = {});
        [[nodiscard]] std::string addCommit(const std::string& message, const std::string& tree, const std::vector<std::string>& parents);

        /// False if there is a branch of this name already.
        [[nodiscard]] bool addBranch(const std::string& name, const std::string& commit);
        /// Lets a branch lead to a commit that follows its present one. False if it leads elsewhere meanwhile: nothing is replaced then.
        [[nodiscard]] bool moveBranch(const std::string& name, const std::string& commit);
        void removeBranch(const std::string& name);
        /// The names of the branches that begin so.
        [[nodiscard]] std::vector<std::string> branches(const std::string& start);

    private:
        /// Asks once more if the server is busy or the connection breaks, unless @p isOnce.
        [[nodiscard]] http::Answer ask(const std::string& method, const std::string& path, const std::string& body = {}, bool isOnce = false, bool isRaw = false);
        [[noreturn]] void refuse(const http::Answer& answer) const;
        void wait(std::chrono::milliseconds time) const;
        std::string name_, token_;
        Ask ask_;
        const std::atomic<bool>& cancelled_;
    };
}
