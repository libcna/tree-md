#include "treemd/core/Markdown.hpp"

#include <functional>
#include <algorithm>
#include <cstdlib>
#include <map>
#include <optional>
#include <set>
#include <utility>

#include <md4c.h>

#include "treemd/core/utils/Utils.hpp"
#include "treemd/core/WikiLink.hpp"

namespace treemd::core::md
{
    using namespace treemd::core::utils;
    namespace
    {
        std::string attribute(const MD_ATTRIBUTE& value) { return value.text != nullptr ? std::string(value.text, value.size) : std::string(); }

        void appendCodePoint(std::string& out, unsigned long code)
        {
            if (code == 0 || code > 0x10FFFF || (code >= 0xD800 && code <= 0xDFFF))
                code = 0xFFFD;
            if (code < 0x80)
                out += static_cast<char>(code);
            else if (code < 0x800)
            {
                out += static_cast<char>(0xC0 | (code >> 6));
                out += static_cast<char>(0x80 | (code & 0x3F));
            }
            else if (code < 0x10000)
            {
                out += static_cast<char>(0xE0 | (code >> 12));
                out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
                out += static_cast<char>(0x80 | (code & 0x3F));
            }
            else
            {
                out += static_cast<char>(0xF0 | (code >> 18));
                out += static_cast<char>(0x80 | ((code >> 12) & 0x3F));
                out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
                out += static_cast<char>(0x80 | (code & 0x3F));
            }
        }

        /// "&amp;" and the like as the character they stand for. md4c has no list of names; the common ones are known
        /// here and the others stay as they are written.
        std::string entity(std::string_view text)
        {
            if (text.size() >= 4 && text[1] == '#')
            {
                const bool hex = text[2] == 'x' || text[2] == 'X';
                const std::string digits(text.substr(hex ? 3 : 2, text.size() - (hex ? 4 : 3)));
                std::string out;
                appendCodePoint(out, std::strtoul(digits.c_str(), nullptr, hex ? 16 : 10));
                return out;
            }
            struct Named
            {
                std::string_view name, value;
            };
            static constexpr Named names[] = {{"&amp;", "&"},     {"&lt;", "<"},       {"&gt;", ">"},      {"&quot;", "\""},    {"&apos;", "'"},    {"&nbsp;", "\u00A0"}, {"&copy;", "©"},
                                              {"&reg;", "®"},     {"&trade;", "™"},    {"&hellip;", "…"},  {"&ndash;", "–"},    {"&mdash;", "—"},   {"&laquo;", "«"},     {"&raquo;", "»"},
                                              {"&larr;", "←"},    {"&rarr;", "→"},     {"&uarr;", "↑"},    {"&darr;", "↓"},     {"&times;", "×"},   {"&deg;", "°"},       {"&euro;", "€"},
                                              {"&sect;", "§"},    {"&bull;", "•"},     {"&middot;", "·"},  {"&plusmn;", "±"},   {"&ne;", "≠"},      {"&le;", "≤"},        {"&ge;", "≥"},
                                              {"&lsquo;", "‘"},   {"&rsquo;", "’"},    {"&ldquo;", "“"},   {"&rdquo;", "”"},    {"&bdquo;", "„"},   {"&shy;", ""},        {"&check;", "✓"}};
            for (const auto& named : names)
                if (text == named.name)
                    return std::string(named.value);
            return std::string(text);
        }

        class Builder
        {
        public:
            /// @p source is what the parser reads, and @p written what stands there: the two differ inside of raw links.
            Builder(std::string_view source, std::string_view written) : source_(source), written_(written) { blocks_.push_back(&document_); }

            Block finish() { return std::move(document_); }

