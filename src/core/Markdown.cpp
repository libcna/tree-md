#include "core/Markdown.hpp"

#include <cstdlib>

#include <md4c.h>

namespace treemd::md
{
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
            Builder() { blocks_.push_back(&document_); }

            Block finish() { return std::move(document_); }

            void enterBlock(MD_BLOCKTYPE type, void* detail)
            {
                paragraph_ = nullptr;
                if (type == MD_BLOCK_DOC)
                    return;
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
                case MD_BLOCK_HTML: block.kind = BlockKind::CodeBlock; break; // not produced with MD_FLAG_NOHTML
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
                auto& siblings = blocks_.back()->children;
                siblings.push_back(std::move(block));
                blocks_.push_back(&siblings.back());
            }

            void leaveBlock(MD_BLOCKTYPE type)
            {
                paragraph_ = nullptr;
                if (type == MD_BLOCK_DOC || type == MD_BLOCK_THEAD || type == MD_BLOCK_TBODY)
                    return;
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
                    span.kind = SpanKind::WikiLink;
                    span.target = attribute(static_cast<MD_SPAN_WIKILINK_DETAIL*>(detail)->target);
                    break;
                default: span.kind = SpanKind::Emphasis; break; // spans of extensions that are not switched on
                }
                auto& siblings = spans();
                siblings.push_back(std::move(span));
                open_.push_back(&siblings.back());
            }

            void leaveSpan()
            {
                if (!open_.empty())
                    open_.pop_back();
            }

            void text(MD_TEXTTYPE type, std::string_view value)
            {
                Block& block = *blocks_.back();
                if (block.kind == BlockKind::CodeBlock)
                {
                    block.text += value;
                    return;
                }
                switch (type)
                {
                case MD_TEXT_BR: spans().push_back({SpanKind::LineBreak, {}, {}, {}, false, {}}); break;
                case MD_TEXT_SOFTBR: spans().push_back({SpanKind::SoftBreak, {}, {}, {}, false, {}}); break;
                case MD_TEXT_NULLCHAR: append("\uFFFD"); break;
                case MD_TEXT_ENTITY: append(entity(value)); break;
                default: append(value); break;
                }
            }

        private:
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

            void append(std::string_view value)
            {
                // The text of a code span is the text of the span itself.
                if (!open_.empty() && open_.back()->kind == SpanKind::Code)
                {
                    open_.back()->text += value;
                    return;
                }
                auto& target = spans();
                if (!target.empty() && target.back().kind == SpanKind::Text)
                    target.back().text += value;
                else
                    target.push_back({SpanKind::Text, std::string(value), {}, {}, false, {}});
            }

            Block document_;
            std::vector<Block*> blocks_; ///< the open blocks, the innermost last
            std::vector<Span*> open_;    ///< the open spans of the innermost block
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

        /// md4c takes "![[file.png]]" for text, because "![" begins an image. Such text becomes an embedded link here.
        void findEmbeds(std::vector<Span>& spans)
        {
            for (std::size_t i = 0; i < spans.size(); ++i)
            {
                if (spans[i].kind != SpanKind::Text)
                {
                    if (spans[i].kind != SpanKind::Code && spans[i].kind != SpanKind::Image)
                        findEmbeds(spans[i].children);
                    continue;
                }
                const std::string text = spans[i].text;
                const auto open = text.find("![[");
                const auto close = open == std::string::npos ? std::string::npos : text.find("]]", open + 3);
                if (close == std::string::npos)
                    continue;
                const std::string_view content = std::string_view(text).substr(open + 3, close - open - 3);
                const auto bar = content.find('|');
                Span embed;
                embed.kind = SpanKind::WikiLink;
                embed.embed = true;
                embed.target = std::string(trimmed(content.substr(0, bar)));
                if (embed.target.empty() || content.find('[') != std::string_view::npos)
                    continue;
                const std::string label(trimmed(bar == std::string_view::npos ? content : content.substr(bar + 1)));
                embed.children.push_back({SpanKind::Text, label, {}, {}, false, {}});
                std::vector<Span> parts;
                if (open > 0)
                    parts.push_back({SpanKind::Text, text.substr(0, open), {}, {}, false, {}});
                parts.push_back(std::move(embed));
                if (close + 2 < text.size())
                    parts.push_back({SpanKind::Text, text.substr(close + 2), {}, {}, false, {}}); // looked at in the next round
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

        void collectHeadings(const Block& block, std::vector<Heading>& out)
        {
            if (block.kind == BlockKind::Heading)
                out.push_back({block.level, plainText(block.spans)});
            for (const auto& child : block.children)
                collectHeadings(child, out);
        }
    }

    Block parse(std::string_view markdown)
    {
        Builder builder;
        MD_PARSER parser{};
        parser.flags = MD_DIALECT_GITHUB | MD_FLAG_WIKILINKS | MD_FLAG_NOHTML;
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
        md_parse(markdown.data(), static_cast<MD_SIZE>(markdown.size()), &parser, &builder);
        Block document = builder.finish();
        findEmbeds(document);
        return document;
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
        collectHeadings(document, headings);
        return headings;
    }
}
