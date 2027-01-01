#include "treemd/core/NoteTable.hpp"

#include <algorithm>
#include <limits>
#include <map>
#include <set>

#include "treemd/core/Query.hpp"
#include "treemd/core/Sources.hpp"
#include "treemd/core/utils/Utils.hpp"

namespace treemd::core::notetable
{
    using namespace treemd::core::utils;
    namespace
    {
        using Kind = Field::Kind;

        struct Known
        {
            const char* name;
            Kind kind;
            const char* heading;
        };
        constexpr Known FIELDS[] = {{"title", Kind::Title, "Title"}, {"tags", Kind::Tags, "Tags"}, {"aliases", Kind::Aliases, "Aliases"}, {"path", Kind::Path, "Path"}, {"parent", Kind::Parent, "Parent"},
                                    {"tree", Kind::Tree, "Tree"}, {"children", Kind::Children, "Children"}, {"links", Kind::Links, "Links"}, {"linked-from", Kind::LinkedFrom, "Linked from"},
                                    {"sources", Kind::Sources, "Sources"}, {"attachments", Kind::Attachments, "Attachments"}, {"created", Kind::Created, "Created"}, {"changed", Kind::Changed, "Changed"}};
        /// More names than these in one cell are only counted.
        constexpr std::size_t MOST_NAMES = 12;
        /// Lines with "OR" are multiplied by each other.
        constexpr std::size_t MOST_WAYS = 64;

        /// Any name that is not one of ours is that of a property.
        Field fieldOf(const std::string& name)
        {
            const std::string key = foldCase(name);
            for (const auto& each : FIELDS)
                if (key == each.name)
                    return {each.kind, {}};
            return {Kind::Property, startsWith(key, "property.") ? name.substr(9) : name};
        }
        std::string headingOf(const Field& field)
        {
            for (const auto& each : FIELDS)
                if (field.kind == each.kind)
                    return each.heading;
            return field.property;
        }

        md::Span words(std::string text)
        {
            md::Span span;
            span.text = std::move(text);
            return span;
        }
        md::Span around(md::SpanKind kind, std::string text, std::string target = {})
        {
            md::Span span;
            span.kind = kind;
            span.target = std::move(target);
            span.children.push_back(words(std::move(text)));
            return span;
        }
        md::Span linkTo(const NoteInfo& note) { return around(md::SpanKind::WikiLink, note.title, note.uuid); }
        md::Block block(md::BlockKind kind, std::vector<md::Span> spans = {}, bool header = false)
        {
            md::Block result;
            result.kind = kind;
            result.spans = std::move(spans);
            result.header = header;
            return result;
        }
        md::Block paragraph(const std::string& text) { return block(md::BlockKind::Paragraph, {around(md::SpanKind::Emphasis, text)}); }
        bool isAddress(const std::string& text)
        {
            const std::string lower = foldCase(text);
            return (startsWith(lower, "http://") || startsWith(lower, "https://")) && text.find_first_of(" \t\n") == std::string::npos;
        }
        md::Span wordsOrAddress(const std::string& text, const std::string& address)
        {
            return isAddress(address) ? around(md::SpanKind::Link, text, address) : words(text);
        }

        class Maker
        {
        public:
            Maker(Store& store, const std::function<bool(Id)>& shown) : store_(store), shown_(shown) {}

            bool isShown(Id id) const { return !shown_ || shown_(id); }

            /// What the notes are ordered by. A field with several names counts them.
            std::string orderKey(const NoteInfo& note, const Field& field)
            {
                switch (field.kind)
                {
                case Kind::Title: return note.title;
                case Kind::Tags: return join(store_.tags(note.id), ", ");
                case Kind::Aliases: return join(store_.aliases(note.id), ", ");
                case Kind::Path: return pathOf(note);
                case Kind::Tree: return treeOf(note);
                case Kind::Sources: return std::to_string(Sources(store_).of(note.id).size());
                case Kind::Attachments: return std::to_string(store_.attachments(note.id).size());
                case Kind::Created: return std::to_string(note.createdAt);
                case Kind::Changed: return std::to_string(note.updatedAt);
                case Kind::Property: return propertyOf(note, field.property);
                case Kind::Parent:
                {
                    const auto above = notes(note, field);
                    return above.empty() ? std::string() : above.front().title;
                }
                default: return std::to_string(notes(note, field).size());
                }
            }

