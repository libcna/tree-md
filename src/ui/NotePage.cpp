#include "ui/NotePage.hpp"

#include <cstdlib>

#include <CNAUI/stage/FileChooser.hpp>

#include "core/WikiLink.hpp"

namespace treemd::ui
{
    namespace
    {
        using scene::input::DragEvent;
        using scene::input::TransferMode;

        /// "%20" and the like as the characters they stand for.
        std::string percentDecoded(std::string_view text)
        {
            const auto digit = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; };
            std::string out;
            for (std::size_t i = 0; i < text.size(); ++i)
            {
                if (text[i] == '%' && i + 2 < text.size() && digit(text[i + 1]) >= 0 && digit(text[i + 2]) >= 0)
                {
                    out += static_cast<char>(digit(text[i + 1]) * 16 + digit(text[i + 2]));
                    i += 2;
                }
                else
                    out += text[i];
            }
            return out;
        }

        std::shared_ptr<ToggleButton> toggle(const std::string& text, const std::string& tip)
        {
            auto button = std::make_shared<ToggleButton>(text);
            button->getStyleClass().add("tool-button");
            button->setFocusTraversable(false);
            button->setTooltip(std::make_shared<Tooltip>(tip));
            return button;
        }

        std::shared_ptr<Label> heading(const std::string& text) { return styledLabel(text, "side-heading"); }

        std::shared_ptr<Button> linkButton(const std::string& text, std::function<void()> action)
        {
            auto button = std::make_shared<Button>(text);
            button->setMnemonicParsing(false); // an underscore of a title is no mark of a key
            button->getStyleClass().add("link-button");
            button->setFocusTraversable(false);
            button->setOnAction([action = std::move(action)] { action(); });
            return button;
        }

