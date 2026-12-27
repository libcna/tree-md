#pragma once

#include <QLineEdit>

#include "core/Sources.hpp"
#include "core/MarkdownEdit.hpp"
#include "core/TableEdit.hpp"
#include "ui/RunPane.hpp"
#include "ui/Completion.hpp"
#include "ui/MarkdownView.hpp"
#include "ui/SpellMarks.hpp"
#include "ui/Ui.hpp"
#include "ui/Widgets.hpp"

class QMenu;
class QVBoxLayout;

namespace treemd::ui::dialogs
{
    class Given;
}

namespace treemd::ui
{
    /// A field that would like to be so many letters wide, and gives way if there is no room.
    class ColumnField : public QLineEdit
    {
    public:
        explicit ColumnField(int columns, const std::string& text = {});
        [[nodiscard]] QSize sizeHint() const override;

    private:
        int columns_;
    };

    /// What a tab shows: one note with its title, the tool bar for markdown, the editor, the preview, and at the
    /// right its tags, properties, attachments and the notes that link to it.
    ///
    /// The text is saved by itself a moment after the last change, and whenever the page shows another note, is
    /// closed or the application ends.
    class NotePage : public QWidget
    {
    public:
        enum class Mode
        {
            Edit,   ///< the markdown source
            Split,  ///< the source and the preview side by side
            Preview ///< the preview alone
        };

        /// What the tool bar and the menu Format do to the text.
        enum class Format
        {
            Bold,
            Italic,
            Strikethrough,
            Code,
            Heading1,
            Heading2,
            Heading3,
            Heading4,
            Heading5,
            Heading6,
            NoHeading,
            NextHeading, ///< none, level 1, 2, 3, and none again
            BulletList,
            NumberedList,
            TaskList,
            Quote,
            Link,
            NoteLink,
            Attachment,
            CodeBlock,
            Table,
            TableOfNotes,       ///< a block that shows the notes which fit a query
            TableFromClipboard, ///< cells of a spreadsheet, or CSV
            TableFromFile,      ///< a CSV file that the user chooses
            Rule
        };

        NotePage(Host& host, Id noteId);
        ~NotePage() override;

        [[nodiscard]] Id noteId() const { return note_.id; }
        [[nodiscard]] const std::string& title() const { return note_.title; }
        /// Shows another note in this page. False if the text of the note before could not be saved; the page then stays
        /// with it.
        bool showNote(Id noteId);
        /// Writes the text to the vault if it has changed. False if that failed; it is tried again a little later.
        bool save();
        /// Takes over the title and the properties that are being typed and saves the text: before the page goes away.
        /// False if something could not be saved.
        bool finish();
        /// Whether a title or a property is being typed that is not in the vault yet. They are not stored before they are done, as
        /// links in other notes follow a title.
        [[nodiscard]] bool isTypingDetails() const;
        /// Ends timers and listeners: the page is closed or its window goes away.
        void close();
        /// Reads again what other parts of the window may have changed: the title, the star, tags and the rest.
        /// The text of the editor is kept if it has unsaved changes.
        void refresh();
        /// Another text was stored, which tables of notes in the preview may show.
        void refreshTables();

        /// Shows the note anew after its text was locked, unlocked, encrypted or made readable. The text must be saved.
        void reload() { load(note_.id); }
        /// Runs the block of code at the caret.
        void runBlock();
        [[nodiscard]] bool isEncrypted() const { return note_.isEncrypted; }

        /// Takes over the sizes and colours of Host::settings().
        void applySettings();

        void setMode(Mode mode);
        [[nodiscard]] Mode mode() const { return mode_; }
        void setDetailsShown(bool shown);
        [[nodiscard]] bool isDetailsShown() const { return detailsShown_; }

        void format(Format format);
        /// Changes the table where the caret is; tells the user if there is none.
        void editTable(edit::TableAction action);
        /// Has Claude correct the selected text, or do with it what the user says. Nothing is changed before the user has
        /// seen the result and agreed.
        void askClaude(bool ownInstruction);
        /// Has Claude write a new text where the caret is, by an instruction of the user.
        void writeWithClaude();
        void focusEditor();
        void focusTitle();
        /// Asks for a heading and goes there.
        void chooseHeading();
        /// Shows the heading of this number in the source and in the preview, whichever are there.
        void goToHeading(std::size_t number);
        /// The same for the heading that a link names.
        void goToHeading(const std::string& text);
        /// Goes into the text, to a place of it or to its end.
        void placeCaret(std::optional<std::size_t> place);
        void showFind();
        /// Goes to the next word that is spelled wrong.
        void nextMistake();
        /// Copies files into the vault as attachments of the note and writes them into the text at the caret.
        void attachFiles(const dialogs::Given& files);
        void chooseAttachments();
        /// "120 words, 800 characters".
        [[nodiscard]] std::string countsText() const;
        [[nodiscard]] bool isModified() const { return modified_ || titlePending_; }
        /// Makes the part at the right anew. What is being typed there stays, and so does the caret.
        void rebuildDetails();
        /// What depends on the text of this note, after it was saved: the notes that it links to, mentions and similar notes. The
        /// other parts of the details are not touched.
        void refreshConnections();

