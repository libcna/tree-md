// How a request of ai:: gets to the server and back: libcurl, in a thread.
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <future>
#include <mutex>
#include <thread>

#include <curl/curl.h>

#include "treemd/core/ai/Ai.hpp"
#include "treemd/core/ai/AiAgent.hpp"
#include "treemd/core/utils/Utils.hpp"

namespace treemd::core::ai
{
    using namespace treemd::core::utils;

    namespace
    {
        struct Transfer
        {
            CURL* handle = nullptr;
            EventReader reader{false};
            bool conversation = false;
            std::string failure; ///< the body of an answer that is no stream
            const std::function<void(const std::string&)>* progress = nullptr;
            const std::atomic<bool>* cancelled = nullptr;
        };

        std::size_t receive(char* data, std::size_t size, std::size_t count, void* user)
        {
            auto& transfer = *static_cast<Transfer*>(user);
            const std::string_view piece(data, size * count);
            long status = 0;
            curl_easy_getinfo(transfer.handle, CURLINFO_RESPONSE_CODE, &status);
            if (status != 200)
            {
                if (transfer.failure.size() < 64 * 1024)
                    transfer.failure += piece;
                return piece.size();
            }
            const std::size_t before = transfer.reader.text().size();
            transfer.reader.feed(piece);
            if (*transfer.progress && transfer.reader.text().size() != before)
                (*transfer.progress)(transfer.conversation ? transfer.reader.text() : partOfResult(transfer.reader.text()));
            return piece.size();
        }

        int watch(void* user, curl_off_t, curl_off_t, curl_off_t, curl_off_t) { return static_cast<Transfer*>(user)->cancelled->load() ? 1 : 0; }

        bool waitFor(std::chrono::seconds time, const std::atomic<bool>& cancelled)
        {
            for (auto passed = std::chrono::milliseconds(0); passed < time; passed += std::chrono::milliseconds(100))
            {
                if (cancelled)
                    return false;
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
            return !cancelled;
        }
    }

