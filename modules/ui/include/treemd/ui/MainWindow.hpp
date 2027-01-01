#pragma once

#include <array>
#include <set>

#include "treemd/core/Api.hpp"
#include "treemd/core/Sync.hpp"
#include "treemd/core/Update.hpp"
#include "treemd/ui/Dialogs.hpp"
#include "treemd/ui/TaskViews.hpp"
#include "treemd/ui/WantedPanel.hpp"
#include "treemd/ui/Breadcrumbs.hpp"
#include "treemd/ui/NotePage.hpp"
#include "treemd/ui/NoteTree.hpp"
#include "treemd/ui/SheetPage.hpp"
#include "treemd/ui/SidePanels.hpp"
#include "treemd/ui/Ui.hpp"
#include "treemd/ui/WebPictures.hpp"
#include "treemd/ui/Widgets.hpp"

class QMenu;
class QMenuBar;
class QStackedWidget;

namespace treemd::ui
{
    using namespace treemd::core;
    /// The contents of the window for one vault: the menu, the panels at the left, the path of the note, the tabs
    /// and the status line. It is the Host of all these parts.
    ///
    /// Which notes are open, in which order and which one is shown is kept in the vault, so the next start shows
    /// the same tabs. A note is open in one tab at most, so that no two editors have different texts of it.
    ///
    /// Its functions stand in several files: MainWindowMenu.cpp has the menus, MainWindowTabs.cpp the tabs and the session, MainWindowCommands.cpp
    /// what is done with notes and trees, MainWindowVault.cpp what looks after the whole vault, MainWindowSync.cpp
    /// what brings it to GitHub and back, and MainWindow.cpp the rest.
    class MainWindow final : public QWidget, public Host
    {
    public:
        /// What the window needs from the application around it.
        struct Environment
        {
            /// Opens an address of the web or a file with the program of the system.
            std::function<void(const std::string&)> openDocument;
            /// Shows another vault in place of this one.
            std::function<void(std::filesystem::path)> switchVault;
            /// See AppConfig::vaults() and forgetVault().
            std::function<std::vector<std::filesystem::path>()> knownVaults;
            std::function<void(const std::filesystem::path&)> forgetVault;
            /// Stores the settings.
            std::function<bool(const treemd::core::Settings&)> saveSettings; ///< false if they could not be written
            /// Pictures and files in the clipboard; nothing if it is empty.
            std::function<Pasted()> clipboard;
            /// The sound for overdue tasks and reminders.
            std::function<void()> playSound;
            /// A message of the system: its title and its text.
            std::function<void(const std::string&, const std::string&)> notify;
            treemd::core::Settings settings;
            std::shared_ptr<treemd::core::Spelling> spelling;
            /// The model and the effort that the user has chosen in place of those of the settings; it is not stored, but another
            /// vault gets the same one.
            std::shared_ptr<std::optional<treemd::core::ai::Choice>> aiChoice = std::make_shared<std::optional<treemd::core::ai::Choice>>();
            /// ai::start() if it is empty; the tests put something in its place.
            std::function<std::unique_ptr<treemd::core::ai::Job>(const ai::Request&, std::function<void(const std::string&)>, std::function<void(const treemd::core::ai::Result&)>)> startAi;
            /// Loads a picture of the web; web::load() if it is empty.
            WebPictures::Load loadPicture;
            /// Asks for the newest release; update::start() if it is empty.
            std::function<std::unique_ptr<treemd::core::update::Check>(std::function<void(const treemd::core::update::Answer&)>)> checkForUpdate;
            /// @name GitHub; without these the vault is not connected
            /// @{
            /// How this vault is connected. Each thread needs one of its own.
            std::function<treemd::core::sync::Link()> syncLink;
            std::function<bool(const treemd::core::sync::Account&)> keepSyncAccount; ///< false if it could not be written
            /// The same for another vault, which was just made.
            std::function<void(const std::filesystem::path&, const treemd::core::sync::Account&)> connectVault;
            /// Closes this window, puts what was fetched in the place of the vault, and opens it again. With @p isKept what was here
            /// is told to the user, and stays.
            std::function<void(std::shared_ptr<treemd::core::sync::Fetching>, bool isKept)> replaceVault;
            /// @}
        };
        MainWindow(std::unique_ptr<treemd::core::Vault> vault, Environment environment);
        ~MainWindow() override;

