#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace treemd::core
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
    ///     year:>=2020                compared as numbers if both are, else as texts; also <, > and <=
    ///     property.title:x           the property of that name, where the name alone means something else
    ///     title:tom alias:tom        with this in the title, or in one of the other names
    ///     parent:garden below:garden directly below that note, or anywhere below it
    ///     links-to:x linked-from:x   notes with a link to that note; notes that it has a link to
    ///     has:tags                   that have some; see Condition::HAVE
    ///
    /// Where a note is named, "this" is the one that the query stands in, and a UUID will do, too.
    /// "OR" in capitals stands between two queries, of which one has to fit; see alternatives().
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
                Title,  ///< value: a part of it as searchKey()
                Alias,  ///< value: a part of one as searchKey()
                Parent, ///< value: the name of a note as it is written; also for the next three
                Below,
                LinksTo,
                LinkedFrom,
                Has, ///< value: one of HAVE
                Favorite,
                Protected,
                Encrypted
            };
            /// What notes can have. "links" and "backlinks" are links to and from other notes, "tasks" those that are open.
            static constexpr const char* HAVE[] = {"tags", "aliases", "properties", "sources", "attachments", "children", "parent", "links", "backlinks", "tasks", "reminders"};
            Kind kind = Kind::Tag;
            bool negated = false;
            std::string name, value;
            bool prefix = false; ///< the value of a property need only begin so
            std::string comparison; ///< of a property: "<", ">", "<=" or ">="; empty for the same value
            std::int64_t from = 0, to = 0;
            std::string writtenName, writtenValue; ///< as they stand in the text
        };
        std::vector<Term> terms;
        std::vector<Condition> conditions;
        std::vector<std::string> unknown; ///< words that look like a condition, but are none, such as "tga:work"

        [[nodiscard]] bool empty() const { return terms.empty() && conditions.empty(); }
        [[nodiscard]] bool asksForTime() const;
    };

    /// @p isProperty tells for a name in lower case whether there are properties of that name; "std::vector" and "http://x"
    /// would be conditions otherwise. What makes no sense as a condition is a word.
    [[nodiscard]] Query parseQuery(const std::string& text, const std::function<bool(const std::string&)>& isProperty, std::int64_t now);

    /// The queries between which "OR" stands, outside of quotes; without that word there is just one.
    [[nodiscard]] std::vector<std::string> alternatives(const std::string& text);

    /// Less than 0, 0, or more, as @p a is less than, like or more than @p b: as numbers if both are, else as texts without regard
    /// to case and accents. A number is less than another text.
    [[nodiscard]] int compareValues(std::string_view a, std::string_view b);
    /// Whether the text is a number, such as "-12" or "3.5".
    [[nodiscard]] bool isNumber(std::string_view text);

    /// The time that "7d", "today", "2026-12", ">2026-12-01" and the like mean, from the first millisecond to that behind the
    /// last one. Nothing for another text.
    [[nodiscard]] std::optional<std::pair<std::int64_t, std::int64_t>> timeRange(const std::string& text, std::int64_t now);

    /// The name of a tag without blanks and "#" around it.
    [[nodiscard]] std::string tagName(const std::string& name);
}