            void enterBlock(MD_BLOCKTYPE type, void* detail)
            {
                paragraph_ = nullptr;
                if (type == MD_BLOCK_DOC)
                    return;
                if (type == MD_BLOCK_HTML)
                {
                    inHtml_ = true;
                    html_.clear();
                    htmlPlace_ = {};
                    return;
                }
                if (type == MD_BLOCK_THEAD || type == MD_BLOCK_TBODY)
                {
                    head_ = type == MD_BLOCK_THEAD;
                    return;
                }
                Block block;
                switch (type)
                {
                case MD_BLOCK_QUOTE: block.kind = BlockKind::Quote; break;
                case MD_BLOCK_UL:
                    block.kind = BlockKind::BulletList;
                    block.tight = static_cast<MD_BLOCK_UL_DETAIL*>(detail)->is_tight != 0;
                    break;
                case MD_BLOCK_OL:
                    block.kind = BlockKind::OrderedList;
                    block.tight = static_cast<MD_BLOCK_OL_DETAIL*>(detail)->is_tight != 0;
                    block.start = static_cast<MD_BLOCK_OL_DETAIL*>(detail)->start;
                    break;
                case MD_BLOCK_LI:
                {
                    const auto* item = static_cast<MD_BLOCK_LI_DETAIL*>(detail);
                    block.kind = BlockKind::ListItem;
                    block.task = item->is_task != 0;
                    block.checked = block.task && item->task_mark != ' ';
                    block.taskOffset = block.task ? item->task_mark_offset : 0;
                    break;
                }
                case MD_BLOCK_HR: block.kind = BlockKind::Rule; break;
                case MD_BLOCK_H:
                    block.kind = BlockKind::Heading;
                    block.level = static_cast<int>(static_cast<MD_BLOCK_H_DETAIL*>(detail)->level);
                    break;
                case MD_BLOCK_CODE:
                    block.kind = BlockKind::CodeBlock;
                    block.info = attribute(static_cast<MD_BLOCK_CODE_DETAIL*>(detail)->lang);
                    break;
                case MD_BLOCK_P: block.kind = BlockKind::Paragraph; break;
                case MD_BLOCK_TABLE:
                    block.kind = BlockKind::Table;
                    block.columns = static_cast<MD_BLOCK_TABLE_DETAIL*>(detail)->col_count;
                    break;
                case MD_BLOCK_TR:
                    block.kind = BlockKind::TableRow;
                    block.header = head_;
                    break;
                case MD_BLOCK_TH:
                case MD_BLOCK_TD:
                    block.kind = BlockKind::TableCell;
                    block.header = type == MD_BLOCK_TH;
                    switch (static_cast<MD_BLOCK_TD_DETAIL*>(detail)->align)
                    {
                    case MD_ALIGN_LEFT: block.align = Align::Left; break;
                    case MD_ALIGN_CENTER: block.align = Align::Center; break;
                    case MD_ALIGN_RIGHT: block.align = Align::Right; break;
                    default: break;
                    }
                    break;
                default: break;
                }
                open(std::move(block));
            }

            void leaveBlock(MD_BLOCKTYPE type)
            {
                paragraph_ = nullptr;
                if (type == MD_BLOCK_DOC || type == MD_BLOCK_THEAD || type == MD_BLOCK_TBODY)
                    return;
                if (type == MD_BLOCK_HTML)
                {
                    inHtml_ = false;
                    const std::size_t count = document_.children.size();
                    readHtml();
                    if (document_.children.size() > count)
                        document_.children[count].place = htmlPlace_;
                    return;
                }
                open_.clear(); // HTML tags that were never closed
                tags_.clear();
                Block& block = *blocks_.back();
                if (block.kind == BlockKind::CodeBlock && !block.text.empty() && block.text.back() == '\n')
                    block.text.pop_back();
                blocks_.pop_back();
            }

            void enterSpan(MD_SPANTYPE type, void* detail)
            {
                Span span;
                switch (type)
                {
                case MD_SPAN_EM: span.kind = SpanKind::Emphasis; break;
                case MD_SPAN_STRONG: span.kind = SpanKind::Strong; break;
                case MD_SPAN_DEL: span.kind = SpanKind::Strikethrough; break;
                case MD_SPAN_CODE: span.kind = SpanKind::Code; break;
                case MD_SPAN_A:
                    span.kind = SpanKind::Link;
                    span.target = attribute(static_cast<MD_SPAN_A_DETAIL*>(detail)->href);
                    span.title = attribute(static_cast<MD_SPAN_A_DETAIL*>(detail)->title);
                    break;
                case MD_SPAN_IMG:
                    span.kind = SpanKind::Image;
                    span.target = attribute(static_cast<MD_SPAN_IMG_DETAIL*>(detail)->src);
                    span.title = attribute(static_cast<MD_SPAN_IMG_DETAIL*>(detail)->title);
                    break;
                case MD_SPAN_WIKILINK:
                {
                    span.kind = SpanKind::WikiLink;
                    const MD_ATTRIBUTE& target = static_cast<MD_SPAN_WIKILINK_DETAIL*>(detail)->target;
                    span.target = attribute(target);
                    if (const std::string there(asWritten(std::string_view(target.text, target.size))); there != span.target)
                        span.target = rawTarget(nameInRaw(there));
                    break;
                }
                default: span.kind = SpanKind::Emphasis; break; // spans of extensions that are not switched on
                }
                open(std::move(span), {});
            }

            void leaveSpan()
            {
                // HTML tags that were opened inside of the span end with it.
                while (!open_.empty() && !tags_.back().empty())
                    closeSpan();
                // In a table the bar is written as "\|", which md4c takes for a part of the target.
                if (!open_.empty() && open_.back()->kind == SpanKind::WikiLink && isRawTarget(open_.back()->target))
                    open_.back()->children = {{SpanKind::Text, nameInRaw(open_.back()->target), {}, {}, false, {}}};
                else if (!open_.empty() && open_.back()->kind == SpanKind::WikiLink)
                    if (const auto bar = open_.back()->target.find('|'); bar != std::string::npos)
                    {
                        Span& link = *open_.back();
                        link.children = {{SpanKind::Text, link.target.substr(bar + 1), {}, {}, false, {}}};
                        link.target.resize(bar);
                    }
                closeSpan();
            }

