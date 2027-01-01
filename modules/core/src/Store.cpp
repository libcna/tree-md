#include "treemd/core/Store.hpp"

#include <algorithm>
#include <map>
#include <set>

#include "treemd/core/Platform.hpp"
#include "treemd/core/Query.hpp"
#include "treemd/core/utils/Utils.hpp"
#include "treemd/core/WikiLink.hpp"

namespace treemd::core
{
    using namespace treemd::core::utils;
    namespace
    {
        // Format 4 is that of the releases 0.1.0 and 0.1.1. What is released is never changed any more: people have vaults of it. A change of
        // the tables is a new SCHEMA_6 and so on, which keeps all content, and tests/data gets a vault of each release.
        constexpr int SCHEMA_VERSION = Store::FORMAT;
        constexpr std::int64_t APPLICATION_ID = Store::APPLICATION;

        constexpr const char* SCHEMA_1 = R"sql(
CREATE TABLE tree (
    id INTEGER PRIMARY KEY,
    uuid TEXT NOT NULL UNIQUE,
    name TEXT NOT NULL,
    position INTEGER NOT NULL DEFAULT 0,
    created_at INTEGER NOT NULL,
    updated_at INTEGER NOT NULL
);

-- The second foreign key is what keeps a parent in the tree of its children: it names the tree and the note
-- together. It is checked at the end of a transaction, so that a note can change its tree with all below it.
CREATE TABLE note (
    id INTEGER PRIMARY KEY,
    uuid TEXT NOT NULL UNIQUE,
    tree_id INTEGER NOT NULL REFERENCES tree(id) ON DELETE CASCADE,
    parent_id INTEGER,
    position INTEGER NOT NULL DEFAULT 0,
    title TEXT NOT NULL,
    content TEXT NOT NULL DEFAULT '',
    expanded INTEGER NOT NULL DEFAULT 0,
    favorite_at INTEGER,
    deleted_at INTEGER,
    created_at INTEGER NOT NULL,
    updated_at INTEGER NOT NULL,
    UNIQUE (tree_id, id),
    FOREIGN KEY (tree_id, parent_id) REFERENCES note(tree_id, id) ON DELETE CASCADE DEFERRABLE INITIALLY DEFERRED
);
CREATE INDEX note_children ON note(tree_id, parent_id, position);
CREATE INDEX note_parent ON note(parent_id);
CREATE INDEX note_updated ON note(updated_at);

CREATE TABLE tag (
    id INTEGER PRIMARY KEY,
    name TEXT NOT NULL,
    key TEXT NOT NULL UNIQUE   -- the name in lower case
);
CREATE TABLE note_tag (
    note_id INTEGER NOT NULL REFERENCES note(id) ON DELETE CASCADE,
    tag_id INTEGER NOT NULL REFERENCES tag(id) ON DELETE CASCADE,
    PRIMARY KEY (note_id, tag_id)
) WITHOUT ROWID;
CREATE INDEX note_tag_tag ON note_tag(tag_id);

CREATE TABLE note_property (
    note_id INTEGER NOT NULL REFERENCES note(id) ON DELETE CASCADE,
    key TEXT NOT NULL,
    value TEXT NOT NULL DEFAULT '',
    position INTEGER NOT NULL DEFAULT 0,
    PRIMARY KEY (note_id, key)
) WITHOUT ROWID;

CREATE TABLE attachment (
    id INTEGER PRIMARY KEY,
    uuid TEXT NOT NULL UNIQUE,
    note_id INTEGER NOT NULL REFERENCES note(id) ON DELETE CASCADE,
    file_name TEXT NOT NULL,
    size INTEGER NOT NULL DEFAULT 0,
    created_at INTEGER NOT NULL,
    UNIQUE (note_id, file_name)
);

-- The links found in the text of a note. target_key is the title in lower case, or the UUID.
CREATE TABLE link (
    source_id INTEGER NOT NULL REFERENCES note(id) ON DELETE CASCADE,
    target TEXT NOT NULL,
    target_key TEXT NOT NULL,
    by_uuid INTEGER NOT NULL
);
CREATE INDEX link_source ON link(source_id);
CREATE INDEX link_target ON link(target_key);

CREATE TABLE setting (
    key TEXT PRIMARY KEY,
    value TEXT NOT NULL
) WITHOUT ROWID;

CREATE VIRTUAL TABLE note_fts USING fts5(
    title, content, content='note', content_rowid='id',
    tokenize="unicode61 remove_diacritics 2", prefix='2 3');
CREATE TRIGGER note_fts_insert AFTER INSERT ON note BEGIN
    INSERT INTO note_fts(rowid, title, content) VALUES (new.id, new.title, new.content);
END;
CREATE TRIGGER note_fts_delete AFTER DELETE ON note BEGIN
    INSERT INTO note_fts(note_fts, rowid, title, content) VALUES ('delete', old.id, old.title, old.content);
END;
CREATE TRIGGER note_fts_update AFTER UPDATE OF title, content ON note BEGIN
    INSERT INTO note_fts(note_fts, rowid, title, content) VALUES ('delete', old.id, old.title, old.content);
    INSERT INTO note_fts(rowid, title, content) VALUES (new.id, new.title, new.content);
END;
)sql";

        // title_key is the title in lower case, as foldCase() makes it: links are looked up by it, many at once when a
        // text is shown.
        constexpr const char* SCHEMA_2 = R"sql(
ALTER TABLE note ADD COLUMN title_key TEXT NOT NULL DEFAULT '';
ALTER TABLE note ADD COLUMN protected INTEGER NOT NULL DEFAULT 0;
UPDATE note SET title_key = fold(title);
CREATE INDEX note_title_key ON note(title_key);
)sql";

        // kept_at is when the version was made; written_at when the note had got that state.
        constexpr const char* SCHEMA_3 = R"sql(
CREATE TABLE note_version (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    note_id INTEGER NOT NULL REFERENCES note(id) ON DELETE CASCADE,
    title TEXT NOT NULL,
    content TEXT NOT NULL,
    written_at INTEGER NOT NULL,
    kept_at INTEGER NOT NULL
);
CREATE INDEX note_version_note ON note_version(note_id, id);
)sql";

        // A task outlives its note, a reminder does not. deadline is a day as text, or empty; done_at is 0 while it is open.
        constexpr const char* SCHEMA_4 = R"sql(
CREATE TABLE task (
    id INTEGER PRIMARY KEY,
    uuid TEXT NOT NULL UNIQUE,
    tree_id INTEGER NOT NULL REFERENCES tree(id) ON DELETE CASCADE,
    note_id INTEGER REFERENCES note(id) ON DELETE SET NULL,
    title TEXT NOT NULL,
    description TEXT NOT NULL DEFAULT '',
    group_name TEXT NOT NULL DEFAULT '',
    deadline TEXT NOT NULL DEFAULT '',
    repeat_days INTEGER NOT NULL DEFAULT 0,
    asap INTEGER NOT NULL DEFAULT 0,
    done_at INTEGER NOT NULL DEFAULT 0,
    last_done_at INTEGER NOT NULL DEFAULT 0,
    created_at INTEGER NOT NULL
);
CREATE INDEX task_tree ON task(tree_id);
CREATE INDEX task_note ON task(note_id);
CREATE INDEX task_open ON task(done_at, deadline);
CREATE TABLE reminder (
    id INTEGER PRIMARY KEY,
    uuid TEXT NOT NULL UNIQUE,
    note_id INTEGER NOT NULL REFERENCES note(id) ON DELETE CASCADE,
    text TEXT NOT NULL DEFAULT '',
    days INTEGER NOT NULL DEFAULT 0,
    due_at INTEGER NOT NULL,
    created_at INTEGER NOT NULL
);
CREATE INDEX reminder_note ON reminder(note_id);
CREATE INDEX reminder_due ON reminder(due_at);
)sql";

        // secret is the text of an encrypted note, whose content is empty then: whatever does not know of encryption, such as
        // the full-text index, finds nothing there that it could give away.
        constexpr const char* SCHEMA_5 = R"sql(
ALTER TABLE note ADD COLUMN secret TEXT;
ALTER TABLE note_version ADD COLUMN secret TEXT;
CREATE TABLE saved_search (
    id INTEGER PRIMARY KEY,
    name TEXT NOT NULL UNIQUE,
    query TEXT NOT NULL
);
)sql";

        // The names of notes that are still to be made start with the links to names that no note of their tree has, as Store::wantLinked() would find them.
        constexpr const char* SCHEMA_6 = R"sql(
CREATE TABLE note_alias (
    note_id INTEGER NOT NULL REFERENCES note(id) ON DELETE CASCADE,
    name TEXT NOT NULL,
    key TEXT NOT NULL,         -- the name in lower case
    position INTEGER NOT NULL DEFAULT 0,
    PRIMARY KEY (note_id, key)
) WITHOUT ROWID;
CREATE INDEX note_alias_key ON note_alias(key);
CREATE TABLE wanted_note (
    id INTEGER PRIMARY KEY,
    tree_id INTEGER NOT NULL REFERENCES tree(id) ON DELETE CASCADE,
    title TEXT NOT NULL,
    title_key TEXT NOT NULL,
    by_link INTEGER NOT NULL DEFAULT 0,
    created_at INTEGER NOT NULL,
    UNIQUE (tree_id, title_key)
);
INSERT OR IGNORE INTO wanted_note(tree_id, title, title_key, by_link, created_at)
    SELECT n.tree_id, l.target, l.target_key, 1, CAST(strftime('%s', 'now') AS INTEGER) * 1000 FROM link l JOIN note n ON n.id = l.source_id
    WHERE l.by_uuid = 0 AND n.deleted_at IS NULL AND NOT EXISTS (SELECT 1 FROM note t WHERE t.title_key = l.target_key AND t.tree_id = n.tree_id AND t.deleted_at IS NULL)
    ORDER BY n.id;
)sql";

        // A source belongs to the whole vault. note_source says that a note has something from it, and from which place; a note may refer to several
        // places of one. There is no format 7 here: that number was used by versions which were never released.
        constexpr const char* SCHEMA_8 = R"sql(
CREATE TABLE source (
    id INTEGER PRIMARY KEY,
    uuid TEXT NOT NULL UNIQUE,
    title TEXT NOT NULL,
    kind TEXT NOT NULL,
    author TEXT NOT NULL DEFAULT '',
    year TEXT NOT NULL DEFAULT '',
    url TEXT NOT NULL DEFAULT '',
    description TEXT NOT NULL DEFAULT '',
    created_at INTEGER NOT NULL,
    updated_at INTEGER NOT NULL
);
CREATE TABLE note_source (
    id INTEGER PRIMARY KEY,
    uuid TEXT NOT NULL UNIQUE,
    note_id INTEGER NOT NULL REFERENCES note(id) ON DELETE CASCADE,
    source_id INTEGER NOT NULL REFERENCES source(id) ON DELETE RESTRICT,
    page TEXT NOT NULL DEFAULT '',
    chapter TEXT NOT NULL DEFAULT '',
    remark TEXT NOT NULL DEFAULT '',
    created_at INTEGER NOT NULL,
    UNIQUE (note_id, source_id, page, chapter)
);
CREATE INDEX note_source_source ON note_source(source_id);
)sql";

        // The sheets of a tree. Rows and columns are counted from 0; the row 0 is the heading. filter has the values that are shown, each with a line end
        // behind it, or NULL if there is no filter. value_columns are numbers with commas between them. last_row is -1 for all rows to the end.
        constexpr const char* SCHEMA_9 = R"sql(
