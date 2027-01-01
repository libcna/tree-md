// The part of Store that knows by which names notes are called: their aliases, and the notes that are wanted.
#include "treemd/core/Store.hpp"

#include <algorithm>
#include <map>
#include <set>

#include "treemd/core/utils/Utils.hpp"
#include "treemd/core/WikiLink.hpp"

namespace treemd::core
{
    using namespace treemd::core::utils;
    namespace
    {
        /// One line without blanks around it: a name can be typed, and it can come from the clipboard.
        std::string nameOf(std::string_view text)
        {
            std::string name(text);
            for (char& c : name)
                if (c == '\n' || c == '\r' || c == '\t')
                    c = ' ';
            return trim(name);
        }

        /// Whether a note of a tree is called so, by title or by alias. Both are looked up by their index: with an OR the whole
        /// tree would be read for every name.
        std::string calledIn(const std::string& tree, const std::string& key)
        {
            return "EXISTS (SELECT 1 FROM note n WHERE n.id IN (SELECT id FROM note WHERE title_key = " + key + " UNION ALL SELECT note_id FROM note_alias WHERE key = " + key + ") AND n.tree_id = " + tree + " AND n.deleted_at IS NULL)";
        }

        std::string wantedWhere(const std::string& condition)
        {
            return "SELECT w.id, w.tree_id, w.title, w.by_link, w.created_at, "
                   "(SELECT count(DISTINCT n.id) FROM link l JOIN note n ON n.id = l.source_id WHERE l.target_key = w.title_key AND l.by_uuid = 0 AND n.tree_id = w.tree_id AND n.deleted_at IS NULL), "
                 + calledIn("w.tree_id", "w.title_key") + " FROM wanted_note w WHERE " + condition;
        }
        template <typename Row>
        WantedNote wantedIn(Row& row)
        {
            return {row.integer(0), row.integer(1), row.text(2), row.flag(3), row.integer(4), row.number(5), row.flag(6)};
        }
    }

    // --- aliases ----------------------------------------------------------------------------------------------------

    std::vector<std::string> Store::aliases(Id noteId)
    {
        std::vector<std::string> names;
        auto rows = database_.query("SELECT name FROM note_alias WHERE note_id = ? ORDER BY position, key", noteId);
        while (rows.step())
            names.push_back(rows.text(0));
        return names;
    }

    bool Store::addAlias(Id noteId, const std::string& name)
    {
        const std::string text = nameOf(name), key = foldCase(text);
        if (text.empty())
            return false;
        if (isUuid(text))
            throw ModelError("An alias cannot look like the identifier of a note: a link with it means the note that has this identifier.");
        Transaction transaction(database_);
        requireWritable(noteId);
        if (foldCase(requireInfo(noteId).title) == key)
            return false;
        database_.run("INSERT OR IGNORE INTO note_alias(note_id, name, key, position) VALUES (?1, ?2, ?3, (SELECT coalesce(max(position), -1) + 1 FROM note_alias WHERE note_id = ?1))", noteId, text, key);
        const bool added = database_.changes() > 0;
        rereadLinks({key});
        transaction.commit();
        return added;
    }

    void Store::removeAlias(Id noteId, const std::string& name)
    {
        Transaction transaction(database_);
        requireWritable(noteId);
        database_.run("DELETE FROM note_alias WHERE note_id = ? AND key = ?", noteId, foldCase(nameOf(name)));
        rereadLinks({foldCase(nameOf(name))});
        wantLinked(requireInfo(noteId).treeId, {foldCase(nameOf(name))});
        transaction.commit();
    }

    void Store::arrangeAliases(Id noteId, const std::vector<std::string>& names)
    {
        Transaction transaction(database_);
        requireWritable(noteId);
        std::set<std::string> seen;
        std::int64_t position = 0;
        const auto put = [&](const std::string& name) {
            if (const std::string key = foldCase(name); seen.insert(key).second)
                database_.run("UPDATE note_alias SET name = ?, position = ? WHERE note_id = ? AND key = ?", name, position++, noteId, key);
        };
        const auto before = aliases(noteId);
        for (const auto& name : names)
            put(nameOf(name));
        for (const auto& name : before)
            put(name);
        transaction.commit();
    }