        /// Writes a copy of the database next to it, with the date and the time in its name.
        void backUp();
        /// A backup with the attachments, in a folder that the user chooses.
        void backUpFully();
        void restoreBackup();
        /// Writes a note and all below it as web pages into a new folder and offers to open them.
        /// Looks for a new version if the settings say so and it was not done today.
        void lookForUpdateIfDue();
        void exportTo(const std::vector<Id>& notes, const std::filesystem::path& directory, bool asWeb = true);
        /// Opens the tabs of the last time.
        void restoreSession();
        /// The page of the tab that is shown; nullptr without one.
        [[nodiscard]] NotePage* currentPage() const;
        /// Saves all texts and which notes are open. False if a text could not be saved.
        bool saveAll();
        /// Stores what is being typed in all pages, before something works with the stored notes. False if that failed; the
        /// status line tells why then.
        bool finishPages();
        /// Saves everything; if that fails, asks whether to close nevertheless. Offers to send changes to GitHub.
        bool mayClose();

        /// The way of the internal API into the open window: what is being written is taken care of before, and what has changed is
        /// shown afterwards. To be used in the place of api::answer() whenever there is a window.
        [[nodiscard]] api::Response request(const api::Request& request, api::Access access);

        // Host
        [[nodiscard]] Vault& vault() override { return *vault_; }
        [[nodiscard]] TreeChanges& treeChanges() override { return treeChanges_; }
        [[nodiscard]] Spelling& spelling() override { return *environment_.spelling; }
        [[nodiscard]] QWidget* widget() override { return this; }
        /// "Name of the note – Tree MD", for the window around this.
        [[nodiscard]] QString title() const;
        [[nodiscard]] const Settings& settings() const override { return environment_.settings; }
        void setSettings(const Settings& settings) override;
        [[nodiscard]] ai::Choice aiChoice() const override { return environment_.aiChoice->value_or(ai::Choice{environment_.settings.aiModel, environment_.settings.aiEffort}); }
        void setAiChoice(const ai::Choice& choice) override { *environment_.aiChoice = choice; }
        void openNote(Id noteId, bool newTab) override;
        void followLink(Id from, const std::string& target, bool newTab) override;
        void openExternally(const std::string& address) override;
        void notesChanged() override;
        void contentSaved(Id noteId) override;
        void showStatus(const std::string& text) override;
        void searchFor(const std::string& query) override;
        [[nodiscard]] std::optional<Id> chooseNote(const std::string& prompt) override;
        void renameNote(Id noteId, const std::string& title) override;
        void linkMention(Id source, Id target) override;
        void nameGiven(Id noteId, const std::string& name) override;
        void pageChanged() override;
        void tasksChanged() override;
        /// Shows the reminders whose time has come and how many tasks are overdue, with a sound if there are new ones.
        /// Called regularly.
        void checkDue();
        [[nodiscard]] Pasted clipboard() override { return environment_.clipboard ? environment_.clipboard() : Pasted{}; }
        [[nodiscard]] std::shared_ptr<WebPicture> webPicture(const std::string& address) override { return environment_.settings.webPictures ? webPictures_.at(address) : nullptr; }
        void showPicture(const QImage& image, double width) override;
        [[nodiscard]] std::unique_ptr<ai::Job> startAi(const ai::Request& request, std::function<void(const std::string&)> progress, std::function<void(const ai::Result&)> done) override;
        void command(Command command, Id id = 0) override;
        void commandForAll(Command command, const std::vector<Id>& notes) override;

    private:
        /// A tab with its page and the notes that were shown in it.
        struct OpenPage
        {
            NotePage* page = nullptr; ///< a tab of one of the panes
            std::vector<std::string> history; ///< UUIDs: the number of a note that is gone may be given to another one
            std::size_t at = 0; ///< the place in the history
        };
        using OpenPagePtr = std::shared_ptr<OpenPage>;

