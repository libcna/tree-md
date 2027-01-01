#include "treemd/ui/MarkdownView.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <limits>
#include <utility>

#include <QAbstractTextDocumentLayout>
#include <QApplication>
#include <QContextMenuEvent>
#include <QHBoxLayout>
#include <QHelpEvent>
#include <QMenu>
#include <QPainter>
#include <QScrollBar>
#include <QTextBlock>
#include <QTextTable>
#include <QToolTip>
#include <QWheelEvent>

#include "treemd/core/CodeColors.hpp"
#include "treemd/core/EmojiText.hpp"
#include "treemd/core/Markdown.hpp"
#include "treemd/core/MarkdownEdit.hpp"
#include "treemd/core/Picture.hpp"
#include "treemd/ui/Clipboard.hpp"
#include "treemd/ui/Look.hpp"
#include "treemd/ui/WebPictures.hpp"

namespace treemd::ui
{
    using core::md::Block;
    using core::md::Span;
    using core::md::SpanKind;

    namespace
    {
        constexpr std::size_t MOST_COLOURED = 20'000; ///< bytes of a block of code
        constexpr double STILL = 4;                   ///< how far the mouse moves in a click that is not meant as dragging
        constexpr double BESIDE_PICTURES = 48;        ///< that a picture is narrower than the view at least
        constexpr int LINK = QTextFormat::UserProperty + 1; ///< the property of letters that are a link: its number in the part
        constexpr char16_t BREAK = 0x2028;            ///< ends a line inside of a paragraph
        constexpr char16_t NOTHING = 0x200B;          ///< a letter that is not seen, for a paragraph that stands for something else

        double headingSize(int level, double size)
        {
            static constexpr double factors[] = {1.85, 1.5, 1.25, 1.1, 1.0, 0.95};
            return std::round(size * factors[std::clamp(level, 1, 6) - 1]);
        }

        bool isPicture(const std::filesystem::path& file)
        {
            if (!core::picture::hasPictureName(file.filename().string()))
                return false;
            // It is read at once while the text is shown, so it must be an ordinary file of a size that can be read.
            std::error_code error;
            if (std::filesystem::symlink_status(file, error).type() != std::filesystem::file_type::regular)
                return false;
            const auto size = std::filesystem::file_size(file, error);
            return !error && size <= 64ULL * 1024 * 1024;
        }

        /// How a text is shown in the document. Every sign keeps its place, but those that mean something else to Qt become others:
        /// what would begin a new paragraph only breaks the line. The text itself is in Line::text.
        QString shownAs(QString text)
        {
            for (QChar& c : text)
                if (c == QChar::LineSeparator || c == QChar::ParagraphSeparator)
                    c = QChar(0x200B); // markdown does not know them, so nothing is seen of them
                else if (c == u'\n' || c == u'\r')
                    c = BREAK;
                else if (c.unicode() == 0xFDD0 || c.unicode() == 0xFDD1 || c == QChar::ObjectReplacementCharacter) // signs of Qt itself
                    c = QChar::ReplacementCharacter;
            return text;
        }

        /// How high a line of letters is, exactly and as Qt makes it: that is in whole pixels.
        struct LineHeight
        {
            double exact = 0, shown = 0;
            [[nodiscard]] double whole() const { return std::ceil(exact); }
        };
        LineHeight lineHeight(double size, bool isCode)
        {
            const auto heightAt = [isCode](int pixels) {
                QFont font = QApplication::font();
                if (isCode)
                    font.setFamily(monospaceFamily());
                font.setPixelSize(pixels);
                return QFontMetricsF(font).height();
            };
            static std::map<std::pair<int, bool>, LineHeight> known;
            const auto [at, isNew] = known.try_emplace({static_cast<int>(size), isCode});
            if (isNew)
                at->second = {heightAt(1000) / 1000 * size, std::ceil(heightAt(std::max(1, static_cast<int>(size))))};
            return at->second;
        }

        /// A line of a label: from its upper edge to the line on which the letters stand, and as a whole.
        struct LabelHeight
        {
            double base = 0, whole = 0;
        };
        LabelHeight labelHeight(double size)
        {
            const double capitals = std::floor(0.729 * size + 0.75), below = std::floor(0.236 * size + 0.75);
            return {capitals + below, capitals + 2 * below};
        }

        QFont fontOf(double size)
        {
            QFont font = QApplication::font();
            font.setPixelSize(std::max(1, static_cast<int>(size)));
            return font;
        }

        /// How wide a paragraph is if its lines are not broken.
        double naturalWidth(const QTextBlock& block)
        {
            QTextLayout layout(block.text(), block.charFormat().font());
            layout.setFormats(block.textFormats());
            QTextOption option;
            option.setWrapMode(QTextOption::NoWrap);
            layout.setTextOption(option);
            double width = 0;
            layout.beginLayout();
            for (QTextLine line = layout.createLine(); line.isValid(); line = layout.createLine())
            {
                line.setLineWidth(1e6);
                width = std::max(width, line.naturalTextWidth());
            }
            layout.endLayout();
            return std::ceil(width);
        }

        // The room in the cell of a table. A line is at the right side and below each cell, and at the left and above the table.
        int cellBeside() { return px(9); }
        int cellAbove() { return px(4); }

        /// The blocks for which the owner of the view is asked; see Callbacks::replace.
        bool canBeReplaced(const core::md::Block& block)
        {
            return block.kind == core::md::BlockKind::CodeBlock || (block.kind == core::md::BlockKind::Paragraph && std::ranges::any_of(block.spans, [](const core::md::Span& span) { return span.kind == core::md::SpanKind::WikiLink && span.embed; }));
        }

        bool isWordLetter(const QString& text, int at)
        {
            char32_t c = text[at].unicode();
            if (text[at].isHighSurrogate() && at + 1 < text.size())
                c = QChar::surrogateToUcs4(text[at], text[at + 1]);
            return c == U'_' || QChar::isLetter(c) || QChar::isMark(c) || QChar::isDigit(c);
        }
    }

    // --- making the document ------------------------------------------------------------------------------------------------

    /// Writes a block of markdown into the document. What stands below each other there has its distances from the paragraphs, what
    /// is painted around them is noted as marks.
    class MarkdownView::Builder
    {
    public:
        /// Writes behind the paragraph at whose end @p cursor is.
        Builder(MarkdownView& view, Part& part, QTextCursor cursor) : view_(view), part_(part), cursor_(std::move(cursor)) {}
        void write()
        {
            Column page = column(px(10));
            const core::md::Block& block = part_.block;
            if (block.kind == core::md::BlockKind::Document && block.children.empty())
                label("This note has no text yet.", page);
            else
                addBlock(block, page, view_.look_.fontSize);
            part_.tail = gap_;
            part_.trailing = trailing_;
        }

    private:
        struct Style
        {
            bool bold = false, italic = false, strike = false, code = false;
            double size = 14;
            QColor color;
            int link = -1; ///< its number, if the text is a link
        };
        /// Blocks below each other, with room between them.
        struct Column
        {
            double spacing = 0;
            const char* between = "\n\n"; ///< its texts when they are copied
            int texts = 0;                ///< that were there before it
            bool isEmpty = true;
        };
        [[nodiscard]] Column column(double spacing, const char* between = "\n\n") const { return {spacing, between, texts_, true}; }
        /// Something more comes into a column.
        void next(Column& into)
        {
            if (!std::exchange(into.isEmpty, false))
                gap_ += into.spacing;
            if (texts_ > into.texts)
                between_ = into.between;
        }

        /// Begins a mark around what comes now.
        std::size_t open(Mark mark)
        {
            mark.first = static_cast<int>(part_.lines.size());
            mark.above = -gap_;
            part_.marks.push_back(std::move(mark));
            opened_.push_back(part_.marks.size() - 1);
            return part_.marks.size() - 1;
        }
        /// Ends it. Something has to be in it.
        void close(std::size_t number)
        {
            Mark& mark = part_.marks[number];
            if (mark.first == static_cast<int>(part_.lines.size()))
                blank(1);
            mark.last = last_;
            mark.below = gap_;
        }

        /// Something new comes, with @p inside between its upper edge and its first paragraph. The room that it needs above it; the
        /// first one of a part gets it from joinParts().
        double begin(double inside = 0)
        {
            const double gap = std::exchange(gap_, 0);
            for (const std::size_t each : opened_)
                part_.marks[each].above += gap + inside;
            opened_.clear();
            if (std::exchange(isBegun_, true))
                return std::max(0.0, gap - trailing_);
            part_.head = gap + inside;
            return 0;
        }
        void paragraph(QTextBlockFormat format, const QTextCharFormat& letters, Line line, double trailing)
        {
            format.setTopMargin(begin());
            format.setLeftMargin(left_);
            format.setRightMargin(right_);
            format.setAlignment(alignment_);
            if (std::exchange(isCellNew_, false))
            {
                cursor_.setBlockFormat(format);
                cursor_.setBlockCharFormat(letters);
            }
            else
                cursor_.insertBlock(format, letters);
            last_ = static_cast<int>(part_.lines.size());
            part_.lines.push_back(std::move(line));
            trailing_ = trailing;
        }
        /// A paragraph that only takes room.
        void blank(double height)
        {
            QTextBlockFormat format;
            format.setLineHeight(height, QTextBlockFormat::FixedHeight);
            QTextCharFormat small;
            small.setProperty(QTextFormat::FontPixelSize, 1);
            Line line;
            line.height = height;
            paragraph(format, small, line, 0);
            cursor_.insertText(QChar(NOTHING), small); // an empty one before a table would be hidden
        }
        /// A text about the note. It is no part of it, so it cannot be selected.
        void label(const std::string& text, Column& into)
        {
            next(into);
            const double size = std::round(letterSize());
            QTextCharFormat format;
            format.setFontFamilies(QApplication::font().families());
            format.setProperty(QTextFormat::FontPixelSize, static_cast<int>(size));
            format.setForeground(theme().dim);
            Line line;
            line.low = labelHeight(size).whole - lineHeight(size, false).shown;
            paragraph({}, format, line, -line.low);
            cursor_.insertText(shownAs(qs(text)), format);
        }

        void addBlocks(const std::vector<core::md::Block>& blocks, Column& into, double size)
        {
            for (const auto& block : blocks)
                addBlock(block, into, size);
        }

