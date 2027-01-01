#include "treemd/ui/NotePage.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <set>
#include <utility>

#include <QAbstractTextDocumentLayout>
#include <QBoxLayout>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QIconEngine>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMimeData>
#include <QPainter>
#include <QPlainTextEdit>
#include <QScopedValueRollback>
#include <QScrollBar>
#include <QTextBlock>
#include <QTextLayout>
#include <QUrl>
#include <QWheelEvent>

#include "treemd/core/HtmlToMarkdown.hpp"
#include "treemd/core/NoteEmbed.hpp"
#include "treemd/core/NoteTable.hpp"
#include "treemd/core/Picture.hpp"
#include "treemd/core/PictureEdit.hpp"
#include "treemd/core/Platform.hpp"
#include "treemd/core/TableText.hpp"
#include "treemd/core/WikiLink.hpp"
#include "treemd/ui/Clipboard.hpp"
#include "treemd/ui/Dialogs.hpp"
#include "treemd/ui/EditorText.hpp"
#include "treemd/ui/WebPictures.hpp"

// The page itself: the header, the text and the preview. The details at the right are in NoteDetails.cpp.
namespace treemd::ui
{
    namespace
    {
        constexpr std::size_t MOST_ROWS = 2000; ///< of a table that is taken over

        bool hasFiles(const QMimeData& data)
        {
            return data.hasUrls() && std::ranges::any_of(data.urls(), &QUrl::isLocalFile);
        }

        /// The field for the source of a note.
        class Editor : public PlainField
        {
        public:
            Editor()
            {
                setClass(this, "editor");
                setFrameShape(QFrame::NoFrame);
                setPlaceholderText("Write markdown here");
                // The room around the text is a part of the field.
                setBackgroundRole(QPalette::Base);
                setAutoFillBackground(true);
                setViewportMargins(5, 0, 5, 0);
            }

        protected:
            void changeEvent(QEvent* event) override
            {
                QPlainTextEdit::changeEvent(event);
                if (event->type() == QEvent::FontChange)
                    setTabStopDistance(8 * QFontMetricsF(font()).horizontalAdvance(' '));
            }
            void keyPressEvent(QKeyEvent* event) override
            {
                // What is typed in one go is undone word by word.
                const QString typed = event->text();
                const int before = textCursor().position() - 1;
                if (typed.size() == 1 && typed.front().isSpace() && before >= 0 && !document()->characterAt(before).isSpace())
                    endUndoStep(*this);
                QPlainTextEdit::keyPressEvent(event);
            }
            /// Files are not dropped into the text: they are for the page.
            [[nodiscard]] bool canInsertFromMimeData(const QMimeData* source) const override { return !hasFiles(*source) && QPlainTextEdit::canInsertFromMimeData(source); }
        };

        /// The sign on the button that protects a note, in the colour that holds now.
        class LockEngine : public QIconEngine
        {
        public:
            void paint(QPainter* painter, const QRect& box, QIcon::Mode, QIcon::State) override { drawLock(*painter, box, theme().lock); }
            [[nodiscard]] QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State state) override
            {
                QPixmap picture(size);
                picture.fill(Qt::transparent);
                QPainter painter(&picture);
                paint(&painter, QRect(QPoint(0, 0), size), mode, state);
                return picture;
            }
            [[nodiscard]] QIconEngine* clone() const override { return new LockEngine(*this); }
        };

        QPushButton* toggle(const std::string& text, const std::string& tip)
        {
            auto* const made = toolButton(text, tip);
            made->setCheckable(true);
            return made;
        }

        /// The editor breaks its paragraphs into lines when they come into sight, and scrolls by these lines. This does it for all
        /// of them, so that the numbers of the lines are right.
        void layOutLines(const QPlainTextEdit& editor)
        {
            const auto* const layout = editor.document()->documentLayout();
            for (QTextBlock block = editor.document()->begin(); block.isValid(); block = block.next())
                (void)layout->blockBoundingRect(block);
        }
        /// The line that a place in the text is on, after layOutLines().
        int lineAt(const QPlainTextEdit& editor, int place)
        {
            const QTextBlock block = editor.document()->findBlock(place);
            const QTextLine line = block.isValid() ? block.layout()->lineForTextPosition(place - block.position()) : QTextLine();
            return std::max(0, block.firstLineNumber()) + (line.isValid() ? line.lineNumber() : 0);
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
        life_.reset();
        detailsLife_.reset();
        fields_.clear();
        for (QObject* const sender : std::initializer_list<QObject*>{title_, editor_, editor_->verticalScrollBar(), preview_->verticalScrollBar()})
            sender->disconnect(this);
        completion_->hide();
        saveTimer_.stop();
        longestTimer_.stop();
        retryTimer_.stop();
        previewTimer_.stop();
        runPane_->end();
    }

    void NotePage::later(std::function<void()> action)
    {
        ui::later(this, [alive = std::weak_ptr(life_), action = std::move(action)] {
            if (!alive.expired())
                action();
        });
    }

    void NotePage::onFocusLost(QLineEdit* field, std::weak_ptr<int> alive, std::function<void()> action)
    {
        class Watch : public QObject
        {
        public:
            Watch(QObject* field, std::weak_ptr<int> alive, std::function<void()> action) : QObject(field), alive_(std::move(alive)), action_(std::move(action))
            {
                field->installEventFilter(this);
            }
            bool eventFilter(QObject*, QEvent* event) override
            {
                // The menu of the field itself does not count.
                if (event->type() == QEvent::FocusOut && static_cast<const QFocusEvent&>(*event).reason() != Qt::PopupFocusReason && !alive_.expired())
                    action_();
                return false;
            }

        private:
            std::weak_ptr<int> alive_;
            std::function<void()> action_;
        };
        new Watch(field, std::move(alive), std::move(action));
    }

    std::string NotePage::source() const { return textOf(*editor_); }

    void NotePage::run(const std::string& info, const std::string& code)
    {
        if (const core::code::Runner* const runner = core::code::runnerFor(host_.settings().runners, info))
            runPane_->run(*runner, code);
        else
            host_.showStatus(core::utils::trim(info).empty() ? "The block does not say its language, as in ```cpp." : "The settings do not say how '" + core::utils::trim(info) + "' is run.");
    }

    void NotePage::runBlock()
    {
        const auto block = note_.isLocked ? std::nullopt : core::code::blockAt(source(), static_cast<std::size_t>(caretOf(*editor_)));
        if (block)
            run(block->info, block->text);
        else
            host_.showStatus("Put the caret into a block of code first, or use the button Run in the preview.");
    }

    // --- how the page is made ---------------------------------------------------------------------------------

