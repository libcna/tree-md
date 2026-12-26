#include "ui/MarkdownView.hpp"
#include "ui/WebPictures.hpp"

#include <algorithm>
#include <fstream>
#include <functional>
#include <iterator>
#include <utility>

#include <CNAUI/geometry/HPos.hpp>
#include <CNAUI/scene/image/Image.hpp>
#include <CNAUI/scene/image/ImageView.hpp>

#include "core/CodeColors.hpp"
#include "core/EmojiText.hpp"
#include "core/Picture.hpp"

namespace treemd::ui
{
    namespace
    {
        constexpr std::size_t MOST_COLOURED = 20'000; ///< bytes of a block of code
        double headingSize(int level, double size)
        {
            static constexpr double factors[] = {1.85, 1.5, 1.25, 1.1, 1.0, 0.95};
            return std::round(size * factors[std::clamp(level, 1, 6) - 1]);
        }

        bool isPicture(const std::filesystem::path& file)
        {
            if (!picture::hasPictureName(file.filename().string()))
                return false;
            // It is read at once while the text is shown, so it must be an ordinary file of a size that can be read.
            std::error_code error;
            if (std::filesystem::symlink_status(file, error).type() != std::filesystem::file_type::regular)
                return false;
            const auto size = std::filesystem::file_size(file, error);
            return !error && size <= 64ULL * 1024 * 1024;
        }
    }

    class MarkdownView::PictureNode : public scene::image::ImageView
    {
    public:
        using ImageView::ImageView;
        std::string target;
        double width = 0;
        int chosen = 0;
    };

    MarkdownView::MarkdownView()
    {
        getStyleClass().add("md-view");
        setFillWidth(true);
        width_ = widthProperty().addListener([this](const auto&, const double&, const double&) { fitPictures(); });
    }

    std::shared_ptr<EmojiFlow> MarkdownView::newFlow(double lineSpacing) const
    {
        auto flow = std::make_shared<EmojiFlow>();
        flow->setLineSpacing(lineSpacing);
        flow->setSelectionColor(look_.selection);
        flow->setCursor(scene::Cursor::TEXT);
        return flow;
    }

    void MarkdownView::setMarkdown(std::string_view markdown)
    {
        if (markdown == markdown_ && !getChildren().isEmpty())
            return;
        selection_.forget();
        markdown_ = std::string(markdown);
        std::vector<md::Block> blocks = std::move(md::parse(markdown_).children);
        if (blocks.empty() || blocks_.empty())
        {
            pictures_.clear();
            counts_.clear();
            blocks_.clear();
            getChildren().clear();
        }
        if (blocks.empty())
        {
            getChildren().add(styledLabel("This note has no text yet.", "dim"));
            return;
        }

        std::size_t before = 0, after = 0;
        while (before < blocks.size() && before < blocks_.size() && blocks[before] == blocks_[before])
            ++before;
        while (after < blocks.size() - before && after < blocks_.size() - before && blocks[blocks.size() - 1 - after] == blocks_[blocks_.size() - 1 - after])
            ++after;

        std::vector<NodePtr> nodes;
        std::vector<int> counts;
        for (std::size_t i = before; i < blocks.size() - after; ++i)
        {
            VBox holder;
            addBlock(blocks[i], holder, look_.fontSize);
            const std::vector<NodePtr> made(holder.getChildren().begin(), holder.getChildren().end());
            holder.getChildren().clear();
            counts.push_back(static_cast<int>(made.size()));
            nodes.insert(nodes.end(), made.begin(), made.end());
        }
        const auto sum = [this](std::size_t from, std::size_t to) {
            int count = 0;
            for (std::size_t i = from; i < to; ++i)
                count += counts_[i];
            return count;
        };
        const int from = sum(0, before), to = from + sum(before, blocks_.size() - after);
        if (to > from)
            getChildren().remove(from, to);
        if (!nodes.empty())
            getChildren().addAll(from, nodes);
        counts_.erase(counts_.begin() + static_cast<std::ptrdiff_t>(before), counts_.end() - static_cast<std::ptrdiff_t>(after));
        counts_.insert(counts_.begin() + static_cast<std::ptrdiff_t>(before), counts.begin(), counts.end());
        blocks_ = std::move(blocks);
        std::erase_if(pictures_, [](const auto& picture) { return picture.expired(); });
        std::erase_if(drawn_, [](const auto& each) { return each.second.image.expired(); });
        fitPictures();
    }