        void addBlock(const core::md::Block& block, Column& into, double size)
        {
            Style style;
            style.size = size;
            style.color = view_.look_.text;
            switch (block.kind)
            {
            case core::md::BlockKind::Paragraph:
                if (!addReplacement(block, into, size))
                    addInline(block.spans, into, style);
                break;
            case core::md::BlockKind::Heading:
            {
                style.bold = true;
                style.size = headingSize(block.level, size);
                style.color = view_.look_.headings[static_cast<std::size_t>(std::clamp(block.level, 1, 6) - 1)];
                next(into);
                const bool hasRule = block.level <= 2;
                const double margin = hasRule ? 8 : 4;
                if (&block == &part_.block)
                    part_.margin = margin;
                gap_ += margin;
                Mark rule;
                rule.kind = Mark::Kind::HeadingRule;
                rule.left = left_;
                const auto mark = hasRule ? open(rule) : 0;
                Column inside = column(0);
                addInline(block.spans, inside, style);
                if (!hasRule)
                    break;
                gap_ += px(4) + 1;
                close(mark);
                break;
            }
            case core::md::BlockKind::Quote:
            {
                next(into);
                Mark bar;
                bar.kind = Mark::Kind::QuoteBar;
                bar.left = left_;
                bar.width = 3;
                const auto mark = open(bar);
                const double inner = bar.width + px(12);
                gap_ += px(1);
                left_ += inner;
                Column inside = column(px(8));
                addBlocks(block.children, inside, size);
                left_ -= inner;
                if (!inside.isEmpty)
                    gap_ += px(1);
                close(mark);
                break;
            }
            case core::md::BlockKind::BulletList:
            case core::md::BlockKind::OrderedList: list(block, into, size); break;
            case core::md::BlockKind::CodeBlock:
                if (!addReplacement(block, into, size))
                    codeBlock(block, into, size);
                break;
            case core::md::BlockKind::Rule:
            {
                next(into);
                Mark line;
                line.kind = Mark::Kind::Rule;
                line.left = left_;
                const auto mark = open(line);
                blank(3);
                close(mark);
                break;
            }
            case core::md::BlockKind::Table: table(block, into, size); break;
            default: addBlocks(block.children, into, size); break;
            }
        }

        /// Shows what the owner of the view gives in place of a block. Returns whether there is anything.
        bool addReplacement(const core::md::Block& block, Column& into, double size)
        {
            if (isReplacing_ || !canBeReplaced(block) || !view_.callbacks_.replace)
                return false;
            const auto other = view_.callbacks_.replace(block);
            if (!other)
                return false;
            const auto known = std::ranges::find(view_.replaced_, block, &std::pair<Block, Block>::first);
            if (known != view_.replaced_.end())
                known->second = *other;
            else
                view_.replaced_.emplace_back(block, *other);
            isReplacing_ = true;
            addBlock(*other, into, size);
            isReplacing_ = false;
            return true;
        }

        void codeBlock(const core::md::Block& block, Column& into, double size)
        {
            next(into);
            Mark box;
            box.kind = Mark::Kind::CodeBox;
            box.left = left_;
            box.text = block.text;
            box.info = block.info;
            const auto mark = open(box);
            const double beside = 1 + px(10), above = 1 + px(8);
            gap_ += above;
            left_ += beside;
            right_ += beside;
            Style style;
            style.code = true;
            style.size = std::round(size * 0.93);
            const std::string& code = block.text;
            // A block that somebody pastes a whole file into would need too many pieces.
            const auto pieces = code.size() <= MOST_COLOURED ? core::code::colour(code, core::code::languageOf(block.info)) : std::vector<core::code::Piece>{{0, code.size(), core::code::Kind::Plain}};
            for (const auto& piece : pieces)
            {
                style.color = view_.look_.syntax[static_cast<std::size_t>(piece.kind)];
                pieces_.push_back({qs(std::string_view(code).substr(piece.begin, piece.end - piece.begin)), formatOf(style), style.size, true});
            }
            if (pieces_.empty())
                pieces_.push_back({QString(), formatOf(style), style.size, true});
            Column inside = column(0);
            endFlow(inside, 2);
            left_ -= beside;
            right_ -= beside;
            gap_ += above;
            close(mark);
        }

        void list(const core::md::Block& block, Column& into, double size)
        {
            next(into);
            const bool isOrdered = block.kind == core::md::BlockKind::OrderedList;
            Column rows = column(block.tight ? 3 : 8, "\n");
            left_ += 6;
            unsigned number = block.start;
            for (const auto& item : block.children)
            {
                next(rows);
                Mark marker;
                double height = 0;
                if (item.task)
                {
                    marker.kind = Mark::Kind::CheckBox;
                    marker.checked = item.checked;
                    marker.taskOffset = item.taskOffset;
                    marker.width = height = view_.style()->pixelMetric(QStyle::PM_IndicatorWidth);
                }
                else
                {
                    marker.kind = Mark::Kind::Label;
                    marker.text = isOrdered ? std::to_string(number) + "." : "•";
                    marker.size = size;
                    marker.width = std::max(size * (isOrdered ? 1.7 : 0.9), QFontMetricsF(fontOf(size)).horizontalAdvance(qs(marker.text)));
                    height = labelHeight(size).whole;
                }
                ++number;
                marker.left = left_;
                const double beside = marker.width + 6;
                const auto mark = open(marker);
                left_ += beside;
                Column content = column(4, "\n");
                addBlocks(item.children, content, size);
                if (part_.marks[mark].first == static_cast<int>(part_.lines.size()))
                    blank(height);
                left_ -= beside;
                close(mark);
                // One line of text is not as high as the box or the number before it.
                if (const auto& line = part_.lines.back(); part_.marks[mark].first == last_ && line.isText)
                    gap_ += std::max(0.0, height - lineHeight(size, false).whole());
            }
            left_ -= 6;
        }

        void table(const core::md::Block& block, Column& into, double size)
        {
            std::size_t columns = 0;
            for (const auto& row : block.children)
                columns = std::max(columns, row.children.size());
            next(into);
            if (columns == 0)
                return;
            Table made;
            made.left = left_;
            made.wanted.resize(columns);
            QTextTableFormat format;
            format.setBorder(0);
            format.setBorderStyle(QTextFrameFormat::BorderStyle_None);
            format.setCellSpacing(0);
            format.setCellPadding(0);
            format.setLeftMargin(left_ + 1);
            format.setTopMargin(begin(1 + cellAbove()) + 1);
            QTextTable* const grid = cursor_.insertTable(static_cast<int>(block.children.size()), static_cast<int>(columns), format);
            made.grid = grid;
            made.first = static_cast<int>(part_.lines.size());

            const double left = std::exchange(left_, 0), right = std::exchange(right_, 0);
            bool hasCells = false;
            for (std::size_t r = 0; r < block.children.size(); ++r)
            {
                const auto& row = block.children[r];
                auto& numbers = made.cells.emplace_back();
                for (std::size_t c = 0; c < columns; ++c)
                {
                    const QTextTableCell cell = grid->cellAt(static_cast<int>(r), static_cast<int>(c));
                    cursor_ = cell.firstCursorPosition();
                    isCellNew_ = true;
                    gap_ = trailing_ = 0;
                    const int first = static_cast<int>(part_.lines.size());
                    if (c < row.children.size())
                    {
                        const auto& content = row.children[c];
                        Style style;
                        style.size = size;
                        style.color = view_.look_.text;
                        style.bold = content.header;
                        if (content.header)
                            made.headers = static_cast<int>(r) + 1;
                        // An empty cell keeps its place among the others when they are copied.
                        if (c > 0)
                            between_ = (texts_ > textsBefore_ ? std::string() : between_) + "\t";
                        else if (hasCells)
                            between_ = "\n";
                        hasCells = true;
                        textsBefore_ = texts_;
                        alignment_ = content.align == core::md::Align::Right ? Qt::AlignRight : content.align == core::md::Align::Center ? Qt::AlignHCenter : Qt::AlignLeft;
                        Column inside = column(0);
                        addInline(content.spans, inside, style);
                        numbers.push_back(first);
                        // A long text is given a width, so that it wraps and the table does not leave the page.
                        double width = size * 24;
                        if (core::md::plainText(content.spans).size() <= 48)
                        {
                            width = 0;
                            QTextBlock paragraph = cell.firstCursorPosition().block();
                            for (int i = first; i < static_cast<int>(part_.lines.size()); ++i, paragraph = paragraph.next())
                                if (part_.lines[static_cast<std::size_t>(i)].height == 0)
                                    width = std::max(width, naturalWidth(paragraph));
                            for (std::size_t i = 0; i < part_.marks.size(); ++i)
                                if (part_.marks[i].kind == Mark::Kind::Picture && part_.marks[i].first >= first)
                                    made.pictures.push_back({c, i});
                            width += 2 * cellBeside() + 1;
                        }
                        made.wanted[c] = std::max(made.wanted[c], std::ceil(width));
                    }
                    if (first == static_cast<int>(part_.lines.size()))
                        part_.lines.emplace_back();
                    isCellNew_ = false;
                    QTextTableCellFormat room;
                    room.setLeftPadding(cellBeside());
                    room.setRightPadding(cellBeside() + 1);
                    room.setTopPadding(cellAbove());
                    room.setBottomPadding(std::max(0.0, cellAbove() + 1 + gap_ - trailing_));
                    grid->cellAt(static_cast<int>(r), static_cast<int>(c)).setFormat(room);
                }
            }
            alignment_ = Qt::AlignLeft;
            left_ = left;
            right_ = right;
            last_ = made.last = static_cast<int>(part_.lines.size()) - 1;
            // Behind a table there is always a paragraph; Qt hides it as long as it is empty.
            part_.lines.emplace_back();
            cursor_.setPosition(grid->lastPosition() + 1);
            gap_ = trailing_ = 0;
            view_.setWidths(part_, made);
            part_.tables.push_back(std::move(made));
        }

        // --- inside of a paragraph ---

