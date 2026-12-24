#include "core/Api.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <functional>
#include <set>

#include <nlohmann/json.hpp>

#include "core/Calendar.hpp"
#include "core/CodeColors.hpp"
#include "core/Diff.hpp"
#include "core/Graph.hpp"
#include "core/Help.hpp"
#include "core/HtmlToMarkdown.hpp"
#include "core/Inbox.hpp"
#include "core/Markdown.hpp"
#include "core/Platform.hpp"
#include "core/Secrets.hpp"
#include "core/Tasks.hpp"
#include "core/Templates.hpp"
#include "core/Util.hpp"

namespace treemd::api
{
    // Keeps the order of the names, so that the answers can be read by people and properties stay as they are.
    using json = nlohmann::ordered_json;

    // --- tokens ----------------------------------------------------------------------------------

    namespace
    {
        constexpr std::string_view SECRET_PREFIX = "treemd_"; // so that it can be recognized where it should not be
    }

    std::pair<Token, std::string> newToken(const std::string& name, Access access)
    {
        std::uint8_t random[32];
        platform::randomBytes(random, sizeof random);
        std::string secret(SECRET_PREFIX);
        for (const std::uint8_t byte : random)
            for (const int half : {byte >> 4, byte & 15})
                secret += "0123456789abcdef"[half];
        std::string label = trim(name);
        std::ranges::replace_if(label, [](char c) { return static_cast<unsigned char>(c) < 32; }, ' ');
        return {{label.empty() ? "Token" : label, access, secrets::fingerprint(secret), nowMillis()}, secret};
    }

    const Token* tokenOf(const std::vector<Token>& tokens, std::string_view secret)
    {
        // The secret has 256 bits of chance, so a plain fingerprint is enough, and how long the comparison takes tells nothing
        // about the secret itself.
        const std::string print = secrets::fingerprint(secret);
        const auto found = std::ranges::find(tokens, print, &Token::fingerprint);
        return secret.empty() || found == tokens.end() ? nullptr : &*found;
    }

    std::string written(const Token& token) { return std::string(token.access == Access::Write ? "write" : "read") + "|" + std::to_string(token.createdAt) + "|" + token.fingerprint + "|" + token.name; }

    std::optional<Token> readToken(const std::string& line)
    {
        const auto parts = split(line, '|');
        if (parts.size() < 4 || (parts[0] != "read" && parts[0] != "write") || parts[2].size() != 64 || parts[2].find_first_not_of("0123456789abcdef") != std::string::npos)
            return std::nullopt;
        Token token{join({parts.begin() + 3, parts.end()}, "|"), parts[0] == "write" ? Access::Write : Access::Read, parts[2], 0};
        if (parts[1].empty() || parts[1].size() > 15 || parts[1].find_first_not_of("0123456789") != std::string::npos)
            return std::nullopt;
        token.createdAt = std::stoll(parts[1]);
        return token;
    }

    // --- requests --------------------------------------------------------------------------------

    bool isChange(std::string_view method, std::string_view path) { return method != "GET" && method != "HEAD" && path != "/markdown"; }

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

        /// The time of "2026-12-24T18:05:00Z", also with parts of a second.
        std::optional<std::int64_t> timeOf(const std::string& text)
        {
            int hour = 0, minute = 0, second = 0, end = 0;
            if (text.size() < 20 || text[10] != 'T' || text.back() != 'Z' || !isDate(text.substr(0, 10)) || std::sscanf(text.c_str() + 11, "%2d:%2d:%2d%n", &hour, &minute, &second, &end) != 3 || end != 8 ||
                hour < 0 || hour > 23 || minute < 0 || minute > 59 || second < 0 || second > 59 || (text[19] != 'Z' && text[19] != '.'))
                return std::nullopt;
            return ((daysBetween("1970-01-01", text.substr(0, 10)) * std::int64_t{24} + hour) * 60 + minute) * 60'000 + second * std::int64_t{1000};
        }

        // --- a markdown text as JSON; names are left out where they say nothing -----------------------

