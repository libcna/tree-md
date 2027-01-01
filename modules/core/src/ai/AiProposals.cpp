#include <algorithm>
#include <array>
#include <set>

#include "treemd/core/ai/AiTools.hpp"
#include "treemd/core/Secrets.hpp"
#include "treemd/core/Tasks.hpp"
#include "treemd/core/utils/Utils.hpp"
#include "treemd/core/WikiLink.hpp"

// What Claude can propose, and how it is done and taken back. All of it goes through the internal API.
namespace treemd::core::ai
{
    using namespace tools;
    using namespace treemd::core::utils;

    namespace
    {
        using Kind = Proposal::Kind;

        json idOrNull(const std::string& id) { return id.empty() ? json(nullptr) : json(id); }
        std::string countOf(std::size_t count, const std::string& what) { return std::to_string(count) + " " + what + (count == 1 ? "" : "s"); }

        api::Request requestOf(const std::string& method, const std::string& path, const json& body = nullptr, const std::string& revision = {})
        {
            api::Request request;
            request.method = method;
            request.path = path;
            if (!body.is_null())
                request.body = dump(body);
            request.ifMatch = revision;
            return request;
        }
        /// Does all of them or none.
        json together(const Ask& ask, const std::vector<api::Request>& requests)
        {
            json parts = json::array();
            for (const auto& each : requests)
            {
                json part{{"method", each.method}, {"path", each.path}};
                if (!each.ifMatch.empty())
                    part["if_match"] = each.ifMatch;
                if (!each.body.empty())
                    part["body"] = json::parse(each.body);
                parts.push_back(std::move(part));
            }
            return change(ask, "POST", "/together", {{"requests", parts}}).note.at("answers");
        }

        /// Whether a note is where a proposal wants to move it.
        bool isInPlace(const Ask& ask, const Proposal& proposal, const json& note)
        {
            if (parentOf(note) != proposal.parent || note.at("tree") != proposal.tree)
                return false;
            if (!proposal.position)
                return true;
            std::size_t beside = 0;
            const json all = get(ask, "/trees/" + proposal.tree + "/notes").at("notes");
            for (const auto& each : all)
                beside += parentOf(each) == proposal.parent ? 1 : 0;
            return positionOf(ask, note) == std::min(*proposal.position, beside - 1);
        }

        // --- the name of a tag -----------------------------------------------------------------------

        struct Tagged
        {
            std::vector<std::string> notes;       ///< their identifiers
            std::vector<std::string> isProtected; ///< the titles of those that cannot be changed
            std::size_t all = 0;                  ///< how many have it, also if they are too many to be listed
        };
        Tagged notesWith(const Ask& ask, const std::string& tag, const std::string& tree)
        {
            std::map<std::string, std::string> query{{"tag", tag}, {"limit", "1000"}};
            if (!tree.empty())
                query["tree"] = tree;
            Tagged result;
            const json list = get(ask, "/notes", query).at("notes");
            query.erase("tag");
            query.erase("limit");
            const json tags = get(ask, "/tags", query).at("tags");
            for (const auto& each : tags)
                if (foldCase(textOf(each, "name")) == foldCase(tag))
                    result.all += each.at("notes").get<std::size_t>();
            for (const auto& each : list)
                if (each.at("protected").get<bool>())
                    result.isProtected.push_back(textOf(each, "title"));
                else
                    result.notes.push_back(textOf(each, "id"));
            return result;
        }

        void renameTag(Proposal& proposal, const Ask& ask)
        {
            std::vector<api::Request> requests;
            std::vector<std::vector<std::string>> before;
            const Tagged tagged = notesWith(ask, proposal.former, proposal.tree);
            if (tagged.all > tagged.notes.size() + tagged.isProtected.size())
                throw Problem("More notes have the tag '" + proposal.former + "' than can be changed at once.");
            for (const auto& id : tagged.notes)
            {
                const auto [note, revision] = getNote(ask, id);
                if (!proposal.scope.contains(id))
                    throw Problem("'" + textOf(note, "title") + "' has the tag, too, since this was proposed. Ask Claude to look again.");
                before.push_back(note.at("tags").get<std::vector<std::string>>());
                std::vector<std::string> tags;
                std::set<std::string> present;
                for (const auto& tag : before.back())
                    if (const std::string& name = foldCase(tag) == foldCase(proposal.former) ? proposal.title : tag; present.insert(foldCase(name)).second)
                        tags.push_back(name);
                requests.push_back(requestOf("PATCH", "/notes/" + id, {{"tags", tags}}, revision));
            }
            if (requests.empty())
                throw Problem("No note has the tag '" + proposal.former + "' any more.");
            const json answers = together(ask, requests);
            proposal.undo.clear();
            for (std::size_t i = 0; i < requests.size(); ++i)
                proposal.undo.push_back(requestOf("PATCH", requests[i].path, {{"tags", before[i]}}, textOf(answers.at(i), "revision")));
        }

        // --- several notes become one ----------------------------------------------------------------

        void requireSameTexts(const Proposal& proposal, const Ask& ask)
        {
            for (const auto& each : proposal.merged)
                if (const json note = getNote(ask, each.note).note; note.at("trashed").get<bool>() || secrets::fingerprint(contentOf(note)) != each.revision)
                    throw Problem("'" + textOf(note, "title") + "' was changed since Claude has read it.");
        }

        /// What cannot go over to another note stays where it is.
        void requireNothingOfItsOwn(const Ask& ask, const json& note)
        {
            const std::string id = textOf(note, "id"), title = textOf(note, "title");
            if (!note.at("attachments").empty())
                throw Problem("'" + title + "' has attachments, which belong to it. It cannot be merged into another note.");
            if (!get(ask, "/tasks", {{"note", id}, {"done", "true"}}).at("tasks").empty() || !get(ask, "/notes/" + id + "/reminders").at("reminders").empty())
                throw Problem("'" + title + "' has tasks or reminders, which belong to it. It cannot be merged into another note.");
        }

