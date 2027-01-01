#pragma once

#include <atomic>
#include <chrono>
#include <utility>

#include <QDialog>

#include "treemd/core/ai/AiTalk.hpp"
#include "treemd/core/Api.hpp"
#include "treemd/core/FullBackup.hpp"
#include "treemd/core/Markdown.hpp"
#include "treemd/core/Sources.hpp"
#include "treemd/core/Sync.hpp"
#include "treemd/core/Tasks.hpp"
#include "treemd/ui/Ui.hpp"

class QComboBox;
class QHBoxLayout;
class QVBoxLayout;
class QPlainTextEdit;

namespace treemd::ui::dialogs
{
    using namespace treemd::core;
    
    /// Exists while a dialog waits for its answer. A dialog that opens above another one belongs to that one.
    class Scope
    {
    public:
        explicit Scope(QDialog* dialog);
        ~Scope();
        Scope(const Scope&) = delete;
        Scope& operator=(const Scope&) = delete;
    };
    /// Whether a dialog is waiting. The window must not be replaced then.
    [[nodiscard]] bool isOpen();
    /// The window that a new dialog belongs to: that of the dialog above all others, else that of the application.
    [[nodiscard]] QWidget* owner(Host& host);
    /// The same without a Host, before a vault is open: the window of @p widget if no dialog is open.
    [[nodiscard]] QWidget* owner(QWidget* widget);

    /// A dialog as all of tree-md have it: a heading, what is asked, and the buttons at the bottom.
    class Box : public QDialog
    {
    public:
        /// The place of a button: from left to right in this order, the first one at the left edge.
        enum class Place
        {
            Left,
            Other,
            No,
            Yes,
            Cancel,
            Accept ///< also what Enter presses
        };
        enum class Icon
        {
            None,
            Information,
            Question,
            Error
        };
        Box(QWidget* owner, const std::string& title, const std::string& heading, Icon icon = Icon::None);

        /// A button that ends the dialog; wait() gives it then.
        QPushButton* addButton(const std::string& text, Place place);
        /// The buttons that most dialogs have. Escape and the closing of the window mean the button that cancels or closes.
        QPushButton* addCancel() { return addButton("Cancel", Place::Cancel); }
        QPushButton* addClose() { return addButton("Close", Place::Cancel); }
        /// What is asked. The dialog takes it over.
        void setContent(QWidget* content);
        void setHeading(const std::string& text);
        /// What has the keys at first.
        void setFirst(QWidget* widget) { first_ = widget; }
        /// Asked when a button is pressed that ends the dialog; false keeps it open.
        void setCheck(std::function<bool(QPushButton*)> check) { check_ = std::move(check); }
        /// Ends the dialog as if this button had been pressed, without asking setCheck().
        void finish(QPushButton* button);

        /// Shows the dialog and waits for its end. The button that ended it; nullptr if it was closed or cancelled with Escape.
        QPushButton* wait();

    protected:
        void keyPressEvent(QKeyEvent* event) override;
        void showEvent(QShowEvent* event) override;

    private:
        QLabel* heading_;
        QVBoxLayout* middle_;
        QHBoxLayout* buttons_;
        std::vector<std::pair<Place, QPushButton*>> placed_;
        QPointer<QWidget> first_;
        std::function<bool(QPushButton*)> check_;
        QPushButton* pressed_ = nullptr;
    };

    /// Lets the user find a note by its title; the list follows the typing.
    [[nodiscard]] std::optional<Id> quickOpen(Host& host, const std::string& header);

    /// Lets the user go back to one of these notes; the first one is chosen already.
    [[nodiscard]] std::optional<Id> chooseRecent(Host& host, const std::vector<NoteInfo>& notes);

    struct NoteLook
    {
        std::string icon, color;
    };
    /// Asks for the icon and the colour of a note in the tree.
    [[nodiscard]] std::optional<NoteLook> chooseLook(Host& host, const std::string& title, const NoteLook& present);

