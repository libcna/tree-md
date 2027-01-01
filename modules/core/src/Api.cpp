#include "treemd/core/Api.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <functional>
#include <set>

#include <nlohmann/json.hpp>

#include "treemd/core/Calendar.hpp"
#include "treemd/core/Diff.hpp"
#include "treemd/core/Graph.hpp"
#include "treemd/core/Help.hpp"
#include "treemd/core/Inbox.hpp"
#include "treemd/core/Secrets.hpp"
#include "treemd/core/sheet/Sheets.hpp"
#include "treemd/core/Sources.hpp"
#include "treemd/core/Tasks.hpp"
#include "treemd/core/Templates.hpp"
#include "treemd/core/Upkeep.hpp"
#include "treemd/core/utils/Utils.hpp"

namespace treemd::core::api
{
    // Keeps the order of the names, so that the answers can be read by people and properties stay as they are.
    using json = nlohmann::ordered_json;
    using namespace treemd::core::utils;
    
    // --- requests --------------------------------------------------------------------------------

    bool isChange(const Request& request) { return request.method != "GET"; }

    std::vector<Request> partsOf(const Request& request)
    {
        auto path = split(request.path, '/');
        std::erase(path, "");
        if (path != std::vector<std::string>{"together"})
            return {request};
        const json body = request.body.size() > MOST_JSON ? json() : json::parse(request.body, nullptr, false);
        if (!body.is_object() || body.size() != 1 || !body.contains("requests") || !body["requests"].is_array())
            return {};
        std::vector<Request> parts;
        for (const auto& each : body["requests"])
        {
            if (!each.is_object())
                return {};
            Request part;
            for (const auto& [name, value] : each.items())
            {
                if (name == "body" && value.is_object())
                    part.body = value.dump(-1, ' ', false, json::error_handler_t::replace);
                else if (!value.is_string())
                    return {};
                else if (name == "method")
                    part.method = value.get<std::string>();
                else if (name == "path")
                    part.path = value.get<std::string>();
                else if (name == "if_match")
                    part.ifMatch = value.get<std::string>();
                else
                    return {};
            }
            parts.push_back(std::move(part));
        }
        return parts;
    }

    namespace
    {
        std::string dumped(const json& value) { return value.dump(2, ' ', false, json::error_handler_t::replace); }

        /// Why a request is not done.
        struct Refusal
        {
            int status;
            std::string code, message, revision = {};
        };

        std::string isoTime(std::int64_t millis)
        {
            const auto time = std::chrono::sys_time<std::chrono::milliseconds>(std::chrono::milliseconds(millis));
            const auto day = std::chrono::floor<std::chrono::days>(time);
            const std::chrono::year_month_day date(day);
            const std::chrono::hh_mm_ss clock(time - day);
            char text[40];
            std::snprintf(text, sizeof text, "%04d-%02u-%02uT%02d:%02d:%02d.%03dZ", static_cast<int>(date.year()), static_cast<unsigned>(date.month()), static_cast<unsigned>(date.day()),
                          static_cast<int>(clock.hours().count()), static_cast<int>(clock.minutes().count()), static_cast<int>(clock.seconds().count()), static_cast<int>(clock.subseconds().count()));
            return text;
        }

        /// The id of something that has only a number in the database. This version gives no number twice, see
        /// Store::freshNumber(), but 0.5.0 does. So a mark of what it stands for is a part of the id.
        std::string idOf(Id number, const std::vector<std::string>& what)
        {
            std::string all;
            for (const auto& each : what)
                all += std::to_string(each.size()) + ":" + each;
            return std::to_string(number) + "-" + secrets::fingerprint(all).substr(0, 16);
        }

        /// The time of "2026-12-24T18:05:00Z", also with parts of a second.
        std::optional<std::int64_t> timeOf(const std::string& text)
        {
            constexpr std::string_view FORM = "Thh:mm:ss";
            if (text.size() < 20 || text.back() != 'Z' || !isDate(text.substr(0, 10)))
                return std::nullopt;
            const auto isDigit = [](char c) { return c >= '0' && c <= '9'; };
            for (std::size_t i = 0; i < FORM.size(); ++i)
                if (FORM[i] == 'T' || FORM[i] == ':' ? text[10 + i] != FORM[i] : !isDigit(text[10 + i]))
                    return std::nullopt;
            const auto two = [&text](std::size_t at) { return (text[at] - '0') * 10 + text[at + 1] - '0'; };
            const int hour = two(11), minute = two(14), second = two(17);
            if (hour > 23 || minute > 59 || second > 59)
                return std::nullopt;
            int millis = 0;
            if (const std::string rest = text.substr(19, text.size() - 20); !rest.empty())
            {
                // What is finer than a thousandth could not be kept.
                if (rest.size() < 2 || rest[0] != '.' || !std::all_of(rest.begin() + 1, rest.end(), isDigit) || rest.find_first_not_of('0', 4) != std::string::npos)
                    return std::nullopt;
                for (std::size_t i = 1; i < 4; ++i)
                    millis = millis * 10 + (i < rest.size() ? rest[i] - '0' : 0);
            }
            return ((daysBetween("1970-01-01", text.substr(0, 10)) * std::int64_t{24} + hour) * 60 + minute) * 60'000 + second * std::int64_t{1000} + millis;
        }

        /// One request on its way.
        class Work
        {
        public:
            Work(Vault& vault, const Request& request, Access access) : vault_(vault), store_(vault.store()), request_(request), access_(access)
            {
            }

