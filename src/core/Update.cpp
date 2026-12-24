#include "core/Update.hpp"

#include <array>
#include <atomic>
#include <charconv>
#include <thread>

#include <nlohmann/json.hpp>

#include "core/Http.hpp"
#include "core/Util.hpp"

namespace treemd::update
{
    namespace
    {
        std::optional<std::array<int, 3>> numbers(std::string_view version)
        {
            std::array<int, 3> result{};
            const auto parts = split(version, '.');
            if (parts.size() != 3)
                return std::nullopt;
            for (std::size_t i = 0; i < 3; ++i)
            {
                const char* const end = parts[i].data() + parts[i].size();
                if (const auto read = std::from_chars(parts[i].data(), end, result[i]); read.ec != std::errc() || read.ptr != end || result[i] < 0)
                    return std::nullopt;
            }
            return result;
        }

        Answer ask(const std::string& address, const std::atomic<bool>& cancelled)
        {
            const auto answer = http::get({address, {"Accept: application/vnd.github+json"}, !startsWith(address, "http://127.0.0.1:")}, cancelled);
            return answer.error.empty() ? read(answer.status, answer.body) : Answer{{}, "GitHub cannot be reached: " + answer.error};
        }

        class ThreadCheck final : public Check
        {
        public:
            ~ThreadCheck() override { *cancelled_ = true; }
            std::shared_ptr<std::atomic<bool>> cancelled_ = std::make_shared<std::atomic<bool>>(false);
        };
    }

    bool isNewer(std::string_view version, std::string_view than)
    {
        const auto first = numbers(version), second = numbers(than);
        return first && second && *first > *second;
    }

    Answer read(long status, const std::string& body)
    {
        if (status == 403 || status == 429)
            return {{}, "GitHub does not answer more questions for now. Try it later."};
        if (status != 200)
            return {{}, "GitHub has answered with the error " + std::to_string(status) + "."};
        const auto json = nlohmann::json::parse(body, nullptr, false);
        const auto text = [&json](const char* key) {
            const auto found = json.is_object() ? json.find(key) : json.end();
            return found != json.end() && found->is_string() ? found->get<std::string>() : std::string();
        };
        Release release{text("tag_name"), text("html_url"), text("body")};
        if (startsWith(release.version, "v"))
            release.version.erase(0, 1);
        // The address is opened later, so it has to be one of ours.
        if (!numbers(release.version) || !startsWith(release.page, PAGES))
            return {{}, "The answer of GitHub cannot be read."};
        return {std::move(release), {}};
    }

    std::unique_ptr<Check> start(const std::string& address, std::function<void(std::function<void()>)> post, std::function<void(const Answer&)> done)
    {
        auto check = std::make_unique<ThreadCheck>();
        std::thread([cancelled = check->cancelled_, address, post = std::move(post), done = std::move(done)] {
            const Answer answer = ask(address, *cancelled);
            if (*cancelled)
                return; // the window may be gone
            post([cancelled, done, answer] {
                if (!*cancelled)
                    done(answer);
            });
        }).detach();
        return check;
    }
}