        void proposeMerge(Proposal& proposal, const json& input, const Sight& sight, const Reads& read)
        {
            const auto ids = texts(input, "notes");
            if (ids.size() < 2 || ids.size() > 20)
                throw Problem("'notes' has to have 2 to 20 notes; the first one is the one that stays.");
            std::vector<json> notes;
            std::set<std::string> known;
            for (const auto& id : ids)
            {
                notes.push_back(sight.see(id).note);
                const json& note = notes.back();
                const std::string its = textOf(note, "id"), title = "'" + textOf(note, "title") + "'";
                if (!known.insert(its).second)
                    throw Problem(title + " is there twice.");
                requireChangeable(note);
                const std::string mark = secrets::fingerprint(contentOf(note));
                if (const auto seen = read.find(its); seen == read.end() || seen->second.text != mark)
                    throw Problem("Read " + title + " as it is now before you propose to merge it.");
                proposal.merged.push_back({its, mark});
            }
            proposal.kind = Kind::Merge;
            proposal.note = textOf(notes[0], "id");
            proposal.noteTitle = textOf(notes[0], "title");
            proposal.title = trim(textOr(input, "title"));
            std::string all = contentOf(notes[0]);
            std::string content = trim(all);
            std::vector<std::string> titles, byId;
            std::size_t links = 0, requests = notes.size(); // one for each note
            for (std::size_t i = 1; i < notes.size(); ++i)
            {
                const json& note = notes[i];
                const std::string id = textOf(note, "id"), title = textOf(note, "title");
                titles.push_back(title);
                requireNothingOfItsOwn(sight.ask, note);
                requests += note.at("sources").size();
                for (const auto& each : notesBelow(sight.ask, note))
                {
                    if (known.contains(textOf(each, "id")))
                        throw Problem("'" + textOf(each, "title") + "' is below '" + title + "'. Only the first note may have others of them below it.");
                    if (parentOf(each) == id && each.at("protected").get<bool>())
                        throw Problem("'" + textOf(each, "title") + "', which is below '" + title + "', is protected and cannot be moved.");
                    proposal.scope.insert(textOf(each, "id"));
                    if (parentOf(each) == id)
                        ++requests;
                }
                for (const auto& each : note.at("linked_from"))
                {
                    if (known.contains(textOf(each, "id")))
                        continue;
                    ++links;
                    const json from = getNote(sight.ask, textOf(each, "id")).note;
                    if (from.at("content").is_string() && textOf(from, "content").find(id) != std::string::npos)
                        byId.push_back(textOf(each, "title"));
                }
                const std::string own = contentOf(note);
                all += "\n" + own;
                if (const std::string part = trim(asNote(own, title)); !part.empty())
                    content += (content.empty() ? "" : "\n\n") + ("## " + title) + "\n\n" + part;
            }
            if (requests > api::MOST_TOGETHER)
                throw Problem("There are too many notes below them, or too many sources, to do this at once.");
            if (isThere(input, "content"))
            {
                for (const json& note : notes)
                    if (read.at(textOf(note, "id")).lines.size() < linesOf(contentOf(note)).size() && !contentOf(note).empty())
                        throw Problem("You have not read all of '" + textOf(note, "title") + "'. Read on first, or leave 'content' out.");
                content = trim(text(input, "content"));
                requireNoNewPictures(all, content);
            }
            proposal.content = content.empty() ? content : content + "\n";
            proposal.words = "Merge " + quotedList(titles) + " into '" + proposal.noteTitle + "'" + (proposal.title.empty() || proposal.title == proposal.noteTitle ? "" : ", which gets the title '" + proposal.title + "'");
            proposal.remark = titles.size() == 1 ? "'" + titles[0] + "' goes into the trash; its name becomes another name of the note that stays"
                                                 : "The other notes go into the trash; their names become other names of the one that stays";
            proposal.remark += links == 0 ? std::string(".") : ", so that links by the name lead there.";
            if (const std::size_t below = proposal.scope.size(); below > 0)
                proposal.remark += below == 1 ? std::string(" The note below comes along.") : " The " + std::to_string(below) + " notes below come along.";
            if (!byId.empty())
                proposal.remark += " Links by the identifier do not follow; they are in " + quotedList(byId) + ".";
        }

        void merge(Proposal& proposal, const Ask& ask)
        {
            requireSameTexts(proposal, ask);
            const auto [target, revision] = getNote(ask, proposal.note);
            requireChangeable(target);
            const std::string at = "/notes/" + proposal.note, title = proposal.title.empty() ? textOf(target, "title") : proposal.title;
            std::vector<api::Request> moves, removals, sources, back, restores;
            const auto formerTags = target.at("tags").get<std::vector<std::string>>(), formerAliases = target.at("aliases").get<std::vector<std::string>>();
            auto tags = formerTags, aliases = formerAliases;
            const Pairs formerProperties = propertiesOf(target);
            Pairs properties = formerProperties;
            const auto addOnce = [](std::vector<std::string>& names, const std::string& name) {
                if (std::ranges::none_of(names, [&](const std::string& each) { return foldCase(each) == foldCase(name); }))
                    names.push_back(name);
            };
            const auto placeOf = [](const json& source) { return dump({source.at("source"), source.at("page"), source.at("chapter")}); };
            std::set<std::string> places, below;
            for (const auto& each : target.at("sources"))
                places.insert(placeOf(each));
            for (std::size_t i = 1; i < proposal.merged.size(); ++i)
            {
                const auto [note, its] = getNote(ask, proposal.merged[i].note);
                requireChangeable(note);
                requireNothingOfItsOwn(ask, note);
                const std::string id = textOf(note, "id");
                std::size_t position = 0;
                for (const auto& each : notesBelow(ask, note))
                {
                    below.insert(textOf(each, "id"));
                    if (parentOf(each) == id)
                    {
                        moves.push_back(requestOf("POST", "/notes/" + textOf(each, "id") + "/move", {{"parent", proposal.note}}));
                        back.push_back(requestOf("POST", "/notes/" + textOf(each, "id") + "/move", {{"tree", note.at("tree")}, {"parent", id}, {"position", position++}}));
                    }
                }
                removals.push_back(requestOf("DELETE", "/notes/" + id, nullptr, its));
                restores.push_back(requestOf("POST", "/notes/" + id + "/restore"));
                for (const auto& tag : note.at("tags"))
                    addOnce(tags, tag.get<std::string>());
                if (foldCase(textOf(note, "title")) != foldCase(title))
                    addOnce(aliases, textOf(note, "title"));
                for (const auto& alias : note.at("aliases"))
                    if (foldCase(alias.get<std::string>()) != foldCase(title))
                        addOnce(aliases, alias.get<std::string>());
                for (const auto& [key, value] : propertiesOf(note))
                    if (std::ranges::none_of(properties, [&](const auto& each) { return foldCase(each.first) == foldCase(key); }))
                        properties.emplace_back(key, value);
                for (const auto& each : note.at("sources"))
                    if (places.insert(placeOf(each)).second)
                        sources.push_back(requestOf("POST", at + "/sources", {{"source", each.at("source")}, {"page", each.at("page")}, {"chapter", each.at("chapter")}, {"remark", each.at("remark")}}));
            }
            if (below != proposal.scope)
                throw Problem("There are other notes below them than when this was proposed. Ask Claude to look again.");
            std::vector<api::Request> requests = moves;
            requests.insert(requests.end(), removals.begin(), removals.end());
            requests.push_back(requestOf("PATCH", at, {{"title", title}, {"content", proposal.content}, {"tags", tags}, {"aliases", aliases}, {"properties", objectOf(properties)}}, revision));
            const std::size_t first = requests.size();
            requests.insert(requests.end(), sources.begin(), sources.end());
            const json answers = together(ask, requests);

            // Back the other way round: the names have to be free before the notes come back.
            proposal.undo.clear();
            for (std::size_t i = first; i < requests.size(); ++i)
                proposal.undo.push_back(requestOf("DELETE", textOf(answers.at(i), "location")));
            proposal.undo.push_back(requestOf("PATCH", at, {{"title", target.at("title")}, {"content", target.at("content")}, {"tags", formerTags}, {"aliases", formerAliases}, {"properties", objectOf(formerProperties)}}));
            proposal.undo.insert(proposal.undo.end(), restores.begin(), restores.end());
            proposal.undo.insert(proposal.undo.end(), back.begin(), back.end());
            proposal.undo.front().ifMatch = getNote(ask, proposal.note).revision;
        }