    Result run(const Request& request, const std::function<void(const std::string&)>& progress, const std::atomic<bool>& cancelled)
    {
        static std::once_flag once;
        std::call_once(once, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
        if (request.apiKey.find_first_of("\r\n") != std::string::npos)
            return {{}, "The API key has a line break in it. Check it in the settings.", {}};

        const std::string body = requestBody(request);
        for (int attempt = 0;; ++attempt)
        {
            Transfer transfer;
            transfer.handle = curl_easy_init();
            if (transfer.handle == nullptr)
                return {{}, "The connection cannot be made.", {}};
            transfer.conversation = !request.messages.empty();
            transfer.reader = EventReader(transfer.conversation);
            transfer.progress = &progress;
            transfer.cancelled = &cancelled;
            curl_slist* headers = nullptr;
            for (const auto& header : requestHeaders(request))
                headers = curl_slist_append(headers, header.c_str());
            char reason[CURL_ERROR_SIZE] = "";
            CURL* const handle = transfer.handle;
            curl_easy_setopt(handle, CURLOPT_URL, request.url.c_str());
            // The key and the text go over an encrypted connection only, except to this machine itself.
            curl_easy_setopt(handle, CURLOPT_PROTOCOLS_STR, startsWith(request.url, "http://127.0.0.1:") ? "http" : "https");
            curl_easy_setopt(handle, CURLOPT_FOLLOWLOCATION, 0L);
#if defined(_WIN32)
            curl_easy_setopt(handle, CURLOPT_SSL_OPTIONS, static_cast<long>(CURLSSLOPT_NATIVE_CA)); // the certificates that Windows trusts
#endif
            curl_easy_setopt(handle, CURLOPT_HTTPHEADER, headers);
            curl_easy_setopt(handle, CURLOPT_POSTFIELDS, body.c_str());
            curl_easy_setopt(handle, CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(body.size()));
            curl_easy_setopt(handle, CURLOPT_WRITEFUNCTION, receive);
            curl_easy_setopt(handle, CURLOPT_WRITEDATA, &transfer);
            curl_easy_setopt(handle, CURLOPT_XFERINFOFUNCTION, watch);
            curl_easy_setopt(handle, CURLOPT_XFERINFODATA, &transfer);
            curl_easy_setopt(handle, CURLOPT_NOPROGRESS, 0L);
            curl_easy_setopt(handle, CURLOPT_ERRORBUFFER, reason);
            curl_easy_setopt(handle, CURLOPT_NOSIGNAL, 1L);
            curl_easy_setopt(handle, CURLOPT_CONNECTTIMEOUT, 20L);
            // The server sends something now and then also while the model is thinking.
            curl_easy_setopt(handle, CURLOPT_LOW_SPEED_LIMIT, 1L);
            curl_easy_setopt(handle, CURLOPT_LOW_SPEED_TIME, 180L);
            const CURLcode code = curl_easy_perform(handle);
            long status = 0;
            curl_off_t retryAfter = 0;
            curl_easy_getinfo(handle, CURLINFO_RESPONSE_CODE, &status);
            curl_easy_getinfo(handle, CURLINFO_RETRY_AFTER, &retryAfter);
            curl_slist_free_all(headers);
            curl_easy_cleanup(handle);

            if (cancelled)
                return {{}, "Cancelled.", {}};
            if (code == CURLE_OK && status == 200)
                return transfer.reader.finish();
            const bool unreachable = code == CURLE_COULDNT_CONNECT || code == CURLE_COULDNT_RESOLVE_HOST;
            const bool busy = code == CURLE_OK && (status == 429 || status >= 500);
            const std::chrono::seconds pause(retryAfter > 0 ? retryAfter : attempt == 0 ? 1 : 3);
            if ((unreachable || busy) && attempt < 2 && pause <= std::chrono::seconds(20))
            {
                if (waitFor(pause, cancelled))
                    continue;
                return {{}, "Cancelled.", {}};
            }
            if (code != CURLE_OK && status != 200)
                return {{}, std::string("Claude cannot be reached: ") + (reason[0] != 0 ? reason : curl_easy_strerror(code)), {}};
            if (code != CURLE_OK)
                return {{}, std::string("The connection was lost: ") + (reason[0] != 0 ? reason : curl_easy_strerror(code)), transfer.reader.finish().usage};
            return {{}, errorMessage(status, transfer.failure), {}};
        }
    }

    namespace
    {
        class ThreadJob final : public Job
        {
        public:
            ~ThreadJob() override { state_->cancelled = true; }
            struct State
            {
                std::atomic<bool> cancelled = false;
            };
            std::shared_ptr<State> state_ = std::make_shared<State>();
        };
    }

    std::unique_ptr<Job> start(const Request& request, std::function<void(std::function<void()>)> post, std::function<void(const std::string&)> progress, std::function<void(const Result&)> done)
    {
        auto job = std::make_unique<ThreadJob>();
        // The thread shares nothing with the job but the mark, so it may end later than everything else.
        std::thread([state = job->state_, request, post = std::move(post), progress = std::move(progress), done = std::move(done)] {
            auto told = std::chrono::steady_clock::now();
            const auto tell = [&](const std::string& text) {
                if (const auto now = std::chrono::steady_clock::now(); now - told > std::chrono::milliseconds(100))
                {
                    told = now;
                    post([state, progress, text] {
                        if (!state->cancelled)
                            progress(text);
                    });
                }
            };
            // Tools are used in the thread of the user interface. If that does not come to it any more, the job is cancelled.
            const auto useTool = [&](int turn, const std::string& tool, const std::string& input) -> ToolAnswer {
                const auto answer = std::make_shared<std::promise<ToolAnswer>>();
                auto future = answer->get_future();
                post([state, answer, use = request.useTool, turn, tool, input] {
                    if (!state->cancelled)
                        answer->set_value(use(turn, tool, input));
                });
                while (future.wait_for(std::chrono::milliseconds(20)) != std::future_status::ready)
                    if (state->cancelled)
                        return {"Cancelled.", true};
                return future.get();
            };
            const Result result = request.program.empty() ? run(request, tell, state->cancelled) : runAgent(request, useTool, tell, state->cancelled);
            post([state, done, result] {
                if (!state->cancelled)
                    done(result);
            });
        }).detach();
        return job;
    }
}
