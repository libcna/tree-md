#include "treemd/core/GitHub.hpp"

#include <algorithm>
#include <memory>
#include <thread>

#include <nlohmann/json.hpp>

#include "treemd/core/Secrets.hpp"
#include "treemd/core/utils/Utils.hpp"

namespace treemd::core::github
{
    using json = nlohmann::json;
    using namespace treemd::core::utils;

    std::chrono::milliseconds pause{1000};
    Ask otherServer;

    namespace
    {
        constexpr int ATTEMPTS = 4;
        constexpr long LONGEST_WAIT = 180; ///< seconds that the server may let us wait

        json parsed(const std::string& text) { return json::parse(text, nullptr, false); }

        std::string stringIn(const json& object, const char* key)
        {
            const auto found = object.is_object() ? object.find(key) : object.end();
            return object.is_object() && found != object.end() && found->is_string() ? found->get<std::string>() : std::string();
        }

        /// A hash becomes a part of an address, so it is looked at first.
        std::string hashIn(const json& object, const char* key)
        {
            std::string hash = stringIn(object, key);
            if ((hash.size() != 40 && hash.size() != 64) || hash.find_first_not_of("0123456789abcdef") != std::string::npos)
                throw Failure("GitHub has given an answer that Tree MD does not understand.", 200);
            return hash;
        }

        bool isNamePart(std::string_view text)
        {
            return !text.empty() && text != "." && text != ".." && std::ranges::all_of(text, [](unsigned char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '-' || c == '_' || c == '.'; });
        }

        std::string bodyOf(const json& object) { return object.dump(-1, ' ', false, json::error_handler_t::replace); }

        bool isTired(const http::Answer& answer)
        {
            return answer.status == 429 || (answer.status == 403 && (answer.retryAfter > 0 || foldCase(stringIn(parsed(answer.body), "message")).find("rate limit") != std::string::npos));
        }
    }

    std::optional<std::string> repositoryOf(std::string_view address)
    {
        std::string text = trim(address);
        bool isAddress = false;
        for (const std::string_view start : {"https://github.com/", "http://github.com/", "https://www.github.com/", "github.com/", "ssh://git@github.com/", "git@github.com:"})
            if (foldCase(text).starts_with(start))
            {
                text.erase(0, start.size());
                isAddress = true;
                break;
            }
        text.resize(std::min(text.find_first_of("?#"), text.size()));
        auto parts = split(text, '/');
        while (!parts.empty() && parts.back().empty())
            parts.pop_back();
        // The browser may have shown a page of the repository, such as ".../tree/main".
        if (parts.size() < 2 || (parts.size() > 2 && !isAddress))
            return std::nullopt;
        std::string name = parts[1];
        if (name.ends_with(".git"))
            name.resize(name.size() - 4);
        if (!isNamePart(parts[0]) || !isNamePart(name))
            return std::nullopt;
        return parts[0] + "/" + name;
    }

    Ask askServer()
    {
        if (otherServer)
            return otherServer;
        return [session = std::make_shared<http::Session>()](const http::Question& question, const std::atomic<bool>& cancelled) { return session->ask(question, cancelled); };
    }

    Repository::Repository(std::string name, std::string token, Ask ask, const std::atomic<bool>& cancelled) : name_(std::move(name)), token_(std::move(token)), ask_(std::move(ask)), cancelled_(cancelled)
    {
        if (token_.empty() || std::ranges::any_of(token_, [](unsigned char c) { return c <= ' ' || c >= 127; }))
            throw Failure("The token is not one of GitHub: it has blanks or other signs in it, or there is none.", 0);
    }

    void Repository::wait(std::chrono::milliseconds time) const
    {
        const auto end = std::chrono::steady_clock::now() + time;
        while (std::chrono::steady_clock::now() < end)
        {
            if (cancelled_)
                throw Cancelled();
            std::this_thread::sleep_for(std::min<std::chrono::milliseconds>(time, std::chrono::milliseconds(50)));
        }
    }