            Response run()
            {
                std::vector<std::string> path;
                for (const auto& part : split(request_.path, '/'))
                    if (!part.empty())
                        path.push_back(part);
                const std::string first = path.empty() ? "" : path[0], id = path.size() > 1 ? path[1] : "", last = path.size() > 2 ? path[2] : "";
                using Way = std::function<Response()>;
                using Ways = std::map<std::string, Way>;
                Ways ways;
                if (path.empty())
                    ways = {{"GET", [&] { return about(); }}};
                else if (first == "trees" && path.size() == 1)
                    ways = {{"GET", [&] { return trees(); }}, {"POST", [&] { return createTree(); }}};
                else if (first == "trees" && path.size() == 2)
                    ways = {{"GET", [&] { return shown(treeOf(id)); }}, {"PATCH", [&] { return changeTree(treeOf(id)); }}, {"DELETE", [&] { return removeTree(treeOf(id)); }}};
                else if (first == "trees" && path.size() == 3 && last == "notes")
                    ways = {{"GET", [&] { return notesOfTree(treeOf(id)); }}, {"POST", [&] { return createNote(treeOf(id)); }}};
                else if (first == "notes" && path.size() == 1)
                    ways = {{"GET", [&] { return find(); }}};
                else if (first == "notes" && path.size() == 2)
                    ways = {{"GET", [&] { return shown(noteOf(id)); }}, {"PATCH", [&] { return change(noteOf(id)); }}, {"DELETE", [&] { return trash(noteOf(id)); }}};
                else if (first == "notes" && path.size() == 3 && last == "append")
                    ways = {{"POST", [&] { return append(noteOf(id)); }}};
                else if (first == "notes" && path.size() == 3 && last == "move")
                    ways = {{"POST", [&] { return move(noteOf(id)); }}};
                else if (first == "notes" && path.size() == 3 && last == "restore")
                    ways = {{"POST", [&] { return restore(noteOf(id)); }}};
                else if (first == "notes" && path.size() == 3 && last == "attachments")
                    ways = {{"GET", [&] { return attachments(noteOf(id)); }}, {"POST", [&] { return attach(noteOf(id)); }}};
                else if (first == "attachments" && path.size() == 2)
                    ways = {{"GET", [&] { return file(id); }}};
                else if (first == "together" && path.size() == 1)
                    ways = {{"POST", [&] { return together(); }}};
                else if (first == "search" && path.size() == 1)
                    ways = {{"GET", [&] { return search(); }}};
                else if (first == "tags" && path.size() == 1)
                    ways = {{"GET", [&] { return tags(); }}};
                else if (first == "properties" && path.size() == 1)
                    ways = {{"GET", [&] { return properties(); }}};
                else if (first == "links" && path.size() == 1)
                    ways = {{"GET", [&] { return links(); }}};
                else if (first == "trash" && path.size() == 1)
                    ways = {{"GET", [&] { return inTrash(); }}};
                else if (first == "notes" && path.size() == 3 && last == "versions")
                    ways = {{"GET", [&] { return versions(noteOf(id)); }}};
                else if (first == "notes" && path.size() == 4 && last == "versions")
                    ways = {{"GET", [&] { return shown(noteOf(id), versionOf(noteOf(id), path[3])); }}};
                else if (first == "notes" && path.size() == 5 && last == "versions" && path[4] == "restore")
                    ways = {{"POST", [&] { return restoreVersion(noteOf(id), path[3]); }}};
                else if (first == "notes" && path.size() == 3 && last == "reminders")
                    ways = {{"GET", [&] { return remindersOf(noteOf(id)); }}, {"POST", [&] { return remind(noteOf(id)); }}};
                else if (first == "notes" && path.size() == 3 && last == "sources")
                    ways = {{"GET", [&] { return sourcesOf(noteOf(id)); }}, {"POST", [&] { return cite(noteOf(id)); }}};
                else if (first == "notes" && path.size() == 4 && last == "sources")
                    ways = {{"PATCH", [&] { return changeCitation(noteOf(id), citationOf(noteOf(id), path[3])); }}, {"DELETE", [&] { return removeCitation(noteOf(id), citationOf(noteOf(id), path[3])); }}};
                else if (first == "sources" && path.size() == 1)
                    ways = {{"GET", [&] { return allSources(); }}, {"POST", [&] { return createSource(); }}};
                else if (first == "sources" && path.size() == 2)
                    ways = {{"GET", [&] { return shown(sourceOf(id)); }}, {"PATCH", [&] { return changeSource(sourceOf(id)); }}, {"DELETE", [&] { return removeSource(sourceOf(id)); }}};
                else if (first == "tasks" && path.size() == 1)
                    ways = {{"GET", [&] { return allTasks(); }}, {"POST", [&] { return createTask(); }}};
                else if (first == "tasks" && path.size() == 2)
                    ways = {{"GET", [&] { return shown(taskOf(id)); }}, {"PATCH", [&] { return changeTask(taskOf(id)); }}, {"DELETE", [&] { return removeTask(taskOf(id)); }}};
                else if (first == "tasks" && path.size() == 3 && (last == "complete" || last == "reopen"))
                    ways = {{"POST", [&] { return last == "complete" ? completeTask(taskOf(id)) : reopenTask(taskOf(id)); }}};
                else if (first == "reminders" && path.size() == 1)
                    ways = {{"GET", [&] { return allReminders(); }}};
                else if (first == "reminders" && path.size() == 2)
                    ways = {{"GET", [&] { return said(described(reminderOf(id))); }}, {"PATCH", [&] { return snooze(reminderOf(id)); }}, {"DELETE", [&] { return removeReminder(reminderOf(id)); }}};
                else if (first == "calendar" && path.size() == 1)
                    ways = {{"GET", [&] { return days(); }}};
                else if (first == "graph" && path.size() == 1)
                    ways = {{"GET", [&] { return graph(); }}};
                else if (first == "trees" && path.size() == 3 && last == "wanted")
                    ways = {{"GET", [&] { return wantedNotes(treeOf(id)); }}, {"POST", [&] { return addWanted(treeOf(id)); }}};
                else if (first == "wanted" && path.size() == 2)
                    ways = {{"GET", [&] { return shown(wantedOf(id)); }}, {"DELETE", [&] { return removeWanted(wantedOf(id)); }}};
                else if (first == "wanted" && path.size() == 3 && last == "keep")
                    ways = {{"POST", [&] { return keepWanted(wantedOf(id)); }}};
                else if (first == "wanted" && path.size() == 3 && last == "create")
                    ways = {{"POST", [&] { return createWanted(wantedOf(id)); }}};
                else if (first == "searches" && path.size() == 1)
                    ways = {{"GET", [&] { return searches(); }}, {"POST", [&] { return keepSearch(); }}};
                else if (first == "searches" && path.size() == 2)
                    ways = {{"DELETE", [&] { return removeSearch(id); }}};
                else if (first == "inbox" && path.size() == 1)
                    ways = {{"POST", [&] { return toInbox(); }}};
                else if (first == "daily" && path.size() == 1)
                    ways = {{"POST", [&] { return daily(); }}};
                else if (first == "help" && path.size() == 1)
                    ways = {{"POST", [&] { return makeHelp(); }}};
                else
                    throw Refusal{404, "not_found", "There is nothing at this address."};

                const auto way = ways.find(request_.method);
                if (way == ways.end())
                {
                    std::vector<std::string> methods;
                    for (const auto& [method, unused] : ways)
                        methods.push_back(method);
                    Response response = failure(405, "method_not_allowed", "This address does not know the method " + request_.method + ".");
                    response.allow = join(methods, ", ");
                    return response;
                }
                if (isChange(request_))
                    requireSeen(first == "notes" && path.size() > 1 ? std::optional(noteOf(id)) : std::nullopt);
                return way->second();
            }

        private:
            // --- reading what was sent -----------------------------------------------------------

            [[nodiscard]] std::string asked(const std::string& name) const
            {
                const auto found = request_.query.find(name);
                return found == request_.query.end() ? std::string() : found->second;
            }
            [[nodiscard]] int limit() const
            {
                const std::string text = asked("limit");
                if (text.empty())
                    return 100;
                if (text.size() > 4 || text.find_first_not_of("0123456789") != std::string::npos || std::stoi(text) < 1 || std::stoi(text) > 1000)
                    throw Refusal{400, "bad_request", "'limit' has to be a number from 1 to 1000."};
                return std::stoi(text);
            }
            /// The object that was sent, which may have only these names in it.
            [[nodiscard]] json sent(const std::set<std::string>& names) const
            {
                if (request_.body.size() > MOST_JSON)
                    throw Refusal{413, "too_large", "The request is too long."};
                json body = json::parse(request_.body, nullptr, false);
                if (!body.is_object())
                    throw Refusal{400, "bad_request", "The request needs an object in JSON."};
                for (const auto& [name, value] : body.items())
                    if (!names.contains(name))
                        throw Refusal{400, "bad_request", "'" + name + "' is not known here."};
                return body;
            }
            /// @p oneLine: for names, which have no line breaks or other signs that cannot be seen.
            [[nodiscard]] static std::string textOf(const json& value, const std::string& name, bool oneLine)
            {
                if (!value.is_string())
                    throw Refusal{400, "bad_request", "'" + name + "' has to be a text."};
                std::string text = value.get<std::string>();
                if (std::ranges::any_of(text, [oneLine](char c) { return c == '\0' || (oneLine && static_cast<unsigned char>(c) < 32); }))
                    throw Refusal{400, "bad_request", "'" + name + "' has a character that cannot stand there."};
                return text;
            }
            [[nodiscard]] static std::string nameOf(const json& value, const std::string& name)
            {
                std::string text = trim(textOf(value, name, true));
                if (text.empty() || text.size() > 1000)
                    throw Refusal{400, "bad_request", "'" + name + "' has to be a text of 1 to 1000 bytes."};
                return text;
            }
            [[nodiscard]] static std::vector<std::string> namesOf(const json& value, const std::string& name)
            {
                if (!value.is_array())
                    throw Refusal{400, "bad_request", "'" + name + "' has to be a list of texts."};
                std::vector<std::string> names;
                for (const auto& each : value)
                    names.push_back(nameOf(each, name));
                return names;
            }
            [[nodiscard]] static std::vector<Property> propertiesOf(const json& value)
            {
                if (!value.is_object())
                    throw Refusal{400, "bad_request", "'properties' has to be an object of texts."};
                std::vector<Property> properties;
                for (const auto& [key, text] : value.items())
                {
                    properties.push_back({nameOf(json(key), "properties"), textOf(text, "properties", true)});
                    if (std::ranges::count(properties, properties.back().key, &Property::key) > 1)
                        throw Refusal{400, "bad_request", "There are two properties '" + properties.back().key + "'."};
                }
                return properties;
            }
            [[nodiscard]] static bool flagOf(const json& value, const std::string& name)
            {
                if (!value.is_boolean())
                    throw Refusal{400, "bad_request", "'" + name + "' has to be true or false."};
                return value.get<bool>();
            }
            [[nodiscard]] static int positionOf(const json& body)
            {
                if (!body.contains("position"))
                    return Store::AT_END;
                if (!body["position"].is_number_unsigned() || body["position"].get<std::uint64_t>() > 1'000'000)
                    throw Refusal{400, "bad_request", "'position' has to be a number from 0."};
                return body["position"].get<int>();
            }