        json spansOf(const std::vector<md::Span>& spans)
        {
            static constexpr const char* KINDS[] = {"text", "code", "emphasis", "strong", "strike", "link", "image", "note", "break", "softbreak"};
            json list = json::array();
            for (const auto& span : spans)
            {
                json one{{"kind", KINDS[static_cast<std::size_t>(span.kind)]}};
                if (!span.text.empty())
                    one["text"] = span.text;
                if (!span.target.empty())
                    one["target"] = span.target;
                if (!span.title.empty())
                    one["title"] = span.title;
                if (span.embed)
                    one["embed"] = true;
                if (span.width > 0)
                    one["width"] = span.width;
                if (!span.children.empty())
                    one["spans"] = spansOf(span.children);
                list.push_back(std::move(one));
            }
            return list;
        }
        /// Places are told in units of UTF-16, as the strings of a browser count them; @p units has that number for each byte.
        json blocksOf(const std::vector<md::Block>& blocks, const std::vector<std::uint32_t>& units)
        {
            static constexpr const char* KINDS[] = {"document", "paragraph", "heading", "quote", "bullets", "numbers", "item", "code", "rule", "table", "row", "cell"};
            static constexpr const char* ALIGNS[] = {"", "left", "center", "right"};
            static constexpr const char* COLOURS[] = {"", "keyword", "type", "string", "number", "comment", "directive", "name", "added", "removed"};
            json list = json::array();
            for (const auto& block : blocks)
            {
                json one{{"kind", KINDS[static_cast<std::size_t>(block.kind)]}};
                if (block.place.offset != md::SourcePlace::UNKNOWN)
                    one["offset"] = units.at(block.place.offset);
                if (block.kind == md::BlockKind::Heading)
                    one["level"] = block.level;
                if (block.kind == md::BlockKind::OrderedList)
                    one["start"] = block.start;
                if (block.kind == md::BlockKind::BulletList || block.kind == md::BlockKind::OrderedList)
                    one["tight"] = block.tight;
                if (block.task)
                {
                    one["checked"] = block.checked;
                    one["mark"] = units.at(block.taskOffset);
                }
                if (block.header)
                    one["header"] = true;
                if (block.align != md::Align::Default)
                    one["align"] = ALIGNS[static_cast<std::size_t>(block.align)];
                if (block.kind == md::BlockKind::CodeBlock)
                {
                    one["language"] = block.info;
                    one["pieces"] = json::array();
                    const std::string language = code::languageOf(block.info);
                    for (const auto& piece : block.text.size() <= 100'000 ? code::colour(block.text, language) : std::vector<code::Piece>{{0, block.text.size(), code::Kind::Plain}})
                        one["pieces"].push_back({COLOURS[static_cast<std::size_t>(piece.kind)], block.text.substr(piece.begin, piece.end - piece.begin)});
                }
                if (!block.spans.empty())
                    one["spans"] = spansOf(block.spans);
                if (!block.children.empty())
                    one["blocks"] = blocksOf(block.children, units);
                list.push_back(std::move(one));
            }
            return list;
        }

        /// The titles that links to notes name, in the whole text.
        void collectLinks(const std::vector<md::Span>& spans, std::set<std::string>& into)
        {
            for (const auto& span : spans)
            {
                if (span.kind == md::SpanKind::WikiLink && !span.embed)
                    into.insert(span.target);
                collectLinks(span.children, into);
            }
        }
        void collectLinks(const std::vector<md::Block>& blocks, std::set<std::string>& into)
        {
            for (const auto& block : blocks)
            {
                collectLinks(block.spans, into);
                collectLinks(block.children, into);
            }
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
                    ways = {{"GET", [&] { return shown(treeOf(id)); }}, {"PATCH", [&] { return changeTree(treeOf(id)); }}};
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
                else if (first == "search" && path.size() == 1)
                    ways = {{"GET", [&] { return search(); }}};
                else if (first == "tags" && path.size() == 1)
                    ways = {{"GET", [&] { return tags(); }}};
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
                else if (first == "markdown" && path.size() == 1)
                    ways = {{"POST", [&] { return markdown(); }}};
                else if (first == "changes" && path.size() == 1)
                    ways = {{"GET", [&] { return said({{"change", changeMark()}, {"today", today()}}); }}};
                else
                    throw Refusal{404, "not_found", "There is nothing at this address."};

                const auto way = ways.find(request_.method == "HEAD" ? "GET" : request_.method);
                if (way == ways.end())
                {
                    std::vector<std::string> methods;
                    for (const auto& [method, unused] : ways)
                        methods.push_back(method);
                    Response response = failure(405, "method_not_allowed", "This address does not know the method " + request_.method + ".");
                    response.allow = join(methods, ", ");
                    return response;
                }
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
                    properties.push_back({nameOf(json(key), "properties"), textOf(text, "properties", true)});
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
            /// What a program has seen has to be what is there, or it would write over a change that it does not know.
            void requireSeen(const NoteInfo& note, bool always)
            {
                const std::string now = revision(note);
                std::string seen = trim(request_.ifMatch);
                if (seen.empty())
                {
                    if (always)
                        throw Refusal{428, "revision_required", "Send the ETag of the note as If-Match, or If-Match: * to write over whatever is there.", now};
                    return;
                }
                if (seen == "*")
                    return;
                if (startsWith(seen, "W/"))
                    seen.erase(0, 2);
                if (seen.size() >= 2 && seen.front() == '"' && seen.back() == '"')
                    seen = seen.substr(1, seen.size() - 2);
                if (seen != now)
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
                result["attachments"] = json::array();
                for (const auto& each : store_.attachments(info.id))
                    result["attachments"].push_back(described(each));
                result["linked_from"] = json::array();
                for (const auto& each : store_.backlinks(info.id))
                    result["linked_from"].push_back({{"id", each.uuid}, {"title", each.title}});
                Response response = said(result, status);
                response.revision = revision(info);
                return response;
            }

            // --- reading -------------------------------------------------------------------------

            [[nodiscard]] Response about()
            {
                return said({{"application", "tree-md"}, {"version", appVersion()}, {"api", 1}, {"access", access_ == Access::Write ? "write" : "read"}, {"vault", vault_.directory().filename().string()}, {"notes", store_.noteCount()}});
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
                for (const auto& hit : store_.search(text, limit()))
                {
                    // The words that were found stand between two signs.
                    std::string snippet;
                    json parts = json::array();
                    bool found = false;
                    std::string run;
                    const auto flush = [&] {
                        if (!run.empty())
                            parts.push_back({run, found});
                        snippet += run;
                        run.clear();
                    };
                    for (const char c : hit.snippet)
                    {
                        if (c != '\x01' && c != '\x02')
                        {
                            run += c;
                            continue;
                        }
                        flush();
                        found = c == '\x01';
                    }
                    flush();
                    json note = brief(hit.note);
                    note["path"] = store_.pathText(hit.note.id);
                    list.push_back({{"note", note}, {"snippet", snippet}, {"parts", parts}});
                }
                return said({{"hits", list}});
            }
            [[nodiscard]] Response tags()
            {
                json list = json::array();
                for (const auto& tag : store_.allTags())
                    list.push_back({{"name", tag.name}, {"notes", tag.notes}});
                return said({{"tags", list}});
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

            /// Gives a note what stands in the request. The title comes behind the text, whose links may follow it, and between the
            /// aliases that go and those that come: a note cannot have its title as an alias, but the title of before it can.
            void take(const NoteInfo& note, const json& body, bool isNew)
            {
                if (body.contains("content"))
                {
                    const std::string content = textOf(body["content"], "content", false);
                    requireReadable(note);
                    if (!isNew && store_.note(note.id)->content != content)
                        store_.keepVersion(note.id); // the user can bring it back, whatever was written over it
                    store_.setContent(note.id, content);
                }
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
                        if (std::ranges::find(wanted, alias) == wanted.end())
                            store_.removeAlias(note.id, alias);
                }
                if (body.contains("title") && !isNew)
                    store_.setTitle(note.id, nameOf(body["title"], "title"));
                if (body.contains("aliases"))
                    for (const auto& alias : namesOf(body["aliases"], "aliases"))
                        store_.addAlias(note.id, alias);
                if (body.contains("properties"))
                {
                    const auto wanted = propertiesOf(body["properties"]);
                    for (const auto& property : store_.properties(note.id))
                        if (std::ranges::find(wanted, property.key, &Property::key) == wanted.end())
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
                requireSeen(note, true);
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
                requireSeen(note, false);
                const std::string before = store_.note(note.id)->content;
                store_.setContent(note.id, before + (before.empty() || before.back() == '\n' ? "" : "\n") + text);
                return done(shown(note));
            }
            [[nodiscard]] Response move(const NoteInfo& note)
            {
                const json body = sent({"tree", "parent", "position"});
                requireChangeable(note);
                requireSeen(note, false);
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
                requireSeen(note, false);
                store_.trashNote(note.id);
                Response response;
                response.status = 204;
                return done(response);
            }
            [[nodiscard]] Response restore(const NoteInfo& note)
            {
                if (!note.deleted)
                    throw Refusal{409, "not_in_trash", "The note is not in the trash."};
                store_.restoreNote(note.id);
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
                result["since"] = json::array(); // what was done to the text from then to now
                for (const auto& line : diffLines(version.content, store_.note(note.id)->content))
                    result["since"].push_back({KINDS[static_cast<std::size_t>(line.kind)], line.text});
                return said(result);
            }
            [[nodiscard]] Response restoreVersion(const NoteInfo& note, const std::string& number)
            {
                requireChangeable(note);
                const Version version = versionOf(note, number);
                requireSeen(note, false);
                store_.restoreVersion(version.id);
                return done(shown(note));
            }
            /// 0 for what is no number, which nothing has.
            [[nodiscard]] static Id numberOf(const std::string& text) { return text.empty() || text.size() > 15 || text.find_first_not_of("0123456789") != std::string::npos ? 0 : std::stoll(text); }

            // --- tasks and reminders -------------------------------------------------------------

            [[nodiscard]] json described(const Task& task)
            {
                const auto time = [](std::int64_t millis) { return millis == 0 ? json(nullptr) : json(isoTime(millis)); };
                json result{{"id", task.uuid}, {"title", task.title}, {"description", task.description}, {"group", task.group}, {"deadline", task.deadline.empty() ? json(nullptr) : json(task.deadline)},
                            {"repeat_days", task.repeatDays}, {"asap", task.asap}, {"done", task.done()}, {"overdue", task.overdue(today())}, {"done_at", time(task.doneAt)}, {"last_done_at", time(task.lastDoneAt)},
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
                    task.repeatDays = daysOf(body["repeat_days"], "repeat_days", 0);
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
                const json body = sent({"title", "description", "group", "deadline", "repeat_days", "asap", "tree", "note"});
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
                take(task, sent({"title", "description", "group", "deadline", "repeat_days", "asap", "tree", "note"}));
                return done(shown(*tasks_.task(tasks_.save(task))));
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
                    throw Refusal{400, "bad_request", "'due' has to be a time in UTC such as 2026-12-24T18:05:00Z."};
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

            /// The numbers of these are given again when the last one is removed. So that a program with a list of before does not
            /// get hold of another one, the id tells also what it stands for.
            [[nodiscard]] static std::string idOf(Id number, const std::string& what) { return std::to_string(number) + "-" + secrets::fingerprint(what).substr(0, 12); }
            [[nodiscard]] static std::string idOf(const WantedNote& wanted) { return idOf(wanted.id, std::to_string(wanted.createdAt) + " " + foldCase(wanted.title)); }
            [[nodiscard]] static std::string idOf(const SavedSearch& search) { return idOf(search.id, search.name); }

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
                const json body = sent({"title"});
                if (!body.contains("title"))
                    throw Refusal{400, "bad_request", "A wanted note needs a 'title'."};
                const std::string title = nameOf(body["title"], "title");
                const bool isNew = store_.addWanted(tree.id, title);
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
            [[nodiscard]] Response toInbox()
            {
                const json body = sent({"text", "tree"});
                const std::string text = body.contains("text") ? textOf(body["text"], "text", false) : std::string();
                if (trim(text).empty())
                    throw Refusal{400, "bad_request", "'text' is what the note is to say."};
                return made(addToInbox(vault_, body.contains("tree") ? treeOf(textOf(body["tree"], "tree", true)).id : 0, text));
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
                const CreatedNote note = dailyNote(vault_, body.contains("tree") ? treeOf(textOf(body["tree"], "tree", true)).id : trees.front().id, Moment::ofDay(day));
                return note.existed ? shown(*store_.info(note.id)) : made(note.id);
            }
            [[nodiscard]] Response makeHelp()
            {
                if (helpTree(store_))
                    throw Refusal{409, "exists", std::string("There is a tree '") + HELP_TREE + "' already. Only Tree MD itself can write it anew."};
                return made(writeHelp(vault_));
            }
            [[nodiscard]] Response markdown()
            {
                const json body = sent({"text", "from", "html"});
                if (body.contains("html"))
                {
                    const auto made = html::toMarkdown(textOf(body["html"], "html", false));
                    return said({{"text", made ? json(*made) : json(nullptr)}}); // null: the plain text is as good
                }
                const std::string text = body.contains("text") ? textOf(body["text"], "text", false) : std::string();
                const Id from = body.contains("from") ? noteOf(textOf(body["from"], "from", true)).id : 0;
                std::vector<std::uint32_t> units;
                units.reserve(text.size() + 1);
                std::uint32_t count = 0;
                for (const char c : text)
                {
                    units.push_back(count);
                    const auto byte = static_cast<unsigned char>(c);
                    count += byte >= 0xF0 ? 2 : (byte & 0xC0) != 0x80 ? 1 : 0;
                }
                units.push_back(count);
                const auto blocks = md::parse(text).children;
                std::set<std::string> targets;
                collectLinks(blocks, targets);
                json notes = json::object();
                for (const auto& target : targets)
                {
                    notes[target] = json::array();
                    for (const auto& note : store_.resolveLink(target, from))
                        notes[target].push_back({{"id", note.uuid}, {"title", note.title}, {"path", store_.pathText(note.id)}});
                }
                return said({{"blocks", blocksOf(blocks, units)}, {"notes", notes}});
            }
            /// Another one after every change, and after every start of the program.
            [[nodiscard]] std::string changeMark()
            {
                static const std::int64_t begun = nowMillis();
                return std::to_string(begun) + "-" + std::to_string(store_.database().totalChanges());
            }

            Vault& vault_;
            Store& store_;
            Tasks tasks_{store_};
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
            if (isChange(request.method, request.path) && access != Access::Write)
                return failure(403, "read_only", "This token may only read.");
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