        // --- to another place, or into the trash -----------------------------------------------------

        std::set<std::string> idsOf(const std::vector<json>& notes)
        {
            std::set<std::string> ids;
            for (const auto& each : notes)
                ids.insert(textOf(each, "id"));
            return ids;
        }

        struct Inside
        {
            std::set<std::string> scope; ///< everything by its identifier
            std::size_t reminders = 0, files = 0;
        };
        /// What goes into the trash with a note, or is silent then.
        Inside insideOf(const Ask& ask, const json& note, const std::vector<json>& below)
        {
            Inside result;
            std::set<std::string> notes{textOf(note, "id")};
            for (const auto& each : below)
                notes.insert(textOf(each, "id"));
            const json all = get(ask, "/reminders", {{"tree", textOf(note, "tree")}}).at("reminders");
            for (const auto& each : all)
                if (notes.contains(textOf(each, "note")))
                {
                    ++result.reminders;
                    result.scope.insert(textOf(each, "id"));
                }
            for (const auto& id : notes)
            {
                const json files = get(ask, "/notes/" + id + "/attachments").at("attachments");
                result.files += files.size();
                for (const auto& each : files)
                    result.scope.insert(textOf(each, "id"));
            }
            result.scope.merge(notes);
            return result;
        }

        // --- tasks and reminders ---------------------------------------------------------------------

        constexpr std::array<const char*, 7> TASK_FIELDS{"title", "description", "group", "deadline", "repeat_days", "repeat_on", "asap"};
        json fieldsOf(const json& task)
        {
            json result = json::object();
            for (const char* key : TASK_FIELDS)
                result[key] = task.at(key);
            return result;
        }
        /// All that ticking it off may change.
        json formerOf(const json& task)
        {
            json result = fieldsOf(task);
            result["last_done_at"] = task.at("last_done_at");
            return result;
        }
        /// What must not have changed if a task is to be brought back to what it was.
        std::string markOf(const json& task) { return dump(formerOf(task)) + dump(task.at("done")) + dump(task.at("note")) + dump(task.at("tree")); }
        std::string markOfReminder(const json& reminder) { return dump(reminder.at("text")) + dump(reminder.at("due")); }

        void proposeTask(Proposal& proposal, const json& input, const Sight& sight)
        {
            const std::string action = text(input, "action");
            proposal.kind = Kind::Task;
            if (action != "add" && action != "change" && action != "complete")
                throw Problem("'action' has to be add, change or complete.");
            json present;
            if (action != "add")
            {
                proposal.task = text(input, "task");
                if (!isUuid(proposal.task))
                    throw Problem("'" + proposal.task + "' is no id of a task.");
                present = get(sight.ask, "/tasks/" + proposal.task);
                if (!sight.has(present))
                    throw Problem("This task is in a tree that the user has not opened to you.");
                if (present.at("done").get<bool>())
                    throw Problem("This task is done already.");
                proposal.mark = markOf(present); // the user agrees to the change of this one
            }
            if (action == "complete")
            {
                proposal.words = "Tick off the task '" + textOf(present, "title") + "'";
                return;
            }
            json body = json::object();
            std::vector<std::string> said;
            if (const std::string title = trim(textOr(input, "title")); !title.empty())
                body["title"] = title;
            else if (action == "add")
                throw Problem("A new task needs a 'title'.");
            if (const std::string words = trim(textOr(input, "description")); !words.empty())
            {
                body["description"] = words;
                said.push_back("described by '" + shortened(words) + "'");
            }
            if (const std::string group = trim(textOr(input, "group")); !group.empty())
            {
                body["group"] = group;
                said.push_back("in the group '" + group + "'");
            }
            if (const std::string day = trim(textOr(input, "deadline")); !day.empty())
            {
                if (day != "none" && !isDate(day))
                    throw Problem("'deadline' has to be a day such as 2027-01-31, or none.");
                body["deadline"] = day == "none" ? json(nullptr) : json(day);
                said.push_back(day == "none" ? "without a deadline" : "until " + day);
            }
            if (isThere(input, "repeat_days"))
            {
                const std::size_t days = numberOf(input, "repeat_days", 0);
                body["repeat_days"] = days;
                said.push_back(days == 0 ? "only once" : "again every " + countOf(days, "day"));
            }
            if (const std::string on = trim(textOr(input, "repeat_on")); !on.empty())
            {
                Task again;
                again.repeatOn = repetitionOf(on).value_or("");
                if (again.repeatOn.empty() || (body.contains("repeat_days") && body.at("repeat_days") != 0))
                    throw Problem("'repeat_on' has to be a day such as monday, or a day of the month from 1 to 31, and then without 'repeat_days'.");
                body["repeat_on"] = again.repeatOn;
                said.push_back("again " + again.repetition());
            }
            else if (body.contains("repeat_days"))
                body["repeat_on"] = nullptr; // not on a day any more either
            if (action == "add")
            {
                const std::string note = textOr(input, "note"), tree = textOr(input, "tree");
                if (note.empty() == tree.empty())
                    throw Problem("A new task needs the 'note' or the 'tree' that it belongs to.");
                if (!note.empty())
                {
                    const json seen = sight.see(note).note;
                    body["note"] = seen.at("id");
                    proposal.words = "Add the task '" + textOf(body, "title") + "' to '" + textOf(seen, "title") + "'";
                }
                else
                {
                    const json seen = sight.seeTree(tree);
                    body["tree"] = seen.at("id");
                    proposal.words = "Add the task '" + textOf(body, "title") + "' to the tree '" + textOf(seen, "name") + "'";
                }
            }
            else
            {
                if (std::ranges::all_of(body.items(), [&](const auto& each) { return present.at(each.key()) == each.value(); }))
                    throw Problem("This would change nothing.");
                proposal.words = "Change the task '" + textOf(present, "title") + "'";
                if (body.contains("title") && body["title"] != present.at("title"))
                    said.insert(said.begin(), "to '" + textOf(body, "title") + "'");
            }
            for (const auto& each : said)
                proposal.words += ", " + each;
            proposal.body = dump(body);
        }