            [[nodiscard]] Tree treeOf(const std::string& uuid)
            {
                for (const auto& tree : store_.trees())
                    if (tree.uuid == foldCase(uuid))
                        return tree;
                throw Refusal{404, "not_found", "There is no such tree."};
            }
            [[nodiscard]] NoteInfo noteOf(const std::string& uuid)
            {
                if (const auto note = isUuid(uuid) ? store_.infoByUuid(foldCase(uuid)) : std::nullopt)
                    return *note;
                throw Refusal{404, "not_found", "There is no such note."};
            }
            /// The number of the tree that 'tree' in the address names; 0 without it.
            /// Read when it is needed: a request may have made the tree.
            [[nodiscard]] const std::string& treeUuid(Id id)
            {
                if (!trees_.contains(id))
                    for (const auto& tree : store_.trees())
                        trees_[tree.id] = tree.uuid;
                return trees_[id];
            }
            [[nodiscard]] Id wantedTree() { return asked("tree").empty() ? 0 : treeOf(asked("tree")).id; }

            // --- rules ---------------------------------------------------------------------------

            void requireChangeable(const NoteInfo& note) const
            {
                if (note.deleted)
                    throw Refusal{409, "in_trash", "The note is in the trash. Restore it first."};
                if (note.isProtected)
                    throw Refusal{403, "protected", "The note is protected."};
            }
            void requireReadable(const NoteInfo& note) const
            {
                if (note.isEncrypted)
                    throw Refusal{403, "encrypted", "The note is encrypted. Its text and its files are not available here."};
            }
            /// Who says which revision was seen does not write over a change that came since. Between reading a note and changing
            /// it there may be a lot of time: the user goes on writing, or has to agree first. This is asked in one place, before
            /// every change, so that no request passes over it in silence. @p note is the one that the request changes, if any.
            void requireSeen(const std::optional<NoteInfo>& note)
            {
                std::string seen = trim(request_.ifMatch);
                if (seen.empty() || seen == "*")
                    return;
                if (!note)
                    throw Refusal{400, "bad_request", "'If-Match' is for requests that change a note, whose address begins with /notes/ and its id."};
                if (seen.size() >= 2 && seen.front() == '"' && seen.back() == '"')
                    seen = seen.substr(1, seen.size() - 2);
                if (const std::string now = revision(*note); seen != now)
                    throw Refusal{412, "changed_meanwhile", "The note has changed since. Read it again.", now};
            }

            // --- what is shown -------------------------------------------------------------------

            [[nodiscard]] std::string uuidOf(Id note)
            {
                const auto known = uuids_.find(note);
                if (known != uuids_.end())
                    return known->second;
                const auto info = store_.info(note);
                return uuids_[note] = info ? info->uuid : std::string();
            }
            [[nodiscard]] json brief(const NoteInfo& note)
            {
                json result{{"id", note.uuid}, {"title", note.title}, {"tree", treeUuid(note.treeId)}, {"parent", nullptr}, {"children", note.childCount}, {"favorite", note.favorite},
                            {"protected", note.isProtected}, {"encrypted", note.isEncrypted}, {"trashed", note.deleted}, {"created", isoTime(note.createdAt)}, {"updated", isoTime(note.updatedAt)}};
                if (note.parentId)
                    result["parent"] = uuidOf(*note.parentId);
                if (!note.icon.empty())
                    result["icon"] = note.icon;
                if (!note.color.empty())
                    result["color"] = note.color;
                if (!note.alias.empty())
                    result["alias"] = note.alias; // by which it was found
                return result;
            }
            [[nodiscard]] json listed(const std::vector<NoteInfo>& notes)
            {
                for (const auto& note : notes)
                    uuids_.emplace(note.id, note.uuid); // for the parents
                json list = json::array();
                for (const auto& note : notes)
                    list.push_back(brief(note));
                return list;
            }
            [[nodiscard]] static json described(const Tree& tree) { return {{"id", tree.uuid}, {"name", tree.name}, {"position", tree.position}}; }
            [[nodiscard]] static json described(const Attachment& file) { return {{"id", file.uuid}, {"name", file.fileName}, {"size", file.size}, {"created", isoTime(file.createdAt)}}; }

            /// What can be changed here and must not be lost: the title, the text, tags, aliases and properties.
            [[nodiscard]] json contents(const NoteInfo& info)
            {
                json result = json::object();
                result["title"] = info.title;
                if (info.isEncrypted)
                    result["content"] = nullptr;
                else
                    result["content"] = store_.note(info.id)->content;
                result["tags"] = store_.tags(info.id);
                result["aliases"] = store_.aliases(info.id);
                result["properties"] = json::object();
                for (const auto& property : store_.properties(info.id))
                    result["properties"][property.key] = property.value;
                return result;
            }
            [[nodiscard]] std::string revision(const NoteInfo& info)
            {
                json all = contents(info);
                all["favorite"] = info.favorite;
                if (const json sources = listed(sources_.of(info.id)); !sources.empty())
                    all["sources"] = sources;
                if (info.isEncrypted)
                    all["updated"] = info.updatedAt; // nothing about the text itself
                return secrets::fingerprint(info.uuid + dumped(all)).substr(0, 32);
            }

            [[nodiscard]] static Response said(const json& value, int status = 200)
            {
                Response response;
                response.status = status;
                response.body = dumped(value);
                return response;
            }
            [[nodiscard]] static Response done(Response response)
            {
                response.changed = true;
                return response;
            }
            [[nodiscard]] static Response shown(const Tree& tree) { return said(described(tree)); }
            /// The whole note.
            [[nodiscard]] Response shown(const NoteInfo& before, int status = 200)
            {
                const NoteInfo info = *store_.info(before.id);
                json result = brief(info);
                result["path"] = store_.pathText(info.id);
                result["above"] = json::array();
                for (const auto& each : store_.path(info.id))
                    if (each.id != info.id)
                        result["above"].push_back({{"id", each.uuid}, {"title", each.title}});
                result["link"] = store_.linkTo(info.id);
                result.update(contents(info));
                result["sources"] = listed(sources_.of(info.id));
                result["attachments"] = json::array();
                for (const auto& each : store_.attachments(info.id))
                    result["attachments"].push_back(described(each));
                result["linked_from"] = json::array();
                for (const auto& each : store_.backlinks(info.id))
                    result["linked_from"].push_back({{"id", each.uuid}, {"title", each.title}, {"tree", treeUuid(each.treeId)}});
                Response response = said(result, status);
                response.revision = revision(info);
                return response;
            }

            // --- reading -------------------------------------------------------------------------