    protected:
        void dragEnterEvent(QDragEnterEvent* event) override;
        void dropEvent(QDropEvent* event) override;
        /// Of the editor and the preview: their keys, their wheel, and which of them the user touches.
        bool eventFilter(QObject* watched, QEvent* event) override;

    private:
        /// Does something after the present event, unless the page was closed by then.
        void later(std::function<void()> action);
        /// Does something when the user goes away from a field, as long as @p alive lives: a field may live longer than what it
        /// was made for, and it loses the focus last of all.
        static void onFocusLost(QLineEdit* field, std::weak_ptr<int> alive, std::function<void()> action);
        /// The headings that can be meant by what is typed behind the "#" of a link.
        void addHeadings(const std::string& query, std::vector<Completion::Choice>& choices);
        /// False if there is no key of the Claude API, also after the user was asked for one.
        bool hasClaude();
        /// With the key of the settings and the model and the effort that hold now. Nothing if the user does not want the answer.
        std::optional<std::string> askedClaude(ai::Request request, const std::string& header, const std::string& text, const std::function<std::string(const std::string&)>& fit);
        /// Puts an answer into the text and selects it; the state before is in the history.
        void takeAnswer(int from, int to, const std::string& answer);
        void build();
        [[nodiscard]] QWidget* buildHeader();
        [[nodiscard]] QWidget* buildMarkdownBar();
        [[nodiscard]] QWidget* buildFindBar();
        void buildEditor();
        void buildPreview();
        [[nodiscard]] MarkdownView::Callbacks callbacksOfPreview();
        void load(Id noteId);
        void layoutContent();
        void setEditorFont();
        /// Lengths that do not come from the rules of Theme.cpp, in the size of the interface.
        void applyScale();
        void applyScaleOfDetails();
        void textChanged();
        void updatePreview();
        /// Runs a block of code; @p info is the word behind the ```.
        void run(const std::string& info, const std::string& code);
        /// Whether the text cannot be changed now.
        [[nodiscard]] bool isFixed() const { return note_.isProtected || note_.isLocked; }
        [[nodiscard]] std::string source() const;
        void apply(const edit::Change& change);
        /// Changes the text as @p make says for the text and its selection, as one step that can be undone.
        void modify(const std::function<edit::Change(const std::string& text, int start, int end)>& make);
        bool editorKey(const QKeyEvent& event);
        /// Takes over the title that was typed; false if it could not be stored, which is tried again later.
        bool commitTitle();
        void insertNoteLink();
        void closeFind();
        /// Puts what the clipboard has into the note: pictures and files as attachments, a part of a web page or cells of a
        /// table as markdown, else the plain text.
        void paste();
        /// The first of these. False if there are no pictures, or text beside them.
        bool pastePicture();
        /// The page or the cells of the clipboard as markdown; nothing if the plain text is as good.
        [[nodiscard]] std::optional<std::string> pastedMarkdown();
        void insertTable(const std::vector<std::vector<std::string>>& rows);
        void showPictureMenu(const MarkdownView::Picture& picture, QPoint screen);
        void setPictureWidth(const MarkdownView::Picture& picture, int width);
        /// Stores a picture of the web as an attachment, which the text shows from then on.
        void keepPicture(const std::string& address);
        /// Gives the source another text as one step that can be undone, without going away from the preview.
        void replaceText(const std::string& text);
        /// Brings the other side of the split view to the place that is shown on the side where the user scrolls or writes.
        void alignSides();
        void askToAlign();
        /// Lists the headings in the panel at the right, if they have changed.
        void updateContents();
        /// Shows what the link that is being typed could mean, or hides the list.
        void updateCompletion();
        void complete(const Completion::Choice& choice);
        /// The file of the attachment of this name; if there is none, "%20" and the like are read as in an address.
        [[nodiscard]] std::optional<std::filesystem::path> attachmentNamed(const std::string& name);
        /// Whether the note is protected; tells the user so if it is.
        bool refuseChange();
        /// Shows the star, the lock and what can be edited.
        void showState();
        void find(bool forward);
        /// After the view was changed: what was found is shown there, too.
        void showFound();