        void build();
        [[nodiscard]] QMenuBar* buildMenu();
        [[nodiscard]] bool isKeyOfMenu(const QKeyEvent& event) const;
        /// Keys that no menu has, for the whole window. True for one of them.
        bool keyPressed(const QKeyEvent& event);
        [[nodiscard]] OpenPagePtr current() const;
        /// @name The sheets of trees
        /// Those of a tree are open in one tab at most, beside the notes.
        /// @{
        struct OpenBook
        {
            SheetPage* page = nullptr;
        };
        using OpenBookPtr = std::shared_ptr<OpenBook>;
        [[nodiscard]] OpenBookPtr bookOf(const QWidget* tab) const;
        [[nodiscard]] OpenBookPtr currentBook() const { return bookOf(tabs_->currentWidget()); }
        void openSheets(Id treeId);
        OpenBookPtr addBook(Id treeId, TabWidget* pane);
        void updateTab(OpenBook& open);
        [[nodiscard]] QMenu* buildSheetMenu();
        /// @}
        /// The menu of a tab, whatever it shows. A tab is known by its page.
        void showTabMenu(TabWidget* pane, QPoint place);
        void moveToOtherSide(QWidget* tab);
        /// These three change the tabs only, without showing anything anew.
        void addTab(QWidget* page, TabWidget* pane);
        void moveTab(QWidget* tab, TabWidget* to);
        void removeTab(QWidget* tab);
        void closeTab(QWidget* tab);
        [[nodiscard]] OpenPagePtr pageOf(const QWidget* tab) const;
        /// A new tab in @p pane, behind the one that is shown there.
        OpenPagePtr addPage(Id noteId, TabWidget* pane);
        /// @name The two sides of the window
        /// Tabs are at the left, and at the right too as soon as the user puts one there. What the user does means the
        /// active side, tabs_: the one that was clicked or written in last.
        /// @{
        [[nodiscard]] TabWidget* makePane();
        [[nodiscard]] TabWidget* paneOf(const QWidget* tab) const;
        [[nodiscard]] bool isDivided() const { return panes_[1]->count() > 0; }
        void activate(TabWidget* pane);
        /// Shows as many sides as have tabs; after tabs were added or taken away.
        void arrangeSides();
        void keepDivider();
        /// The pages that are in sight: that of the active side first.
        [[nodiscard]] std::vector<OpenPagePtr> visiblePages() const;
        /// Shows a page that is there, at whichever side it is.
        void showPage(const OpenPagePtr& open);
        /// Shows a note at the side that is not active. The tab moves there if the note has one.
        void openBeside(Id noteId);
        /// @}
        void rememberOpened(const std::string& uuid);
        void chooseRecent();
        void checkVault();
        bool showIn(OpenPage& open, Id noteId, bool remember);
        void go(int by);
        void closePage(QWidget* tab);
        void closeMissingPages();
        /// @p refresh: the page was made before, so what it shows may be old.
        void currentChanged(bool refresh = true);
        void updateTab(OpenPage& open);
        void updateTitle();
        void updateStatus();
        void saveSession();
        void create(Id reference, bool child);
        void showTasks();
        /// Makes the copy of the database that the settings ask for, if it is time.
        void backUpIfDue();
        /// Makes notes of what tree-md --capture has left for the Inbox.
        void takeIdeas();
        /// Writes the help as a tree of notes. If there is such a tree, only after the user has agreed that it is overwritten.
        void makeHelpTree();
        /// Whether a request writes over the title, the text or the properties of a note, or throws the note away.
        [[nodiscard]] bool replaces(const api::Request& request, Id noteId);
        void showApiConsole();
        /// Asks Claude about the notes; with @p proposal for changes of the note that is open.
        void showTalk();
        dialogs::TalkState talk_;
        dialogs::RequestDraft requestDraft_;
        /// Looks for a new version; tells the answer if the user has @p asked, else only a new version.
        void lookForUpdate(bool asked);

        void showUpdate(const update::Release& release);
        void showCalendar();
        /// Asks for the passwords that the text of the note needs, if any.
        bool makeReadable(Id id);
        void toggleEncrypted(const NoteInfo& note);
        /// Hides the texts of encrypted notes. False if one of them could not be saved before.
        bool lockNotes();
        void reloadEncrypted();
        void quickNote();
        /// Asks before a wanted note is made whose name is an alias of others, as links would mean all of them. Whether it takes
        /// the alias from them; nothing if the user gave up.
        [[nodiscard]] std::optional<bool> askForAlias(const WantedNote& wanted);
        /// Shows a note that has just been made and puts the caret into its text.
        void showCreated(Id noteId, std::optional<std::size_t> caret);
        /// Makes the letters of the source and the preview larger or smaller; 0 gives them their usual size.
        void zoom(int by);
        void runCommand(Command command, Id id);
        void askAboutName(Id noteId, const std::string& name);
        /// Offers to take the title of a note from others that have it as an alias.
        void askForTitle(const NoteInfo& note);
        /// For one note, or for several at once.
        void runForAll(Command command, const std::vector<Id>& notes);
        /// Takes the last change of the tree back, or does it again.
        void takeBack(bool isBack);
        void chooseVault();
        void cycleMode();

