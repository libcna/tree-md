#include "core/Api.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <functional>
#include <set>

#include <nlohmann/json.hpp>

#include "core/Platform.hpp"
#include "core/Secrets.hpp"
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

    bool isChange(std::string_view method) { return method != "GET" && method != "HEAD"; }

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

        /// One request on its way.
        class Work
        {
        public:
            Work(Vault& vault, const Request& request) : vault_(vault), store_(vault.store()), request_(request)
            {
                for (const auto& tree : store_.trees())
                    trees_.emplace(tree.id, tree.uuid);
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
                json result{{"id", note.uuid}, {"title", note.title}, {"tree", trees_[note.treeId]}, {"parent", nullptr}, {"children", note.childCount}, {"favorite", note.favorite},
                            {"protected", note.isProtected}, {"encrypted", note.isEncrypted}, {"trashed", note.deleted}, {"created", isoTime(note.createdAt)}, {"updated", isoTime(note.updatedAt)}};
                if (note.parentId)
                    result["parent"] = uuidOf(*note.parentId);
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
                return said({{"application", "tree-md"}, {"version", appVersion()}, {"api", 1}, {"vault", vault_.directory().filename().string()}, {"notes", store_.noteCount()}});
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
                    notes = store_.resolveLink(title);
                else if (const std::string tag = asked("tag"); !tag.empty())
                    notes = store_.notesWithTag(tag);
                else
                    notes = store_.quickFind(asked("find"), static_cast<int>(most), tree); // the last ones without a text
                std::erase_if(notes, [tree](const NoteInfo& note) { return tree != 0 && note.treeId != tree; });
                if (notes.size() > most)
                    notes.resize(most);
                return said({{"notes", listed(notes)}});
            }
            [[nodiscard]] Response search()
            {
                const std::string text = asked("q");
                if (trim(text).empty())
                    throw Refusal{400, "bad_request", "'q' says what to search for."};
                json list = json::array();
                for (const auto& hit : store_.search(text, limit()))
                {
                    std::string snippet = hit.snippet;
                    std::erase_if(snippet, [](char c) { return c == '\x01' || c == '\x02'; });
                    list.push_back({{"note", brief(hit.note)}, {"snippet", snippet}});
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

            /// Gives a note what stands in the request. The title comes last, as other notes may follow it.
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
                    for (const auto& alias : wanted)
                        store_.addAlias(note.id, alias);
                }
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
                if (body.contains("title") && !isNew)
                    store_.setTitle(note.id, nameOf(body["title"], "title"));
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
                const json body = sent({"title", "content", "parent", "position", "tags", "aliases", "properties", "favorite"});
                if (!body.contains("title"))
                    throw Refusal{400, "bad_request", "A note needs a 'title'."};
                Transaction transaction(store_.database());
                const auto parent = parentIn(body);
                const NoteInfo note = store_.createNote(tree.id, parent ? std::optional(parent->id) : std::nullopt, nameOf(body["title"], "title"), positionOf(body));
                take(note, body, true);
                transaction.commit();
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

            Vault& vault_;
            Store& store_;
            const Request& request_;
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
            if (isChange(request.method) && access != Access::Write)
                return failure(403, "read_only", "This token may only read.");
            return Work(vault, request).run();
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