    http::Answer Repository::ask(const std::string& method, const std::string& path, const std::string& body, bool isOnce, bool isRaw)
    {
        http::Question question{.address = std::string(SERVER) + "/repos/" + name_ + path,
                                .headers = {std::string("Accept: application/vnd.github") + (isRaw ? ".raw" : "") + "+json", "X-GitHub-Api-Version: 2022-11-28", "Authorization: Bearer " + token_}};
        question.method = method;
        question.body = body;
        question.most = 128 * 1024 * 1024;
        question.follows = false;
        // A connection may fall silent without being closed; then it is asked again. What is sent may lie in the system for a while,
        // where it is not seen moving.
        question.silence = body.size() > 64 * 1024 ? 90 : 20;
        auto time = pause;
        for (int attempt = 1;; ++attempt, time *= 3)
        {
            if (cancelled_)
                throw Cancelled();
            auto answer = ask_(question, cancelled_);
            if (cancelled_)
                throw Cancelled();
            // Refused before anything was done, so it may be asked again in any case.
            const bool tired = answer.error.empty() && isTired(answer) && answer.retryAfter <= LONGEST_WAIT;
            const bool broken = !answer.error.empty() || answer.status >= 500;
            if (attempt == ATTEMPTS || !(tired || (broken && !isOnce)))
                return answer;
            wait(std::max<std::chrono::milliseconds>(time, tired ? pause * answer.retryAfter : pause * 0));
        }
    }

    void Repository::refuse(const http::Answer& answer) const
    {
        const std::string said = stringIn(parsed(answer.body), "message");
        const std::string more = said.empty() ? "" : " GitHub says: " + said;
        if (!answer.error.empty())
            throw Failure("GitHub cannot be reached: " + answer.error, 0);
        if (answer.status == 401)
            throw Failure("GitHub does not take the token. It may have expired or been deleted. Make a new one on GitHub, and write it into File, GitHub, Connection.", answer.status);
        if (isTired(answer))
            throw Failure("GitHub wants a pause, as there were many requests. Try it again later." + more, answer.status);
        if (answer.status == 403)
            throw Failure("The token may not do this. It needs the permission 'Contents: Read and write' for " + name_ + "." + more, answer.status);
        if (answer.status == 404)
            throw Failure("There is no repository " + name_ + ", or the token is not for it.", answer.status);
        if (answer.status >= 300 && answer.status < 400)
            throw Failure("The repository " + name_ + " has another address now. Write the new one into File, GitHub, Connection.", answer.status);
        throw Failure("GitHub has refused it (" + std::to_string(answer.status) + ")." + more, answer.status);
    }

    Repository::Description Repository::describe()
    {
        const auto answer = ask("GET", "");
        const auto came = parsed(answer.body);
        if (answer.status != 200 || !answer.error.empty())
            refuse(answer);
        Description description{came.is_object() && came.contains("private") && came["private"].is_boolean() && came["private"].get<bool>(), stringIn(came, "default_branch")};
        if (description.branch.empty())
            description.branch = "main";
        return description;
    }

    std::optional<std::string> Repository::commitOf(const std::string& branch)
    {
        const auto answer = ask("GET", "/git/ref/heads/" + branch);
        if (answer.error.empty() && (answer.status == 404 || answer.status == 409)) // 409: the repository is empty
            return std::nullopt;
        if (answer.status != 200 || !answer.error.empty())
            refuse(answer);
        const auto came = parsed(answer.body);
        return hashIn(came.is_object() ? came.value("object", json()) : json(), "sha");
    }

    std::string Repository::treeOf(const std::string& commit)
    {
        const auto answer = ask("GET", "/git/commits/" + commit);
        if (answer.status != 200 || !answer.error.empty())
            refuse(answer);
        const auto came = parsed(answer.body);
        return hashIn(came.is_object() ? came.value("tree", json()) : json(), "sha");
    }

    std::vector<File> Repository::files(const std::string& tree)
    {
        const auto answer = ask("GET", "/git/trees/" + tree + "?recursive=1");
        if (answer.status != 200 || !answer.error.empty())
            refuse(answer);
        const auto came = parsed(answer.body);
        std::vector<File> files;
        if (came.is_object() && came.contains("tree") && came["tree"].is_array())
            for (const auto& each : came["tree"])
                if (stringIn(each, "type") == "blob")
                    files.push_back({stringIn(each, "path"), hashIn(each, "sha"), each.contains("size") && each["size"].is_number_unsigned() ? each["size"].get<std::uint64_t>() : 0});
        return files;
    }