    /// Asks which of several notes is meant. @p question tells what they have in common.
    [[nodiscard]] std::optional<Id> chooseAmong(Host& host, const std::string& question, const std::vector<NoteInfo>& notes);

    struct QueryChoice
    {
        std::string name; ///< under which the search is to be kept; may be empty
        std::string query;
    };
    /// Lets the user put a search together from conditions, or write it as a text. It begins with @p present.
    [[nodiscard]] std::optional<QueryChoice> askQuery(Host& host, const QueryChoice& present);

    struct CopyChoice
    {
        std::string title;
        bool withDetails = false; ///< also its tags, properties and sources
    };
    /// Asks for the title of a copy of the note.
    [[nodiscard]] std::optional<CopyChoice> askCopy(Host& host, const NoteInfo& note);

    struct Destination
    {
        Id treeId = 0;
        std::optional<Id> parentId; ///< none: among the roots of the tree
    };
    /// Asks for the new parent of a note, which may also be a tree itself.
    [[nodiscard]] std::optional<Destination> chooseDestination(Host& host, const std::vector<NoteInfo>& moved);

    /// Shows the trash. Notes can be taken back or removed for good. True if anything has changed.
    bool showTrash(Host& host);

    [[nodiscard]] std::optional<std::string> askText(Host& host, const std::string& header, const std::string& label, const std::string& initial = {});
    [[nodiscard]] std::optional<std::string> askText(QWidget* window, const std::string& header, const std::string& label, const std::string& initial = {});
    /// @p action is the text of the button that agrees.
    [[nodiscard]] bool confirm(Host& host, const std::string& header, const std::string& text, const std::string& action);
    /// A question with two answers: true for @p yes, false for @p no. Nothing if the user gave up, which can be done only
    /// with @p mayCancel; closing the dialog means @p no without it.
    [[nodiscard]] std::optional<bool> ask(Host& host, const std::string& header, const std::string& text, const std::string& yes, const std::string& no, bool mayCancel);
    /// Whether something is meant for a note alone (false) or also for the notes below it (true); nothing if the user
    /// gave up.
    [[nodiscard]] std::optional<bool> askWithDescendants(Host& host, const std::string& header, const std::string& text, int descendants);
    void inform(Host& host, const std::string& header, const std::string& text);
    void showError(Host& host, const std::string& header, const std::string& text);
    void showError(QWidget* window, const std::string& header, const std::string& text);
    void showHelp(Host& host);
    /// Asks for a folder, or for files. @p start is where the user begins to look; empty for the home folder.
    [[nodiscard]] std::optional<std::filesystem::path> chooseFolder(Host& host, const std::string& title, const std::filesystem::path& start = {});
    [[nodiscard]] std::optional<std::filesystem::path> chooseFolder(QWidget* window, const std::string& title, const std::filesystem::path& start = {});
    /// The files that the user chooses; none if they have changed their mind.
    [[nodiscard]] std::vector<std::filesystem::path> chooseFiles(Host& host, const std::string& title, const std::filesystem::path& start = {});
    [[nodiscard]] std::vector<std::filesystem::path> chooseFiles(QWidget* window, const std::string& title, const std::filesystem::path& start = {});
    /// Does something that may take long in a thread of its own, behind a dialog that shows how far it is and can cancel it.
    /// What the task gives; what it throws comes out here.
    bool work(QWidget* window, const std::string& header, const std::function<bool(const WorkProgress&, const std::atomic<bool>&)>& task);
    /// How long work() waits before it shows the dialog, so that a short task does without one.
    extern std::chrono::milliseconds workPatience;
    /// Asks for the name and the place of a new vault until they can be used. The folder, which is not made yet.
    [[nodiscard]] std::optional<std::filesystem::path> askNewVault(QWidget* window, const std::string& header, const std::string& explanation, const std::string& action, const std::string& name);
    /// Lets the user choose a full backup and makes a vault of it. Its folder, or nothing if there is no new vault.
    [[nodiscard]] std::optional<std::filesystem::path> restoreVault(QWidget* window);
    struct TemplateChoice
    {
        Id templateId = 0;
        std::string title;
    };
    /// Asks which template a new note is made of, and for its title.
    [[nodiscard]] std::optional<TemplateChoice> chooseTemplate(Host& host);
    /// Asks for one of the headings of a note; its number.
    [[nodiscard]] std::optional<std::size_t> chooseHeading(Host& host, const std::vector<md::Heading>& headings);
    /// Lets the user write a task. What is to be saved, or nothing.
    [[nodiscard]] std::optional<Task> editTask(Host& host, const Task& task);
    /// Lets the user write a new source (id 0) or change one, and stores it. Its id, or nothing.
    [[nodiscard]] std::optional<Id> editSource(Host& host, const Source& source);
    /// The same for the source that a note refers to, which is chosen or made, with the place in it. True if it was stored.
    bool editCitation(Host& host, const Citation& citation);
    /// All sources, with @p source selected, and the notes that refer to them. The note that the user wants to see.
    [[nodiscard]] std::optional<Id> showSources(Host& host, Id source = 0);
    struct ReminderChoice
    {
        int days = 0;
        std::string text;
    };
    [[nodiscard]] std::optional<ReminderChoice> askReminder(Host& host, const std::string& noteTitle);
    [[nodiscard]] std::optional<int> askDays(Host& host, const std::string& question, int initial);
    /// @p page is the name of the page that is shown first.
    void showSettings(Host& host, const std::string& page = {});
    /// A field that hides what is typed.
    [[nodiscard]] QLineEdit* passwordField(const std::string& prompt);
    /// What is wrong with a new password, or nothing.
    [[nodiscard]] std::string problemOfPassword(const QLineEdit& chosen, const QLineEdit& repeated, int leastLetters);
    /// Asks until @p accept takes what was typed; it returns what is wrong with it, or nothing. The dialog takes the fields
    /// over. @p other is one more button that closes the dialog, and @p otherChosen tells that it did.
    bool askFields(QWidget* window, const std::string& header, const std::string& text, const std::vector<QLineEdit*>& fields, const std::string& action, const std::function<std::string()>& accept,
                   const std::string& other = {}, bool* otherChosen = nullptr);