    void NotePage::build()
    {
        setAcceptDrops(true); // files become attachments
        header_ = buildHeader();
        markdownBar_ = buildMarkdownBar();
        findBar_ = buildFindBar();
        buildEditor();
        buildPreview();
        buildDetails();

        lockedText_ = label("");
        auto* const locked = new QFrame;
        setClass(locked, "locked-pane");
        auto* const middle = new QVBoxLayout(locked);
        middle->setSpacing(10);
        middle->addStretch(1);
        for (QWidget* const each : std::initializer_list<QWidget*>{lockIcon(), lockedText_, button("Unlock…", [this] { host_.command(Host::Command::Unlock, note_.id); })})
            middle->addWidget(each, 0, Qt::AlignHCenter);
        middle->addStretch(1);
        lockedPane_ = locked;

        content_ = new Splitter;
        content_->addWidget(editor_);
        content_->addWidget(preview_);
        content_->setDivider(contentDivider_);
        outer_ = new Splitter;
        outer_->addWidget(column(0, {content_, lockedPane_}));
        outer_->addWidget(detailsScroll_);
        outer_->setStretchFactor(0, 1); // the details keep their width when the window gets another one
        outer_->setStretchFactor(1, 0);
        outer_->setDivider(outerDivider_);
        runPane_ = new RunPane(host_);

        auto* const all = new QVBoxLayout(this);
        all->setContentsMargins(0, 0, 0, 0);
        all->setSpacing(0);
        for (QWidget* const each : {header_, markdownBar_, findBar_})
            all->addWidget(each);
        all->addWidget(outer_, 1);
        all->addWidget(runPane_);

        const auto after = [this](QTimer& timer, int milliseconds, std::function<void()> action) {
            timer.setSingleShot(true);
            timer.setInterval(milliseconds);
            connect(&timer, &QTimer::timeout, this, std::move(action));
        };
        after(saveTimer_, 900, [this] { save(); });
        after(longestTimer_, 10'000, [this] { save(); });
        after(retryTimer_, 5000, [this] {
            if (titlePending_)
                (void)commitTitle();
            save();
        });
        after(previewTimer_, 250, [this] {
            if (mode_ != Mode::Edit)
                updatePreview();
            updateContents();
        });
        applySettings();
        layoutContent();
    }

    QWidget* NotePage::buildHeader()
    {
        title_ = new LineField;
        setClass(title_, "note-title");
        title_->setPlaceholderText("Title");
        title_->setAcceptDrops(false);
        connect(title_, &QLineEdit::returnPressed, this, [this] {
            if (commitTitle())
                focusEditor();
        });
        onFocusLost(title_, life_, [this] { (void)commitTitle(); });

        star_ = toggle("☆", "Favourite");
        connect(star_, &QPushButton::clicked, this, [this] {
            store().setFavorite(note_.id, star_->isChecked());
            star_->setText(star_->isChecked() ? "★" : "☆");
            host_.notesChanged();
        });
        encrypted_ = toolButton("Encrypted", "The text is encrypted. A click locks it now.", [this] { host_.command(Host::Command::Lock, note_.id); });
        lock_ = toggle("Protected", "Protected: nothing of the note can be changed (Ctrl+Shift+P)");
        lock_->setIcon(QIcon(new LockEngine));
        connect(lock_, &QPushButton::clicked, this, [this] { host_.command(Host::Command::ToggleProtected, note_.id); });

        editMode_ = toggle("Source", "Show the markdown source (Ctrl+E switches)");
        splitMode_ = toggle("Split", "Show the source and the preview (Ctrl+E switches)");
        previewMode_ = toggle("Preview", "Show the preview (Ctrl+E switches)");
        connect(editMode_, &QPushButton::clicked, this, [this] { setMode(Mode::Edit); });
        connect(splitMode_, &QPushButton::clicked, this, [this] { setMode(Mode::Split); });
        connect(previewMode_, &QPushButton::clicked, this, [this] { setMode(Mode::Preview); });
        detailsToggle_ = toggle("Details", "Tags, properties, attachments and links to this note");
        connect(detailsToggle_, &QPushButton::clicked, this, [this] { setDetailsShown(detailsToggle_->isChecked()); });

        auto* const header = row(2, {title_, star_, encrypted_, lock_, separator(), editMode_, splitMode_, previewMode_, separator(), detailsToggle_});
        setClass(header, "note-header");
        return header;
    }

    QWidget* NotePage::buildMarkdownBar()
    {
        auto* const bar = new QFrame;
        setClass(bar, "markdown-bar");
        auto* const buttons = new FlowLayout(bar, 1); // what has no room goes to the next line
        const auto add = [this, buttons](const std::string& text, const std::string& tip, Format which) {
            auto* const made = toolButton(text, tip, [this, which] { format(which); });
            buttons->addWidget(made);
            return made;
        };
        const auto line = [buttons] { buttons->addWidget(separator()); };

        QFont bold, italic;
        bold.setBold(true);
        italic.setItalic(true);
        add("B", "Bold (Ctrl+B)", Format::Bold)->setFont(bold);
        add("I", "Italic (Ctrl+I)", Format::Italic)->setFont(italic);
        add("S", "Strikethrough (Ctrl+Shift+S)", Format::Strikethrough);
        add("<>", "Code (Ctrl+M)", Format::Code);
        line();
        add("H1", "Heading 1 (Ctrl+1; Ctrl+H goes through the levels)", Format::Heading1);
        add("H2", "Heading 2 (Ctrl+2)", Format::Heading2);
        add("H3", "Heading 3 (Ctrl+3)", Format::Heading3);
        line();
        add("• List", "Bullet list (Ctrl+U)", Format::BulletList);
        add("1. List", "Numbered list (Ctrl+O)", Format::NumberedList);
        add("☑ Task", "Task list (Ctrl+T)", Format::TaskList);
        add("❝ Quote", "Quotation (Ctrl+Shift+Q)", Format::Quote);
        line();
        add("Link", "Link to an address (Ctrl+K)", Format::Link);
        add("[[Note]]", "Link to another note (Ctrl+L)", Format::NoteLink);
        add("Attach", "Attach files to this note (Ctrl+Shift+I)", Format::Attachment);
        line();
        add("{ } Code", "Code block (Ctrl+Shift+M)", Format::CodeBlock);
        add("Table", "Table (Ctrl+Shift+T)", Format::Table);
        add("— Rule", "Horizontal line (Ctrl+Shift+R)", Format::Rule);
        line();

        auto* const intelligence = new MenuButton("AI");
        setClass(intelligence, "tool-button");
        intelligence->setFocusPolicy(Qt::NoFocus);
        setTip(intelligence, "Have Claude work on the selected text, or write a new one");
        auto* const menu = new QMenu(intelligence);
        menu->addAction("Write a new text here…", this, [this] { writeWithClaude(); });
        menu->addAction("Correct the selected text", this, [this] { askClaude(false); });
        menu->addAction("Own instruction for the selected text…", this, [this] { askClaude(true); });
        intelligence->setMenu(menu);
        buttons->addWidget(intelligence);
        return bar;
    }

    QWidget* NotePage::buildFindBar()
    {
        findField_ = new ColumnField(24);
        findField_->setPlaceholderText("Find in this note");
        filterKeys(findField_, [this](QKeyEvent& event) {
            const bool isEnter = event.key() == Qt::Key_Return || event.key() == Qt::Key_Enter;
            if (event.key() == Qt::Key_Escape)
                closeFind();
            else if (isEnter)
                find(!(event.modifiers() & Qt::ShiftModifier));
            else
                return false;
            return true;
        });
        findStatus_ = styledLabel("", "dim");
        auto* const bar = row(px(6), {label("Find:"), findField_, toolButton("Previous", "The match before (Shift+Enter)", [this] { find(false); }),
                                      toolButton("Next", "The next match (Enter)", [this] { find(true); }), findStatus_, spring(), toolButton("✕", "Close (Esc)", [this] { closeFind(); })});
        setClass(bar, "find-bar");
        bar->hide();
        return bar;
    }

    void NotePage::buildEditor()
    {
        editor_ = new Editor;
        completion_ = std::make_unique<Completion>([this](const Completion::Choice& choice) { later([this, choice] { complete(choice); }); });
        connect(editor_, &QPlainTextEdit::cursorPositionChanged, this, [this] {
            if (loading_ || completionAsked_)
                return;
            completionAsked_ = true;
            later([this] {
                completionAsked_ = false;
                updateCompletion();
            });
        });
        connect(editor_, &QPlainTextEdit::textChanged, this, &NotePage::textChanged);
        connect(editor_->verticalScrollBar(), &QScrollBar::valueChanged, this, &NotePage::askToAlign);
        for (QWidget* const each : {static_cast<QWidget*>(editor_), editor_->viewport(), static_cast<QWidget*>(editor_->verticalScrollBar())})
            each->installEventFilter(this);
        spellMarks_ = new SpellMarks(host_, *editor_, [this] { paste(); });
    }

    void NotePage::buildPreview()
    {
        preview_ = new MarkdownView;
        preview_->setCallbacks(callbacksOfPreview());
        pictureMenu_ = new QMenu(preview_);
        connect(preview_->verticalScrollBar(), &QScrollBar::valueChanged, this, &NotePage::askToAlign);
        connect(preview_->verticalScrollBar(), &QScrollBar::rangeChanged, this, &NotePage::askToAlign); // the text has changed, or a picture is there now
        for (QWidget* const each : {static_cast<QWidget*>(preview_), preview_->viewport(), static_cast<QWidget*>(preview_->verticalScrollBar())})
            each->installEventFilter(this);
    }

    MarkdownView::Callbacks NotePage::callbacksOfPreview()
    {
        MarkdownView::Callbacks callbacks;
        callbacks.openLink = [this](const std::string& address) {
            if (core::utils::startsWith(address, "attachment:"))
            {
                if (const auto file = attachmentNamed(address.substr(11)))
                    host_.openExternally(file->string());
                else
                    host_.showStatus("This note has no attachment '" + address.substr(11) + "'.");
            }
            else
                host_.openExternally(address);
        };
        const auto sourceOf = [this](const std::string& uuid) {
            const auto other = uuid.empty() ? std::nullopt : store().infoByUuid(uuid);
            return other ? other->id : note_.id;
        };
        callbacks.openWikiLink = [this, sourceOf](const std::string& target, const std::string& from, bool newTab) {
            save();
            host_.followLink(sourceOf(from), target, newTab);
        };
        callbacks.toggleTask = [this](std::size_t offset) {
            if (offset == core::md::SourcePlace::UNKNOWN)
                return host_.showStatus("This box belongs to the note that is shown here. Open that note to tick it.");
            if (refuseChange())
                return;
            const std::string text = source();
            if (preview_->getMarkdown() != text)
            {
                // The preview is a moment behind the text, so the place of the box may be that of another one now.
                later([this] { updatePreview(); });
                host_.showStatus("The text has just changed. Click the box again.");
            }
            else if (const auto change = core::edit::toggleTask(text, offset))
                replaceRange(*editor_, change->start, change->end, change->replacement);
        };
        callbacks.resolveFile = [this](const std::string& address) -> std::optional<std::filesystem::path> {
            if (core::utils::startsWith(address, "attachment:"))
                return attachmentNamed(address.substr(11));
            const std::filesystem::path path = core::utils::startsWith(address, "file://") ? core::platform::pathOfFileAddress(core::utils::percentDecoded(address)) : std::filesystem::path(address);
            std::error_code error;
            if (path.is_absolute() && core::platform::isOnThisComputer(path) && std::filesystem::is_regular_file(path, error))
                return path;
            // A plain name is taken as an attachment of the note.
            if (address.find(':') == std::string::npos && address.find('/') == std::string::npos)
                return attachmentNamed(address);
            return std::nullopt;
        };
        callbacks.webPicture = [this](const std::string& address) { return host_.webPicture(address); };
        callbacks.showPicture = [this](const MarkdownView::Picture& picture) { host_.showPicture(picture.image, picture.width); };
        callbacks.pictureMenu = [this](const MarkdownView::Picture& picture, QPoint screen) { showPictureMenu(picture, screen); };
        callbacks.lookUp = [this, sourceOf](const std::string& target, const std::string& from) {
            const auto found = store().resolveLink(target, sourceOf(from));
            MarkdownView::Target result;
            result.state = found.empty() ? MarkdownView::Target::State::Missing : found.size() == 1 ? MarkdownView::Target::State::Found : MarkdownView::Target::State::Ambiguous;
            // The name as it is written, unless it says nothing to a reader.
            const auto [name, heading] = store().readLink(target);
            if (core::utils::isUuid(name) ? found.size() == 1 : !heading.empty())
                result.title = core::shownTarget(core::utils::isUuid(name) ? found.front().title : name, heading);
            return result;
        };
        callbacks.replace = [this](const core::md::Block& block) {
            if (block.kind == core::md::BlockKind::CodeBlock)
                return core::notetable::isTable(block.info) ? std::optional(core::notetable::make(store(), block.text, note_.id)) : std::nullopt;
            return core::noteembed::expand(store(), block, note_.id);
        };
        callbacks.codeCopied = [this] { host_.showStatus("The code is on the clipboard."); };
        callbacks.canRun = [this](const std::string& info) { return core::code::runnerFor(host_.settings().runners, info) != nullptr; };
        callbacks.run = [this](const std::string& info, const std::string& code) { run(info, code); };
        return callbacks;
    }

    void NotePage::applySettings()
    {
        const core::Settings& settings = host_.settings();
        setLetterSize(editor_, settings.editorFontSize);
        preview_->setLook(MarkdownView::lookOf(settings));
        spellMarks_->ask();
        runPane_->applySettings();
        applyScale();
        if (runners_ != settings.runners || webPictures_ != settings.webPictures)
        {
            runners_ = settings.runners;
            webPictures_ = settings.webPictures;
            preview_->reset(); // the blocks have a button for a language or not
            if (mode_ != Mode::Edit)
                updatePreview();
        }
    }

    void NotePage::applyScale()
    {
        header_->layout()->setContentsMargins(px(8), px(7), px(8), px(2));
        markdownBar_->layout()->setContentsMargins(px(6), px(2), px(6), px(2));
        findBar_->layout()->setContentsMargins(px(8), px(4), px(8), px(4));
        lock_->setIconSize(QSize(px(8) + 2, px(11)));
        for (int i = 0; i < markdownBar_->layout()->count(); ++i)
            if (QWidget* const widget = markdownBar_->layout()->itemAt(i)->widget(); qobject_cast<QPushButton*>(widget) == nullptr)
                widget->setFixedHeight(px(32)); // a line between the groups
        applyScaleOfDetails();
    }

    void NotePage::layoutContent()
    {
        editMode_->setChecked(mode_ == Mode::Edit);
        splitMode_->setChecked(mode_ == Mode::Split);
        previewMode_->setChecked(mode_ == Mode::Preview);
        detailsToggle_->setChecked(detailsShown_);
        markdownBar_->setVisible(mode_ != Mode::Preview);

        // A side that is shown again gets the room that it had.
        if (!editor_->isHidden() && !preview_->isHidden())
            contentDivider_ = content_->divider();
        if (!detailsScroll_->isHidden())
            outerDivider_ = outer_->divider();
        lockedShown_ = note_.isLocked;
        content_->setVisible(!lockedShown_);
        lockedPane_->setVisible(lockedShown_);
        editor_->setVisible(mode_ != Mode::Preview);
        preview_->setVisible(mode_ != Mode::Edit);
        detailsScroll_->setVisible(detailsShown_);
        content_->setFrameShape(mode_ == Mode::Split ? QFrame::StyledPanel : QFrame::NoFrame);
        outer_->setFrameShape(detailsShown_ ? QFrame::StyledPanel : QFrame::NoFrame);
        if (mode_ == Mode::Split)
            content_->setDivider(contentDivider_);
        if (detailsShown_)
            outer_->setDivider(outerDivider_);
        if (mode_ != Mode::Edit)
        {
            updatePreview();
            preview_->refreshReplaced(); // it may have been out of sight when a text was stored
        }
        askToAlign();
    }

    // --- the note ---------------------------------------------------------------------------------------------

    std::optional<std::filesystem::path> NotePage::attachmentNamed(const std::string& name)
    {
        const auto found = store().attachmentMeant(note_.id, name);
        return found ? std::optional(host_.vault().attachmentFile(*found)) : std::nullopt;
    }

    void NotePage::load(Id noteId)
    {
        const auto found = store().note(noteId);
        if (!found)
            throw core::ModelError("The note does not exist.");
        note_ = *found;
        loading_ = true;
        title_->setText(qs(note_.title));
        setText(*editor_, note_.content);
        editor_->verticalScrollBar()->setValue(0);
        loading_ = false;
        modified_ = titlePending_ = false;
        runPane_->end();
        saveTimer_.stop();
        longestTimer_.stop();
        retryTimer_.stop();
        preview_->reset();
        previewLeads_ = false;
        completionRefused_.reset();
        completion_->hide();
        showState();
        if (lockedShown_ != note_.isLocked)
            layoutContent();
        fields_.clear(); // those of the note before were taken over by finish()
        rebuildDetails();
        updateContents();
        if (mode_ != Mode::Edit)
            updatePreview();
        preview_->verticalScrollBar()->setValue(0);
    }

    void NotePage::showState()
    {
        lockedText_->setText(note_.isLeftBehind ? "The text of this note is encrypted with an earlier password." : "The text of this note is encrypted.");
        star_->setChecked(note_.favorite);
        star_->setText(note_.favorite ? "★" : "☆");
        lock_->setChecked(note_.isProtected);
        title_->setReadOnly(note_.isProtected);
        // The caret can be moved in a text that cannot be changed, too.
        editor_->setTextInteractionFlags(isFixed() ? Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard : Qt::TextEditorInteraction);
        setClass(editor_, note_.isProtected ? "editor protected-text" : "editor");
        spellMarks_->setOn(!isFixed());
        markdownBar_->setEnabled(!isFixed());
        encrypted_->setVisible(note_.isEncrypted && !note_.isLocked);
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
            const std::string text = source();
            store().setContent(note_.id, text);
            note_.content = text;
            modified_ = false;
            host_.contentSaved(note_.id);
        }
        catch (const std::exception& error)
        {
            host_.showStatus(std::string("The note could not be saved: ") + error.what());
            retryTimer_.start();
        }
        host_.pageChanged();
        return !modified_;
    }