            std::vector<md::Span> cell(const NoteInfo& note, const Field& field)
            {
                std::vector<md::Span> result;
                switch (field.kind)
                {
                case Kind::Title: return {linkTo(note)};
                case Kind::Tags: return some(join(store_.tags(note.id), ", "));
                case Kind::Aliases: return some(join(store_.aliases(note.id), ", "));
                case Kind::Tree: return some(treeOf(note));
                case Kind::Created: return {words(formatTime(note.createdAt))};
                case Kind::Changed: return {words(formatTime(note.updatedAt))};
                case Kind::Property:
                {
                    const std::string value = propertyOf(note, field.property);
                    return value.empty() ? result : std::vector{wordsOrAddress(value, value)};
                }
                case Kind::Sources:
                    for (const auto& citation : Sources(store_).of(note.id))
                        add(result, wordsOrAddress(citation.text(), citation.source.url), "; ");
                    return result;
                case Kind::Attachments:
                {
                    std::vector<std::string> names;
                    for (const auto& each : store_.attachments(note.id))
                        names.push_back(each.fileName);
                    return some(join(names, ", "));
                }
                default:
                {
                    const auto all = notes(note, field);
                    for (std::size_t i = 0; i < all.size() && i < MOST_NAMES; ++i)
                        add(result, linkTo(all[i]), field.kind == Kind::Path ? " › " : ", ");
                    if (all.size() > MOST_NAMES)
                        result.push_back(words(" and " + std::to_string(all.size() - MOST_NAMES) + " more"));
                    return result;
                }
                }
            }

        private:
            static std::vector<md::Span> some(const std::string& text) { return text.empty() ? std::vector<md::Span>() : std::vector{words(text)}; }
            static void add(std::vector<md::Span>& to, md::Span span, const char* separator)
            {
                if (!to.empty())
                    to.push_back(words(separator));
                to.push_back(std::move(span));
            }

            /// The notes that a field of this kind names.
            std::vector<NoteInfo> notes(const NoteInfo& note, const Field& field)
            {
                std::vector<NoteInfo> result;
                switch (field.kind)
                {
                case Kind::Path:
                    result = store_.path(note.id);
                    result.pop_back(); // the note itself
                    break;
                case Kind::Parent:
                    if (note.parentId)
                        if (auto above = store_.info(*note.parentId))
                            result.push_back(std::move(*above));
                    break;
                case Kind::Children: result = store_.children(note.treeId, note.id); break;
                case Kind::Links: result = store_.linkedNotes(note.id); break;
                case Kind::LinkedFrom: result = store_.backlinks(note.id); break;
                default: break;
                }
                std::erase_if(result, [this](const NoteInfo& each) { return !isShown(each.id); });
                return result;
            }
            std::string pathOf(const NoteInfo& note)
            {
                std::string text;
                for (const auto& each : notes(note, {Kind::Path, {}}))
                    text += each.title + " › ";
                return text;
            }
            std::string treeOf(const NoteInfo& note)
            {
                if (shown_)
                    return {};
                if (!trees_.contains(note.treeId))
                {
                    const auto tree = store_.tree(note.treeId);
                    trees_[note.treeId] = tree ? tree->name : std::string();
                }
                return trees_[note.treeId];
            }
            std::string propertyOf(const NoteInfo& note, const std::string& name)
            {
                const auto properties = store_.properties(note.id);
                const auto found = std::ranges::find_if(properties, [key = foldCase(name)](const Property& each) { return foldCase(each.key) == key; });
                return found == properties.end() ? std::string() : trim(found->value);
            }

            Store& store_;
            const std::function<bool(Id)>& shown_;
            std::map<Id, std::string> trees_;
        };
    }

    bool isTable(std::string_view info) { return foldCase(trim(info)) == LANGUAGE; }