            void text(MD_TEXTTYPE type, std::string_view value)
            {
                bool isEscaped = false;
                // md4c hands over pieces of the source, but for line ends and the like.
                if (isOfSource(value))
                {
                    const auto offset = static_cast<std::size_t>(value.data() - source_.data());
                    // It leaves out the backslash before a sign. One that is text itself was in the piece before: "\\[".
                    isEscaped = type == MD_TEXT_NORMAL && offset > 0 && source_[offset - 1] == '\\' && offset != done_;
                    done_ = offset + value.size();
                    const auto begins = [offset](SourcePlace& place) { place.offset = std::min(place.offset, offset); };
                    if (inHtml_)
                        begins(htmlPlace_);
                    else
                        for (std::size_t i = 1; i < blocks_.size(); ++i)
                            begins(blocks_[i]->place);
                    value = asWritten(value);
                }
                if (inHtml_)
                {
                    html_ += value;
                    return;
                }
                Block& block = *blocks_.back();
                if (block.kind == BlockKind::CodeBlock)
                {
                    block.text += value;
                    return;
                }
                switch (type)
                {
                case MD_TEXT_HTML:
                    if (const auto tag = readTag(value, 0); value.substr(0, 4) != "<!--" && (!tag || !inlineTag(*tag)))
                        append(value);
                    break;
                case MD_TEXT_BR: spans().push_back({SpanKind::LineBreak, {}, {}, {}, false, {}}); break;
                case MD_TEXT_SOFTBR: spans().push_back({SpanKind::SoftBreak, {}, {}, {}, false, {}}); break;
                case MD_TEXT_NULLCHAR: append("\uFFFD"); break;
                case MD_TEXT_ENTITY: append(entity(value), true); break;
                default: append(value, isEscaped); break;
                }
            }

        private:
            std::string_view source_, written_;
            std::size_t done_ = 0; ///< the end of the last piece of the source
            SourcePlace htmlPlace_;

            [[nodiscard]] bool isOfSource(std::string_view piece) const
            {
                const std::less_equal<const char*> ordered;
                return ordered(source_.data(), piece.data()) && ordered(piece.data() + piece.size(), source_.data() + source_.size());
            }
            [[nodiscard]] std::string_view asWritten(std::string_view piece) const { return isOfSource(piece) ? written_.substr(static_cast<std::size_t>(piece.data() - source_.data()), piece.size()) : piece; }

            void open(Block block)
            {
                auto& siblings = blocks_.back()->children;
                siblings.push_back(std::move(block));
                blocks_.push_back(&siblings.back());
            }
            /// @p tag is the name of the HTML tag that opens the span; empty for one of markdown.
            void open(Span span, std::string tag)
            {
                auto& siblings = spans();
                siblings.push_back(std::move(span));
                open_.push_back(&siblings.back());
                tags_.push_back(std::move(tag));
            }
            void closeSpan()
            {
                if (open_.empty())
                    return;
                open_.pop_back();
                tags_.pop_back();
            }

            // --- HTML: what notes written elsewhere use most, above all tables. Anything else stays text, so that
            // "vector<int>" is not taken for a tag.

            struct Tag
            {
                std::string name; ///< in lower case
                bool closing = false;
                std::map<std::string, std::string> attributes;
                std::size_t end = 0; ///< behind ">"

                [[nodiscard]] std::string attribute(const std::string& key) const
                {
                    const auto found = attributes.find(key);
                    return found != attributes.end() ? found->second : std::string();
                }
            };

            /// "&lt;" and the like in a text as the characters they stand for.
            static std::string decoded(std::string_view text)
            {
                std::string out;
                for (std::size_t at = 0; at < text.size();)
                {
                    const auto end = text[at] == '&' ? text.find(';', at) : std::string_view::npos;
                    if (end != std::string_view::npos && end - at >= 2 && end - at <= 10)
                    {
                        out += entity(text.substr(at, end - at + 1));
                        at = end + 1;
                    }
                    else
                        out += text[at++];
                }
                return out;
            }

            static std::optional<Tag> readTag(std::string_view text, std::size_t at)
            {
                const auto letter = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); };
                const auto blank = [](char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; };
                if (at >= text.size() || text[at] != '<')
                    return std::nullopt;
                text = text.substr(0, at + 8192); // no tag is that long; without a limit many "<" would take forever
                Tag tag;
                ++at;
                if (at < text.size() && text[at] == '/')
                {
                    tag.closing = true;
                    ++at;
                }
                const std::size_t nameStart = at;
                while (at < text.size() && (letter(text[at]) || (at > nameStart && text[at] >= '0' && text[at] <= '9')))
                    ++at;
                if (at == nameStart)
                    return std::nullopt;
                tag.name = foldCase(text.substr(nameStart, at - nameStart));
                while (at < text.size())
                {
                    while (at < text.size() && (blank(text[at]) || text[at] == '/'))
                        ++at;
                    if (at < text.size() && text[at] == '>')
                    {
                        tag.end = at + 1;
                        return tag;
                    }
                    const std::size_t keyStart = at;
                    while (at < text.size() && !blank(text[at]) && text[at] != '=' && text[at] != '>' && text[at] != '/')
                        ++at;
                    if (at == keyStart)
                        return std::nullopt;
                    const std::string key = foldCase(text.substr(keyStart, at - keyStart));
                    while (at < text.size() && blank(text[at]))
                        ++at;
                    std::string value;
                    if (at < text.size() && text[at] == '=')
                    {
                        ++at;
                        while (at < text.size() && blank(text[at]))
                            ++at;
                        if (at < text.size() && (text[at] == '"' || text[at] == '\''))
                        {
                            const auto close = text.find(text[at], at + 1);
                            if (close == std::string_view::npos)
                                return std::nullopt;
                            value = decoded(text.substr(at + 1, close - at - 1));
                            at = close + 1;
                        }
                        else
                        {
                            const std::size_t valueStart = at;
                            while (at < text.size() && !blank(text[at]) && text[at] != '>')
                                ++at;
                            value = decoded(text.substr(valueStart, at - valueStart));
                        }
                    }
                    tag.attributes.emplace(key, value);
                }
                return std::nullopt;
            }