    void MarkdownView::reset()
    {
        selection_.forget();
        markdown_.clear();
        blocks_.clear();
        counts_.clear();
        pictures_.clear();
        targets_.clear();
        files_.clear();
        replaced_.clear();
        getChildren().clear();
    }

    void MarkdownView::renderAgain()
    {
        const std::string text = markdown_;
        reset();
        setMarkdown(text);
    }

    void MarkdownView::refreshLinks()
    {
        const bool same = std::ranges::all_of(targets_, [this](const auto& each) { return callbacks_.lookUp && callbacks_.lookUp(each.first) == each.second; }) &&
                          std::ranges::all_of(files_, [this](const auto& each) { return callbacks_.resolveFile && callbacks_.resolveFile(each.first) == each.second; });
        if (!same)
            return renderAgain();
        refreshCode();
    }

    void MarkdownView::refreshCode()
    {
        if (replaced_.empty())
            return;
        // Only the blocks with another table are made anew, so that the page stays as it is around them.
        std::map<std::pair<std::string, std::string>, bool> looked;
        const std::function<bool(const md::Block&)> isOld = [&](const md::Block& block) {
            bool old = false;
            if (const auto shown = replaced_.find({block.info, block.text}); block.kind == md::BlockKind::CodeBlock && shown != replaced_.end())
            {
                const auto [known, isNew] = looked.try_emplace(shown->first);
                if (isNew)
                    known->second = callbacks_.replaceCode(block.info, block.text) != shown->second;
                old = known->second;
            }
            for (const auto& child : block.children)
                old = isOld(child) || old;
            return old;
        };
        bool any = false;
        for (auto& block : blocks_)
            if (isOld(block))
            {
                block = md::Block();
                any = true;
            }
        std::erase_if(replaced_, [&](const auto& each) { return !looked.contains(each.first); }); // of texts that are gone
        if (!any)
            return;
        const std::string text = std::exchange(markdown_, {});
        setMarkdown(text);
    }

    MarkdownView::Target MarkdownView::lookUp(const std::string& target)
    {
        if (!callbacks_.lookUp)
            return {};
        return targets_[target] = callbacks_.lookUp(target);
    }

    std::optional<std::filesystem::path> MarkdownView::resolveFile(const std::string& source)
    {
        if (!callbacks_.resolveFile)
            return std::nullopt;
        return files_[source] = callbacks_.resolveFile(source);
    }

    MarkdownView::Look MarkdownView::lookOf(const Settings& settings)
    {
        Look look;
        look.fontSize = std::round(settings.previewFontSize * settings.scale / 100.0);
        look.text = Color::web(settings.dark ? "#dfe3e8" : "#1f2328");
        look.link = Color::web(settings.dark ? "#79b0f2" : "#1c5fb0");
        look.missing = Color::web(settings.dark ? "#f0a070" : "#b4541a");
        look.code = Color::web(settings.dark ? "#f0a0c0" : "#8a2c52");
        look.codeBlock = Color::web(settings.dark ? "#d5dae1" : "#24292f");
        look.selection = Color::web(settings.dark ? "#2d5380" : "#b5d3f7");
        // Plain, keyword, type, string, number, comment, directive, name, added, removed. All have a contrast of 4.5 or
        // more to the background of a block.
        constexpr std::array<const char*, 10> LIGHT{"#24292f", "#a0269b", "#0b6e8a", "#1a6b2e", "#a34a00", "#66707b", "#8a5a00", "#0a4fa3", "#1a6b2e", "#b3261e"};
        constexpr std::array<const char*, 10> DARK{"#d5dae1", "#e08bdc", "#6cc7dc", "#93cf8e", "#e8a868", "#97a1ac", "#d9b768", "#82b4f5", "#93cf8e", "#f1948c"};
        for (std::size_t i = 0; i < look.syntax.size(); ++i)
            look.syntax[i] = Color::web((settings.dark ? DARK : LIGHT)[i]);
        for (std::size_t i = 0; i < look.headings.size(); ++i)
            look.headings[i] = Color::web((settings.dark ? settings.darkHeadingColors : settings.headingColors)[i]);
        return look;
    }