        void doTask(Proposal& proposal, const Ask& ask)
        {
            if (proposal.task.empty())
            {
                const json made = change(ask, "POST", "/tasks", json::parse(proposal.body)).note;
                proposal.made = {{textOf(made, "id"), markOf(made)}};
                return;
            }
            const std::string at = "/tasks/" + proposal.task;
            const json before = get(ask, at);
            if (markOf(before) != proposal.mark)
                throw Problem("The task was changed since Claude has seen it.");
            const json after = proposal.body.empty() ? change(ask, "POST", at + "/complete", nullptr).note : change(ask, "PATCH", at, json::parse(proposal.body)).note;
            proposal.former = dump(formerOf(before));
            proposal.made = {{proposal.task, markOf(after)}};
        }
        void takeBackTask(Proposal& proposal, const Ask& ask)
        {
            const auto& [id, mark] = proposal.made.at(0);
            const json now = get(ask, "/tasks/" + id);
            if (markOf(now) != mark)
                throw Problem("The task was changed since.");
            if (proposal.task.empty())
                (void)change(ask, "DELETE", "/tasks/" + id, nullptr);
            else if (now.at("done").get<bool>())
                (void)change(ask, "POST", "/tasks/" + id + "/reopen", nullptr);
            else // also one that repeats and was put off by ticking it off
                (void)change(ask, "PATCH", "/tasks/" + id, json::parse(proposal.former));
            proposal.made.clear();
        }

        /// Whether nothing has come below these notes, which go back to where they were, since the user has agreed to moving them.
        void requireNoOthers(const Proposal& proposal, std::set<std::string> back, const std::vector<json>& below)
        {
            for (const auto& each : below) // those above come first
                if (back.contains(parentOf(each)))
                {
                    if (!proposal.scope.contains(textOf(each, "id")))
                        throw Problem("'" + textOf(each, "title") + "' was put there since and would go along. Move it to another place first.");
                    back.insert(textOf(each, "id"));
                }
        }

        /// Those that are not a change of one note. False: it is none of them.
        bool applyOther(Proposal& proposal, const Ask& ask)
        {
            switch (proposal.kind)
            {
            case Kind::Merge: merge(proposal, ask); return true;
            case Kind::TagName: renameTag(proposal, ask); return true;
            case Kind::Task: doTask(proposal, ask); return true;
            case Kind::Reminder:
            {
                if (proposal.title <= today())
                    throw Problem("This day has come already.");
                json body = json::parse(proposal.body);
                body["days"] = daysBetween(today(), proposal.title);
                const json made = change(ask, "POST", "/notes/" + proposal.note + "/reminders", body).note;
                proposal.made = {{textOf(made, "id"), markOfReminder(made)}};
                return true;
            }
            case Kind::NewTree: proposal.made = {{textOf(change(ask, "POST", "/trees", {{"name", proposal.title}}).note, "id"), {}}}; return true;
            case Kind::TreeName:
                if (textOf(get(ask, "/trees/" + proposal.tree), "name") != proposal.former)
                    throw Problem("The tree has another name meanwhile.");
                (void)change(ask, "PATCH", "/trees/" + proposal.tree, {{"name", proposal.title}});
                return true;
            default: return false;
            }
        }
        bool takeBackOther(Proposal& proposal, const Ask& ask)
        {
            switch (proposal.kind)
            {
            case Kind::Merge:
            {
                std::set<std::string> back;
                for (const auto& each : proposal.undo)
                    if (each.path.ends_with("/move"))
                    {
                        const json note = getNote(ask, split(each.path, '/').at(2)).note;
                        if (parentOf(note) != proposal.note)
                            throw Problem("'" + textOf(note, "title") + "' was moved since.");
                        back.insert(textOf(note, "id"));
                    }
                requireNoOthers(proposal, back, notesBelow(ask, getNote(ask, proposal.note).note));
            }
                [[fallthrough]];
            case Kind::TagName:
                (void)together(ask, proposal.undo);
                proposal.undo.clear();
                return true;
            case Kind::Task: takeBackTask(proposal, ask); return true;
            case Kind::Reminder:
                if (markOfReminder(get(ask, "/reminders/" + proposal.made.at(0).note)) != proposal.made.at(0).revision)
                    throw Problem("The reminder was changed since.");
                (void)change(ask, "DELETE", "/reminders/" + proposal.made.at(0).note, nullptr);
                proposal.made.clear();
                return true;
            case Kind::NewTree:
                (void)change(ask, "DELETE", "/trees/" + proposal.made.at(0).note, nullptr); // refused unless it is empty
                proposal.made.clear();
                return true;
            case Kind::TreeName:
                if (textOf(get(ask, "/trees/" + proposal.tree), "name") != proposal.title)
                    throw Problem("The tree has another name meanwhile.");
                (void)change(ask, "PATCH", "/trees/" + proposal.tree, {{"name", proposal.former}});
                return true;
            default: return false;
            }
        }
    }

