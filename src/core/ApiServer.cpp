#include "core/ApiServer.hpp"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <fstream>
#include <mutex>
#include <ostream>
#include <stdexcept>
#include <thread>

#include <httplib.h>

#include "core/Settings.hpp"
#include "core/Util.hpp"

namespace treemd::api
{
    namespace
    {
        constexpr const char* HOST = "127.0.0.1";
        constexpr auto LONGEST_WAIT = std::chrono::seconds(30); ///< for the thread of the notes to begin with a request

        /// What the threads of the connections and that of the notes share.
        struct Shared
        {
            std::mutex mutex;
            std::condition_variable news;
            bool stopped = false;
        };
        struct Call
        {
            Request request;
            Token token;
            std::optional<Response> response;
            bool begun = false, givenUp = false;
        };

        void put(const Response& response, httplib::Response& to)
        {
            to.status = response.status;
            if (!response.revision.empty())
                to.set_header("ETag", "\"" + response.revision + "\"");
            if (!response.location.empty())
                to.set_header("Location", ROOT + response.location);
            if (!response.allow.empty())
                to.set_header("Allow", response.allow);
            if (response.status == 401)
                to.set_header("WWW-Authenticate", "Bearer");
            if (response.file.empty())
            {
                if (!response.body.empty())
                    to.set_content(response.body, "application/json");
                return;
            }
            const auto file = std::make_shared<std::ifstream>(response.file, std::ios::binary);
            file->seekg(0, std::ios::end);
            const auto size = file->tellg();
            if (!*file || size < 0)
                return put(failure(404, "file_missing", "The file of this attachment cannot be read."), to);
            // A browser must not take it for a page of this address.
            std::string name;
            for (const char c : response.fileName)
                if (std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '.' || c == '-' || c == '_')
                    name += c;
                else
                {
                    char code[4];
                    std::snprintf(code, sizeof code, "%%%02X", static_cast<unsigned>(static_cast<unsigned char>(c)));
                    name += code;
                }
            to.set_header("Content-Disposition", "attachment; filename*=UTF-8''" + name);
            if (size == 0)
                return to.set_content("", "application/octet-stream");
            // Read piece by piece and not mapped into the memory: the user may change the file meanwhile.
            to.set_content_provider(static_cast<std::size_t>(size), "application/octet-stream", [file](std::size_t offset, std::size_t length, httplib::DataSink& sink) {
                char piece[65536];
                file->clear();
                file->seekg(static_cast<std::streamoff>(offset));
                file->read(piece, static_cast<std::streamsize>(std::min(length, sizeof piece)));
                return file->gcount() > 0 && sink.write(piece, static_cast<std::size_t>(file->gcount()));
            });
        }

        /// Whether a request is meant for this computer. A page in a browser could reach us by a name of its own that suddenly
        /// leads to 127.0.0.1; then that name stands here.
        bool isLocal(const std::string& host)
        {
            const std::string name = foldCase(host.substr(0, host.rfind(':')));
            return name == HOST || name == "localhost";
        }
    }

    struct Server::Impl
    {
        std::shared_ptr<Shared> shared = std::make_shared<Shared>();
        std::vector<Token> tokens;
        Post post;
        Answer answer;
        httplib::Server http;
        std::thread thread;
        int port = 0;

        [[nodiscard]] static std::string behindRoot(const std::string& path) { return startsWith(path, ROOT) ? path.substr(std::string_view(ROOT).size()) : std::string(); }

        /// Refuses who may not come in, before anything of the body is read.
        bool isRefused(const httplib::Request& request, httplib::Response& response) const
        {
            const std::string secret = httplib::get_bearer_token_auth(request);
            if (!isLocal(request.get_header_value("Host")))
                put(failure(403, "wrong_host", "Requests have to go to 127.0.0.1 or localhost."), response);
            else if (request.method == "OPTIONS" && request.has_header("Access-Control-Request-Method"))
            {
                // A browser asks before it lets a page send the token. Nothing is told that would need one.
                response.status = 204;
                response.set_header("Access-Control-Allow-Methods", "GET, POST, PATCH, DELETE");
                response.set_header("Access-Control-Allow-Headers", "Authorization, Content-Type, If-Match");
                response.set_header("Access-Control-Allow-Private-Network", "true");
                response.set_header("Access-Control-Max-Age", "600");
            }
            else if (const Token* token = tokenOf(tokens, secret); token == nullptr)
                put(failure(401, "no_token", "The header 'Authorization: Bearer <token>' is missing, or its token is not known."), response);
            else if (isChange(request.method, behindRoot(request.path)) && token->access != Access::Write)
                put(failure(403, "read_only", "This token may only read."), response);
            else
                return false;
            return true;
        }