    void MarkdownView::setLook(const Look& look)
    {
        if (look == look_)
            return;
        look_ = look;
        if (!blocks_.empty())
            renderAgain();
    }

    std::vector<MarkdownView::Anchor> MarkdownView::anchors() const
    {
        std::vector<Anchor> result;
        int node = 0;
        for (std::size_t i = 0; i < blocks_.size() && i < counts_.size(); node += counts_[i++])
        {
            const std::size_t offset = blocks_[i].place.offset;
            if (counts_[i] > 0 && offset != md::SourcePlace::UNKNOWN && (result.empty() || offset > result.back().offset))
                result.push_back({offset, getChildren().get(node)->getBoundsInParent().getMinY()});
        }
        return result;
    }

    void MarkdownView::addBlocks(const std::vector<md::Block>& blocks, Pane& into, double size)
    {
        for (const auto& block : blocks)
            addBlock(block, into, size);
    }

    void MarkdownView::addBlock(const md::Block& block, Pane& into, double size)
    {
        Style style;
        style.size = size;
        style.color = look_.text;
        switch (block.kind)
        {
        case md::BlockKind::Paragraph: addInline(block.spans, into, style); break;
        case md::BlockKind::Heading:
        {
            style.bold = true;
            style.size = headingSize(block.level, size);
            style.color = look_.headings[static_cast<std::size_t>(std::clamp(block.level, 1, 6) - 1)];
            auto box = std::make_shared<VBox>();
            if (block.level <= 2)
                box->getStyleClass().add("md-heading-rule");
            addInline(block.spans, *box, style);
            VBox::setMargin(box, Insets(block.level <= 2 ? 8 : 4, 0, 0, 0));
            into.getChildren().add(box);
            break;
        }
        case md::BlockKind::Quote:
        {
            auto box = std::make_shared<VBox>();
            box->getStyleClass().add("md-quote");
            addBlocks(block.children, *box, size);
            into.getChildren().add(box);
            break;
        }
        case md::BlockKind::BulletList:
        case md::BlockKind::OrderedList: into.getChildren().add(list(block, size)); break;
        case md::BlockKind::CodeBlock:
            if (callbacks_.replaceCode)
                if (const auto other = callbacks_.replaceCode(block.info, block.text))
                {
                    replaced_[{block.info, block.text}] = *other;
                    addBlock(*other, into, size);
                    break;
                }
            into.getChildren().add(codeBlock(block, size)); break;
        case md::BlockKind::Rule: into.getChildren().add(std::make_shared<Separator>()); break;
        case md::BlockKind::Table: into.getChildren().add(table(block, size)); break;
        default: addBlocks(block.children, into, size); break;
        }
    }