CREATE TABLE sheet (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    uuid TEXT NOT NULL UNIQUE,
    tree_id INTEGER NOT NULL REFERENCES tree(id) ON DELETE CASCADE,
    name TEXT NOT NULL,
    position INTEGER NOT NULL DEFAULT 0,
    row_count INTEGER NOT NULL,
    frozen_columns INTEGER NOT NULL DEFAULT 0,
    sort_column INTEGER,
    sort_descending INTEGER NOT NULL DEFAULT 0,
    created_at INTEGER NOT NULL,
    updated_at INTEGER NOT NULL
);
CREATE INDEX sheet_tree ON sheet(tree_id, position);
CREATE TABLE sheet_column (
    sheet_id INTEGER NOT NULL REFERENCES sheet(id) ON DELETE CASCADE,
    position INTEGER NOT NULL,
    width INTEGER NOT NULL,
    rule_kind TEXT NOT NULL DEFAULT 'any',
    rule_test TEXT NOT NULL DEFAULT 'none',
    rule_first TEXT NOT NULL DEFAULT '',
    rule_second TEXT NOT NULL DEFAULT '',
    allow_empty INTEGER NOT NULL DEFAULT 1,
    filter TEXT,
    PRIMARY KEY (sheet_id, position)
) WITHOUT ROWID;
CREATE TABLE sheet_cell (
    sheet_id INTEGER NOT NULL REFERENCES sheet(id) ON DELETE CASCADE,
    row INTEGER NOT NULL,
    col INTEGER NOT NULL,
    text TEXT NOT NULL,
    style INTEGER NOT NULL DEFAULT 0, -- 1 bold, 2 italic, 4 strikethrough, added
    PRIMARY KEY (sheet_id, row, col)
) WITHOUT ROWID;
CREATE TABLE sheet_chart (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    uuid TEXT NOT NULL UNIQUE,
    sheet_id INTEGER NOT NULL REFERENCES sheet(id) ON DELETE CASCADE,
    position INTEGER NOT NULL DEFAULT 0,
    kind TEXT NOT NULL,
    title TEXT NOT NULL DEFAULT '',
    label_column INTEGER NOT NULL,
    value_columns TEXT NOT NULL,
    first_row INTEGER NOT NULL,
    last_row INTEGER NOT NULL
);
CREATE INDEX sheet_chart_sheet ON sheet_chart(sheet_id);
)sql";

        // When a task comes again besides after some days: "monday" to "sunday", or "1" to "31" for a day of the month. A version of a note has its tags and
        // properties if details is 1; a tag has no key.
        constexpr const char* SCHEMA_10 = R"sql(
