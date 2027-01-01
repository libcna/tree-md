#include "treemd/core/QueryParts.hpp"

#include <algorithm>
#include <array>

#include "treemd/core/Query.hpp"
#include "treemd/core/utils/Utils.hpp"

namespace treemd::core
{
    using namespace treemd::core::utils;
    namespace
    {
        using Kind = QueryPart::Kind;
        using Way = QueryPart::Way;

        struct Form
        {
            Kind kind;
            const char* name; ///< in the text; none for words and properties
            const char* label;
        };
        constexpr std::array<Form, QueryPart::KINDS> FORMS{{{Kind::Words, "", "Words"},
                                                            {Kind::Tag, "tag", "Tag"},
                                                            {Kind::Property, "", "Property"},
                                                            {Kind::Title, "title", "Title"},
                                                            {Kind::Alias, "alias", "Other name"},
                                                            {Kind::Source, "source", "Source"},
                                                            {Kind::Tree, "tree", "Tree"},
                                                            {Kind::Parent, "parent", "Directly below"},
                                                            {Kind::Below, "below", "Anywhere below"},
                                                            {Kind::LinksTo, "links-to", "Links to"},
                                                            {Kind::LinkedFrom, "linked-from", "Linked from"},
                                                            {Kind::Has, "has", "Has some"},
                                                            {Kind::Is, "is", "Is"},
                                                            {Kind::Changed, "changed", "Changed"},
                                                            {Kind::Created, "created", "Created"}}};
        const Form& formOf(Kind kind) { return *std::ranges::find(FORMS, kind, &Form::kind); }

        constexpr Way WORDS[] = {{"in the title or the text", "", ""}}, SAME[] = {{"is", "", ""}}, PART[] = {{"contains", "", ""}}, BEGINNING[] = {{"begins with", "", ""}}, NOTE[] = {{"the note", "", ""}}, ANY[] = {{"", "", ""}},
                      PROPERTY[] = {{"is", "", ""}, {"begins with", "", "*"}, {"is there", "*", "", false}, {"is more than", ">", ""}, {"is at least", ">=", ""}, {"is less than", "<", ""}, {"is at most", "<=", ""}},
                      TIME[] = {{"in the last days", "", "d"}, {"in the last weeks", "", "w"}, {"in the last months", "", "m"}, {"in the last years", "", "y"}, {"in or on", "", ""},
                                {"after", ">", ""}, {"since", ">=", ""}, {"before", "<", ""}, {"until", "<=", ""}};

        bool isBlank(char c) { return c == ' ' || c == '\t' || c == '\n'; }

        /// The way that a value is written in, and the value without its signs.
        void readValue(QueryPart& part, const std::string& written)
        {
            const auto ways = QueryPart::waysOf(part.kind);
            const bool isTime = part.kind == Kind::Changed || part.kind == Kind::Created;
            std::size_t most = 0;
            part.way = isTime ? 4 : 0;
            part.value = written;
            for (std::size_t i = 0; i < ways.size(); ++i)
            {
                const std::string_view before = ways[i].before, after = ways[i].after;
                const std::size_t signs = before.size() + after.size();
                if (signs <= most || written.size() < signs || !startsWith(written, before) || !foldCase(written).ends_with(after))
                    continue;
                const std::string inside = trim(written.substr(before.size(), written.size() - signs));
                if (inside.empty() == ways[i].hasValue)
                    continue;
                if (isTime && !after.empty() && !std::ranges::all_of(inside, [](char c) { return c >= '0' && c <= '9'; }))
                    continue; // "today" ends with a "y"
                most = signs;
                part.way = i;
                part.value = inside;
            }
        }
    }

    const char* QueryPart::labelOf(Kind kind) { return formOf(kind).label; }

    std::span<const QueryPart::Way> QueryPart::waysOf(Kind kind)
    {
        switch (kind)
        {
        case Kind::Words: return WORDS;
        case Kind::Tag: return SAME;
        case Kind::Property: return PROPERTY;
        case Kind::Title:
        case Kind::Alias:
        case Kind::Source: return PART;
        case Kind::Tree: return BEGINNING;
        case Kind::Parent:
        case Kind::Below:
        case Kind::LinksTo:
        case Kind::LinkedFrom: return NOTE;
        case Kind::Changed:
        case Kind::Created: return TIME;
        case Kind::Has:
        case Kind::Is: break;
        }
        return ANY;
    }

    bool QueryPart::isWhole() const { return (kind != Kind::Property || !name.empty()) && (!waysOf(kind)[way].hasValue || !trim(value).empty()); }

    bool canAskForProperty(const std::string& name)
    {
        return !name.empty() && name.front() != '-' && std::ranges::none_of(name, [](char c) { return isBlank(c) || c == ':' || c == '"'; });
    }

    QueryParts queryParts(const std::string& text, const std::function<bool(const std::string&)>& isProperty)
    {
        QueryParts result;
        for (const auto& each : alternatives(text))
        {
            const Query query = parseQuery(each, isProperty, nowMillis());
            std::vector<QueryPart> parts;
            QueryPart words;
            for (const auto& term : query.terms)
                words.value += (words.value.empty() ? "" : " ") + (term.phrase ? '"' + term.text + '"' : term.text);
            if (!words.value.empty())
                parts.push_back(words);
            for (const auto& condition : query.conditions)
            {
                QueryPart part;
                part.negated = condition.negated;
                const std::string name = foldCase(condition.writtenName);
                if (condition.kind == Query::Condition::Kind::Property)
                {
                    part.kind = Kind::Property;
                    part.name = condition.name;
                }
                else
                    part.kind = std::ranges::find_if(FORMS, [&](const Form& form) { return name == form.name; })->kind;
                readValue(part, trim(condition.writtenValue));
                if (part.kind == Kind::Has || part.kind == Kind::Is)
                    part.value = foldCase(part.value) == "favorite" ? "favourite" : foldCase(part.value);
                parts.push_back(std::move(part));
            }
            if (!parts.empty())
                result.push_back(std::move(parts));
        }
        return result;
    }

    std::string queryText(const QueryParts& parts)
    {
        std::string text;
        for (const auto& group : parts)
        {
            std::string inside;
            for (const auto& part : group)
            {
                if (!part.isWhole())
                    continue;
                if (!inside.empty())
                {
                    // A quote that is still open would swallow what comes now.
                    if (std::ranges::count(inside, '"') % 2 != 0)
                        inside += '"';
                    inside += ' ';
                }
                if (part.kind == Kind::Words)
                {
                    inside += trim(part.value);
                    continue;
                }
                const Way& way = QueryPart::waysOf(part.kind)[part.way];
                std::string value = way.before + (way.hasValue ? trim(part.value) : std::string()) + way.after;
                std::ranges::replace(value, '"', ' '); // which no value can have
                if (std::ranges::any_of(value, isBlank))
                    value = '"' + value + '"';
                std::string name = formOf(part.kind).name;
                if (part.kind == Kind::Property)
                {
                    const std::string key = foldCase(part.name);
                    const bool isTaken = startsWith(key, "property.") || std::ranges::any_of(FORMS, [&](const Form& form) { return key == form.name; });
                    name = (isTaken ? "property." : "") + part.name;
                }
                inside += (part.negated ? "-" : "") + name + ':' + value;
            }
            if (inside.empty())
                continue;
            if (!text.empty())
                text += (std::ranges::count(text, '"') % 2 != 0 ? "\" OR " : " OR ");
            text += inside;
        }
        return text;
    }
}