    std::vector<Store::Called> Store::called(const std::string& key)
    {
        std::vector<Called> names;
        auto rows = database_.query("SELECT id, title, 0 FROM note WHERE title_key = ?1 AND deleted_at IS NULL "
                                    "UNION ALL SELECT n.id, a.name, 1 FROM note_alias a JOIN note n ON n.id = a.note_id WHERE a.key = ?1 AND n.deleted_at IS NULL", key);
        while (rows.step())
            names.push_back({rows.integer(0), rows.text(1), rows.flag(2)});
        return names;
    }

    std::set<Id> Store::meantBy(const std::string& target, const std::vector<Called>& called, Id source)
    {
        // Nobody links from a note to the same one if there is another of this name.
        const bool hasOthers = std::ranges::any_of(called, [source](const Called& each) { return each.id != source; });
        const auto counts = [&](const Called& each) { return !hasOthers || each.id != source; };
        const bool isExact = std::ranges::any_of(called, [&](const Called& each) { return counts(each) && !each.isAlias && each.name == target; });
        std::set<Id> notes;
        for (const auto& each : called)
            if (counts(each) && (!isExact || each.name == target))
                notes.insert(each.id);
        return notes;
    }

    std::set<Id> Store::notesCalled(const std::string& key)
    {
        std::set<Id> notes;
        for (const auto& each : called(key))
            notes.insert(each.id);
        return notes;
    }

    std::vector<NoteInfo> Store::notesNamed(Id treeId, const std::string& name)
    {
        // The alias by which each of them has the name; none if it is the title, also when it is both.
        std::map<Id, std::string> aliases;
        for (const auto& each : called(foldCase(nameOf(name))))
            if (each.isAlias)
                aliases.emplace(each.id, each.name);
            else
                aliases[each.id].clear();
        std::vector<NoteInfo> result;
        for (const auto& [id, alias] : aliases)
            if (auto note = info(id); note && (treeId == 0 || note->treeId == treeId))
            {
                note->alias = alias;
                result.push_back(std::move(*note));
            }
        std::ranges::stable_partition(result, [](const NoteInfo& note) { return note.alias.empty(); });
        return result;
    }

    // --- wanted notes -----------------------------------------------------------------------------------------------

    std::vector<WantedNote> Store::wantedNotes(Id treeId)
    {
        std::vector<WantedNote> result;
        auto rows = database_.query(wantedWhere("w.tree_id = ? ORDER BY skey(w.title), w.id"), treeId);
        while (rows.step())
            result.push_back(wantedIn(rows));
        return result;
    }

    std::optional<WantedNote> Store::wantedNote(Id id)
    {
        auto row = database_.query(wantedWhere("w.id = ?"), id);
        return row.step() ? std::optional(wantedIn(row)) : std::nullopt;
    }

    bool Store::addWanted(Id treeId, const std::string& name, bool separate)
    {
        const std::string text = nameOf(name), key = foldCase(text);
        if (text.empty())
            throw ModelError("A wanted note needs a name.");
        Transaction transaction(database_);
        if (!tree(treeId))
            throw ModelError("The tree does not exist.");
        if (!separate && !wantedNamed(treeId, text))
            if (const auto there = notesNamed(treeId, text); !there.empty())
                throw ModelError((there.front().alias.empty() ? "There is a note of this name already: " : "A note has this name as an alias already: ") + pathText(there.front().id));
        const Id number = freshNumber("wanted_note");
        database_.run("INSERT OR IGNORE INTO wanted_note(id, tree_id, title, title_key, by_link, created_at) VALUES (?, ?, ?, ?, 0, ?)", number, treeId, text, key, nowMillis());
        const bool added = database_.changes() > 0;
        if (added)
            keepNumber(number);
        else // now it is there because the user wants it, whatever becomes of the links
            keepWanted(wantedNamed(treeId, text)->id);
        transaction.commit();
        return added;
    }

