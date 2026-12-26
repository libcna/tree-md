// http:: in a page: the browser asks, and there is no thread.
#include "core/Http.hpp"

#include "browser/Browser.hpp"
#include "core/Util.hpp"

namespace treemd::http
{
    void inBackground(Question question, std::shared_ptr<const std::atomic<bool>> cancelled, std::function<void(Answer)> then)
    {
        if (!startsWith(question.address, "https://") && (question.encryptedOnly || !startsWith(question.address, "http://")))
        {
            browser::after(0, [then] { then({0, {}, "The address cannot be used."}); });
            return;
        }
        struct State
        {
            std::string body;
            bool tooLong = false;
        };
        const auto state = std::make_shared<State>();
        browser::fetch({"GET", question.address, question.headers, {}},
                       [state, cancelled, most = question.most](long, std::string_view piece) {
                           state->tooLong = state->body.size() + piece.size() > most;
                           if (!state->tooLong)
                               state->body += piece;
                           return !state->tooLong && !*cancelled;
                       },
                       [state, then](long status, const std::string& error, double) {
                           if (state->tooLong)
                               then({status, {}, "The answer is too long."});
                           else if (!error.empty())
                               then({status, {}, error + ". The server may not allow pages of others to read it."});
                           else
                               then({status, std::move(state->body), {}});
                       });
    }
}