            [[nodiscard]] Response about()
            {
                return said({{"application", "tree-md"}, {"version", appVersion()}, {"access", access_ == Access::Write ? "write" : "read"}, {"vault", vault_.directory().filename().string()}, {"notes", store_.noteCount()}, {"history", store_.keepsHistory()}});
            }
            [[nodiscard]] Response trees()
            {
                json list = json::array();
                for (const auto& tree : store_.trees())
                    list.push_back(described(tree));
                return said({{"trees", list}});
            }
            [[nodiscard]] Response notesOfTree(const Tree& tree) { return said({{"notes", listed(store_.treeNotes(tree.id))}}); }
            [[nodiscard]] Response find()
            {
                const Id tree = wantedTree();
                const auto most = static_cast<std::size_t>(limit());
                std::vector<NoteInfo> notes;
                if (const std::string title = asked("title"); !title.empty())
                    notes = store_.resolveLink(title, asked("from").empty() ? 0 : noteOf(asked("from")).id);
                else if (asked("favorite") == "true")
                    notes = store_.favorites();
                else if (const std::string tag = asked("tag"); !tag.empty())
                    notes = store_.notesWithTag(tag);
                else
                    notes = store_.quickFind(asked("find"), static_cast<int>(most), tree); // the last ones without a text
                std::erase_if(notes, [tree](const NoteInfo& note) { return tree != 0 && note.treeId != tree; });
                if (notes.size() > most)
                    notes.resize(most);
                json list = listed(notes);
                for (std::size_t i = 0; i < notes.size(); ++i)
                {
                    list[i]["path"] = store_.pathText(notes[i].id);
                    list[i]["link"] = store_.linkTo(notes[i].id);
                }
                return said({{"notes", list}});
            }
            [[nodiscard]] Response search()
            {
                const std::string text = asked("q");
                if (trim(text).empty())
                    throw Refusal{400, "bad_request", "'q' says what to search for."};
                json list = json::array();
                for (const auto& hit : store_.search(text, limit(), wantedTree()))
                {
                    std::string snippet = hit.snippet;
                    std::erase_if(snippet, [](char c) { return c == '\x01' || c == '\x02'; }); // around the words that were found
                    json note = brief(hit.note);
                    note["path"] = store_.pathText(hit.note.id);
                    list.push_back({{"note", note}, {"snippet", snippet}});
                }
                return said({{"hits", list}});
            }
            [[nodiscard]] Response tags()
            {
                json list = json::array();
                for (const auto& tag : store_.allTags(wantedTree()))
                    list.push_back({{"name", tag.name}, {"notes", tag.notes}});
                return said({{"tags", list}});
            }
            [[nodiscard]] Response properties()
            {
                json list = json::array();
                for (const auto& property : store_.allProperties(wantedTree()))
                    list.push_back({{"name", property.key}, {"notes", property.notes}, {"values", property.values}});
                return said({{"properties", list}});
            }
            /// What is wrong with links and files; of encrypted notes nothing is said that only their texts tell.
            [[nodiscard]] Response links()
            {
                const Id tree = wantedTree();
                const LinkReport report = checkLinks(vault_);
                const auto isWanted = [tree](const NoteInfo& note) { return tree == 0 || note.treeId == tree; };
                json broken = json::array(), alone = json::array(), files = json::array();
                for (const auto& each : report.broken)
                    if (isWanted(each.source) && !each.source.isEncrypted)
                        broken.push_back({{"note", each.source.uuid}, {"title", each.source.title}, {"target", each.target}});
                for (const auto& each : report.alone)
                    if (isWanted(each))
                    {
                        json note = brief(each);
                        note["path"] = store_.pathText(each.id);
                        alone.push_back(std::move(note));
                    }
                for (const auto& each : report.attachments)
                    if (isWanted(each.note) && !each.note.isEncrypted)
                        files.push_back({{"note", each.note.uuid}, {"title", each.note.title}, {"file", described(each.attachment)}, {"missing", each.missing}});
                return said({{"broken", broken}, {"alone", alone}, {"files", files}});
            }
            [[nodiscard]] Response inTrash() { return said({{"notes", listed(store_.trash())}}); }
            [[nodiscard]] Response attachments(const NoteInfo& note)
            {
                json list = json::array();
                for (const auto& each : store_.attachments(note.id))
                    list.push_back(described(each));
                return said({{"attachments", list}});
            }
            [[nodiscard]] Response file(const std::string& uuid)
            {
                const auto found = isUuid(uuid) ? store_.attachmentByUuid(foldCase(uuid)) : std::nullopt;
                if (!found)
                    throw Refusal{404, "not_found", "There is no such attachment."};
                requireReadable(*store_.info(found->noteId));
                Response response;
                response.file = vault_.attachmentFile(*found);
                response.fileName = found->fileName;
                // Not through a symbolic link, which could show any file of the user.
                std::error_code error;
                if (std::filesystem::symlink_status(response.file, error).type() != std::filesystem::file_type::regular ||
                    std::filesystem::symlink_status(response.file.parent_path(), error).type() != std::filesystem::file_type::directory)
                    throw Refusal{404, "file_missing", "The file of this attachment is missing."};
                return response;
            }

            // --- changing ------------------------------------------------------------------------

            [[nodiscard]] Response createTree()
            {
                const json body = sent({"name"});
                if (!body.contains("name"))
                    throw Refusal{400, "bad_request", "A tree needs a 'name'."};
                const Tree tree = store_.createTree(nameOf(body["name"], "name"));
                Response response = said(described(tree), 201);
                response.location = "/trees/" + tree.uuid;
                return done(response);
            }
            [[nodiscard]] Response changeTree(const Tree& tree)
            {
                const json body = sent({"name", "position"});
                Transaction transaction(store_.database());
                if (body.contains("name"))
                    store_.renameTree(tree.id, nameOf(body["name"], "name"));
                if (body.contains("position"))
                    store_.moveTree(tree.id, positionOf(body));
                transaction.commit();
                return done(shown(*store_.tree(tree.id)));
            }

            /// Only an empty one, so that nothing gets lost.
            [[nodiscard]] Response removeTree(const Tree& tree)
            {
                Transaction transaction(store_.database());
                const auto trashed = store_.trash();
                if (!store_.children(tree.id, std::nullopt).empty() || !store_.wantedNotes(tree.id).empty() || std::ranges::any_of(trashed, [&](const NoteInfo& note) { return note.treeId == tree.id; }) ||
                    std::ranges::any_of(tasks_.all(true), [&](const Task& task) { return task.treeId == tree.id; }) || treemd::core::sheet::sheetsWithContent(store_, tree.id) > 0)
                    throw Refusal{409, "not_empty", "The tree '" + tree.name + "' is not empty. Notes, also those in the trash, tasks, wanted names and sheets would be lost with it."};
                (void)store_.deleteTree(tree.id);
                transaction.commit();
                return removed();
            }

