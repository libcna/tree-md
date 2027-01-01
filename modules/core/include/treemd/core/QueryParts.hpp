#pragma once

#include <functional>
#include <span>
#include <string>
#include <vector>

namespace treemd::core
{
    /// One condition of a search as it is chosen in the window; or some words. What is chosen is written as the text of a Query, and
    /// such a text is taken apart again, so the two always say the same.
    struct QueryPart
    {
        enum class Kind
        {
            Words,
            Tag,
            Property,
            Title,
            Alias,
            Source,
            Tree,
            Parent,
            Below,
            LinksTo,
            LinkedFrom,
            Has,
            Is,
            Changed,
            Created
        };
        static constexpr int KINDS = 15;
        /// How the value is meant, such as "begins with" or "after".
        struct Way
        {
            const char* label;
            const char* before; ///< of the value in the text
            const char* after;  ///< and behind it
            bool hasValue = true;
        };

        Kind kind = Kind::Words;
        bool negated = false;
        std::string name{};  ///< of a Property
        std::size_t way = 0; ///< one of waysOf(kind)
        std::string value{}; ///< Words: as they are written, also with quotes

        /// "Tag", "Words", "Directly below"
        [[nodiscard]] static const char* labelOf(Kind kind);
        [[nodiscard]] static std::span<const Way> waysOf(Kind kind);
        /// Whether nothing is missing. What is not whole yet is left out of the text.
        [[nodiscard]] bool isWhole() const;
        friend bool operator==(const QueryPart&, const QueryPart&) = default;
    };
    /// Of the outer ones one has to fit, of the inner ones all.
    using QueryParts = std::vector<std::vector<QueryPart>>;

    /// @p isProperty as for parseQuery(). What is no condition is among the words, which come first.
    [[nodiscard]] QueryParts queryParts(const std::string& text, const std::function<bool(const std::string&)>& isProperty);
    [[nodiscard]] std::string queryText(const QueryParts& parts);
    /// Whether the text of a search can name such a property: not with a blank, a colon or a quote.
    [[nodiscard]] bool canAskForProperty(const std::string& name);
}