        void handle(const httplib::Request& from, httplib::Response& to, std::string body)
        {
            const Token* token = tokenOf(tokens, httplib::get_bearer_token_auth(from));
            const std::string root = ROOT;
            if (token == nullptr || !startsWith(from.path, root) || (from.path.size() > root.size() && from.path[root.size()] != '/'))
                return put(failure(404, "not_found", "All addresses begin with " + root + "."), to);
            const auto call = std::make_shared<Call>();
            call->token = *token;
            call->request = {from.method, from.path.substr(root.size()), {}, std::move(body), from.get_header_value("If-Match")};
            for (const auto& [name, value] : from.params)
                call->request.query.emplace(name, value);

            const auto refuse = [&to] { put(failure(503, "busy", "Tree MD is busy or about to end. Try again later."), to); };
            std::unique_lock lock(shared->mutex);
            if (shared->stopped)
                return refuse(); // where the call would go may be gone
            post([call, shared = shared, answer = &answer] {
                {
                    const std::lock_guard beginning(shared->mutex);
                    if (shared->stopped || call->givenUp)
                        return; // the server may not be there any more
                    call->begun = true;
                }
                Response response = (*answer)(call->request, call->token);
                const std::lock_guard ending(shared->mutex);
                call->response = std::move(response);
                shared->news.notify_all();
            });
            const auto finished = [&] { return shared->stopped || call->response; };
            shared->news.wait_for(lock, LONGEST_WAIT, [&] { return finished() || call->begun; });
            if (call->begun)
                shared->news.wait(lock, finished); // it must not be done after we have said that it was not
            call->givenUp = true;
            if (call->response)
                put(*call->response, to);
            else
                refuse();
        }
    };

    Server::Server(int port, std::vector<Token> tokens, Post post, Answer answer) : impl_(std::make_unique<Impl>())
    {
        impl_->tokens = std::move(tokens);
        impl_->post = std::move(post);
        impl_->answer = std::move(answer);
        auto& http = impl_->http;
        // The usual options of the library let several programs have the same port. Another one could take our requests then.
        http.set_socket_options([](socket_t socket) {
            const int on = 1;
#if defined(_WIN32)
            (void)setsockopt(socket, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&on), sizeof on);
#else
            (void)setsockopt(socket, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on); // right after a restart, but not together
#endif
        });
        http.new_task_queue = [] { return new httplib::ThreadPool(4, 32); }; // browsers hold connections on which they say nothing
        http.set_keep_alive_max_count(1); // a connection that waits would keep a thread
        http.set_read_timeout(5);
        http.set_write_timeout(5);
        http.set_payload_max_length(MOST_FILE);
        // Any page may ask, such as tree-md-web, but only one that was given a token is answered: a browser sends none by itself.
        http.set_default_headers({{"Cache-Control", "no-store"}, {"X-Content-Type-Options", "nosniff"}, {"Access-Control-Allow-Origin", "*"}, {"Access-Control-Expose-Headers", "ETag, Location, Content-Disposition"}});
        http.set_pre_routing_handler([impl = impl_.get()](const httplib::Request& request, httplib::Response& response) {
            return impl->isRefused(request, response) ? httplib::Server::HandlerResponse::Handled : httplib::Server::HandlerResponse::Unhandled;
        });
        const auto plain = [impl = impl_.get()](const httplib::Request& request, httplib::Response& response) { impl->handle(request, response, {}); };
        // The body as it is, whatever its type: "curl -d" says that it is a form.
        const auto withBody = [impl = impl_.get()](const httplib::Request& request, httplib::Response& response, const httplib::ContentReader& read) {
            if (request.is_multipart_form_data())
                return put(failure(415, "bad_request", "Send the content itself, not a form."), response);
            std::string body;
            if (read([&body](const char* data, std::size_t length) {
                    body.append(data, length);
                    return body.size() <= MOST_FILE;
                }))
                impl->handle(request, response, std::move(body));
            else if (response.status < 400)
                response.status = 400;
        };
        http.Get(".*", plain);
        http.Post(".*", withBody);
        http.Put(".*", withBody);
        http.Patch(".*", withBody);
        http.Delete(".*", withBody);
        // What the library refuses by itself.
        http.set_error_handler([](const httplib::Request&, httplib::Response& response) {
            if (response.body.empty())
                response.set_content(failure(response.status, response.status == 413 ? "too_large" : response.status == 404 ? "not_found" : "bad_request", httplib::status_message(response.status)).body, "application/json");
        });
        http.set_exception_handler([](const httplib::Request&, httplib::Response& response, const std::exception_ptr&) { put(failure(500, "failed", "Something went wrong."), response); });

