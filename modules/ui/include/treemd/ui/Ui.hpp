// What every part of the user interface of tree-md uses: texts between the core and Qt, a few helpers that build small
// widgets, and what the parts of the window ask of it.
#pragma once

#include <functional>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <QFrame>
#include <QImage>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QPushButton>
#include <QString>
#include <QTimer>
#include <QWidget>

#include "treemd/core/ai/Ai.hpp"
#include "treemd/core/Settings.hpp"
#include "treemd/core/Spelling.hpp"
#include "treemd/core/TreeChanges.hpp"
#include "treemd/core/utils/Utils.hpp"
#include "treemd/core/Vault.hpp"
#include "treemd/ui/Theme.hpp"

class QBoxLayout;
class QComboBox;
class QUrl;


namespace treemd::ui
{
    /// The name of the application as the user sees it.
    inline constexpr const char* APP_NAME = "Tree MD";

    /// @name Texts
    /// The core has UTF-8 in std::string, Qt has UTF-16 in QString. A place in a text of the core is a byte.
    /// qs() and str() undo each other, whatever the text is: what comes from Qt unchanged is stored unchanged. A byte that is no
    /// UTF-8 is half of a pair in the QString, U+DC80 to U+DCFF, which no text has by itself; it is shown as "�".
    /// @{
    [[nodiscard]] QString qs(std::string_view text);
    [[nodiscard]] std::string str(const QString& text);
    /// An address of the web, or that of a file by its path. The name of a file need not be UTF-8.
    [[nodiscard]] QUrl urlOf(const std::string& address);
    /// The text for a button, a menu or a tab, where Qt takes a single "&" for the sign of a key.
    [[nodiscard]] QString plain(std::string_view text);
    /// The byte in the UTF-8 form of @p text for a place in it, and back. Linear: for many places go on from the last one.
    [[nodiscard]] std::size_t byteOf(QStringView text, qsizetype place);
    [[nodiscard]] qsizetype placeOf(std::string_view text, std::size_t byte);
    /// How much room the letter at a byte has in both forms.
    struct Letter
    {
        int bytes = 1, units = 1;
    };
    [[nodiscard]] Letter letterAt(std::string_view text, std::size_t byte);
    /// @}

    /// A field with one line. QLineEdit cuts every text off after 32767 signs, also one that is only shown and stored again.
    class LineField : public QLineEdit
    {
    public:
        explicit LineField(const QString& text = {}, QWidget* parent = nullptr);
    };
    /// A field that would like to be so many letters wide, and gives way if there is no room.
    class ColumnField : public LineField
    {
    public:
        explicit ColumnField(int columns, const std::string& text = {});
        [[nodiscard]] QSize sizeHint() const override;

    private:
        int columns_;
    };
    /// Lets the user write into a box, too. It neither completes what is written nor keeps it for the next time.
    void makeWritable(QComboBox& box);

    /// @name Classes
    /// The names by which the rules of Theme.cpp know a widget, several with a blank between them.
    /// @{
    void setClass(QWidget* widget, const std::string& names);
    [[nodiscard]] bool hasClass(const QWidget* widget, const std::string& name);
    /// The size of its letters, which grow with the interface. For those that the user can change on their own; others have
    /// theirs from the rules in Theme.cpp.
    void setLetterSize(QWidget* widget, int size);
    /// @}

