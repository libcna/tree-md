#pragma once

#include <atomic>
#include <functional>
#include <iosfwd>
#include <memory>
#include <vector>

#include "core/Api.hpp"

namespace treemd::api
{
    /// Lets programs on this computer, and only those, send requests by HTTP. The connections are handled in threads of the
    /// server, but every request is answered in the thread that the notes belong to.
    class Server
    {
    public:
        /// Has a call done soon in the thread of the notes. It may be asked for from any thread.
        using Post = std::function<void(std::function<void()>)>;
        using Answer = std::function<Response(const Request& request, const Token& token)>;

        /// Begins at once. With port 0 the system chooses one. Throws std::runtime_error if the port is taken.
        Server(int port, std::vector<Token> tokens, Post post, Answer answer);
        /// To be called in the thread of the notes. No request is answered any more, and nothing that was given to the
        /// constructor is called.
        ~Server();
        Server(const Server&) = delete;
        Server& operator=(const Server&) = delete;

        [[nodiscard]] int port() const;
        /// "http://127.0.0.1:8737/api/v1"
        [[nodiscard]] std::string address() const;

    private:
        struct Impl;
        std::unique_ptr<Impl> impl_;
    };

    /// tree-md --serve: the same without a window, until @p stop becomes true. Throws std::runtime_error or ModelError if the
    /// vault is not there, is open in another program or would have to be upgraded first.
    void serve(const std::filesystem::path& vault, int port, const std::vector<Token>& tokens, const std::atomic<bool>& stop, std::ostream& out);
}