            /// Does what a tag inside of a text means; false if it is not known.
            bool inlineTag(const Tag& tag)
            {
                static const std::map<std::string, SpanKind> styles{{"b", SpanKind::Strong}, {"strong", SpanKind::Strong}, {"i", SpanKind::Emphasis}, {"em", SpanKind::Emphasis},
                                                                    {"s", SpanKind::Strikethrough}, {"del", SpanKind::Strikethrough}, {"strike", SpanKind::Strikethrough},
                                                                    {"code", SpanKind::Code}, {"kbd", SpanKind::Code}, {"tt", SpanKind::Code}, {"a", SpanKind::Link}};
                static const std::set<std::string> ignored{"span", "u", "ins", "mark", "small", "big", "sub", "sup", "font", "abbr", "cite", "q", "label"};
                if (tag.name == "br")
                {
                    spans().push_back({SpanKind::LineBreak, {}, {}, {}, false, {}});
                    return true;
                }
                if (tag.name == "img" && !tag.closing)
                {
                    Span image{SpanKind::Image, {}, tag.attribute("src"), tag.attribute("title"), false, {}};
                    if (const std::string alt = tag.attribute("alt"); !alt.empty())
                        image.children.push_back({SpanKind::Text, alt, {}, {}, false, {}});
                    if (const std::string width = tag.attribute("width"); !width.empty() && width.size() <= 5 && std::ranges::all_of(width, [](char c) { return c >= '0' && c <= '9'; }))
                        image.width = std::stoi(width);
                    spans().push_back(std::move(image));
                    return true;
                }
                if (ignored.contains(tag.name))
                    return true;
                const auto style = styles.find(tag.name);
                if (style == styles.end())
                    return false;
                if (!tag.closing)
                    open({style->second, {}, tag.attribute("href"), tag.attribute("title"), false, {}}, tag.name);
                else if (!tags_.empty() && tags_.back() == tag.name)
                    closeSpan();
                return true;
            }

            void closeBlock()
            {
                open_.clear();
                tags_.clear();
                paragraph_ = nullptr;
                Block& block = *blocks_.back();
                if (!block.spans.empty() && block.spans.back().kind == SpanKind::Text)
                    while (!block.spans.back().text.empty() && block.spans.back().text.back() == ' ')
                        block.spans.back().text.pop_back();
                if (block.kind == BlockKind::Table)
                    for (const auto& row : block.children)
                        block.columns = std::max(block.columns, static_cast<unsigned>(row.children.size()));
                blocks_.pop_back();
            }
            /// Whether a block of a kind is open that the HTML has opened itself.
            [[nodiscard]] bool isOpen(BlockKind kind, std::size_t base) const
            {
                return std::any_of(blocks_.begin() + static_cast<std::ptrdiff_t>(base), blocks_.end(), [kind](const Block* block) { return block->kind == kind; });
            }
            /// Closes blocks until one of the kind is the innermost, or that one too.
            void closeTo(BlockKind kind, std::size_t base, bool itToo)
            {
                if (!isOpen(kind, base))
                    return;
                while (blocks_.back()->kind != kind)
                    closeBlock();
                if (itToo)
                    closeBlock();
            }

