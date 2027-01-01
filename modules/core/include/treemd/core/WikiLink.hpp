#pragma once

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace treemd::core
{
    /// A link between notes, written in double brackets:
    ///
    ///     [[std::vector]]                                   the note with this title
    ///     [[std::vector|the vector class]]                  the same, shown with another text
    ///     [[0b9f6c1e-5a52-4d0e-9a53-0c1f5a2e7d11]]          the note with this UUID, shown with its title
    ///     [[0b9f6c1e-5a52-4d0e-9a53-0c1f5a2e7d11|vector]]   the same, shown with this text
    ///     [[std::vector#Iterators]]                         a heading of this note; also behind a UUID
    ///     [[#Iterators]]                                    a heading of the note that the link stands in
    ///     [[[[std::map::operator[]]]]]                      a raw link: all between the four brackets is the name of the note
    ///
    /// A raw link is for names with signs that a link is made of, such as "[]" and "||", as a raw string of C++ is. It has the
    /// name and nothing else: no heading, no other text and no UUID. The target of one is "[[name]]"; see rawTarget().
    ///
    /// With a "!" before it the target is shown in place: "![[std::vector]]" the text of the note, "![[std::vector#Iterators]]" only
    /// what stands below this heading, and "![[diagram.png]]" an attachment. Such a link is never a raw one. Whether a note or an
    /// attachment is meant depends on what there is; see Store::meansFile().
    ///
    /// A title may belong to several notes; the application asks then. A UUID never changes, so such a link survives
    /// renaming and moving.
    struct WikiLink
    {
        std::size_t begin = 0; ///< of "[[" in the text
        std::size_t end = 0;   ///< behind "]]"
        /// A title or a UUID, perhaps with a heading, without blanks around it; or a raw target. As the parser reads it: "a_b" for "a\_b".
        std::string target;
        std::string label;     ///< the text after "|"; empty when there is none
        bool embed = false;    ///< a "!" stands before it

        [[nodiscard]] bool byUuid() const;
        /// What is shown when the note is not looked up: the label, else the target.
        [[nodiscard]] std::string text() const;
    };

    /// The target of a raw link to a name, and whether a target is one of those. Any other target has no brackets around it.
    [[nodiscard]] std::string rawTarget(std::string_view name);
    [[nodiscard]] bool isRawTarget(std::string_view target);
    /// The name in the target of a raw link.
    [[nodiscard]] std::string nameInRaw(std::string_view target);
    /// A text for the markdown parser, in which plain letters stand for the insides of raw links: "[[xxxxxx]]" for "[[[[||]]]]".
    /// All else is at the same place as before. Nothing if there is no raw link.
    [[nodiscard]] std::optional<std::string> withoutRawLinks(std::string_view markdown);

    /// What a target can mean: a note, and a heading in it if it names one.
    struct LinkReading
    {
        std::string note;    ///< a name or a UUID; empty for the note that the link stands in
        std::string heading; ///< empty for the note as a whole
        friend bool operator==(const LinkReading&, const LinkReading&) = default;
    };
    /// All ways to read a target, those with the longest name of a note first, because a title may have a "#" in it. The last
    /// one is meant if there is no note of any of these names. A "#" begins a heading only without a blank around it, so
    /// that "Issue #12" and "C#" are just names; a UUID always ends at it.
    [[nodiscard]] std::vector<LinkReading> linkReadings(std::string_view target);
    /// The target for a heading of a note; the opposite of a reading.
    [[nodiscard]] std::string linkTarget(std::string_view note, std::string_view heading);
    /// Whether "![[target]]" is more likely a file than a note if there is neither: "picture.png", but not "Shopping" or "Issue 1.2",
    /// nor "Shopping#list.txt", which names a heading.
    [[nodiscard]] bool looksLikeFile(std::string_view target);
    /// The target for an attachment of another note than the one that the text stands in, and its two parts.
    [[nodiscard]] std::string fileOfNote(std::string_view uuid, std::string_view fileName);
    [[nodiscard]] std::optional<std::pair<std::string, std::string>> readFileOfNote(std::string_view target);
    /// The text of a heading as a link can have it: without the signs that a link is made of. Headings are compared so, too.
    [[nodiscard]] std::string linkableHeading(std::string_view text);
    /// What a target looks like for a reader: "std::vector › Iterators".
    [[nodiscard]] std::string shownTarget(std::string_view note, std::string_view heading);

    /// Finds the links of a markdown text and what is embedded in it: exactly those that the preview shows, because the same
    /// parser finds them. What stands in code or in HTML comments is no link.
    [[nodiscard]] std::vector<WikiLink> scanWikiLinks(std::string_view markdown);

    /// A link that is being typed: "[[" stands before the caret on the same line and is not closed yet.
    struct TypedLink
    {
        std::size_t begin = 0; ///< behind "[[", also if there are two more brackets
        std::string query;     ///< the name as far as it is typed
        bool embed = false;    ///< after "!": an attachment or a note is to be shown in place
        bool raw = false;      ///< after "[[[[": a name is meant, whatever is in it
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
    /// The target of a link to a name: the name, or a raw target if it could not be read otherwise. Empty if there is none, so
    /// that only the UUID is left.
    [[nodiscard]] std::string targetOfName(std::string_view name);

    /// Whether "![[target]]" or "![[target|label]]" is a link to this target. Unlike those of other links, the signs of markdown in it keep their meaning, and so
    /// it can also depend on the text around.
    [[nodiscard]] bool isReadInPlace(std::string_view target, std::string_view label = {});

    /// Gives each link the target that @p change makes of its present one, or leaves it if there is none. Labels stay, so a link
    /// with one cannot get a raw target.
    /// Returns the number of links that were changed.
    int retargetWikiLinks(std::string& markdown, const std::function<std::optional<std::string>(const WikiLink& link)>& change);
    /// The same for the links to the title @p from, compared without regard to case.
    int retargetWikiLinks(std::string& markdown, std::string_view from, std::string_view to);
}