    void Store::removeWanted(Id id) { database_.run("DELETE FROM wanted_note WHERE id = ?", id); }

    std::optional<WantedNote> Store::wantedNamed(Id treeId, const std::string& name)
    {
        auto row = database_.query("SELECT id FROM wanted_note WHERE tree_id = ? AND title_key = ?", treeId, foldCase(nameOf(name)));
        return row.step() ? wantedNote(row.integer(0)) : std::nullopt;
    }

    std::vector<NoteInfo> Store::wantedBy(Id id)
    {
        std::vector<Id> sources;
        auto rows = database_.query("SELECT DISTINCT n.id FROM wanted_note w JOIN link l ON l.target_key = w.title_key AND l.by_uuid = 0 JOIN note n ON n.id = l.source_id "
                                    "WHERE w.id = ? AND n.tree_id = w.tree_id AND n.deleted_at IS NULL ORDER BY skey(n.title), n.id", id);
        while (rows.step())
            sources.push_back(rows.integer(0));
        std::vector<NoteInfo> result;
        for (const Id source : sources)
            result.push_back(requireInfo(source));
        return result;
    }

    void Store::keepWanted(Id id) { database_.run("UPDATE wanted_note SET by_link = 0 WHERE id = ?", id); }

    Note Store::createWanted(Id wantedId, std::optional<Id> parentId, int position, bool takeAlias)
    {
        Transaction transaction(database_);
        const auto wanted = wantedNote(wantedId);
        if (!wanted)
            throw ModelError("This wanted note is not in the list any more.");
        const Note note = createNote(wanted->treeId, parentId, wanted->title, position);
        if (takeAlias)
            for (const auto& each : notesNamed(0, wanted->title)) // links lead to notes of all trees
                if (!each.alias.empty() && !each.isProtected)
                    removeAlias(each.id, each.alias);
        removeWanted(wantedId);
        transaction.commit();
        return note;
    }

    std::set<std::string> Store::namesOf(const std::vector<Id>& notes)
    {
        std::set<std::string> keys;
        for (const Id id : notes)
        {
            auto rows = database_.query("SELECT title_key FROM note WHERE id = ?1 UNION SELECT key FROM note_alias WHERE note_id = ?1", id);
            while (rows.step())
                keys.insert(rows.text(0));
        }
        return keys;
    }

    std::set<std::string> Store::linkedFrom(const std::vector<Id>& notes)
    {
        std::set<std::string> keys;
        for (const Id id : notes)
        {
            auto rows = database_.query("SELECT target_key FROM link WHERE source_id = ? AND by_uuid = 0", id);
            while (rows.step())
                keys.insert(rows.text(0));
        }
        return keys;
    }

    void Store::wantLinked(Id treeId, const std::set<std::string>& keys)
    {
        for (const auto& key : keys)
        {
            if (treeId == arrivingTree_ && key == arrivingKey_)
                continue;
            const Id number = freshNumber("wanted_note");
            database_.run("INSERT OR IGNORE INTO wanted_note(id, tree_id, title, title_key, by_link, created_at) "
                          "SELECT ?4, ?1, l.target, ?2, 1, ?3 FROM link l JOIN note n ON n.id = l.source_id "
                          "WHERE l.target_key = ?2 AND l.by_uuid = 0 AND n.tree_id = ?1 AND n.deleted_at IS NULL AND NOT " + calledIn("?1", "?2") + " ORDER BY n.id, l.rowid LIMIT 1", treeId, key, nowMillis(), number);
            if (database_.changes() > 0)
                keepNumber(number);
        }
    }