        QTextCharFormat formatOf(const Style& style) const
        {
            QTextCharFormat format;
            QStringList families = QApplication::font().families();
            if (style.code)
                families.prepend(monospaceFamily());
            format.setFontFamilies(families);
            format.setProperty(QTextFormat::FontPixelSize, static_cast<int>(style.size));
            format.setFontWeight(style.bold ? QFont::Bold : QFont::Normal);
            format.setFontItalic(style.italic);
            format.setFontStrikeOut(style.strike);
            format.setForeground(style.color);
            if (style.link >= 0)
                format.setProperty(LINK, style.link);
            return format;
        }

        /// The spans as paragraphs of text, with pictures between them.
        void addInline(const std::vector<core::md::Span>& spans, Column& into, const Style& style)
        {
            walk(spans, style, into);
            endFlow(into);
        }

        /// Ends the paragraph: what comes next stands below it.
        void endFlow(Column& into, double spacing = 3)
        {
            if (pieces_.empty())
                return;
            next(into);
            LineHeight height;
            for (const auto& piece : pieces_)
            {
                const LineHeight each = lineHeight(piece.size, piece.isCode);
                height = {std::max(height.exact, each.exact), std::max(height.shown, each.shown)};
            }
            Line line;
            line.isText = true;
            for (const auto& piece : pieces_)
                line.text += piece.text;
            line.gap = between_;
            line.low = height.whole() - height.shown;
            QTextBlockFormat format;
            format.setLineHeight(height.exact + spacing - height.shown, QTextBlockFormat::LineDistanceHeight);
            paragraph(format, pieces_.front().format, line, height.exact + spacing - height.whole());
            for (const auto& piece : pieces_)
                cursor_.insertText(shownAs(piece.text), piece.format);
            pieces_.clear();
            ++texts_;
        }

        void walk(const std::vector<core::md::Span>& spans, const Style& style, Column& into)
        {
            for (const auto& span : spans)
            {
                Style inner = style;
                switch (span.kind)
                {
                case SpanKind::Text: addText(span.text, style); break;
                case SpanKind::Code:
                    inner.code = true;
                    if (inner.link < 0)
                        inner.color = view_.look_.code;
                    addText(span.text, inner);
                    break;
                case SpanKind::Emphasis:
                    inner.italic = true;
                    walk(span.children, inner, into);
                    break;
                case SpanKind::Strong:
                    inner.bold = true;
                    walk(span.children, inner, into);
                    break;
                case SpanKind::Strikethrough:
                    inner.strike = true;
                    walk(span.children, inner, into);
                    break;
                case SpanKind::LineBreak: addText("\n", style); break;
                case SpanKind::SoftBreak: addText(" ", style); break;
                case SpanKind::Link:
                    inner.color = view_.look_.link;
                    inner.link = addLink(span.target);
                    if (span.children.empty())
                        addText(span.target, inner);
                    else
                        walk(span.children, inner, into);
                    break;
                case SpanKind::Image:
                {
                    const auto file = view_.resolveFile(span.target);
                    if (file && isPicture(*file))
                    {
                        addPicture(*file, span.target, span.width, inner, into);
                        break;
                    }
                    const std::string alt = core::md::plainText(span.children);
                    if (!core::web::isAddress(span.target) || !addWebPicture(span.target, span.width, alt, inner, into))
                        addPictureLink(span.target, alt, inner);
                    break;
                }
                case SpanKind::WikiLink: addWikiLink(span, inner, into); break;
                }
            }
        }

        void addWikiLink(const Span& span, Style style, Column& into)
        {
            const std::string text = core::md::plainText(span.children);
            if (span.embed)
            {
                const auto file = view_.resolveFile("attachment:" + span.target);
                if (file && isPicture(*file))
                    return addPicture(*file, "attachment:" + span.target, span.width, style, into);
                // A note that is not shown in place, as in the cell of a table, is a link.
                if (file || (core::looksLikeFile(span.target) && view_.lookUp(span.target, span.from).state == Target::State::Missing))
                {
                    style.color = file ? view_.look_.link : view_.look_.missing;
                    style.link = addLink("attachment:" + span.target, file ? file->string() : "No attachment of this name");
                    return addText(text.empty() ? span.target : text, style);
                }
            }
            const Target target = view_.lookUp(span.target, span.from);
            style.color = target.state == Target::State::Missing ? view_.look_.missing : view_.look_.link;
            Link link;
            link.tip = target.state == Target::State::Missing     ? "No note of this title yet; click to create it"
                       : target.state == Target::State::Ambiguous ? "Several notes have this title"
                                                                  : std::string();
            link.click = [&view = view_, name = span.target, from = span.from](bool newTab) {
                if (view.callbacks_.openWikiLink)
                    std::function(view.callbacks_.openWikiLink)(name, from, newTab); // which may be the end of the view
            };
            link.toNote = target.state != Target::State::Missing;
            part_.links.push_back(std::move(link));
            style.link = static_cast<int>(part_.links.size()) - 1;
            // A link by UUID without a text of its own shows the title of its note.
            const bool isBare = text.empty() || text == span.target;
            addText(isBare && !target.title.empty() ? target.title : (text.empty() ? span.target : text), style);
        }

        /// A link to an address. Its number.
        int addLink(const std::string& address) { return addLink(address, address); }
        int addLink(const std::string& address, const std::string& tip)
        {
            part_.links.push_back({[&view = view_, address](bool) {
                                       if (view.callbacks_.openLink)
                                           std::function(view.callbacks_.openLink)(address); // which may be the end of the view
                                   },
                                   tip});
            return static_cast<int>(part_.links.size()) - 1;
        }

        void addText(const std::string& content, const Style& style)
        {
            for (const auto& piece : core::splitEmoji(content))
            {
                Style shown = style;
                if (style.code)
                    shown.size = std::round(style.size * 0.93);
                const bool isColored = piece.emoji && !colorEmojiFamily().isEmpty();
                if (isColored)
                    shown.bold = shown.italic = shown.strike = shown.code = false;
                QTextCharFormat format = formatOf(shown);
                if (isColored)
                {
                    // An em of this font is less for Qt than one of letters.
                    format.setFontFamilies(QStringList{colorEmojiFamily()} + QApplication::font().families());
                    format.setProperty(QTextFormat::FontPixelSize, static_cast<int>(std::lround(shown.size * 1.04)));
                }
                pieces_.push_back({qs(piece.text), format, shown.size, shown.code});
            }
        }

        // --- pictures ---

        void addPicture(const std::filesystem::path& file, const std::string& target, int chosen, const Style& style, Column& into)
        {
            endFlow(into);
            std::string reason;
            const Drawn* const drawn = view_.draw(file, reason);
            if (drawn == nullptr)
                return label("The picture " + file.filename().string() + " cannot be shown." + reason, into);
            addImage(drawn->image, drawn->width, target, chosen, style, into);
        }

        void addImage(const QImage& image, double width, const std::string& target, int chosen, const Style& style, Column& into)
        {
            next(into);
            Mark mark;
            mark.kind = Mark::Kind::Picture;
            mark.target = target;
            mark.image = image;
            mark.ownWidth = width;
            mark.chosen = chosen;
            if (style.link >= 0)
                mark.link = part_.links[static_cast<std::size_t>(style.link)];
            const double height = view_.heightOf(mark);
            const auto number = open(std::move(mark));
            blank(height);
            close(number);
        }

        /// What stands for a picture that cannot be shown.
        void addPictureLink(const std::string& address, const std::string& alt, Style style)
        {
            style.color = view_.look_.link;
            style.link = addLink(address);
            addText(alt.empty() ? address : alt, style);
        }

        /// A picture from the web, or a link to it until it is there. False if none shall be loaded.
        bool addWebPicture(const std::string& address, int chosen, const std::string& alt, const Style& style, Column& into)
        {
            const auto picture = view_.callbacks_.webPicture ? view_.callbacks_.webPicture(address) : nullptr;
            if (!picture)
                return false;
            endFlow(into);
            next(into);
            Column inside = column(0);
            if (picture->state() == WebPicture::State::Shown)
                addImage(picture->image(), picture->width(), address, chosen, style, inside);
            else
            {
                addPictureLink(address, alt, style);
                endFlow(inside);
                label(picture->state() == WebPicture::State::Loading ? "The picture is loading…" : "The picture cannot be shown. " + picture->error(), inside);
            }
            part_.kept.push_back(picture); // so that it is loaded
            if (picture->state() == WebPicture::State::Loading)
                part_.kept.push_back(picture->watch([&view = view_, part = &part_] { view.remake(*part); }));
            return true;
        }

        MarkdownView& view_;
        Part& part_;
        QTextCursor cursor_;
        double left_ = 0, right_ = 0;            ///< of the paragraphs, from the edges of the text
        double gap_ = 0;                         ///< the room that is wanted between the last paragraph and the next one
        double trailing_ = 0;                    ///< how much of it Qt leaves by itself
        bool isBegun_ = false;                   ///< the part has something
        bool isReplacing_ = false;               ///< what comes is what the owner of the view gives in place of a block
        std::vector<std::size_t> opened_;        ///< marks that wait for their first paragraph
        int last_ = 0;                           ///< the last paragraph that shows something
        bool isCellNew_ = false;                 ///< the paragraph of the cell is there and has nothing in it
        Qt::Alignment alignment_ = Qt::AlignLeft;
        struct Piece
        {
            QString text;
            QTextCharFormat format;
            double size = 14; ///< of the letters around it, which an emoji does not have
            bool isCode = false;
        };
        std::vector<Piece> pieces_;              ///< of the paragraph that is not written yet
        std::string between_ = "\n\n";           ///< the last text and the next one
        int texts_ = 0, textsBefore_ = 0;
    };