    bool NotePage::finish()
    {
        const bool isTitleStored = commitTitle();
        try
        {
            commitFields();
        }
        catch (const std::exception& error)
        {
            host_.showStatus(std::string("The note could not be saved: ") + error.what());
            return false;
        }
        return save() && isTitleStored;
    }

    void NotePage::refresh()
    {
        const auto found = store().note(note_.id);
        if (!found)
            return;
        const std::string typed = str(title_->text());
        const bool isTitleTyped = typed != note_.title && (title_->hasFocus() || titlePending_), isOtherText = found->content != note_.content;
        note_ = *found;
        if ((!isTitleTyped || core::utils::trim(typed).empty() || note_.isProtected) && typed != note_.title)
            title_->setText(qs(note_.title));
        showState();
        // The text changes below the editor when links are rewritten after another note was renamed.
        if (!modified_ && isOtherText)
        {
            const int caret = editor_->textCursor().position(), scrolled = editor_->verticalScrollBar()->value();
            loading_ = true;
            setText(*editor_, note_.content);
            QTextCursor cursor = editor_->textCursor();
            cursor.setPosition(std::min(caret, editor_->document()->characterCount() - 1));
            if (cursor.position() > 0 && editor_->document()->characterAt(cursor.position()).isLowSurrogate() && editor_->document()->characterAt(cursor.position() - 1).isHighSurrogate())
                cursor.setPosition(cursor.position() - 1); // not inside of a letter
            editor_->setTextCursor(cursor);
            editor_->verticalScrollBar()->setValue(scrolled);
            loading_ = false;
            previewLeads_ = false;
        }
        rebuildDetails();
        if (mode_ != Mode::Edit)
        {
            updatePreview();
            preview_->refreshLinks(); // they may lead elsewhere now
        }
    }

