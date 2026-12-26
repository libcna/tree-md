#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

/// What the buttons of the markdown tool bar do to a text and its selection. The functions change nothing: they
/// describe the change, so that the editor can apply it as one step that can be undone.
///
/// All positions are byte offsets into the UTF-8 text, as in the text controls of CNAUI; a selection is given as
/// its start and its end with start <= end.
namespace treemd::edit
{
    struct Change
    {
        int start = 0, end = 0;  ///< the part of the text that is replaced
        std::string replacement; ///< by this
        int anchor = 0, caret = 0; ///< the selection afterwards, in the changed text
    };

    /// Applies a change to a text.
    [[nodiscard]] std::string apply(std::string_view text, const Change& change);

    /// Puts @p marker ("**", "*", "~~", "`") around the selection, or takes it away if it is there already.
    /// Without a selection the two markers are inserted with the caret between them.
    [[nodiscard]] Change toggleInline(std::string_view text, int start, int end, std::string_view marker);

    enum class LineKind
    {
        Bullet,   ///< "- "
        Numbered, ///< "1. ", "2. ", ...
        Task,     ///< "- [ ] "
        Quote     ///< "> "
    };
    /// Makes the lines of the selection items of a list or a quotation, or plain lines again if all of them are that
    /// already.
    [[nodiscard]] Change toggleLines(std::string_view text, int start, int end, LineKind kind);
    /// Makes the lines of the selection headings of a level from 1 to 6, or plain lines again if they are headings of
    /// that level; level 0 always takes the heading away.
    [[nodiscard]] Change toggleHeading(std::string_view text, int start, int end, int level);

    /// The level of the heading in the line at @p at; 0 if it is none.
    [[nodiscard]] int headingLevel(std::string_view text, int at);

    /// "[selection](url)" with the address selected; a selected address becomes the address of a link without text.
    [[nodiscard]] Change insertLink(std::string_view text, int start, int end);
    /// A fenced code block around the selection.
    [[nodiscard]] Change insertCodeBlock(std::string_view text, int start, int end);
    /// A table of two columns with a row.
    [[nodiscard]] Change insertTable(std::string_view text, int start, int end);
    /// A horizontal line.
    [[nodiscard]] Change insertRule(std::string_view text, int start, int end);
    /// Replaces the selection; the caret is behind the inserted text.
    [[nodiscard]] Change insertText(std::string_view text, int start, int end, std::string_view inserted);
    /// Replaces the selection by a block of its own: blank lines are added around it where they are missing.
    /// The selection afterwards is given relative to the start of @p block; -1 puts the caret behind the block.
    [[nodiscard]] Change insertBlock(std::string_view text, int start, int end, std::string_view block, int anchor = -1, int caret = -1);

    /// What the Enter key does inside a list or a quotation: the next line starts with the same marker, the next
    /// number or an empty check box; on an item without text the marker goes away instead. Nothing otherwise.
    [[nodiscard]] std::optional<Change> continueList(std::string_view text, int caret);

    /// Moves the lines of the selection four blanks to the right, or to the left with @p outdent. Without a selection
    /// and outside of a list, blanks are inserted at the caret.
    [[nodiscard]] Change indent(std::string_view text, int start, int end, bool outdent);

    /// Where a text stands in another one, without regard to case; the places do not overlap.
    [[nodiscard]] std::vector<std::size_t> placesOf(const std::string& text, const std::string& wanted);

    /// Sets or clears the check box of a task whose mark is at @p markOffset, as md::Block::taskOffset tells.
    [[nodiscard]] std::optional<Change> toggleTask(std::string_view text, std::size_t markOffset);
}