    /// @name GitHub; see sync::
    /// @{
    /// work() for something that GitHub is asked for. False if the user has cancelled it.
    bool workWithGitHub(QWidget* window, const std::string& header, const std::function<void(const WorkProgress&, const std::atomic<bool>&)>& task);
    /// Asks for the address of a repository and a token until they can be used, and then for the password: for a new one if the
    /// repository is empty. @p present is what the vault has now.
    [[nodiscard]] std::optional<sync::Account> askConnection(QWidget* window, const sync::Account& present);
    /// Asks for the password of a repository that has another one than before.
    [[nodiscard]] std::optional<sync::Account> askChangedPassword(QWidget* window, const sync::Link& link);
    /// Asks for a new password. The account with it, which holds from the next sending on.
    [[nodiscard]] std::optional<sync::Account> askNewPassword(QWidget* window, const sync::Account& present);
    struct FetchedVault
    {
        std::filesystem::path directory;
        sync::Account account;
    };
    /// Makes a vault on this computer of the present version in a repository that the user names.
    [[nodiscard]] std::optional<FetchedVault> fetchVault(QWidget* window);
    struct VersionChoice
    {
        int number = 0;
        bool isRemoved = false; ///< else it is to become a vault of its own
    };
    /// The versions in the repository; @p number is the one that the vault comes from.
    [[nodiscard]] std::optional<VersionChoice> showVersions(Host& host, const std::string& repository, const std::vector<sync::Version>& versions, int number);
    /// @}

    /// Asks for the password of the encrypted notes, or lets the user choose one if there is none. True if they are
    /// unlocked then.
    bool unlockNotes(Host& host);
    void changePassword(Host& host);
    /// A new password for who has forgotten the present one; see Store::replacePassword(). True if there is one.
    bool replacePassword(Host& host);
    /// Asks for the forgotten password of notes that were left behind. True if some can be read again.
    bool recoverNotes(Host& host);

