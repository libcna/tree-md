#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

/// What the parts of a program text are, for showing them in colours. No parser of any language: words, strings, comments
/// and numbers are told apart by a table of rules for each language, which is right nearly always and never slow.
namespace treemd::core::code
{
    enum class Kind
    {
        Plain,
        Keyword,
        Type,      ///< names of built-in types and values, commands of a shell
        String,
        Number,
        Comment,
        Directive, ///< of a preprocessor, a decorator, a variable of a shell
        Name,      ///< a tag, a key of JSON or YAML, a property of CSS
        Added,     ///< a line of a diff
        Removed
    };
    struct Piece
    {
        std::size_t begin = 0, end = 0;
        Kind kind = Kind::Plain;
        friend bool operator==(const Piece&, const Piece&) = default;
    };

    /// The language that the words behind the fence of a code block name, in one spelling: "cpp" for "C++", "cxx" or "cpp
    /// title=x", "shell" for "bash". Languages that are not known are only put into lower case.
    [[nodiscard]] std::string languageOf(std::string_view info);
    /// Whether colour() knows the language, as languageOf() spells it.
    [[nodiscard]] bool isKnown(const std::string& language);
    /// The pieces cover the whole text in its order. A language that is not known gives one plain piece.
    [[nodiscard]] std::vector<Piece> colour(std::string_view text, const std::string& language);
}