    MarkdownView::MarkdownView()
    {
        setClass(this, "md-view");
        setReadOnly(true);
        setTextInteractionFlags(Qt::NoTextInteraction); // selecting goes its own ways, see placeAt()
        setFocusPolicy(Qt::StrongFocus);
        setAttribute(Qt::WA_InputMethodEnabled, false);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        verticalScrollBar()->setSingleStep(px(13)); // the wheel moves by three of them
        viewport()->setMouseTracking(true);
        document()->setUndoRedoEnabled(false);
        document()->setDocumentMargin(0);
        QTextOption option = document()->defaultTextOption();
        option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
        option.setTabStopDistance(8 * QFontMetricsF(QFont(monospaceFamily())).horizontalAdvance(' '));
        document()->setDefaultTextOption(option);
        // The first and the last paragraph are the room above and below the text; the parts stand between them.
        QTextCursor cursor(document());
        for (int i = 0; i < 2; ++i)
        {
            QTextCharFormat small;
            small.setProperty(QTextFormat::FontPixelSize, 1);
            QTextBlockFormat format;
            format.setLineHeight(1, QTextBlockFormat::FixedHeight);
            i == 0 ? cursor.setBlockFormat(format) : cursor.insertBlock(format);
            cursor.insertText(QChar(NOTHING), small);
        }
        moveCursor(QTextCursor::Start); // QTextEdit scrolls to its cursor when it is shown for the first time
        setEdges();

        buttons_ = new QWidget(viewport());
        buttons_->setCursor(Qt::ArrowCursor);
        auto* const line = new QHBoxLayout(buttons_);
        line->setContentsMargins(0, 0, 0, 0);
        line->setSpacing(4);
        const auto add = [this, line](const char* text, void (MarkdownView::*action)(const std::string&, const std::string&)) {
            auto* const made = button(text, [this, action] {
                if (codePart_ != nullptr)
                    (this->*action)(std::string(codePart_->marks[codeMark_].info), std::string(codePart_->marks[codeMark_].text));
            });
            setClass(made, "md-copy small");
            made->setFocusPolicy(Qt::NoFocus);
            line->addWidget(made);
            return made;
        };
        run_ = add("Run", &MarkdownView::runCode);
        copy_ = add("Copy", &MarkdownView::copyCode);
        buttons_->hide();

        tick_.setSingleShot(true);
        tick_.setInterval(40);
        QObject::connect(&tick_, &QTimer::timeout, this, [this] { scrollOn(); });
    }

    MarkdownView::~MarkdownView() = default;

    void MarkdownView::showWhole(const QMargins& around)
    {
        whole_ = around;
        setFocusPolicy(Qt::ClickFocus);
        setFrameShape(QFrame::NoFrame);
        setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        QObject::connect(document()->documentLayout(), &QAbstractTextDocumentLayout::documentSizeChanged, this, [this](const QSizeF& size) { setFixedHeight(static_cast<int>(std::ceil(size.height()))); });
        setEdges();
        setFixedHeight(static_cast<int>(std::ceil(contentHeight())));
    }

    void MarkdownView::setMarkdown(std::string_view markdown)
    {
        if (markdown == markdown_ && !parts_.empty())
            return;
        markdown_ = std::string(markdown);
        std::vector<core::md::Block> blocks = std::move(core::md::parse(markdown_).children);
        if (blocks.empty())
            blocks.emplace_back(); // says that there is no text
        std::size_t before = 0, after = 0;
        while (before < blocks.size() && before < parts_.size() && blocks[before] == parts_[before]->block)
            ++before;
        while (after < blocks.size() - before && after < parts_.size() - before && blocks[blocks.size() - 1 - after] == parts_[parts_.size() - 1 - after]->block)
            ++after;
        // What stays is the same, but may be at another place of the source.
        for (std::size_t i = 0; i < before; ++i)
            parts_[i]->block = std::move(blocks[i]);
        for (std::size_t i = 1; i <= after; ++i)
            parts_[parts_.size() - i]->block = std::move(blocks[blocks.size() - i]);
        replaceParts(before, parts_.size() - after, {std::make_move_iterator(blocks.begin() + static_cast<std::ptrdiff_t>(before)), std::make_move_iterator(blocks.end() - static_cast<std::ptrdiff_t>(after))});
    }

    void MarkdownView::reset()
    {
        markdown_.clear();
        targets_.clear();
        files_.clear();
        replaced_.clear();
        replaceParts(0, parts_.size(), {});
    }

    void MarkdownView::renderAgain()
    {
        targets_.clear();
        files_.clear();
        replaced_.clear();
        for (const auto& part : parts_)
            part->kept.clear(); // a picture that could not be loaded is tried again
        std::vector<core::md::Block> blocks = std::move(core::md::parse(markdown_).children);
        if (blocks.empty())
            blocks.emplace_back();
        replaceParts(0, parts_.size(), std::move(blocks));
    }

    void MarkdownView::refreshLinks()
    {
        const bool same = std::ranges::all_of(targets_, [this](const auto& each) { return callbacks_.lookUp && callbacks_.lookUp(each.first.first, each.first.second) == each.second; }) &&
                          std::ranges::all_of(files_, [this](const auto& each) { return callbacks_.resolveFile && callbacks_.resolveFile(each.first) == each.second; });
        if (!same)
            return renderAgain();
        refreshReplaced();
    }

    void MarkdownView::refreshReplaced()
    {
        // What stands in the places of blocks can have come or gone, too: a note may be there now. Only blocks that show something else
        // are made anew, so that the page stays as it is around them.
        std::vector<std::pair<core::md::Block, bool>> looked;
        const std::function<bool(const core::md::Block&)> isOld = [&](const Block& block) {
            bool old = false;
            if (canBeReplaced(block) && callbacks_.replace)
            {
                auto known = std::ranges::find(looked, block, &std::pair<Block, bool>::first);
                if (known == looked.end())
                {
                    const auto shown = std::ranges::find(replaced_, block, &std::pair<Block, Block>::first);
                    const auto now = callbacks_.replace(block);
                    if (shown == replaced_.end() && !now)
                        return false; // as nearly all blocks of code; they have no children
                    looked.emplace_back(block, shown == replaced_.end() ? now.has_value() : now != shown->second);
                    known = looked.end() - 1;
                }
                old = known->second;
            }
            for (const auto& child : block.children)
                old = isOld(child) || old;
            return old;
        };
        std::vector<const Part*> old;
        for (const auto& part : parts_)
            if (isOld(part->block))
                old.push_back(part.get());
        std::erase_if(replaced_, [&](const auto& each) { // of texts that are gone, and what is made anew
            const auto known = std::ranges::find(looked, each.first, &std::pair<Block, bool>::first);
            return known == looked.end() || known->second;
        });
        for (const Part* part : old)
            remake(*part);
    }

    void MarkdownView::remake(const Part& part)
    {
        const auto at = std::ranges::find_if(parts_, [&part](const auto& each) { return each.get() == &part; });
        if (at == parts_.end())
            return;
        const auto number = static_cast<std::size_t>(at - parts_.begin());
        replaceParts(number, number + 1, {part.block});
    }

    void MarkdownView::replaceParts(std::size_t from, std::size_t to, std::vector<core::md::Block> blocks)
    {
        select({});
        anchor_ = {};
        held_ = false;
        tick_.stop();
        pressed_ = {};
        codePart_ = nullptr;
        buttons_->hide();

        // What is in sight stays where it is if only something above it changes.
        QScrollBar* const bar = verticalScrollBar();
        const int value = bar->value();
        const std::optional<double> below = value > 0 && to < parts_.size() && topOf(*parts_[to]) <= value ? std::optional(topOf(*parts_[to])) : std::nullopt;

        const auto startOf = [this](std::size_t part) { return part < parts_.size() ? blockOf(*parts_[part], 0).position() : document()->lastBlock().position(); };
        QTextCursor cursor(document());
        cursor.beginEditBlock();
        if (const int start = startOf(from), end = startOf(to); start < end)
        {
            // From the end of the paragraph before them to that of their last one: the beginning of a table is what ends the paragraph
            // before it, so that something has to be left which ends it.
            const QTextBlock before = document()->findBlock(start).previous();
            const QTextBlockFormat format = before.blockFormat();
            const QTextCharFormat letters = before.charFormat();
            const int number = before.blockNumber();
            cursor.setPosition(before.position() + before.length() - 1);
            cursor.setPosition(end - 1, QTextCursor::KeepAnchor);
            cursor.removeSelectedText();
            QTextCursor left(document()->findBlockByNumber(number)); // an empty one took over how the last one was
            if (left.blockFormat() != format)
                left.setBlockFormat(format);
            if (left.blockCharFormat() != letters)
                left.setBlockCharFormat(letters);
        }
        // The new parts are made while the old ones are still there, so that pictures which both of them show are not loaded again.
        std::vector<std::unique_ptr<Part>> made;
        int number = from == 0 ? 1 : parts_[from - 1]->first + static_cast<int>(parts_[from - 1]->lines.size());
        for (auto& block : blocks)
        {
            auto part = std::make_unique<Part>();
            part->block = std::move(block);
            part->first = number;
            const QTextBlock before = document()->findBlockByNumber(number - 1);
            cursor.setPosition(before.position() + before.length() - 1);
            Builder(*this, *part, cursor).write();
            number += static_cast<int>(part->lines.size());
            made.push_back(std::move(part));
        }
        const std::size_t behind = from + made.size();
        std::vector<std::unique_ptr<Part>> old(std::make_move_iterator(parts_.begin() + static_cast<std::ptrdiff_t>(from)), std::make_move_iterator(parts_.begin() + static_cast<std::ptrdiff_t>(to)));
        parts_.erase(parts_.begin() + static_cast<std::ptrdiff_t>(from), parts_.begin() + static_cast<std::ptrdiff_t>(to));
        parts_.insert(parts_.begin() + static_cast<std::ptrdiff_t>(from), std::make_move_iterator(made.begin()), std::make_move_iterator(made.end()));
        for (std::size_t i = behind; i < parts_.size(); ++i)
        {
            parts_[i]->first = number;
            number += static_cast<int>(parts_[i]->lines.size());
        }
        Q_ASSERT(number + 1 == document()->blockCount());
        joinParts(from, behind);
        setEdges();
        cursor.endEditBlock();
        old.clear();

        for (auto& [file, drawn] : drawn_)
            drawn.isUsed = false;
        if (!drawn_.empty())
            for (const auto& part : parts_)
                for (const auto& mark : part->marks)
                    for (auto& [file, drawn] : drawn_)
                        drawn.isUsed = drawn.isUsed || (!mark.image.isNull() && mark.image.cacheKey() == drawn.image.cacheKey());
        std::erase_if(drawn_, [](const auto& each) { return !each.second.isUsed; });

        settle(below ? value + static_cast<int>(std::lround(topOf(*parts_[behind]) - *below)) : value);
        if (viewport()->underMouse())
            look(viewport()->mapFromGlobal(QCursor::pos()));
        viewport()->update();
    }