            /// Gives a note what stands in the request. The title comes behind the text, whose links may follow it, and between the
            /// aliases that go and those that come: a note cannot have its title as an alias, but the title of before it can.
            void take(const NoteInfo& note, const json& body, bool isNew)
            {
                if (body.contains("content"))
                    requireReadable(note);
                // The user can bring back what was before, unless they have switched the history off; not what is between the steps.
                if (!isNew && ((body.contains("content") && store_.note(note.id)->content != textOf(body["content"], "content", false)) || (body.contains("title") && nameOf(body["title"], "title") != note.title) ||
                               body.contains("tags") || body.contains("properties")))
                    store_.keepVersion(note.id);
                const Store::HistoryPause pause(store_, note.id);
                if (body.contains("content"))
                    store_.setContent(note.id, textOf(body["content"], "content", false));
                if (body.contains("tags"))
                {
                    const auto wanted = namesOf(body["tags"], "tags");
                    for (const auto& tag : store_.tags(note.id))
                        if (std::ranges::none_of(wanted, [&](const std::string& each) { return foldCase(each) == foldCase(tag); }))
                            store_.removeTag(note.id, tag);
                    for (const auto& tag : wanted)
                        store_.addTag(note.id, tag);
                }
                if (body.contains("aliases"))
                {
                    const auto wanted = namesOf(body["aliases"], "aliases");
                    for (const auto& alias : store_.aliases(note.id))
                        if (std::ranges::none_of(wanted, [&](const std::string& each) { return foldCase(each) == foldCase(alias); })) // or a link to it would count as one to nothing
                            store_.removeAlias(note.id, alias);
                }
                if (body.contains("title") && !isNew)
                    store_.setTitle(note.id, nameOf(body["title"], "title"));
                if (body.contains("aliases"))
                {
                    const auto wanted = namesOf(body["aliases"], "aliases");
                    for (const auto& alias : wanted)
                        store_.addAlias(note.id, alias);
                    store_.arrangeAliases(note.id, wanted);
                }
                if (body.contains("properties"))
                {
                    const auto wanted = propertiesOf(body["properties"]);
                    for (const auto& property : store_.properties(note.id)) // all of them: one that stays would keep its place
                        store_.removeProperty(note.id, property.key);
                    for (const auto& property : wanted)
                        store_.setProperty(note.id, property.key, property.value);
                }
                if (body.contains("favorite"))
                    store_.setFavorite(note.id, flagOf(body["favorite"], "favorite"));
            }
            /// The parent that the request names. Nothing: the note is to stand among the roots.
            [[nodiscard]] std::optional<NoteInfo> parentIn(const json& body)
            {
                if (!body.contains("parent") || body["parent"].is_null())
                    return std::nullopt;
                const NoteInfo parent = noteOf(textOf(body["parent"], "parent", true));
                if (parent.isProtected)
                    throw Refusal{403, "protected", "The parent note is protected, so nothing can be put below it."};
                return parent;
            }
            [[nodiscard]] Response createNote(const Tree& tree)
            {
                const json body = sent({"title", "content", "parent", "position", "tags", "aliases", "properties", "favorite", "template"});
                if (!body.contains("title"))
                    throw Refusal{400, "bad_request", "A note needs a 'title'."};
                NoteInfo note;
                try
                {
                    Transaction transaction(store_.database());
                    const auto parent = parentIn(body);
                    const auto below = parent ? std::optional(parent->id) : std::nullopt;
                    const std::string title = nameOf(body["title"], "title");
                    if (body.contains("template"))
                    {
                        const NoteInfo model = noteOf(textOf(body["template"], "template", true));
                        requireReadable(model);
                        note = *store_.info(createFromTemplate(vault_, model.id, tree.id, below, title, positionOf(body), Moment::now()).id);
                    }
                    else
                        note = store_.createNote(tree.id, below, title, positionOf(body));
                    take(note, body, true);
                    transaction.commit();
                }
                catch (...)
                {
                    // The files of the template are copied already, and nothing in the database leads to them any more.
                    if (!note.uuid.empty())
                        vault_.discardFiles(note.uuid);
                    throw;
                }
                Response response = shown(note, 201);
                response.location = "/notes/" + note.uuid;
                return done(response);
            }
            [[nodiscard]] Response change(const NoteInfo& note)
            {
                const json body = sent({"title", "content", "tags", "aliases", "properties", "favorite"});
                requireChangeable(note);
                Transaction transaction(store_.database());
                take(note, body, false);
                transaction.commit();
                return done(shown(note));
            }
            [[nodiscard]] Response append(const NoteInfo& note)
            {
                const json body = sent({"text"});
                if (!body.contains("text"))
                    throw Refusal{400, "bad_request", "'text' says what to add."};
                const std::string text = textOf(body["text"], "text", false);
                requireChangeable(note);
                requireReadable(note);
                const std::string before = store_.note(note.id)->content;
                store_.setContent(note.id, before + (before.empty() || before.back() == '\n' ? "" : "\n") + text);
                return done(shown(note));
            }
            [[nodiscard]] Response move(const NoteInfo& note)
            {
                const json body = sent({"tree", "parent", "position"});
                requireChangeable(note);
                std::optional<Id> parent = note.parentId;
                Id tree = note.treeId;
                if (body.contains("parent"))
                {
                    const auto wanted = parentIn(body);
                    parent = wanted ? std::optional(wanted->id) : std::nullopt;
                    tree = wanted ? wanted->treeId : tree;
                }
                if (body.contains("tree"))
                {
                    const Id wanted = treeOf(textOf(body["tree"], "tree", true)).id;
                    if (wanted != note.treeId && !body.contains("parent"))
                        parent = std::nullopt;
                    tree = wanted;
                }
                store_.moveNote(note.id, tree, parent, positionOf(body));
                return done(shown(note));
            }
            [[nodiscard]] Response trash(const NoteInfo& note)
            {
                requireChangeable(note);
                store_.trashNote(note.id);
                Response response;
                response.status = 204;
                return done(response);
            }
            /// All of it or nothing. Only what is in the database alone can be brought back, so files have no part in it.
            [[nodiscard]] Response together()
            {
                const auto parts = partsOf(request_);
                if (parts.empty() || parts.size() > MOST_TOGETHER)
                    throw Refusal{400, "bad_request", "'requests' has to be a list of 1 to " + std::to_string(MOST_TOGETHER) + " objects with 'method', 'path' and, if you like, 'if_match' and 'body'."};
                Transaction transaction(store_.database());
                json answers = json::array();
                for (const auto& part : parts)
                {
                    auto path = split(part.path, '/');
                    std::erase(path, "");
                    const std::string way = path.size() < 2 || path[0] != "notes" ? "" : part.method + (path.size() > 2 ? " " + path[2] : "") + (path.size() == 4 ? "/" : path.size() > 4 ? "?" : "");
                    if (!std::set<std::string>{"PATCH", "DELETE", "POST move", "POST restore", "POST sources", "PATCH sources/", "DELETE sources/"}.contains(way))
                        throw Refusal{400, "bad_request", "Only these requests can be done together: PATCH and DELETE of /notes/{id}, POST of its move, restore and sources, and PATCH and DELETE of one of its sources."};
                    const Response answer = Work(vault_, part, access_).run(); // throws what is refused, and all is as before
                    json said{{"status", answer.status}};
                    if (!answer.revision.empty())
                        said["revision"] = answer.revision;
                    if (!answer.location.empty())
                        said["location"] = answer.location;
                    answers.push_back(std::move(said));
                }
                transaction.commit();
                return done(said({{"answers", answers}}));
            }
            [[nodiscard]] Response restore(const NoteInfo& note)
            {
                if (!note.deleted)
                    throw Refusal{409, "not_in_trash", "The note is not in the trash."};
                vault_.restoreNote(note.id);
                return done(shown(note));
            }
            [[nodiscard]] Response attach(const NoteInfo& note)
            {
                const std::string name = trim(asked("name"));
                if (name.empty())
                    throw Refusal{400, "bad_request", "'name' in the address is the name of the file, whose content is the body of the request."};
                requireChangeable(note);
                requireReadable(note);
                const Attachment made = vault_.attachData(note.id, name, request_.body);
                Response response = said(described(made), 201);
                response.location = "/attachments/" + made.uuid;
                return done(response);
            }

            // --- earlier states ------------------------------------------------------------------

            [[nodiscard]] static json described(const Version& version) { return {{"id", version.id}, {"title", version.title}, {"written", isoTime(version.writtenAt)}}; }
            [[nodiscard]] Version versionOf(const NoteInfo& note, const std::string& number)
            {
                requireReadable(note);
                const auto version = store_.version(numberOf(number));
                if (!version || version->noteId != note.id)
                    throw Refusal{404, "not_found", "There is no such version."};
                return *version;
            }
            [[nodiscard]] Response versions(const NoteInfo& note)
            {
                requireReadable(note);
                json list = json::array();
                for (const auto& version : store_.versions(note.id))
                    list.push_back(described(version));
                return said({{"versions", list}});
            }
            [[nodiscard]] Response shown(const NoteInfo& note, const Version& version)
            {
                static constexpr const char* KINDS[] = {"same", "removed", "added"};
                json result = described(version);
                result["content"] = version.content;
                result["tags"] = version.hasDetails ? json(version.tags) : json(nullptr); // not known of a version that was kept by 0.7.3 or before
                result["properties"] = version.hasDetails ? json::object() : json(nullptr);
                for (const auto& property : version.properties)
                    result["properties"][property.key] = property.value;
                result["since"] = json::array(); // what was done to the text from then to now
                for (const auto& line : diffLines(version.content, store_.note(note.id)->content))
                    result["since"].push_back({KINDS[static_cast<std::size_t>(line.kind)], line.text});
                return said(result);
            }
            [[nodiscard]] Response restoreVersion(const NoteInfo& note, const std::string& number)
            {
                requireChangeable(note);
                const Version version = versionOf(note, number);
                store_.restoreVersion(version.id);
                return done(shown(note));
            }
            /// 0 for what is no number, which nothing has.
            [[nodiscard]] static Id numberOf(const std::string& text) { return text.empty() || text.size() > 15 || text.find_first_not_of("0123456789") != std::string::npos ? 0 : std::stoll(text); }

            // --- sources -------------------------------------------------------------------------