        /// A text field that tells when the user is done with it: Enter, or the focus went elsewhere.
        void onCommit(const std::shared_ptr<TextField>& field, std::function<void()> commit)
        {
            field->setOnAction([commit] { commit(); });
            field->focusedProperty().addListener([commit](const auto&, const bool&, const bool& focused) {
                if (!focused)
                    commit();
            });
        }
    }

    NotePage::NotePage(Host& host, Id noteId) : host_(host)
    {
        build();
        load(noteId);
    }

    NotePage::~NotePage()
    {
        saveTimer_.stop();
        previewTimer_.stop();
    }

    void NotePage::build()
    {
        title_ = std::make_shared<TextField>();
        title_->getStyleClass().add("note-title");
        title_->setPromptText("Title");
        HBox::setHgrow(title_, Priority::ALWAYS);
        title_->setOnAction([this] {
            commitTitle();
            focusEditor();
        });
        title_->focusedProperty().addListener([this](const auto&, const bool&, const bool& focused) {
            if (!focused)
                commitTitle();
        });

        star_ = toggle("☆", "Favourite");
        star_->setOnAction([this] {
            store().setFavorite(note_.id, star_->isSelected());
            star_->setText(star_->isSelected() ? "★" : "☆");
            host_.notesChanged();
        });

        editMode_ = toggle("Source", "Show the markdown source (Ctrl+E switches)");
        splitMode_ = toggle("Split", "Show the source and the preview (Ctrl+E switches)");
        previewMode_ = toggle("Preview", "Show the preview (Ctrl+E switches)");
        editMode_->setOnAction([this] { setMode(Mode::Edit); });
        splitMode_->setOnAction([this] { setMode(Mode::Split); });
        previewMode_->setOnAction([this] { setMode(Mode::Preview); });
        detailsToggle_ = toggle("Details", "Tags, properties, attachments and links to this note");
        detailsToggle_->setOnAction([this] { setDetailsShown(detailsToggle_->isSelected()); });

        auto header = std::make_shared<HBox>(2.0, title_, star_, std::make_shared<Separator>(geometry::Orientation::VERTICAL), editMode_, splitMode_, previewMode_,
                                             std::make_shared<Separator>(geometry::Orientation::VERTICAL), detailsToggle_);
        header->getStyleClass().add("note-header");
        header->setAlignment(Pos::CENTER_LEFT);

        markdownBar_ = buildMarkdownBar();
        auto findBar = buildFindBar();
        setTop(std::make_shared<VBox>(header, markdownBar_, findBar));

        editor_ = std::make_shared<TextArea>();
        editor_->getStyleClass().add("editor");
        editor_->setWrapText(true);
        editor_->setFont(Font::font(monospaceFamily(), 13));
        editor_->setPromptText("Write markdown here");
        editor_->textProperty().addListener([this](const auto&, const std::string&, const std::string&) { textChanged(); });
        editor_->addEventFilter(KeyEvent::KEY_PRESSED, [this](KeyEvent& event) {
            if (editorKey(event))
                event.consume();
        });

        preview_ = std::make_shared<MarkdownView>();
        MarkdownView::Callbacks callbacks;
        callbacks.openLink = [this](const std::string& address) {
            if (startsWith(address, "attachment:"))
            {
                if (const auto file = host_.vault().attachmentFile(note_.id, percentDecoded(address.substr(11))))
                    host_.openExternally(file->string());
                else
                    host_.showStatus("This note has no attachment '" + percentDecoded(address.substr(11)) + "'.");
            }
            else
                host_.openExternally(address);
        };
        callbacks.openWikiLink = [this](const std::string& target, bool newTab) {
            save();
            host_.followLink(note_.id, target, newTab);
        };
        callbacks.toggleTask = [this](std::size_t offset) {
            if (const auto change = edit::toggleTask(editor_->getText(), offset))
            {
                const auto selection = editor_->getSelection();
                editor_->replaceText(change->start, change->end, change->replacement);
                editor_->selectRange(selection.getStart(), selection.getEnd());
            }
        };
        callbacks.resolveFile = [this](const std::string& source) -> std::optional<std::filesystem::path> {
            if (startsWith(source, "attachment:"))
                return host_.vault().attachmentFile(note_.id, percentDecoded(source.substr(11)));
            std::filesystem::path path = startsWith(source, "file://") ? percentDecoded(source.substr(7)) : source;
            std::error_code error;
            if (path.is_absolute() && std::filesystem::is_regular_file(path, error))
                return path;
            // A plain name is taken as an attachment of the note.
            if (source.find(':') == std::string::npos && source.find('/') == std::string::npos)
                return host_.vault().attachmentFile(note_.id, percentDecoded(source));
            return std::nullopt;
        };
        callbacks.lookUp = [this](const std::string& target) {
            const auto found = store().resolveLink(target);
            MarkdownView::Target result;
            result.state = found.empty() ? MarkdownView::Target::State::Missing : found.size() == 1 ? MarkdownView::Target::State::Found : MarkdownView::Target::State::Ambiguous;
            if (found.size() == 1)
                result.title = found.front().title;
            return result;
        };
        preview_->setCallbacks(std::move(callbacks));
        previewScroll_ = std::make_shared<ScrollPane>(preview_);
        previewScroll_->getStyleClass().add("preview-scroll");
        previewScroll_->setFitToWidth(true);
        previewScroll_->setHbarPolicy(ScrollPane::ScrollBarPolicy::NEVER);

        details_ = std::make_shared<VBox>();
        details_->getStyleClass().add("details");
        detailsScroll_ = std::make_shared<ScrollPane>(details_);
        detailsScroll_->getStyleClass().add("details-scroll");
        detailsScroll_->setFitToWidth(true);
        detailsScroll_->setHbarPolicy(ScrollPane::ScrollBarPolicy::NEVER);
        detailsScroll_->setMinWidth(170);

        SplitPane::setResizableWithParent(*detailsScroll_, false);

        // Files that are dropped on the page become attachments.
        setOnDragOver([](DragEvent& event) {
            if (event.getDragboard().hasFiles())
            {
                event.acceptTransferModes(TransferMode::COPY);
                event.consume();
            }
        });
        setOnDragDropped([this](DragEvent& event) {
            const auto files = event.getDragboard().getFiles();
            attachFiles({files.begin(), files.end()});
            event.setDropCompleted(true);
            event.consume();
        });

        saveTimer_.setOnFinished([this] { save(); });
        previewTimer_.setOnFinished([this] { updatePreview(); });
        layoutContent();
    }

    NodePtr NotePage::buildMarkdownBar()
    {
        const auto button = [this](const std::string& text, const std::string& tip, Format which) { return toolButton(text, tip, [this, which] { format(which); }); };
        const auto separator = [] { return std::make_shared<Separator>(geometry::Orientation::VERTICAL); };

        auto bold = button("B", "Bold (Ctrl+B)", Format::Bold);
        bold->setStyle("-fx-font-weight: bold;");
        auto italic = button("I", "Italic (Ctrl+I)", Format::Italic);
        italic->setStyle("-fx-font-style: italic;");

        auto bar = std::make_shared<HBox>();
        bar->getStyleClass().add("markdown-bar");
        bar->setAlignment(Pos::CENTER_LEFT);
        bar->getChildren().addAll(std::vector<NodePtr>{
            bold, italic, button("S", "Strikethrough (Ctrl+Shift+S)", Format::Strikethrough), button("<>", "Code (Ctrl+M)", Format::Code), separator(),
            button("H1", "Heading 1 (Ctrl+1; Ctrl+H goes through the levels)", Format::Heading1), button("H2", "Heading 2 (Ctrl+2)", Format::Heading2),
            button("H3", "Heading 3 (Ctrl+3)", Format::Heading3), separator(), button("• List", "Bullet list (Ctrl+U)", Format::BulletList),
            button("1. List", "Numbered list (Ctrl+O)", Format::NumberedList), button("☑ Task", "Task list (Ctrl+T)", Format::TaskList),
            button("❝ Quote", "Quotation (Ctrl+Shift+Q)", Format::Quote), separator(), button("Link", "Link to an address (Ctrl+K)", Format::Link),
            button("[[Note]]", "Link to another note (Ctrl+L)", Format::NoteLink), button("Attach", "Attach files to this note (Ctrl+Shift+I)", Format::Attachment), separator(),
            button("{ } Code", "Code block (Ctrl+Shift+M)", Format::CodeBlock), button("Table", "Table (Ctrl+Shift+T)", Format::Table),
            button("— Rule", "Horizontal line (Ctrl+Shift+R)", Format::Rule)});
        return bar;
    }

    NodePtr NotePage::buildFindBar()
    {
        findField_ = std::make_shared<TextField>();
        findField_->setPromptText("Find in this note");
        findField_->setPrefColumnCount(24);
        findField_->setOnAction([this] { find(true); });
        findField_->addEventFilter(KeyEvent::KEY_PRESSED, [this](KeyEvent& event) {
            if (event.getCode() == KeyCode::ESCAPE)
            {
                findBar_->setVisible(false);
                findBar_->setManaged(false);
                focusEditor();
                event.consume();
            }
        });
        findStatus_ = styledLabel("", "dim");
        findBar_ = std::make_shared<HBox>();
        findBar_->getStyleClass().add("find-bar");
        findBar_->setAlignment(Pos::CENTER_LEFT);
        findBar_->getChildren().addAll(std::vector<NodePtr>{std::make_shared<Label>("Find:"), findField_, toolButton("Previous", "The match before (Shift+Enter)", [this] { find(false); }),
                                                            toolButton("Next", "The next match (Enter)", [this] { find(true); }), findStatus_, spring(),
                                                            toolButton("✕", "Close (Esc)", [this] {
                                                                findBar_->setVisible(false);
                                                                findBar_->setManaged(false);
                                                                focusEditor();
                                                            })});
        findBar_->setVisible(false);
        findBar_->setManaged(false);
        return findBar_;
    }

    void NotePage::load(Id noteId)
    {
        const auto found = store().note(noteId);
        if (!found)
            throw ModelError("The note does not exist.");
        note_ = *found;
        loading_ = true;
        title_->setText(note_.title);
        editor_->setText(note_.content);
        loading_ = false;
        modified_ = false;
        saveTimer_.stop();
        star_->setSelected(note_.favorite);
        star_->setText(note_.favorite ? "★" : "☆");
        rebuildDetails();
        if (mode_ != Mode::Edit)
            updatePreview();
        previewScroll_->setVvalue(0);
    }

    void NotePage::showNote(Id noteId)
    {
        if (noteId == note_.id)
            return;
        finish();
        load(noteId);
    }

    void NotePage::save()
    {
        saveTimer_.stop();
        if (!modified_)
            return;
        try
        {
            const std::string text = editor_->getText();
            store().setContent(note_.id, text);
            note_.content = text;
            modified_ = false;
            host_.contentSaved(note_.id);
        }
        catch (const std::exception& error)
        {
            host_.showStatus(std::string("The note could not be saved: ") + error.what());
        }
        host_.pageChanged();
    }

    void NotePage::finish()
    {
        if (title_->isFocused())
            commitTitle();
        save();
    }

    void NotePage::refresh()
    {
        const auto found = store().note(note_.id);
        if (!found)
            return;
        const std::string shown = editor_->getText();
        note_ = *found;
        if (!title_->isFocused() || trim(title_->getText()).empty())
            title_->setText(note_.title);
        star_->setSelected(note_.favorite);
        star_->setText(note_.favorite ? "★" : "☆");
        // The text changes below the editor when links are rewritten after another note was renamed.
        if (!modified_ && shown != note_.content)
        {
            const int caret = std::min(editor_->getCaretPosition(), static_cast<int>(note_.content.size()));
            loading_ = true;
            editor_->setText(note_.content);
            loading_ = false;
            // A caret inside of a character would be refused; go back to the start of it.
            int at = caret;
            while (at > 0 && (static_cast<unsigned char>(note_.content[static_cast<std::size_t>(at)]) & 0xC0) == 0x80)
                --at;
            editor_->positionCaret(at);
        }
        rebuildDetails();
        if (mode_ != Mode::Edit)
        {
            // Links may lead elsewhere now, so the preview is made again even if the text is the same.
            preview_->setMarkdown("");
            updatePreview();
        }
    }

    void NotePage::setMode(Mode mode)
    {
        mode_ = mode;
        layoutContent();
        if (mode_ == Mode::Preview)
            previewScroll_->requestFocus();
        else
            focusEditor();
    }

    void NotePage::setDetailsShown(bool shown)
    {
        detailsShown_ = shown;
        layoutContent();
    }

    void NotePage::layoutContent()
    {
        editMode_->setSelected(mode_ == Mode::Edit);
        splitMode_->setSelected(mode_ == Mode::Split);
        previewMode_->setSelected(mode_ == Mode::Preview);
        detailsToggle_->setSelected(detailsShown_);

        markdownBar_->setVisible(mode_ != Mode::Preview);
        markdownBar_->setManaged(mode_ != Mode::Preview);

        // A split pane of CNAUI that is on the screen fails when one of its items is taken away, so the panes are made
        // anew and only the places of their dividers are kept.
        if (content_)
            contentDivider_ = content_->getDividerPositions().front();
        if (outer_)
            outerDivider_ = outer_->getDividerPositions().front();
        setCenter(nullptr);
        content_ = nullptr;
        outer_ = nullptr;
        NodePtr center = mode_ == Mode::Preview ? NodePtr(previewScroll_) : NodePtr(editor_);
        if (mode_ == Mode::Split)
        {
            content_ = std::make_shared<SplitPane>(editor_, previewScroll_);
            content_->setDividerPositions(contentDivider_);
            center = content_;
        }
        if (detailsShown_)
        {
            outer_ = std::make_shared<SplitPane>(center, detailsScroll_);
            outer_->setDividerPositions(outerDivider_);
            center = outer_;
        }
        setCenter(center);
        if (mode_ != Mode::Edit)
            updatePreview();
    }

    void NotePage::textChanged()
    {
        if (loading_)
            return;
        modified_ = true;
        saveTimer_.playFromStart();
        if (mode_ != Mode::Edit)
            previewTimer_.playFromStart();
        host_.pageChanged();
    }

    void NotePage::updatePreview()
    {
        previewTimer_.stop();
        preview_->setMarkdown(editor_->getText());
    }

    void NotePage::apply(const edit::Change& change)
    {
        if (change.start != change.end || !change.replacement.empty())
            editor_->replaceText(change.start, change.end, change.replacement);
        editor_->selectRange(change.anchor, change.caret);
    }

    template <typename Edit>
    void NotePage::modify(Edit&& make)
    {
        if (mode_ == Mode::Preview)
            setMode(Mode::Split);
        const std::string text = editor_->getText();
        const auto selection = editor_->getSelection();
        apply(make(text, selection.getStart(), selection.getEnd()));
        editor_->requestFocus();
    }

    bool NotePage::editorKey(KeyEvent& event)
    {
        const KeyCode code = event.getCode();
        const bool shortcut = event.isShortcutDown(), shift = event.isShiftDown(), alt = event.isAltDown();
        if (code == KeyCode::ENTER && !shortcut && !shift && !alt)
        {
            const auto selection = editor_->getSelection();
            if (selection.getLength() != 0)
                return false;
            const auto change = edit::continueList(editor_->getText(), selection.getStart());
            if (!change)
                return false;
            apply(*change);
            return true;
        }
        if (code == KeyCode::TAB && !shortcut && !alt)
        {
            modify([shift](const std::string& t, int s, int e) { return edit::indent(t, s, e, shift); });
            return true;
        }
        // The other keys are those of the menu Format.
        if (!shortcut || alt)
            return false;
        if (code == KeyCode::BACK_QUOTE)
            format(Format::Code);
        else if (code == KeyCode::Y)
            editor_->redo(); // the text area itself knows Ctrl+Shift+Z only
        else
            return false;
        return true;
    }

    void NotePage::format(Format which)
    {
        const auto inlined = [this](const char* marker) { modify([marker](const std::string& t, int s, int e) { return edit::toggleInline(t, s, e, marker); }); };
        const auto lines = [this](edit::LineKind kind) { modify([kind](const std::string& t, int s, int e) { return edit::toggleLines(t, s, e, kind); }); };
        const auto heading = [this](int level) { modify([level](const std::string& t, int s, int e) { return edit::toggleHeading(t, s, e, level); }); };
        switch (which)
        {
        case Format::Bold: inlined("**"); break;
        case Format::Italic: inlined("*"); break;
        case Format::Strikethrough: inlined("~~"); break;
        case Format::Code: inlined("`"); break;
        case Format::Heading1:
        case Format::Heading2:
        case Format::Heading3:
        case Format::Heading4:
        case Format::Heading5:
        case Format::Heading6: heading(static_cast<int>(which) - static_cast<int>(Format::Heading1) + 1); break;
        case Format::NoHeading: heading(0); break;
        case Format::NextHeading:
        {
            const int level = edit::headingLevel(editor_->getText(), editor_->getSelection().getStart());
            heading(level >= 3 ? 0 : level + 1);
            break;
        }
        case Format::BulletList: lines(edit::LineKind::Bullet); break;
        case Format::NumberedList: lines(edit::LineKind::Numbered); break;
        case Format::TaskList: lines(edit::LineKind::Task); break;
        case Format::Quote: lines(edit::LineKind::Quote); break;
        case Format::Link: modify(edit::insertLink); break;
        case Format::NoteLink: insertNoteLink(); break;
        case Format::Attachment: chooseAttachments(); break;
        case Format::CodeBlock: modify(edit::insertCodeBlock); break;
        case Format::Table: modify(edit::insertTable); break;
        case Format::Rule: modify(edit::insertRule); break;
        }
    }

    void NotePage::commitTitle()
    {
        if (loading_)
            return;
        const std::string text = trim(title_->getText());
        if (text.empty())
        {
            title_->setText(note_.title);
            return;
        }
        if (text != note_.title)
            host_.renameNote(note_.id, text);
    }

    void NotePage::insertNoteLink()
    {
        const auto chosen = host_.chooseNote("Link to a note");
        if (!chosen)
        {
            focusEditor();
            return;
        }
        const std::string link = store().linkTo(*chosen);
        modify([&link](const std::string& t, int s, int e) {
            // A selected text becomes what the link shows.
            const std::string selected = trim(t.substr(static_cast<std::size_t>(s), static_cast<std::size_t>(e - s)));
            const auto parsed = scanWikiLinks(link);
            if (selected.empty() || selected.find_first_of("[]|\n") != std::string::npos || parsed.empty())
                return edit::insertText(t, s, e, link);
            return edit::insertText(t, s, e, formatWikiLink(parsed.front().target, selected));
        });
    }

    void NotePage::focusEditor()
    {
        if (mode_ != Mode::Preview)
            editor_->requestFocus();
    }

    void NotePage::focusTitle()
    {
        title_->requestFocus();
        title_->selectAll();
    }

    void NotePage::showFind()
    {
        if (mode_ == Mode::Preview)
            setMode(Mode::Split);
        findBar_->setVisible(true);
        findBar_->setManaged(true);
        if (const std::string selected = editor_->getSelectedText(); !selected.empty() && selected.find('\n') == std::string::npos)
            findField_->setText(selected);
        findField_->requestFocus();
        findField_->selectAll();
    }

    void NotePage::find(bool forward)
    {
        const std::string wanted = foldCase(findField_->getText());
        const std::string text = foldCase(editor_->getText());
        if (wanted.empty() || text.size() != editor_->getText().size())
        {
            findStatus_->setText("");
            return;
        }
        const auto selection = editor_->getSelection();
        std::size_t at;
        if (forward)
        {
            at = text.find(wanted, static_cast<std::size_t>(selection.getEnd()));
            if (at == std::string::npos)
                at = text.find(wanted);
        }
        else
        {
            at = selection.getStart() > 0 ? text.rfind(wanted, static_cast<std::size_t>(selection.getStart() - 1)) : std::string::npos;
            if (at == std::string::npos)
                at = text.rfind(wanted);
        }
        if (at == std::string::npos)
        {
            findStatus_->setText("Not found");
            return;
        }
        int count = 0, index = 0;
        for (auto each = text.find(wanted); each != std::string::npos; each = text.find(wanted, each + wanted.size()))
        {
            ++count;
            if (each <= at)
                index = count;
        }
        findStatus_->setText(std::to_string(index) + " of " + std::to_string(count));
        editor_->selectRange(static_cast<int>(at), static_cast<int>(at + wanted.size()));
    }

    void NotePage::attachFiles(const std::vector<std::filesystem::path>& files)
    {
        std::string links;
        int attached = 0;
        for (const auto& file : files)
        {
            try
            {
                const Attachment attachment = host_.vault().attach(note_.id, file);
                if (!links.empty())
                    links += '\n';
                links += "![[" + attachment.fileName + "]]";
                ++attached;
            }
            catch (const std::exception& error)
            {
                host_.showStatus(error.what());
            }
        }
        if (attached == 0)
            return;
        modify([&links](const std::string& t, int s, int e) { return edit::insertText(t, s, e, links); });
        rebuildDetails();
        host_.showStatus(attached == 1 ? "1 file attached." : std::to_string(attached) + " files attached.");
    }

    void NotePage::chooseAttachments()
    {
        stage::FileChooser chooser;
        chooser.setTitle("Attach files to '" + note_.title + "'");
        // Where files were taken from the last time, else the home directory.
        static std::filesystem::path last = [] {
            const char* home = std::getenv("HOME");
            return std::filesystem::path(home != nullptr ? home : "/");
        }();
        chooser.setInitialDirectory(last);
        const auto files = chooser.showOpenMultipleDialog(&host_.stage());
        if (files.empty())
            return;
        last = files.front().parent_path();
        attachFiles(files);
    }

    std::string NotePage::countsText() const
    {
        const std::string& text = editor_->getText();
        return std::to_string(countWords(text)) + " words, " + std::to_string(countCharacters(text)) + " characters";
    }

    // --- the details at the right -----------------------------------------------------------------------------

    void NotePage::rebuildDetails()
    {
        details_->getChildren().setAll(std::vector<NodePtr>{tagsPart(), propertiesPart(), attachmentsPart(), backlinksPart(), infoPart()});
    }

    NodePtr NotePage::tagsPart()
    {
        auto chips = std::make_shared<FlowPane>(4.0, 4.0);
        for (const auto& tag : store().tags(note_.id))
        {
            auto name = linkButton(tag, [this, tag] { host_.searchFor("tag:" + tag); });
            name->setTooltip(std::make_shared<Tooltip>("Show the notes with this tag"));
            auto remove = std::make_shared<Button>("✕");
            remove->getStyleClass().add("chip-remove");
            remove->setFocusTraversable(false);
            remove->setOnAction([this, tag] {
                store().removeTag(note_.id, tag);
                later(*this, [this] {
                    rebuildDetails();
                    host_.notesChanged();
                });
            });
            auto chip = std::make_shared<HBox>(name, remove);
            chip->getStyleClass().add("tag-chip");
            chip->setAlignment(Pos::CENTER_LEFT);
            chips->getChildren().add(chip);
        }
        auto add = std::make_shared<TextField>();
        add->setPromptText("Add a tag");
        add->setOnAction([this, field = add.get()] {
            // Several tags may be given at once, with commas between them.
            bool added = false;
            for (const auto& name : split(field->getText(), ','))
                added = store().addTag(note_.id, name) || added;
            field->clear();
            if (added)
                later(*this, [this] {
                    rebuildDetails();
                    host_.notesChanged();
                });
        });
        return std::make_shared<VBox>(4.0, heading("Tags"), chips, add);
    }

    NodePtr NotePage::propertiesPart()
    {
        auto grid = std::make_shared<GridPane>();
        grid->setHgap(4);
        grid->setVgap(3);
        int row = 0;
        for (const auto& property : store().properties(note_.id))
        {
            auto key = std::make_shared<TextField>(property.key);
            key->setPrefColumnCount(7);
            auto value = std::make_shared<TextField>(property.value);
            GridPane::setHgrow(*value, Priority::ALWAYS);
            onCommit(key, [this, field = key.get(), old = property.key] {
                const std::string name = trim(field->getText());
                if (name == old)
                    return;
                if (name.empty() || !store().renameProperty(note_.id, old, name))
                    field->setText(old);
                else
                    later(*this, [this] { rebuildDetails(); });
            });
            onCommit(value, [this, field = value.get(), name = property.key, old = property.value] {
                if (field->getText() != old)
                    store().setProperty(note_.id, name, field->getText());
            });
            auto remove = std::make_shared<Button>("✕");
            remove->getStyleClass().add("chip-remove");
            remove->setFocusTraversable(false);
            remove->setOnAction([this, name = property.key] {
                store().removeProperty(note_.id, name);
                later(*this, [this] { rebuildDetails(); });
            });
            grid->add(key, 0, row);
            grid->add(value, 1, row);
            grid->add(remove, 2, row);
            ++row;
        }
        auto newKey = std::make_shared<TextField>();
        newKey->setPromptText("Key");
        newKey->setPrefColumnCount(7);
        auto newValue = std::make_shared<TextField>();
        newValue->setPromptText("Value");
        GridPane::setHgrow(*newValue, Priority::ALWAYS);
        const auto add = [this, key = newKey.get(), value = newValue.get()] {
            if (trim(key->getText()).empty())
            {
                key->requestFocus();
                return;
            }
            store().setProperty(note_.id, key->getText(), value->getText());
            later(*this, [this] { rebuildDetails(); });
        };
        newKey->setOnAction([value = newValue.get()] { value->requestFocus(); });
        newValue->setOnAction(add);
        grid->add(newKey, 0, row);
        grid->add(newValue, 1, row);
        return std::make_shared<VBox>(4.0, heading("Properties"), grid);
    }

    NodePtr NotePage::attachmentsPart()
    {
        auto box = std::make_shared<VBox>(2.0);
        auto attach = toolButton("Attach…", "Copy files into the vault as attachments of this note", [this] { chooseAttachments(); });
        auto top = std::make_shared<HBox>(heading("Attachments"), spring(), attach);
        top->setAlignment(Pos::BOTTOM_LEFT);
        box->getChildren().add(top);
        const auto attachments = store().attachments(note_.id);
        for (const auto& attachment : attachments)
        {
            auto name = linkButton(attachment.fileName, [this, attachment] { host_.openExternally(host_.vault().attachmentFile(attachment).string()); });
            name->setTooltip(std::make_shared<Tooltip>(host_.vault().attachmentFile(attachment).string() + "\n" + formatSize(attachment.size)));
            name->setMaxWidth(150);
            auto insert = toolButton("Insert", "Write this attachment into the text", [this, file = attachment.fileName] {
                modify([&file](const std::string& t, int s, int e) { return edit::insertText(t, s, e, "![[" + file + "]]"); });
            });
            auto remove = std::make_shared<Button>("✕");
            remove->getStyleClass().add("chip-remove");
            remove->setFocusTraversable(false);
            remove->setTooltip(std::make_shared<Tooltip>("Remove the attachment and its file"));
            remove->setOnAction([this, attachment] {
                Alert alert(Alert::AlertType::CONFIRMATION, "Remove the attachment '" + attachment.fileName + "' and delete its file?");
                alert.initOwner(&host_.stage());
                alert.setHeaderText("");
                if (alert.showAndWait() != ButtonType::OK)
                    return;
                host_.vault().removeAttachment(attachment.id);
                later(*this, [this] {
                    rebuildDetails();
                    refresh();
                });
            });
            auto row = std::make_shared<HBox>(2.0, name, spring(), insert, remove);
            row->setAlignment(Pos::CENTER_LEFT);
            box->getChildren().add(row);
        }
        if (attachments.empty())
            box->getChildren().add(styledLabel("Drop files here or on the text.", "dim small"));
        return box;
    }

    NodePtr NotePage::backlinksPart()
    {
        auto box = std::make_shared<VBox>(1.0, heading("Linked from"));
        const auto sources = store().backlinks(note_.id);
        for (const auto& source : sources)
        {
            auto link = linkButton(source.title, [this, id = source.id] { host_.openNote(id, false); });
            link->setTooltip(std::make_shared<Tooltip>(store().pathText(source.id)));
            box->getChildren().add(link);
        }
        if (sources.empty())
            box->getChildren().add(styledLabel("No other note links here.", "dim small"));
        return box;
    }

    NodePtr NotePage::infoPart()
    {
        auto copy = toolButton("Copy link", "Copy a link to this note, to paste it into another note", [this] {
            scene::input::Clipboard::getSystemClipboard().setContent(scene::input::ClipboardContent().putString(store().linkTo(note_.id)));
            host_.showStatus("The link " + store().linkTo(note_.id) + " is in the clipboard.");
        });
        auto top = std::make_shared<HBox>(heading("Note"), spring(), copy);
        top->setAlignment(Pos::BOTTOM_LEFT);
        auto id = styledLabel(note_.uuid, "dim small");
        id->setTooltip(std::make_shared<Tooltip>("The identifier of this note; it never changes"));
        return std::make_shared<VBox>(1.0, top, styledLabel("Created " + formatTime(note_.createdAt), "dim small"), styledLabel("Changed " + formatTime(note_.updatedAt), "dim small"), id);
    }
}