    void MarkdownView::joinParts(std::size_t from, std::size_t to)
    {
        const Part* before = nullptr;
        for (std::size_t i = from; i > 0 && before == nullptr; --i)
            if (!parts_[i - 1]->lines.empty())
                before = parts_[i - 1].get();
        for (std::size_t i = from; i < parts_.size(); ++i)
        {
            Part& part = *parts_[i];
            if (part.lines.empty())
                continue;
            const double gap = std::max(0.0, part.head + (before != nullptr ? px(10) + before->tail - before->trailing : 0));
            if (QTextTable* const grid = part.tables.empty() || part.tables.front().first != 0 ? nullptr : part.tables.front().grid.get())
            {
                QTextTableFormat format = grid->format();
                format.setTopMargin(std::max(0.0, gap - cellAbove()));
                if (format != grid->format())
                    grid->setFormat(format);
            }
            else if (QTextCursor cursor(blockOf(part, 0)); cursor.blockFormat().topMargin() != gap)
            {
                QTextBlockFormat format;
                format.setTopMargin(gap);
                cursor.mergeBlockFormat(format);
            }
            if (i >= to)
                return;
            before = &part;
        }
    }

    void MarkdownView::setHeight(const QTextBlock& block, double height)
    {
        if (block.blockFormat().lineHeight() == height)
            return;
        QTextBlockFormat format;
        format.setLineHeight(height, QTextBlockFormat::FixedHeight);
        QTextCursor(block).mergeBlockFormat(format);
    }

    void MarkdownView::setEdges()
    {
        around_ = whole_.value_or(QMargins(px(20), px(14), px(20), px(28)));
        QTextFrameFormat frame = document()->rootFrame()->frameFormat();
        if (frame.leftMargin() != around_.left() || frame.rightMargin() != around_.right())
        {
            frame.setLeftMargin(around_.left());
            frame.setRightMargin(around_.right());
            document()->rootFrame()->setFrameFormat(frame);
        }
        const Part* last = nullptr;
        for (std::size_t i = parts_.size(); i > 0 && last == nullptr; --i)
            if (!parts_[i - 1]->lines.empty())
                last = parts_[i - 1].get();
        setHeight(document()->firstBlock(), std::max(1, around_.top()));
        setHeight(document()->lastBlock(), std::max(1.0, around_.bottom() + (last != nullptr ? last->tail - last->trailing : 0)));
    }

    void MarkdownView::settle(int value)
    {
        const int hidden = std::max(0, qRound(contentHeight()) - viewport()->height()); // as Qt does it
        if (whole_)
            return;
        verticalScrollBar()->setRange(0, hidden);
        verticalScrollBar()->setValue(value);
    }

    MarkdownView::Target MarkdownView::lookUp(const std::string& target, const std::string& from)
    {
        if (!callbacks_.lookUp)
            return {};
        return targets_[{target, from}] = callbacks_.lookUp(target, from);
    }

    std::optional<std::filesystem::path> MarkdownView::resolveFile(const std::string& source)
    {
        if (!callbacks_.resolveFile)
            return std::nullopt;
        return files_[source] = callbacks_.resolveFile(source);
    }

    const MarkdownView::Drawn* MarkdownView::draw(const std::filesystem::path& file, std::string& reason)
    {
        // Reading takes a while, and the paragraph is made anew with every letter that is typed into it.
        std::error_code error;
        const auto changed = std::filesystem::last_write_time(file, error);
        const auto size = std::filesystem::file_size(file, error);
        Drawn& drawn = drawn_[file];
        if (!drawn.image.isNull() && drawn.changed == changed && drawn.size == size)
            return &drawn;
        drawn = {changed, size, {}, 0, true};
        std::ifstream in(file, std::ios::binary);
        const std::string bytes(std::istreambuf_iterator<char>(in), {});
        const auto format = core::picture::formatOf(bytes);
        if (format == core::picture::Format::WebP || format == core::picture::Format::Svg)
            try
            {
                const auto pixels = core::picture::decode(bytes);
                drawn.image = imageOf(pixels);
                drawn.width = pixels.width / pixels.scale;
            }
            catch (const std::exception& failure)
            {
                reason = std::string(" ") + failure.what();
            }
        else
        {
            drawn.image = QImage::fromData(QByteArrayView(bytes));
            drawn.width = drawn.image.width();
        }
        return drawn.image.isNull() ? nullptr : &drawn;
    }

    MarkdownView::Look MarkdownView::lookOf(const core::Settings& settings)
    {
        Look look;
        look.fontSize = std::round(settings.previewFontSize * settings.scale / 100.0);
        look.text = settings.dark ? "#dfe3e8" : "#1f2328";
        look.link = settings.dark ? "#79b0f2" : "#1c5fb0";
        look.missing = settings.dark ? "#f0a070" : "#b4541a";
        look.code = settings.dark ? "#f0a0c0" : "#8a2c52";
        look.codeBlock = settings.dark ? "#d5dae1" : "#24292f";
        look.selection = settings.dark ? "#2d5380" : "#b5d3f7";
        // Plain, keyword, type, string, number, comment, directive, name, added, removed. All have a contrast of 4.5 or
        // more to the background of a block.
        constexpr std::array<const char*, 10> LIGHT{"#24292f", "#a0269b", "#0b6e8a", "#1a6b2e", "#a34a00", "#66707b", "#8a5a00", "#0a4fa3", "#1a6b2e", "#b3261e"};
        constexpr std::array<const char*, 10> DARK{"#d5dae1", "#e08bdc", "#6cc7dc", "#93cf8e", "#e8a868", "#97a1ac", "#d9b768", "#82b4f5", "#93cf8e", "#f1948c"};
        for (std::size_t i = 0; i < look.syntax.size(); ++i)
            look.syntax[i] = (settings.dark ? DARK : LIGHT)[i];
        for (std::size_t i = 0; i < look.headings.size(); ++i)
            look.headings[i] = QColor(qs((settings.dark ? settings.darkHeadingColors : settings.headingColors)[i]));
        return look;
    }

    void MarkdownView::setLook(const Look& look)
    {
        if (look == look_ && scale_ == scaleFactor())
            return;
        look_ = look;
        scale_ = scaleFactor();
        const int small = std::max(1, px(11)); // as the rule of this class has it
        for (QPushButton* each : {run_, copy_})
        {
            each->setFixedSize(static_cast<int>(std::ceil(QFontMetricsF(fontOf(small)).horizontalAdvance(each->text()))) + 2 * px(7), static_cast<int>(labelHeight(small).whole) + 2 * px(2));
        }
        if (!parts_.empty())
            renderAgain();
        else
            setEdges();
    }

    // --- sizes that depend on the width of the page -----------------------------------------------------------------------------

    double MarkdownView::fitted(const Mark& picture) const
    {
        // The bar is always reckoned with: a picture that got smaller because of the bar could make it needless.
        const int page = whole_ ? viewport()->width() : width() - 2 * frameWidth() - verticalScrollBar()->sizeHint().width();
        const double room = page - BESIDE_PICTURES, wanted = picture.chosen > 0 ? picture.chosen : picture.ownWidth;
        return room > 40 ? std::min(wanted, room) : wanted;
    }

    double MarkdownView::heightOf(const Mark& picture) const { return std::max(1.0, std::round(fitted(picture) * picture.image.height() / std::max(1, picture.image.width()))); }

    void MarkdownView::setWidths(const Part& part, const Table& table) const
    {
        if (table.grid == nullptr)
            return;
        // Without enough room all columns get narrower by the same, as long as each of them can.
        std::vector<double> widths = table.wanted;
        for (const auto& [column, mark] : table.pictures)
            widths[column] = std::max(widths[column], std::ceil(fitted(part.marks[mark])) + 2 * cellBeside() + 1);
        std::vector<std::size_t> open;
        double extra = -1; // the line at the left
        for (std::size_t i = 0; i < widths.size(); ++i)
        {
            extra -= widths[i];
            open.push_back(i);
        }
        extra += viewport()->width() - around_.left() - around_.right() - table.left;
        const double least = 2 * cellBeside() + 1;
        while (extra <= -1 && !open.empty())
        {
            const double portion = std::min(-1.0, std::trunc(extra / static_cast<double>(open.size())));
            std::vector<std::size_t> still;
            for (const std::size_t i : open)
            {
                if (extra > -1)
                    break;
                const double change = std::clamp(least - widths[i], portion, 0.0);
                widths[i] += change;
                extra -= change;
                if (change == portion)
                    still.push_back(i);
            }
            open = std::move(still);
        }
        QList<QTextLength> lengths;
        for (const double width : widths)
            lengths.append(QTextLength(QTextLength::FixedLength, width));
        QTextTableFormat format = table.grid->format();
        if (format.columnWidthConstraints() == lengths)
            return;
        format.setColumnWidthConstraints(lengths);
        table.grid->setFormat(format);
    }

    void MarkdownView::fitAll()
    {
        QTextCursor cursor(document());
        cursor.beginEditBlock();
        for (const auto& part : parts_)
        {
            for (const auto& mark : part->marks)
                if (mark.kind == Mark::Kind::Picture)
                {
                    const double height = heightOf(mark);
                    part->lines[static_cast<std::size_t>(mark.first)].height = height;
                    setHeight(blockOf(*part, mark.first), height);
                }
            for (const auto& table : part->tables)
                setWidths(*part, table);
        }
        cursor.endEditBlock();
    }

    void MarkdownView::resizeEvent(QResizeEvent* event)
    {
        QTextEdit::resizeEvent(event);
        const std::pair widths(width(), viewport()->width());
        if (std::exchange(fittedTo_, widths) != widths)
            fitAll();
        placeButtons();
    }

    // --- where what is --------------------------------------------------------------------------------------------------------

    QTextBlock MarkdownView::blockOf(const Part& part, int line) const { return document()->findBlockByNumber(part.first + line); }

    double MarkdownView::topOf(const Part& part, int line) const { return document()->documentLayout()->blockBoundingRect(blockOf(part, line)).top(); }
    double MarkdownView::topOf(const Part& part) const { return part.lines.empty() ? topOf(part, 0) : topOf(part, 0) - part.head + part.margin; }