        impl_->port = port == 0 ? http.bind_to_any_port(HOST) : http.bind_to_port(HOST, port) ? port : -1;
        if (impl_->port <= 0)
            throw std::runtime_error("The port " + std::to_string(port) + " cannot be used. Perhaps another program has it, or another Tree MD.");
        impl_->thread = std::thread([&http] { http.listen_after_bind(); });
        http.wait_until_ready();
    }

    Server::~Server()
    {
        {
            const std::lock_guard lock(impl_->shared->mutex);
            impl_->shared->stopped = true;
        }
        impl_->shared->news.notify_all();
        impl_->http.stop(); // gives the port back
        // A program that is connected and says nothing would keep us for seconds. What its thread uses stays until it ends.
        std::thread([impl = std::move(impl_)] { impl->thread.join(); }).detach();
    }

    int Server::port() const { return impl_->port; }
    std::string Server::address() const { return std::string("http://") + HOST + ":" + std::to_string(impl_->port) + ROOT; }

    void serve(const std::filesystem::path& directory, int port, const std::vector<Token>& tokens, const std::atomic<bool>& stop, std::ostream& out)
    {
        if (tokens.empty())
            throw std::runtime_error("There is no token yet. Make one in the settings of Tree MD, or with: tree-md --new-token <name> [write]");
        // Nothing is made or upgraded without the user seeing it.
        switch (Vault::look(directory).kind)
        {
        case VaultState::Kind::Ready: break;
        case VaultState::Kind::Older: throw std::runtime_error("This vault has the format of an older version. Open it in Tree MD first, which upgrades it.");
        case VaultState::Kind::Newer: throw std::runtime_error("This vault was written by a newer version of Tree MD.");
        case VaultState::Kind::Foreign: throw std::runtime_error("The database in this directory is not one of Tree MD, or it is damaged.");
        case VaultState::Kind::Missing: throw std::runtime_error("There is no vault in this directory.");
        }
        Vault vault(directory);
        const Settings settings = Settings::read(AppConfig());
        vault.store().setHistoryRules(settings.historyMinutes, settings.historyCount);

        // This thread is that of the notes.
        std::mutex mutex;
        std::condition_variable news;
        std::deque<std::function<void()>> calls;
        const Server server(
            port, tokens,
            [&](std::function<void()> call) {
                const std::lock_guard lock(mutex);
                calls.push_back(std::move(call));
                news.notify_one();
            },
            [&vault](const Request& request, const Token& token) { return answer(vault, request, token.access); });
        out << "tree-md: the notes in " << vault.directory().string() << " are at " << server.address() << std::endl;
        while (!stop)
        {
            std::unique_lock lock(mutex);
            // A signal cannot wake us, so we look now and then.
            if (!news.wait_for(lock, std::chrono::milliseconds(200), [&] { return !calls.empty(); }))
                continue;
            const auto call = std::move(calls.front());
            calls.pop_front();
            lock.unlock();
            call();
        }
    }
}
