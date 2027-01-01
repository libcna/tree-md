#pragma once

#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include "treemd/core/GitHub.hpp"
#include "treemd/core/Secrets.hpp"
#include "treemd/core/utils/Utils.hpp"

namespace treemd::test
{
    /// A repository that answers as GitHub does (https://docs.github.com/en/rest/git), without a network.
    class FakeGitHub
    {
    public:
        using json = nlohmann::json;
        struct Commit
        {
            std::string tree;
            std::vector<std::string> parents;
        };

        std::string name = "me/notes", token = "github_pat_x", branch = "main";
        bool isPrivate = true, mayWrite = true;
        std::map<std::string, std::string> texts, refs;
        std::map<std::string, std::map<std::string, std::string>> trees; ///< hash of a tree: path and hash of the text
        std::map<std::string, Commit> commits;
        std::vector<core::http::Question> questions;
        /// Looks at each question first, and may answer it.
        std::function<std::optional<core::http::Answer>(const core::http::Question&)> before;
        /// The same with the answer that would be given.
        std::function<void(const core::http::Question&, core::http::Answer&)> after;

        [[nodiscard]] core::github::Ask ask()
        {
            return [this](const core::http::Question& question, const std::atomic<bool>&) {
                const std::lock_guard lock(mutex_); // before() may ask, too
                questions.push_back(question);
                if (before)
                    if (auto answer = before(question))
                        return *answer;
                auto answer = answerTo(question);
                if (after)
                    after(question, answer);
                return answer;
            };
        }

        /// The files of a branch with their texts.
        [[nodiscard]] std::map<std::string, std::string> filesOf(const std::string& name_)
        {
            std::map<std::string, std::string> files;
            for (const auto& [path, hash] : trees[commits[refs.at(name_)].tree])
                files[path] = texts[hash];
            return files;
        }
        [[nodiscard]] std::vector<std::string> branches() const
        {
            std::vector<std::string> names;
            for (const auto& [each, commit] : refs)
                names.push_back(each);
            return names;
        }
        /// A file that somebody else writes into a branch.
        void write(const std::string& to, const std::string& path, const std::string& text)
        {
            auto files = refs.contains(to) ? trees[commits[refs[to]].tree] : std::map<std::string, std::string>();
            files[path] = store(text);
            std::vector<std::string> parents;
            if (refs.contains(to))
                parents.push_back(refs[to]);
            refs[to] = storeCommit(storeTree(files), parents);
        }
        [[nodiscard]] int count(const std::string& method, const std::string& part) const
        {
            return static_cast<int>(std::ranges::count_if(questions, [&](const core::http::Question& each) { return each.method == method && each.address.find(part) != std::string::npos; }));
        }

    private:
        static std::string hashOf(const std::string& text) { return core::secrets::fingerprint(text).substr(0, 40); }
        std::string store(const std::string& text)
        {
            const std::string hash = hashOf("blob" + text);
            texts[hash] = text;
            return hash;
        }
        std::string storeTree(const std::map<std::string, std::string>& files)
        {
            std::string all = "tree";
            for (const auto& [path, hash] : files)
                all += path + " " + hash + "\n";
            const std::string hash = hashOf(all);
            trees[hash] = files;
            return hash;
        }
        std::string storeCommit(const std::string& tree, const std::vector<std::string>& parents)
        {
            const std::string hash = hashOf("commit" + std::to_string(++number_));
            commits[hash] = {tree, parents};
            return hash;
        }
        bool follows(const std::string& commit, const std::string& before_)
        {
            if (commit == before_)
                return true;
            return std::ranges::any_of(commits[commit].parents, [&](const std::string& each) { return follows(each, before_); });
        }
        static core::http::Answer with(long status, const json& body) { return {status, body.dump(), {}, 0}; }
        static core::http::Answer refusal(long status, const std::string& message) { return with(status, {{"message", message}}); }

