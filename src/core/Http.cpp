#include "core/Http.hpp"

#include <mutex>
#include <thread>

#include <curl/curl.h>

namespace treemd::http
{
    namespace
    {
        struct Body
        {
            std::string text;
            std::size_t most = 0;
            bool tooLong = false;
        };

        std::size_t receive(char* data, std::size_t size, std::size_t count, void* user)
        {
            auto& body = *static_cast<Body*>(user);
            if (body.text.size() + size * count > body.most)
            {
                body.tooLong = true;
                return 0;
            }
            body.text.append(data, size * count);
            return size * count;
        }
        int watch(void* user, curl_off_t, curl_off_t, curl_off_t, curl_off_t) { return static_cast<const std::atomic<bool>*>(user)->load() ? 1 : 0; }
    }

    Answer get(const Question& question, const std::atomic<bool>& cancelled)
    {
        static std::once_flag once;
        std::call_once(once, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
        CURL* const handle = curl_easy_init();
        if (handle == nullptr)
            return {0, {}, "The connection cannot be made."};
        curl_slist* headers = nullptr;
        for (const auto& header : question.headers)
            headers = curl_slist_append(headers, header.c_str());
        char reason[CURL_ERROR_SIZE] = "";
        Body body{{}, question.most};
        const char* const protocols = question.encryptedOnly ? "https" : "http,https";
        curl_easy_setopt(handle, CURLOPT_URL, question.address.c_str());
        curl_easy_setopt(handle, CURLOPT_PROTOCOLS_STR, protocols);
        curl_easy_setopt(handle, CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(handle, CURLOPT_REDIR_PROTOCOLS_STR, protocols);
        curl_easy_setopt(handle, CURLOPT_MAXREDIRS, 5L);
#if defined(_WIN32)
        curl_easy_setopt(handle, CURLOPT_SSL_OPTIONS, static_cast<long>(CURLSSLOPT_NATIVE_CA)); // the certificates that Windows trusts
#endif
        curl_easy_setopt(handle, CURLOPT_USERAGENT, "tree-md"); // some servers want a name; not even the version is told
        curl_easy_setopt(handle, CURLOPT_HTTPHEADER, headers);
        curl_easy_setopt(handle, CURLOPT_WRITEFUNCTION, receive);
        curl_easy_setopt(handle, CURLOPT_WRITEDATA, &body);
        curl_easy_setopt(handle, CURLOPT_XFERINFOFUNCTION, watch);
        curl_easy_setopt(handle, CURLOPT_XFERINFODATA, &cancelled);
        curl_easy_setopt(handle, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(handle, CURLOPT_ERRORBUFFER, reason);
        curl_easy_setopt(handle, CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(handle, CURLOPT_CONNECTTIMEOUT, 15L);
        curl_easy_setopt(handle, CURLOPT_TIMEOUT, 60L);
        const CURLcode code = curl_easy_perform(handle);
        Answer answer;
        curl_easy_getinfo(handle, CURLINFO_RESPONSE_CODE, &answer.status);
        curl_slist_free_all(headers);
        curl_easy_cleanup(handle);
        if (body.tooLong)
            answer.error = "The answer is too long.";
        else if (code != CURLE_OK)
            answer.error = reason[0] != 0 ? reason : curl_easy_strerror(code);
        else
            answer.body = std::move(body.text);
        return answer;
    }

    void inBackground(Question question, std::shared_ptr<const std::atomic<bool>> cancelled, std::function<void(Answer)> then)
    {
        std::thread([question = std::move(question), cancelled = std::move(cancelled), then = std::move(then)] { then(get(question, *cancelled)); }).detach();
    }
}