    void Store::forgetUnlinked(Id treeId, const std::set<std::string>& keys)
    {
        for (const auto& key : keys)
            database_.run("DELETE FROM wanted_note WHERE tree_id = ?1 AND title_key = ?2 AND by_link != 0 AND NOT EXISTS "
                          "(SELECT 1 FROM link l JOIN note n ON n.id = l.source_id WHERE l.target_key = ?2 AND l.by_uuid = 0 AND n.tree_id = ?1 AND n.deleted_at IS NULL)", treeId, key);
    }

    void Store::forgetFulfilled(Id treeId, const std::set<std::string>& keys)
    {
        for (const auto& key : keys)
            database_.run("DELETE FROM wanted_note WHERE tree_id = ?1 AND title_key = ?2 AND by_link != 0 AND " + calledIn("?1", "?2"), treeId, key);
    }

    void Store::indexLinks(Id noteId, const std::string& content)
    {
        std::set<std::string> gone = linkedFrom({noteId}), added;
        const std::set<std::string> before = gone;
        database_.run("DELETE FROM link WHERE source_id = ?", noteId);
        for (const auto& link : linksIn(noteId, content))
        {
            const std::string name = readLink(link.target).note, key = foldCase(name);
            if (name.empty())
                continue; // a heading of the same note
            database_.run("INSERT INTO link(source_id, target, target_key, by_uuid) VALUES (?, ?, ?, ?)", noteId, name, key, isUuid(name));
            if (isUuid(name))
                continue;
            gone.erase(key);
            if (!before.contains(key))
                added.insert(key);
        }
        const NoteInfo source = requireInfo(noteId);
        if (source.deleted)
            return;
        // Only what is new: a wanted note that the user has removed does not come back with every letter of the text.
        wantLinked(source.treeId, added);
        forgetUnlinked(source.treeId, gone);
    }

    void Store::rereadLinks(const std::set<std::string>& names)
    {
        std::set<Id> sources;
        for (const auto& name : names)
        {
            // ![[Name.txt]] is taken for a file as long as no note is called so. There may be blanks before the name, and
            // entities and backslashes in it.
            if (looksLikeFile(name))
            {
                auto rows = database_.query("SELECT id FROM note WHERE instr(content, '![[') > 0 AND (instr(content, '&') > 0 OR instr(content, '\\') > 0 OR instr(fold(content), ?) > 0)", name);
                while (rows.step())
                    sources.insert(rows.integer(0));
            }
            if (name.find('#') == std::string::npos)
                continue;
            // A link that begins with this name is kept with it, or with one of the shorter names that it can be read as.
            for (const auto& reading : linkReadings(name))
            {
                auto rows = database_.query("SELECT DISTINCT source_id FROM link WHERE target_key = ? AND by_uuid = 0", reading.note);
                while (rows.step())
                    sources.insert(rows.integer(0));
            }
            // [[#Name]] is kept nowhere as long as it is a heading of the same note.
            if (name.front() == '#')
            {
                auto rows = database_.query("SELECT id FROM note WHERE instr(content, '[[#') > 0");
                while (rows.step())
                    sources.insert(rows.integer(0));
            }
        }
        for (const Id source : sources)
        {
            auto row = database_.query("SELECT content FROM note WHERE id = ?", source);
            if (row.step())
                indexLinks(source, row.text(0));
        }
    }

    void Store::rereadEmbedding(Id noteId)
    {
        auto row = database_.query("SELECT content FROM note WHERE id = ? AND instr(content, '![[') > 0", noteId);
        if (row.step())
            indexLinks(noteId, row.text(0));
    }

    void Store::rereadOldLinks()
    {
        std::set<Id> sources;
        auto rows = database_.query("SELECT source_id, target, by_uuid FROM link WHERE instr(target, '#') > 0");
        while (rows.step())
            if (!rows.flag(2) && readLink(rows.text(1)).note != rows.text(1))
                sources.insert(rows.integer(0));
        if (sources.empty())
            return;
        Transaction transaction(database_);
        for (const Id source : sources)
        {
            auto row = database_.query("SELECT content FROM note WHERE id = ?", source);
            if (row.step())
                indexLinks(source, row.text(0));
        }
        transaction.commit();
    }
}