    /// @name Small widgets
    /// All of them belong to the layout or the widget that they are put into.
    /// @{
    /// A flat button of a tool bar with a tooltip.
    [[nodiscard]] QPushButton* toolButton(const std::string& text, const std::string& tooltip, std::function<void()> action = {});
    [[nodiscard]] QPushButton* button(const std::string& text, std::function<void()> action = {});
    /// A text that is shown as it is, without HTML.
    [[nodiscard]] QLabel* label(const std::string& text);
    [[nodiscard]] QLabel* styledLabel(const std::string& text, const std::string& names);
    /// The same, broken into lines.
    [[nodiscard]] QLabel* wrappedLabel(const std::string& text, const std::string& names = {});
    /// Takes the room that is left in a line or in a column.
    [[nodiscard]] QWidget* spring();
    /// The upright line between groups of a tool bar.
    [[nodiscard]] QWidget* separator();
    /// Widgets beside each other or below each other. nullptr in the list is left out.
    [[nodiscard]] QFrame* row(int spacing, std::initializer_list<QWidget*> widgets);
    [[nodiscard]] QFrame* column(int spacing, std::initializer_list<QWidget*> widgets);
    /// Takes all widgets out of a layout and deletes them a moment later, as one of them may be what is being clicked.
    void clear(QLayout* layout);
    /// The sign of a lock, for what is protected.
    [[nodiscard]] QWidget* lockIcon();
    void drawLock(QPainter& painter, const QRectF& box, const QColor& color);
    /// Says something at the pointer, as a tooltip; wide texts are broken into lines.
    void setTip(QWidget* widget, const std::string& text);
    /// The same text for where Qt wants it in another way: nothing in it is taken for HTML.
    [[nodiscard]] QString tipOf(const std::string& text);
    /// @}

    /// Runs an action after the present event, but only if @p context still exists then. For handlers that make the part of
    /// the window anew that they belong to.
    void later(QObject* context, std::function<void()> action);
    /// The same from any thread, for as long as the program runs.
    void post(std::function<void()> action);
    /// Lets @p handler see the keys before @p widget does; true if it has used the key up. The menu of the window comes first:
    /// a key of it does not come here.
    void filterKeys(QWidget* widget, std::function<bool(QKeyEvent&)> handler);

    class WebPicture;

    using core::Id;
    
    /// What the parts of the window ask of the window: going to notes and telling that something has changed.
    class Host
    {
    public:
        virtual ~Host() = default;
        /// The window itself, as what belongs to it needs it.
        [[nodiscard]] virtual QWidget* widget() = 0;
        void later(std::function<void()> action) { ui::later(widget(), std::move(action)); }
        [[nodiscard]] virtual core::Vault& vault() = 0;
        /// Moves and deletes notes, so that the user can take it back.
        [[nodiscard]] virtual core::TreeChanges& treeChanges() = 0;
        [[nodiscard]] virtual const treemd::core::Settings& settings() const = 0;
        /// Takes over other settings: they are stored, and everything is shown by them.
        virtual void setSettings(const treemd::core::Settings& settings) = 0;
        [[nodiscard]] virtual core::Spelling& spelling() = 0;
        /// Shows a note: in the tab that is open, or in a tab of its own.
        virtual void openNote(Id noteId, bool newTab) = 0;
        /// Follows a link in double brackets that stands in the note @p from.
        virtual void followLink(Id from, const std::string& target, bool newTab) = 0;
        /// Opens an address or a file with the program of the system.
        virtual void openExternally(const std::string& address) = 0;
        /// The title, the place, the tags or the star of notes changed: every view of them is brought up to date.
        virtual void notesChanged() = 0;
        /// Tasks or reminders changed.
        virtual void tasksChanged() = 0;
        /// A text was saved; what depends on texts (backlinks, the search) may have changed.
        virtual void contentSaved(Id noteId) = 0;
        virtual void showStatus(const std::string& text) = 0;
        /// Looks for notes with a tag in the search panel.
        virtual void searchFor(const std::string& query) = 0;
        /// Lets the user choose a note by its title; nothing if the dialog was closed.
        [[nodiscard]] virtual std::optional<Id> chooseNote(const std::string& prompt) = 0;
        /// Gives a note another title; links to it in other notes follow.
        virtual void renameNote(Id noteId, const std::string& title) = 0;
        /// Makes a link of the first place where the text of @p source mentions the note @p target.
        virtual void linkMention(Id source, Id target) = 0;
        /// A note was made with this title, or has got it or an alias: asks whether a wanted note of this name goes off the list,
        /// and whether another note loses this name if it has it as an alias.
        virtual void nameGiven(Id noteId, const std::string& name) = 0;
        /// The text of the page that is shown was edited or saved: the status line tells it.
        virtual void pageChanged() = 0;