            [[nodiscard]] static json described(const Source& source)
            {
                return {{"id", source.uuid}, {"title", source.title}, {"kind", source.kind}, {"author", source.author}, {"year", source.year}, {"url", source.url}, {"description", source.description},
                        {"notes", source.notes}, {"created", isoTime(source.createdAt)}, {"updated", isoTime(source.updatedAt)}};
            }
            /// Of a note: the source is named, and can be asked for by itself.
            [[nodiscard]] static json described(const Citation& citation)
            {
                return {{"id", citation.uuid}, {"source", citation.source.uuid}, {"text", citation.text()}, {"page", citation.page}, {"chapter", citation.chapter}, {"remark", citation.remark}};
            }
            [[nodiscard]] static json listed(const std::vector<Citation>& citations)
            {
                json list = json::array();
                for (const auto& citation : citations)
                    list.push_back(described(citation));
                return list;
            }
            [[nodiscard]] Source sourceOf(const std::string& uuid)
            {
                if (const auto source = isUuid(uuid) ? sources_.sourceByUuid(uuid) : std::nullopt)
                    return *source;
                throw Refusal{404, "not_found", "There is no such source."};
            }
            [[nodiscard]] Citation citationOf(const NoteInfo& note, const std::string& uuid)
            {
                if (const auto citation = isUuid(uuid) ? sources_.citationByUuid(uuid) : std::nullopt; citation && citation->noteId == note.id)
                    return *citation;
                throw Refusal{404, "not_found", "The note does not refer to a source with this id."};
            }
            [[nodiscard]] Response shown(const Source& source)
            {
                json result = described(source);
                result["cited_by"] = json::array();
                for (const auto& citation : sources_.to(source.id))
                {
                    const NoteInfo note = *store_.info(citation.noteId);
                    result["cited_by"].push_back({{"id", note.uuid}, {"title", note.title}, {"tree", treeUuid(note.treeId)}, {"page", citation.page}, {"chapter", citation.chapter}, {"remark", citation.remark}});
                }
                return said(result);
            }
            [[nodiscard]] Response allSources()
            {
                json list = json::array();
                for (const auto& source : sources_.all(asked("find")))
                    list.push_back(described(source));
                return said({{"sources", list}});
            }
            void take(Source& source, const json& body)
            {
                if (body.contains("title"))
                    source.title = nameOf(body["title"], "title");
                for (const auto& [name, value] : {std::pair{"kind", &source.kind}, {"author", &source.author}, {"year", &source.year}, {"url", &source.url}})
                    if (body.contains(name))
                        *value = textOf(body[name], name, true);
                if (body.contains("description"))
                    source.description = textOf(body["description"], "description", false);
            }
            [[nodiscard]] Response createSource()
            {
                const json body = sent({"title", "kind", "author", "year", "url", "description"});
                if (!body.contains("title"))
                    throw Refusal{400, "bad_request", "A source needs a 'title'."};
                Source source;
                take(source, body);
                source = *sources_.source(sources_.save(source));
                Response response = said(described(source), 201);
                response.location = "/sources/" + source.uuid;
                return done(response);
            }
            [[nodiscard]] Response changeSource(Source source)
            {
                take(source, sent({"title", "kind", "author", "year", "url", "description"}));
                return done(shown(*sources_.source(sources_.save(source))));
            }
            [[nodiscard]] Response removeSource(const Source& source)
            {
                sources_.remove(source.id);
                return removed();
            }
            [[nodiscard]] Response sourcesOf(const NoteInfo& note) { return said({{"sources", listed(sources_.of(note.id))}}); }
            void take(Citation& citation, const json& body)
            {
                if (body.contains("source"))
                    citation.source = sourceOf(textOf(body["source"], "source", true));
                for (const auto& [name, value] : {std::pair{"page", &citation.page}, {"chapter", &citation.chapter}, {"remark", &citation.remark}})
                    if (body.contains(name))
                        *value = textOf(body[name], name, true);
            }
            [[nodiscard]] Response cite(const NoteInfo& note)
            {
                const json body = sent({"source", "page", "chapter", "remark"});
                if (!body.contains("source"))
                    throw Refusal{400, "bad_request", "'source' is the id of the source that the note refers to."};
                requireChangeable(note);
                Citation citation;
                citation.noteId = note.id;
                take(citation, body);
                citation = *sources_.citation(sources_.cite(citation));
                Response response = said(described(citation), 201);
                response.location = "/notes/" + note.uuid + "/sources/" + citation.uuid;
                return done(response);
            }
            [[nodiscard]] Response changeCitation(const NoteInfo& note, Citation citation)
            {
                const json body = sent({"source", "page", "chapter", "remark"});
                requireChangeable(note);
                take(citation, body);
                return done(said(described(*sources_.citation(sources_.cite(citation)))));
            }
            [[nodiscard]] Response removeCitation(const NoteInfo& note, const Citation& citation)
            {
                requireChangeable(note);
                sources_.removeCitation(citation.id);
                return removed();
            }

            // --- tasks and reminders -------------------------------------------------------------