    double MarkdownView::bottomOf(const Part& part, int line) const
    {
        for (const auto& table : part.tables)
            if (line >= table.first && line <= table.last)
                return bottomOf(table);
        const QRectF box = document()->documentLayout()->blockBoundingRect(blockOf(part, line));
        const Line& what = part.lines[static_cast<std::size_t>(line)];
        return what.height > 0 ? box.top() + what.height : box.bottom() + what.low;
    }

    double MarkdownView::bottomOf(const Table& table) const
    {
        if (table.grid == nullptr)
            return 0;
        // For Qt the room above a table belongs to its height, while its place is that of the letters in the first cell.
        const QRectF box = document()->documentLayout()->frameBoundingRect(table.grid);
        return box.bottom() - table.grid->format().topMargin() - cellAbove();
    }

    double MarkdownView::contentHeight() const
    {
        const auto* const layout = document()->documentLayout();
        (void)layout->blockBoundingRect(document()->lastBlock()); // Qt lays out a long text little by little, but all that it is asked for
        return layout->documentSize().height();
    }

    std::vector<MarkdownView::Anchor> MarkdownView::anchors() const
    {
        std::vector<Anchor> result;
        for (const auto& part : parts_)
            if (const std::size_t offset = part->block.place.offset; !part->lines.empty() && offset != core::md::SourcePlace::UNKNOWN && (result.empty() || offset > result.back().offset))
                result.push_back({offset, topOf(*part)});
        return result;
    }

    std::size_t MarkdownView::partAt(double y) const
    {
        const auto after = std::ranges::partition_point(parts_, [&](const auto& part) { return topOf(*part) <= y; });
        return after == parts_.begin() ? 0 : static_cast<std::size_t>(after - parts_.begin()) - 1;
    }

    QPointF MarkdownView::inText(QPointF place) const { return place + QPointF(horizontalScrollBar()->value(), verticalScrollBar()->value()); }
    QRect MarkdownView::inView(const QRect& box) const { return box.translated(-horizontalScrollBar()->value(), -verticalScrollBar()->value()); }

    QRect MarkdownView::boxOf(const Part& part, const Mark& mark) const
    {
        const double top = topOf(part, mark.first) - mark.above;
        if (mark.kind == Mark::Kind::Picture)
        {
            const QTextBlock block = blockOf(part, mark.first);
            const QTextLine line = block.layout()->lineAt(0);
            const double width = fitted(mark), at = document()->documentLayout()->blockBoundingRect(block).left() + (line.isValid() ? line.cursorToX(0) : 0);
            const Qt::Alignment side = block.blockFormat().alignment();
            return QRectF(at - (side & Qt::AlignRight ? width : side & Qt::AlignHCenter ? width / 2 : 0), std::round(top), width, heightOf(mark)).toRect();
        }
        const double left = around_.left() + mark.left, right = mark.width > 0 ? left + mark.width : viewport()->width() - around_.right();
        const double bottom = mark.kind == Mark::Kind::CheckBox ? top + mark.width : mark.kind == Mark::Kind::Label ? top + labelHeight(mark.size).whole : bottomOf(part, mark.last) + mark.below;
        return QRect(QPoint(qRound(left), qRound(top)), QPoint(qRound(right) - 1, std::max(qRound(top) + 1, qRound(bottom)) - 1));
    }

    std::vector<MarkdownView::ShownPicture> MarkdownView::pictures() const
    {
        std::vector<ShownPicture> result;
        for (const auto& part : parts_)
            for (std::size_t i = 0; i < part->marks.size(); ++i)
                if (part->marks[i].kind == Mark::Kind::Picture)
                    result.push_back({inView(boxOf(*part, part->marks[i])), pictureOf(*part, i)});
        return result;
    }
    std::vector<QRect> MarkdownView::boxesOf(Mark::Kind kind) const
    {
        std::vector<QRect> result;
        for (const auto& part : parts_)
            for (const auto& mark : part->marks)
                if (mark.kind == kind)
                    result.push_back(inView(boxOf(*part, mark)));
        return result;
    }
    std::vector<QRect> MarkdownView::checkBoxes() const { return boxesOf(Mark::Kind::CheckBox); }
    std::vector<QRect> MarkdownView::codeBlocks() const { return boxesOf(Mark::Kind::CodeBox); }

    MarkdownView::Picture MarkdownView::pictureOf(const Part& part, std::size_t mark) const
    {
        const Mark& shown = part.marks[mark];
        Picture result{shown.target, 0, shown.image, shown.ownWidth, shown.chosen};
        // Its number is counted now: what stands before it may have changed since it was made.
        for (const auto& each : parts_)
            for (std::size_t i = 0; i < each->marks.size(); ++i)
            {
                if (each.get() == &part && i == mark)
                    return result;
                if (each->marks[i].kind == Mark::Kind::Picture && each->marks[i].target == shown.target)
                    ++result.number;
            }
        return result;
    }

    MarkdownView::Spot MarkdownView::spotAt(QPoint place) const
    {
        if (parts_.empty())
            return {};
        const QPointF at = inText(place);
        const Part& part = *parts_[partAt(at.y())];
        for (std::size_t i = 0; i < part.marks.size(); ++i)
            if (const auto kind = part.marks[i].kind; (kind == Mark::Kind::Picture || kind == Mark::Kind::CheckBox) && boxOf(part, part.marks[i]).contains(at.toPoint()))
                return {kind == Mark::Kind::Picture ? Spot::Kind::Picture : Spot::Kind::CheckBox, &part, i};
        if (const QTextFormat format = document()->documentLayout()->formatAt(at); format.hasProperty(LINK))
            if (const auto number = static_cast<std::size_t>(format.intProperty(LINK)); number < part.links.size())
                return {Spot::Kind::Link, &part, number};
        return {};
    }

    // --- painting ---------------------------------------------------------------------------------------------------------------

    void MarkdownView::paintEvent(QPaintEvent* event)
    {
        QPainter painter(viewport());
        const QPointF origin = inText(QPointF(0, 0));
        painter.translate(-origin);
        QAbstractTextDocumentLayout::PaintContext context;
        context.palette = palette();
        context.clip = QRectF(event->rect()).translated(origin);
        for (std::size_t i = parts_.empty() ? 0 : partAt(context.clip.top()); i < parts_.size(); ++i)
        {
            const Part& part = *parts_[i];
            if (topOf(part) > context.clip.bottom())
                break;
            paintMarks(painter, part);
            // One selection for each paragraph: one for all would take whole rows of a table.
            for (std::size_t line = 0; line < part.lines.size() && range_.start < range_.end; ++line)
            {
                const QTextBlock block = blockOf(part, static_cast<int>(line));
                const int start = std::max(range_.start, block.position()), end = std::min(range_.end, block.position() + block.length() - 1);
                if (!part.lines[line].isText || start >= end)
                    continue;
                QAbstractTextDocumentLayout::Selection selection;
                selection.cursor = QTextCursor(block);
                selection.cursor.setPosition(start);
                selection.cursor.setPosition(end, QTextCursor::KeepAnchor);
                selection.format.setBackground(look_.selection);
                context.selections.append(selection);
            }
        }
        document()->documentLayout()->draw(&painter, context);
    }