    std::string Repository::read(const std::string& hash)
    {
        // What was stored a moment ago may not have come to all computers of GitHub yet.
        auto time = pause;
        for (int attempt = 1;; ++attempt, time *= 2)
        {
            auto answer = ask("GET", "/git/blobs/" + hash, {}, false, true);
            if (answer.error.empty() && answer.status == 200)
                return std::move(answer.body);
            if (!answer.error.empty() || answer.status != 404 || attempt == ATTEMPTS)
                refuse(answer);
            wait(time);
        }
    }

    void Repository::begin(const std::string& path, const std::string& text, const std::string& message)
    {
        const auto answer = ask("PUT", "/contents/" + path, bodyOf({{"message", message}, {"content", secrets::base64(text)}}), true);
        if (answer.status != 201 || !answer.error.empty())
            refuse(answer);
    }

    std::string Repository::addText(const std::string& text)
    {
        const auto answer = ask("POST", "/git/blobs", bodyOf({{"content", text}, {"encoding", "utf-8"}}));
        if (answer.status != 201 || !answer.error.empty())
            refuse(answer);
        return hashIn(parsed(answer.body), "sha");
    }

    std::string Repository::addTree(const std::vector<NewFile>& files, const std::string& base)
    {
        json entries = json::array();
        for (const auto& file : files)
        {
            json entry = {{"path", file.path}, {"mode", "100644"}, {"type", "blob"}};
            if (file.hash.empty())
                entry["content"] = file.text;
            else
                entry["sha"] = file.hash;
            entries.push_back(std::move(entry));
        }
        json body = {{"tree", std::move(entries)}};
        if (!base.empty())
            body["base_tree"] = base;
        const auto answer = ask("POST", "/git/trees", bodyOf(body));
        if (answer.status != 201 || !answer.error.empty())
            refuse(answer);
        return hashIn(parsed(answer.body), "sha");
    }

    std::string Repository::addCommit(const std::string& message, const std::string& tree, const std::vector<std::string>& parents)
    {
        const auto answer = ask("POST", "/git/commits", bodyOf({{"message", message}, {"tree", tree}, {"parents", parents}}));
        if (answer.status != 201 || !answer.error.empty())
            refuse(answer);
        return hashIn(parsed(answer.body), "sha");
    }

    bool Repository::addBranch(const std::string& name, const std::string& commit)
    {
        const auto answer = ask("POST", "/git/refs", bodyOf({{"ref", "refs/heads/" + name}, {"sha", commit}}), true);
        if (answer.error.empty() && answer.status == 201)
            return true;
        // Without an answer nobody knows whether it was done.
        if ((!answer.error.empty() || answer.status >= 500 || answer.status == 422) && commitOf(name) == commit)
            return true;
        if (answer.error.empty() && answer.status == 422 && commitOf(name))
            return false;
        refuse(answer);
    }

    bool Repository::moveBranch(const std::string& name, const std::string& commit)
    {
        const auto answer = ask("PATCH", "/git/refs/heads/" + name, bodyOf({{"sha", commit}, {"force", false}}), true);
        if (answer.error.empty() && answer.status == 200)
            return true;
        const bool isRefused = answer.error.empty() && (answer.status == 422 || answer.status == 409);
        if ((!answer.error.empty() || answer.status >= 500 || isRefused) && commitOf(name) == commit)
            return true;
        if (isRefused)
            return false;
        refuse(answer);
    }

    void Repository::removeBranch(const std::string& name)
    {
        const auto answer = ask("DELETE", "/git/refs/heads/" + name);
        const bool isGone = answer.status == 204 || answer.status == 404 || answer.status == 422; // the last two: it was not there
        if (!answer.error.empty() || !isGone)
            refuse(answer);
    }

    std::vector<std::string> Repository::branches(const std::string& start)
    {
        const auto answer = ask("GET", "/git/matching-refs/heads/" + start);
        if (answer.status != 200 || !answer.error.empty())
            refuse(answer);
        std::vector<std::string> names;
        constexpr std::string_view HEADS = "refs/heads/";
        for (const auto& each : parsed(answer.body))
            if (const std::string name = stringIn(each, "ref"); startsWith(name, HEADS))
                names.push_back(name.substr(HEADS.size()));
        return names;
    }
}