    Proposal tools::propose(const std::string& tool, const json& input, const Sight& sight, const Reads& read, const Reads& known)
    {
        Proposal proposal;
        proposal.reason = trim(text(input, "reason"));
        const auto see = [&sight](const std::string& id) { return sight.see(id).note; };
        if (tool == "propose_note")
        {
            const std::string below = textOr(input, "below"), tree = textOr(input, "tree");
            if (below.empty() == tree.empty())
                throw Problem("Give either 'below' or 'tree'.");
            proposal.kind = Kind::NewNote;
            if (!below.empty())
            {
                const json above = see(below);
                if (above.at("protected").get<bool>())
                    throw Problem("'" + textOf(above, "title") + "' is protected, so nothing can be put below it.");
                proposal.note = textOf(above, "id");
                proposal.noteTitle = textOf(above, "title");
                proposal.tree = textOf(above, "tree");
            }
            else
            {
                const json found = sight.seeTree(tree);
                proposal.tree = textOf(found, "id");
                proposal.noteTitle = textOf(found, "name");
            }
            proposal.title = trim(text(input, "title"));
            proposal.content = trim(text(input, "content")) + "\n";
            requireNoNewPictures({}, proposal.content);
        }
        else if (tool == "propose_merge")
            proposeMerge(proposal, input, sight, read);
        else if (tool == "propose_task")
            proposeTask(proposal, input, sight);
        else if (tool == "propose_reminder")
        {
            const json note = see(text(input, "note"));
            const std::string day = trim(text(input, "date")), words = trim(textOr(input, "text"));
            if (!isDate(day) || day <= today())
                throw Problem("'date' has to be a day after today (" + today() + "), such as 2027-01-31.");
            proposal.kind = Kind::Reminder;
            proposal.note = textOf(note, "id");
            proposal.noteTitle = textOf(note, "title");
            proposal.title = day;
            proposal.body = dump(words.empty() ? json::object() : json{{"text", words}});
            proposal.words = "Remind you of '" + proposal.noteTitle + "' on " + day + (words.empty() ? "" : ": " + words);
        }
        else if (tool == "propose_tree")
        {
            if (!sight.tree.empty())
                throw Problem("The user has opened only one tree to you.");
            proposal.kind = Kind::NewTree;
            proposal.title = trim(text(input, "name"));
            proposal.words = "Make the tree '" + proposal.title + "'";
        }
        else if (tool == "propose_tree_name")
        {
            const json tree = sight.seeTree(text(input, "tree"));
            proposal.kind = Kind::TreeName;
            proposal.tree = textOf(tree, "id");
            proposal.former = textOf(tree, "name");
            proposal.title = trim(text(input, "name"));
            if (proposal.title == proposal.former)
                throw Problem("The tree has this name already.");
            proposal.words = "Rename the tree '" + proposal.former + "' to '" + proposal.title + "'";
        }
        else if (tool == "propose_tag_name")
        {
            const auto withoutSign = [](std::string tag) { return tag.erase(0, std::min(tag.find_first_not_of('#'), tag.size())); };
            proposal.kind = Kind::TagName;
            proposal.former = withoutSign(trim(text(input, "tag")));
            proposal.title = withoutSign(trim(text(input, "name")));
            proposal.tree = sight.tree;
            if (proposal.title.empty() || foldCase(proposal.title) == foldCase(proposal.former))
                throw Problem("The new name has to be another one. Capital and small letters make no difference.");
            const Tagged tagged = notesWith(sight.ask, proposal.former, proposal.tree);
            if (tagged.all > tagged.notes.size() + tagged.isProtected.size())
                throw Problem(std::to_string(tagged.all) + " notes have the tag '" + proposal.former + "', and at most " + std::to_string(api::MOST_TOGETHER) + " can be changed at once. Nothing was proposed.");
            proposal.scope = {tagged.notes.begin(), tagged.notes.end()};
            if (tagged.notes.empty())
                throw Problem(tagged.isProtected.empty() ? "No note has the tag '" + proposal.former + "'." : "Only protected notes have the tag '" + proposal.former + "'.");
            proposal.words = "Rename the tag '" + proposal.former + "' to '" + proposal.title + "' in " + countOf(tagged.notes.size(), "note");
            if (!tagged.isProtected.empty())
                proposal.remark = "It stays as it is in protected notes: " + quotedList(tagged.isProtected) + ".";
            const json all = get(sight.ask, "/tags", sight.only()).at("tags");
            if (std::ranges::any_of(all, [&](const json& each) { return foldCase(textOf(each, "name")) == foldCase(proposal.title); }))
                proposal.remark += (proposal.remark.empty() ? "" : " ") + ("There is a tag '" + proposal.title + "' already; the two become one.");
        }
        else
        {
            const json note = see(text(input, "note"));
            requireChangeable(note);
            proposal.note = note.at("id").get<std::string>();
            proposal.noteTitle = textOf(note, "title");
            const std::string content = contentOf(note);
            const auto requireRead = [&] {
                if (!read.contains(proposal.note))
                    throw Problem("Read the note before you propose to change it.");
            };
            if (tool == "propose_tags")
            {
                proposal.kind = Kind::Tags;
                std::set<std::string> present;
                for (const auto& tag : note.at("tags"))
                    present.insert(foldCase(tag.get<std::string>()));
                for (std::string tag : texts(input, "add"))
                {
                    tag.erase(0, tag.find_first_not_of('#'));
                    if (!tag.empty() && !present.contains(foldCase(tag)))
                        proposal.add.push_back(tag);
                }
                for (const auto& tag : texts(input, "remove"))
                    if (present.contains(foldCase(tag)))
                        proposal.remove.push_back(tag);
                if (proposal.add.empty() && proposal.remove.empty())
                    throw Problem("The note has these tags already, or has none of those that are to be removed.");
            }
            else if (tool == "propose_aliases")
            {
                proposal.kind = Kind::Aliases;
                const auto wanted = texts(input, "remove");
                std::set<std::string> going;
                for (const auto& alias : note.at("aliases")) // written as the note has it
                    if (const std::string name = alias.get<std::string>(); std::ranges::any_of(wanted, [&](const std::string& each) { return foldCase(trim(each)) == foldCase(name); }))
                    {
                        proposal.remove.push_back(name);
                        going.insert(foldCase(name));
                    }
                if (proposal.remove.empty())
                    throw Problem("The note has none of these aliases.");
                std::vector<std::string> titles;
                std::size_t links = 0;
                for (const auto& each : note.at("linked_from"))
                {
                    const json from = getNote(sight.ask, textOf(each, "id")).note;
                    if (!from.at("content").is_string())
                        continue;
                    const auto isByAlias = [&going](const WikiLink& link) { return std::ranges::any_of(linkReadings(link.target), [&](const LinkReading& reading) { return going.contains(foldCase(reading.note)); }); };
                    if (std::ranges::any_of(scanWikiLinks(textOf(from, "content")), isByAlias) && ++links <= 5)
                        titles.push_back(textOf(each, "title"));
                }
                if (links > 0)
                    proposal.remark = std::string("Links by ") + (going.size() == 1 ? "this name" : "these names") + " will not lead to it any more; they are in " + quotedList(titles) + (links > 5 ? " and " + std::to_string(links - 5) + " more" : "") + ".";
            }
            else if (tool == "propose_title")
            {
                proposal.kind = Kind::Title;
                proposal.title = trim(text(input, "title"));
                if (proposal.title == proposal.noteTitle)
                    throw Problem("The note has this title already.");
            }
            else if (tool == "propose_properties")
            {
                proposal.kind = Kind::Properties;
                const auto present = propertiesOf(note);
                const auto valueOf = [&present](const std::string& key) {
                    const auto its = std::ranges::find_if(present, [&](const auto& each) { return foldCase(each.first) == foldCase(key); });
                    return its == present.end() ? std::nullopt : std::optional(its->second);
                };
                std::set<std::string> named;
                const auto requireOnce = [&named](const std::string& key) {
                    if (!named.insert(foldCase(key)).second)
                        throw Problem("The property '" + key + "' is there twice.");
                };
                if (input.contains("set") && !input["set"].is_null() && !(input["set"].is_array() && input["set"].empty()))
                    for (const auto& each : list(input, "set"))
                    {
                        const std::string key = trim(text(each, "key")), value = trim(text(each, "value"));
                        requireOnce(key);
                        if (valueOf(key) != value)
                            proposal.properties.emplace_back(key, value);
                    }
                for (const auto& key : texts(input, "remove"))
                {
                    requireOnce(key);
                    if (valueOf(key))
                        proposal.remove.push_back(key);
                }
                if (proposal.properties.empty() && proposal.remove.empty())
                    throw Problem("The note has these properties already, or has none of those that are to be removed.");
            }
            else if (tool == "propose_move")
            {
                proposal.kind = Kind::Move;
                const std::string below = textOr(input, "below"), tree = textOr(input, "tree");
                if (below.empty() == tree.empty())
                    throw Problem("Give either 'below' or 'tree'.");
                const auto inside = notesBelow(sight.ask, note);
                if (!below.empty())
                {
                    const json parent = see(below);
                    if (parent.at("id") == note.at("id") || std::ranges::any_of(inside, [&](const json& each) { return each.at("id") == parent.at("id"); }))
                        throw Problem("A note cannot be moved below itself.");
                    proposal.parent = textOf(parent, "id");
                    proposal.tree = textOf(parent, "tree");
                    if (parent.at("protected").get<bool>() && proposal.parent != parentOf(note))
                        throw Problem("'" + textOf(parent, "title") + "' is protected, so nothing can be put below it.");
                    proposal.title = "below '" + textOf(parent, "title") + "'";
                }
                else
                {
                    const json found = sight.seeTree(tree);
                    proposal.tree = textOf(found, "id");
                    proposal.title = "to the top of the tree '" + textOf(found, "name") + "'";
                }
                if (isThere(input, "position"))
                {
                    proposal.position = numberOf(input, "position") - 1;
                    proposal.title += ", as number " + std::to_string(*proposal.position + 1);
                }
                if (isInPlace(sight.ask, proposal, note))
                    throw Problem("The note is there already.");
                if (!inside.empty() && (proposal.parent != parentOf(note) || proposal.tree != textOf(note, "tree")))
                {
                    proposal.remark = inside.size() == 1 ? "The note below it goes with it." : "The " + std::to_string(inside.size()) + " notes below it go with it.";
                    proposal.scope = idsOf(inside);
                }
            }
            else if (tool == "propose_trash")
            {
                requireRead();
                proposal.kind = Kind::Trash;
                proposal.content = content;
                const auto inside = notesBelow(sight.ask, note);
                for (const auto& each : inside)
                    if (each.at("protected").get<bool>() || each.at("encrypted").get<bool>())
                        throw Problem("'" + each.at("title").get<std::string>() + "', which is below it, is " + (each.at("protected").get<bool>() ? "protected" : "encrypted") + ". It cannot be thrown away with it.");
                proposal.below = inside.size();
                const auto [scope, reminders, files] = insideOf(sight.ask, note, inside);
                proposal.scope = scope;
                std::vector<std::string> titles;
                std::size_t links = 0;
                for (const auto& each : note.at("linked_from"))
                    if (++links <= 5)
                        titles.push_back(each.at("title").get<std::string>());
                if (links > 0)
                    proposal.remark = "It is linked in " + quotedList(titles) + (links > 5 ? " and " + std::to_string(links - 5) + " more" : "") + ".";
                if (files > 0)
                    proposal.remark += (proposal.remark.empty() ? "" : " ") + countOf(files, "attachment") + (files == 1 ? " goes" : " go") + " with it.";
                if (reminders > 0)
                    proposal.remark += (proposal.remark.empty() ? "" : " ") + countOf(reminders, "reminder") + (reminders == 1 ? " is" : " are") + " silent as long as it is in the trash.";
            }
            else if (tool == "propose_text")
            {
                requireRead();
                proposal.kind = Kind::Text;
                for (const auto& each : list(input, "changes"))
                {
                    if (!each.contains("old_text") || !each["old_text"].is_string() || !each.contains("new_text") || !each["new_text"].is_string())
                        throw Problem("Each change needs 'old_text' and 'new_text'.");
                    proposal.passages.push_back({each["old_text"].get<std::string>(), each["new_text"].get<std::string>(), {}});
                }
                const std::string after = replaced(content, proposal.passages, [&](std::size_t i) { return proposal.passages[i].after; });
                if (after == content)
                    throw Problem("This would change nothing.");
                requireNoNewPictures(content, after);
            }
            else if (tool == "propose_split")
            {
                requireRead();
                const auto seen = known.find(proposal.note);
                if (seen == known.end() || seen->second.text != secrets::fingerprint(content))
                    throw Problem("The text is another one than you have seen, and the numbers of its lines may be, too. Nothing was proposed. Read the note again, and then give the lines as they are now.");
                proposal.kind = Kind::Split;
                const auto lines = linesOf(content);
                std::set<std::size_t> taken;
                const auto& parts = list(input, "parts");
                if (parts.size() > MOST_PARTS)
                    throw Problem("A note can be split into at most " + std::to_string(MOST_PARTS) + " parts at once.");
                for (const auto& each : parts)
                {
                    const std::size_t first = numberOf(each, "first_line"), last = numberOf(each, "last_line");
                    if (first > last || last > lines.size())
                        throw Problem("The note has " + std::to_string(lines.size()) + " lines; " + std::to_string(first) + " to " + std::to_string(last) + " are not a part of them.");
                    std::string passage;
                    for (std::size_t i = first; i <= last; ++i)
                    {
                        if (!seen->second.lines.contains(i))
                            throw Problem("You have not seen line " + std::to_string(i) + " of the present text. Read on from there first.");
                        if (!taken.insert(i).second)
                            throw Problem("Two parts have line " + std::to_string(i) + " both.");
                        passage += (i == first ? "" : "\n") + lines[i - 1];
                    }
                    if (trim(passage).empty())
                        throw Problem("There is no text in the lines " + std::to_string(first) + " to " + std::to_string(last) + ".");
                    const std::string title = trim(text(each, "title"));
                    proposal.passages.push_back({passage, asNote(passage, title), title});
                }
                // Pictures and files belong to the note that they are attached to.
                for (const auto& part : proposal.passages)
                    if (part.before.find("![[") != std::string::npos || part.before.find("attachment:") != std::string::npos)
                        throw Problem("The part '" + part.title + "' shows an attachment, which would stay with the old note. Leave this part where it is.");
                (void)replaced(content, proposal.passages, [](std::size_t) { return std::string(); });
            }
            else
                throw Problem("There is no such tool.");
        }
        return proposal;
    }