            [[nodiscard]] json described(const Task& task)
            {
                const auto time = [](std::int64_t millis) { return millis == 0 ? json(nullptr) : json(isoTime(millis)); };
                json result{{"id", task.uuid}, {"title", task.title}, {"description", task.description}, {"group", task.group}, {"deadline", task.deadline.empty() ? json(nullptr) : json(task.deadline)},
                            {"repeat_days", task.repeatDays}, {"repeat_on", task.repeatOn.empty() ? json(nullptr) : json(task.repeatOn)}, {"asap", task.asap}, {"done", task.done()}, {"overdue", task.overdue(today())}, {"done_at", time(task.doneAt)}, {"last_done_at", time(task.lastDoneAt)},
                            {"created", isoTime(task.createdAt)}, {"tree", treeUuid(task.treeId)}, {"tree_name", task.treeName}, {"note", nullptr}, {"note_title", nullptr}};
                if (task.noteId)
                {
                    result["note"] = uuidOf(*task.noteId);
                    result["note_title"] = task.noteTitle; // empty if the note is in the trash
                }
                return result;
            }
            [[nodiscard]] json described(const Reminder& reminder)
            {
                return {{"id", reminder.uuid}, {"note", uuidOf(reminder.noteId)}, {"note_title", reminder.noteTitle}, {"tree", treeUuid(reminder.treeId)}, {"text", reminder.text}, {"due", isoTime(reminder.dueAt)},
                        {"is_due", reminder.dueAt <= nowMillis()}};
            }
            [[nodiscard]] Task taskOf(const std::string& uuid)
            {
                if (const auto task = isUuid(uuid) ? tasks_.taskByUuid(foldCase(uuid)) : std::nullopt)
                    return *task;
                throw Refusal{404, "not_found", "There is no such task."};
            }
            [[nodiscard]] Reminder reminderOf(const std::string& uuid)
            {
                if (const auto reminder = isUuid(uuid) ? tasks_.reminderByUuid(foldCase(uuid)) : std::nullopt)
                    return *reminder;
                throw Refusal{404, "not_found", "There is no such reminder."};
            }
            [[nodiscard]] Response shown(const Task& task) { return said(described(task)); }
            [[nodiscard]] Response allTasks()
            {
                const Id tree = wantedTree();
                const bool withDone = asked("done") == "true";
                json list = json::array();
                for (const auto& task : asked("note").empty() ? tasks_.all(withDone) : tasks_.ofNote(noteOf(asked("note")).id, withDone))
                    if ((tree == 0 || task.treeId == tree) && (asked("group").empty() || task.group == asked("group")) && (asked("overdue") != "true" || task.overdue(today())))
                        list.push_back(described(task));
                return said({{"tasks", list}, {"groups", tasks_.groups()}});
            }
            /// Gives a task what stands in the request.
            void take(Task& task, const json& body)
            {
                if (body.contains("title"))
                    task.title = nameOf(body["title"], "title");
                if (body.contains("description"))
                    task.description = textOf(body["description"], "description", false);
                if (body.contains("group"))
                    task.group = textOf(body["group"], "group", true);
                if (body.contains("deadline"))
                {
                    task.deadline = body["deadline"].is_null() ? std::string() : textOf(body["deadline"], "deadline", true);
                    if (!task.deadline.empty() && !isDate(task.deadline))
                        throw Refusal{400, "bad_request", "'deadline' has to be a day such as 2026-12-24, or null."};
                }
                if (body.contains("repeat_days"))
                {
                    task.repeatDays = daysOf(body["repeat_days"], "repeat_days", 0);
                    task.repeatOn.clear(); // also with 0, which is never
                }
                if (body.contains("repeat_on") && !body["repeat_on"].is_null())
                {
                    if (body.contains("repeat_days") && task.repeatDays > 0)
                        throw Refusal{400, "bad_request", "A task comes again either after 'repeat_days' or on 'repeat_on'."};
                    task.repeatOn = repetitionOf(textOf(body["repeat_on"], "repeat_on", true)).value_or("");
                    if (task.repeatOn.empty())
                        throw Refusal{400, "bad_request", "'repeat_on' has to be a day of the week such as \"monday\", a day of the month from \"1\" to \"31\", or null."};
                    task.repeatDays = 0;
                }
                else if (body.contains("repeat_on"))
                    task.repeatOn.clear();
                if (body.contains("asap"))
                    task.asap = flagOf(body["asap"], "asap");
                if (body.contains("tree"))
                {
                    task.treeId = treeOf(textOf(body["tree"], "tree", true)).id;
                    if (!body.contains("note"))
                        task.noteId.reset(); // or that of the note would count
                }
                if (body.contains("note"))
                    task.noteId = body["note"].is_null() ? std::nullopt : std::optional(noteOf(textOf(body["note"], "note", true)).id);
            }
            [[nodiscard]] static int daysOf(const json& value, const std::string& name, int least)
            {
                if (!value.is_number_unsigned() || value.get<std::uint64_t>() < static_cast<std::uint64_t>(least) || value.get<std::uint64_t>() > static_cast<std::uint64_t>(Tasks::MAX_DAYS))
                    throw Refusal{400, "bad_request", "'" + name + "' has to be a number of days from " + std::to_string(least) + " to " + std::to_string(Tasks::MAX_DAYS) + "."};
                return value.get<int>();
            }
            [[nodiscard]] Response createTask()
            {
                const json body = sent({"title", "description", "group", "deadline", "repeat_days", "repeat_on", "asap", "tree", "note"});
                if (!body.contains("title") || (!body.contains("tree") && (!body.contains("note") || body["note"].is_null())))
                    throw Refusal{400, "bad_request", "A task needs a 'title', and a 'note' or a 'tree' that it belongs to."};
                Task task;
                take(task, body);
                task = *tasks_.task(tasks_.save(task));
                Response response = said(described(task), 201);
                response.location = "/tasks/" + task.uuid;
                return done(response);
            }
            [[nodiscard]] Response changeTask(Task task)
            {
                const json body = sent({"title", "description", "group", "deadline", "repeat_days", "repeat_on", "asap", "tree", "note", "last_done_at"});
                take(task, body);
                Transaction transaction(store_.database());
                (void)tasks_.save(task);
                if (body.contains("last_done_at"))
                {
                    const auto time = body["last_done_at"].is_null() ? std::optional<std::int64_t>(0) : timeOf(textOf(body["last_done_at"], "last_done_at", true));
                    if (!time || *time < 0)
                        throw Refusal{400, "bad_request", "'last_done_at' has to be a time in UTC such as 2026-12-24T18:05:00Z, or null."};
                    tasks_.setLastDone(task.id, *time);
                }
                transaction.commit();
                return done(shown(*tasks_.task(task.id)));
            }
            [[nodiscard]] Response completeTask(const Task& task)
            {
                if (task.done())
                    throw Refusal{409, "done_already", "The task is done already."}; // so that one that repeats is not meant twice
                (void)tasks_.complete(task.id, today());
                return done(shown(*tasks_.task(task.id)));
            }
            [[nodiscard]] Response reopenTask(const Task& task)
            {
                tasks_.reopen(task.id);
                return done(shown(*tasks_.task(task.id)));
            }
            [[nodiscard]] static Response removed()
            {
                Response response;
                response.status = 204;
                return done(response);
            }
            [[nodiscard]] Response removeTask(const Task& task)
            {
                tasks_.remove(task.id);
                return removed();
            }
            [[nodiscard]] Response listed(const std::vector<Reminder>& reminders)
            {
                json list = json::array();
                for (const auto& reminder : reminders)
                    list.push_back(described(reminder));
                return said({{"reminders", list}});
            }
            [[nodiscard]] Response allReminders()
            {
                const Id tree = wantedTree();
                auto reminders = asked("due") == "true" ? tasks_.due(nowMillis()) : tasks_.reminders();
                std::erase_if(reminders, [tree](const Reminder& reminder) { return tree != 0 && reminder.treeId != tree; });
                return listed(reminders);
            }
            [[nodiscard]] Response remindersOf(const NoteInfo& note) { return listed(tasks_.remindersOf(note.id)); }
            [[nodiscard]] Response remind(const NoteInfo& note)
            {
                const json body = sent({"days", "text"});
                if (!body.contains("days"))
                    throw Refusal{400, "bad_request", "'days' says after how many days the note is to come back to mind."};
                const Id made = tasks_.remind(note.id, daysOf(body["days"], "days", 1), body.contains("text") ? textOf(body["text"], "text", true) : std::string(), nowMillis());
                const Reminder reminder = *tasks_.reminder(made);
                Response response = said(described(reminder), 201);
                response.location = "/reminders/" + reminder.uuid;
                return done(response);
            }
            [[nodiscard]] Response snooze(const Reminder& reminder)
            {
                const json body = sent({"due"});
                const auto due = body.contains("due") ? timeOf(textOf(body["due"], "due", true)) : std::nullopt;
                if (!due)
                    throw Refusal{400, "bad_request", "'due' has to be a time in UTC such as 2026-12-24T18:05:00Z, or 2026-12-24T18:05:00.250Z with at most thousandths."};
                tasks_.snooze(reminder.id, *due);
                return done(said(described(*tasks_.reminder(reminder.id))));
            }
            [[nodiscard]] Response removeReminder(const Reminder& reminder)
            {
                tasks_.removeReminder(reminder.id);
                return removed();
            }

            // --- the calendar and the graph ------------------------------------------------------

            [[nodiscard]] Response days()
            {
                const std::string from = asked("from"), to = asked("to");
                if (!isDate(from) || !isDate(to) || from > to || daysBetween(from, to) > 366)
                    throw Refusal{400, "bad_request", "'from' and 'to' have to be days such as 2026-12-24, not more than a year apart."};
                json result = json::object();
                for (const auto& [day, entries] : calendar(store_, from, to, today()))
                    for (const auto& entry : entries)
                    {
                        const bool isTask = entry.kind == CalendarEntry::Kind::Task, isReminder = entry.kind == CalendarEntry::Kind::Reminder;
                        json one{{"kind", isTask ? "task" : isReminder ? "reminder" : "note"}, {"text", entry.text}, {"note", entry.noteId != 0 ? json(uuidOf(entry.noteId)) : json(nullptr)}};
                        if (isTask)
                            one.update({{"task", tasks_.task(entry.id)->uuid}, {"done", entry.done}, {"overdue", entry.overdue}, {"again", entry.again}});
                        if (isReminder)
                            one.update({{"reminder", tasks_.reminder(entry.id)->uuid}, {"time", entry.time}});
                        result[day].push_back(one);
                    }
                return said({{"today", today()}, {"days", result}});
            }
            [[nodiscard]] Response graph()
            {
                GraphWish wish;
                const std::string scope = asked("scope");
                if (scope != "around" && scope != "tree" && scope != "all")
                    throw Refusal{400, "bad_request", "'scope' has to be around, tree or all."};
                wish.scope = scope == "around" ? GraphWish::Scope::Around : scope == "tree" ? GraphWish::Scope::Tree : GraphWish::Scope::All;
                if (wish.scope == GraphWish::Scope::Around)
                    wish.note = noteOf(asked("note")).id;
                if (const std::string depth = asked("depth"); !depth.empty())
                {
                    const Id wanted = numberOf(depth);
                    if (wanted < 1 || wanted > GraphWish::MOST_DEPTH)
                        throw Refusal{400, "bad_request", "'depth' has to be a number from 1 to " + std::to_string(GraphWish::MOST_DEPTH) + "."};
                    wish.depth = static_cast<int>(wanted);
                }
                if (wish.scope == GraphWish::Scope::Tree)
                    wish.tree = treeOf(asked("tree")).id;
                wish.parents = asked("parents") == "true";
                const NoteGraph found = noteGraph(store_, wish);
                json nodes = json::array(), edges = json::array();
                for (const auto& node : found.nodes)
                    nodes.push_back({{"note", node.isRoot ? json(nullptr) : json(uuidOf(node.id))}, {"tree", treeUuid(node.treeId)}, {"title", node.title}, {"links", node.links}, {"x", node.x}, {"y", node.y}});
                for (const auto& edge : found.edges)
                    edges.push_back({{"from", edge.from}, {"to", edge.to}, {"kind", edge.isLink ? "link" : "parent"}});
                return said({{"nodes", nodes}, {"edges", edges}, {"left_out", found.leftOut}});
            }