        /// @name GitHub
        /// Nothing is sent or fetched without the consent of the user. GitHub is asked in the background when the vault is opened, and
        /// again when the window is used after a while.
        /// @{
        [[nodiscard]] sync::Link syncLink() const;
        bool keepSyncAccount(const sync::Account& account);
        /// The words about it in the status line.
        void showSyncState();
        /// Asks in the background, and tells the user if there is something to be done.
        void lookAtGitHub();
        void takeFound(const sync::Found& found);
        void tellFound();
        /// Called every other second: notices the first change, and tells GitHub that there is one here.
        void watchForChanges();
        /// Asks behind a dialog, also for the password if it is another one. Nothing if that is not possible; the user knows it then.
        [[nodiscard]] std::optional<sync::Found> askGitHub();
        /// Makes a new version of this vault; see sync::Sending::send(). Whether that was done.
        bool sendVersion(int over, const std::optional<sync::Account>& next = {});
        /// Fetches the present version and has it put in the place of this vault.
        void fetchVersion(const sync::Found& found, bool isKept);
        /// Asks which of two vaults shall go on. True if it is this one, and it was sent.
        bool chooseSide(const sync::Found& found);
        enum class SyncWish
        {
            Send,
            Fetch,
            Either
        };
        void synchronize(SyncWish wish);
        void showConnection();
        void showVersions();
        void openFromGitHub();
        /// Offers to send what has changed. False if the user wants to stay.
        bool mayLeaveUnsent();
        /// @}
        void selectTab(int by);

    protected:
        /// For the keys and the mouse of the whole window: when the user was active, and on which side.
        bool eventFilter(QObject* watched, QEvent* event) override;

    private:
        std::unique_ptr<Vault> vault_;
        TreeChanges treeChanges_{vault_->store()};
        Environment environment_;
        WebPictures webPictures_{environment_.loadPicture};

        Splitter* split_ = nullptr;
        TabWidget* side_ = nullptr;
        std::array<TabWidget*, 2> panes_{}; ///< left and right; the right one is shown only while it has tabs
        TabWidget* tabs_ = nullptr;         ///< the active one of them
        Splitter* sides_ = nullptr;         ///< has both
        double divider_ = 0.5;
        QStackedWidget* center_ = nullptr;
        QLabel* noNote_ = nullptr;
        std::vector<std::string> recent_; ///< UUIDs of the notes that were shown, the last one first
        NoteTree* tree_ = nullptr;
        SearchPanel* search_ = nullptr;
        FavoritesPanel* favorites_ = nullptr;
        TagsPanel* tags_ = nullptr;
        WantedPanel* wanted_ = nullptr;
        TasksPanel* tasks_ = nullptr;
        Breadcrumbs* crumbs_ = nullptr;
        QMenuBar* menuBar_ = nullptr;
        QLabel *message_ = nullptr, *state_ = nullptr, *counts_ = nullptr;
        std::vector<OpenPagePtr> pages_;
        std::vector<OpenBookPtr> books_;
        std::weak_ptr<OpenPage> lastPage_; ///< that was shown, for a note that is opened while a sheet is
        NotePage::Mode mode_ = NotePage::Mode::Split; ///< of new pages: that of the page used last
        bool details_ = true;
        bool restoring_ = false;
        bool tablesWait_ = false; ///< for the next moment, to be made anew
        bool refreshing_ = false; ///< a refresh of all parts is waiting for the next moment
        bool isClosing_ = false;  ///< nothing is shown any more
        QPushButton *overdueBadge_ = nullptr, *todayBadge_ = nullptr;
        ReminderBar* reminders_ = nullptr;
        std::set<std::string> announced_; ///< the overdue tasks and the reminders that have been heard
        QTimer inboxTimer_;
        std::string inboxProblem_;        ///< the last one that was told
        std::int64_t nextBackup_ = 0;     ///< when to look again whether a copy is due
        std::unique_ptr<update::Check> updateCheck_;
        std::optional<update::Release> newRelease_;
        QPushButton* newVersion_ = nullptr; ///< in the status line, once there is one
        std::int64_t nextUpdateCheck_ = 0;
        QPushButton* syncButton_ = nullptr;      ///< in the status line, if the vault is connected with GitHub
        std::unique_ptr<http::Job> syncJob_;     ///< that is asking GitHub
        sync::Found found_;                      ///< the last answer
        std::optional<sync::State> syncState_;   ///< nothing: GitHub was not asked yet
        std::string syncProblem_;                ///< why it could not be asked
        bool isSyncWaiting_ = false;             ///< there is something to be told to the user
        bool hasUnsent_ = false;                 ///< the vault was changed since the version that it comes from
        bool isWorkTold_ = false;                ///< and GitHub knows it
        int seenChanges_ = -1;                   ///< of the database, when it was looked for changes
        std::int64_t lastSyncLook_ = 0, nextWorkTold_ = 0;
        std::int64_t lastInput_ = 0; ///< when the user has typed or clicked last
        bool backupFailureTold_ = false;
        bool starting_ = true;
        std::string day_;                 ///< when the tasks were shown
        QTimer dueTimer_, messageTimer_;
    };
}