    std::string Proposal::summary() const
    {
        const std::string of = "'" + noteTitle + "'";
        switch (kind)
        {
        case Kind::Tags:
            return (add.empty() ? std::string() : (add.size() == 1 ? "Add the tag " : "Add the tags ") + quotedList(add) + " to " + of) +
                   (remove.empty() ? std::string() : (add.empty() ? (remove.size() == 1 ? "Remove the tag " : "Remove the tags ") : ", remove ") + quotedList(remove) + (add.empty() ? " from " + of : std::string()));
        case Kind::Aliases: return (remove.size() == 1 ? "Remove the alias " : "Remove the aliases ") + quotedList(remove) + " from " + of;
        case Kind::Title: return "Rename " + of + " to '" + title + "'";
        case Kind::Text: return "Change the text of " + of;
        case Kind::Split:
        {
            std::vector<std::string> titles;
            for (const auto& each : passages)
                titles.push_back(each.title);
            return "Move parts of " + of + " into the new " + (titles.size() == 1 ? "note " : "notes ") + quotedList(titles);
        }
        case Kind::NewNote: return "Make the note '" + title + "' " + (note.empty() ? "at the top of the tree " : "below ") + of;
        case Kind::Properties:
        {
            std::vector<std::string> parts;
            for (const auto& [key, value] : properties)
                parts.push_back(key + ": " + shortened(value));
            return (parts.empty() ? std::string() : "Set " + quotedList(parts) + " in " + of) +
                   (remove.empty() ? std::string() : (parts.empty() ? (remove.size() == 1 ? "Remove the property " : "Remove the properties ") : ", remove ") + quotedList(remove) + (parts.empty() ? " from " + of : std::string()));
        }
        case Kind::Move: return "Move " + of + " " + title;
        case Kind::Trash: return "Put " + of + (below == 0 ? "" : below == 1 ? " and the note below it" : " and the " + std::to_string(below) + " notes below it") + " into the trash";
        case Kind::Merge:
        case Kind::Task:
        case Kind::Reminder:
        case Kind::NewTree:
        case Kind::TreeName:
        case Kind::TagName: return words;
        }
        return {};
    }