            bool blockTag(const Tag& tag, std::size_t base)
            {
                static const std::map<std::string, BlockKind> kinds{
                    {"p", BlockKind::Paragraph},      {"h1", BlockKind::Heading},     {"h2", BlockKind::Heading},     {"h3", BlockKind::Heading}, {"h4", BlockKind::Heading},
                    {"h5", BlockKind::Heading},       {"h6", BlockKind::Heading},     {"blockquote", BlockKind::Quote}, {"ul", BlockKind::BulletList}, {"ol", BlockKind::OrderedList},
                    {"li", BlockKind::ListItem},      {"table", BlockKind::Table},    {"tr", BlockKind::TableRow},    {"td", BlockKind::TableCell}, {"th", BlockKind::TableCell},
                    {"hr", BlockKind::Rule}};
                static const std::set<std::string> containers{"div", "center", "section", "article", "header", "footer", "main", "nav", "aside", "figure", "figcaption", "details", "summary",
                                                              "caption", "colgroup", "col", "tfoot", "dl", "dt", "dd"};
                if (tag.name == "thead" || tag.name == "tbody")
                {
                    head_ = tag.name == "thead" && !tag.closing;
                    return true;
                }
                if (containers.contains(tag.name))
                {
                    // They only end the paragraph before them.
                    if (blocks_.size() > base && blocks_.back()->kind == BlockKind::Paragraph)
                        closeBlock();
                    paragraph_ = nullptr;
                    return true;
                }
                const auto found = kinds.find(tag.name);
                if (found == kinds.end())
                    return false;
                const BlockKind kind = found->second;
                if (tag.closing)
                {
                    closeTo(kind, base, true);
                    if (kind == BlockKind::Table)
                        head_ = false;
                    return true;
                }
                // Inside of a cell there is only text: other blocks become lines of it.
                if (isOpen(BlockKind::TableCell, base) && kind != BlockKind::TableRow && kind != BlockKind::TableCell)
                {
                    if (!spans().empty())
                        spans().push_back({SpanKind::LineBreak, {}, {}, {}, false, {}});
                    return true;
                }
                if (blocks_.size() > base && (blocks_.back()->kind == BlockKind::Paragraph || blocks_.back()->kind == BlockKind::Heading))
                    closeBlock();
                Block block;
                block.kind = kind;
                switch (kind)
                {
                case BlockKind::Heading: block.level = tag.name[1] - '0'; break;
                case BlockKind::OrderedList: block.start = static_cast<unsigned>(std::max(1, std::atoi(tag.attribute("start").c_str()))); break;
                case BlockKind::ListItem:
                    // An item without </li> ends where the next one of the same list begins.
                    if (blocks_.size() > base && blocks_.back()->kind == BlockKind::ListItem)
                        closeBlock();
                    if (blocks_.size() == base)
                        return true;
                    break;
                case BlockKind::TableRow:
                    if (!isOpen(BlockKind::Table, base))
                        return true;
                    closeTo(BlockKind::Table, base, false);
                    block.header = head_;
                    break;
                case BlockKind::TableCell:
                {
                    if (!isOpen(BlockKind::Table, base))
                        return true;
                    if (isOpen(BlockKind::TableRow, base))
                        closeTo(BlockKind::TableRow, base, false);
                    else
                    {
                        Block row;
                        row.kind = BlockKind::TableRow;
                        open(std::move(row));
                    }
                    block.header = tag.name == "th";
                    const std::string align = foldCase(tag.attribute("align") + tag.attribute("style"));
                    block.align = align.find("right") != std::string::npos ? Align::Right : align.find("center") != std::string::npos ? Align::Center : align.find("left") != std::string::npos ? Align::Left : Align::Default;
                    break;
                }
                default: break;
                }
                paragraph_ = nullptr;
                open(std::move(block));
                if (kind == BlockKind::Rule)
                    closeBlock();
                return true;
            }

            /// Text between tags: blanks and line breaks count as one blank, and none at the start of a block.
            void htmlText(std::string_view text)
            {
                std::string out;
                for (const char c : text)
                {
                    if (c != ' ' && c != '\t' && c != '\n' && c != '\r')
                        out += c;
                    else if (out.empty() || out.back() != ' ')
                        out += ' ';
                }
                const Block& block = *blocks_.back();
                const bool holdsText = block.kind == BlockKind::Paragraph || block.kind == BlockKind::Heading || block.kind == BlockKind::TableCell;
                const bool atStart = open_.empty() && (holdsText ? block.spans.empty() : paragraph_ == nullptr);
                if (atStart && !out.empty() && out.front() == ' ')
                    out.erase(0, 1);
                if (out.empty() || (block.kind == BlockKind::Table || block.kind == BlockKind::TableRow))
                    return;
                append(decoded(out));
            }

            void readHtml()
            {
                const std::string text = std::move(html_);
                const std::string lower = foldCase(text);
                const std::size_t base = blocks_.size();
                head_ = false;
                std::size_t textStart = 0;
                for (std::size_t at = 0; at < text.size();)
                {
                    if (text[at] != '<')
                    {
                        ++at;
                        continue;
                    }
                    if (text.compare(at, 4, "<!--") == 0 || text.compare(at, 2, "<!") == 0 || text.compare(at, 2, "<?") == 0)
                    {
                        htmlText(std::string_view(text).substr(textStart, at - textStart));
                        const bool comment = text.compare(at, 4, "<!--") == 0;
                        const auto end = text.find(comment ? "-->" : ">", at);
                        at = end == std::string::npos ? text.size() : end + (comment ? 3 : 1);
                        textStart = at;
                        continue;
                    }
                    const auto tag = readTag(text, at);
                    if (!tag)
                    {
                        ++at;
                        continue;
                    }
                    const std::string_view before = std::string_view(text).substr(textStart, at - textStart);
                    if (!tag->closing && (tag->name == "pre" || tag->name == "script" || tag->name == "style"))
                    {
                        htmlText(before);
                        const auto end = lower.find("</" + tag->name, tag->end);
                        if (tag->name == "pre")
                            preformatted(std::string_view(text).substr(tag->end, end == std::string::npos ? std::string::npos : end - tag->end), base);
                        const auto close = end == std::string::npos ? std::string::npos : text.find('>', end);
                        at = close == std::string::npos ? text.size() : close + 1;
                        textStart = at;
                        continue;
                    }
                    if (!before.empty())
                        htmlText(before);
                    textStart = blockTag(*tag, base) || inlineTag(*tag) ? tag->end : at; // an unknown tag stays text
                    at = tag->end;
                }
                htmlText(std::string_view(text).substr(std::min(textStart, text.size())));
                while (blocks_.size() > base)
                    closeBlock();
                open_.clear();
                tags_.clear();
                paragraph_ = nullptr;
                head_ = false;
            }

