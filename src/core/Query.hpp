#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace treemd
{
    /// What stands in the search field, taken apart: words, and conditions of the form "name:value". A minus before a
    /// condition turns it round. A value with blanks stands in quotes.
    ///
    ///     vector "random access"     words by their beginning; words that follow each other
    ///     tag:c++  -tag:old          notes with a tag, notes without it
    ///     changed:7d created:2026-12 changed in the last 7 days (d, w, m, y); made in that month
    ///     changed:>2026-12-01        after that day; also <, >= and <=, "today" and "yesterday"
    ///     tree:garden                in a tree whose name begins so
    ///     source:stroustrup          with a source whose title or author has this in it
    ///     is:favourite               also is:protected and is:encrypted
    ///     status:done                notes whose property "status" is "done"; status:do* begins so, status:* has any value
    struct Query
    {
        struct Term
        {
            std::string text;
            bool phrase = false; ///< was in quotes: whole words only
        };
        struct Condition
        {
            enum class Kind
            {
                Tag,      ///< value: the name in lower case
                Property, ///< name in lower case; value as searchKey(), see prefix
                Changed,  ///< from <= time < to
                Created,
                Tree, ///< value: the beginning of the name as searchKey()
                Source, ///< value: a part of the title or the author as searchKey()
                Favorite,
                Protected,
                Encrypted
            };
            Kind kind = Kind::Tag;
            bool negated = false;
            std::string name, value;
            bool prefix = false; ///< the value of a property need only begin so
            std::int64_t from = 0, to = 0;
        };
        std::vector<Term> terms;
        std::vector<Condition> conditions;

        [[nodiscard]] bool empty() const { return terms.empty() && conditions.empty(); }
        [[nodiscard]] bool asksForTime() const;
    };

    /// @p isProperty tells for a name in lower case whether there are properties of that name; "std::vector" and "http://x"
    /// would be conditions otherwise. What makes no sense as a condition is a word.
    [[nodiscard]] Query parseQuery(const std::string& text, const std::function<bool(const std::string&)>& isProperty, std::int64_t now);

    /// The time that "7d", "today", "2026-12", ">2026-12-01" and the like mean, from the first millisecond to that behind the
    /// last one. Nothing for another text.
    [[nodiscard]] std::optional<std::pair<std::int64_t, std::int64_t>> timeRange(const std::string& text, std::int64_t now);

    /// The name of a tag without blanks and "#" around it.
    [[nodiscard]] std::string tagName(const std::string& name);
}