    void MarkdownView::paintMarks(QPainter& painter, const Part& part) const
    {
        const Theme& t = theme();
        for (const auto& table : part.tables) // below the pictures in their cells
            paintTable(painter, part, table);
        for (const auto& mark : part.marks)
        {
            const QRect box = boxOf(part, mark);
            switch (mark.kind)
            {
            case Mark::Kind::CodeBox:
                painter.save();
                painter.setRenderHint(QPainter::Antialiasing);
                painter.setPen(t.line);
                painter.setBrush(t.codeBack);
                painter.drawRoundedRect(QRectF(box).adjusted(0.5, 0.5, -0.5, -0.5), px(4) - 0.5, px(4) - 0.5);
                painter.restore();
                break;
            case Mark::Kind::QuoteBar: painter.fillRect(box, t.quote); break;
            case Mark::Kind::HeadingRule: painter.fillRect(QRect(box.left(), box.bottom(), box.width(), 1), t.line); break;
            case Mark::Kind::Rule: painter.fillRect(QRect(box.left(), box.top(), box.width(), 1), t.boxBorder); break;
            case Mark::Kind::Label:
            {
                const QString text = qs(mark.text);
                painter.setFont(fontOf(mark.size));
                painter.setPen(look_.text);
                const double free = mark.width - QFontMetricsF(painter.font()).horizontalAdvance(text);
                const bool isNumber = text.endsWith('.');
                painter.drawText(QPointF(around_.left() + mark.left + (isNumber ? free : free / 2), box.top() + labelHeight(mark.size).base), text);
                break;
            }
            case Mark::Kind::CheckBox: paint::checkBox(painter, box, mark.checked ? Qt::Checked : Qt::Unchecked, false, true); break;
            case Mark::Kind::Picture:
            {
                // A large one is made smaller only once; one that is made larger is not kept.
                const QSize size = (QSizeF(box.size()) * painter.device()->devicePixelRatioF()).toSize();
                painter.save();
                painter.setRenderHint(QPainter::SmoothPixmapTransform);
                if (size.width() < mark.image.width())
                {
                    if (mark.scaled.size() != size)
                        mark.scaled = QPixmap::fromImage(mark.image.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
                    painter.drawPixmap(box, mark.scaled);
                }
                else
                    painter.drawImage(box, mark.image);
                painter.restore();
                break;
            }
            }
        }
    }

    void MarkdownView::paintTable(QPainter& painter, const Part& part, const Table& table) const
    {
        const Theme& t = theme();
        if (table.grid == nullptr)
            return;
        std::vector<int> x{qRound(around_.left() + table.left + 1)}, y;
        double right = around_.left() + table.left + 1;
        for (const auto& width : table.grid->format().columnWidthConstraints())
            x.push_back(qRound(right += width.rawValue()));
        for (const auto& row : table.cells)
            y.push_back(row.empty() ? 0 : qRound(topOf(part, row.front()) - cellAbove()));
        y.push_back(qRound(bottomOf(table)));
        painter.fillRect(QRect(QPoint(x.front() - 1, y.front() - 1), QPoint(x.back() - 1, y.front() - 1)), t.line);
        painter.fillRect(QRect(QPoint(x.front() - 1, y.front() - 1), QPoint(x.front() - 1, y.back() - 1)), t.line);
        for (std::size_t r = 0; r < table.cells.size(); ++r)
            for (std::size_t c = 0; c < table.cells[r].size(); ++c)
            {
                const QRect box(QPoint(x[c], y[r]), QPoint(x[c + 1] - 1, y[r + 1] - 1));
                painter.fillRect(box, t.line);
                painter.fillRect(box.adjusted(0, 0, -1, -1), static_cast<int>(r) < table.headers ? t.head : t.field);
            }
    }

    // --- the mouse and the keys --------------------------------------------------------------------------------------------------

    void MarkdownView::look(QPoint place)
    {
        const Part* over = nullptr;
        std::size_t number = 0;
        if (!parts_.empty() && viewport()->rect().contains(place))
        {
            const Part& part = *parts_[partAt(inText(place).y())];
            for (std::size_t i = 0; i < part.marks.size(); ++i)
                if (part.marks[i].kind == Mark::Kind::CodeBox && inView(boxOf(part, part.marks[i])).contains(place))
                {
                    over = &part;
                    number = i;
                }
            const auto kind = spotAt(place).kind;
            const Qt::CursorShape shape = kind == Spot::Kind::Link || kind == Spot::Kind::Picture ? Qt::PointingHandCursor : kind == Spot::Kind::None && isOverText(inText(place)) ? Qt::IBeamCursor : Qt::ArrowCursor;
            if (viewport()->cursor().shape() != shape)
                viewport()->setCursor(shape);
        }
        codePart_ = over;
        codeMark_ = number;
        placeButtons();
    }

    void MarkdownView::placeButtons()
    {
        if (codePart_ == nullptr)
            return buttons_->hide();
        const Mark& code = codePart_->marks[codeMark_];
        run_->setVisible(callbacks_.canRun && callbacks_.canRun(code.info));
        buttons_->adjustSize();
        const QRect box = inView(boxOf(*codePart_, code));
        buttons_->move(box.right() + 1 - 4 - buttons_->width(), box.top() + 4);
        buttons_->show();
    }

    void MarkdownView::copyCode(const std::string&, const std::string& code)
    {
        copyToClipboard(code);
        if (callbacks_.codeCopied)
            callbacks_.codeCopied();
    }

    void MarkdownView::runCode(const std::string& info, const std::string& code)
    {
        if (callbacks_.run)
            callbacks_.run(info, code);
    }

    void MarkdownView::scrollContentsBy(int dx, int dy)
    {
        QTextEdit::scrollContentsBy(dx, dy);
        if (viewport()->underMouse())
            look(viewport()->mapFromGlobal(QCursor::pos()));
        else
            placeButtons();
    }

    bool MarkdownView::viewportEvent(QEvent* event)
    {
        if (event->type() == QEvent::ToolTip)
        {
            const auto& help = static_cast<const QHelpEvent&>(*event);
            const Spot spot = spotAt(help.pos());
            const std::string tip = spot.kind == Spot::Kind::Link ? spot.part->links[spot.index].tip : std::string();
            if (tip.empty())
                QToolTip::hideText();
            else // as rich text it is broken into lines
                QToolTip::showText(help.globalPos(), "<qt>" + qs(tip).toHtmlEscaped() + "</qt>", viewport());
            return true;
        }
        if (event->type() == QEvent::Leave)
            look({-1, -1});
        return QTextEdit::viewportEvent(event);
    }

    void MarkdownView::mousePressEvent(QMouseEvent* event)
    {
        dragging_ = false;
        pressed_ = spotAt(event->position().toPoint());
        event->accept();
        if (event->button() != Qt::LeftButton)
            return;
        const QPoint place = event->position().toPoint();
        const bool isNext = sincePress_.isValid() && sincePress_.elapsed() <= QApplication::doubleClickInterval() && (place - pressedAt_).manhattanLength() < QApplication::startDragDistance();
        clicks_ = isNext ? clicks_ + 1 : 1;
        sincePress_.start();
        pressedAt_ = place;
        mouse_ = event->globalPosition().toPoint();
        setFocus(Qt::MouseFocusReason); // the keys mean this text now
        setProperty("isClicked", true); // without the frame of the focus
        update();
        const int at = placeAt(inText(place));
        held_ = at >= 0;
        if (!held_)
            return;
        if (event->modifiers() & Qt::ShiftModifier && clicks_ == 1 && range_.start != range_.end)
        {
            extendTo(mouse_);
            dragging_ = true; // a link below the mouse is not meant
            return;
        }
        unit_ = clicks_ == 2 ? Unit::Word : clicks_ >= 3 ? Unit::Paragraph : Unit::Letter;
        anchor_ = around(at);
        select(anchor_);
    }

    void MarkdownView::focusInEvent(QFocusEvent* event)
    {
        setProperty("isClicked", event->reason() == Qt::MouseFocusReason || (property("isClicked").toBool() && (event->reason() == Qt::ActiveWindowFocusReason || event->reason() == Qt::PopupFocusReason)));
        QTextEdit::focusInEvent(event);
    }

    void MarkdownView::mouseMoveEvent(QMouseEvent* event)
    {
        const QPoint place = event->position().toPoint();
        if (event->buttons() == Qt::NoButton)
            return look(place);
        if (!held_ || !(event->buttons() & Qt::LeftButton))
            return;
        mouse_ = event->globalPosition().toPoint();
        if (!dragging_ && std::hypot(place.x() - pressedAt_.x(), place.y() - pressedAt_.y()) < STILL)
            return;
        dragging_ = true;
        extendTo(mouse_);
        if (!tick_.isActive())
            scrollOn();
    }

    void MarkdownView::mouseReleaseEvent(QMouseEvent* event)
    {
        held_ = false;
        tick_.stop();
        event->accept();
        const Spot spot = std::exchange(pressed_, {});
        const QPoint place = event->position().toPoint();
        look(place);
        // Whoever has selected a part of a link does not want to follow it.
        if (std::exchange(dragging_, false) || spot.kind == Spot::Kind::None || spot != spotAt(place))
            return;
        const bool isLeft = event->button() == Qt::LeftButton, isMiddle = event->button() == Qt::MiddleButton;
        const bool newTab = isMiddle || event->modifiers() & Qt::ControlModifier;
        // What is called may make this view another one, or none: nothing of it is used behind the calls.
        if (spot.kind == Spot::Kind::CheckBox)
        {
            Mark& box = const_cast<Mark&>(spot.part->marks[spot.index]);
            if (!isLeft)
                return;
            if (box.taskOffset != core::md::SourcePlace::UNKNOWN)
                box.checked = !box.checked; // the text follows a moment later
            viewport()->update();
            if (callbacks_.toggleTask)
                std::function(callbacks_.toggleTask)(box.taskOffset);
            return;
        }
        const std::optional<Link> link = spot.kind == Spot::Kind::Link ? std::optional(spot.part->links[spot.index]) : spot.part->marks[spot.index].link;
        if (link && (isLeft || isMiddle))
            link->click(newTab);
        else if (!link && isLeft && callbacks_.showPicture)
            std::function(callbacks_.showPicture)(pictureOf(*spot.part, spot.index));
    }

    void MarkdownView::contextMenuEvent(QContextMenuEvent* event)
    {
        event->accept();
        if (const Spot spot = spotAt(event->pos()); spot.kind == Spot::Kind::Picture && callbacks_.pictureMenu)
            return std::function(callbacks_.pictureMenu)(pictureOf(*spot.part, spot.index), event->globalPos());
        auto* const menu = new QMenu(this);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        if (const Spot spot = spotAt(event->pos()); spot.kind == Spot::Kind::Link && spot.part->links[spot.index].toNote)
        {
            // When the menu is gone, as the view may be another one or none then.
            const auto open = [this, menu, click = spot.part->links[spot.index].click](const char* text, bool newTab) {
                QObject::connect(menu->addAction(text), &QAction::triggered, this, [this, click, newTab] { later(this, [click, newTab] { click(newTab); }); });
            };
            open("Open", false);
            open("Open in a new tab", true);
            menu->addSeparator();
        }
        const auto add = [this, menu](const char* text, QKeySequence::StandardKey key, std::function<void()> action) {
            QAction* const made = menu->addAction(text);
            made->setShortcut(key);
            made->setShortcutContext(Qt::WidgetShortcut); // the key itself is heard by the view
            made->setShortcutVisibleInContextMenu(true);
            QObject::connect(made, &QAction::triggered, this, std::move(action));
            return made;
        };
        add("Copy", QKeySequence::Copy, [this] { copySelected(); })->setEnabled(range_.start < range_.end);
        add("Select all", QKeySequence::SelectAll, [this] { selectAll(); });
        menu->popup(event->globalPos());
    }

    void MarkdownView::wheelEvent(QWheelEvent* event)
    {
        if (whole_ || event->modifiers() & Qt::ControlModifier)
            event->ignore();
        else
            QAbstractScrollArea::wheelEvent(event); // that of a text would make the letters larger
    }

    void MarkdownView::keyPressEvent(QKeyEvent* event)
    {
        event->accept();
        if (event->matches(QKeySequence::SelectAll))
            return selectAll();
        if (event->matches(QKeySequence::Copy))
        {
            if (!copySelected())
                event->ignore();
            return;
        }
        QScrollBar* const bar = verticalScrollBar();
        const int page = viewport()->height();
        const bool isPlain = !(event->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier));
        switch (isPlain && !whole_ ? event->key() : 0)
        {
        case Qt::Key_Up: bar->setValue(bar->value() - page / 10); break;
        case Qt::Key_Down: bar->setValue(bar->value() + page / 10); break;
        case Qt::Key_PageUp: bar->setValue(bar->value() - page * 9 / 10); break;
        case Qt::Key_PageDown:
        case Qt::Key_Space: bar->setValue(bar->value() + page * 9 / 10); break;
        case Qt::Key_Home: bar->setValue(0); break;
        case Qt::Key_End: bar->setValue(bar->maximum()); break;
        default: event->ignore();
        }
    }

