#pragma once

#include <optional>
#include <string>
#include <string_view>

/// What a browser, a text processor or a spreadsheet puts on the clipboard, as markdown.
namespace treemd::core::html
{
    /// Headings, paragraphs, lists, tables, quotations, code, links, pictures of the web and the styles of letters. Nothing if
    /// the page has none of these, so that its plain text is as good, or if it comes from an editor of program code.
    [[nodiscard]] std::optional<std::string> toMarkdown(std::string_view page);

    /// What was selected, in what Windows has as "HTML Format": a text that first says where the page and the selected part of
    /// it begin and end. The list or the table that selected items or rows are of is there, too. If nothing is said of a
    /// selection, it is the page.
    [[nodiscard]] std::string pageOfWindows(std::string_view data);

    /// A text that shows these letters: what has a meaning in markdown gets a backslash. @p lineStart: it begins a line, where
    /// more has a meaning. In a cell of a table a line end becomes "<br>".
    [[nodiscard]] std::string literal(std::string_view text, bool lineStart, bool inTable = false);
}
