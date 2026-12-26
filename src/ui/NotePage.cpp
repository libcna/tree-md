#include "core/Platform.hpp"
#include "ui/NotePage.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <utility>

#include <CNAUI/scene/control/skin/TextAreaSkin.hpp>

#include "core/Connections.hpp"
#include "core/HtmlToMarkdown.hpp"
#include "core/NoteTable.hpp"
#include "core/Picture.hpp"
#include "core/PictureEdit.hpp"
#include "core/TableText.hpp"
#include "core/WikiLink.hpp"
#include "ui/Dialogs.hpp"
#include "ui/SidePanels.hpp"
#include "ui/TaskViews.hpp"
#include "ui/WebPictures.hpp"

namespace treemd::ui
{
    namespace
    {
        using scene::input::DragEvent;
        using scene::input::TransferMode;

        constexpr std::size_t MOST_ROWS = 2000; ///< of a table that is taken over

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
        /// A field may live longer than its page, and it loses the focus last of all; @p alive tells.
        void onCommit(const std::shared_ptr<TextField>& field, const std::weak_ptr<int>& alive, std::function<void()> commit)
        {
            field->setOnAction([commit] { commit(); });
            field->focusedProperty().addListener([commit, alive](const auto&, const bool&, const bool& focused) {
                if (!focused && !alive.expired())
                    commit();
            });
        }
    }

    NotePage::NotePage(Host& host, Id noteId) : host_(host)
    {
        build();
        load(noteId);
    }

    NotePage::~NotePage() { close(); }

    void NotePage::close()
    {
        retire();
        detailsLife_.reset();
        fields_.clear();
        if (completion_)
            completion_->hide();
        saveTimer_.stop();
        longestTimer_.stop();
        retryTimer_.stop();
        previewTimer_.stop();
        if (runPane_)
            runPane_->end();
    }

    void NotePage::run(const std::string& info, const std::string& code)
    {
        if (const code::Runner* const runner = code::runnerFor(host_.settings().runners, info))
            runPane_->run(*runner, code);
        else
            host_.showStatus(trim(info).empty() ? "The block does not say its language, as in ```cpp." : "The settings do not say how '" + trim(info) + "' is run.");
    }

    void NotePage::runBlock()
    {
        const auto block = note_.isLocked ? std::nullopt : code::blockAt(editor_->getText(), static_cast<std::size_t>(editor_->getCaretPosition()));
        if (block)
            run(block->info, block->text);
        else
            host_.showStatus("Put the caret into a block of code first, or use the button Run in the preview.");
    }