    bool NotePage::commitTitle()
    {
        if (loading_ || note_.isProtected)
            return true;
        const std::string text = core::utils::trim(str(title_->text()));
        if (text.empty())
            title_->setText(qs(note_.title));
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
            retryTimer_.start();
            host_.showStatus(std::string("The title could not be saved: ") + error.what());
            host_.pageChanged();
        }
        return !titlePending_;
    }

    void NotePage::textChanged()
    {
        if (loading_)
            return;
        if (!modified_)
            longestTimer_.start();
        modified_ = true;
        saveTimer_.start();
        previewTimer_.start();
        host_.pageChanged();
    }

    std::string NotePage::countsText() const
    {
        const std::string text = source();
        return std::to_string(core::utils::countWords(text)) + " words, " + std::to_string(core::utils::countCharacters(text)) + " characters";
    }

    // --- what is shown ----------------------------------------------------------------------------------------

    void NotePage::setMode(Mode mode)
    {
        mode_ = mode;
        layoutContent();
        if (mode_ == Mode::Preview)
            preview_->setFocus();
        else
            focusEditor();
        if (!findBar_->isHidden() && !findField_->text().isEmpty())
            later([this] { showFound(); }); // when the preview has its size
    }

    void NotePage::setDetailsShown(bool shown)
    {
        detailsShown_ = shown;
        layoutContent();
    }

    void NotePage::refreshTables()
    {
        if (mode_ != Mode::Edit)
            preview_->refreshReplaced();
    }

    void NotePage::updatePreview()
    {
        previewTimer_.stop();
        preview_->setMarkdown(source());
    }

    void NotePage::chooseHeading()
    {
        const auto headings = core::md::outline(core::md::parse(source()));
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
        if (const auto found = core::md::findHeading(core::md::outline(core::md::parse(source())), text))
            goToHeading(*found);
        else
            host_.showStatus("'" + note_.title + "' has no heading '" + text + "'.");
    }

    void NotePage::goToHeading(std::size_t number)
    {
        const std::string text = source();
        const auto headings = core::md::outline(core::md::parse(text)); // the list may be a moment behind the text
        if (number >= headings.size())
            return;
        const std::size_t offset = headings[number].offset;
        if (mode_ == Mode::Preview)
        {
            updatePreview();
            (void)preview_->contentHeight(); // lays it out to its end
            double y = 0;
            for (const auto& anchor : preview_->anchors())
                if (anchor.offset <= offset)
                    y = anchor.y;
            preview_->verticalScrollBar()->setValue(static_cast<int>(std::lround(y)));
            preview_->setFocus();
            return;
        }
        previewLeads_ = false;
        editor_->setFocus();
        selectRange(*editor_, static_cast<int>(offset), static_cast<int>(offset));
        // The caret alone would come into sight at the lower edge only.
        later([this, offset] {
            layOutLines(*editor_);
            editor_->verticalScrollBar()->setValue(lineAt(*editor_, PlaceFinder(source()).at(offset)));
            askToAlign();
        });
    }

    void NotePage::askToAlign()
    {
        if (aligning_ || alignAsked_ || mode_ != Mode::Split)
            return;
        alignAsked_ = true;
        later([this] {
            alignAsked_ = false;
            alignSides();
        });
    }

    void NotePage::alignSides()
    {
        if (mode_ != Mode::Split || !editor_->isVisible() || !preview_->isVisible())
            return;
        const QScopedValueRollback working(aligning_, true);
        layOutLines(*editor_);
        (void)preview_->contentHeight();
        // The editor scrolls by lines, the preview by pixels.
        QScrollBar *const sourceBar = editor_->verticalScrollBar(), *const previewBar = preview_->verticalScrollBar();
        const double sourceShown = std::max(1, sourceBar->pageStep()), sourceRoom = sourceBar->maximum(), sourceHeight = sourceRoom + sourceShown;
        const double previewShown = std::max(1, preview_->viewport()->height()), previewRoom = previewBar->maximum(), previewHeight = previewRoom + previewShown;
        if (sourceRoom < 1 || previewRoom < 1)
            return;

        // What is at the upper edge of one side comes to the upper edge of the other one; between the beginnings of two
        // blocks it goes evenly. On the last page the edge goes over into the end, so that both reach it together.
        const std::string text = source();
        PlaceFinder places(text);
        std::vector<std::pair<double, double>> anchors; // in the source and in the preview
        for (const auto& anchor : preview_->anchors())
            if (anchor.offset <= text.size()) // the preview is a little late
                anchors.emplace_back(lineAt(*editor_, places.at(anchor.offset)), anchor.y);
        anchors.emplace_back(sourceHeight, previewHeight);
        const auto lead = [this](const auto& anchor) { return previewLeads_ ? anchor.second : anchor.first; };
        const auto follow = [this](const auto& anchor) { return previewLeads_ ? anchor.first : anchor.second; };
        const double from = previewLeads_ ? previewBar->value() : sourceBar->value();
        if (from < 1) // both begin together, also when there is room above the first block
            return (previewLeads_ ? sourceBar : previewBar)->setValue(0);
        auto next = std::ranges::partition_point(anchors, [&](const auto& anchor) { return lead(anchor) <= from; });
        if (next == anchors.end())
            --next;
        const std::pair<double, double> before = next == anchors.begin() ? std::pair(0.0, 0.0) : *std::prev(next);
        const double span = lead(*next) - lead(before);
        const double place = span < 0.5 ? follow(before) : std::lerp(follow(before), follow(*next), std::clamp((from - lead(before)) / span, 0.0, 1.0));
        const double room = previewLeads_ ? previewRoom : sourceRoom, page = std::min(room, previewLeads_ ? previewShown : sourceShown), target = previewLeads_ ? sourceRoom : previewRoom;
        const double end = std::clamp(1 - (room - from) / page, 0.0, 1.0);
        const double to = std::lerp(std::clamp(place, 0.0, target), target, end);
        (previewLeads_ ? sourceBar : previewBar)->setValue(static_cast<int>(std::lround(to)));
    }

    // --- what the user touches --------------------------------------------------------------------------------

    bool NotePage::eventFilter(QObject* watched, QEvent* event)
    {
        if (life_ == nullptr)
            return QWidget::eventFilter(watched, event);
        // The two sides of the split view move together. Whichever the user touches leads the other one.
        // Other events come here while the page is being built, too, when there is no preview yet.
        if (event->type() == QEvent::Wheel || event->type() == QEvent::MouseButtonPress || event->type() == QEvent::KeyPress)
            previewLeads_ = watched == preview_ || preview_->isAncestorOf(static_cast<QWidget*>(watched));
        switch (event->type())
        {
        case QEvent::Wheel:
        {
            // Ctrl and the wheel change the size of the letters.
            const auto& wheel = static_cast<const QWheelEvent&>(*event);
            if (!(wheel.modifiers() & Qt::ControlModifier) || wheel.angleDelta().y() == 0)
                break;
            core::Settings settings = host_.settings();
            int& size = previewLeads_ ? settings.previewFontSize : settings.editorFontSize;
            size = std::clamp(size + (wheel.angleDelta().y() > 0 ? 1 : -1), 8, 40);
            host_.setSettings(settings);
            return true;
        }
        case QEvent::KeyPress:
        {
            const auto& key = static_cast<const QKeyEvent&>(*event);
            if (watched == editor_)
                return editorKey(key);
            if (watched == preview_ && key.modifiers() == Qt::ControlModifier)
            {
                if (key.key() == Qt::Key_A)
                {
                    preview_->selectAll();
                    return true;
                }
                return key.key() == Qt::Key_C && preview_->copySelected();
            }
            break;
        }
        case QEvent::FocusOut:
            if (watched == editor_)
                completion_->hide();
            break;
        default: break;
        }
        return false;
    }

    void NotePage::dragEnterEvent(QDragEnterEvent* event)
    {
        if (!hasFiles(*event->mimeData()))
            return;
        event->setDropAction(Qt::CopyAction);
        event->accept();
    }

    void NotePage::dropEvent(QDropEvent* event)
    {
        event->setDropAction(Qt::CopyAction);
        event->accept();
        attachFiles(filesOf(*event->mimeData()));
    }

    bool NotePage::editorKey(const QKeyEvent& event)
    {
        if (isFixed())
            return false;
        const int code = event.key();
        const bool isShortcut = event.modifiers() & Qt::ControlModifier, isAlt = event.modifiers() & Qt::AltModifier;
        const bool isShift = event.modifiers() & Qt::ShiftModifier || code == Qt::Key_Backtab;
        const bool isEnter = code == Qt::Key_Return || code == Qt::Key_Enter, isTab = code == Qt::Key_Tab || code == Qt::Key_Backtab;
        if (completion_->isShown() && !isShortcut && !isAlt)
        {
            if (code == Qt::Key_Down || code == Qt::Key_Up)
                completion_->move(code == Qt::Key_Down ? 1 : -1);
            else if (isEnter || isTab)
                complete(Completion::Choice(completion_->chosen()));
            else if (code == Qt::Key_Escape)
            {
                if (const auto typed = core::linkBeingTyped(source(), static_cast<std::size_t>(caretOf(*editor_))))
                    completionRefused_ = typed->begin;
                completion_->hide();
            }
            else
                return false;
            return true;
        }
        if (isEnter)
        {
            if (isShortcut || isShift || isAlt)
                return true; // only Enter alone is a new line
            if (editor_->textCursor().hasSelection())
                return false;
            const auto change = core::edit::continueList(source(), caretOf(*editor_));
            if (change)
                apply(*change);
            return change.has_value();
        }
        if (isTab && !isShortcut && !isAlt)
        {
            const auto change = core::edit::editTable(source(), caretOf(*editor_), isShift ? core::edit::TableAction::PreviousCell : core::edit::TableAction::NextCell);
            if (change)
                apply(*change);
            else
                modify([isShift](const std::string& text, int start, int end) { return core::edit::indent(text, start, end, isShift); });
            return true;
        }
        // The other keys are those of the menu Format.
        if (!isShortcut || isAlt)
            return false;
        if (code == Qt::Key_QuoteLeft)
            format(Format::Code);
        else if (code == Qt::Key_Y)
            editor_->redo(); // the editor itself knows Ctrl+Shift+Z only
        else if (code == Qt::Key_V)
            isShift ? editor_->paste() : paste();
        else
            return false;
        return true;
    }

    void NotePage::focusEditor()
    {
        if (mode_ != Mode::Preview)
            editor_->setFocus();
    }

    void NotePage::focusTitle()
    {
        title_->setFocus();
        title_->selectAll();
    }

    void NotePage::placeCaret(std::optional<std::size_t> place)
    {
        focusEditor();
        const std::size_t size = source().size();
        const int at = static_cast<int>(std::min(place.value_or(size), size));
        selectRange(*editor_, at, at);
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

    // --- changing the text ------------------------------------------------------------------------------------

    void NotePage::apply(const core::edit::Change& change)
    {
        if (change.start != change.end || !change.replacement.empty())
            replaceRange(*editor_, change.start, change.end, change.replacement);
        selectRange(*editor_, change.anchor, change.caret);
    }

    void NotePage::modify(const std::function<core::edit::Change(const std::string&, int, int)>& make)
    {
        if (refuseChange())
            return;
        if (mode_ == Mode::Preview)
            setMode(Mode::Split);
        const TextRange selected = selectionOf(*editor_);
        apply(make(source(), selected.start, selected.end));
        editor_->setFocus();
    }

    void NotePage::replaceText(const std::string& text)
    {
        const std::string old = source();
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
        const int caret = caretOf(*editor_), last = static_cast<int>(old.size() - end), grown = static_cast<int>(text.size()) - static_cast<int>(old.size());
        replaceRange(*editor_, static_cast<int>(begin), last, std::string_view(text).substr(begin, text.size() - end - begin));
        const int now = caret >= last ? caret + grown : std::min(caret, static_cast<int>(begin));
        selectRange(*editor_, now, now);
        updatePreview();
    }

    void NotePage::format(Format which)
    {
        const auto inlined = [this](const char* marker) { modify([marker](const std::string& text, int start, int end) { return core::edit::toggleInline(text, start, end, marker); }); };
        const auto lines = [this](core::edit::LineKind kind) { modify([kind](const std::string& text, int start, int end) { return core::edit::toggleLines(text, start, end, kind); }); };
        const auto heading = [this](int level) { modify([level](const std::string& text, int start, int end) { return core::edit::toggleHeading(text, start, end, level); }); };
        const auto block = [this](const std::string& markdown) { modify([&markdown](const std::string& text, int start, int end) { return core::edit::insertBlock(text, start, end, markdown); }); };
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
            const int level = core::edit::headingLevel(source(), selectionOf(*editor_).start);
            heading(level >= 3 ? 0 : level + 1);
            break;
        }
        case Format::BulletList: lines(core::edit::LineKind::Bullet); break;
        case Format::NumberedList: lines(core::edit::LineKind::Numbered); break;
        case Format::TaskList: lines(core::edit::LineKind::Task); break;
        case Format::Quote: lines(core::edit::LineKind::Quote); break;
        case Format::Link: modify(core::edit::insertLink); break;
        case Format::NoteLink: insertNoteLink(); break;
        case Format::Attachment: chooseAttachments(); break;
        case Format::CodeBlock: modify(core::edit::insertCodeBlock); break;
        case Format::Table: modify(core::edit::insertTable); break;
        case Format::TableOfNotes: block(core::notetable::EXAMPLE); break;
        case Format::TableFromClipboard:
        {
            if (refuseChange())
                break;
            const auto page = core::html::toMarkdown(host_.clipboard().html);
            if (page && page->find("| --") != std::string::npos)
                block(*page);
            else
                insertTable(core::table::readCsv(clipboardText()));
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
            if (core::table::decoded(bytes).find('\0') != std::string::npos)
                host_.showStatus("This is no text. Save the table as CSV first.");
            else
                insertTable(core::table::readCsv(core::table::decoded(bytes)));
            break;
        }
        case Format::Rule: modify(core::edit::insertRule); break;
        }
    }

    void NotePage::editTable(core::edit::TableAction action)
    {
        if (refuseChange())
            return;
        const std::string text = source();
        const int caret = caretOf(*editor_);
        const auto change = core::edit::editTable(text, caret, action);
        if (!change)
        {
            host_.showStatus(core::edit::isInTable(text, caret) ? "A table keeps its head and one column." : "Put the caret into a table of the source first.");
            return;
        }
        apply(*change);
        editor_->setFocus();
    }

    void NotePage::insertTable(const std::vector<std::vector<std::string>>& rows)
    {
        if (rows.empty())
            return host_.showStatus("There are no cells of a table.");
        if (rows.size() > MOST_ROWS)
            return host_.showStatus("The table has " + std::to_string(rows.size()) + " rows. More than " + std::to_string(MOST_ROWS) + " are too many for a note; attach the file instead.");
        modify([&](const std::string& text, int start, int end) { return core::edit::insertBlock(text, start, end, core::table::toMarkdown(core::table::literal(rows))); });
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
        modify([this, &chosen](const std::string& text, int start, int end) {
            // A selected text becomes what the link shows.
            const std::string selected = core::utils::trim(text.substr(static_cast<std::size_t>(start), static_cast<std::size_t>(end - start)));
            return core::edit::insertText(text, start, end, store().linkTo(*chosen, selected.find_first_of("[]|\n") == std::string::npos ? selected : std::string()));
        });
    }

    void NotePage::attachFiles(const std::vector<std::filesystem::path>& files)
    {
        if (refuseChange())
            return;
        std::string links;
        int attached = 0;
        for (const auto& file : files)
        {
            try
            {
                const core::Attachment attachment = host_.vault().attach(note_.id, file);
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
        modify([&links](const std::string& text, int start, int end) { return core::edit::insertText(text, start, end, links); });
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

    // --- the clipboard ----------------------------------------------------------------------------------------

    bool NotePage::pastePicture()
    {
        const auto pasted = host_.clipboard();
        if (!clipboardText().empty())
        {
            // A file manager gives the names as text too; only pictures are meant to be put in.
            const auto isPicture = [](const std::filesystem::path& file) { return core::picture::hasPictureName(file.filename().string()); };
            if (pasted.files.empty() || !std::ranges::all_of(pasted.files, isPicture))
                return false;
            attachFiles(pasted.files);
            return true;
        }
        if (!pasted.files.empty())
        {
            attachFiles(pasted.files);
            return true;
        }
        if (pasted.picture.empty())
            return false;
        try
        {
            std::string name = "picture " + core::utils::formatTime(core::utils::nowMillis()) + pasted.pictureExtension;
            std::ranges::replace(name, ':', '-'); // not every system takes it in a name
            const core::Attachment attachment = host_.vault().attachData(note_.id, name, pasted.picture);
            modify([&](const std::string& text, int start, int end) { return core::edit::insertText(text, start, end, "![[" + attachment.fileName + "]]"); });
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
        const bool isInLine = markdown->find('\n') == std::string::npos && !core::utils::startsWith(*markdown, "#");
        modify([&](const std::string& text, int start, int end) { return isInLine ? core::edit::insertText(text, start, end, *markdown) : core::edit::insertBlock(text, start, end, *markdown); });
        host_.showStatus("Pasted with its form as markdown. Ctrl+Shift+V pastes the plain text.");
    }

    std::optional<std::string> NotePage::pastedMarkdown()
    {
        // In code and in the cells of a table the letters alone are meant.
        const std::string text = source();
        const int caret = selectionOf(*editor_).start;
        if (core::code::blockAt(std::string(text).insert(static_cast<std::size_t>(caret), "x"), static_cast<std::size_t>(caret)) || core::edit::isInTable(text, caret)) // "x": also in an empty block
            return std::nullopt;
        if (auto page = core::html::toMarkdown(host_.clipboard().html))
            return page;
        if (const auto rows = core::table::ofTabs(clipboardText()); rows && rows->size() <= MOST_ROWS)
            return core::table::toMarkdown(core::table::literal(*rows));
        return std::nullopt;
    }

    // --- pictures of the preview ------------------------------------------------------------------------------

    void NotePage::showPictureMenu(const MarkdownView::Picture& picture, QPoint screen)
    {
        pictureMenu_->hide();
        pictureMenu_->clear();
        // The picture is made anew by most of the items.
        const auto item = [this](QMenu* menu, const std::string& text, std::function<void()> action) {
            menu->addAction(plain(text), this, [this, action = std::move(action)] { later(action); });
        };
        const bool isWeb = core::web::isAddress(picture.target);

        item(pictureMenu_, "Show large", [this, picture] { host_.showPicture(picture.image, picture.width); });
        auto* const widths = new QMenu("Width", pictureMenu_);
        connect(pictureMenu_, &QMenu::aboutToHide, widths, [widths] { widths->deleteLater(); });
        pictureMenu_->addMenu(widths);
        const auto mark = [](bool isChosen) { return std::string(isChosen ? "● " : "    "); };
        for (const int width : {150, 250, 400, 600, 800})
            item(widths, mark(picture.chosen == width) + std::to_string(width), [this, picture, width] { setPictureWidth(picture, width); });
        item(widths, "Other width…", [this, picture] {
            const int present = picture.chosen > 0 ? picture.chosen : static_cast<int>(std::lround(picture.width));
            const auto text = dialogs::askText(host_, "Width of the picture", "Points, or nothing for its own width:", std::to_string(present));
            if (!text)
                return;
            const std::string number = core::utils::trim(*text);
            if (number.size() > 5 || !std::ranges::all_of(number, [](char c) { return c >= '0' && c <= '9'; }))
                return host_.showStatus("'" + number + "' is no width.");
            setPictureWidth(picture, number.empty() ? 0 : std::stoi(number));
        });
        item(widths, mark(picture.chosen == 0) + "Its own width", [this, picture] { setPictureWidth(picture, 0); });
        pictureMenu_->addSeparator();
        if (isWeb)
            item(pictureMenu_, "Keep it as an attachment", [this, address = picture.target] { keepPicture(address); });
        item(pictureMenu_, isWeb ? "Open it in the browser" : "Open it with its program", [this, address = picture.target] {
            if (core::web::isAddress(address))
                host_.openExternally(address);
            else if (const auto file = attachmentNamed(core::utils::startsWith(address, "attachment:") ? address.substr(11) : address))
                host_.openExternally(file->string());
            else
                host_.openExternally(address);
        });
        if (isWeb)
            item(pictureMenu_, "Copy its address", [this, address = picture.target] {
                copyToClipboard(address);
                host_.showStatus("The address is on the clipboard.");
            });
        pictureMenu_->popup(screen);
    }

    void NotePage::setPictureWidth(const MarkdownView::Picture& picture, int width)
    {
        if (refuseChange())
            return;
        const std::string before = source();
        if (preview_->getMarkdown() != before)
        {
            updatePreview();
            return host_.showStatus("The text has just changed. Try it again.");
        }
        std::string text = before;
        if (!core::edit::setPictureWidth(text, picture.target, picture.number, width))
            return host_.showStatus("The width could not be written into the text. Write it yourself: ![name|300](address).");
        if (text != before)
            replaceText(text);
    }

    void NotePage::keepPicture(const std::string& address)
    {
        if (refuseChange())
            return;
        const auto picture = host_.webPicture(address);
        const auto kind = picture ? core::picture::formatOf(picture->bytes()) : std::nullopt;
        if (!kind)
            return host_.showStatus("The picture is not loaded.");
        const std::string name = core::web::fileNameOf(address, *kind);
        std::string text = source();
        if (core::edit::pictureToAttachment(text, address, name) == 0)
            return host_.showStatus("The address could not be found in the text.");
        try
        {
            const core::Attachment attachment = host_.vault().attachData(note_.id, name, picture->bytes());
            text = source();
            const int count = core::edit::pictureToAttachment(text, address, attachment.fileName); // the name may have got a number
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

    // --- links that are being typed ---------------------------------------------------------------------------

    void NotePage::updateCompletion()
    {
        const QTextCursor cursor = editor_->textCursor();
        const bool isPossible = editor_->hasFocus() && !isFixed() && !cursor.hasSelection() && cursor.block().text().contains("[[");
        const std::string text = isPossible ? source() : std::string();
        const auto typed = isPossible ? core::linkBeingTyped(text, static_cast<std::size_t>(caretOf(*editor_))) : std::nullopt;
        if (!typed || completionRefused_ != typed->begin)
            completionRefused_.reset();
        if (!typed || completionRefused_)
        {
            completion_->hide();
            return;
        }
        std::vector<Completion::Choice> choices;
        // The attachments come first, but leave room for notes, which can be shown in place, too.
        if (typed->embed)
            for (const auto& attachment : store().attachments(note_.id))
                if (core::utils::searchKey(attachment.fileName).find(core::utils::searchKey(typed->query)) != std::string::npos && choices.size() < 5)
                    choices.push_back({attachment.fileName, core::utils::formatSize(attachment.size), attachment.fileName});
        if (!typed->raw)
            addHeadings(typed->query, choices);
        // The name of a note that stands for something else behind a "!".
        const auto isMistaken = [&](const std::string& target) {
            const auto bar = target.find('|'); // before the text that is shown
            const std::string name = target.substr(0, bar), shown = bar == std::string::npos ? std::string() : target.substr(bar + 1);
            return typed->embed && (core::isRawTarget(target) || !core::isReadInPlace(name, shown) || store().meansFile(note_.id, name));
        };
        for (const auto& note : store().quickFind(typed->query, 8 - static_cast<int>(choices.size())))
        {
            if (typed->embed && note.id == note_.id)
                continue; // it would contain itself
            const std::string link = store().linkTo(note.id, note.alias);
            std::string target = link.substr(2, link.size() - 4), path = store().pathText(note.id);
            if (isMistaken(target))
            {
                const std::string shown = core::linkableHeading(note.title);
                target = note.uuid + (core::isReadInPlace(note.uuid, shown) ? "|" + shown : std::string()); // the preview has the title anyway
            }
            path.erase(path.size() - std::min(path.size(), note.title.size() + 3)); // without the note itself
            choices.push_back({note.alias.empty() ? note.title : note.alias + "  =  " + note.title, path, target});
        }
        if (!core::utils::trim(typed->query).empty())
            for (const auto& wanted : store().wantedNotes(note_.treeId))
            {
                const std::string target = core::targetOfName(wanted.title);
                if (choices.size() < 8 && !target.empty() && !isMistaken(target) && core::utils::searchKey(wanted.title).find(core::utils::searchKey(core::utils::trim(typed->query))) != std::string::npos)
                {
                    // As long as it is not made, the link can lead to a note that has the name, too.
                    const auto now = store().resolveLink(target, note_.id);
                    const std::string place = now.empty() ? "" : now.size() == 1 ? "; leads to '" + now.front().title + "' for now" : "; " + std::to_string(now.size()) + " notes are called so for now";
                    choices.push_back({wanted.title, "wanted note" + place, target});
                }
            }
        // Below the beginning of the link, so that the list stands still while the user types.
        QTextCursor beginning(editor_->document());
        beginning.setPosition(PlaceFinder(text).at(typed->begin - 1));
        const QRect letter = editor_->cursorRect(beginning);
        completion_->show(*editor_, QRect(editor_->viewport()->mapTo(editor_, letter.topLeft()), letter.size()), std::move(choices));
    }

    void NotePage::addHeadings(const std::string& query, std::vector<Completion::Choice>& choices)
    {
        // The last "#" that has the name of a note before it, as the names may have some themselves.
        for (std::size_t at = query.rfind('#'); at != std::string::npos; at = at == 0 ? std::string::npos : query.rfind('#', at - 1))
        {
            const std::string name =core::utils:: trim(std::string_view(query).substr(0, at)), wanted = core::utils::searchKey(core::utils::trim(std::string_view(query).substr(at + 1)));
            std::vector<core::NoteInfo> notes;
            if (name.empty())
                notes.push_back(note_);
            else
                notes = store().resolveLink(name, note_.id);
            for (const auto& note : notes)
            {
                std::set<std::string> known;
                for (const auto& heading : core::md::outline(core::md::parse(note.id == note_.id ? source() : store().note(note.id)->content)))
                {
                    const std::string text = core::linkableHeading(heading.text);
                    if (choices.size() >= 8 || core::utils::searchKey(text).find(wanted) == std::string::npos || !known.insert(core::utils::foldCase(text)).second)
                        continue;
                    const std::string own = core::linkTarget({}, text);
                    std::string target;
                    if (!name.empty())
                        target = store().targetOf(note.id, text, core::utils::isUuid(name) ? std::string() : name);
                    else if (own.size() <= core::MAX_LINK_TARGET && store().readLink(own).note.empty())
                        target = own;
                    if (target.empty())
                        continue; // too long for a link
                    if (core::utils::isUuid(store().readLink(target).note))
                        target += "|" + core::linkableHeading(core::shownTarget(note.title, text));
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
        const std::string text = source();
        const auto caret = static_cast<std::size_t>(caretOf(*editor_));
        const auto typed =core:: linkBeingTyped(text, caret);
        if (!typed || refuseChange())
            return;
        const bool isClosed = text.compare(caret, 2, "]]") == 0;
        // The choice has the inner brackets of a raw link itself.
        const std::size_t end = typed->raw && text.compare(caret, 4, "]]]]") == 0 ? caret + 2 : caret;
        const int behind = static_cast<int>(typed->begin + choice.insertion.size() + 2);
        apply({static_cast<int>(typed->begin), static_cast<int>(end), choice.insertion + (isClosed ? "" : "]]"), behind, behind});
        editor_->setFocus();
    }

    // --- finding ----------------------------------------------------------------------------------------------

    void NotePage::showFind()
    {
        findBar_->show();
        if (const std::string selected = mode_ == Mode::Preview ? preview_->selectedText() : selectedTextOf(*editor_);
            !selected.empty() && selected.find('\n') == std::string::npos)
            findField_->setText(qs(selected));
        findField_->setFocus();
        findField_->selectAll();
    }

    void NotePage::closeFind()
    {
        findBar_->hide();
        if (mode_ == Mode::Preview)
            preview_->setFocus();
        else
            focusEditor();
    }

    void NotePage::showFound()
    {
        if (mode_ == Mode::Preview && !preview_->selectedText().empty())
            preview_->reveal();
        else if (mode_ == Mode::Preview || !editor_->textCursor().hasSelection())
            find(true);
    }

    void NotePage::find(bool forward)
    {
        const std::string wanted = str(findField_->text());
        if (wanted.empty())
        {
            findStatus_->clear();
            return;
        }
        const auto tell = [this](MarkdownView::Found found) { findStatus_->setText(qs(std::to_string(found.index) + " of " + std::to_string(found.count))); };
        if (mode_ == Mode::Preview) // what the reader sees, which is not all that is in the source
        {
            updatePreview();
            if (const auto found = preview_->findText(wanted, forward))
                tell(*found);
            else
                findStatus_->setText("Not found");
            return;
        }
        const auto places =core::edit::placesOf(source(), wanted);
        if (places.empty())
        {
            findStatus_->setText("Not found");
            return;
        }
        const TextRange selected = selectionOf(*editor_);
        const auto next = std::ranges::lower_bound(places, static_cast<std::size_t>(forward ? selected.end : selected.start));
        const auto chosen = forward ? (next == places.end() ? places.begin() : next) : std::prev(next == places.begin() ? places.end() : next);
        const MarkdownView::Found found{static_cast<int>(chosen - places.begin()) + 1, static_cast<int>(places.size())};
        tell(found);
        previewLeads_ = false;
        selectRange(*editor_, static_cast<int>(*chosen), static_cast<int>(*chosen + wanted.size()));
        if (mode_ == Mode::Split)
        {
            updatePreview();
            preview_->findSame(wanted, found);
        }
    }

    // --- Claude -----------------------------------------------------------------------------------------------

    void NotePage::askClaude(bool ownInstruction)
    {
        if (refuseChange())
            return;
        const TextRange selected = selectionOf(*editor_);
        const std::string text = source().substr(static_cast<std::size_t>(selected.start), static_cast<std::size_t>(selected.length()));
        if (mode_ == Mode::Preview || core::utils::trim(text).empty())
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

        core::ai::Request request;
        std::string header = "Correction of the selected text";
        if (ownInstruction)
        {
            const auto instruction = dialogs::askInstruction(host_, text);
            if (!instruction)
                return;
            core::Settings settings = host_.settings();
            settings.rememberInstruction(*instruction);
            host_.setSettings(settings);
            request = core::ai::ownInstruction(text, *instruction);
            header = *instruction;
        }
        else
            request = core::ai::correction(text, host_.settings().aiCorrectionPrompt);
        const auto answer = askedClaude(std::move(request), header, text, [&text](const std::string& result) { return core::ai::fitted(result, text); });
        if (answer && source().compare(std::min(static_cast<std::size_t>(selected.start), source().size()), text.size(), text) == 0)
            takeAnswer(selected.start, selected.end, *answer);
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
        const std::string text = source();
        const int at = selectionOf(*editor_).end;
        const core::ai::Place place{note_.title, text.substr(0, static_cast<std::size_t>(at)), text.substr(static_cast<std::size_t>(at))};

        // The text of an encrypted note goes out only if the user says so each time, and what is written for it is not kept.
        core::Settings settings = host_.settings();
        bool readsNote = settings.aiReadsNote && !note_.isEncrypted;
        const bool canRead = !core::utils::trim(text).empty() && text.size() <= 200'000;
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
        const auto answer = askedClaude(core::ai::newText(*instruction, place, readsNote), *instruction, {}, [&place](const std::string& result) { return core::ai::unwrapped(result, place); });
        if (answer && !answer->empty() && source() == text)
            takeAnswer(at, at, core::ai::placed(*answer, place));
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

    std::optional<std::string>NotePage::askedClaude(core::ai::Request request, const std::string& header, const std::string& text, const std::function<std::string(const std::string&)>& fit)
    {
        host_.settings().address(request);
        const core::ai::Choice choice = host_.aiChoice();
        request.model = choice.model;
        request.effort = choice.effort;
        return dialogs::runAi(host_, header, request, text, fit);
    }

    void NotePage::takeAnswer(int from, int to, const std::string& answer)
    {
        if (save())
            store().keepVersion(note_.id);
        apply({from, to, answer, from, from + static_cast<int>(answer.size())});
        editor_->setFocus();
    }
}
