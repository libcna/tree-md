#pragma once

#include <cstddef>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

/// A markdown text as a tree of blocks and spans, for showing it. The dialect is CommonMark with the additions of
/// GitHub (tables, task lists, strikethrough, plain addresses as links) and links between notes in double brackets.
/// Of HTML the common tags are understood: tables, lists, headings, styles, links, pictures. Other tags stay text.
namespace treemd::core::md
{
    enum class SpanKind
    {
        Text,          ///< text: the letters
        Code,          ///< text: the code
        Emphasis,      ///< children
        Strong,        ///< children
        Strikethrough, ///< children
        Link,          ///< target: the address; title; children: what is shown
        Image,         ///< target: the address; title; children: the alternative text
        WikiLink,      ///< target: a title or a UUID; children: what is shown; see treemd::WikiLink
        LineBreak,     ///< a break that the author asked for
        SoftBreak      ///< the end of a line of the source inside a paragraph
    };

    struct Span
    {
        SpanKind kind = SpanKind::Text;
        std::string text;
        std::string target;
        std::string title;
        bool embed = false; ///< a WikiLink written with a leading "!": the target, an attachment or a note, is to be shown in place
        std::vector<Span> children;
        int width = 0; ///< of an Image or of what is embedded: "![name|300](address)", "![[picture.png|300]]"; 0 if none is given
        /// The UUID of the note in whose text a WikiLink stands, if that is another one than the note that is shown; see noteembed::expand().
        std::string from{};
        /// Only while a text is being parsed: where in the text are signs that stand for themselves, as in "\[", and so are no marks.
        std::vector<std::size_t> literal{};
        friend bool operator==(const Span&, const Span&) = default;
    };

    enum class BlockKind
    {
        Document,    ///< children
        Paragraph,   ///< spans
        Heading,     ///< level, spans
        Quote,       ///< children
        BulletList,  ///< children: the items
        OrderedList, ///< start; children: the items
        ListItem,    ///< task, checked, taskOffset; children
        CodeBlock,   ///< info: the language; text
        Rule,        ///< a horizontal line
        Table,       ///< columns; children: the rows
        TableRow,    ///< header; children: the cells
        TableCell    ///< header, align, spans
    };

    enum class Align
    {
        Default,
        Left,
        Center,
        Right
    };

    /// Where something begins in the source. It does not make blocks different: a paragraph that has only moved is the same.
    struct SourcePlace
    {
        static constexpr std::size_t UNKNOWN = static_cast<std::size_t>(-1);
        std::size_t offset = UNKNOWN;
        friend bool operator==(const SourcePlace&, const SourcePlace&) { return true; }
    };

    struct Block
    {
        BlockKind kind = BlockKind::Document;
        int level = 0;              ///< of a heading, 1 to 6
        unsigned start = 1;         ///< the number of the first item of an ordered list
        bool tight = true;          ///< a list without blank lines between its items
        bool task = false;          ///< an item with a check box
        bool checked = false;
        std::size_t taskOffset = 0; ///< where the mark of the check box is in the source: the character between [ and ]
        bool header = false;        ///< a row or a cell of the head of a table
        Align align = Align::Default;
        unsigned columns = 0;
        std::string info;
        std::string text;
        std::vector<Span> spans;
        std::vector<Block> children;
        SourcePlace place; ///< of its first letter; unknown for blocks without letters and for those that HTML has made
        friend bool operator==(const Block&, const Block&) = default;
    };

    [[nodiscard]] Block parse(std::string_view markdown);

    /// Where @p mark stands in the source at the beginning of the target of one of the spans that are @p meant, or in it behind
    /// @p inTarget; not where it only looks like that, as in code. With each place, what the target has behind the mark as the parser reads
    /// it: "a&b" for "a&amp;b".
    [[nodiscard]] std::map<std::size_t, std::string> placesOfTargets(std::string_view markdown, std::string_view mark, std::string_view inTarget, const std::function<bool(const Span&)>& meant);

    /// The letters of the spans without any markup.
    [[nodiscard]] std::string plainText(const std::vector<Span>& spans);

    struct Heading
    {
        int level = 1;
        std::string text;
        std::size_t offset = 0; ///< where it is in the source, or what stands before it if that is not known
        friend bool operator==(const Heading&, const Heading&) = default;
    };
    /// The headings of a document in their order: its outline.
    [[nodiscard]] std::vector<Heading> outline(const Block& document);
    /// Which heading a link such as [[Note#Heading]] means: the first one of this text, without regard to case and to signs
    /// that a link cannot have. With "One#Two" also the first "Two" behind the first "One".
    [[nodiscard]] std::optional<std::size_t> findHeading(const std::vector<Heading>& headings, std::string_view wanted);
    /// The names that these headings have as places in a page: as GitHub makes them, "Two words" being "two-words", and each
    /// one different.
    [[nodiscard]] std::vector<std::string> headingAnchors(const std::vector<Heading>& headings);
}