    void NotePage::build()
    {
        title_ = std::make_shared<TextField>();
        title_->getStyleClass().add("note-title");
        title_->setPromptText("Title");
        HBox::setHgrow(title_, Priority::ALWAYS);
        title_->setOnAction([this] {
            if (commitTitle())
                focusEditor();
        });
        title_->focusedProperty().addListener([this, alive = lifetime()](const auto&, const bool&, const bool& focused) {
            if (!focused && !alive.expired())
                (void)commitTitle();
        });

        star_ = toggle("☆", "Favourite");
        star_->setOnAction([this] {
            store().setFavorite(note_.id, star_->isSelected());
            star_->setText(star_->isSelected() ? "★" : "☆");
            host_.notesChanged();
        });

        lock_ = toggle("Protected", "Protected: nothing of the note can be changed (Ctrl+Shift+P)");
        lock_->setGraphic(lockIcon());
        lock_->setOnAction([this] { host_.command(Host::Command::ToggleProtected, note_.id); });

        encrypted_ = toolButton("Encrypted", "The text is encrypted. A click locks it now.", [this] { host_.command(Host::Command::Lock, note_.id); });
        auto unlock = std::make_shared<Button>("Unlock…");
        unlock->setOnAction([this] { host_.command(Host::Command::Unlock, note_.id); });
        lockedText_ = std::make_shared<Label>();
        auto locked = std::make_shared<VBox>(10.0, lockIcon(), lockedText_, unlock);
        locked->setAlignment(Pos::CENTER);
        lockedPane_ = locked;

        editMode_ = toggle("Source", "Show the markdown source (Ctrl+E switches)");
        splitMode_ = toggle("Split", "Show the source and the preview (Ctrl+E switches)");
        previewMode_ = toggle("Preview", "Show the preview (Ctrl+E switches)");
        editMode_->setOnAction([this] { setMode(Mode::Edit); });
        splitMode_->setOnAction([this] { setMode(Mode::Split); });
        previewMode_->setOnAction([this] { setMode(Mode::Preview); });
        detailsToggle_ = toggle("Details", "Tags, properties, attachments and links to this note");
        detailsToggle_->setOnAction([this] { setDetailsShown(detailsToggle_->isSelected()); });

        auto header = std::make_shared<HBox>(2.0, title_, star_, encrypted_, lock_, std::make_shared<Separator>(geometry::Orientation::VERTICAL), editMode_, splitMode_, previewMode_,
                                             std::make_shared<Separator>(geometry::Orientation::VERTICAL), detailsToggle_);
        header->getStyleClass().add("note-header");
        header->setAlignment(Pos::CENTER_LEFT);
        encrypted_->setMinWidth(Region::USE_PREF_SIZE);
        for (const auto& button : {star_, lock_, editMode_, splitMode_, previewMode_, detailsToggle_})
            button->setMinWidth(Region::USE_PREF_SIZE); // the title gives way

        markdownBar_ = buildMarkdownBar();
        auto findBar = buildFindBar();
        setTop(std::make_shared<VBox>(header, markdownBar_, findBar));
        runPane_ = std::make_shared<RunPane>(host_);
        setBottom(runPane_);

        editor_ = std::make_shared<TextArea>();
        editor_->getStyleClass().add("editor");
        editor_->setWrapText(true);
        editor_->setPromptText("Write markdown here");
        completion_ = std::make_unique<Completion>([this](const Completion::Choice& choice) { later([this, choice] { complete(choice); }); });
        editor_->caretPositionProperty().addListener([this, alive = lifetime()](const auto&, const int&, const int&) {
            // Once a frame, when the place of the caret is known.
            if (alive.expired() || loading_ || completionAsked_)
                return;
            completionAsked_ = true;
            later([this] {
                completionAsked_ = false;
                updateCompletion();
            });
        });
        editor_->focusedProperty().addListener([this, alive = lifetime()](const auto&, const bool&, const bool& focused) {
            if (!focused && !alive.expired())
                completion_->hide();
        });
        // Ctrl and the wheel change the size of the letters.
        const auto zoomable = [this](Node& node, int Settings::*size) {
            node.addEventFilter(scene::input::ScrollEvent::SCROLL, [this, size](scene::input::ScrollEvent& event) {
                if (!event.isShortcutDown() || event.getDeltaY() == 0)
                    return;
                Settings settings = host_.settings();
                settings.*size = std::clamp(settings.*size + (event.getDeltaY() > 0 ? 1 : -1), 8, 40);
                host_.setSettings(settings);
                event.consume();
            });
        };
        zoomable(*editor_, &Settings::editorFontSize);
        editor_->textProperty().addListener([this](const auto&, const std::string&, const std::string&) { textChanged(); });
        editor_->addEventFilter(KeyEvent::KEY_PRESSED, [this](KeyEvent& event) {
            if (editorKey(event))
                event.consume();
        });

        spellMarks_ = std::make_shared<SpellMarks>(host_, *editor_, [this] { paste(); });
        source_ = std::make_shared<StackPane>(editor_, spellMarks_);

        preview_ = std::make_shared<MarkdownView>();
        MarkdownView::Callbacks callbacks;
        callbacks.openLink = [this](const std::string& address) {
            if (startsWith(address, "attachment:"))
            {
                if (const auto file = attachmentNamed(address.substr(11)))
                    host_.openExternally(file->string());
                else
                    host_.showStatus("This note has no attachment '" + address.substr(11) + "'.");
            }
            else
                host_.openExternally(address);
        };
        callbacks.openWikiLink = [this](const std::string& target, bool newTab) {
            save();
            host_.followLink(note_.id, target, newTab);
        };
        callbacks.toggleTask = [this](std::size_t offset) {
            if (refuseChange())
                later([this] { preview_->renderAgain(); }); // the box has switched itself already
            else if (preview_->getMarkdown() != editor_->getText())
            {
                // The preview is a moment behind the text, so the place of the box may be that of another one now.
                later([this] {
                    updatePreview();
                    preview_->renderAgain();
                });
                host_.showStatus("The text has just changed. Click the box again.");
            }
            else if (const auto change = edit::toggleTask(editor_->getText(), offset))
            {
                const auto selection = editor_->getSelection();
                editor_->replaceText(change->start, change->end, change->replacement);
                editor_->selectRange(selection.getStart(), selection.getEnd());
            }
        };
        callbacks.resolveFile = [this](const std::string& source) -> std::optional<std::filesystem::path> {
            if (startsWith(source, "attachment:"))
                return attachmentNamed(source.substr(11));
            const std::filesystem::path path = startsWith(source, "file://") ? platform::pathOfFileAddress(percentDecoded(source)) : std::filesystem::path(source);
            std::error_code error;
            if (path.is_absolute() && platform::isOnThisComputer(path) && std::filesystem::is_regular_file(path, error))
                return path;
            // A plain name is taken as an attachment of the note.
            if (source.find(':') == std::string::npos && source.find('/') == std::string::npos)
                return attachmentNamed(source);
            return std::nullopt;
        };
        callbacks.webPicture = [this](const std::string& address) { return host_.webPicture(address); };
        callbacks.showPicture = [this](const MarkdownView::Picture& picture) { host_.showPicture(picture.image, picture.width); };
        callbacks.pictureMenu = [this](const MarkdownView::Picture& picture, double screenX, double screenY) { showPictureMenu(picture, screenX, screenY); };
        callbacks.lookUp = [this](const std::string& target) {
            const auto found = store().resolveLink(target, note_.id);
            MarkdownView::Target result;
            result.state = found.empty() ? MarkdownView::Target::State::Missing : found.size() == 1 ? MarkdownView::Target::State::Found : MarkdownView::Target::State::Ambiguous;
            // The name as it is written, unless it says nothing to a reader.
            const auto [name, heading] = store().readLink(target);
            if (isUuid(name) ? found.size() == 1 : !heading.empty())
                result.title = shownTarget(isUuid(name) ? found.front().title : name, heading);
            return result;
        };
        callbacks.replaceCode = [this](const std::string& info, const std::string& code) {
            return notetable::isTable(info) ? std::optional(notetable::make(store(), code, note_.id)) : std::nullopt;
        };
        callbacks.codeCopied = [this] { host_.showStatus("The code is on the clipboard."); };
        callbacks.canRun = [this](const std::string& info) { return code::runnerFor(host_.settings().runners, info) != nullptr; };
        callbacks.run = [this](const std::string& info, const std::string& code) { run(info, code); };
        preview_->setCallbacks(std::move(callbacks));
        auto contentsScroll = std::make_shared<ScrollPane>(contents_);
        contentsScroll->getStyleClass().add("contents-scroll");
        contentsScroll->setFitToWidth(true);
        contentsScroll->setHbarPolicy(ScrollPane::ScrollBarPolicy::NEVER);
        contentsScroll->setMaxHeight(px(260)); // the tags and the others below it stay in sight
        contentsPart_ = std::make_shared<VBox>(1.0, heading("Contents"), contentsScroll);
        previewScroll_ = std::make_shared<ScrollPane>(preview_);
        previewScroll_->getStyleClass().add("preview-scroll");
        zoomable(*previewScroll_, &Settings::previewFontSize);
        previewScroll_->addEventHandler(KeyEvent::KEY_PRESSED, [this](KeyEvent& event) {
            if (!event.isShortcutDown() || event.isShiftDown() || event.isAltDown())
                return;
            if (event.getCode() == KeyCode::A)
                preview_->selection().selectAll();
            else if (event.getCode() != KeyCode::C || !preview_->selection().copy())
                return;
            event.consume();
        });
        previewScroll_->setFitToWidth(true);
        // The two sides of the split view move together. Whichever the user touches leads the other one.
        const auto leads = [this](Node& node, bool preview) {
            node.addEventFilter(scene::input::ScrollEvent::SCROLL, [this, preview](scene::input::ScrollEvent&) { previewLeads_ = preview; });
            node.addEventFilter(MouseEvent::MOUSE_PRESSED, [this, preview](MouseEvent&) { previewLeads_ = preview; });
            node.addEventFilter(KeyEvent::KEY_PRESSED, [this, preview](KeyEvent&) { previewLeads_ = preview; });
        };
        leads(*editor_, false);
        leads(*previewScroll_, true);
        const auto align = [this, alive = lifetime()](const auto&, const double&, const double&) {
            if (!alive.expired() && !aligning_)
                askToAlign();
        };
        editor_->scrollTopProperty().addListener(align);
        previewScroll_->vvalueProperty().addListener(align);
        preview_->heightProperty().addListener(align); // the text has changed, or a picture is there now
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
            attachFiles(dialogs::given({files.begin(), files.end()}));
            event.setDropCompleted(true);
            event.consume();
        });

        saveTimer_.setOnFinished([this] { save(); });
        longestTimer_.setOnFinished([this] { save(); });
        retryTimer_.setOnFinished([this] {
            if (titlePending_)
                (void)commitTitle();
            save();
        });
        previewTimer_.setOnFinished([this] {
            if (mode_ != Mode::Edit)
                updatePreview();
            updateContents();
        });
        applySettings();
        layoutContent();
    }

    void NotePage::applySettings()
    {
        const Settings& settings = host_.settings();
        editor_->setFont(Font::font(monospaceFamily(), px(settings.editorFontSize)));
        preview_->setLook(MarkdownView::lookOf(settings));
        spellMarks_->ask();
        runPane_->applySettings();
        if (runners_ != settings.runners || webPictures_ != settings.webPictures)
        {
            runners_ = settings.runners;
            webPictures_ = settings.webPictures;
            preview_->reset(); // the blocks have a button for a language or not
            if (mode_ != Mode::Edit)
                updatePreview();
        }
    }

    NodePtr NotePage::buildMarkdownBar()
    {
        const auto button = [this](const std::string& text, const std::string& tip, Format which) { return toolButton(text, tip, [this, which] { format(which); }); };
        const auto separator = [] {
            auto line = std::make_shared<Separator>(geometry::Orientation::VERTICAL);
            line->setPrefHeight(px(20));
            return line;
        };

        auto bold = button("B", "Bold (Ctrl+B)", Format::Bold);
        bold->setStyle("-fx-font-weight: bold;");
        auto italic = button("I", "Italic (Ctrl+I)", Format::Italic);
        italic->setStyle("-fx-font-style: italic;");

        const auto claude = [](const std::string& text, std::function<void()> action) {
            auto item = std::make_shared<MenuItem>(text);
            item->setOnAction(std::move(action));
            return item;
        };
        auto intelligence = std::make_shared<MenuButton>("AI");
        intelligence->getStyleClass().add("tool-button");
        intelligence->setFocusTraversable(false);
        intelligence->setTooltip(std::make_shared<Tooltip>("Have Claude work on the selected text, or write a new one"));
        intelligence->getItems().addAll(std::vector<std::shared_ptr<MenuItem>>{
            claude("Write a new text here…", [this] { writeWithClaude(); }), claude("Correct the selected text", [this] { askClaude(false); }), claude("Own instruction for the selected text…", [this] { askClaude(true); })});

        auto bar = std::make_shared<FlowPane>(1.0, 1.0); // what has no room goes to the next line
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
            button("— Rule", "Horizontal line (Ctrl+Shift+R)", Format::Rule), separator(), intelligence});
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
                closeFind();
            else if (event.getCode() == KeyCode::ENTER && event.isShiftDown())
                find(false);
            else
                return;
            event.consume();
        });
        findStatus_ = styledLabel("", "dim");
        findBar_ = std::make_shared<HBox>();
        findBar_->getStyleClass().add("find-bar");
        findBar_->setAlignment(Pos::CENTER_LEFT);
        findBar_->getChildren().addAll(std::vector<NodePtr>{std::make_shared<Label>("Find:"), findField_, toolButton("Previous", "The match before (Shift+Enter)", [this] { find(false); }),
                                                            toolButton("Next", "The next match (Enter)", [this] { find(true); }), findStatus_, spring(),
                                                            toolButton("✕", "Close (Esc)", [this] { closeFind(); })});
        findBar_->setVisible(false);
        findBar_->setManaged(false);
        return findBar_;
    }

    std::optional<std::filesystem::path> NotePage::attachmentNamed(const std::string& name)
    {
        if (auto file = host_.vault().attachmentFile(note_.id, name))
            return file;
        return host_.vault().attachmentFile(note_.id, percentDecoded(name));
    }

    void NotePage::closeFind()
    {
        findBar_->setVisible(false);
        findBar_->setManaged(false);
        if (mode_ == Mode::Preview)
            previewScroll_->requestFocus();
        else
            focusEditor();
    }

    void NotePage::load(Id noteId)
    {
        const auto found = store().note(noteId);
        if (!found)
            throw ModelError("The note does not exist.");
        note_ = *found;
        loading_ = true;
        title_->setText(note_.title);
        // A text area forgets its history when it gets another text, but not when it gets the same one. Undoing must never
        // bring back the text of the note before.
        editor_->setText(note_.content + "\n");
        editor_->setText(note_.content);
        loading_ = false;
        modified_ = titlePending_ = false;
        runPane_->end();
        saveTimer_.stop();
        longestTimer_.stop();
        retryTimer_.stop();
        preview_->reset();
        previewLeads_ = false;
        showState();
        if (lockedShown_ != note_.isLocked)
            layoutContent();
        fields_.clear(); // those of the note before were taken over by finish()
        rebuildDetails();
        updateContents();
        if (mode_ != Mode::Edit)
            updatePreview();
        previewScroll_->setVvalue(0);
    }

    void NotePage::showState()
    {
        lockedText_->setText(note_.isLeftBehind ? "The text of this note is encrypted with an earlier password." : "The text of this note is encrypted.");
        star_->setSelected(note_.favorite);
        star_->setText(note_.favorite ? "★" : "☆");
        lock_->setSelected(note_.isProtected);
        title_->setEditable(!note_.isProtected);
        editor_->setEditable(!isFixed());
        spellMarks_->setOn(!isFixed());
        markdownBar_->setDisable(isFixed());
        encrypted_->setVisible(note_.isEncrypted && !note_.isLocked);
        encrypted_->setManaged(note_.isEncrypted && !note_.isLocked);
        editor_->getStyleClass().remove("protected-text");
        if (note_.isProtected)
            editor_->getStyleClass().add("protected-text");
    }

    bool NotePage::refuseChange()
    {
        if (note_.isProtected)
            host_.showStatus("The note is protected. The button Protected or Ctrl+Shift+P takes the protection away.");
        else if (note_.isLocked)
            host_.showStatus("The note is encrypted. Unlock it first.");
        return isFixed();
    }

    bool NotePage::showNote(Id noteId)
    {
        if (noteId == note_.id)
            return true;
        if (!finish())
            return false;
        load(noteId);
        return true;
    }

    bool NotePage::save()
    {
        saveTimer_.stop();
        longestTimer_.stop();
        if (!titlePending_)
            retryTimer_.stop();
        if (!modified_)
            return true;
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
            retryTimer_.playFromStart();
        }
        host_.pageChanged();
        return !modified_;
    }

    bool NotePage::finish()
    {
        const bool titleStored = commitTitle();
        try
        {
            commitFields();
        }
        catch (const std::exception& error)
        {
            host_.showStatus(std::string("The note could not be saved: ") + error.what());
            return false;
        }
        return save() && titleStored;
    }

    void NotePage::refresh()
    {
        const auto found = store().note(note_.id);
        if (!found)
            return;
        const std::string shown = editor_->getText();
        const bool titleTyped = title_->getText() != note_.title && (title_->isFocused() || titlePending_);
        note_ = *found;
        if (!titleTyped || trim(title_->getText()).empty() || note_.isProtected)
            title_->setText(note_.title);
        showState();
        // The text changes below the editor when links are rewritten after another note was renamed.
        if (!modified_ && shown != note_.content)
        {
            // A caret inside of a character would be refused; go back to the start of it.
            int at = std::min(editor_->getCaretPosition(), static_cast<int>(note_.content.size()));
            while (at > 0 && at < static_cast<int>(note_.content.size()) && (static_cast<unsigned char>(note_.content[static_cast<std::size_t>(at)]) & 0xC0) == 0x80)
                --at;
            loading_ = true;
            editor_->setText(note_.content);
            loading_ = false;
            previewLeads_ = false;
            editor_->positionCaret(at);
        }
        rebuildDetails();
        if (mode_ != Mode::Edit)
        {
            updatePreview();
            preview_->refreshLinks(); // they may lead elsewhere now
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
        if (findBar_->isVisible() && !findField_->getText().empty())
            later([this] { showFound(); }); // when the preview has its size
    }

    void NotePage::showFound()
    {
        if (mode_ == Mode::Preview && !preview_->selection().text().empty())
            preview_->selection().reveal();
        else if (mode_ == Mode::Preview || editor_->getSelection().getLength() == 0)
            find(true);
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
        NodePtr center = mode_ == Mode::Preview ? NodePtr(previewScroll_) : NodePtr(source_);
        if (mode_ == Mode::Split)
        {
            content_ = std::make_shared<SplitPane>(source_, previewScroll_);
            content_->setDividerPositions(contentDivider_);
            center = content_;
        }
        lockedShown_ = note_.isLocked;
        if (lockedShown_)
        {
            content_ = nullptr;
            center = lockedPane_;
        }
        if (detailsShown_)
        {
            outer_ = std::make_shared<SplitPane>(center, detailsScroll_);
            outer_->setDividerPositions(outerDivider_);
            center = outer_;
        }
        setCenter(center);
        if (mode_ != Mode::Edit)
        {
            updatePreview();
            preview_->refreshCode(); // it may have been out of sight when a text was stored
        }
        askToAlign();
    }

    void NotePage::refreshTables()
    {
        if (mode_ != Mode::Edit)
            preview_->refreshCode();
    }

    void NotePage::textChanged()
    {
        if (loading_)
            return;
        if (!modified_)
            longestTimer_.playFromStart();
        modified_ = true;
        saveTimer_.playFromStart();
        previewTimer_.playFromStart();
        host_.pageChanged();
    }

    void NotePage::updatePreview()
    {
        previewTimer_.stop();
        preview_->setMarkdown(editor_->getText());
    }

    void NotePage::updateContents()
    {
        auto headings = md::outline(md::parse(editor_->getText()));
        const auto same = [](const md::Heading& a, const md::Heading& b) { return a.level == b.level && a.text == b.text; };
        if (headings_ && std::ranges::equal(headings, *headings_, same))
            return;
        std::vector<NodePtr> rows;
        int least = 6;
        for (const auto& each : headings)
            least = std::min(least, each.level);
        for (std::size_t i = 0; i < headings.size(); ++i)
        {
            auto row = linkButton(headings[i].text.empty() ? "…" : headings[i].text, [this, i] { goToHeading(i); });
            row->getStyleClass().add("contents-row");
            VBox::setMargin(row, geometry::Insets(0, 0, 0, px(12) * (headings[i].level - least)));
            rows.push_back(row);
        }
        contents_->getChildren().setAll(rows);
        contentsPart_->setVisible(!rows.empty());
        contentsPart_->setManaged(!rows.empty());
        headings_ = std::move(headings);
    }

    void NotePage::chooseHeading()
    {
        const auto headings = md::outline(md::parse(editor_->getText()));
        if (headings.empty())
        {
            host_.showStatus("This note has no headings.");
            return;
        }
        if (const auto chosen = dialogs::chooseHeading(host_, headings))
            later([this, number = *chosen] { goToHeading(number); }); // the window has the keyboard again then
    }

    void NotePage::goToHeading(const std::string& text)
    {
        if (const auto found = md::findHeading(md::outline(md::parse(editor_->getText())), text))
            goToHeading(*found);
        else
            host_.showStatus("'" + note_.title + "' has no heading '" + text + "'.");
    }

    void NotePage::goToHeading(std::size_t number)
    {
        const auto headings = md::outline(md::parse(editor_->getText())); // the list may be a moment behind the text
        if (number >= headings.size())
            return;
        const std::size_t offset = headings[number].offset;
        if (mode_ == Mode::Preview)
        {
            updatePreview();
            previewScroll_->layout();
            double y = 0;
            for (const auto& anchor : preview_->anchors())
                if (anchor.offset <= offset)
                    y = anchor.y;
            const double room = preview_->getHeight() - previewScroll_->getViewportBounds().getHeight();
            previewScroll_->setVvalue(room > 0 ? std::clamp(y / room, 0.0, 1.0) : 0);
            previewScroll_->requestFocus();
            return;
        }
        previewLeads_ = false;
        editor_->requestFocus();
        editor_->positionCaret(static_cast<int>(offset));
        // The caret alone would come into sight at the lower edge only.
        later([this, offset] {
            if (const auto skin = std::dynamic_pointer_cast<scene::control::skin::TextAreaSkin>(editor_->getSkin()); skin && offset <= editor_->getText().size())
                editor_->setScrollTop(std::max(0.0, editor_->getScrollTop() + skin->getCharacterBounds(static_cast<int>(offset)).getMinY() - px(6)));
            askToAlign();
        });
    }

    void NotePage::askToAlign()
    {
        if (alignAsked_ || mode_ != Mode::Split)
            return;
        alignAsked_ = true;
        later([this] {
            alignAsked_ = false;
            alignSides();
        });
    }

    void NotePage::alignSides()
    {
        const auto skin = std::dynamic_pointer_cast<scene::control::skin::TextAreaSkin>(editor_->getSkin());
        const double previewHeight = preview_->getHeight(), previewShown = previewScroll_->getViewportBounds().getHeight();
        if (mode_ != Mode::Split || !skin || editor_->getHeight() <= 0 || previewShown <= 0)
            return;
        const double top = editor_->getScrollTop();
        const auto sourceY = [&](std::size_t offset) { return skin->getCharacterBounds(static_cast<int>(offset)).getMinY() + top; };
        const auto content = std::dynamic_pointer_cast<ScrollPane>(editor_->lookup(".scroll-pane"));
        if (!content)
            return;
        const double sourceShown = content->getViewportBounds().getHeight();
        const double sourceHeight = std::max(sourceShown, content->getContent()->getBoundsInParent().getHeight());
        const double sourceRoom = sourceHeight - sourceShown, previewRoom = previewHeight - previewShown;
        if (sourceRoom < 1 || previewRoom < 1)
            return;

        // What is at the upper edge of one side comes to the upper edge of the other one; between the beginnings of two
        // blocks it goes evenly. On the last page the edge goes over into the end, so that both reach it together.
        auto anchors = preview_->anchors();
        const std::size_t length = editor_->getText().size();
        std::erase_if(anchors, [&](const auto& anchor) { return anchor.offset > length; }); // the preview is a little late
        const double from = previewLeads_ ? previewScroll_->getVvalue() * previewRoom : top;
        const auto lead = [&](const MarkdownView::Anchor& anchor) { return previewLeads_ ? anchor.y : sourceY(anchor.offset); };
        const auto next = std::ranges::partition_point(anchors, [&](const auto& anchor) { return lead(anchor) <= from; });
        std::pair<double, double> before{0, 0}, after{sourceHeight, previewHeight}; // in the source and in the preview
        if (next != anchors.begin())
            before = {sourceY(std::prev(next)->offset), std::prev(next)->y};
        if (next != anchors.end())
            after = {sourceY(next->offset), next->y};
        if (previewLeads_)
        {
            std::swap(before.first, before.second);
            std::swap(after.first, after.second);
        }
        const double span = after.first - before.first;
        const double place = span < 0.5 ? before.second : std::lerp(before.second, after.second, std::clamp((from - before.first) / span, 0.0, 1.0));
        const double room = previewLeads_ ? previewRoom : sourceRoom, page = std::min(room, previewLeads_ ? previewShown : sourceShown), target = previewLeads_ ? sourceRoom : previewRoom;
        const double end = std::clamp(1 - (room - from) / page, 0.0, 1.0);
        const double to = std::lerp(std::clamp(place, 0.0, target), target, end);
        aligning_ = true;
        if (previewLeads_)
            editor_->setScrollTop(to);
        else
            previewScroll_->setVvalue(to / previewRoom);
        aligning_ = false;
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
        if (refuseChange())
            return;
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
        if (isFixed())
            return false;
        if (completion_->isShown() && !event.isShortcutDown() && !event.isAltDown())
        {
            if (code == KeyCode::DOWN || code == KeyCode::UP)
                completion_->move(code == KeyCode::DOWN ? 1 : -1);
            else if (code == KeyCode::ENTER || code == KeyCode::TAB)
                complete(Completion::Choice(completion_->chosen()));
            else if (code == KeyCode::ESCAPE)
            {
                if (const auto typed = linkBeingTyped(editor_->getText(), static_cast<std::size_t>(editor_->getCaretPosition())))
                    completionRefused_ = typed->begin;
                completion_->hide();
            }
            else
                return false;
            return true;
        }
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
            const auto change = edit::editTable(editor_->getText(), editor_->getCaretPosition(), shift ? edit::TableAction::PreviousCell : edit::TableAction::NextCell);
            if (change)
                apply(*change);
            else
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
        else if (code == KeyCode::V)
            shift ? editor_->paste() : paste();
        else
            return false;
        return true;
    }

    bool NotePage::pastePicture()
    {
        if (!scene::input::Clipboard::getSystemClipboard().getString().empty())
        {
            // A file manager gives the names as text too; only pictures are meant to be put in.
            const auto pasted = host_.clipboard();
            const auto isPicture = [](const std::filesystem::path& file) { return picture::hasPictureName(file.filename().string()); };
            if (pasted.files.empty() || !std::ranges::all_of(pasted.files, isPicture))
                return false;
            attachFiles(dialogs::given(pasted.files));
            return true;
        }
        const auto pasted = host_.clipboard();
        if (!pasted.files.empty())
        {
            attachFiles(dialogs::given(pasted.files));
            return true;
        }
        if (pasted.picture.empty())
            return false;
        try
        {
            std::string name = "picture " + formatTime(nowMillis()) + pasted.pictureExtension;
            std::ranges::replace(name, ':', '-'); // not every system takes it in a name
            const Attachment attachment = host_.vault().attachData(note_.id, name, pasted.picture);
            modify([&](const std::string& t, int s, int e) { return edit::insertText(t, s, e, "![[" + attachment.fileName + "]]"); });
            rebuildDetails();
            preview_->refreshLinks();
            host_.showStatus("The picture was attached as '" + attachment.fileName + "'.");
        }
        catch (const std::exception& error)
        {
            host_.showStatus(std::string("The picture could not be attached: ") + error.what());
        }
        return true;
    }

    void NotePage::paste()
    {
        if (refuseChange() || pastePicture())
            return;
        const auto markdown = pastedMarkdown();
        if (!markdown)
            return editor_->paste();
        if (markdown->find('\n') == std::string::npos && !startsWith(*markdown, "#"))
            modify([&](const std::string& t, int s, int e) { return edit::insertText(t, s, e, *markdown); });
        else
            modify([&](const std::string& t, int s, int e) { return edit::insertBlock(t, s, e, *markdown); });
        host_.showStatus("Pasted with its form as markdown. Ctrl+Shift+V pastes the plain text.");
    }

    std::optional<std::string> NotePage::pastedMarkdown()
    {
        // In code and in the cells of a table the letters alone are meant.
        const std::string& text = editor_->getText();
        const int caret = editor_->getSelection().getStart();
        if (code::blockAt(std::string(text).insert(static_cast<std::size_t>(caret), "x"), static_cast<std::size_t>(caret)) || edit::isInTable(text, caret)) // "x": also in an empty block
            return std::nullopt;
        if (auto page = html::toMarkdown(host_.clipboard().html))
            return page;
        if (const auto rows = table::ofTabs(scene::input::Clipboard::getSystemClipboard().getString()); rows && rows->size() <= MOST_ROWS)
            return table::toMarkdown(table::literal(*rows));
        return std::nullopt;
    }

    void NotePage::insertTable(const std::vector<std::vector<std::string>>& rows)
    {
        if (rows.empty())
            return host_.showStatus("There are no cells of a table.");
        if (rows.size() > MOST_ROWS)
            return host_.showStatus("The table has " + std::to_string(rows.size()) + " rows. More than " + std::to_string(MOST_ROWS) + " are too many for a note; attach the file instead.");
        modify([&](const std::string& t, int s, int e) { return edit::insertBlock(t, s, e, table::toMarkdown(table::literal(rows))); });
    }

    void NotePage::replaceText(const std::string& text)
    {
        const std::string& old = editor_->getText();
        std::size_t begin = 0, end = 0;
        while (begin < old.size() && begin < text.size() && old[begin] == text[begin])
            ++begin;
        while (end < old.size() - begin && end < text.size() - begin && old[old.size() - 1 - end] == text[text.size() - 1 - end])
            ++end;
        const auto isInside = [](const std::string& where, std::size_t at) { return at < where.size() && (static_cast<unsigned char>(where[at]) & 0xC0) == 0x80; };
        while (begin > 0 && (isInside(old, begin) || isInside(text, begin))) // never a part of a letter
            --begin;
        while (end > 0 && (isInside(old, old.size() - end) || isInside(text, text.size() - end)))
            --end;
        const int caret = editor_->getCaretPosition(), last = static_cast<int>(old.size() - end), grown = static_cast<int>(text.size()) - static_cast<int>(old.size());
        const std::string with = text.substr(begin, text.size() - end - begin);
        editor_->replaceText(static_cast<int>(begin), last, with);
        editor_->positionCaret(caret >= last ? caret + grown : std::min(caret, static_cast<int>(begin)));
        updatePreview();
    }

    void NotePage::showPictureMenu(const MarkdownView::Picture& picture, double screenX, double screenY)
    {
        const auto item = [this](const std::string& text, std::function<void()> action) {
            auto result = std::make_shared<MenuItem>(text);
            result->setMnemonicParsing(false);
            result->setOnAction([this, action = std::move(action)] { later(action); }); // the picture is made anew by most of them
            return result;
        };
        auto widths = std::make_shared<Menu>("Width");
        for (const int width : {150, 250, 400, 600, 800})
            widths->getItems().add(item((picture.chosen == width ? "● " : "    ") + std::to_string(width), [this, picture, width] { setPictureWidth(picture, width); }));
        widths->getItems().add(item("Other width…", [this, picture] {
            const auto text = dialogs::askText(host_, "Width of the picture", "Points, or nothing for its own width:", std::to_string(picture.chosen > 0 ? picture.chosen : static_cast<int>(std::lround(picture.width))));
            if (!text)
                return;
            const std::string number = trim(*text);
            if (number.size() > 5 || !std::ranges::all_of(number, [](char c) { return c >= '0' && c <= '9'; }))
                return host_.showStatus("'" + number + "' is no width.");
            setPictureWidth(picture, number.empty() ? 0 : std::stoi(number));
        }));
        widths->getItems().add(item(std::string(picture.chosen == 0 ? "● " : "    ") + "Its own width", [this, picture] { setPictureWidth(picture, 0); }));

        const bool web = web::isAddress(picture.target);
        std::vector<std::shared_ptr<MenuItem>> items{item("Show large", [this, picture] { host_.showPicture(picture.image, picture.width); }), widths, std::make_shared<SeparatorMenuItem>()};
        if (web)
            items.push_back(item("Keep it as an attachment", [this, address = picture.target] { keepPicture(address); }));
        items.push_back(item(web ? "Open it in the browser" : "Open it with its program", [this, address = picture.target] {
            if (web::isAddress(address))
                host_.openExternally(address);
            else if (const auto file = attachmentNamed(startsWith(address, "attachment:") ? address.substr(11) : address))
                host_.openExternally(file->string());
            else
                host_.openExternally(address);
        }));
        if (web)
            items.push_back(item("Copy its address", [this, address = picture.target] {
                scene::input::ClipboardContent content;
                content.putString(address);
                scene::input::Clipboard::getSystemClipboard().setContent(content);
                host_.showStatus("The address is on the clipboard.");
            }));
        pictureMenu_->getItems().setAll(items);
        pictureMenu_->show(*preview_, screenX, screenY);
    }

    void NotePage::setPictureWidth(const MarkdownView::Picture& picture, int width)
    {
        if (refuseChange())
            return;
        std::string text = editor_->getText();
        if (preview_->getMarkdown() != text)
        {
            updatePreview();
            return host_.showStatus("The text has just changed. Try it again.");
        }
        if (!edit::setPictureWidth(text, picture.target, picture.number, width))
            return host_.showStatus("The width could not be written into the text. Write it yourself: ![name|300](address).");
        if (text != editor_->getText())
            replaceText(text);
    }

    void NotePage::keepPicture(const std::string& address)
    {
        if (refuseChange())
            return;
        const auto picture = host_.webPicture(address);
        const auto format = picture ? picture::formatOf(picture->bytes()) : std::nullopt;
        if (!format)
            return host_.showStatus("The picture is not loaded.");
        const std::string name = web::fileNameOf(address, *format);
        std::string text = editor_->getText();
        if (edit::pictureToAttachment(text, address, name) == 0)
            return host_.showStatus("The address could not be found in the text.");
        try
        {
            const Attachment attachment = host_.vault().attachData(note_.id, name, picture->bytes());
            text = editor_->getText();
            const int count = edit::pictureToAttachment(text, address, attachment.fileName); // the name may have got a number
            replaceText(text);
            rebuildDetails();
            preview_->refreshLinks();
            host_.showStatus("The picture is kept as '" + attachment.fileName + "'" + (count > 1 ? ", and " + std::to_string(count) + " places show it." : "."));
        }
        catch (const std::exception& error)
        {
            host_.showStatus(std::string("The picture could not be kept: ") + error.what());
        }
    }

    void NotePage::updateCompletion()
    {
        const auto caret = static_cast<std::size_t>(editor_->getCaretPosition());
        const auto typed = editor_->isFocused() && !isFixed() && editor_->getSelection().getLength() == 0 ? linkBeingTyped(editor_->getText(), caret) : std::nullopt;
        if (!typed || completionRefused_ != typed->begin)
            completionRefused_.reset();
        const auto skin = std::dynamic_pointer_cast<scene::control::skin::TextAreaSkin>(editor_->getSkin());
        if (!typed || completionRefused_ || !skin)
        {
            completion_->hide();
            return;
        }
        std::vector<Completion::Choice> choices;
        if (typed->embed)
        {
            for (const auto& attachment : store().attachments(note_.id))
                if (searchKey(attachment.fileName).find(searchKey(typed->query)) != std::string::npos && choices.size() < 8)
                    choices.push_back({attachment.fileName, formatSize(attachment.size), attachment.fileName});
        }
        else
        {
            if (!typed->raw)
                addHeadings(typed->query, choices);
            for (const auto& note : store().quickFind(typed->query, 8 - static_cast<int>(choices.size())))
            {
                const std::string link = store().linkTo(note.id, note.alias);
                std::string path = store().pathText(note.id);
                path.erase(path.size() - std::min(path.size(), note.title.size() + 3)); // without the note itself
                choices.push_back({note.alias.empty() ? note.title : note.alias + "  =  " + note.title, path, link.substr(2, link.size() - 4)});
            }
            if (!trim(typed->query).empty())
                for (const auto& wanted : store().wantedNotes(note_.treeId))
                    if (const std::string target = targetOfName(wanted.title); choices.size() < 8 && !target.empty() && searchKey(wanted.title).find(searchKey(trim(typed->query))) != std::string::npos)
                        choices.push_back({wanted.title, "wanted note", target});
        }
        // Below the beginning of the link, so that the list stands still while the user types.
        const auto letter = skin->getCharacterBounds(static_cast<int>(typed->begin) - 1);
        const auto place = editor_->localToScene(geometry::Bounds(letter.getMinX(), letter.getMinY(), letter.getWidth(), letter.getHeight()));
        completion_->show(*editor_, place, std::move(choices), host_.settings());
    }

    void NotePage::addHeadings(const std::string& query, std::vector<Completion::Choice>& choices)
    {
        // The last "#" that has the name of a note before it, as the names may have some themselves.
        for (std::size_t at = query.rfind('#'); at != std::string::npos; at = at == 0 ? std::string::npos : query.rfind('#', at - 1))
        {
            const std::string name = trim(std::string_view(query).substr(0, at)), wanted = searchKey(trim(std::string_view(query).substr(at + 1)));
            std::vector<NoteInfo> notes;
            if (name.empty())
                notes.push_back(note_);
            else
                notes = store().resolveLink(name, note_.id);
            for (const auto& note : notes)
            {
                std::set<std::string> known;
                for (const auto& heading : md::outline(md::parse(note.id == note_.id ? editor_->getText() : store().note(note.id)->content)))
                {
                    const std::string text = linkableHeading(heading.text);
                    if (choices.size() >= 8 || searchKey(text).find(wanted) == std::string::npos || !known.insert(foldCase(text)).second)
                        continue;
                    const std::string own = linkTarget({}, text);
                    std::string target = !name.empty() ? store().targetOf(note.id, text, isUuid(name) ? std::string() : name) : own.size() <= MAX_LINK_TARGET && store().readLink(own).note.empty() ? own : std::string();
                    if (target.empty())
                        continue; // too long for a link
                    if (isUuid(store().readLink(target).note))
                        target += "|" + linkableHeading(shownTarget(note.title, text));
                    choices.push_back({text, name.empty() ? "in this note" : store().pathText(note.id), target});
                }
            }
            if (!notes.empty())
                return;
        }
    }

    void NotePage::complete(const Completion::Choice& choice)
    {
        completion_->hide();
        const std::string text = editor_->getText();
        const auto caret = static_cast<std::size_t>(editor_->getCaretPosition());
        const auto typed = linkBeingTyped(text, caret);
        if (!typed || refuseChange())
            return;
        const bool closed = text.compare(caret, 2, "]]") == 0;
        // The choice has the inner brackets of a raw link itself.
        const std::size_t end = typed->raw && text.compare(caret, 4, "]]]]") == 0 ? caret + 2 : caret;
        editor_->replaceText(static_cast<int>(typed->begin), static_cast<int>(end), choice.insertion + (closed ? "" : "]]"));
        editor_->positionCaret(static_cast<int>(typed->begin + choice.insertion.size() + 2));
        editor_->requestFocus();
    }

    void NotePage::placeCaret(std::optional<std::size_t> place)
    {
        focusEditor();
        editor_->positionCaret(static_cast<int>(std::min(place.value_or(editor_->getText().size()), editor_->getText().size())));
    }

    void NotePage::nextMistake()
    {
        if (mode_ == Mode::Preview)
            setMode(Mode::Split);
        if (!host_.spelling().isActive())
            host_.showStatus("The spell check has no language. Choose one in File, Settings, Spelling.");
        else if (!spellMarks_->next())
            host_.showStatus(note_.isProtected ? "The note is protected." : "No word is spelled wrong.");
    }

    void NotePage::editTable(edit::TableAction action)
    {
        if (refuseChange())
            return;
        const auto change = edit::editTable(editor_->getText(), editor_->getCaretPosition(), action);
        if (!change)
        {
            host_.showStatus(edit::isInTable(editor_->getText(), editor_->getCaretPosition()) ? "A table keeps its head and one column." : "Put the caret into a table of the source first.");
            return;
        }
        apply(*change);
        editor_->requestFocus();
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
        case Format::TableOfNotes: modify([](const std::string& t, int s, int e) { return edit::insertBlock(t, s, e, notetable::EXAMPLE); }); break;
        case Format::TableFromClipboard:
        {
            if (refuseChange())
                break;
            const auto page = html::toMarkdown(host_.clipboard().html);
            if (page && page->find("| --") != std::string::npos)
                modify([&](const std::string& t, int s, int e) { return edit::insertBlock(t, s, e, *page); });
            else
                insertTable(table::readCsv(scene::input::Clipboard::getSystemClipboard().getString()));
            break;
        }
        case Format::TableFromFile:
        {
            if (refuseChange())
                break;
            static std::filesystem::path last;
            const auto files = dialogs::chooseFiles(host_, "Choose a CSV file", last);
            if (files.empty())
                break;
            last = files.front().parent_path();
            std::error_code error;
            if (std::filesystem::file_size(files.front(), error) > 16 * 1024 * 1024 || error)
            {
                host_.showStatus("The file is too large, or it cannot be read.");
                break;
            }
            std::ifstream in(files.front(), std::ios::binary);
            const std::string bytes{std::istreambuf_iterator<char>(in), {}};
            if (table::decoded(bytes).find('\0') != std::string::npos)
                host_.showStatus("This is no text. Save the table as CSV first.");
            else
                insertTable(table::readCsv(table::decoded(bytes)));
            break;
        }
        case Format::Rule: modify(edit::insertRule); break;
        }
    }

    void NotePage::askClaude(bool ownInstruction)
    {
        if (refuseChange())
            return;
        const auto selection = editor_->getSelection();
        const std::string text = editor_->getSelectedText();
        if (mode_ == Mode::Preview || trim(text).empty())
        {
            host_.showStatus("Select the text in the source first.");
            return;
        }
        if (text.size() > 200'000)
        {
            host_.showStatus("The selected text is too long. Select a part of it.");
            return;
        }
        if (note_.isEncrypted && !dialogs::confirm(host_, "Send a part of an encrypted note to Claude?", "The selected text leaves this computer. Only the selection is sent.", "Send"))
            return;
        if (!hasClaude())
            return;

        ai::Request request;
        std::string header = "Correction of the selected text";
        if (ownInstruction)
        {
            const auto instruction = dialogs::askInstruction(host_, text);
            if (!instruction)
                return;
            Settings settings = host_.settings();
            settings.rememberInstruction(*instruction);
            host_.setSettings(settings);
            request = ai::ownInstruction(text, *instruction);
            header = *instruction;
        }
        else
            request = ai::correction(text, host_.settings().aiCorrectionPrompt);
        const auto answer = askedClaude(std::move(request), header, text, [&text](const std::string& result) { return ai::fitted(result, text); });
        if (answer && editor_->getText().substr(static_cast<std::size_t>(selection.getStart()), text.size()) == text)
            takeAnswer(selection.getStart(), selection.getEnd(), *answer);
    }

    void NotePage::writeWithClaude()
    {
        if (refuseChange())
            return;
        if (mode_ == Mode::Preview)
        {
            host_.showStatus("Show the source first (Ctrl+E) and put the caret where the text is to stand.");
            return;
        }
        if (!hasClaude())
            return;
        // Nothing is replaced: a selection stays, and the new text comes behind it.
        const std::string text = editor_->getText();
        const int at = editor_->getSelection().getEnd();
        const ai::Place place{note_.title, text.substr(0, static_cast<std::size_t>(at)), text.substr(static_cast<std::size_t>(at))};

        // The text of an encrypted note goes out only if the user says so each time, and what is written for it is not kept.
        Settings settings = host_.settings();
        bool readsNote = settings.aiReadsNote && !note_.isEncrypted;
        const bool canRead = !trim(text).empty() && text.size() <= 200'000;
        const auto instruction = dialogs::askNewText(host_, canRead, readsNote);
        if (!instruction)
            return;
        readsNote = readsNote && canRead;
        if (note_.isEncrypted)
        {
            if (readsNote && !dialogs::confirm(host_, "Send an encrypted note to Claude?", "The title and the whole text of this note leave this computer.", "Send"))
                return;
        }
        else
        {
            settings.rememberNewText(*instruction);
            if (canRead)
                settings.aiReadsNote = readsNote;
            host_.setSettings(settings);
        }
        const auto answer = askedClaude(ai::newText(*instruction, place, readsNote), *instruction, {}, [&place](const std::string& result) { return ai::unwrapped(result, place); });
        if (answer && !answer->empty() && editor_->getText() == text)
            takeAnswer(at, at, ai::placed(*answer, place));
    }

    bool NotePage::hasClaude()
    {
        if (host_.settings().hasClaude())
            return true;
        const bool byProgram = host_.settings().aiByProgram;
        if (dialogs::confirm(host_, byProgram ? "Claude Code was not found." : "Claude needs an API key.",
                             byProgram ? "The settings say that Claude Code works for Tree MD, but the program is not there. Install it, or write into the settings where it is."
                                       : "The key of the Claude API is put into the settings. It is made at platform.claude.com, and its use is billed there. "
                                         "If you have a Claude plan, Claude Code on this computer can do the work in its place.",
                             "Settings…"))
            dialogs::showSettings(host_, "Claude");
        return host_.settings().hasClaude();
    }

    std::optional<std::string> NotePage::askedClaude(ai::Request request, const std::string& header, const std::string& text, const std::function<std::string(const std::string&)>& fit)
    {
        host_.settings().address(request);
        const ai::Choice choice = host_.aiChoice();
        request.model = choice.model;
        request.effort = choice.effort;
        return dialogs::runAi(host_, header, request, text, fit);
    }

    void NotePage::takeAnswer(int from, int to, const std::string& answer)
    {
        if (save())
            store().keepVersion(note_.id);
        editor_->replaceText(from, to, answer);
        editor_->selectRange(from, from + static_cast<int>(answer.size()));
        editor_->requestFocus();
    }

    bool NotePage::commitTitle()
    {
        if (loading_ || note_.isProtected)
            return true;
        const std::string text = trim(title_->getText());
        if (text.empty())
            title_->setText(note_.title);
        if (text.empty() || text == note_.title)
        {
            titlePending_ = false;
            return true;
        }
        try
        {
            titlePending_ = false;
            host_.renameNote(note_.id, text);
        }
        catch (const std::exception& error)
        {
            titlePending_ = true;
            retryTimer_.playFromStart();
            host_.showStatus(std::string("The title could not be saved: ") + error.what());
            host_.pageChanged();
        }
        return !titlePending_;
    }

    void NotePage::insertNoteLink()
    {
        if (refuseChange())
            return;
        const auto chosen = host_.chooseNote("Link to a note");
        if (!chosen)
        {
            focusEditor();
            return;
        }
        modify([this, &chosen](const std::string& t, int s, int e) {
            // A selected text becomes what the link shows.
            const std::string selected = trim(t.substr(static_cast<std::size_t>(s), static_cast<std::size_t>(e - s)));
            return edit::insertText(t, s, e, store().linkTo(*chosen, selected.find_first_of("[]|\n") == std::string::npos ? selected : std::string()));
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
        findBar_->setVisible(true);
        findBar_->setManaged(true);
        if (const std::string selected = mode_ == Mode::Preview ? preview_->selection().text() : editor_->getSelectedText(); !selected.empty() && selected.find('\n') == std::string::npos)
            findField_->setText(selected);
        findField_->requestFocus();
        findField_->selectAll();
    }

    void NotePage::find(bool forward)
    {
        const std::string wanted = findField_->getText();
        if (wanted.empty())
        {
            findStatus_->setText("");
            return;
        }
        const auto tell = [this](PreviewSelection::Found found) { findStatus_->setText(std::to_string(found.index) + " of " + std::to_string(found.count)); };
        if (mode_ == Mode::Preview) // what the reader sees, which is not all that is in the source
        {
            updatePreview();
            if (const auto found = preview_->selection().find(wanted, forward))
                tell(*found);
            else
                findStatus_->setText("Not found");
            return;
        }
        const auto places = edit::placesOf(editor_->getText(), wanted);
        if (places.empty())
        {
            findStatus_->setText("Not found");
            return;
        }
        const auto selection = editor_->getSelection();
        const auto next = std::ranges::lower_bound(places, static_cast<std::size_t>(forward ? selection.getEnd() : selection.getStart()));
        const auto chosen = forward ? (next == places.end() ? places.begin() : next) : std::prev(next == places.begin() ? places.end() : next);
        const PreviewSelection::Found found{static_cast<int>(chosen - places.begin()) + 1, static_cast<int>(places.size())};
        tell(found);
        previewLeads_ = false;
        editor_->selectRange(static_cast<int>(*chosen), static_cast<int>(*chosen + wanted.size()));
        if (mode_ == Mode::Split)
        {
            updatePreview();
            preview_->selection().findSame(wanted, found);
        }
    }

    void NotePage::attachFiles(const dialogs::Given& files)
    {
        if (refuseChange())
            return;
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
        preview_->refreshLinks(); // the text may have named the files before they were there
        host_.showStatus(attached == 1 ? "1 file attached." : std::to_string(attached) + " files attached.");
    }

    void NotePage::chooseAttachments()
    {
        if (refuseChange())
            return;
        static std::filesystem::path last; // where files were taken from the last time
        const auto files = dialogs::chooseFiles(host_, "Attach files to '" + note_.title + "'", last);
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

    void NotePage::commitFields()
    {
        for (const auto& field : std::vector(fields_))
            field.take();
    }

    bool NotePage::isTypingDetails() const
    {
        const std::string title = trim(title_->getText());
        return !note_.isProtected && ((!title.empty() && title != note_.title) || std::ranges::any_of(fields_, [](const Field& field) { return field.isTyped(); }));
    }

    void NotePage::rebuildDetails()
    {
        // This happens at any time, as when another program changes some other note. Half a word is neither lost nor stored then.
        const auto before = std::exchange(fields_, {});
        const auto focused = std::ranges::find_if(before, [](const Field& field) { return field.node->isFocused(); });
        const Field* const present = focused == before.end() ? nullptr : &*focused;
        detailsLife_ = std::make_shared<int>(); // the fields of before lose the focus now, which does not mean that the user is done
        details_->getChildren().setAll(std::vector<NodePtr>{contentsPart_, tasksPart(), tagsPart(), aliasesPart(), propertiesPart(), sourcesPart(), attachmentsPart(), backlinksPart(), linkedNotesPart_ = linkedNotesPart(), mentionsPart_ = mentionsPart(), similarPart_ = similarPart(), infoPart()});
        for (const auto& old : before)
        {
            const auto now = std::ranges::find_if(fields_, [name = old.name()](const Field& field) { return field.name() == name; });
            if (now == fields_.end())
                continue;
            if (old.isNew ? !old.node->getText().empty() : old.isTyped())
                now->node->setText(old.node->getText());
            if (&old != present)
                continue;
            now->node->requestFocus();
            const int length = now->node->getLength();
            now->node->selectRange(std::min(old.node->getAnchor(), length), std::min(old.node->getCaretPosition(), length));
        }
    }

    NodePtr NotePage::tagsPart()
    {
        auto chips = std::make_shared<FlowPane>(4.0, 4.0);
        for (const auto& tag : store().tags(note_.id))
        {
            auto name = linkButton(tag, [this, tag] { host_.searchFor(tag.find(' ') == std::string::npos ? "tag:" + tag : "tag:\"" + tag + "\""); });
            name->setTooltip(std::make_shared<Tooltip>("Show the notes with this tag"));
            auto remove = std::make_shared<Button>("✕");
            remove->getStyleClass().add("chip-remove");
            remove->setFocusTraversable(false);
            remove->setOnAction([this, tag] {
                store().removeTag(note_.id, tag);
                later([this] {
                    rebuildDetails();
                    host_.notesChanged();
                });
            });
            auto chip = std::make_shared<HBox>(name);
            if (!note_.isProtected)
                chip->getChildren().add(remove);
            chip->getStyleClass().add("tag-chip");
            chip->setAlignment(Pos::CENTER_LEFT);
            chips->getChildren().add(chip);
        }
        if (note_.isProtected)
            return std::make_shared<VBox>(4.0, heading("Tags"), chips);
        auto add = std::make_shared<TextField>();
        add->setPromptText("Add a tag");
        add->setOnAction([this, field = add.get()] {
            // Several tags may be given at once, with commas between them.
            bool added = false;
            for (const auto& name : split(field->getText(), ','))
                added = store().addTag(note_.id, name) || added;
            field->clear();
            if (added)
                later([this] {
                    rebuildDetails();
                    host_.notesChanged();
                });
        });
        fields_.push_back({[] { return "tag"; }, add, true, [] { return false; }, [] {}});
        return std::make_shared<VBox>(4.0, heading("Tags"), chips, add);
    }

    NodePtr NotePage::aliasesPart()
    {
        auto chips = std::make_shared<FlowPane>(4.0, 4.0);
        for (const auto& alias : store().aliases(note_.id))
        {
            auto name = std::make_shared<Label>(alias);
            name->setTooltip(std::make_shared<Tooltip>("[[" + alias + "]] leads to this note, too"));
            auto chip = std::make_shared<HBox>(name);
            if (!note_.isProtected)
            {
                auto remove = std::make_shared<Button>("✕");
                remove->getStyleClass().add("chip-remove");
                remove->setFocusTraversable(false);
                remove->setOnAction([this, alias] {
                    store().removeAlias(note_.id, alias);
                    later([this] {
                        rebuildDetails();
                        host_.notesChanged();
                    });
                });
                chip->getChildren().add(remove);
            }
            chip->getStyleClass().add("tag-chip");
            chip->setAlignment(Pos::CENTER_LEFT);
            chips->getChildren().add(chip);
        }
        if (note_.isProtected)
            return std::make_shared<VBox>(4.0, heading("Aliases"), chips);
        auto add = std::make_shared<TextField>();
        add->setPromptText("Add another name");
        add->setTooltip(std::make_shared<Tooltip>("Links and searches find the note by it as by its title."));
        add->setOnAction([this, field = add.get()] {
            const std::string name = trim(field->getText()); // may have a comma in it, so there is one at a time
            if (name.empty())
                return;
            try
            {
                const auto same = store().resolveLink(name); // before it is this note, too
                const auto other = std::ranges::find_if(same, [this](const NoteInfo& each) { return each.id != note_.id; });
                if (other != same.end() && !isUuid(name) &&
                    !dialogs::confirm(host_, "Call this note '" + name + "', too?", "'" + store().pathText(other->id) + "' is called so already. Links to this name will ask which note is meant.", "Add the alias"))
                    return;
                if (!store().addAlias(note_.id, name))
                    return host_.showStatus("The note is called '" + name + "' already.");
            }
            catch (const std::exception& error)
            {
                return host_.showStatus(error.what());
            }
            field->clear();
            host_.nameGiven(note_.id, name);
            later([this] {
                rebuildDetails();
                host_.notesChanged();
            });
        });
        fields_.push_back({[] { return "alias"; }, add, true, [] { return false; }, [] {}});
        return std::make_shared<VBox>(4.0, heading("Aliases"), chips, add);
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
            key->setEditable(!note_.isProtected);
            value->setEditable(!note_.isProtected);
            // The fields belong to this note, also when the page shows another one by the time they lose the focus.
            const auto name = std::make_shared<std::string>(property.key);
            const auto takeKey = [this, id = note_.id, name, field = key.get()] {
                const std::string wanted = trim(field->getText());
                if (wanted == *name)
                    return false;
                if (store().renameProperty(id, *name, wanted))
                {
                    if (Store::isLook(*name) || Store::isLook(wanted))
                        host_.notesChanged(); // the tree shows it
                    *name = wanted;
                    return true;
                }
                field->setText(*name);
                return false;
            };
            // Only what was changed in this field: the value may have been given a new one elsewhere.
            const auto known = std::make_shared<std::string>(property.value);
            const auto takeValue = [this, id = note_.id, name, known, field = value.get()] {
                if (field->getText() == *known)
                    return;
                for (const auto& stored : store().properties(id))
                    if (stored.key == *name)
                        store().setProperty(id, *name, field->getText());
                *known = field->getText();
                if (Store::isLook(*name))
                    host_.notesChanged();
            };
            if (!note_.isProtected)
            {
                onCommit(key, detailsLife_, [this, takeKey] {
                    if (takeKey())
                        later([this] { rebuildDetails(); });
                });
                onCommit(value, detailsLife_, takeValue);
                fields_.push_back({[name] { return "key of " + *name; }, key, false, [key, name] { return trim(key->getText()) != *name; }, [key, takeKey] { (void)takeKey(); }});
                fields_.push_back({[name] { return "value of " + *name; }, value, false, [value, known] { return value->getText() != *known; }, [value, takeValue] { takeValue(); }});
            }
            auto remove = std::make_shared<Button>("✕");
            remove->getStyleClass().add("chip-remove");
            remove->setFocusTraversable(false);
            remove->setOnAction([this, id = note_.id, name] {
                store().removeProperty(id, *name);
                if (Store::isLook(*name))
                    host_.notesChanged();
                later([this] { rebuildDetails(); });
            });
            grid->add(key, 0, row);
            grid->add(value, 1, row);
            if (!note_.isProtected)
                grid->add(remove, 2, row);
            ++row;
        }
        if (note_.isProtected)
            return std::make_shared<VBox>(4.0, heading("Properties"), grid);
        auto newKey = std::make_shared<TextField>();
        newKey->setPromptText("Key");
        newKey->setPrefColumnCount(7);
        auto newValue = std::make_shared<TextField>();
        newValue->setPromptText("Value");
        GridPane::setHgrow(*newValue, Priority::ALWAYS);
        const auto take = [this, id = note_.id, key = newKey.get(), value = newValue.get()] {
            if (trim(key->getText()).empty())
                return false;
            store().setProperty(id, key->getText(), value->getText());
            if (Store::isLook(key->getText()))
                host_.notesChanged();
            key->clear();
            value->clear();
            return true;
        };
        const auto add = [this, take, key = newKey.get()] {
            key->requestFocus(); // for the next one, or because it is missing
            if (take())
                later([this] { rebuildDetails(); });
        };
        // Without Enter it counts when both are there.
        const auto isWhole = [newKey, newValue] { return !trim(newKey->getText()).empty() && !newValue->getText().empty(); };
        fields_.push_back({[] { return "new value"; }, newValue, true, [] { return false; }, [] {}});
        fields_.push_back({[] { return "new key"; }, newKey, true, isWhole, [isWhole, take] {
                               if (isWhole())
                                   (void)take();
                           }});
        newKey->setOnAction([value = newValue.get()] { value->requestFocus(); });
        newValue->setOnAction(add);
        grid->add(newKey, 0, row);
        grid->add(newValue, 1, row);
        return std::make_shared<VBox>(4.0, heading("Properties"), grid);
    }

    void NotePage::editSource(const Citation& citation)
    {
        if (!dialogs::editCitation(host_, citation))
            return;
        rebuildDetails();
        host_.notesChanged();
    }

    NodePtr NotePage::sourcesPart()
    {
        auto box = std::make_shared<VBox>(2.0);
        auto add = toolButton("Add a source…", "Say from which book, page of the web or the like this note has something", [this] {
            later([this] {
                Citation citation;
                citation.noteId = note_.id;
                editSource(citation);
            });
        });
        auto top = std::make_shared<HBox>(heading("Sources"), spring());
        if (!note_.isProtected)
            top->getChildren().add(add);
        top->setAlignment(Pos::BOTTOM_LEFT);
        box->getChildren().add(top);
        const auto citations = Sources(store()).of(note_.id);
        for (const auto& citation : citations)
        {
            auto name = linkButton(citation.source.title, [this, id = citation.source.id] { later([this, id] { host_.command(Host::Command::Sources, id); }); });
            name->setTooltip(std::make_shared<Tooltip>(citation.text() + (citation.source.url.empty() ? "" : "\n" + citation.source.url)));
            name->setMaxWidth(170);
            auto row = std::make_shared<HBox>(2.0, name, spring());
            if (!note_.isProtected)
            {
                auto change = toolButton("Edit", "Another page, chapter or remark", [this, citation] { later([this, citation] { editSource(citation); }); });
                auto remove = std::make_shared<Button>("✕");
                remove->getStyleClass().add("chip-remove");
                remove->setFocusTraversable(false);
                remove->setTooltip(std::make_shared<Tooltip>("The note does not refer to it any more; the source stays"));
                remove->setOnAction([this, id = citation.id] {
                    Sources(store()).removeCitation(id);
                    later([this] {
                        rebuildDetails();
                        host_.notesChanged();
                    });
                });
                row->getChildren().addAll(change, remove);
            }
            row->setAlignment(Pos::CENTER_LEFT);
            box->getChildren().add(row);
            if (const std::string place = citation.place(); !place.empty() || !citation.remark.empty())
            {
                auto detail = styledLabel(place + (place.empty() || citation.remark.empty() ? "" : "; ") + citation.remark, "dim small");
                detail->setWrapText(true);
                detail->setPadding(Insets(0, 0, 3, 4));
                box->getChildren().add(detail);
            }
        }
        return box;
    }

    NodePtr NotePage::attachmentsPart()
    {
        auto box = std::make_shared<VBox>(2.0);
        auto attach = toolButton("Attach…", "Copy files into the vault as attachments of this note", [this] { chooseAttachments(); });
        auto top = std::make_shared<HBox>(heading("Attachments"), spring());
        if (!note_.isProtected)
            top->getChildren().add(attach);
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
                if (!dialogs::confirm(host_, "Remove '" + attachment.fileName + "'?", "The file in the vault is deleted.", "Remove"))
                    return;
                try
                {
                    host_.vault().removeAttachment(attachment.id);
                }
                catch (const std::exception& error)
                {
                    dialogs::showError(host_, "That did not work.", error.what());
                }
                later([this] { refresh(); });
            });
            auto row = std::make_shared<HBox>(2.0, name, spring());
            if (!note_.isProtected)
                row->getChildren().addAll(insert, remove);
            row->setAlignment(Pos::CENTER_LEFT);
            box->getChildren().add(row);
        }
        if (attachments.empty())
            box->getChildren().add(styledLabel(note_.isProtected ? "None" : "Drop files here or on the text.", "dim small"));
        return box;
    }

    NodePtr NotePage::tasksPart()
    {
        Tasks tasks(store());
        auto top = std::make_shared<FlowPane>(2.0, 0.0); // the buttons go to the next line in a narrow panel
        top->getChildren().addAll(std::vector<NodePtr>{heading("Tasks"), toolButton("+ Task", "New task for this note", [this] { host_.command(Host::Command::NewTask, note_.id); }),
                                          toolButton("+ Reminder", "Bring this note back to mind after some days (Ctrl+Shift+Y)", [this] { host_.command(Host::Command::NewReminder, note_.id); })});
        top->setRowValignment(geometry::VPos::BASELINE);
        auto box = std::make_shared<VBox>(1.0, top);
        const std::string day = today();
        for (const auto& task : tasks.ofNote(note_.id, false))
            box->getChildren().add(taskRow(host_, task, day, false));
        for (const auto& reminder : tasks.remindersOf(note_.id))
            box->getChildren().add(reminderRow(host_, reminder, false));
        return box;
    }

    NodePtr NotePage::notesPart(const std::string& name, const std::vector<NoteInfo>& notes, const std::string& none)
    {
        auto box = std::make_shared<VBox>(1.0, heading(name));
        for (const auto& note : notes)
        {
            auto link = linkButton(note.title, [this, id = note.id] { host_.openNote(id, false); });
            link->setTooltip(std::make_shared<Tooltip>(store().pathText(note.id)));
            box->getChildren().add(link);
        }
        if (notes.empty())
            box->getChildren().add(styledLabel(none, "dim small"));
        return box;
    }

    NodePtr NotePage::backlinksPart() { return notesPart("Linked from", store().backlinks(note_.id), "No other note links here."); }

    NodePtr NotePage::linkedNotesPart() { return notesPart("Linked to", store().linkedNotes(note_.id), "No links to other notes."); }

    namespace
    {
        constexpr const char* MENTIONS_OPEN = "details.mentions";
        constexpr const char* SIMILAR_OPEN = "details.similar";
    }

    NodePtr NotePage::opener(const std::string& name, const std::string& setting, const std::string& tooltip)
    {
        const bool isOpen = !store().setting(setting).empty();
        auto button = std::make_shared<Button>((isOpen ? "▾ " : "▸ ") + name);
        button->getStyleClass().add("side-toggle");
        button->setFocusTraversable(false);
        button->setTooltip(std::make_shared<Tooltip>(tooltip));
        button->setOnAction([this, setting, isOpen] {
            store().setSetting(setting, isOpen ? "" : "open");
            later([this] { refreshConnections(); }); // the button is a part of it
        });
        return button;
    }

    NodePtr NotePage::mentionsPart()
    {
        auto box = std::make_shared<VBox>(1.0, opener("Unlinked mentions", MENTIONS_OPEN, "Places where a text has the name of a note but no link to it"));
        if (store().setting(MENTIONS_OPEN).empty())
            return box;
        const Mentions found = unlinkedMentions(store(), note_.id);
        const auto add = [&](const std::string& title, const std::vector<Mention>& mentions, bool isHere, bool more) {
            if (mentions.empty())
                return;
            box->getChildren().add(styledLabel(title, "dim small"));
            for (const auto& mention : mentions)
            {
                auto name = linkButton(mention.note.title, [this, id = mention.note.id] { host_.openNote(id, false); });
                name->setTooltip(std::make_shared<Tooltip>(store().pathText(mention.note.id)));
                name->setMaxWidth(px(150));
                auto row = std::make_shared<HBox>(2.0, name, spring());
                if (mention.canLink)
                    row->getChildren().add(toolButton("Link", isHere ? "Make a link of these words" : "Make a link to this note of these words, in the other one", [this, isHere, id = mention.note.id] {
                        later([this, isHere, id] { host_.linkMention(isHere ? note_.id : id, isHere ? id : note_.id); });
                    }));
                else if (!isHere)
                {
                    auto lock = lockIcon();
                    Tooltip::install(*lock, std::make_shared<Tooltip>("This note is protected."));
                    row->getChildren().add(lock);
                }
                row->setAlignment(Pos::CENTER_LEFT);
                auto words = std::make_shared<TextFlow>();
                words->getChildren().setAll(snippetParts(mention.before + "\x01" + mention.phrase + "\x02" + mention.after));
                box->getChildren().addAll(std::vector<NodePtr>{row, words});
            }
            if (more)
                box->getChildren().add(styledLabel("There may be more.", "dim small"));
        };
        add("In this note", found.here, true, found.moreHere);
        add("In other notes", found.elsewhere, false, found.moreElsewhere);
        std::string rest;
        if (found.here.empty() && found.elsewhere.empty())
            rest = "None in this tree.";
        for (const auto& name : found.tooCommon)
            rest += (rest.empty() ? "" : " ") + ("'" + name + "' is in too many notes to be looked for.");
        if (note_.isEncrypted)
            rest += (rest.empty() ? std::string() : " ") + "The text of this note is encrypted and was not looked at.";
        if (!rest.empty())
        {
            auto label = styledLabel(rest, "dim small");
            label->setWrapText(true);
            box->getChildren().add(label);
        }
        return box;
    }

    NodePtr NotePage::similarPart()
    {
        auto box = std::make_shared<VBox>(1.0, opener("Similar notes", SIMILAR_OPEN, "Notes with the same seldom words or tags, without those that a link connects with this one"));
        if (store().setting(SIMILAR_OPEN).empty())
            return box;
        const auto notes = similarNotes(store(), note_.id);
        for (const auto& similar : notes)
        {
            auto link = linkButton(similar.note.title, [this, id = similar.note.id] { host_.openNote(id, false); });
            std::string both;
            if (!similar.words.empty())
                both += "\nBoth have: " + join(similar.words, ", ");
            if (!similar.tags.empty())
                both += "\nTags of both: " + join(similar.tags, ", ");
            link->setTooltip(std::make_shared<Tooltip>(store().pathText(similar.note.id) + both));
            box->getChildren().add(link);
        }
        if (notes.empty())
            box->getChildren().add(styledLabel("None in this tree.", "dim small"));
        return box;
    }

    void NotePage::refreshConnections()
    {
        auto& parts = details_->getChildren();
        const auto renew = [&parts](NodePtr& part, const NodePtr& now) {
            for (int i = 0; i < static_cast<int>(parts.size()); ++i)
                if (parts.get(i) == part)
                    parts.set(i, now);
            part = now;
        };
        renew(linkedNotesPart_, linkedNotesPart());
        renew(mentionsPart_, mentionsPart());
        renew(similarPart_, similarPart());
    }

    NodePtr NotePage::infoPart()
    {
        auto copy = toolButton("Copy link", "Copy a link to this note, to paste it into another note", [this] {
            scene::input::Clipboard::getSystemClipboard().setContent(scene::input::ClipboardContent().putString(store().linkTo(note_.id)));
            host_.showStatus("The link " + store().linkTo(note_.id) + " is in the clipboard.");
        });
        auto history = toolButton("History", "Earlier states of this note (Ctrl+Shift+H)", [this] { host_.command(Host::Command::History, note_.id); });
        auto top = std::make_shared<HBox>(heading("Note"), spring(), history, copy);
        top->setAlignment(Pos::BOTTOM_LEFT);
        auto id = styledLabel(note_.uuid, "dim small");
        id->setTooltip(std::make_shared<Tooltip>("The identifier of this note; it never changes"));
        return std::make_shared<VBox>(1.0, top, styledLabel("Created " + formatTime(note_.createdAt), "dim small"), styledLabel("Changed " + formatTime(note_.updatedAt), "dim small"), id);
    }
}
