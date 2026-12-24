#include "core/Update.hpp"

#include <array>
#include <atomic>
#include <charconv>
#include <mutex>
#include <thread>

#include <curl/curl.h>
#include <nlohmann/json.hpp>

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

        constexpr std::size_t MOST = 1 << 20;

        std::size_t receive(char* data, std::size_t size, std::size_t count, void* user)
        {
            auto& body = *static_cast<std::string*>(user);
            if (body.size() + size * count > MOST)
                return 0;
            body.append(data, size * count);
            return size * count;
        }
        int watch(void* user, curl_off_t, curl_off_t, curl_off_t, curl_off_t) { return static_cast<std::atomic<bool>*>(user)->load() ? 1 : 0; }

        Answer ask(const std::string& address, std::atomic<bool>& cancelled)
        {
            static std::once_flag once;
            std::call_once(once, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
            CURL* const handle = curl_easy_init();
            if (handle == nullptr)
                return {{}, "The connection cannot be made."};
            curl_slist* headers = curl_slist_append(nullptr, "Accept: application/vnd.github+json");
            char reason[CURL_ERROR_SIZE] = "";
            std::string body;
            curl_easy_setopt(handle, CURLOPT_URL, address.c_str());
            curl_easy_setopt(handle, CURLOPT_PROTOCOLS_STR, startsWith(address, "http://127.0.0.1:") ? "http" : "https");
            curl_easy_setopt(handle, CURLOPT_FOLLOWLOCATION, 1L); // the repository may get another name
            curl_easy_setopt(handle, CURLOPT_REDIR_PROTOCOLS_STR, "https");
            curl_easy_setopt(handle, CURLOPT_MAXREDIRS, 3L);
#if defined(_WIN32)
            curl_easy_setopt(handle, CURLOPT_SSL_OPTIONS, static_cast<long>(CURLSSLOPT_NATIVE_CA)); // the certificates that Windows trusts
#endif
            curl_easy_setopt(handle, CURLOPT_USERAGENT, "tree-md"); // GitHub wants a name; not even the version is told
            curl_easy_setopt(handle, CURLOPT_HTTPHEADER, headers);
            curl_easy_setopt(handle, CURLOPT_WRITEFUNCTION, receive);
            curl_easy_setopt(handle, CURLOPT_WRITEDATA, &body);
            curl_easy_setopt(handle, CURLOPT_XFERINFOFUNCTION, watch);
            curl_easy_setopt(handle, CURLOPT_XFERINFODATA, &cancelled);
            curl_easy_setopt(handle, CURLOPT_NOPROGRESS, 0L);
            curl_easy_setopt(handle, CURLOPT_ERRORBUFFER, reason);
            curl_easy_setopt(handle, CURLOPT_NOSIGNAL, 1L);
            curl_easy_setopt(handle, CURLOPT_CONNECTTIMEOUT, 15L);
            curl_easy_setopt(handle, CURLOPT_TIMEOUT, 30L);
            const CURLcode code = curl_easy_perform(handle);
            long status = 0;
            curl_easy_getinfo(handle, CURLINFO_RESPONSE_CODE, &status);
            curl_slist_free_all(headers);
            curl_easy_cleanup(handle);
            if (code != CURLE_OK)
                return {{}, std::string("GitHub cannot be reached: ") + (reason[0] != 0 ? reason : curl_easy_strerror(code))};
            return read(status, body);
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