    NodePtr MarkdownView::codeBlock(const md::Block& block, double size)
    {
        const std::string& code = block.text;
        const std::string language = code::languageOf(block.info);
        auto flow = newFlow(2);
        // Each piece is a node; a block that somebody pastes a whole file into would need too many of them.
        const auto pieces = code.size() <= MOST_COLOURED ? code::colour(code, language) : std::vector<code::Piece>{{0, code.size(), code::Kind::Plain}};
        for (const auto& piece : pieces)
        {
            auto text = std::make_shared<Text>(code.substr(piece.begin, piece.end - piece.begin));
            text->setFont(Font::font(monospaceFamily(), std::round(size * 0.93)));
            text->setFill(look_.syntax[static_cast<std::size_t>(piece.kind)]);
            flow->addText(text);
        }
        auto box = std::make_shared<VBox>(flow);
        box->getStyleClass().add("md-code-block");

        auto button = std::make_shared<Button>("Copy");
        button->setOnAction([this, code] {
            scene::input::Clipboard::getSystemClipboard().setContent(scene::input::ClipboardContent().putString(code));
            if (callbacks_.codeCopied)
                callbacks_.codeCopied();
        });
        auto buttons = std::make_shared<HBox>(4.0);
        if (callbacks_.canRun && callbacks_.canRun(block.info))
        {
            auto run = std::make_shared<Button>("Run");
            run->setOnAction([this, info = block.info, code] { callbacks_.run(info, code); });
            buttons->getChildren().add(run);
        }
        buttons->getChildren().add(button);
        for (const auto& each : buttons->getChildren())
        {
            each->getStyleClass().add("md-copy");
            each->setFocusTraversable(false);
        }
        buttons->setMaxSize(Region::USE_PREF_SIZE, Region::USE_PREF_SIZE);
        buttons->setVisible(false);
        auto holder = std::make_shared<StackPane>(box, buttons);
        StackPane::setAlignment(buttons, Pos::TOP_RIGHT);
        StackPane::setMargin(buttons, Insets(4));
        // They lie over the code, so they are there only while the mouse is.
        holder->hoverProperty().addListener([buttons = buttons.get()](const auto&, const bool&, const bool& hover) { buttons->setVisible(hover); });
        return holder;
    }

    NodePtr MarkdownView::list(const md::Block& block, double size)
    {
        auto box = std::make_shared<VBox>(block.tight ? 3.0 : 8.0);
        box->getStyleClass().add("md-list");
        unsigned number = block.start;
        for (const auto& item : block.children)
        {
            NodePtr marker;
            if (item.task)
            {
                auto check = std::make_shared<CheckBox>();
                check->setSelected(item.checked);
                check->setFocusTraversable(false);
                check->setOnAction([this, offset = item.taskOffset] {
                    if (callbacks_.toggleTask)
                        callbacks_.toggleTask(offset);
                });
                marker = check;
            }
            else
            {
                auto label = std::make_shared<Label>(block.kind == md::BlockKind::OrderedList ? std::to_string(number) + "." : "•");
                label->setFont(Font::font(size));
                label->setTextFill(look_.text);
                label->setMinWidth(block.kind == md::BlockKind::OrderedList ? size * 1.7 : size * 0.9);
                label->setAlignment(block.kind == md::BlockKind::OrderedList ? Pos::TOP_RIGHT : Pos::TOP_CENTER);
                marker = label;
            }
            ++number;
            auto content = std::make_shared<VBox>(4.0);
            content->getStyleClass().add("md-list-item");
            addBlocks(item.children, *content, size);
            auto row = std::make_shared<HBox>(6.0, marker, content);
            row->setAlignment(Pos::TOP_LEFT);
            HBox::setHgrow(content, Priority::ALWAYS);
            box->getChildren().add(row);
        }
        VBox::setMargin(box, Insets(0, 0, 0, 6));
        return box;
    }

    NodePtr MarkdownView::table(const md::Block& block, double size)
    {
        auto grid = std::make_shared<GridPane>();
        grid->getStyleClass().add("md-table");
        int rowIndex = 0;
        for (const auto& row : block.children)
        {
            int column = 0;
            for (const auto& cell : row.children)
            {
                Style style;
                style.size = size;
                style.color = look_.text;
                style.bold = cell.header;
                auto box = std::make_shared<VBox>();
                box->getStyleClass().add("md-cell");
                if (cell.header)
                    box->getStyleClass().add("md-cell-header");
                addInline(cell.spans, *box, style);
                // A long text is given a width, so that it wraps and the table does not leave the page.
                if (md::plainText(cell.spans).size() > 48)
                    box->setPrefWidth(size * 24);
                box->setAlignment(cell.align == md::Align::Right ? Pos::TOP_RIGHT : cell.align == md::Align::Center ? Pos::TOP_CENTER : Pos::TOP_LEFT);
                // A paragraph is as wide as its cell, so its lines need to know too.
                for (const auto& child : box->getChildren())
                    if (const auto flow = std::dynamic_pointer_cast<TextFlow>(child); flow && cell.align != md::Align::Default)
                        flow->setTextAlignment(cell.align == md::Align::Right ? scene::text::TextAlignment::RIGHT : cell.align == md::Align::Center ? scene::text::TextAlignment::CENTER : scene::text::TextAlignment::LEFT);
                grid->add(box, column++, rowIndex);
            }
            ++rowIndex;
        }
        // The grid is as wide as its columns, not as the page.
        auto holder = std::make_shared<HBox>(grid);
        return holder;
    }