            /// The contents of <pre>: a block of code without the tags in it.
            void preformatted(std::string_view content, std::size_t base)
            {
                if (blocks_.size() > base && (blocks_.back()->kind == BlockKind::Paragraph || blocks_.back()->kind == BlockKind::Heading))
                    closeBlock();
                std::string code;
                for (std::size_t at = 0; at < content.size();)
                {
                    if (const auto tag = readTag(content, at); tag && (tag->name == "code" || tag->name == "span" || tag->name == "b" || tag->name == "i"))
                        at = tag->end;
                    else
                        code += content[at++];
                }
                code = decoded(code);
                if (!code.empty() && code.front() == '\n')
                    code.erase(0, 1);
                while (!code.empty() && code.back() == '\n')
                    code.pop_back();
                if (blocks_.back()->kind == BlockKind::TableCell)
                {
                    spans().push_back({SpanKind::Code, code, {}, {}, false, {}});
                    return;
                }
                Block block;
                block.kind = BlockKind::CodeBlock;
                block.text = std::move(code);
                paragraph_ = nullptr;
                blocks_.back()->children.push_back(std::move(block));
            }

            /// Where the next span goes: into the innermost open span, else into the block.
            std::vector<Span>& spans()
            {
                if (!open_.empty())
                    return open_.back()->children;
                Block& block = *blocks_.back();
                if (block.kind == BlockKind::Paragraph || block.kind == BlockKind::Heading || block.kind == BlockKind::TableCell)
                    return block.spans;
                // The text of an item of a tight list has no paragraph of its own in md4c; it gets one here.
                if (paragraph_ == nullptr)
                {
                    Block paragraph;
                    paragraph.kind = BlockKind::Paragraph;
                    block.children.push_back(std::move(paragraph));
                    paragraph_ = &block.children.back();
                }
                return paragraph_->spans;
            }

            /// @p isLiteral says that the first sign stands for itself and is no part of a mark.
            void append(std::string_view value, bool isLiteral = false)
            {
                // The text of a code span is the text of the span itself.
                if (!open_.empty() && open_.back()->kind == SpanKind::Code)
                {
                    open_.back()->text += value;
                    return;
                }
                auto& target = spans();
                if (target.empty() || target.back().kind != SpanKind::Text)
                    target.push_back({SpanKind::Text, {}, {}, {}, false, {}});
                if (isLiteral)
                    target.back().literal.push_back(target.back().text.size());
                target.back().text += value;
            }