    /// What was written in the console the last time, as long as the program runs.
    struct RequestDraft
    {
        std::optional<api::Request> one;
        std::string several;
        bool isSeveral = false;
    };
    /// The console of the internal API, where the user writes requests. @p ask does one and shows what it has changed.
    void showApiConsole(Host& host, Id note, Id tree, RequestDraft& draft, const std::function<api::Response(const api::Request&)>& ask);

    /// The lines that differ between two texts, with some of those around them.
    [[nodiscard]] QWidget* diffView(const std::string& before, const std::string& after);
    /// The conversation with Claude, which goes on when the dialog is opened again, as long as the vault is open.
    struct TalkState
    {
        std::unique_ptr<ai::Talk> talk;
        std::string draft, used;
        std::vector<ai::Pages> pages; ///< that go with the next question
        bool onlyTree = false;
    };
    /// Lets the user choose PDFs and the pages of them that Claude gets. There are @p pagesBefore in the conversation already.
    [[nodiscard]] std::vector<ai::Pages> choosePdfPages(Host& host, std::size_t pagesBefore, std::size_t bytesBefore);
    struct TalkLink
    {
        std::string target;
        bool newTab = false;
    };
    /// Asking Claude about the notes, or for changes of them. @p note is the one that is open, or 0. The link in an answer that
    /// the user has clicked, if any.
    std::optional<TalkLink> showTalk(Host& host, TalkState& state, Id note, Id tree, const ai::Ask& read, const ai::Ask& write);

    /// The notes and their links as a picture; the note that the user has clicked. @p note is the one to look around at first; with
    /// 0 the user is asked for one when it is needed.
    std::optional<Id> showGraph(Host& host, Id note, Id tree);

    struct CalendarChoice
    {
        std::optional<Id> note; ///< to be opened, or
        std::string day;        ///< the note of this day
    };
    /// A month with the daily notes, the deadlines of tasks and the reminders.
    [[nodiscard]] std::optional<CalendarChoice> showCalendar(Host& host);
    /// Asks for an idea for the Inbox.
    [[nodiscard]] std::optional<std::string> capture(Host& host);
    [[nodiscard]] QPlainTextEdit* captureField();
    /// Shows links that lead nowhere, notes without links and attachments that no text shows. The user can go to one of
    /// the notes: its id.
    [[nodiscard]] std::optional<Id> showLinkCheck(Host& host);
    /// Checks the database and the files of the attachments and tells what is wrong. The note that the user wants to see.
    [[nodiscard]] std::optional<Id> showVaultCheck(Host& host);
    /// Lets the user replace a text in many notes, after showing what would change. True if notes were changed.
    bool replaceInNotes(Host& host, Id treeId);
    /// The fields for the model of Claude, whose name can be typed, and for the effort.
    [[nodiscard]] QComboBox* aiModelBox(const std::string& model);
    [[nodiscard]] QComboBox* aiEffortBox(const std::string& effort);
    /// Asks what is to be done with a text.
    [[nodiscard]] std::optional<std::string> askInstruction(Host& host, const std::string& text);
    /// Asks what is to be written, and whether the note is sent too (@p readsNote; not if it cannot be: @p canRead).
    [[nodiscard]] std::optional<std::string> askNewText(Host& host, bool canRead, bool& readsNote);
    /// Has a request done and shows the answer as it comes, at the end after @p fit. The text that is to take the place of
    /// @p text (empty for a new one), if the user agrees; it may have been edited.
    [[nodiscard]] std::optional<std::string> runAi(Host& host, const std::string& header, const ai::Request& request, const std::string& text,
                                                   const std::function<std::string(const std::string&)>& fit);
    /// Shows the earlier states of a note and what has changed since. The version that the user wants back, if any.
    [[nodiscard]] std::optional<Id> showHistory(Host& host, const NoteInfo& note);
}