    void MarkdownView::addInline(const std::vector<md::Span>& spans, Pane& into, const Style& style)
    {
        auto flow = newFlow();
        walk(spans, style, flow, into);
        if (!flow->getChildren().isEmpty())
            into.getChildren().add(flow);
    }

    void MarkdownView::walk(const std::vector<md::Span>& spans, const Style& style, std::shared_ptr<EmojiFlow>& flow, Pane& into)
    {
        for (const auto& span : spans)
        {
            Style inner = style;
            switch (span.kind)
            {
            case md::SpanKind::Text: addText(span.text, style, *flow); break;
            case md::SpanKind::Code:
                inner.code = true;
                if (!inner.click)
                    inner.color = look_.code;
                addText(span.text, inner, *flow);
                break;
            case md::SpanKind::Emphasis:
                inner.italic = true;
                walk(span.children, inner, flow, into);
                break;
            case md::SpanKind::Strong:
                inner.bold = true;
                walk(span.children, inner, flow, into);
                break;
            case md::SpanKind::Strikethrough:
                inner.strike = true;
                walk(span.children, inner, flow, into);
                break;
            case md::SpanKind::LineBreak: addText("\n", style, *flow); break;
            case md::SpanKind::SoftBreak: addText(" ", style, *flow); break;
            case md::SpanKind::Link:
            {
                inner.color = look_.link;
                inner.tip = span.target;
                inner.click = [this, address = span.target](bool) {
                    if (callbacks_.openLink)
                        callbacks_.openLink(address);
                };
                if (span.children.empty())
                    addText(span.target, inner, *flow);
                else
                    walk(span.children, inner, flow, into);
                break;
            }
            case md::SpanKind::Image:
            {
                const auto file = resolveFile(span.target);
                if (file && isPicture(*file))
                {
                    addPicture(*file, span.target, span.width, inner, flow, into);
                    break;
                }
                const std::string alt = md::plainText(span.children);
                if (!web::isAddress(span.target) || !addWebPicture(span.target, span.width, alt, inner, flow, into))
                    addPictureLink(span.target, alt, inner, *flow);
                break;
            }
            case md::SpanKind::WikiLink:
            {
                const std::string label = md::plainText(span.children);
                if (span.embed)
                {
                    const auto file = resolveFile("attachment:" + span.target);
                    if (file && isPicture(*file))
                    {
                        addPicture(*file, "attachment:" + span.target, span.width, inner, flow, into);
                        break;
                    }
                    inner.color = file ? look_.link : look_.missing;
                    inner.tip = file ? file->string() : "No attachment of this name";
                    inner.click = [this, address = "attachment:" + span.target](bool) {
                        if (callbacks_.openLink)
                            callbacks_.openLink(address);
                    };
                    addText(label.empty() ? span.target : label, inner, *flow);
                    break;
                }
                const Target target = lookUp(span.target);
                inner.color = target.state == Target::State::Missing ? look_.missing : look_.link;
                inner.tip = target.state == Target::State::Missing     ? "No note of this title yet; click to create it"
                            : target.state == Target::State::Ambiguous ? "Several notes have this title"
                                                                       : std::string();
                inner.click = [this, name = span.target](bool newTab) {
                    if (callbacks_.openWikiLink)
                        callbacks_.openWikiLink(name, newTab);
                };
                // A link by UUID without a text of its own shows the title of its note.
                const bool bare = label.empty() || label == span.target;
                addText(bare && !target.title.empty() ? target.title : (label.empty() ? span.target : label), inner, *flow);
                break;
            }
            }
        }
    }