    std::optional<std::pair<std::string, std::string>> textsOf(const Proposal& proposal, const Ask& ask, std::string& problem)
    {
        try
        {
            if (proposal.kind == Proposal::Kind::NewNote)
                return std::pair(std::string(), proposal.content);
            if (proposal.kind == Proposal::Kind::Merge)
                requireSameTexts(proposal, ask);
            const std::string content = contentOf(getNote(ask, proposal.note).note);
            if (proposal.kind == Proposal::Kind::Merge)
                return std::pair(content, proposal.content);
            if (proposal.kind == Proposal::Kind::Text)
                return std::pair(content, replaced(content, proposal.passages, [&](std::size_t i) { return proposal.passages[i].after; }));
            if (proposal.kind == Proposal::Kind::Split)
                return std::pair(content, replaced(content, proposal.passages, [&](std::size_t i) {
                    const std::string title = proposal.passages[i].title, target = targetOfName(title);
                    return linkLine(proposal.passages[i].before, formatWikiLink(target.empty() ? title : target));
                }));
            if (proposal.kind == Proposal::Kind::Trash)
                return std::pair(content, std::string());
            return std::pair(content, content);
        }
        catch (const std::exception& failure)
        {
            problem = failure.what();
            return std::nullopt;
        }
    }

    std::string apply(Proposal& proposal, const Ask& ask)
    {
        std::vector<Proposal::Version> made;
        try
        {
            if (proposal.kind == Proposal::Kind::NewNote)
            {
                const auto [note, revision] = change(ask, "POST", "/trees/" + proposal.tree + "/notes", {{"title", proposal.title}, {"content", proposal.content}, {"parent", idOrNull(proposal.note)}}, {});
                proposal.made = {{note.at("id").get<std::string>(), revision}};
                proposal.state = Proposal::State::Applied;
                return {};
            }
            if (applyOther(proposal, ask))
            {
                proposal.state = Proposal::State::Applied;
                return {};
            }
            const auto [note, revision] = getNote(ask, proposal.note);
            requireChangeable(note);
            const std::string content = contentOf(note), title = note.at("title").get<std::string>();
            const auto tags = note.at("tags").get<std::vector<std::string>>();
            if (proposal.kind == Proposal::Kind::Move)
            {
                if (isInPlace(ask, proposal, note))
                    throw Problem("The note is there already.");
                if ((proposal.parent != parentOf(note) || proposal.tree != textOf(note, "tree")) && idsOf(notesBelow(ask, note)) != proposal.scope)
                    throw Problem("There are other notes below it than when this was proposed. Ask Claude to look again.");
                proposal.formerTree = textOf(note, "tree");
                proposal.formerParent = parentOf(note);
                proposal.formerPosition = positionOf(ask, note);
                json place{{"tree", proposal.tree}, {"parent", idOrNull(proposal.parent)}};
                if (proposal.position)
                    place["position"] = *proposal.position;
                (void)change(ask, "POST", "/notes/" + proposal.note + "/move", place);
                proposal.state = Proposal::State::Applied;
                return {};
            }
            if (proposal.kind == Proposal::Kind::Trash)
            {
                if (content != proposal.content)
                    throw Problem("The text was changed since Claude has read it.");
                const auto inside = notesBelow(ask, note);
                if (std::ranges::any_of(inside, [](const json& each) { return each.at("encrypted").get<bool>(); }))
                    throw Problem("A note below it is encrypted now.");
                if (insideOf(ask, note, inside).scope != proposal.scope)
                    throw Problem("Other notes, files or reminders would go with it than when this was proposed. Ask Claude to look again.");
                (void)change(ask, "DELETE", "/notes/" + proposal.note, nullptr, revision);
                proposal.state = Proposal::State::Applied;
                return {};
            }
            const auto properties = propertiesOf(note);
            const auto aliases = note.at("aliases").get<std::vector<std::string>>();
            json body = json::object();
            if (proposal.kind == Proposal::Kind::Properties)
                body["properties"] = objectOf(changed(properties, proposal));
            else if (proposal.kind == Proposal::Kind::Tags)
            {
                std::vector<std::string> wanted;
                std::set<std::string> without, present;
                for (const auto& tag : proposal.remove)
                    without.insert(foldCase(tag));
                for (const auto& each : {tags, proposal.add})
                    for (const auto& tag : each)
                        if (!without.contains(foldCase(tag)) && present.insert(foldCase(tag)).second)
                            wanted.push_back(tag);
                body["tags"] = wanted;
            }
            else if (proposal.kind == Proposal::Kind::Aliases)
            {
                std::vector<std::string> wanted;
                for (const auto& alias : aliases)
                    if (std::ranges::none_of(proposal.remove, [&](const std::string& each) { return foldCase(each) == foldCase(alias); }))
                        wanted.push_back(alias);
                if (wanted.size() == aliases.size())
                    throw Problem("The note has none of these aliases any more.");
                body["aliases"] = wanted;
            }
            else if (proposal.kind == Proposal::Kind::Title)
            {
                if (title != proposal.noteTitle)
                    throw Problem("The note is called '" + title + "' meanwhile.");
                body["title"] = proposal.title;
            }
            else if (proposal.kind == Proposal::Kind::Text)
                body["content"] = replaced(content, proposal.passages, [&](std::size_t i) { return proposal.passages[i].after; });
            else
            {
                (void)replaced(content, proposal.passages, [](std::size_t) { return std::string(); }); // before anything is made
                std::vector<std::string> links;
                for (const auto& each : proposal.passages)
                {
                    const auto [created, itsRevision] = change(ask, "POST", "/trees/" + note.at("tree").get<std::string>() + "/notes", {{"title", each.title}, {"content", each.after}, {"parent", proposal.note}}, {});
                    made.push_back({created.at("id").get<std::string>(), itsRevision});
                    links.push_back(created.at("link").get<std::string>());
                }
                body["content"] = replaced(content, proposal.passages, [&](std::size_t i) { return linkLine(proposal.passages[i].before, links[i]); });
            }
            const auto after = change(ask, "PATCH", "/notes/" + proposal.note, body, revision);
            proposal.formerTitle = title;
            proposal.formerContent = content;
            proposal.formerTags = tags;
            proposal.formerAliases = aliases;
            proposal.formerProperties = properties;
            proposal.revision = after.revision;
            proposal.made = std::move(made);
            proposal.state = Proposal::State::Applied;
            return {};
        }
        catch (const std::exception& failure)
        {
            std::string text = failure.what();
            for (const auto& each : made)
                try
                {
                    (void)change(ask, "DELETE", "/notes/" + each.note, nullptr, {});
                }
                catch (const std::exception&)
                {
                    text += "\nA note that was made for it is still there.";
                }
            return text;
        }
    }

