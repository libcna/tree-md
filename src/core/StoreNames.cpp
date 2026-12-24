// The part of Store that knows by which names notes are called: their aliases, and the notes that are wanted.
#include "core/Store.hpp"

#include <set>

#include "core/Util.hpp"
#include "core/WikiLink.hpp"

namespace treemd
{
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
        Transaction transaction(database_);
        requireWritable(noteId);
        if (foldCase(requireInfo(noteId).title) == key)
            return false;
        database_.run("INSERT OR IGNORE INTO note_alias(note_id, name, key, position) VALUES (?1, ?2, ?3, (SELECT coalesce(max(position), -1) + 1 FROM note_alias WHERE note_id = ?1))", noteId, text, key);
        const bool added = database_.changes() > 0;
        transaction.commit();
        return added;
    }

    void Store::removeAlias(Id noteId, const std::string& name)
    {
        Transaction transaction(database_);
        requireWritable(noteId);
        database_.run("DELETE FROM note_alias WHERE note_id = ? AND key = ?", noteId, foldCase(nameOf(name)));
        transaction.commit();
    }

    std::vector<Id> Store::notesCalled(const std::string& key)
    {
        std::vector<Id> ids;
        auto rows = database_.query("SELECT id FROM note WHERE deleted_at IS NULL AND id IN (SELECT id FROM note WHERE title_key = ?1 UNION SELECT note_id FROM note_alias WHERE key = ?1) ORDER BY id", key);
        while (rows.step())
            ids.push_back(rows.integer(0));
        return ids;
    }

    std::vector<NoteInfo> Store::notesNamed(Id treeId, const std::string& name)
    {
        std::vector<NoteInfo> result;
        for (const Id id : notesCalled(foldCase(nameOf(name))))
            if (auto note = info(id); note && note->treeId == treeId)
                result.push_back(std::move(*note));
        return result;
    }

    // --- wanted notes -----------------------------------------------------------------------------------------------

    std::vector<WantedNote> Store::wantedNotes(Id treeId)
    {
        std::vector<WantedNote> result;
        auto rows = database_.query(std::string("SELECT w.id, w.tree_id, w.title, w.by_link, w.created_at, "
                                    "(SELECT count(DISTINCT n.id) FROM link l JOIN note n ON n.id = l.source_id WHERE l.target_key = w.title_key AND l.by_uuid = 0 AND n.tree_id = w.tree_id AND n.deleted_at IS NULL), ")
                                   + calledIn("w.tree_id", "w.title_key") + " "
                                    "FROM wanted_note w WHERE w.tree_id = ? ORDER BY skey(w.title), w.id", treeId);
        while (rows.step())
            result.push_back({rows.integer(0), rows.integer(1), rows.text(2), rows.flag(3), rows.integer(4), rows.number(5), rows.flag(6)});
        return result;
    }

    std::optional<WantedNote> Store::wantedNote(Id id)
    {
        auto row = database_.query("SELECT tree_id FROM wanted_note WHERE id = ?", id);
        if (row.step())
            for (auto& each : wantedNotes(row.integer(0)))
                if (each.id == id)
                    return std::move(each);
        return std::nullopt;
    }

    bool Store::addWanted(Id treeId, const std::string& name)
    {
        const std::string text = nameOf(name), key = foldCase(text);
        if (text.empty())
            throw ModelError("A wanted note needs a name.");
        Transaction transaction(database_);
        if (!tree(treeId))
            throw ModelError("The tree does not exist.");
        if (const auto there = notesNamed(treeId, text); !there.empty())
            throw ModelError("There is a note of this name already: " + pathText(there.front().id));
        database_.run("INSERT OR IGNORE INTO wanted_note(tree_id, title, title_key, by_link, created_at) VALUES (?, ?, ?, 0, ?)", treeId, text, key, nowMillis());
        const bool added = database_.changes() > 0;
        if (!added) // now it is there because the user wants it, whatever becomes of the links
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

    void Store::keepWanted(Id id) { database_.run("UPDATE wanted_note SET by_link = 0 WHERE id = ?", id); }

    Note Store::createWanted(Id wantedId, std::optional<Id> parentId, int position)
    {
        Transaction transaction(database_);
        const auto wanted = wantedNote(wantedId);
        if (!wanted)
            throw ModelError("This wanted note is not in the list any more.");
        const Note note = createNote(wanted->treeId, parentId, wanted->title, position);
        removeWanted(wantedId);
        transaction.commit();
        return note;
    }

    void Store::wantTargets(Id noteId, const std::vector<std::string>& targets)
    {
        const auto source = info(noteId);
        if (!source || source->deleted)
            return;
        for (const auto& target : targets)
        {
            const std::string key = foldCase(target);
            if (isUuid(target) || key == arrivingKey_)
                continue;
            auto there = database_.query("SELECT " + calledIn("?1", "?2"), source->treeId, key);
            there.step();
            if (!there.flag(0))
                database_.run("INSERT OR IGNORE INTO wanted_note(tree_id, title, title_key, by_link, created_at) VALUES (?, ?, ?, 1, ?)", source->treeId, target, key, nowMillis());
        }
    }

    void Store::forgetUnlinkedWanted()
    {
        database_.run("DELETE FROM wanted_note WHERE by_link != 0 AND NOT EXISTS "
                      "(SELECT 1 FROM link l JOIN note n ON n.id = l.source_id WHERE l.target_key = wanted_note.title_key AND l.by_uuid = 0 AND n.tree_id = wanted_note.tree_id AND n.deleted_at IS NULL)");
    }

    void Store::indexLinks(Id noteId, const std::string& content)
    {
        std::set<std::string> before;
        auto known = database_.query("SELECT target_key FROM link WHERE source_id = ? AND by_uuid = 0", noteId);
        while (known.step())
            before.insert(known.text(0));
        database_.run("DELETE FROM link WHERE source_id = ?", noteId);
        std::vector<std::string> added;
        for (const auto& link : scanWikiLinks(content))
        {
            const std::string key = foldCase(link.target);
            database_.run("INSERT INTO link(source_id, target, target_key, by_uuid) VALUES (?, ?, ?, ?)", noteId, link.target, key, link.byUuid());
            if (!link.byUuid() && !before.contains(key))
                added.push_back(link.target);
        }
        // Only what is new: a wanted note that the user has removed does not come back with every letter of the text.
        wantTargets(noteId, added);
        if (!before.empty())
            forgetUnlinkedWanted();
    }

    void Store::wantAgain(const std::vector<Id>& notes)
    {
        for (const Id id : notes)
        {
            std::vector<std::string> targets;
            auto rows = database_.query("SELECT target FROM link WHERE source_id = ? AND by_uuid = 0", id);
            while (rows.step())
                targets.push_back(rows.text(0));
            wantTargets(id, targets);
        }
        forgetUnlinkedWanted();
    }
}
