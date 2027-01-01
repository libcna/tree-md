#include "treemd/core/Sources.hpp"

#include <algorithm>
#include <iterator>

#include "treemd/core/utils/Utils.hpp"

namespace treemd::core
{
    using namespace treemd::core::utils;
    namespace
    {
        const std::string SOURCE_COLUMNS = "s.id, s.uuid, s.title, s.kind, s.author, s.year, s.url, s.description, s.created_at, s.updated_at, "
                                           "(SELECT count(DISTINCT c.note_id) FROM note_source c JOIN note cn ON cn.id = c.note_id WHERE c.source_id = s.id AND cn.deleted_at IS NULL)";
        constexpr int SOURCE_COUNT = 11;
        const std::string SELECT_CITATION = "SELECT " + SOURCE_COLUMNS + ", ns.id, ns.uuid, ns.note_id, ns.page, ns.chapter, ns.remark FROM note_source ns JOIN source s ON s.id = ns.source_id JOIN note n ON n.id = ns.note_id ";

        Source readSource(const Statement& row)
        {
            Source source;
            source.id = row.integer(0);
            source.uuid = row.text(1);
            source.title = row.text(2);
            source.kind = row.text(3);
            source.author = row.text(4);
            source.year = row.text(5);
            source.url = row.text(6);
            source.description = row.text(7);
            source.createdAt = row.integer(8);
            source.updatedAt = row.integer(9);
            source.notes = row.number(10);
            return source;
        }
        std::optional<Source> firstSource(Statement row) { return row.step() ? std::optional(readSource(row)) : std::nullopt; }

        bool isWebAddress(const std::string& url)
        {
            const std::string lower = foldCase(url);
            return (startsWith(lower, "https://") || startsWith(lower, "http://")) && url.size() > lower.find("//") + 2 && url.find_first_of(" \t\r\n<>\"") == std::string::npos;
        }
    }

    std::string Source::text() const { return (author.empty() ? "" : author + ": ") + title + (year.empty() ? "" : " (" + year + ")"); }

    std::string Citation::place() const
    {
        std::string text = page.empty() ? std::string() : "p. " + page;
        if (!chapter.empty())
            text += (text.empty() ? "" : ", ") + ("chapter " + chapter);
        return text;
    }

    std::string Citation::text() const { return source.text() + (place().empty() ? "" : ", " + place()); }

    Id Sources::save(const Source& source)
    {
        const std::string title = trim(source.title), url = trim(source.url);
        if (title.empty())
            throw ModelError("A source needs a title.");
        if (std::ranges::find(Source::KINDS, source.kind) == std::end(Source::KINDS))
            throw ModelError("There is no kind of source '" + source.kind + "'.");
        if (!url.empty() && !isWebAddress(url))
            throw ModelError("The address of a source begins with https:// or http:// and has no blanks.");
        Transaction transaction(store_.database());
        Id id = source.id;
        if (id == 0)
        {
            store_.database().run("INSERT INTO source(uuid, title, kind, author, year, url, description, created_at, updated_at) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)", newUuid(), title, source.kind,
                                  trim(source.author), trim(source.year), url, trim(source.description), nowMillis(), nowMillis());
            id = store_.database().lastInsertId();
        }
        else
        {
            if (!this->source(id))
                throw ModelError("The source does not exist.");
            store_.database().run("UPDATE source SET title = ?, kind = ?, author = ?, year = ?, url = ?, description = ?, updated_at = ? WHERE id = ?", title, source.kind, trim(source.author), trim(source.year), url,
                                  trim(source.description), nowMillis(), id);
        }
        transaction.commit();
        return id;
    }

    void Sources::remove(Id id)
    {
        Transaction transaction(store_.database());
        auto row = store_.database().query("SELECT count(DISTINCT ns.note_id), count(DISTINCT CASE WHEN n.deleted_at IS NOT NULL THEN n.id END) FROM note_source ns JOIN note n ON n.id = ns.note_id WHERE ns.source_id = ?", id);
        row.step();
        if (const int notes = row.number(0), inTrash = row.number(1); notes > 0)
            throw ModelError((notes == 1 ? std::string("A note still refers") : std::to_string(notes) + " notes still refer") + " to this source" +
                             (inTrash == 0 ? "" : inTrash == notes ? ", in the trash" : ", " + std::to_string(inTrash) + " of them in the trash") + ". Take it away from them first.");
        store_.database().run("DELETE FROM source WHERE id = ?", id);
        transaction.commit();
    }

