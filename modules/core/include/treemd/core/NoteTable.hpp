#pragma once

#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "treemd/core/Markdown.hpp"
#include "treemd/core/Store.hpp"

/// A table of the notes that fit a query. It stands in the text of a note as a block of code whose language is "notes", and is
/// made anew whenever it is shown:
///
///     ```notes
///     tag:recipe -status:done
///     columns: title, tags, status as State, changed
///     sort: changed desc, title
///     limit: 20
///     ```
///
/// The lines that are none of these three settings are the query, each one of the search; see Query. All of them have to fit, so
/// that an "OR" is one between the parts of its line.
namespace treemd::core::notetable
{
    inline constexpr const char* LANGUAGE = "notes";
    /// How many rows there are without a limit, and the highest one.
    inline constexpr int ROWS = 100, MOST_ROWS = 500;

    /// Whether a block of code with this word behind the ``` is one.
    [[nodiscard]] bool isTable(std::string_view info);

    struct Field
    {
        enum class Kind
        {
            Title,
            Tags,
            Aliases,
            Path, ///< the notes above it
            Parent,
            Tree,
            Children,
            Links,      ///< the notes that it has links to
            LinkedFrom, ///< the notes with a link to it
            Sources,
            Attachments,
            Created,
            Changed,
            Property ///< of the name that is in property
        };
        Kind kind = Kind::Title;
        std::string property;
        friend bool operator==(const Field&, const Field&) = default;
    };

    struct Definition
    {
        struct Column
        {
            Field field;
            std::string heading;
        };
        struct Order
        {
            Field field;
            bool descending = false;
        };
        std::string query; ///< all lines together as one for Store::search()
        std::vector<Column> columns;
        std::vector<Order> order;
        int limit = ROWS;
        std::vector<std::string> problems; ///< what cannot be read, as sentences for the user
    };
    [[nodiscard]] Definition read(const std::string& text);

    /// The table for the text of a block in the note @p here, and below it what there is to say: how many notes there are if not all are
    /// shown, and what is wrong with the text. Notes that @p shown refuses are left out everywhere, also as parents and links, and
    /// the names of trees then, too.
    [[nodiscard]] md::Block make(Store& store, const std::string& text, Id here, const std::function<bool(Id)>& shown = {});

    /// A block to begin with.
    inline constexpr const char* EXAMPLE = "```notes\nbelow:this\ncolumns: title, tags, changed\nsort: changed desc\n```";
}