        void buildDetails();
        /// Takes over what stands in the fields for properties.
        void commitFields();
        [[nodiscard]] QWidget* tasksPart();
        [[nodiscard]] QWidget* tagsPart();
        [[nodiscard]] QWidget* aliasesPart();
        [[nodiscard]] QWidget* propertiesPart();
        [[nodiscard]] QWidget* sourcesPart();
        void editSource(const Citation& citation);
        [[nodiscard]] QWidget* attachmentsPart();
        /// Notes one below the other, under a heading; or @p none if there are none.
        [[nodiscard]] QWidget* notesPart(const std::string& name, const std::vector<NoteInfo>& notes, const std::string& none);
        [[nodiscard]] QWidget* backlinksPart();
        [[nodiscard]] QWidget* linkedNotesPart();
        /// These two are closed at first, and nothing is looked for until they are opened. The vault remembers which are open.
        [[nodiscard]] QWidget* mentionsPart();
        [[nodiscard]] QWidget* similarPart();
        /// The heading of such a part; a click opens or closes it.
        [[nodiscard]] QPushButton* opener(const std::string& name, const std::string& setting, const std::string& tooltip);
        [[nodiscard]] QWidget* infoPart();
        /// The details anew after the present event, and every view of the notes.
        void showChangedDetails();
        [[nodiscard]] Store& store() { return host_.vault().store(); }

        Host& host_;
        Note note_;
        Mode mode_ = Mode::Split;
        bool detailsShown_ = true;
        bool modified_ = false;     ///< the editor has text that is not saved
        bool titlePending_ = false; ///< the field has a title that could not be stored
        bool loading_ = false;      ///< the editor is being filled by the program
        std::shared_ptr<int> life_ = std::make_shared<int>(); ///< ends when the page is closed; its widgets live on for a moment

        QWidget* header_ = nullptr;
        QLineEdit* title_ = nullptr;
        QPushButton *star_ = nullptr, *lock_ = nullptr;
        QPushButton* encrypted_ = nullptr; ///< locks again
        QPushButton *editMode_ = nullptr, *splitMode_ = nullptr, *previewMode_ = nullptr, *detailsToggle_ = nullptr;
        QWidget* markdownBar_ = nullptr;
        QWidget* findBar_ = nullptr;
        QLineEdit* findField_ = nullptr;
        QLabel* findStatus_ = nullptr;

        Splitter* outer_ = nullptr;   ///< the text and the details
        Splitter* content_ = nullptr; ///< the source and the preview
        double outerDivider_ = 0.76, contentDivider_ = 0.5;
        QPlainTextEdit* editor_ = nullptr;
        SpellMarks* spellMarks_ = nullptr;
        MarkdownView* preview_ = nullptr;
        QWidget* lockedPane_ = nullptr; ///< in place of the text while it is locked
        QLabel* lockedText_ = nullptr;
        bool lockedShown_ = false;
        RunPane* runPane_ = nullptr;
        QMenu* pictureMenu_ = nullptr;
        std::vector<code::Runner> runners_ = code::defaultRunners(); ///< those that the preview was made for
        bool webPictures_ = false;
        bool previewLeads_ = false; ///< the user has scrolled in the preview last, not in the source
        bool aligning_ = false, alignAsked_ = false;

        std::unique_ptr<Completion> completion_;
        bool completionAsked_ = false;                 ///< updateCompletion() comes after the present event
        std::optional<std::size_t> completionRefused_; ///< the user has closed the list for the link that begins here

        QScrollArea* detailsScroll_ = nullptr;
        QVBoxLayout* details_ = nullptr;
        QFrame* contentsPart_ = nullptr;
        QScrollArea* contentsScroll_ = nullptr;
        QVBoxLayout* contents_ = nullptr;                  ///< the headings
        std::optional<std::vector<md::Heading>> headings_; ///< those that are listed
        QWidget *linkedNotesPart_ = nullptr, *mentionsPart_ = nullptr, *similarPart_ = nullptr;
        double detailsScale_ = 1; ///< that the details were made for
        struct Field
        {
            std::function<std::string()> name; ///< the same one when the details are made anew
            QLineEdit* widget = nullptr;
            bool isNew = false;                ///< it is for something that is not there yet, and empty at first
            std::function<bool()> isTyped;     ///< something stands in it that take() would write into the vault
            std::function<void()> take;
        };
        std::vector<Field> fields_;                                  ///< those of the details
        std::shared_ptr<int> detailsLife_ = std::make_shared<int>(); ///< ends when the details are made anew

        QTimer saveTimer_, previewTimer_;
        QTimer longestTimer_; ///< who types without a pause is saved too
        QTimer retryTimer_;
    };
}