    void MarkdownView::addText(const std::string& content, const Style& style, EmojiFlow& flow)
    {
        for (const auto& piece : splitEmoji(content))
        {
            const auto picture = piece.emoji ? emojiPicture(piece.text) : nullptr;
            // An em dash is as wide as the letters are high, which is the room that the picture needs.
            auto text = std::make_shared<LineText>(picture ? std::string("—") : piece.text);
            text->setFont(Font::font(style.code && !picture ? monospaceFamily() : std::string("System"), style.bold && !picture ? FontWeight::BOLD : FontWeight::NORMAL,
                                     style.italic && !picture ? FontPosture::ITALIC : FontPosture::REGULAR, style.code ? std::round(style.size * 0.93) : style.size));
            text->setFill(picture ? Color::TRANSPARENT : style.color);
            text->setStrikethrough(style.strike);
            if (style.click)
            {
                text->setCursor(scene::Cursor::HAND);
                text->setOnMouseClicked([click = style.click](MouseEvent& event) {
                    if (event.getButton() == MouseButton::PRIMARY || event.getButton() == MouseButton::MIDDLE)
                    {
                        click(event.isControlDown() || event.getButton() == MouseButton::MIDDLE);
                        event.consume();
                    }
                });
                if (!style.tip.empty())
                    Tooltip::install(*text, std::make_shared<Tooltip>(style.tip));
            }
            if (picture)
                flow.addPicture(text, picture, piece.text);
            else
                flow.addText(text);
        }
    }

    void MarkdownView::addPicture(const std::filesystem::path& file, const std::string& target, int chosen, const Style& style, std::shared_ptr<EmojiFlow>& flow, Pane& into)
    {
        endFlow(flow, into);
        std::shared_ptr<scene::image::Image> image;
        double width = 0;
        std::string reason;
        std::ifstream in(file, std::ios::binary);
        std::string bytes(4096, '\0');
        in.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        bytes.resize(static_cast<std::size_t>(in.gcount()));
        const auto format = picture::formatOf(bytes);
        if (format == picture::Format::WebP || format == picture::Format::Svg)
        {
            // Drawing takes a while, and the paragraph is made anew with every letter that is typed into it.
            std::error_code error;
            const auto changed = std::filesystem::last_write_time(file, error);
            const auto size = std::filesystem::file_size(file, error);
            Drawn& drawn = drawn_[file];
            image = drawn.image.lock();
            width = drawn.width;
            if (!image || drawn.changed != changed || drawn.size != size)
                try
                {
                    in.clear();
                    bytes.append(std::istreambuf_iterator<char>(in), {});
                    const auto pixels = picture::decode(bytes);
                    image = std::make_shared<scene::image::Image>(pixels.width, pixels.height, pixels.rgba);
                    width = pixels.width / pixels.scale;
                    drawn = {changed, size, image, width};
                }
                catch (const std::exception& failure)
                {
                    image.reset();
                    reason = std::string(" ") + failure.what();
                }
        }
        else
        {
            image = std::make_shared<scene::image::Image>(file.string());
            width = image->getWidth();
        }
        if (!image || image->isError())
        {
            auto label = std::make_shared<Label>("The picture " + file.filename().string() + " cannot be shown." + reason);
            label->getStyleClass().add("dim");
            into.getChildren().add(label);
            return;
        }
        addImage(image, width, target, chosen, style, into);
    }

    void MarkdownView::endFlow(std::shared_ptr<EmojiFlow>& flow, Pane& into)
    {
        // A picture is no part of a TextFlow in CNAUI: the text before it ends here and goes on below it.
        if (flow->getChildren().isEmpty())
            return;
        into.getChildren().add(flow);
        flow = newFlow();
    }