            Block document_;
            std::vector<Block*> blocks_; ///< the open blocks, the innermost last
            std::vector<Span*> open_;    ///< the open spans of the innermost block
            std::vector<std::string> tags_; ///< for each of them the HTML tag that opened it, or nothing
            std::string html_;           ///< the block of HTML that is being read
            bool inHtml_ = false;
            Block* paragraph_ = nullptr; ///< the paragraph made for loose text of the innermost block
            bool head_ = false;
        };

        std::string_view trimmed(std::string_view text)
        {
            while (!text.empty() && text.front() == ' ')
                text.remove_prefix(1);
            while (!text.empty() && text.back() == ' ')
                text.remove_suffix(1);
            return text;
        }

        /// md4c takes "![[file.png]]" for text, because "![" begins an image. Such text becomes an embedded link here, but not "!\[[file.png]]".
        void findEmbeds(std::vector<Span>& spans)
        {
            for (std::size_t i = 0; i < spans.size(); ++i)
            {
                if (spans[i].kind != SpanKind::Text)
                {
                    if (spans[i].kind == SpanKind::Image)
                        for (auto& each : spans[i].children)
                            each.literal.clear();
                    else if (spans[i].kind != SpanKind::Code)
                        findEmbeds(spans[i].children);
                    continue;
                }
                const std::string text = spans[i].text;
                const auto literal = std::exchange(spans[i].literal, {});
                const auto isMark = [&literal](std::size_t at, std::size_t size) {
                    const auto next = std::ranges::lower_bound(literal, at);
                    return next == literal.end() || *next >= at + size;
                };
                const auto closing = [&](std::size_t from) {
                    auto at = text.find("]]", from);
                    while (at != std::string::npos && !isMark(at, 2))
                        at = text.find("]]", at + 1);
                    return at;
                };
                std::size_t open = text.find("![["), close = std::string::npos;
                std::string_view content;
                for (; open != std::string::npos; open = text.find("![[", open + 3)) // "![[]]" is none, but there can be others behind it
                {
                    if (!isMark(open, 3))
                        continue;
                    close = closing(open + 3);
                    content = std::string_view(text).substr(open + 3, close == std::string::npos ? close : close - open - 3);
                    if (close == std::string::npos || (!trimmed(content.substr(0, content.find('|'))).empty() && content.find('[') == std::string_view::npos))
                        break;
                }
                if (open == std::string::npos || close == std::string::npos)
                    continue;
                const auto bar = content.find('|');
                Span embed;
                embed.kind = SpanKind::WikiLink;
                embed.embed = true;
                embed.target = std::string(trimmed(content.substr(0, bar)));
                const std::string label(trimmed(bar == std::string_view::npos ? content : content.substr(bar + 1)));
                embed.children.push_back({SpanKind::Text, label, {}, {}, false, {}});
                std::vector<Span> parts;
                if (open > 0)
                    parts.push_back({SpanKind::Text, text.substr(0, open), {}, {}, false, {}});
                parts.push_back(std::move(embed));
                if (close + 2 < text.size())
                {
                    parts.push_back({SpanKind::Text, text.substr(close + 2), {}, {}, false, {}}); // looked at in the next round
                    for (const std::size_t at : literal)
                        if (at >= close + 2)
                            parts.back().literal.push_back(at - close - 2);
                }
                const auto count = static_cast<std::ptrdiff_t>(parts.size());
                spans.erase(spans.begin() + static_cast<std::ptrdiff_t>(i));
                spans.insert(spans.begin() + static_cast<std::ptrdiff_t>(i), std::make_move_iterator(parts.begin()), std::make_move_iterator(parts.end()));
                i += static_cast<std::size_t>(count) - (close + 2 < text.size() ? 2 : 1);
            }
        }

        void findEmbeds(Block& block)
        {
            findEmbeds(block.spans);
            for (auto& child : block.children)
                findEmbeds(child);
        }

        /// Takes the width from the end of what is written for a picture: "name|300", "name|300x200", or "300" alone if that is
        /// @p enough. The height follows from the picture. 0 if there is none.
        int takeWidth(std::string& label, bool enough)
        {
            const auto bar = label.rfind('|');
            if (bar == std::string::npos && !enough)
                return 0;
            const std::string_view size = trimmed(std::string_view(label).substr(bar == std::string::npos ? 0 : bar + 1));
            const auto isNumber = [](std::string_view text) { return !text.empty() && text.size() <= 5 && std::ranges::all_of(text, [](char c) { return c >= '0' && c <= '9'; }); };
            const auto cross = size.find('x');
            if (!isNumber(size.substr(0, cross)) || (cross != std::string_view::npos && !isNumber(size.substr(cross + 1))))
                return 0;
            const int width = std::stoi(std::string(size.substr(0, cross)));
            label = bar == std::string::npos ? std::string() : std::string(trimmed(std::string_view(label).substr(0, bar)));
            return width;
        }

        void findWidths(std::vector<Span>& spans)
        {
            for (auto& span : spans)
            {
                const bool embed = span.kind == SpanKind::WikiLink && span.embed;
                if (span.kind != SpanKind::Image && !embed)
                {
                    findWidths(span.children);
                    continue;
                }
                if (span.width > 0) // of HTML
                    continue;
                std::string label = plainText(span.children);
                span.width = takeWidth(label, embed && label != span.target);
                if (span.width == 0)
                    continue;
                if (label.empty() && embed)
                    label = span.target;
                span.children.clear();
                if (!label.empty())
                    span.children.push_back({SpanKind::Text, label, {}, {}, false, {}});
            }
        }

        void findWidths(Block& block)
        {
            findWidths(block.spans);
            for (auto& child : block.children)
                findWidths(child);
        }

        void collectText(const std::vector<Span>& spans, std::string& out)
        {
            for (const auto& span : spans)
            {
                switch (span.kind)
                {
                case SpanKind::Text:
                case SpanKind::Code: out += span.text; break;
                case SpanKind::LineBreak:
                case SpanKind::SoftBreak: out += ' '; break;
                default: collectText(span.children, out); break;
                }
            }
        }

        void collectTargets(const std::vector<Span>& spans, const std::function<bool(const Span&)>& meant, std::vector<std::string>& found)
        {
            for (const auto& span : spans)
            {
                if (meant(span))
                    found.push_back(span.target);
                collectTargets(span.children, meant, found);
            }
        }
        void collectTargets(const Block& block, const std::function<bool(const Span&)>& meant, std::vector<std::string>& found)
        {
            collectTargets(block.spans, meant, found);
            for (const auto& child : block.children)
                collectTargets(child, meant, found);
        }

        void collectHeadings(const Block& block, std::vector<Heading>& out, std::size_t& last)
        {
            if (block.place.offset != SourcePlace::UNKNOWN)
                last = std::max(last, block.place.offset);
            if (block.kind == BlockKind::Heading)
                out.push_back({block.level, plainText(block.spans), last});
            for (const auto& child : block.children)
                collectHeadings(child, out, last);
        }
    }

    Block parse(std::string_view markdown)
    {
        const auto plain = withoutRawLinks(markdown);
        const std::string_view source = plain ? std::string_view(*plain) : markdown;
        Builder builder(source, markdown);
        MD_PARSER parser{};
        parser.flags = MD_DIALECT_GITHUB | MD_FLAG_WIKILINKS;
        parser.enter_block = [](MD_BLOCKTYPE type, void* detail, void* user) {
            static_cast<Builder*>(user)->enterBlock(type, detail);
            return 0;
        };
        parser.leave_block = [](MD_BLOCKTYPE type, void*, void* user) {
            static_cast<Builder*>(user)->leaveBlock(type);
            return 0;
        };
        parser.enter_span = [](MD_SPANTYPE type, void* detail, void* user) {
            static_cast<Builder*>(user)->enterSpan(type, detail);
            return 0;
        };
        parser.leave_span = [](MD_SPANTYPE, void*, void* user) {
            static_cast<Builder*>(user)->leaveSpan();
            return 0;
        };
        parser.text = [](MD_TEXTTYPE type, const MD_CHAR* text, MD_SIZE size, void* user) {
            static_cast<Builder*>(user)->text(type, std::string_view(text, size));
            return 0;
        };
        md_parse(source.data(), static_cast<MD_SIZE>(source.size()), &parser, &builder);
        Block document = builder.finish();
        findEmbeds(document);
        findWidths(document);
        return document;
    }

    std::map<std::size_t, std::string> placesOfTargets(std::string_view markdown, std::string_view mark, std::string_view inTarget, const std::function<bool(const Span&)>& meant)
    {
        // The parser does not tell places. So each mark gets its number behind it, and those that come back in targets count: the
        // text is parsed once, however many there are. The bracket at its end is there for what follows, which can begin with a "_" or be an
        // address: the parser looks at the sign before.
        constexpr char LAST = '{';
        std::vector<std::size_t> places;
        for (auto at = markdown.find(mark); at != std::string_view::npos; at = markdown.find(mark, at + mark.size()))
            places.push_back(at);
        if (places.empty())
            return {};
        std::string sign = "q";
        while (markdown.find(sign) != std::string_view::npos)
            sign += "zq";
        std::string numbered;
        std::size_t done = 0;
        for (std::size_t i = 0; i < places.size(); ++i)
        {
            const std::size_t end = places[i] + mark.size();
            numbered.append(markdown, done, end - done).append(sign).append(std::to_string(i)).append(sign).append(1, LAST);
            done = end;
        }
        numbered.append(markdown, done);

        std::vector<std::string> targets;
        collectTargets(parse(numbered), meant, targets);
        const std::string before = std::string(inTarget) + sign;
        std::map<std::size_t, std::string> right;
        for (const auto& target : targets)
            if (startsWith(target, before))
                if (const auto end = target.find(sign, before.size()); end != std::string::npos)
                    right.emplace(places[static_cast<std::size_t>(std::stoull(target.substr(before.size(), end - before.size())))], target.substr(std::min(target.size(), end + sign.size() + 1)));
        return right;
    }

    std::string plainText(const std::vector<Span>& spans)
    {
        std::string out;
        collectText(spans, out);
        return out;
    }

    std::vector<Heading> outline(const Block& document)
    {
        std::vector<Heading> headings;
        std::size_t last = 0;
        collectHeadings(document, headings, last);
        return headings;
    }

    std::optional<std::size_t> findHeading(const std::vector<Heading>& headings, std::string_view wanted)
    {
        const auto find = [&headings](std::string_view text, std::size_t from) -> std::optional<std::size_t> {
            const std::string key = foldCase(linkableHeading(text));
            for (std::size_t i = from; !key.empty() && i < headings.size(); ++i)
                if (foldCase(linkableHeading(headings[i].text)) == key)
                    return i;
            return std::nullopt;
        };
        if (const auto whole = find(wanted, 0); whole || wanted.find('#') == std::string_view::npos)
            return whole;
        std::optional<std::size_t> found;
        for (const auto& part : split(wanted, '#'))
            if (found = find(part, found ? *found + 1 : 0); !found)
                return std::nullopt;
        return found;
    }

    std::vector<std::string> headingAnchors(const std::vector<Heading>& headings)
    {
        std::vector<std::string> anchors;
        std::set<std::string> taken;
        for (const auto& heading : headings)
        {
            std::string name;
            for (const char c : foldCase(heading.text))
            {
                if (c == ' ')
                    name += '-';
                else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || static_cast<unsigned char>(c) >= 0x80)
                    name += c;
            }
            std::string unique = name;
            for (int i = 1; !taken.insert(unique).second; ++i)
                unique = name + "-" + std::to_string(i);
            anchors.push_back(unique);
        }
        return anchors;
    }
}