        /// What the clipboard has besides text.
        struct Pasted
        {
            std::string pictureExtension, picture;    ///< ".png" and the contents of such a file; empty without a picture
            std::vector<std::filesystem::path> files; ///< files that were copied in a file manager
            std::string html;                         ///< what a browser or a text processor gives beside the plain text
        };
        [[nodiscard]] virtual Pasted clipboard() = 0;
        /// A picture on the web; nullptr if the user does not want such ones to be loaded.
        [[nodiscard]] virtual std::shared_ptr<WebPicture> webPicture(const std::string& address) = 0;
        /// Shows a picture over the whole window until the user clicks. @p width is how wide it is by itself.
        virtual void showPicture(const QImage& image, double width) = 0;
        /// The model and the effort for Claude: those that the user has chosen since the start of the application, else those of
        /// the settings.
        [[nodiscard]] virtual treemd::core::ai::Choice aiChoice() const = 0;
        virtual void setAiChoice(const treemd::core::ai::Choice& choice) = 0;
        /// Has Claude work on a request; see ai::start().
        [[nodiscard]] virtual std::unique_ptr<treemd::core::ai::Job> startAi(const treemd::core::ai::Request& request, std::function<void(const std::string&)> progress, std::function<void(const treemd::core::ai::Result&)> done) = 0;

        /// What can be done with a note or a tree from several places of the window.
        enum class Command
        {
            OpenInNewTab,
            OpenBeside,   ///< at the other side of the window, beside the note that is shown
            Appearance,   ///< asks for the icon and the colour of the note in the tree
            FromTemplate, ///< a note made of a template that the user chooses
            DailyNote,    ///< the note of today, which is made if it is not there
            NewSibling, ///< a note behind this one
            NewChild,   ///< a note below this one
            Duplicate,  ///< a note with the text of this one behind it, under a name that the user gives
            Rename,
            Trash,
            MoveUp,
            MoveDown,
            Indent,  ///< below the sibling before it
            Outdent, ///< behind its parent
            MoveTo,  ///< to a parent or a tree that the user chooses
            UndoMove, ///< takes back what was moved or put into the trash last
            RedoMove,
            AddTags, ///< to all notes that are given; the user writes them
            ToggleFavorite,
            CopyLink,
            ExportMarkdown,  ///< writes the note and all below it as markdown files
            ExportWeb,       ///< writes the note and all below it as web pages
            History,         ///< shows the earlier states of a note
            Sources, ///< shows all sources, with the one of this number selected, if it is not 0
            ToggleProtected, ///< asks whether the notes below are meant too, if there are any
            ToggleEncrypted, ///< the same for the encryption of the text
            Unlock,          ///< asks for the password and shows the encrypted notes that are open
            Lock,            ///< hides them again
            NewTask,     ///< for a note, or for the tree that is shown with 0
            NewNoteTask, ///< for the note that is shown
            EditTask,    ///< @p id is a task here and in the next one
            DeleteTask,
            NewReminder, ///< of a note
            CreateWanted, ///< @p id is a wanted note here and in the next two
            CreateWantedBelow, ///< below the note that is shown
            RemoveWanted,
            ShowWantedLinks, ///< the notes that have a link to it
            Sheets, ///< of a tree, in a tab
            NewTree,
            RenameTree,
            MoveTreeUp, ///< in the list of trees
            MoveTreeDown,
            DeleteTree
        };
        /// @p id is a note, or a tree for the commands on trees; 0 means the note or the tree that is shown.
        virtual void command(Command command, Id id = 0) = 0;
        /// The same for several notes at once, in the order of the tree. Only for moving them, the trash, tags and the exports.
        virtual void commandForAll(Command command, const std::vector<Id>& notes) = 0;
    };
}