    Definition read(const std::string& text)
    {
        Definition result;
        std::vector<std::string> together{""}; // one of these has to fit
        for (const auto& each : split(text, '\n'))
        {
            const std::string line = trim(each);
            const auto colon = line.find(':');
            const std::string setting = colon == std::string::npos ? std::string() : foldCase(line.substr(0, colon));
            const std::string value = colon == std::string::npos ? std::string() : trim(line.substr(colon + 1));
            if (setting == "columns")
            {
                for (const auto& part : split(value, ','))
                {
                    std::string name = trim(part), heading;
                    if (const auto as = foldCase(name).find(" as "); as != std::string::npos)
                    {
                        heading = trim(name.substr(as + 4));
                        name = trim(name.substr(0, as));
                    }
                    if (name.empty())
                        continue;
                    const Field field = fieldOf(name);
                    result.columns.push_back({field, heading.empty() ? headingOf(field) : heading});
                }
            }
            else if (setting == "sort")
            {
                for (const auto& part : split(value, ','))
                {
                    std::string name = trim(part);
                    bool descending = false;
                    if (const auto blank = name.find_last_of(" \t"); blank != std::string::npos)
                        if (const std::string way = foldCase(name.substr(blank + 1)); way == "desc" || way == "asc")
                        {
                            descending = way == "desc";
                            name = trim(name.substr(0, blank));
                        }
                    if (!name.empty())
                        result.order.push_back({fieldOf(name), descending});
                }
            }
            else if (setting == "limit")
            {
                const bool good = isNumber(value) && value.find_first_not_of("0123456789") == std::string::npos && value.size() < 9 && std::stoi(value) > 0;
                if (good)
                    result.limit = std::min(std::stoi(value), MOST_ROWS);
                else
                    result.problems.push_back("'" + line + "' is no number of rows.");
                if (good && std::stoi(value) > MOST_ROWS)
                    result.problems.push_back("A table has at most " + std::to_string(MOST_ROWS) + " rows.");
            }
            else if (!line.empty())
            {
                // "a OR b" and "c" below it are "a c OR b c".
                const auto parts = alternatives(line + (std::ranges::count(line, '"') % 2 != 0 ? "\"" : ""));
                if (parts.size() * together.size() > MOST_WAYS)
                {
                    result.problems.push_back("There are too many OR in the lines; '" + line + "' was left out.");
                    continue;
                }
                std::vector<std::string> next;
                for (const auto& before : together)
                    for (const auto& part : parts)
                        next.push_back(before + (before.empty() ? "" : " ") + part);
                if (!next.empty())
                    together = std::move(next);
            }
        }
        result.query = join(together, " OR ");
        if (result.columns.empty())
            result.columns = {{{Kind::Title, {}}, "Title"}, {{Kind::Tags, {}}, "Tags"}, {{Kind::Changed, {}}, "Changed"}};
        return result;
    }

    md::Block make(Store& store, const std::string& text, Id here, const std::function<bool(Id)>& shown)
    {
        const Definition definition = read(text);
        md::Block result;
        if (definition.query.empty())
        {
            result.children.push_back(paragraph("Write which notes this table shall have, for example tag:recipe, below:this or tree:this."));
            return result;
        }
        Maker maker(store, shown);
        std::vector<NoteInfo> notes;
        for (auto& hit : store.search(definition.query, std::numeric_limits<int>::max(), 0, here))
            if (maker.isShown(hit.note.id))
                notes.push_back(std::move(hit.note));

        // By their titles, and before that by what is asked for. What a note does not have comes last, whichever way it goes.
        auto order = definition.order;
        order.push_back({{Kind::Title, {}}, false});
        std::vector<std::pair<std::vector<std::string>, std::size_t>> keys;
        for (std::size_t i = 0; i < notes.size(); ++i)
        {
            keys.push_back({{}, i});
            for (const auto& each : order)
                keys.back().first.push_back(maker.orderKey(notes[i], each.field));
        }
        std::ranges::stable_sort(keys, [&order](const auto& a, const auto& b) {
            for (std::size_t i = 0; i < order.size(); ++i)
            {
                const std::string &first = a.first[i], &second = b.first[i];
                if (first.empty() != second.empty())
                    return second.empty();
                if (const int way = compareValues(first, second); way != 0)
                    return order[i].descending ? way > 0 : way < 0;
            }
            return false;
        });

        if (!notes.empty())
        {
            md::Block table = block(md::BlockKind::Table);
            table.columns = static_cast<unsigned>(definition.columns.size());
            md::Block head = block(md::BlockKind::TableRow, {}, true);
            for (const auto& column : definition.columns)
                head.children.push_back(block(md::BlockKind::TableCell, {words(column.heading)}, true));
            table.children.push_back(std::move(head));
            for (std::size_t i = 0; i < keys.size() && i < static_cast<std::size_t>(definition.limit); ++i)
            {
                md::Block row = block(md::BlockKind::TableRow);
                for (const auto& column : definition.columns)
                    row.children.push_back(block(md::BlockKind::TableCell, maker.cell(notes[keys[i].second], column.field)));
                table.children.push_back(std::move(row));
            }
            result.children.push_back(std::move(table));
        }
        else
            result.children.push_back(paragraph("No note fits."));
        if (notes.size() > static_cast<std::size_t>(definition.limit))
            result.children.push_back(paragraph("The first " + std::to_string(definition.limit) + " of " + std::to_string(notes.size()) + " notes."));
        for (const auto& problem : definition.problems)
            result.children.push_back(paragraph(problem));
        std::set<std::string> said; // a line may have become a part of several searches
        for (const auto& problem : store.problemsOf(definition.query, here))
            if (said.insert(problem).second)
                result.children.push_back(paragraph(problem));
        return result;
    }
}