ALTER TABLE task ADD COLUMN repeat_on TEXT NOT NULL DEFAULT '';
ALTER TABLE note_version ADD COLUMN details INTEGER NOT NULL DEFAULT 0;
CREATE TABLE note_version_detail (
    version_id INTEGER NOT NULL REFERENCES note_version(id) ON DELETE CASCADE,
    position INTEGER NOT NULL,
    key TEXT,
    value TEXT NOT NULL,
    PRIMARY KEY (version_id, position)
);
)sql";

        const std::string COLUMNS = "n.id, n.uuid, n.tree_id, n.parent_id, n.position, n.title, n.expanded, n.favorite_at, n.deleted_at, n.created_at, n.updated_at, "
                                    "(SELECT count(*) FROM note c WHERE c.parent_id = n.id AND c.deleted_at IS NULL), n.protected, n.secret IS NOT NULL, ifnull(n.secret LIKE 'old:%', 0)";
        constexpr int COLUMN_COUNT = 15;
        /// In front of texts whose key was left behind; see Store::OLD_KEY. A sealed text itself begins with a digit.
        constexpr std::string_view OLD_MARK = "old:";
        const std::string SELECT_INFO = "SELECT " + COLUMNS + " FROM note n ";
        const std::string SELECT_VERSION = "SELECT v.id, v.note_id, v.title, v.content, v.written_at, v.secret, v.secret IS NOT NULL, n.uuid, v.details FROM note_version v JOIN note n ON n.id = v.note_id ";
        /// The note ?1 and everything below it.
        const std::string SUBTREE = "WITH RECURSIVE sub(id) AS (SELECT ?1 UNION ALL SELECT n.id FROM note n JOIN sub ON n.parent_id = sub.id) ";

        NoteInfo readInfo(const Statement& row)
        {
            NoteInfo info;
            info.id = row.integer(0);
            info.uuid = row.text(1);
            info.treeId = row.integer(2);
            info.parentId = row.optionalInteger(3);
            info.position = row.number(4);
            info.title = row.text(5);
            info.expanded = row.flag(6);
            info.favorite = !row.isNull(7);
            info.deleted = !row.isNull(8);
            info.deletedAt = row.integer(8);
            info.createdAt = row.integer(9);
            info.updatedAt = row.integer(10);
            info.childCount = row.number(11);
            info.isProtected = row.flag(12);
            info.isEncrypted = row.flag(13);
            info.isLeftBehind = row.flag(14);
            return info;
        }

        Tree readTree(const Statement& row)
        {
            Tree tree;
            tree.id = row.integer(0);
            tree.uuid = row.text(1);
            tree.name = row.text(2);
            tree.position = row.number(3);
            return tree;
        }

        Attachment readAttachment(const Statement& row)
        {
            Attachment attachment;
            attachment.id = row.integer(0);
            attachment.uuid = row.text(1);
            attachment.noteId = row.integer(2);
            attachment.fileName = row.text(3);
            attachment.size = row.integer(4);
            attachment.createdAt = row.integer(5);
            return attachment;
        }
        constexpr const char* SELECT_ATTACHMENT = "SELECT id, uuid, note_id, file_name, size, created_at FROM attachment ";

        /// A text as a pattern of LIKE ... ESCAPE '\' that finds it anywhere.
        std::string containsPattern(std::string_view text)
        {
            std::string pattern = "%";
            for (const char c : text)
            {
                if (c == '%' || c == '_' || c == '\\')
                    pattern += '\\';
                pattern += c;
            }
            pattern += '%';
            return pattern;
        }

        bool hasWordCharacter(std::string_view text)
        {
            return std::ranges::any_of(text, [](char c) {
                const auto byte = static_cast<unsigned char>(c);
                return byte >= 0x80 || (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
            });
        }

        /// The terms as an expression of FTS5: each one a quoted string, the unquoted ones as prefixes.
        std::string ftsExpression(const Query& query)
        {
            std::string expression;
            for (const auto& term : query.terms)
            {
                if (!hasWordCharacter(term.text))
                    continue;
                if (!expression.empty())
                    expression += ' ';
                expression += '"';
                for (const char c : term.text)
                {
                    if (c == '"')
                        expression += '"';
                    expression += c;
                }
                expression += '"';
                if (!term.phrase)
                    expression += '*';
            }
            return expression;
        }

        const std::string HAS_TAG = "EXISTS (SELECT 1 FROM note_tag nt JOIN tag t ON t.id = nt.tag_id WHERE nt.note_id = n.id AND t.key = ?)";

        /// The values for the conditions that Store::clause() has written, in the same order.
        void bind(Statement& statement, int& index, const Query& query)
        {
            using Kind = Query::Condition::Kind;
            for (const auto& each : query.conditions)
                switch (each.kind)
                {
                case Kind::Tag: statement.bind(++index, each.value); break;
                case Kind::Property:
                    statement.bind(++index, each.name);
                    statement.bind(++index, each.prefix ? containsPattern(each.value).substr(1) : each.value);
                    break;
                case Kind::Title:
                case Kind::Alias: statement.bind(++index, containsPattern(each.value)); break;
                case Kind::Changed:
                case Kind::Created:
                    statement.bind(++index, each.from);
                    statement.bind(++index, each.to);
                    break;
                case Kind::Tree: statement.bind(++index, containsPattern(each.value).substr(1)); break;
                case Kind::Source: statement.bind(++index, containsPattern(each.value)); break;
                default: break;
                }
        }
    }

    Store::Store(const std::filesystem::path& databaseFile) : file_(databaseFile), database_(databaseFile)
    {
        migrate();
        rereadOldLinks();
    }

    void Store::copyTo(const std::filesystem::path& file)
    {
        std::filesystem::path next = file;
        next += ".new";
        std::error_code error;
        std::filesystem::remove(next, error); // of an attempt that did not come to its end
        try
        {
            // A whole database, also with what still stands in the journal beside the file.
            database_.run("VACUUM INTO ?", next.string());
            {
                Database copy(next);
                auto check = copy.query("PRAGMA integrity_check");
                if (!check.step() || check.text(0) != "ok")
                    throw ModelError("The copy is damaged.");
            }
            // It is on the disk, and not only on its way there, when the user is told so.
            if (!platform::flushToDisk(next))
                throw ModelError("The copy could not be written to the disk.");
            std::filesystem::rename(next, file);
        }
        catch (const std::exception&)
        {
            std::filesystem::remove(next, error);
            throw;
        }
    }

    std::filesystem::path Store::backUpInto(const std::filesystem::path& directory, const std::string& name)
    {
        std::filesystem::path file = directory / (name + ".sqlite3");
        for (int i = 2; std::filesystem::exists(file); ++i)
            file = directory / (name + "-" + std::to_string(i) + ".sqlite3");
        copyTo(file);
        return file;
    }

    void Store::backUp(int format)
    {
        if (file_ == ":memory:")
            return;
        std::filesystem::path copy = file_;
        copy += ".v" + std::to_string(format) + ".bak";
        try
        {
            copyTo(copy);
        }
        catch (const std::exception& failure)
        {
            throw ModelError("The database has to be upgraded, but the copy of it that is made first could not be written to " + copy.string() + ". Nothing was changed.\n" + failure.what());
        }
        upgradeBackup_ = copy;
    }

    void Store::migrate()
    {
        const auto number = [this](const char* sql) {
            auto row = database_.query(sql);
            row.step();
            return row.integer(0);
        };
        // Before anything is written: is this one of ours?
        const auto found = static_cast<int>(number("PRAGMA user_version"));
        if (found == 0 ? number("SELECT count(*) FROM sqlite_master") != 0 : number("PRAGMA application_id") != APPLICATION_ID)
            throw ModelError("The file is a database of another program.");
        if (found > SCHEMA_VERSION)
            throw ModelError("This vault was written by a newer version of Tree MD (format " + std::to_string(found) + ").");
        if (found == UNRELEASED)
            throw ModelError("This vault was written by a version of Tree MD that was never released (format 7). It is left as it is. tools/format_7_to_6.py in the sources of Tree MD writes its database anew so that it can be opened.");
        database_.execute("PRAGMA foreign_keys = ON; PRAGMA journal_mode = WAL; PRAGMA synchronous = NORMAL;");
        if (found == SCHEMA_VERSION)
            return checkFormat();
        if (found > 0)
            backUp(found);
        Transaction transaction(database_);
        if (found < 1)
        {
            database_.execute(SCHEMA_1);
            database_.execute("PRAGMA application_id = " + std::to_string(APPLICATION_ID));
        }
        if (found < 2)
            database_.execute(SCHEMA_2);
        if (found < 3)
            database_.execute(SCHEMA_3);
        if (found < 4)
            database_.execute(SCHEMA_4);
        if (found < 5)
            database_.execute(SCHEMA_5);
        if (found < 6)
            database_.execute(SCHEMA_6);
        if (found < 8)
            database_.execute(SCHEMA_8);
        if (found < 9)
            database_.execute(SCHEMA_9);
        if (found < 10)
            database_.execute(SCHEMA_10);
        database_.execute("PRAGMA user_version = " + std::to_string(SCHEMA_VERSION));
        checkFormat();
        if (found > 0 && found < 10)
        {
            // Notes that are embedded were no links, and "[[a\_b]]" was one to a note of just this name.
            std::vector<std::pair<Id, std::string>> texts;
            auto rows = database_.query("SELECT id, content FROM note WHERE instr(content, '![[') > 0 OR (instr(content, '[[') > 0 AND instr(content, '\\') > 0)");
            while (rows.step())
                texts.emplace_back(rows.integer(0), rows.text(1));
            for (const auto& [id, text] : texts)
                indexLinks(id, text);
        }
        transaction.commit();
    }

    void Store::checkFormat()
    {
        try
        {
            for (const std::string& sql : {"SELECT " + COLUMNS + ", n.content, n.title_key, n.secret FROM note n", std::string("SELECT id, uuid, name, position FROM tree"), std::string("SELECT id, name, key FROM tag"),
                                           std::string("SELECT note_id, tag_id FROM note_tag"), std::string("SELECT note_id, key, value, position FROM note_property"),
                                           std::string("SELECT id, uuid, note_id, file_name, size, created_at FROM attachment"), std::string("SELECT source_id, target, target_key, by_uuid FROM link"),
                                           std::string("SELECT key, value FROM setting"), std::string("SELECT id, note_id, title, content, written_at, kept_at, secret, details FROM note_version"),
                                           std::string("SELECT version_id, position, key, value FROM note_version_detail"), std::string("SELECT rowid, title, content FROM note_fts"),
                                           std::string("SELECT id, uuid, tree_id, note_id, title, description, group_name, deadline, repeat_days, repeat_on, asap, done_at, last_done_at, created_at FROM task"),
                                           std::string("SELECT id, uuid, note_id, text, days, due_at, created_at FROM reminder"), std::string("SELECT id, name, query FROM saved_search"),
                                           std::string("SELECT note_id, name, key, position FROM note_alias"), std::string("SELECT id, tree_id, title, title_key, by_link, created_at FROM wanted_note"),
                                           std::string("SELECT id, uuid, title, kind, author, year, url, description, created_at, updated_at FROM source"),
                                           std::string("SELECT id, uuid, note_id, source_id, page, chapter, remark, created_at FROM note_source"),
                                           std::string("SELECT id, uuid, tree_id, name, position, row_count, frozen_columns, sort_column, sort_descending, created_at, updated_at FROM sheet"),
                                           std::string("SELECT sheet_id, position, width, rule_kind, rule_test, rule_first, rule_second, allow_empty, filter FROM sheet_column"),
                                           std::string("SELECT sheet_id, row, col, text, style FROM sheet_cell"),
                                           std::string("SELECT id, uuid, sheet_id, position, kind, title, label_column, value_columns, first_row, last_row FROM sheet_chart")})
                (void)database_.prepare(sql);
        }
        catch (const SqlError& error)
        {
            throw ModelError(std::string("The database of the vault is damaged: ") + error.what());
        }
    }

    // --- trees --------------------------------------------------------------------------------------------------

    std::vector<Tree> Store::trees()
    {
        std::vector<Tree> result;
        auto rows = database_.query("SELECT id, uuid, name, position FROM tree ORDER BY position, id");
        while (rows.step())
            result.push_back(readTree(rows));
        return result;
    }

    std::optional<Tree> Store::tree(Id id)
    {
        auto row = database_.query("SELECT id, uuid, name, position FROM tree WHERE id = ?", id);
        return row.step() ? std::optional(readTree(row)) : std::nullopt;
    }

    Tree Store::createTree(const std::string& name)
    {
        const std::string text = trim(name);
        if (text.empty())
            throw ModelError("A tree needs a name.");
        const auto now = nowMillis();
        database_.run("INSERT INTO tree(uuid, name, position, created_at, updated_at) VALUES (?, ?, (SELECT coalesce(max(position), -1) + 1 FROM tree), ?, ?)", newUuid(), text, now, now);
        return *tree(database_.lastInsertId());
    }

    void Store::renameTree(Id id, const std::string& name)
    {
        const std::string text = trim(name);
        if (text.empty())
            throw ModelError("A tree needs a name.");
        database_.run("UPDATE tree SET name = ?, updated_at = ? WHERE id = ?", text, nowMillis(), id);
    }

    void Store::moveTree(Id id, int position)
    {
        Transaction transaction(database_);
        std::vector<Id> order;
        for (const auto& each : trees())
            if (each.id != id)
                order.push_back(each.id);
        const auto index = static_cast<std::size_t>(std::clamp(position, 0, static_cast<int>(order.size())));
        order.insert(order.begin() + static_cast<std::ptrdiff_t>(index), id);
        for (std::size_t i = 0; i < order.size(); ++i)
            database_.run("UPDATE tree SET position = ? WHERE id = ?", static_cast<int>(i), order[i]);
        transaction.commit();
    }

    std::vector<std::string> Store::deleteTree(Id id)
    {
        Transaction transaction(database_);
        auto locked = database_.query("SELECT count(*), min(title) FROM note WHERE tree_id = ? AND protected != 0", id);
        locked.step();
        if (locked.number(0) > 0)
            throw ModelError("The tree has protected notes, such as '" + locked.text(1) + "'. Take their protection away first.");
        std::vector<std::string> uuids;
        auto rows = database_.query("SELECT uuid FROM note WHERE tree_id = ?", id);
        while (rows.step())
            uuids.push_back(rows.text(0));
        std::vector<Id> going;
        auto present = database_.query("SELECT id FROM note WHERE tree_id = ? AND deleted_at IS NULL", id);
        while (present.step())
            going.push_back(present.integer(0));
        const auto names = namesOf(going);
        database_.run("DELETE FROM tree WHERE id = ?", id);
        rereadLinks(names);
        database_.run("DELETE FROM tag WHERE id NOT IN (SELECT tag_id FROM note_tag)");
        transaction.commit();
        return uuids;
    }

    // --- notes --------------------------------------------------------------------------------------------------

    std::vector<NoteInfo> Store::infos(Statement& statement)
    {
        std::vector<NoteInfo> result;
        while (statement.step())
            result.push_back(readInfo(statement));
        return result;
    }

    std::optional<NoteInfo> Store::info(Id id)
    {
        auto row = database_.query(SELECT_INFO + "WHERE n.id = ?", id);
        return row.step() ? std::optional(readInfo(row)) : std::nullopt;
    }

    NoteInfo Store::requireInfo(Id id)
    {
        auto found = info(id);
        if (!found)
            throw ModelError("The note does not exist.");
        return *found;
    }

    std::optional<NoteInfo> Store::infoByUuid(std::string_view uuid)
    {
        auto row = database_.query(SELECT_INFO + "WHERE n.uuid = ?", foldCase(uuid));
        return row.step() ? std::optional(readInfo(row)) : std::nullopt;
    }

    std::optional<Note> Store::note(Id id)
    {
        auto row = database_.query("SELECT " + COLUMNS + ", n.content, n.secret FROM note n WHERE n.id = ?", id);
        if (!row.step())
            return std::nullopt;
        Note result;
        static_cast<NoteInfo&>(result) = readInfo(row);
        result.isLocked = result.isEncrypted && (result.isLeftBehind || !key_);
        result.content = readable(result.uuid, row.text(COLUMN_COUNT), row.text(COLUMN_COUNT + 1), result.isEncrypted);
        return result;
    }

    std::vector<NoteInfo> Store::treeNotes(Id treeId)
    {
        auto rows = database_.query(SELECT_INFO + "WHERE n.tree_id = ? AND n.deleted_at IS NULL ORDER BY n.parent_id, n.position, n.id", treeId);
        auto notes = infos(rows);
        auto looks = database_.query("SELECT p.note_id, p.key, p.value FROM note n JOIN note_property p ON p.note_id = n.id WHERE n.tree_id = ? AND p.key COLLATE NOCASE IN ('icon', 'color') AND p.value != ''", treeId);
        std::map<Id, std::pair<std::string, std::string>> found;
        while (looks.step())
            (foldCase(looks.text(1)) == "icon" ? found[looks.integer(0)].first : found[looks.integer(0)].second) = looks.text(2);
        if (!found.empty())
            for (auto& note : notes)
                if (const auto look = found.find(note.id); look != found.end())
                    std::tie(note.icon, note.color) = look->second;
        return notes;
    }

    std::vector<NoteInfo> Store::children(Id treeId, std::optional<Id> parentId)
    {
        auto rows = database_.query(SELECT_INFO + "WHERE n.tree_id = ? AND n.parent_id IS ? AND n.deleted_at IS NULL ORDER BY n.position, n.id", treeId, parentId);
        return infos(rows);
    }

    std::vector<Id> Store::siblingIds(Id treeId, std::optional<Id> parentId)
    {
        std::vector<Id> ids;
        auto rows = database_.query("SELECT id FROM note WHERE tree_id = ? AND parent_id IS ? AND deleted_at IS NULL ORDER BY position, id", treeId, parentId);
        while (rows.step())
            ids.push_back(rows.integer(0));
        return ids;
    }

    void Store::renumber(const std::vector<Id>& ordered)
    {
        for (std::size_t i = 0; i < ordered.size(); ++i)
            database_.run("UPDATE note SET position = ? WHERE id = ?", static_cast<int>(i), ordered[i]);
    }

    std::vector<NoteInfo> Store::path(Id id)
    {
        std::vector<NoteInfo> result;
        std::optional<Id> at = id;
        while (at && result.size() < 10000)
        {
            auto found = info(*at);
            if (!found)
                break;
            at = found->parentId;
            result.push_back(std::move(*found));
        }
        std::ranges::reverse(result);
        return result;
    }

    std::string Store::pathText(Id id)
    {
        const auto notes = path(id);
        if (notes.empty())
            return {};
        std::string text;
        if (const auto owner = tree(notes.front().treeId))
            text = owner->name;
        for (const auto& each : notes)
            text += " / " + each.title;
        return text;
    }

    Note Store::createNote(Id treeId, std::optional<Id> parentId, const std::string& title, int position)
    {
        std::string name = trim(title);
        if (name.empty())
            name = "Untitled";
        Transaction transaction(database_);
        if (!tree(treeId))
            throw ModelError("The tree does not exist.");
        if (parentId)
        {
            const auto parent = info(*parentId);
            if (!parent || parent->deleted)
                throw ModelError("The parent note does not exist.");
            if (parent->treeId != treeId)
                throw ModelError("A parent note must be in the same tree as its children.");
            if (parent->isProtected)
                throw ModelError("The note '" + parent->title + "' is protected, so no note can be added below it.");
        }
        const auto now = nowMillis();
        // Behind the last one; notes in the trash keep their numbers, so these may have gaps.
        database_.run("INSERT INTO note(uuid, tree_id, parent_id, position, title, title_key, created_at, updated_at) VALUES (?1, ?2, ?3, "
                      "(SELECT coalesce(max(position), -1) + 1 FROM note WHERE tree_id = ?2 AND parent_id IS ?3), ?4, ?5, ?6, ?6)",
                      newUuid(), treeId, parentId, name, foldCase(name), now);
        const Id id = database_.lastInsertId();
        if (position != AT_END)
        {
            auto siblings = siblingIds(treeId, parentId);
            siblings.pop_back(); // the new one
            siblings.insert(siblings.begin() + std::clamp(position, 0, static_cast<int>(siblings.size())), id);
            renumber(siblings);
        }
        rereadLinks({foldCase(name)});
        transaction.commit();
        return *note(id);
    }

    void Store::requireWritable(Id id)
    {
        auto row = database_.query("SELECT title FROM note WHERE id = ? AND protected != 0", id);
        if (row.step())
            throw ModelError("The note '" + row.text(0) + "' is protected.");
    }

    void Store::setProtected(Id id, bool isProtected, bool descendants)
    {
        if (descendants)
            database_.run(SUBTREE + "UPDATE note SET protected = ?2 WHERE id IN (SELECT id FROM sub) AND deleted_at IS NULL", id, isProtected);
        else
            database_.run("UPDATE note SET protected = ? WHERE id = ? AND deleted_at IS NULL", isProtected, id);
    }

    std::vector<Id> Store::withDescendants(Id id)
    {
        std::vector<Id> ids;
        auto rows = database_.query(SUBTREE + "SELECT id FROM sub", id);
        while (rows.step())
            ids.push_back(rows.integer(0));
        return ids;
    }

    std::vector<Id> Store::subtree(Id id, std::optional<std::int64_t> deletedAt)
    {
        std::vector<Id> ids;
        auto rows = database_.query(SUBTREE + "SELECT id FROM note WHERE id IN (SELECT id FROM sub) AND deleted_at IS ?2", id, deletedAt);
        while (rows.step())
            ids.push_back(rows.integer(0));
        return ids;
    }

    int Store::descendantCount(Id id)
    {
        auto row = database_.query(SUBTREE + "SELECT count(*) FROM note WHERE id IN (SELECT id FROM sub) AND id != ?1 AND deleted_at IS NULL", id);
        row.step();
        return row.number(0);
    }

    std::function<bool(Id, const std::string&)> Store::meansOnly(Id id, const std::string& titleKey)
    {
        return [id, titleKey, names = called(titleKey)](Id source, const std::string& target) { return foldCase(target) == titleKey && meantBy(target, names, source) == std::set<Id>{id}; };
    }

    RenameResult Store::setTitle(Id id, const std::string& title, bool updateLinks)
    {
        std::string name = trim(title);
        if (name.empty())
            name = "Untitled";
        Transaction transaction(database_);
        const NoteInfo before = requireInfo(id);
        if (before.title == name)
            return {};
        requireWritable(id);
        RenameResult result;
        const std::string oldKey = foldCase(before.title), newKey = foldCase(name);
        const auto othersCalled = [&](const std::string& key) { return std::ranges::any_of(notesCalled(key), [id](Id each) { return each != id; }); };
        struct Arrival
        {
            Store& store;
            Arrival(Store& to, Id tree, const std::string& key) : store(to)
            {
                store.arrivingTree_ = tree;
                store.arrivingKey_ = key;
            }
            ~Arrival()
            {
                store.arrivingTree_ = 0;
                store.arrivingKey_.clear();
            }
        };
        std::optional<Arrival> arrival;
        if (!before.deleted)
            arrival.emplace(*this, before.treeId, newKey);
        // A title that only changes its case is still found, unless another note has it too.
        if (updateLinks && (oldKey != newKey || othersCalled(oldKey)))
        {
            const bool taken = othersCalled(newKey);
            const std::string byName = taken ? std::string() : targetOfName(name), target = byName.empty() ? before.uuid : byName;
            const auto meant = meansOnly(id, oldKey);
            // With a heading, the whole can be the name of a note: "Yard#Tools". This note is called by its old title no more.
            const auto meansAnother = [&](const std::string& wished) {
                for (const auto& reading : linkReadings(wished))
                {
                    if (foldCase(reading.note) == newKey)
                        return false;
                    if (std::ranges::any_of(called(foldCase(reading.note)), [id](const Called& each) { return each.id != id || each.isAlias; }))
                        return true;
                }
                return false;
            };
            std::vector<Id> sources;
            auto rows = database_.query("SELECT DISTINCT source_id FROM link WHERE by_uuid = 0 AND target_key = ?", oldKey);
            while (rows.step())
                sources.push_back(rows.integer(0));
            for (const Id source : sources)
            {
                auto row = database_.query("SELECT content, protected FROM note WHERE id = ?", source);
                if (!row.step())
                    continue;
                const std::string written = row.text(0);
                const auto follow = [&](const WikiLink& each, bool embedByName) -> std::optional<std::string> {
                    const auto [called, heading] = readLink(each.target);
                    if (!meant(source, called) || (each.embed && meansFile(source, each.target)))
                        return std::nullopt;
                    const bool isRaw = isRawTarget(target) && (!heading.empty() || !each.label.empty() || each.embed); // which have no place in a raw link
                    const std::string wished = heading.empty() || isRaw ? target : linkTarget(target, heading);
                    const auto isMistaken = [&](const std::string& to) { return isRaw || (each.embed && (!embedByName || attachmentMeant(source, to))); }; // an attachment comes before a note
                    if (!isMistaken(wished) && (heading.empty() || (wished.size() <= MAX_LINK_TARGET && !meansAnother(wished))))
                        return wished;
                    if (const std::string byUuid = linkTarget(before.uuid, heading); byUuid.size() <= MAX_LINK_TARGET)
                        return byUuid;
                    return isMistaken(target) ? before.uuid : target; // without the heading
                };
                // The new text. Signs of markdown in what is embedded can belong together with others in the text, and then it
                // would be no link any more: then nothing is returned, and all that is embedded gets the UUID in such a text.
                const auto rewritten = [&](bool embedByName) -> std::optional<std::string> {
                    std::string text = written;
                    std::vector<std::string> targets; // from the last to the first
                    bool hasEmbedded = false;
                    retargetWikiLinks(text, [&](const WikiLink& each) {
                        const auto to = follow(each, embedByName);
                        hasEmbedded = hasEmbedded || (to && each.embed);
                        targets.push_back(to.value_or(each.target));
                        return to;
                    });
                    if (hasEmbedded && embedByName)
                    {
                        std::ranges::reverse(targets);
                        if (!std::ranges::equal(scanWikiLinks(text), targets, {}, &WikiLink::target))
                            return std::nullopt;
                    }
                    return text;
                };
                auto content = rewritten(true);
                if (!content)
                    content = rewritten(false);
                if (*content == written)
                    continue;
                if (row.flag(1))
                {
                    ++result.untouched;
                    continue;
                }
                setContent(source, *content);
                ++result.changed;
            }
        }
        remember(id, false);
        database_.run("UPDATE note SET title = ?, title_key = ?, updated_at = ? WHERE id = ?", name, newKey, nowMillis(), id);
        arrival.reset();
        rereadLinks({oldKey, newKey});
        if (!before.deleted)
            wantLinked(before.treeId, {oldKey}); // links that could not follow
        transaction.commit();
        return result;
    }

    void Store::setContent(Id id, const std::string& content)
    {
        Transaction transaction(database_);
        requireWritable(id);
        auto kept = database_.query("SELECT uuid, secret, title FROM note WHERE id = ? AND secret IS NOT NULL", id);
        if (kept.step())
        {
            if (!key_)
                throw ModelError("The note '" + kept.text(2) + "' is encrypted. Unlock it first.");
            if (kept.text(1).starts_with(OLD_MARK))
                throw ModelError("The note '" + kept.text(2) + "' is encrypted with an earlier password.");
            const std::string uuid = kept.text(0);
            if (secrets::open(*key_, uuid, kept.text(1)) == content)
                return;
            remember(id, false);
            database_.run("UPDATE note SET secret = ?, updated_at = ? WHERE id = ?", secrets::seal(*key_, uuid, content), nowMillis(), id);
            transaction.commit();
            return;
        }
        auto different = database_.query("SELECT 1 FROM note WHERE id = ? AND content != ?", id, content);
        if (!different.step())
            return;
        remember(id, false);
        database_.run("UPDATE note SET content = ?1, updated_at = ?2 WHERE id = ?3 AND content != ?1", content, nowMillis(), id);
        if (database_.changes() > 0)
            indexLinks(id, content);
        transaction.commit();
    }

    void Store::setHistoryRules(int minutes, int count)
    {
        versionInterval_ = static_cast<std::int64_t>(std::max(0, minutes)) * 60 * 1000;
        versionCount_ = std::max(0, count);
    }

    void Store::remember(Id noteId, bool always)
    {
        if (noteId == historyPausedFor_)
            return;
        auto note = database_.query("SELECT title, content, updated_at, created_at, secret FROM note WHERE id = ?", noteId);
        if (!note.step())
            return;
        // An encrypted text is kept as it is, so the key need not be there. It gets another form with every change only.
        const std::string title = note.text(0), content = note.text(1), secret = note.text(4);
        auto last = database_.query("SELECT title, content, kept_at, secret, id, details FROM note_version WHERE note_id = ? ORDER BY id DESC LIMIT 1", noteId);
        const std::int64_t now = nowMillis();
        std::int64_t writtenAt = note.integer(2);
        const bool isFirst = !last.step();
        // A version of before format 10 does not know the tags and properties, so it cannot stand for the present state.
        const bool isWhole = !isFirst && last.flag(5);
        if (isWhole && !always && now - last.integer(2) < versionInterval_)
            return;
        const auto tagsNow = tags(noteId);
        const auto propertiesNow = properties(noteId);
        if (isFirst)
        {
            if (content.empty() && secret.empty() && tagsNow.empty() && propertiesNow.empty())
                return; // a note that has just been made is no state to come back to
        }
        else
        {
            Version kept;
            kept.id = last.integer(4);
            kept.hasDetails = isWhole;
            readDetails(kept);
            if (isWhole && last.text(0) == title && last.text(1) == content && last.text(3) == secret && kept.tags == tagsNow && kept.properties == propertiesNow)
                return;
            // The time of a note is that of its title and text, and the last change may have been one of its tags.
            writtenAt = std::max(writtenAt, last.integer(2));
        }
        database_.run("INSERT INTO note_version(note_id, title, content, written_at, kept_at, secret, details) VALUES (?, ?, ?, ?, ?, nullif(?, ''), 1)", noteId, title, content, writtenAt, now, secret);
        const Id version = database_.lastInsertId();
        int position = 0;
        for (const auto& tag : tagsNow)
            database_.run("INSERT INTO note_version_detail(version_id, position, key, value) VALUES (?, ?, NULL, ?)", version, position++, tag);
        for (const auto& property : propertiesNow)
            database_.run("INSERT INTO note_version_detail(version_id, position, key, value) VALUES (?, ?, ?, ?)", version, position++, property.key, property.value);
        database_.run("DELETE FROM note_version WHERE note_id = ?1 AND id NOT IN (SELECT id FROM note_version WHERE note_id = ?1 ORDER BY id DESC LIMIT ?2)", noteId, versionCount_);
    }

    void Store::keepVersion(Id noteId)
    {
        Transaction transaction(database_);
        remember(noteId, true);
        transaction.commit();
    }

    Version Store::readVersion(const Statement& row)
    {
        Version version{row.integer(0), row.integer(1), row.text(2), readable(row.text(7), row.text(3), row.text(5), row.flag(6)), row.integer(4), row.flag(8)};
        readDetails(version);
        return version;
    }

    void Store::readDetails(Version& version)
    {
        if (!version.hasDetails)
            return;
        auto rows = database_.query("SELECT key, value FROM note_version_detail WHERE version_id = ? ORDER BY position", version.id);
        while (rows.step())
            if (rows.isNull(0))
                version.tags.push_back(rows.text(1));
            else
                version.properties.push_back({rows.text(0), rows.text(1)});
    }

    std::vector<Version> Store::versions(Id noteId)
    {
        std::vector<Version> result;
        auto rows = database_.query(SELECT_VERSION + "WHERE v.note_id = ? ORDER BY v.id DESC", noteId);
        while (rows.step())
            result.push_back(readVersion(rows));
        return result;
    }

    std::optional<Version> Store::version(Id id)
    {
        auto row = database_.query(SELECT_VERSION + "WHERE v.id = ?", id);
        return row.step() ? std::optional(readVersion(row)) : std::nullopt;
    }

    void Store::restoreVersion(Id versionId)
    {
        Transaction transaction(database_);
        const auto wanted = version(versionId);
        if (!wanted)
            throw ModelError("This version does not exist any more.");
        requireWritable(wanted->noteId);
        if (const NoteInfo note = requireInfo(wanted->noteId); note.isEncrypted && (note.isLeftBehind || !key_))
            throw ModelError("The note is encrypted. Unlock it first."); // or an empty text would come back
        remember(wanted->noteId, true);
        // That is enough: all of it changes together, without a state in between. Other notes keep theirs: a title that
        // comes back changes the links in them.
        const HistoryPause pause(*this, wanted->noteId);
        setTitle(wanted->noteId, wanted->title);
        setContent(wanted->noteId, wanted->content);
        if (wanted->hasDetails)
        {
            for (const auto& tag : tags(wanted->noteId))
                if (!std::ranges::contains(wanted->tags, tag))
                    removeTag(wanted->noteId, tag);
            for (const auto& tag : wanted->tags)
                addTag(wanted->noteId, tag);
            if (properties(wanted->noteId) != wanted->properties)
            {
                database_.run("DELETE FROM note_property WHERE note_id = ?", wanted->noteId); // all of them, for their order
                for (const auto& property : wanted->properties)
                    setProperty(wanted->noteId, property.key, property.value);
            }
        }
        transaction.commit();
    }

    void Store::setExpanded(Id id, bool expanded) { database_.run("UPDATE note SET expanded = ? WHERE id = ?", expanded, id); }

    void Store::setFavorite(Id id, bool favorite)
    {
        if (favorite)
            database_.run("UPDATE note SET favorite_at = coalesce(favorite_at, max(?1, (SELECT coalesce(max(favorite_at), 0) + 1 FROM note))) WHERE id = ?2", nowMillis(), id);
        else
            database_.run("UPDATE note SET favorite_at = NULL WHERE id = ?", id);
    }

    std::vector<NoteInfo> Store::favorites()
    {
        auto rows = database_.query(SELECT_INFO + "WHERE n.favorite_at IS NOT NULL AND n.deleted_at IS NULL ORDER BY n.favorite_at, n.id");
        return infos(rows);
    }

    void Store::moveNote(Id id, Id treeId, std::optional<Id> parentId, int position, bool evenProtected)
    {
        Transaction transaction(database_);
        const NoteInfo moved = requireInfo(id);
        if (moved.deleted)
            throw ModelError("A note in the trash cannot be moved.");
        if (!tree(treeId))
            throw ModelError("The tree does not exist.");
        if (parentId)
        {
            const auto parent = info(*parentId);
            if (!parent || parent->deleted)
                throw ModelError("The parent note does not exist.");
            if (parent->treeId != treeId)
                throw ModelError("A parent note must be in the same tree as its children.");
            if (parent->isProtected && moved.parentId != parentId && !evenProtected)
                throw ModelError("The note '" + parent->title + "' is protected, so no note can be moved below it.");
            for (const auto& above : path(*parentId))
                if (above.id == id)
                    throw ModelError("A note cannot be moved into itself or below itself.");
        }
        auto siblings = siblingIds(treeId, parentId);
        std::erase(siblings, id);
        const int index = position == AT_END ? static_cast<int>(siblings.size()) : std::clamp(position, 0, static_cast<int>(siblings.size()));
        siblings.insert(siblings.begin() + index, id);
        database_.run("UPDATE note SET tree_id = ?, parent_id = ? WHERE id = ?", treeId, parentId, id);
        if (moved.treeId != treeId)
            database_.run(SUBTREE + "UPDATE task SET tree_id = ?2 WHERE note_id IN (SELECT id FROM sub)", id, treeId);
        if (moved.treeId != treeId)
            database_.run("WITH RECURSIVE sub(id) AS (SELECT id FROM note WHERE parent_id = ?1 UNION ALL SELECT n.id FROM note n JOIN sub ON n.parent_id = sub.id) "
                          "UPDATE note SET tree_id = ?2 WHERE id IN (SELECT id FROM sub)",
                          id, treeId);
        if (moved.treeId != treeId)
        {
            const auto all = subtree(id, std::nullopt); // what is in the trash neither has a name nor a link
            const auto names = namesOf(all), linked = linkedFrom(all);
            forgetUnlinked(moved.treeId, linked);
            wantLinked(moved.treeId, names);
            wantLinked(treeId, linked);
            forgetFulfilled(treeId, names);
        }
        renumber(siblings);
        transaction.commit();
    }

    bool Store::moveAmongSiblings(Id id, int by)
    {
        Transaction transaction(database_);
        const NoteInfo moved = requireInfo(id);
        auto siblings = siblingIds(moved.treeId, moved.parentId);
        const auto found = std::ranges::find(siblings, id);
        if (found == siblings.end())
            return false;
        const auto index = found - siblings.begin();
        const auto target = index + by;
        if (target < 0 || target >= static_cast<std::ptrdiff_t>(siblings.size()) || by == 0)
            return false;
        siblings.erase(found);
        siblings.insert(siblings.begin() + target, id);
        renumber(siblings);
        transaction.commit();
        return true;
    }

    bool Store::indentNote(Id id)
    {
        Transaction transaction(database_);
        const NoteInfo moved = requireInfo(id);
        const auto siblings = siblingIds(moved.treeId, moved.parentId);
        const auto found = std::ranges::find(siblings, id);
        if (found == siblings.end() || found == siblings.begin())
            return false;
        const Id parent = *(found - 1);
        moveNote(id, moved.treeId, parent, AT_END);
        setExpanded(parent, true);
        transaction.commit();
        return true;
    }

    bool Store::outdentNote(Id id)
    {
        Transaction transaction(database_);
        const NoteInfo moved = requireInfo(id);
        if (!moved.parentId)
            return false;
        const NoteInfo parent = requireInfo(*moved.parentId);
        const auto level = siblingIds(parent.treeId, parent.parentId);
        const auto found = std::ranges::find(level, parent.id);
        moveNote(id, moved.treeId, parent.parentId, static_cast<int>(found - level.begin()) + 1);
        transaction.commit();
        return true;
    }

    // --- the trash ------------------------------------------------------------------------------------------------

    void Store::trashNote(Id id)
    {
        Transaction transaction(database_);
        auto locked = database_.query(SUBTREE + "SELECT id, title FROM note WHERE id IN (SELECT id FROM sub) AND protected != 0 ORDER BY id != ?1, id", id);
        if (locked.step())
            throw ModelError(locked.integer(0) == id ? "The note '" + locked.text(1) + "' is protected. Take the protection away first."
                                                     : "The note '" + locked.text(1) + "' below it is protected. Take its protection away first.");
        // The stamp tells which notes went into the trash together, so no two calls may share one.
        auto last = database_.query("SELECT coalesce(max(deleted_at), 0) FROM note");
        last.step();
        const std::int64_t stamp = std::max(nowMillis(), last.integer(0) + 1);
        const auto all = subtree(id, std::nullopt); // not those that are in the trash already
        database_.run(SUBTREE + "UPDATE note SET deleted_at = ?2 WHERE id IN (SELECT id FROM sub) AND deleted_at IS NULL", id, stamp);
        const Id tree = requireInfo(id).treeId;
        rereadLinks(namesOf(all));
        forgetUnlinked(tree, linkedFrom(all));
        wantLinked(tree, namesOf(all));
        transaction.commit();
    }

    void Store::restoreNote(Id id)
    {
        Transaction transaction(database_);
        const NoteInfo restored = requireInfo(id);
        if (!restored.deleted)
            return;
        if (restored.parentId)
        {
            const auto parent = info(*restored.parentId);
            if (!parent || parent->deleted)
                database_.run("UPDATE note SET parent_id = NULL, position = (SELECT coalesce(max(position), -1) + 1 FROM note WHERE tree_id = ?1 AND parent_id IS NULL AND deleted_at IS NULL) "
                              "WHERE id = ?2",
                              restored.treeId, id);
        }
        const auto all = subtree(id, restored.deletedAt); // not those that stay in the trash
        database_.run(SUBTREE + "UPDATE note SET deleted_at = NULL WHERE id IN (SELECT id FROM sub) AND deleted_at = ?2", id, restored.deletedAt);
        rereadLinks(namesOf(all));
        wantLinked(restored.treeId, linkedFrom(all));
        forgetFulfilled(restored.treeId, namesOf(all));
        transaction.commit();
    }

    std::vector<NoteInfo> Store::trash()
    {
        auto rows = database_.query(SELECT_INFO + "WHERE n.deleted_at IS NOT NULL AND (n.parent_id IS NULL OR (SELECT p.deleted_at FROM note p WHERE p.id = n.parent_id) IS NOT n.deleted_at) "
                                                  "ORDER BY n.deleted_at DESC, n.id");
        return infos(rows);
    }

    std::vector<std::string> Store::subtreeUuids(Id id)
    {
        std::vector<std::string> uuids;
        auto rows = database_.query(SUBTREE + "SELECT uuid FROM note WHERE id IN (SELECT id FROM sub)", id);
        while (rows.step())
            uuids.push_back(rows.text(0));
        return uuids;
    }

    std::vector<std::string> Store::purgeNote(Id id)
    {
        Transaction transaction(database_);
        if (!requireInfo(id).deleted)
            throw ModelError("Only a note in the trash can be deleted for good.");
        auto locked = database_.query(SUBTREE + "SELECT title FROM note WHERE id IN (SELECT id FROM sub) AND protected != 0", id);
        if (locked.step())
            throw ModelError("The note '" + locked.text(0) + "' is protected. Restore it and take the protection away first.");
        auto uuids = subtreeUuids(id);
        database_.run("DELETE FROM note WHERE id = ?", id);
        database_.run("DELETE FROM tag WHERE id NOT IN (SELECT tag_id FROM note_tag)");
        transaction.commit();
        return uuids;
    }

    std::vector<std::string> Store::emptyTrash()
    {
        Transaction transaction(database_);
        std::vector<std::string> uuids;
        for (const auto& each : trash())
            if (info(each.id)) // else it was below another one and has gone with it
                for (auto& uuid : purgeNote(each.id))
                    uuids.push_back(std::move(uuid));
        transaction.commit();
        return uuids;
    }

    // --- tags -----------------------------------------------------------------------------------------------------

    std::vector<std::string> Store::tags(Id noteId)
    {
        std::vector<std::string> names;
        auto rows = database_.query("SELECT t.name FROM note_tag nt JOIN tag t ON t.id = nt.tag_id WHERE nt.note_id = ? ORDER BY t.key", noteId);
        while (rows.step())
            names.push_back(rows.text(0));
        return names;
    }

    bool Store::addTag(Id noteId, const std::string& name)
    {
        const std::string text = tagName(name);
        if (text.empty())
            return false;
        Transaction transaction(database_);
        requireWritable(noteId);
        const std::string key = foldCase(text);
        auto there = database_.query("SELECT 1 FROM note_tag nt JOIN tag t ON t.id = nt.tag_id WHERE nt.note_id = ? AND t.key = ?", noteId, key);
        if (there.step())
            return false;
        remember(noteId, false);
        database_.run("INSERT OR IGNORE INTO tag(name, key) VALUES (?, ?)", text, key);
        database_.run("INSERT INTO note_tag(note_id, tag_id) VALUES (?, (SELECT id FROM tag WHERE key = ?))", noteId, key);
        transaction.commit();
        return true;
    }

    void Store::removeTag(Id noteId, const std::string& name)
    {
        Transaction transaction(database_);
        requireWritable(noteId);
        const std::string key = foldCase(tagName(name));
        auto there = database_.query("SELECT 1 FROM note_tag nt JOIN tag t ON t.id = nt.tag_id WHERE nt.note_id = ? AND t.key = ?", noteId, key);
        if (!there.step())
            return;
        remember(noteId, false);
        database_.run("DELETE FROM note_tag WHERE note_id = ? AND tag_id = (SELECT id FROM tag WHERE key = ?)", noteId, key);
        database_.run("DELETE FROM tag WHERE id NOT IN (SELECT tag_id FROM note_tag)");
        transaction.commit();
    }

    std::vector<TagCount> Store::allTags(Id treeId)
    {
        std::vector<TagCount> result;
        auto rows = database_.query("SELECT t.name, count(*) FROM tag t JOIN note_tag nt ON nt.tag_id = t.id JOIN note n ON n.id = nt.note_id "
                                    "WHERE n.deleted_at IS NULL AND (?1 = 0 OR n.tree_id = ?1) GROUP BY t.id ORDER BY t.key",
                                    treeId);
        while (rows.step())
            result.push_back({rows.text(0), rows.number(1)});
        return result;
    }

    std::vector<Store::PropertyCount> Store::allProperties(Id treeId)
    {
        std::map<std::string, PropertyCount> found; // names that differ only in capital letters belong together
        auto rows = database_.query("SELECT p.key, p.value, count(*) FROM note_property p JOIN note n ON n.id = p.note_id WHERE n.deleted_at IS NULL AND (?1 = 0 OR n.tree_id = ?1) "
                                    "GROUP BY p.key, p.value ORDER BY count(*) DESC, p.key, p.value",
                                    treeId);
        while (rows.step())
        {
            if (isLook(rows.text(0)))
                continue;
            auto& one = found.try_emplace(foldCase(rows.text(0)), PropertyCount{rows.text(0), 0, {}}).first->second;
            one.notes += rows.number(2);
            if (one.values.size() < 10 && std::ranges::find(one.values, rows.text(1)) == one.values.end())
                one.values.push_back(rows.text(1));
        }
        std::vector<PropertyCount> result;
        for (auto& [key, one] : found)
            result.push_back(std::move(one));
        return result;
    }

    std::vector<NoteInfo> Store::notesWithTag(const std::string& name)
    {
        auto rows = database_.query(SELECT_INFO + "WHERE n.deleted_at IS NULL AND " + HAS_TAG + " ORDER BY skey(n.title), n.id", foldCase(tagName(name)));
        return infos(rows);
    }

    // --- properties -----------------------------------------------------------------------------------------------

    std::vector<Property> Store::properties(Id noteId)
    {
        std::vector<Property> result;
        auto rows = database_.query("SELECT key, value FROM note_property WHERE note_id = ? ORDER BY position, key", noteId);
        while (rows.step())
            result.push_back({rows.text(0), rows.text(1)});
        return result;
    }

    void Store::setProperty(Id noteId, const std::string& key, const std::string& value)
    {
        const std::string name = trim(key);
        if (name.empty())
            throw ModelError("A property needs a key.");
        Transaction transaction(database_);
        requireWritable(noteId);
        auto there = database_.query("SELECT 1 FROM note_property WHERE note_id = ? AND key = ? AND value = ?", noteId, name, value);
        if (there.step())
            return;
        remember(noteId, false);
        database_.run("INSERT INTO note_property(note_id, key, value, position) VALUES (?1, ?2, ?3, (SELECT coalesce(max(position), -1) + 1 FROM note_property WHERE note_id = ?1)) "
                      "ON CONFLICT(note_id, key) DO UPDATE SET value = excluded.value",
                      noteId, name, value);
        transaction.commit();
    }

    bool Store::isLook(const std::string& key) { return foldCase(trim(key)) == "icon" || foldCase(trim(key)) == "color"; }

    void Store::setLook(Id noteId, const std::string& icon, const std::string& color)
    {
        requireWritable(noteId);
        Transaction transaction(database_);
        std::optional<HistoryPause> pause; // both are one change
        for (const auto& [name, value] : {std::pair(std::string("icon"), trim(icon)), std::pair(std::string("color"), trim(color))})
        {
            std::string key = name, present;
            for (const auto& property : properties(noteId))
                if (foldCase(property.key) == name)
                {
                    key = property.key; // as the user has written it
                    present = property.value;
                }
            if (value == present && !(value.empty() && std::ranges::contains(properties(noteId), key, &Property::key)))
                continue;
            if (!pause)
            {
                remember(noteId, false);
                pause.emplace(*this, noteId);
            }
            if (value.empty())
                removeProperty(noteId, key);
            else
                setProperty(noteId, key, value);
        }
        transaction.commit();
    }

    void Store::removeProperty(Id noteId, const std::string& key)
    {
        Transaction transaction(database_);
        requireWritable(noteId);
        auto there = database_.query("SELECT 1 FROM note_property WHERE note_id = ? AND key = ?", noteId, trim(key));
        if (!there.step())
            return;
        remember(noteId, false);
        database_.run("DELETE FROM note_property WHERE note_id = ? AND key = ?", noteId, trim(key));
        transaction.commit();
    }

    bool Store::renameProperty(Id noteId, const std::string& key, const std::string& newKey)
    {
        const std::string name = trim(newKey);
        if (name.empty())
            return false;
        if (name == trim(key))
            return true;
        Transaction transaction(database_);
        requireWritable(noteId);
        auto taken = database_.query("SELECT 1 FROM note_property WHERE note_id = ? AND key = ?", noteId, name);
        if (taken.step())
            return false;
        remember(noteId, false);
        database_.run("UPDATE note_property SET key = ? WHERE note_id = ? AND key = ?", name, noteId, trim(key));
        transaction.commit();
        return true;
    }

    // --- links ----------------------------------------------------------------------------------------------------

    std::vector<NoteInfo> Store::resolveLink(std::string_view target, Id source)
    {
        const std::string text = readLink(target).note;
        if (text.empty()) // a heading of the same note
        {
            const auto same = trim(target).empty() ? std::nullopt : info(source);
            return same && !same->deleted ? std::vector{*same} : std::vector<NoteInfo>{};
        }
        if (isUuid(text))
        {
            auto found = infoByUuid(text);
            return found && !found->deleted ? std::vector{*found} : std::vector<NoteInfo>{};
        }
        std::vector<NoteInfo> result;
        for (const Id id : meantBy(text, called(foldCase(text)), source))
            result.push_back(requireInfo(id));
        std::ranges::stable_sort(result, {}, &NoteInfo::treeId);
        return result;
    }

    LinkReading Store::readLink(std::string_view target)
    {
        auto readings = linkReadings(target);
        for (std::size_t i = 0; i + 1 < readings.size(); ++i)
            if (!called(foldCase(readings[i].note)).empty())
                return readings[i];
        return readings.back();
    }

    std::string Store::targetOf(Id noteId, const std::string& heading, const std::string& name)
    {
        const NoteInfo note = requireInfo(noteId);
        const std::string text = linkableHeading(heading);
        for (const std::string& each : {name.empty() ? note.title : name, note.uuid})
        {
            const std::string target = linkTarget(each, text);
            if (text.empty() || target.size() > MAX_LINK_TARGET || (each != note.uuid && !isLinkableTitle(each)))
                continue;
            const auto found = resolveLink(target);
            if (readLink(target) == LinkReading{each, text} && found.size() == 1 && found.front().id == noteId)
                return target;
        }
        return {};
    }

    std::vector<NoteInfo> Store::backlinks(Id noteId)
    {
        const auto target = info(noteId);
        if (!target)
            return {};
        // By UUID, or by a name that leads to this note, if only to choose it among others.
        const std::string key = foldCase(target->title);
        std::vector<Id> sources;
        auto links = database_.query("SELECT DISTINCT source_id, target, by_uuid FROM link WHERE (by_uuid = 1 AND target_key = ?1) OR (by_uuid = 0 AND (target_key = ?2 OR target_key IN (SELECT key FROM note_alias WHERE note_id = ?3)))", target->uuid, key, noteId);
        std::map<std::string, std::vector<Called>> known; // each name is looked up once
        while (links.step())
        {
            const Id source = links.integer(0);
            const std::string text = links.text(1), name = foldCase(text);
            if (!links.flag(2))
            {
                if (!known.contains(name))
                    known.emplace(name, called(name));
                if (!meantBy(text, known.at(name), source).contains(noteId))
                    continue;
            }
            sources.push_back(source);
        }
        std::ranges::sort(sources);
        sources.erase(std::ranges::unique(sources).begin(), sources.end());
        std::vector<std::pair<std::string, NoteInfo>> found;
        for (const Id source : sources)
            if (auto note = info(source); note && !note->deleted && source != noteId)
                found.emplace_back(searchKey(note->title), std::move(*note));
        std::ranges::stable_sort(found, {}, [](const auto& each) { return each.first; });
        std::vector<NoteInfo> result;
        for (auto& each : found)
            result.push_back(std::move(each.second));
        return result;
    }

    std::vector<NoteInfo> Store::linkedNotes(Id noteId)
    {
        std::vector<std::string> targets;
        {
            auto rows = database_.query("SELECT target FROM link WHERE source_id = ? ORDER BY rowid", noteId);
            while (rows.step())
                targets.push_back(rows.text(0));
        }
        std::set<Id> seen{noteId};
        std::vector<NoteInfo> result;
        for (const auto& target : targets)
            for (auto& note : resolveLink(target, noteId))
                if (seen.insert(note.id).second)
                    result.push_back(std::move(note));
        return result;
    }

    std::vector<std::pair<Id, Id>> Store::noteLinks()
    {
        std::vector<std::pair<Id, Id>> result;
        std::map<std::string, std::vector<Called>> known; // each name is looked up once
        auto rows = database_.query("SELECT DISTINCT l.source_id, l.target, l.by_uuid FROM link l JOIN note n ON n.id = l.source_id WHERE n.deleted_at IS NULL");
        while (rows.step())
        {
            const Id source = rows.integer(0);
            const std::string target = rows.text(1), name = foldCase(target);
            if (!known.contains(name))
            {
                std::vector<Called> notes;
                if (!rows.flag(2))
                    notes = called(name);
                else if (const auto note = infoByUuid(target); note && !note->deleted)
                    notes.push_back({note->id, target, false});
                known.emplace(name, std::move(notes));
            }
            for (const Id id : meantBy(target, known.at(name), source))
                result.emplace_back(source, id);
        }
        return result;
    }

    std::string Store::linkTo(Id noteId, const std::string& label)
    {
        const NoteInfo target = requireInfo(noteId);
        std::string shown = label.empty() ? target.title : label;
        for (char& c : shown)
            if (c == '[' || c == ']' || c == '|' || c == '\n' || c == '\r')
                c = ' ';
        if (const std::string name = targetOfName(target.title); !name.empty() && std::ranges::none_of(notesCalled(foldCase(target.title)), [noteId](Id each) { return each != noteId; }))
        {
            if (!isRawTarget(name))
                return formatWikiLink(name, trim(shown));
            if (label.empty() || label == target.title) // a raw link shows nothing else
                return formatWikiLink(name);
        }
        return formatWikiLink(target.uuid, trim(shown));
    }

    // --- search ---------------------------------------------------------------------------------------------------

    Query Store::queryOf(const std::string& text)
    {
        return parseQuery(text, [this](const std::string& name) { return database_.query("SELECT 1 FROM note_property WHERE fold(key) = ? LIMIT 1", name).step(); }, nowMillis());
    }

    std::vector<NoteInfo> Store::notesMeant(const std::string& name, Id here)
    {
        if (here != 0 && foldCase(name) == "this")
        {
            const auto same = info(here);
            return same ? std::vector{*same} : std::vector<NoteInfo>{};
        }
        return resolveLink(name);
    }

    std::string Store::clause(const Query& query, Id here)
    {
        using Kind = Query::Condition::Kind;
        const auto list = [](const std::vector<Id>& ids) {
            std::string text = "(";
            for (const Id id : ids)
                text += (text.size() == 1 ? "" : ",") + std::to_string(id);
            return text + ")";
        };
        const auto idsOf = [](const std::vector<NoteInfo>& notes) {
            std::vector<Id> ids;
            for (const auto& note : notes)
                ids.push_back(note.id);
            return ids;
        };
        std::string sql;
        for (const auto& each : query.conditions)
        {
            sql += each.negated ? " AND NOT " : " AND ";
            switch (each.kind)
            {
            case Kind::Tag: sql += HAS_TAG; break;
            case Kind::Property:
                sql += "EXISTS (SELECT 1 FROM note_property np WHERE np.note_id = n.id AND fold(np.key) = ? AND ";
                sql += !each.comparison.empty() ? "vcmp(np.value, ?) " + each.comparison + " 0)" : std::string("skey(trim(np.value)) ") + (each.prefix ? "LIKE ? ESCAPE '\\')" : "= ?)");
                break;
            case Kind::Changed: sql += "(n.updated_at >= ? AND n.updated_at < ?)"; break;
            case Kind::Created: sql += "(n.created_at >= ? AND n.created_at < ?)"; break;
            case Kind::Tree:
                if (const auto note = here != 0 && each.value == "this" ? info(here) : std::nullopt)
                    sql += "(n.tree_id = " + std::to_string(note->treeId) + " OR ? IS NULL)"; // its value is bound all the same
                else
                    sql += "EXISTS (SELECT 1 FROM tree tr WHERE tr.id = n.tree_id AND skey(tr.name) LIKE ? ESCAPE '\\')";
                break;
            case Kind::Source:
                sql += "EXISTS (SELECT 1 FROM note_source ns JOIN source so ON so.id = ns.source_id WHERE ns.note_id = n.id AND skey(so.title || ' ' || so.author) LIKE ? ESCAPE '\\')";
                break;
            case Kind::Title: sql += "(skey(n.title) LIKE ? ESCAPE '\\')"; break;
            case Kind::Alias: sql += "EXISTS (SELECT 1 FROM note_alias na WHERE na.note_id = n.id AND skey(na.name) LIKE ? ESCAPE '\\')"; break;
            case Kind::Parent: sql += "(n.parent_id IS NOT NULL AND n.parent_id IN " + list(idsOf(notesMeant(each.value, here))) + ")"; break;
            case Kind::Below:
                sql += "(n.id IN (WITH RECURSIVE down(id) AS (SELECT id FROM note WHERE parent_id IN " + list(idsOf(notesMeant(each.value, here))) +
                       " UNION SELECT c.id FROM note c JOIN down ON c.parent_id = down.id) SELECT id FROM down))";
                break;
            case Kind::LinksTo:
            case Kind::LinkedFrom:
            {
                std::vector<Id> ids;
                for (const auto& note : notesMeant(each.value, here))
                    for (const Id id : idsOf(each.kind == Kind::LinksTo ? backlinks(note.id) : linkedNotes(note.id)))
                        ids.push_back(id);
                sql += "(n.id IN " + list(ids) + ")";
                break;
            }
            case Kind::Has:
                if (each.value == "links" || each.value == "backlinks")
                {
                    std::set<Id> ids;
                    for (const auto& [from, to] : noteLinks())
                        if (from != to)
                            ids.insert(each.value == "links" ? from : to);
                    sql += "(n.id IN " + list({ids.begin(), ids.end()}) + ")";
                }
                else if (each.value == "parent")
                    sql += "(n.parent_id IS NOT NULL)";
                else if (each.value == "children")
                    sql += "EXISTS (SELECT 1 FROM note c WHERE c.parent_id = n.id AND c.deleted_at IS NULL)";
                else
                {
                    static const std::map<std::string, std::string> TABLES{{"tags", "note_tag"}, {"aliases", "note_alias"}, {"properties", "note_property"}, {"sources", "note_source"},
                                                                           {"attachments", "attachment"}, {"tasks", "task"}, {"reminders", "reminder"}};
                    sql += "EXISTS (SELECT 1 FROM " + TABLES.at(each.value) + " h WHERE h.note_id = n.id" + (each.value == "tasks" ? " AND h.done_at = 0" : "") + ")";
                }
                break;
            case Kind::Favorite: sql += "(n.favorite_at IS NOT NULL)"; break;
            case Kind::Protected: sql += "(n.protected != 0)"; break;
            case Kind::Encrypted: sql += "(n.secret IS NOT NULL)"; break;
            }
        }
        return sql;
    }

    std::vector<std::string> Store::problemsOf(const std::string& text, Id here)
    {
        using Kind = Query::Condition::Kind;
        std::vector<std::string> result;
        for (const auto& part : alternatives(text))
        {
            const Query query = queryOf(part);
            for (const auto& word : query.unknown)
                result.push_back("'" + word + "' is no condition, as no note has a property of this name; it is searched for as a word.");
            for (const auto& each : query.conditions)
                if (each.kind == Kind::Parent || each.kind == Kind::Below || each.kind == Kind::LinksTo || each.kind == Kind::LinkedFrom)
                    if (notesMeant(each.value, here).empty())
                        result.push_back("No note is called '" + each.value + "'.");
        }
        return result;
    }

    std::vector<SearchHit> Store::search(const std::string& text, int limit, Id treeId, Id here)
    {
        if (const auto parts = alternatives(text); parts.size() > 1)
        {
            std::vector<SearchHit> all;
            std::set<Id> known;
            for (const auto& part : parts)
                for (auto& hit : search(part, limit, treeId, here))
                    if (static_cast<int>(all.size()) < limit && known.insert(hit.note.id).second)
                        all.push_back(std::move(hit));
            return all;
        }
        const Query query = queryOf(text);
        std::vector<SearchHit> hits;
        if (query.empty())
            return hits;
        const std::string conditions = clause(query, here) + (treeId == 0 ? std::string() : " AND n.tree_id = " + std::to_string(treeId));
        // The title or one of the other names of a note, for one term that is bound twice.
        const std::string NAMED = "(skey(n.title) LIKE ? ESCAPE '\\' OR EXISTS (SELECT 1 FROM note_alias a WHERE a.note_id = n.id AND skey(a.name) LIKE ? ESCAPE '\\'))";
        std::set<Id> listed;
        const auto seen = [&listed](Id id) { return !listed.insert(id).second; };

        // Who asks for an alias means its note, however often the words stand elsewhere.
        if (!query.terms.empty())
        {
            auto rows = database_.prepare(SELECT_INFO + "WHERE n.deleted_at IS NULL AND EXISTS (SELECT 1 FROM note_alias a WHERE a.note_id = n.id AND skey(a.name) = ?)" + conditions + " ORDER BY n.id LIMIT ?");
            int index = 0;
            rows.bind(++index, searchKey(trim(text)));
            bind(rows, index, query);
            rows.bind(++index, limit);
            while (rows.step())
                if (NoteInfo found = readInfo(rows); !seen(found.id))
                    hits.push_back({std::move(found), {}});
        }

        if (const std::string expression = ftsExpression(query); !expression.empty())
        {
            try
            {
                auto rows = database_.prepare("SELECT " + COLUMNS + ", snippet(note_fts, 1, char(1), char(2), '…', 14) FROM note_fts JOIN note n ON n.id = note_fts.rowid "
                                              "WHERE note_fts MATCH ? AND n.deleted_at IS NULL" + conditions + " ORDER BY skey(n.title) = ? DESC, bm25(note_fts, 8.0, 1.0), n.id LIMIT ?");
                int index = 0;
                rows.bind(++index, expression);
                bind(rows, index, query);
                rows.bind(++index, searchKey(trim(text))); // the note that is called exactly so comes first
                rows.bind(++index, limit);
                while (rows.step() && static_cast<int>(hits.size()) < limit)
                    if (NoteInfo found = readInfo(rows); !seen(found.id))
                        hits.push_back({std::move(found), rows.text(COLUMN_COUNT)});
            }
            catch (const SqlError&)
            {
                // An expression that FTS5 cannot read finds nothing; the titles below are still searched.
            }
        }

        if (static_cast<int>(hits.size()) >= limit)
            return hits;

        // Titles that contain the terms anywhere, also inside of a word, which the index of words does not find.
        std::string sql = SELECT_INFO + "WHERE n.deleted_at IS NULL";
        for (std::size_t i = 0; i < query.terms.size(); ++i)
            sql += " AND " + NAMED;
        sql += conditions + (query.terms.empty() && query.asksForTime() ? " ORDER BY n.updated_at DESC, n.id LIMIT ?" : " ORDER BY skey(n.title), n.id LIMIT ?");
        auto rows = database_.prepare(sql);
        int index = 0;
        for (const auto& term : query.terms)
            for (int i = 0; i < 2; ++i)
                rows.bind(++index, containsPattern(searchKey(term.text)));
        bind(rows, index, query);
        rows.bind(++index, limit);
        while (rows.step() && static_cast<int>(hits.size()) < limit)
            if (NoteInfo found = readInfo(rows); !seen(found.id))
                hits.push_back({std::move(found), {}});
        return hits;
    }

    std::vector<NoteInfo> Store::quickFind(const std::string& text, int limit, Id treeId)
    {
        std::vector<std::string> words;
        for (const auto& word : split(searchKey(text), ' '))
            if (!trim(word).empty())
                words.push_back(trim(word));
        const auto all = [&](const std::string& name) {
            std::string condition;
            for (std::size_t i = 0; i < words.size(); ++i)
                condition += (i == 0 ? "" : " AND ") + ("skey(" + name + ") LIKE ?" + std::to_string(i + 1) + " ESCAPE '\\'");
            return condition;
        };
        const auto number = [&words](std::size_t behind) { return "?" + std::to_string(words.size() + behind); };
        std::string sql = SELECT_INFO + "WHERE n.deleted_at IS NULL AND (" + number(1) + " = 0 OR n.tree_id = " + number(1) + ")";
        if (words.empty())
            sql += " ORDER BY n.updated_at DESC, n.id LIMIT " + number(2);
        else
            // First the names that start with the text.
            sql += " AND ((" + all("n.title") + ") OR EXISTS (SELECT 1 FROM note_alias a WHERE a.note_id = n.id AND " + all("a.name") + ")) ORDER BY (skey(n.title) LIKE " + number(3) +
                   " ESCAPE '\\' OR EXISTS (SELECT 1 FROM note_alias a WHERE a.note_id = n.id AND skey(a.name) LIKE " + number(3) + " ESCAPE '\\')) DESC, length(n.title), n.updated_at DESC, n.id LIMIT " + number(2);
        auto rows = database_.prepare(sql);
        int index = 0;
        for (const auto& word : words)
            rows.bind(++index, containsPattern(word));
        rows.bind(++index, treeId);
        rows.bind(++index, limit);
        if (!words.empty())
            rows.bind(++index, containsPattern(words.front()).substr(1)); // without the leading %
        auto found = infos(rows);
        const auto fits = [&words](const std::string& name) { return std::ranges::all_of(words, [key = searchKey(name)](const std::string& word) { return key.find(word) != std::string::npos; }); };
        for (auto& note : found)
            if (!fits(note.title))
                for (const auto& alias : aliases(note.id))
                    if (note.alias.empty() && fits(alias))
                        note.alias = alias;
        return found;
    }

    // --- encrypted notes ------------------------------------------------------------------------------------------

    std::string Store::readable(const std::string& uuid, const std::string& content, const std::string& secret, bool isEncrypted) const
    {
        return !isEncrypted ? content : key_ && !secret.starts_with(OLD_MARK) ? secrets::open(*key_, uuid, secret) : std::string();
    }

    void Store::choosePassword(const std::string& password)
    {
        if (hasPassword())
            throw ModelError("The vault has a password already.");
        const auto key = secrets::Key::random();
        setSetting(SECRET_KEY, secrets::lockKey(key, password));
        key_ = key;
    }

    bool Store::unlock(const std::string& password)
    {
        const std::string box = setting(SECRET_KEY);
        if (box.empty())
            throw ModelError("The vault has no password.");
        const auto key = secrets::unlockKey(box, password);
        if (!key)
            return false;
        key_ = key;
        return true;
    }

    bool Store::changePassword(const std::string& before, const std::string& password)
    {
        const std::string box = setting(SECRET_KEY);
        if (box.empty())
            throw ModelError("The vault has no password.");
        const auto key = secrets::unlockKey(box, before);
        if (key)
            setSetting(SECRET_KEY, secrets::lockKey(*key, password));
        return key.has_value();
    }

    int Store::replacePassword(const std::string& password)
    {
        const std::string box = setting(SECRET_KEY);
        if (box.empty())
            throw ModelError("The vault has no password.");
        if (key_)
        {
            setSetting(SECRET_KEY, secrets::lockKey(*key_, password));
            return 0;
        }
        const auto key = secrets::Key::random();
        const std::string newBox = secrets::lockKey(key, password); // takes a while, so before the transaction
        Transaction transaction(database_);
        int number = 1;
        while (!setting(OLD_KEY + std::to_string(number)).empty())
            ++number;
        // The key is not there, so the sealed texts are only marked.
        const std::string mark = std::string(OLD_MARK) + std::to_string(number) + ":";
        database_.run("UPDATE note SET secret = ?1 || secret WHERE secret IS NOT NULL AND secret NOT LIKE 'old:%'", mark);
        const int count = database_.changes();
        database_.run("UPDATE note_version SET secret = ?1 || secret WHERE secret IS NOT NULL AND secret NOT LIKE 'old:%'", mark);
        if (count > 0)
            setSetting(OLD_KEY + std::to_string(number), box);
        setSetting(SECRET_KEY, newBox);
        transaction.commit();
        key_ = key;
        return count;
    }

    int Store::recover(const std::string& forgotten)
    {
        if (!key_)
            throw ModelError("Unlock the encrypted notes first.");
        std::vector<std::pair<std::string, std::string>> boxes;
        auto rows = database_.query("SELECT key, value FROM setting WHERE key LIKE ? ORDER BY key", std::string(OLD_KEY) + "%");
        while (rows.step())
            boxes.emplace_back(rows.text(0), rows.text(1));
        int count = 0;
        for (const auto& [name, box] : boxes)
        {
            const auto old = secrets::unlockKey(box, forgotten);
            if (!old)
                continue;
            const std::string mark = std::string(OLD_MARK) + name.substr(std::string_view(OLD_KEY).size()) + ":";
            Transaction transaction(database_);
            const auto sealAnew = [&](const std::string& select, const std::string& update) {
                std::vector<std::tuple<Id, std::string, std::string>> found;
                auto texts = database_.query(select, mark + "%");
                while (texts.step())
                    found.emplace_back(texts.integer(0), texts.text(1), texts.text(2));
                for (const auto& [id, uuid, sealed] : found)
                {
                    std::string text = secrets::open(*old, uuid, sealed.substr(mark.size()));
                    database_.run(update, secrets::seal(*key_, uuid, text), id);
                    secrets::wipe(text);
                }
                return static_cast<int>(found.size());
            };
            const int notes = sealAnew("SELECT id, uuid, secret FROM note WHERE secret LIKE ?", "UPDATE note SET secret = ? WHERE id = ?");
            (void)sealAnew("SELECT v.id, n.uuid, v.secret FROM note_version v JOIN note n ON n.id = v.note_id WHERE v.secret LIKE ?", "UPDATE note_version SET secret = ? WHERE id = ?");
            database_.run("DELETE FROM setting WHERE key = ?", name);
            transaction.commit();
            count += notes;
        }
        return count;
    }

    void Store::encrypt(const std::vector<Id>& notes) { setEncrypted(notes, true); }
    void Store::decrypt(const std::vector<Id>& notes) { setEncrypted(notes, false); }

    void Store::setEncrypted(const std::vector<Id>& notes, bool encrypted)
    {
        if (!key_)
            throw ModelError(hasPassword() ? "Unlock the encrypted notes first." : "Choose a password first.");
        if (encrypted)
            database_.execute("PRAGMA secure_delete = ON");
        {
            Transaction transaction(database_);
            for (const Id id : notes)
            {
                requireWritable(id);
                const NoteInfo note = requireInfo(id);
                if (note.isEncrypted == encrypted)
                    continue;
                if (note.isLeftBehind)
                    throw ModelError("The note '" + note.title + "' is encrypted with an earlier password.");
                const auto form = [&](const std::string& text) { return encrypted ? secrets::seal(*key_, note.uuid, text) : text; };
                const std::string text = this->note(id)->content;
                std::vector<Version> kept = versions(id);
                const char* const assignment = encrypted ? "content = '', secret = ?" : "secret = NULL, content = ?";
                // Not a change of the text, so its time stays.
                database_.run(std::string("UPDATE note SET ") + assignment + " WHERE id = ?", form(text), id);
                for (auto& version : kept)
                {
                    database_.run(std::string("UPDATE note_version SET ") + assignment + " WHERE id = ?", form(version.content), version.id);
                    secrets::wipe(version.content);
                }
                indexLinks(id, encrypted ? std::string() : text);
            }
            transaction.commit();
        }
        if (!encrypted)
            return;
        // What was readable is still in the full-text index, in the journal and in pages that are not used any more.
        database_.execute("INSERT INTO note_fts(note_fts) VALUES ('rebuild'); INSERT INTO note_fts(note_fts) VALUES ('optimize');");
        database_.execute("VACUUM; PRAGMA wal_checkpoint(TRUNCATE); PRAGMA secure_delete = OFF;");
    }

    void Store::encryptNew(Id id)
    {
        if (!key_)
            throw ModelError("Unlock the encrypted notes first.");
        requireWritable(id);
        const auto note = this->note(id);
        if (!note || !note->content.empty() || !versions(id).empty())
            throw ModelError("Only a note without a text can be made an encrypted one at once.");
        database_.run("UPDATE note SET secret = ? WHERE id = ?", secrets::seal(*key_, note->uuid, ""), id);
    }

    Id Store::freshNumber(const std::string& table)
    {
        // Version 0.5.0 makes rows without keeping their numbers, so the rows that are there count, too.
        auto last = database_.query("SELECT max(ifnull((SELECT max(id) FROM " + table + "), 0), ifnull((SELECT CAST(value AS INTEGER) FROM setting WHERE key = ?), 0))", LAST_NUMBER);
        last.step();
        return std::max(last.integer(0) + 1, static_cast<Id>(nowMillis()));
    }

    void Store::keepNumber(Id number) { setSetting(LAST_NUMBER, std::to_string(number)); }

    std::vector<SavedSearch> Store::savedSearches()
    {
        std::vector<SavedSearch> result;
        auto rows = database_.query("SELECT id, name, query FROM saved_search ORDER BY id");
        while (rows.step())
            result.push_back({rows.integer(0), rows.text(1), rows.text(2)});
        return result;
    }

    void Store::saveSearch(const std::string& name, const std::string& query)
    {
        if (trim(name).empty() || trim(query).empty())
            throw ModelError("A saved search needs a name and something to search for.");
        Transaction transaction(database_);
        const Id number = freshNumber("saved_search");
        database_.run("INSERT INTO saved_search(id, name, query) VALUES (?, ?, ?) ON CONFLICT(name) DO UPDATE SET query = excluded.query", number, trim(name), trim(query));
        keepNumber(number);
        transaction.commit();
    }

    void Store::removeSavedSearch(Id id) { database_.run("DELETE FROM saved_search WHERE id = ?", id); }

    // --- attachments ----------------------------------------------------------------------------------------------

    std::vector<Attachment> Store::allAttachments()
    {
        std::vector<Attachment> result;
        auto rows = database_.query(std::string(SELECT_ATTACHMENT) + "ORDER BY note_id, id");
        while (rows.step())
            result.push_back(readAttachment(rows));
        return result;
    }

    bool Store::isSearchSound()
    {
        try
        {
            database_.run("INSERT INTO note_fts(note_fts, rank) VALUES ('integrity-check', 1)"); // 1: also against the notes
            return true;
        }
        catch (const SqlError&)
        {
            return false;
        }
    }

    void Store::rebuildSearch() { database_.run("INSERT INTO note_fts(note_fts) VALUES ('rebuild')"); }

    std::vector<Attachment> Store::attachments(Id noteId)
    {
        std::vector<Attachment> result;
        auto rows = database_.query(std::string(SELECT_ATTACHMENT) + "WHERE note_id = ? ORDER BY skey(file_name), id", noteId);
        while (rows.step())
            result.push_back(readAttachment(rows));
        return result;
    }

    std::optional<Attachment> Store::attachment(Id id)
    {
        auto row = database_.query(std::string(SELECT_ATTACHMENT) + "WHERE id = ?", id);
        return row.step() ? std::optional(readAttachment(row)) : std::nullopt;
    }

    std::optional<Attachment> Store::attachmentByUuid(const std::string& uuid)
    {
        auto row = database_.query(std::string(SELECT_ATTACHMENT) + "WHERE uuid = ?", uuid);
        return row.step() ? std::optional(readAttachment(row)) : std::nullopt;
    }

    std::optional<Attachment> Store::attachmentByName(Id noteId, const std::string& fileName)
    {
        auto row = database_.query(std::string(SELECT_ATTACHMENT) + "WHERE note_id = ? AND file_name = ?", noteId, fileName);
        return row.step() ? std::optional(readAttachment(row)) : std::nullopt;
    }

    std::optional<Attachment> Store::attachmentMeant(Id noteId, const std::string& target)
    {
        if (auto found = attachmentByName(noteId, target))
            return found;
        if (const std::string name = percentDecoded(target); name != target)
            if (auto found = attachmentByName(noteId, name))
                return found;
        if (const auto other = readFileOfNote(target))
            if (const auto note = infoByUuid(other->first); note && note->id != noteId)
                return attachmentMeant(note->id, other->second);
        return std::nullopt;
    }

    bool Store::meansFile(Id noteId, const std::string& target) { return attachmentMeant(noteId, target) || (looksLikeFile(target) && resolveLink(target, noteId).empty()); }

    std::vector<WikiLink> Store::linksIn(Id noteId, const std::string& content)
    {
        auto links = scanWikiLinks(content);
        std::erase_if(links, [&](const WikiLink& link) { return link.embed && meansFile(noteId, link.target); });
        return links;
    }

    Attachment Store::addAttachment(Id noteId, const std::string& fileName, std::int64_t size)
    {
        requireWritable(noteId);
        Transaction transaction(database_);
        database_.run("INSERT INTO attachment(uuid, note_id, file_name, size, created_at) VALUES (?, ?, ?, ?, ?)", newUuid(), noteId, fileName, size, nowMillis());
        const Id id = database_.lastInsertId();
        rereadEmbedding(noteId);
        transaction.commit();
        return *attachment(id);
    }

    void Store::removeAttachment(Id id)
    {
        const auto found = attachment(id);
        if (!found)
            return;
        requireWritable(found->noteId);
        Transaction transaction(database_);
        database_.run("DELETE FROM attachment WHERE id = ?", id);
        rereadEmbedding(found->noteId);
        transaction.commit();
    }

    // --- settings -------------------------------------------------------------------------------------------------

    std::string Store::setting(const std::string& key, const std::string& fallback)
    {
        auto row = database_.query("SELECT value FROM setting WHERE key = ?", key);
        return row.step() ? row.text(0) : fallback;
    }

    void Store::setSetting(const std::string& key, const std::string& value)
    {
        database_.run("INSERT INTO setting(key, value) VALUES (?, ?) ON CONFLICT(key) DO UPDATE SET value = excluded.value WHERE value != excluded.value", key, value);
    }

    int Store::noteCount()
    {
        auto row = database_.query("SELECT count(*) FROM note WHERE deleted_at IS NULL");
        row.step();
        return row.number(0);
    }
}
