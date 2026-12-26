// ai::start in a page: the browser asks the API itself. A program such as Claude Code cannot be started from here.
#include <algorithm>

#include "browser/Browser.hpp"
#include "core/Ai.hpp"
#include "core/Util.hpp"

namespace treemd::ai
{
    namespace
    {
        class Asking final : public Job
        {
        public:
            struct State
            {
                Request request;
                std::function<void(std::function<void()>)> post;
                std::function<void(const std::string&)> progress;
                std::function<void(const Result&)> done;
                EventReader reader{false};
                std::string failure;
                bool cancelled = false;
                int attempt = 0;
            };
            explicit Asking(std::shared_ptr<State> state) : state_(std::move(state)) {}
            ~Asking() override { state_->cancelled = true; }

        private:
            std::shared_ptr<State> state_;
        };

        void ask(const std::shared_ptr<Asking::State>& state)
        {
            const bool conversation = !state->request.messages.empty();
            state->reader = EventReader(conversation);
            state->failure.clear();
            auto headers = requestHeaders(state->request);
            headers.emplace_back("anthropic-dangerous-direct-browser-access: true"); // the key is that of the user, in their own browser
            const auto finish = [state](const Result& result) {
                state->post([state, result] {
                    if (!state->cancelled)
                        state->done(result);
                });
            };
            browser::fetch({"POST", state->request.url, headers, requestBody(state->request)},
                           [state, conversation](long status, std::string_view piece) {
                               if (state->cancelled)
                                   return false;
                               if (status != 200)
                               {
                                   if (state->failure.size() < 64 * 1024)
                                       state->failure += piece;
                                   return true;
                               }
                               const auto before = state->reader.text().size();
                               state->reader.feed(piece);
                               if (state->progress && state->reader.text().size() != before)
                                   state->post([state, text = conversation ? state->reader.text() : partOfResult(state->reader.text())] {
                                       if (!state->cancelled)
                                           state->progress(text);
                                   });
                               return true;
                           },
                           [state, finish](long status, const std::string& error, double retryAfter) {
                               if (state->cancelled)
                                   return;
                               if (error.empty() && status == 200)
                                   return finish(state->reader.finish());
                               const double pause = retryAfter > 0 ? retryAfter : state->attempt == 0 ? 1 : 3;
                               if ((status == 429 || status >= 500) && state->attempt < 2 && pause <= 20)
                               {
                                   ++state->attempt;
                                   browser::after(static_cast<int>(pause * 1000), [state] {
                                       if (!state->cancelled)
                                           ask(state);
                                   });
                                   return;
                               }
                               if (status == 0)
                                   return finish({{}, "Claude cannot be reached: " + error, {}});
                               if (status == 200)
                                   return finish({{}, "The connection was lost: " + error, state->reader.finish().usage});
                               finish({{}, errorMessage(status, state->failure), {}});
                           });
        }
    }

    std::unique_ptr<Job> start(const Request& request, std::function<void(std::function<void()>)> post, std::function<void(const std::string&)> progress, std::function<void(const Result&)> done)
    {
        const auto state = std::make_shared<Asking::State>(Asking::State{request, std::move(post), std::move(progress), std::move(done)});
        auto job = std::make_unique<Asking>(state);
        std::string problem;
        if (!request.program.empty())
            problem = "Claude Code cannot be started from a browser. Choose the API in the settings.";
        else if (!startsWith(request.url, "https://") && !startsWith(request.url, "http://127.0.0.1:"))
            problem = "The key is sent over an encrypted connection only.";
        else if (request.apiKey.find_first_of("\r\n") != std::string::npos)
            problem = "The API key has a line break in it. Check it in the settings.";
        if (problem.empty())
            ask(state);
        else
            state->post([state, problem] {
                if (!state->cancelled)
                    state->done({{}, problem, {}});
            });
        return job;
    }
}