    std::string takeBack(Proposal& proposal, const Ask& ask)
    {
        try
        {
            if (takeBackOther(proposal, ask))
            {
                proposal.state = Proposal::State::TakenBack;
                return {};
            }
            if (proposal.kind == Proposal::Kind::Trash)
            {
                if (!getNote(ask, proposal.note).note.at("trashed").get<bool>())
                    throw Problem("The note is not in the trash any more.");
                (void)change(ask, "POST", "/notes/" + proposal.note + "/restore", nullptr, {});
                proposal.state = Proposal::State::TakenBack;
                return {};
            }
            if (proposal.kind == Proposal::Kind::Move)
            {
                const json note = getNote(ask, proposal.note).note;
                if (note.at("tree") != proposal.tree || parentOf(note) != proposal.parent)
                    throw Problem("The note was moved since.");
                if (proposal.formerTree != proposal.tree || proposal.formerParent != proposal.parent)
                    requireNoOthers(proposal, {proposal.note}, notesBelow(ask, note));
                (void)change(ask, "POST", "/notes/" + proposal.note + "/move",
                             {{"tree", proposal.formerTree}, {"parent", idOrNull(proposal.formerParent)}, {"position", proposal.formerPosition}}, {});
                proposal.state = Proposal::State::TakenBack;
                return {};
            }
            // First it is made sure that nothing was written since, then it is done.
            for (const auto& each : proposal.made)
            {
                const auto [note, revision] = getNote(ask, each.note);
                if (revision != each.revision || note.at("trashed").get<bool>())
                    throw Problem("'" + note.at("title").get<std::string>() + "' was changed since. Its history has the earlier states.");
                // What the user has done with a new note since, and the revision does not tell.
                const std::string title = "'" + note.at("title").get<std::string>() + "'";
                if (note.at("protected").get<bool>())
                    throw Problem(title + " is protected. Take the protection away first.");
                if (note.at("children").get<int>() > 0)
                    throw Problem("There are notes below " + title + " now.");
                if (!note.at("attachments").empty())
                    throw Problem("Files were attached to " + title + " since.");
                if (parentOf(note) != proposal.note)
                    throw Problem(title + " was moved since.");
                if (!get(ask, "/tasks", {{"note", each.note}, {"done", "true"}}).at("tasks").empty() || !get(ask, "/notes/" + each.note + "/reminders").at("reminders").empty())
                    throw Problem("There are tasks or reminders of " + title + " now.");
            }
            json together = json::array(); // all of it or nothing
            if (proposal.kind != Proposal::Kind::NewNote)
            {
                json body = json::object();
                if (proposal.kind == Proposal::Kind::Tags)
                    body["tags"] = proposal.formerTags;
                else if (proposal.kind == Proposal::Kind::Aliases)
                    body["aliases"] = proposal.formerAliases;
                else if (proposal.kind == Proposal::Kind::Properties)
                    body["properties"] = objectOf(proposal.formerProperties);
                else if (proposal.kind == Proposal::Kind::Title)
                    body["title"] = proposal.formerTitle;
                else
                    body["content"] = proposal.formerContent;
                if (getNote(ask, proposal.note).revision != proposal.revision)
                    throw Problem("The note was changed since. Its history has the earlier texts.");
                together.push_back({{"method", "PATCH"}, {"path", "/notes/" + proposal.note}, {"if_match", proposal.revision}, {"body", body}});
            }
            for (const auto& each : proposal.made)
                together.push_back({{"method", "DELETE"}, {"path", "/notes/" + each.note}, {"if_match", each.revision}});
            (void)change(ask, "POST", "/together", {{"requests", together}}, {});
            proposal.made.clear();
            proposal.state = Proposal::State::TakenBack;
            return {};
        }
        catch (const std::exception& failure)
        {
            return failure.what();
        }
    }
}