            // --- wanted notes, kept searches -----------------------------------------------------

            /// It stays the same as long as the name is in the list.
            [[nodiscard]] std::string idOf(const WantedNote& wanted) { return api::idOf(wanted.id, {treeUuid(wanted.treeId), wanted.title, std::to_string(wanted.createdAt)}); }
            /// Another one when the search gets another text: who has seen the one of before does not remove this one.
            [[nodiscard]] static std::string idOf(const SavedSearch& search) { return api::idOf(search.id, {search.name, search.query}); }

            [[nodiscard]] json described(const WantedNote& wanted)
            {
                return {{"id", idOf(wanted)}, {"tree", treeUuid(wanted.treeId)}, {"title", wanted.title}, {"by_link", wanted.byLink}, {"links", wanted.links}, {"exists", wanted.exists}, {"created", isoTime(wanted.createdAt)}};
            }
            [[nodiscard]] WantedNote wantedOf(const std::string& id)
            {
                if (const auto wanted = store_.wantedNote(numberOf(id.substr(0, id.find('-')))); wanted && idOf(*wanted) == id)
                    return *wanted;
                throw Refusal{404, "not_found", "There is no such wanted note."};
            }
            [[nodiscard]] Response wantedNotes(const Tree& tree)
            {
                json list = json::array();
                for (const auto& wanted : store_.wantedNotes(tree.id))
                    list.push_back(described(wanted));
                return said({{"wanted", list}});
            }
            [[nodiscard]] Response shown(const WantedNote& wanted)
            {
                json result = described(wanted);
                result["linked_from"] = json::array();
                for (const auto& note : store_.wantedBy(wanted.id))
                    result["linked_from"].push_back({{"id", note.uuid}, {"title", note.title}});
                return said(result);
            }
            [[nodiscard]] Response addWanted(const Tree& tree)
            {
                const json body = sent({"title", "separate"});
                if (!body.contains("title"))
                    throw Refusal{400, "bad_request", "A wanted note needs a 'title'."};
                const std::string title = nameOf(body["title"], "title");
                const bool isNew = store_.addWanted(tree.id, title, body.contains("separate") && flagOf(body["separate"], "separate"));
                return done(said(described(*store_.wantedNamed(tree.id, title)), isNew ? 201 : 200));
            }
            [[nodiscard]] Response removeWanted(const WantedNote& wanted)
            {
                store_.removeWanted(wanted.id);
                return removed();
            }
            [[nodiscard]] Response keepWanted(const WantedNote& wanted)
            {
                store_.keepWanted(wanted.id);
                return done(shown(*store_.wantedNote(wanted.id)));
            }
            [[nodiscard]] Response createWanted(const WantedNote& wanted)
            {
                const json body = request_.body.empty() ? json::object() : sent({"parent"});
                const auto parent = parentIn(body);
                const NoteInfo note = store_.createWanted(wanted.id, parent ? std::optional(parent->id) : std::nullopt);
                Response response = shown(note, 201);
                response.location = "/notes/" + note.uuid;
                return done(response);
            }
            [[nodiscard]] Response searches()
            {
                json list = json::array();
                for (const auto& search : store_.savedSearches())
                    list.push_back({{"id", idOf(search)}, {"name", search.name}, {"query", search.query}});
                return said({{"searches", list}});
            }
            [[nodiscard]] Response keepSearch()
            {
                const json body = sent({"name", "query"});
                if (!body.contains("name") || !body.contains("query"))
                    throw Refusal{400, "bad_request", "A kept search needs a 'name' and a 'query'."};
                store_.saveSearch(nameOf(body["name"], "name"), nameOf(body["query"], "query"));
                return done(searches());
            }
            [[nodiscard]] Response removeSearch(const std::string& id)
            {
                const auto kept = store_.savedSearches();
                const auto found = std::ranges::find_if(kept, [&id](const SavedSearch& search) { return idOf(search) == id; });
                if (found == kept.end())
                    throw Refusal{404, "not_found", "There is no such search."};
                store_.removeSavedSearch(found->id);
                return removed();
            }

            // --- notes that are made at once, and the rest ---------------------------------------

            [[nodiscard]] Response made(Id id)
            {
                const NoteInfo note = *store_.info(id);
                Response response = shown(note, 201);
                response.location = "/notes/" + note.uuid;
                return done(response);
            }
            /// The tree in which "Inbox" or "Daily notes" is made if it is not there yet. A vault has one of each, so once it is
            /// there, another tree cannot be had, and the note is not put where nobody has asked for it.
            [[nodiscard]] Id treeFor(const json& body, const std::optional<NoteInfo>& parent, Id otherwise)
            {
                if (!body.contains("tree"))
                    return otherwise;
                const Tree tree = treeOf(textOf(body["tree"], "tree", true));
                if (parent && parent->treeId != tree.id)
                    throw Refusal{409, "elsewhere", "The note '" + parent->title + "' of this vault is in the tree '" + store_.tree(parent->treeId)->name + "'. Leave 'tree' out, or move it first."};
                return tree.id;
            }
            [[nodiscard]] Response toInbox()
            {
                const json body = sent({"text", "tree"});
                const std::string text = body.contains("text") ? textOf(body["text"], "text", false) : std::string();
                if (trim(text).empty())
                    throw Refusal{400, "bad_request", "'text' is what the note is to say."};
                return made(addToInbox(vault_, treeFor(body, inboxParent(store_), 0), text));
            }
            [[nodiscard]] Response daily()
            {
                const json body = request_.body.empty() ? json::object() : sent({"day", "tree"});
                const std::string day = body.contains("day") ? textOf(body["day"], "day", true) : today();
                if (!isDate(day))
                    throw Refusal{400, "bad_request", "'day' has to be a day such as 2026-12-24."};
                const auto trees = store_.trees();
                if (trees.empty())
                    throw Refusal{409, "not_possible", "The vault has no tree yet."};
                const CreatedNote note = dailyNote(vault_, treeFor(body, dailyNotesParent(store_), trees.front().id), Moment::ofDay(day));
                return note.existed ? shown(*store_.info(note.id)) : made(note.id);
            }
            [[nodiscard]] Response makeHelp()
            {
                if (helpTree(store_))
                    throw Refusal{409, "exists", std::string("There is a tree '") + HELP_TREE + "' already. Only Tree MD itself can write it anew."};
                return made(writeHelp(vault_));
            }
            Vault& vault_;
            Store& store_;
            Tasks tasks_{store_};
            Sources sources_{store_};
            const Request& request_;
            Access access_;
            std::map<Id, std::string> trees_, uuids_;
        };
    }

    Response failure(int status, const std::string& code, const std::string& message)
    {
        Response response;
        response.status = status;
        response.body = dumped({{"error", {{"code", code}, {"message", message}}}});
        return response;
    }

    Response answer(Vault& vault, const Request& request, Access access)
    {
        try
        {
            if (isChange(request) && access != Access::Write)
                return failure(403, "read_only", "Only reading is allowed here.");
            return Work(vault, request, access).run();
        }
        catch (const Refusal& refusal)
        {
            Response response = failure(refusal.status, refusal.code, refusal.message);
            response.revision = refusal.revision;
            return response;
        }
        catch (const ModelError& error)
        {
            return failure(409, "not_possible", error.what());
        }
        catch (const std::exception& error)
        {
            return failure(500, "failed", error.what());
        }
    }
}