    void MarkdownView::addImage(const std::shared_ptr<scene::image::Image>& image, double width, const std::string& target, int chosen, const Style& style, Pane& into)
    {
        auto view = std::make_shared<PictureNode>(image);
        view->target = target;
        view->width = width;
        view->chosen = chosen;
        view->setPreserveRatio(true);
        view->setSmooth(true);
        view->setCursor(scene::Cursor::HAND);
        view->setOnMouseClicked([this, node = view.get(), click = style.click](MouseEvent& event) {
            const bool middle = event.getButton() == MouseButton::MIDDLE;
            if (event.getButton() != MouseButton::PRIMARY && !(middle && click))
                return;
            event.consume();
            if (click) // the picture is what a link shows
                click(event.isControlDown() || middle);
            else if (callbacks_.showPicture)
                callbacks_.showPicture(pictureOf(*node));
        });
        view->setOnContextMenuRequested([this, node = view.get()](scene::input::ContextMenuEvent& event) {
            if (!callbacks_.pictureMenu)
                return;
            event.consume();
            callbacks_.pictureMenu(pictureOf(*node), event.getScreenX(), event.getScreenY());
        });
        pictures_.push_back(view);
        into.getChildren().add(view);
    }

    MarkdownView::Picture MarkdownView::pictureOf(const PictureNode& node) const
    {
        Picture result{node.target, 0, node.getImage(), node.width, node.chosen};
        // Its number is counted now: what stands before it may have changed since it was made.
        const std::function<bool(const Node&)> count = [&](const Node& parent) {
            for (const auto& child : parent.childNodes())
            {
                if (child.get() == &node)
                    return true;
                if (const auto* other = dynamic_cast<const PictureNode*>(child.get()); other != nullptr && other->target == node.target)
                    ++result.number;
                if (count(*child))
                    return true;
            }
            return false;
        };
        count(*this);
        return result;
    }

    void MarkdownView::addPictureLink(const std::string& address, const std::string& alt, Style style, EmojiFlow& flow)
    {
        style.color = look_.link;
        style.tip = address;
        style.click = [this, address](bool) {
            if (callbacks_.openLink)
                callbacks_.openLink(address);
        };
        addText(alt.empty() ? address : alt, style, flow);
    }

    bool MarkdownView::addWebPicture(const std::string& address, int chosen, const std::string& alt, const Style& style, std::shared_ptr<EmojiFlow>& flow, Pane& into)
    {
        const auto picture = callbacks_.webPicture ? callbacks_.webPicture(address) : nullptr;
        if (!picture)
            return false;
        endFlow(flow, into);
        /// Keeps the picture, so that it is loaded, and hears when it is there.
        class Box : public VBox
        {
        public:
            std::shared_ptr<WebPicture> picture;
            std::shared_ptr<void> watching;
        };
        auto box = std::make_shared<Box>();
        box->picture = picture;
        // The box is a part of this view, so the view is there for as long as this can be called.
        const auto fill = [this, address, chosen, alt, style, inside = box.get()] {
            const auto& present = *inside->picture;
            inside->getChildren().clear();
            if (present.state() == WebPicture::State::Shown)
            {
                addImage(present.image(), present.width(), address, chosen, style, *inside);
                return;
            }
            auto link = newFlow();
            addPictureLink(address, alt, style, *link);
            auto state = styledLabel(present.state() == WebPicture::State::Loading ? "The picture is loading…" : "The picture cannot be shown. " + present.error(), "dim");
            state->setWrapText(true);
            inside->getChildren().addAll(std::vector<NodePtr>{link, state});
        };
        fill();
        if (picture->state() == WebPicture::State::Loading)
            box->watching = picture->watch([this, fill] {
                selection_.forget();
                fill();
                fitPictures();
            });
        into.getChildren().add(box);
        return true;
    }

    void MarkdownView::fitPictures()
    {
        const double room = getWidth() - 48;
        for (const auto& weak : pictures_)
            if (const auto view = weak.lock())
            {
                const double wanted = view->chosen > 0 ? view->chosen : view->width;
                view->setFitWidth(room > 40 ? std::min(wanted, room) : wanted);
            }
    }
}