        core::http::Answer answerTo(const core::http::Question& question)
        {
            const std::string start = std::string(core::github::SERVER) + "/repos/" + name;
            if (std::ranges::find(question.headers, "Authorization: Bearer " + token) == question.headers.end())
                return refusal(401, "Bad credentials");
            if (!core::utils::startsWith(question.address, start) || (question.address.size() > start.size() && question.address[start.size()] != '/'))
                return refusal(404, "Not Found");
            const std::string path = question.address.substr(start.size());
            const json body = question.body.empty() ? json() : json::parse(question.body);
            const bool isRead = question.method == "GET";
            if (!isRead && !mayWrite)
                return refusal(403, "Resource not accessible by personal access token");
            const auto rest = [&](const std::string& part) -> std::optional<std::string> { return core::utils::startsWith(path, part) ? std::optional(path.substr(part.size())) : std::nullopt; };
            if (path.empty())
                return with(200, {{"private", isPrivate}, {"default_branch", branch}});
            if (const auto file = rest("/contents/"); file && question.method == "PUT")
            {
                if (!refs.empty())
                    return refusal(422, "sha wasn't supplied.");
                write(branch, *file, core::secrets::unBase64(body["content"].get<std::string>()));
                return with(201, json::object());
            }
            if (refs.empty())
                return refusal(409, "Git Repository is empty.");
            if (const auto ref = rest("/git/ref/heads/"); ref && isRead)
                return refs.contains(*ref) ? with(200, {{"ref", "refs/heads/" + *ref}, {"object", {{"type", "commit"}, {"sha", refs[*ref]}}}}) : refusal(404, "Not Found");
            if (const auto begin = rest("/git/matching-refs/heads/"); begin && isRead)
            {
                json list = json::array();
                for (const auto& [each, commit] : refs)
                    if (core::utils::startsWith(each, *begin))
                        list.push_back({{"ref", "refs/heads/" + each}, {"object", {{"sha", commit}}}});
                return with(200, list);
            }
            if (const auto commit = rest("/git/commits/"); commit && isRead)
                return commits.contains(*commit) ? with(200, {{"sha", *commit}, {"tree", {{"sha", commits[*commit].tree}}}}) : refusal(404, "Not Found");
            if (const auto wanted = rest("/git/trees/"); wanted && isRead)
            {
                std::string hash = wanted->substr(0, wanted->find('?'));
                if (commits.contains(hash))
                    hash = commits[hash].tree;
                if (!trees.contains(hash))
                    return refusal(404, "Not Found");
                json list = json::array();
                std::string folder;
                for (const auto& [each, text] : trees[hash])
                {
                    if (const auto slash = each.find('/'); slash != std::string::npos && each.substr(0, slash) != folder)
                    {
                        folder = each.substr(0, slash);
                        list.push_back({{"path", folder}, {"mode", "040000"}, {"type", "tree"}, {"sha", hashOf(folder)}});
                    }
                    list.push_back({{"path", each}, {"mode", "100644"}, {"type", "blob"}, {"sha", text}, {"size", texts[text].size()}});
                }
                return with(200, {{"sha", hash}, {"tree", list}, {"truncated", false}});
            }
            if (const auto text = rest("/git/blobs/"); text && isRead)
                return texts.contains(*text) ? core::http::Answer{200, texts[*text], {}, 0} : refusal(404, "Not Found");
            if (path == "/git/blobs" && question.method == "POST")
                return with(201, {{"sha", store(body["content"].get<std::string>())}});
            if (path == "/git/trees" && question.method == "POST")
            {
                std::map<std::string, std::string> files;
                if (body.contains("base_tree"))
                {
                    if (!trees.contains(body["base_tree"].get<std::string>()))
                        return refusal(422, "base_tree is not a valid tree oid");
                    files = trees[body["base_tree"].get<std::string>()];
                }
                for (const auto& each : body["tree"])
                {
                    if (each.contains("sha") && !texts.contains(each["sha"].get<std::string>()))
                        return refusal(422, "tree.sha is not a valid blob");
                    files[each["path"].get<std::string>()] = each.contains("sha") ? each["sha"].get<std::string>() : store(each["content"].get<std::string>());
                }
                return with(201, {{"sha", storeTree(files)}});
            }
            if (path == "/git/commits" && question.method == "POST")
                return trees.contains(body["tree"].get<std::string>()) ? with(201, {{"sha", storeCommit(body["tree"], body["parents"].get<std::vector<std::string>>())}}) : refusal(422, "Tree SHA does not exist");
            if (path == "/git/refs" && question.method == "POST")
            {
                const std::string ref = body["ref"].get<std::string>().substr(11);
                if (refs.contains(ref))
                    return refusal(422, "Reference already exists");
                refs[ref] = body["sha"].get<std::string>();
                return with(201, json::object());
            }
            if (const auto ref = rest("/git/refs/heads/"))
            {
                if (!refs.contains(*ref))
                    return refusal(422, "Reference does not exist");
                if (question.method == "DELETE")
                {
                    refs.erase(*ref);
                    return {204, {}, {}, 0};
                }
                if (body.value("force", false))
                    ADD_FAILURE() << "nothing may be written over by force";
                if (!follows(body["sha"].get<std::string>(), refs[*ref]))
                    return refusal(422, "Update is not a fast forward");
                refs[*ref] = body["sha"].get<std::string>();
                return with(200, json::object());
            }
            ADD_FAILURE() << question.method << " " << question.address << " is nothing that this server knows";
            return refusal(404, "Not Found");
        }

        std::recursive_mutex mutex_;
        int number_ = 0;
    };
}
