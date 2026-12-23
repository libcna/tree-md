#pragma once

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace treemd
{
    /// A link between notes, written in double brackets:
    ///
    ///     [[std::vector]]                                   the note with this title
    ///     [[std::vector|the vector class]]                  the same, shown with another text
    ///     [[0b9f6c1e-5a52-4d0e-9a53-0c1f5a2e7d11]]          the note with this UUID, shown with its title
    ///     [[0b9f6c1e-5a52-4d0e-9a53-0c1f5a2e7d11|vector]]   the same, shown with this text
    ///
    /// "![[diagram.png]]" is no link to a note but an attachment that is shown in place; see md::Span::embed.
    ///
    /// A title may belong to several notes; the application asks then. A UUID never changes, so such a link survives
    /// renaming and moving.
    struct WikiLink
    {
        std::size_t begin = 0; ///< of "[[" in the text
        std::size_t end = 0;   ///< behind "]]"
        std::string target;    ///< a title or a UUID, without blanks around it
        std::string label;     ///< the text after "|"; empty when there is none

        [[nodiscard]] bool byUuid() const;
        /// What is shown when the note is not looked up: the label, else the target.
        [[nodiscard]] const std::string& text() const { return label.empty() ? target : label; }
    };

    /// Finds the links of a markdown text: exactly those that the preview shows as links, because the same parser
    /// finds them. What stands in code or in HTML comments is no link.
    [[nodiscard]] std::vector<WikiLink> scanWikiLinks(std::string_view markdown);

    /// A link that is being typed: "[[" stands before the caret on the same line and is not closed yet.
    struct TypedLink
    {
        std::size_t begin = 0; ///< behind "[["
        std::string query;     ///< from there to the caret
        bool embed = false;    ///< after "!": an attachment is meant
    };
    /// Nothing in code, where "[[" means something else, and nothing behind "|".
    [[nodiscard]] std::optional<TypedLink> linkBeingTyped(const std::string& text, std::size_t caret);

    /// "[[target]]" or "[[target|label]]"; a label that says the same as the target is left out.
    [[nodiscard]] std::string formatWikiLink(std::string_view target, std::string_view label = {});

    /// The longest target of a link in bytes; the markdown parser takes longer ones for text.
    inline constexpr std::size_t MAX_LINK_TARGET = 100;

    /// Whether a title can be written as the target of a link: not empty, not too long, one line, without "[", "]" and
    /// "|", without a backslash at its end, and not of the form of a UUID. Other titles are linked by UUID.
    [[nodiscard]] bool isLinkableTitle(std::string_view title);

    /// Gives the links whose target @p meant accepts the new target @p to. Labels stay. Returns the number of links that
    /// were changed.
    int retargetWikiLinks(std::string& markdown, const std::function<bool(const std::string& target)>& meant, std::string_view to);
    /// The same for the links to the title @p from, compared without regard to case.
    int retargetWikiLinks(std::string& markdown, std::string_view from, std::string_view to);
}