    std::optional<Source> Sources::source(Id id) { return firstSource(store_.database().query("SELECT " + SOURCE_COLUMNS + " FROM source s WHERE s.id = ?", id)); }
    std::optional<Source> Sources::sourceByUuid(const std::string& uuid) { return firstSource(store_.database().query("SELECT " + SOURCE_COLUMNS + " FROM source s WHERE s.uuid = ?", foldCase(uuid))); }

    std::vector<Source> Sources::all(const std::string& text)
    {
        std::vector<std::string> words;
        for (const auto& word : split(searchKey(text), ' '))
            if (!trim(word).empty())
                words.push_back(trim(word));
        std::vector<Source> result;
        auto rows = store_.database().query("SELECT " + SOURCE_COLUMNS + " FROM source s ORDER BY skey(s.title), s.year, s.id");
        while (rows.step())
        {
            Source source = readSource(rows);
            const std::string key = searchKey(source.title + "\n" + source.author + "\n" + source.year + "\n" + source.kind + "\n" + source.url + "\n" + source.description);
            if (std::ranges::all_of(words, [&key](const std::string& word) { return key.find(word) != std::string::npos; }))
                result.push_back(std::move(source));
        }
        return result;
    }

    std::vector<Citation> Sources::read(Statement rows) const
    {
        std::vector<Citation> result;
        while (rows.step())
        {
            Citation citation;
            citation.source = readSource(rows);
            citation.id = rows.integer(SOURCE_COUNT);
            citation.uuid = rows.text(SOURCE_COUNT + 1);
            citation.noteId = rows.integer(SOURCE_COUNT + 2);
            citation.page = rows.text(SOURCE_COUNT + 3);
            citation.chapter = rows.text(SOURCE_COUNT + 4);
            citation.remark = rows.text(SOURCE_COUNT + 5);
            result.push_back(std::move(citation));
        }
        return result;
    }

    Id Sources::cite(const Citation& citation)
    {
        Transaction transaction(store_.database());
        const auto before = citation.id == 0 ? std::nullopt : this->citation(citation.id);
        if (citation.id != 0 && !before)
            throw ModelError("The note does not refer to this source any more.");
        const Id noteId = before ? before->noteId : citation.noteId;
        store_.requireWritable(noteId);
        if (!source(citation.source.id))
            throw ModelError("The source does not exist.");
        const std::string page = trim(citation.page), chapter = trim(citation.chapter), remark = trim(citation.remark);
        auto same = store_.database().query("SELECT 1 FROM note_source WHERE note_id = ? AND source_id = ? AND page = ? AND chapter = ? AND id != ?", noteId, citation.source.id, page, chapter, citation.id);
        if (same.step())
            throw ModelError("The note refers to this place of the source already.");
        Id id = citation.id;
        if (id == 0)
        {
            store_.database().run("INSERT INTO note_source(uuid, note_id, source_id, page, chapter, remark, created_at) VALUES (?, ?, ?, ?, ?, ?, ?)", newUuid(), noteId, citation.source.id, page, chapter, remark, nowMillis());
            id = store_.database().lastInsertId();
        }
        else
            store_.database().run("UPDATE note_source SET source_id = ?, page = ?, chapter = ?, remark = ? WHERE id = ?", citation.source.id, page, chapter, remark, id);
        transaction.commit();
        return id;
    }

    void Sources::removeCitation(Id id)
    {
        Transaction transaction(store_.database());
        if (const auto present = citation(id))
        {
            store_.requireWritable(present->noteId);
            store_.database().run("DELETE FROM note_source WHERE id = ?", id);
        }
        transaction.commit();
    }

    std::optional<Citation> Sources::citation(Id id)
    {
        auto found = read(store_.database().query(SELECT_CITATION + "WHERE ns.id = ?", id));
        return found.empty() ? std::nullopt : std::optional(std::move(found.front()));
    }
    std::optional<Citation> Sources::citationByUuid(const std::string& uuid)
    {
        auto found = read(store_.database().query(SELECT_CITATION + "WHERE ns.uuid = ?", foldCase(uuid)));
        return found.empty() ? std::nullopt : std::optional(std::move(found.front()));
    }

    std::vector<Citation> Sources::of(Id noteId) { return read(store_.database().query(SELECT_CITATION + "WHERE ns.note_id = ? ORDER BY ns.id", noteId)); }
    std::vector<Citation> Sources::to(Id sourceId) { return read(store_.database().query(SELECT_CITATION + "WHERE ns.source_id = ? AND n.deleted_at IS NULL ORDER BY skey(n.title), n.id, ns.id", sourceId)); }
}