    // --- selecting -----------------------------------------------------------------------------------------------------------------

    QRectF MarkdownView::textBox(const QTextBlock& block) const
    {
        const QRectF box = document()->documentLayout()->blockBoundingRect(block);
        double left = around_.left() + block.blockFormat().leftMargin(), right = viewport()->width() - around_.right() - block.blockFormat().rightMargin();
        if (const QTextTable* const table = QTextCursor(block).currentTable())
        {
            left = box.left();
            right = left + table->format().columnWidthConstraints().value(table->cellAt(block.position()).column()).rawValue() - 2 * cellBeside() - 1;
        }
        return {QPointF(left, box.top()), QPointF(std::max(left, right), box.bottom())};
    }

    bool MarkdownView::isOverText(QPointF place) const
    {
        const Part& part = *parts_[partAt(place.y())];
        for (std::size_t i = 0; i < part.lines.size(); ++i)
            if (part.lines[i].isText && textBox(blockOf(part, static_cast<int>(i))).contains(place))
                return true;
        return false;
    }

    int MarkdownView::placeAt(QPointF place) const
    {
        int nearest = -1;
        std::pair<double, double> distance{std::numeric_limits<double>::max(), 0};
        const auto outside = [](double value, double low, double high) { return std::max({low - value, value - high, 0.0}); };
        /// Whether the part has any text.
        const auto lookInto = [&](const Part& part) {
            bool hasText = false;
            for (std::size_t i = 0; i < part.lines.size(); ++i)
            {
                if (!part.lines[i].isText)
                    continue;
                hasText = true;
                const QTextBlock block = blockOf(part, static_cast<int>(i));
                const QRectF box = textBox(block);
                // Cells of a table lie side by side; everything else has a height of its own.
                const std::pair away{outside(place.y(), box.top(), box.bottom()), outside(place.x(), box.left(), box.right())};
                if (away >= distance)
                    continue;
                distance = away;
                const int length = block.length() - 1;
                int at = place.y() < box.top() ? 0 : length;
                if (away.first == 0)
                {
                    const QTextLayout& layout = *block.layout();
                    const QPointF inside = place - document()->documentLayout()->blockBoundingRect(block).topLeft();
                    int number = layout.lineCount() - 1;
                    while (number > 0 && layout.lineAt(number).y() > inside.y())
                        --number;
                    const QTextLine line = layout.lineAt(number);
                    at = line.xToCursor(inside.x());
                    if (at > line.textStart() && at == line.textStart() + line.textLength() && block.text().at(at - 1) == BREAK)
                        --at;
                }
                nearest = block.position() + std::clamp(at, 0, length);
            }
            return hasText;
        };
        const std::size_t start = parts_.empty() ? 0 : partAt(place.y());
        for (std::size_t i = std::min(start + 1, parts_.size()); i > 0 && !lookInto(*parts_[i - 1]); --i)
        {
        }
        for (std::size_t i = start + 1; i < parts_.size() && !lookInto(*parts_[i]); ++i)
        {
        }
        return nearest;
    }

    MarkdownView::Range MarkdownView::around(int place) const
    {
        const QTextBlock block = document()->findBlock(place);
        if (unit_ == Unit::Letter || !block.isValid())
            return {place, place};
        if (unit_ == Unit::Paragraph)
            return {block.position(), block.position() + block.length() - 1};
        const QString text = block.text();
        const QTextLayout& layout = *block.layout();
        int start = place - block.position(), end = start;
        while (start > 0 && isWordLetter(text, layout.previousCursorPosition(start)))
            start = layout.previousCursorPosition(start);
        while (end < text.size() && isWordLetter(text, end))
            end = layout.nextCursorPosition(end);
        if (start == end && end < text.size()) // a sign that belongs to no word
            end = layout.nextCursorPosition(end);
        return {block.position() + start, block.position() + end};
    }

    void MarkdownView::extendTo(QPoint screen)
    {
        const int at = placeAt(inText(viewport()->mapFromGlobal(screen)));
        if (at < 0)
            return;
        const Range here = around(at);
        select({std::min(anchor_.start, here.start), std::max(anchor_.end, here.end)});
    }

    void MarkdownView::select(Range range)
    {
        if (range.start >= range.end)
            range = {};
        if (range.start == range_.start && range.end == range_.end)
            return;
        range_ = range;
        viewport()->update();
    }

    void MarkdownView::selectAll()
    {
        Range all{-1, 0};
        for (const auto& part : parts_)
            for (std::size_t i = 0; i < part->lines.size(); ++i)
                if (part->lines[i].isText)
                {
                    const QTextBlock block = blockOf(*part, static_cast<int>(i));
                    if (all.start < 0)
                        all.start = block.position();
                    all.end = block.position() + block.length() - 1;
                }
        if (all.start < 0)
            return;
        unit_ = Unit::Letter;
        anchor_ = {all.start, all.start};
        select(all);
    }

    void MarkdownView::forgetSelection()
    {
        anchor_ = {};
        held_ = false;
        tick_.stop();
        select({});
    }

    std::string MarkdownView::selectedText() const
    {
        std::string result;
        if (range_.start >= range_.end)
            return result;
        bool isFirst = true;
        for (const auto& part : parts_)
        {
            if (part->lines.empty() || blockOf(*part, static_cast<int>(part->lines.size())).position() <= range_.start)
                continue;
            for (std::size_t i = 0; i < part->lines.size(); ++i)
            {
                const QTextBlock block = blockOf(*part, static_cast<int>(i));
                if (block.position() > range_.end)
                    return result;
                const int start = std::max(range_.start - block.position(), 0), end = std::min(range_.end - block.position(), block.length() - 1);
                if (!part->lines[i].isText || start > end)
                    continue;
                if (!std::exchange(isFirst, false))
                    result += part->lines[i].gap;
                result += str(part->lines[i].text.mid(start, end - start));
            }
        }
        return result;
    }

    bool MarkdownView::copySelected() const
    {
        const std::string selected = selectedText();
        if (selected.empty())
            return false;
        copyToClipboard(selected);
        return true;
    }

    std::vector<MarkdownView::Range> MarkdownView::placesOf(const std::string& wanted) const
    {
        std::vector<Range> places;
        for (const auto& part : parts_)
            for (std::size_t i = 0; i < part->lines.size(); ++i)
            {
                if (!part->lines[i].isText)
                    continue;
                const std::string text = str(part->lines[i].text);
                const int start = blockOf(*part, static_cast<int>(i)).position();
                for (const std::size_t at : core::edit::placesOf(text, wanted))
                    places.push_back({start + static_cast<int>(placeOf(text, at)), start + static_cast<int>(placeOf(text, at + wanted.size()))});
            }
        return places;
    }

    std::optional<MarkdownView::Found> MarkdownView::findText(const std::string& wanted, bool forward)
    {
        const auto places = placesOf(wanted);
        if (places.empty())
            return std::nullopt;
        std::size_t index = forward ? 0 : places.size() - 1;
        if (range_.start != range_.end && forward)
        {
            const auto next = std::ranges::find_if(places, [this](const Range& each) { return each.start >= range_.end; });
            index = next == places.end() ? 0 : static_cast<std::size_t>(next - places.begin());
        }
        else if (range_.start != range_.end)
        {
            const auto before = std::ranges::count_if(places, [this](const Range& each) { return each.start < range_.start; });
            index = before == 0 ? places.size() - 1 : static_cast<std::size_t>(before - 1);
        }
        anchor_ = places[index];
        select(anchor_);
        reveal();
        return Found{static_cast<int>(index) + 1, static_cast<int>(places.size())};
    }

    void MarkdownView::findSame(const std::string& wanted, Found place)
    {
        const auto places = placesOf(wanted);
        const bool isSame = place.index > 0 && static_cast<int>(places.size()) == place.count;
        anchor_ = isSame ? places[static_cast<std::size_t>(place.index - 1)] : Range{};
        select(anchor_);
    }

    QAbstractScrollArea* MarkdownView::pane() const
    {
        if (!whole_)
            return const_cast<MarkdownView*>(this);
        for (QWidget* each = parentWidget(); each != nullptr; each = each->parentWidget())
            if (auto* const area = qobject_cast<QAbstractScrollArea*>(each))
                return area;
        return nullptr;
    }

    void MarkdownView::reveal()
    {
        QAbstractScrollArea* const area = pane();
        if (range_.start >= range_.end || area == nullptr)
            return;
        settle(verticalScrollBar()->value()); // the bar may not know yet how high the text is
        const QTextBlock block = document()->findBlock(range_.start);
        const QPointF corner = document()->documentLayout()->blockBoundingRect(block).topLeft();
        const auto lineAt = [&](int position) { return block.layout()->lineForTextPosition(std::min(position - block.position(), block.length() - 1)); };
        const QTextLine first = lineAt(range_.start), last = lineAt(range_.end);
        if (!first.isValid() || !last.isValid())
            return;
        QScrollBar* const bar = area->verticalScrollBar();
        const double moved = area == this ? 0 : mapTo(area->viewport(), QPoint(0, 0)).y() + bar->value();
        const double top = corner.y() + first.y() + moved, bottom = corner.y() + last.y() + last.height() + moved;
        const double shown = area->viewport()->height(), margin = std::min(shown / 4, static_cast<double>(px(40)));
        if (top < bar->value() + margin || bottom > bar->value() + shown - margin)
            bar->setValue(static_cast<int>(std::lround(top - shown / 3)));
    }

    void MarkdownView::scrollOn()
    {
        QAbstractScrollArea* const area = pane();
        if (!held_ || area == nullptr)
            return;
        const QRect seen(area->viewport()->mapToGlobal(QPoint(0, 0)), area->viewport()->size());
        const int beyond = mouse_.y() < seen.top() ? mouse_.y() - seen.top() : mouse_.y() > seen.bottom() ? mouse_.y() - seen.bottom() : 0;
        QScrollBar* const bar = area->verticalScrollBar();
        if (beyond == 0 || bar->maximum() <= 0)
            return;
        // The further away the mouse is, the faster.
        const int step = std::clamp(beyond / 2, -60, 60);
        bar->setValue(bar->value() + (step != 0 ? step : beyond > 0 ? 1 : -1));
        extendTo(mouse_);
        tick_.start();
    }
}
