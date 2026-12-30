#include "ui/MainWindow.hpp"

#include <algorithm>

#include <QApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QMenuBar>
#include <QStackedWidget>
#include <QTabBar>

#include "core/Backup.hpp"
#include "core/Connections.hpp"
#include "core/Help.hpp"
#include "core/Inbox.hpp"
#include "core/MarkdownExport.hpp"
#include "core/Platform.hpp"
#include "core/Templates.hpp"
#include "core/WebExport.hpp"
#include "ui/Clipboard.hpp"
#include "ui/Dialogs.hpp"
#include "ui/PictureViewer.hpp"
#include "ui/VaultChooser.hpp"

namespace treemd::ui
{
    namespace
    {

        std::string shortened(const std::string& text, int characters)
        {
            std::size_t at = 0;
            for (int count = 0; at < text.size(); at += static_cast<std::size_t>(utf8Length(text, at)))
                if (count++ == characters)
                    return text.substr(0, at) + "…";
            return text;
        }

        int toInt(const std::string& text, int fallback)
        {
            try
            {
                return std::stoi(text);
            }
            catch (const std::exception&)
            {
                return fallback;
            }
        }

        double toDouble(const std::string& text, double fallback)
        {
            try
            {
                return std::stod(text);
            }
            catch (const std::exception&)
            {
                return fallback;
            }
        }

        QAction* item(const std::string& text, const char* keys, std::function<void()> action)
        {
            auto* made = new QAction(qs(text));
            if (*keys != 0)
                made->setShortcut(QKeySequence(keys));
            QObject::connect(made, &QAction::triggered, made, [action = std::move(action)] { action(); });
            return made;
        }
        QAction* line()
        {
            auto* made = new QAction;
            made->setSeparator(true);
            return made;
        }
        /// nullptr among the items is left out: what is not offered here.
        QMenu* menu(const char* name, const std::vector<QAction*>& items)
        {
            auto* made = new QMenu(name);
            for (QAction* each : items)
                if (each != nullptr)
                {
                    if (each->menu() != nullptr)
                        each->menu()->setParent(made, each->menu()->windowFlags());
                    else
                        each->setParent(made);
                    made->addAction(each);
                }
            return made;
        }

        NotePage::Mode modeOf(int number) { return number == 0 ? NotePage::Mode::Edit : number == 2 ? NotePage::Mode::Preview : NotePage::Mode::Split; }

        /// Whether a field with a text has the keys. It would take some of those of the menu for itself.
        bool isTextField(const QObject* widget)
        {
            for (const char* name : {"QLineEdit", "QPlainTextEdit", "QTextEdit"})
                if (widget->inherits(name))
                    return true;
            return false;
        }

        /// The margins of the layouts are given for the size of the interface at the time when they are made.
        void resizeMargins(QWidget* root, double before)
        {
            for (QLayout* layout : root->findChildren<QLayout*>())
            {
                // Kept as they are at 100 %, so that nothing is lost by rounding when the size is changed again and again.
                if (!layout->property("margins").isValid())
                    layout->setProperty("margins", QVariant::fromValue(QMarginsF(layout->contentsMargins()) / before));
                layout->setContentsMargins((layout->property("margins").value<QMarginsF>() * scaleFactor()).toMargins());
            }
        }
    }

    MainWindow::MainWindow(std::unique_ptr<Vault> vault, Environment environment) : vault_(std::move(vault)), environment_(std::move(environment))
    {
        vault_->store().setHistoryRules(environment_.settings.historyMinutes, environment_.settings.historyCount);
        environment_.spelling->use(environment_.settings.spelling);
        build();
        lastInput_ = nowMillis();
        qApp->installEventFilter(this);
    }

    MainWindow::~MainWindow()
    {
        isClosing_ = true;
        restoring_ = true;
        qApp->removeEventFilter(this);
        for (const auto& open : pages_)
            open->page->close();
        messageTimer_.stop();
        dueTimer_.stop();
        inboxTimer_.stop();
        // The parts go before the vault does, which they use.
        qDeleteAll(findChildren<QWidget*>(Qt::FindDirectChildrenOnly));
    }

    void MainWindow::build()
    {
        tree_ = new NoteTree(*this);
        search_ = new SearchPanel(*this);
        favorites_ = new FavoritesPanel(*this);
        tags_ = new TagsPanel(*this);
        tasks_ = new TasksPanel(*this, [this] { return tree_->treeId(); });
        wanted_ = new WantedPanel(*this, [this] { return tree_->treeId(); });
        tree_->setOnTreeShown([this] { wanted_->refresh(); });
        side_ = new TabWidget;
        setClass(side_, "side-tabs");
        side_->setMinimumWidth(180);
        for (const auto& [panel, name] : std::initializer_list<std::pair<QWidget*, const char*>>{{tree_, "Notes"}, {search_, "Search"}, {favorites_, "★"}, {tags_, "Tags"}, {tasks_, "Tasks"}, {wanted_, "Wanted"}})
            side_->addTab(panel, name);

        panes_ = {makePane(), makePane()};
        tabs_ = panes_[0];
        sides_ = new Splitter;
        sides_->addWidget(panes_[0]);
        sides_->addWidget(panes_[1]);
        panes_[1]->hide();
        noNote_ = styledLabel("No note is open. Choose one at the left, or press Ctrl+P.", "dim");
        noNote_->setAlignment(Qt::AlignCenter);
        center_ = new QStackedWidget;
        center_->addWidget(sides_);
        center_->addWidget(noNote_);

        crumbs_ = new Breadcrumbs(*this, [this] { go(-1); }, [this] { go(1); }, [this](Id treeId) {
            tree_->showTree(treeId);
            side_->setCurrentWidget(tree_);
        });

        split_ = new Splitter;
        split_->addWidget(side_);
        split_->addWidget(center_);
        split_->setStretchFactor(0, 0); // the notes get what the window grows by
        split_->setStretchFactor(1, 1);
        split_->setDivider(0.22);

        message_ = styledLabel("", "dim");
        state_ = styledLabel("", "dim");
        counts_ = styledLabel("", "dim");
        newVersion_ = button({}, [this] {
            later([this] {
                if (newRelease_)
                    showUpdate(*newRelease_);
            });
        });
        setClass(newVersion_, "link-button");
        newVersion_->hide();
        auto* status = row(14, {message_, newVersion_, state_, counts_});
        static_cast<QBoxLayout*>(status->layout())->setStretchFactor(message_, 1);
        status->layout()->setContentsMargins(px(10), px(4), px(10), px(3));
        setClass(status, "status-bar");
        messageTimer_.setSingleShot(true);
        messageTimer_.setInterval(6000);
        QObject::connect(&messageTimer_, &QTimer::timeout, this, [this] { message_->clear(); });

        const auto badge = [this](const char* name) {
            auto* made = toolButton("", "Show the tasks (F9)", [this] { showTasks(); });
            setClass(made, name);
            return made;
        };
        overdueBadge_ = badge("overdue-badge");
        todayBadge_ = badge("today-badge");
        auto* path = row(6, {crumbs_, todayBadge_, overdueBadge_});
        static_cast<QBoxLayout*>(path->layout())->setStretchFactor(crumbs_, 1);
        path->layout()->setContentsMargins(0, 0, px(8), 0);
        setClass(path, "path-line");
        reminders_ = new ReminderBar(*this);

        menuBar_ = buildMenu();
        auto* all = new QVBoxLayout(this);
        all->setContentsMargins(0, 0, 0, 0);
        all->setSpacing(0);
        for (QWidget* part : {static_cast<QWidget*>(menuBar_), static_cast<QWidget*>(path), static_cast<QWidget*>(reminders_)})
            all->addWidget(part);
        all->addWidget(split_, 1);
        all->addWidget(status);

        tree_->reload();
        favorites_->refresh();
        tags_->refresh();
        checkDue();
        lookForUpdateIfDue();
        QObject::connect(&dueTimer_, &QTimer::timeout, this, [this] {
            checkDue();
            lookForUpdateIfDue();
            backUpIfDue();
            if (dialogs::isOpen())
                lastInput_ = nowMillis(); // the user is busy there
            else if (environment_.settings.lockMinutes > 0 && nowMillis() - lastInput_ > environment_.settings.lockMinutes * 60'000LL && vault_->store().isUnlocked() && lockNotes())
                showStatus("The encrypted notes are locked again.");
        });
        dueTimer_.start(20'000);
        QObject::connect(&inboxTimer_, &QTimer::timeout, this, [this] { takeIdeas(); });
        inboxTimer_.start(2000);
    }

    void MainWindow::takeIdeas()
    {
        if (dialogs::isOpen())
            return; // what a dialog shows stays as it is
        try
        {
            const auto [made, problem] = takeInbox(*vault_, tree_->treeId());
            if (!made.empty())
                notesChanged();
            // It is looked for every two seconds, but the same is not said again and again.
            const bool isNew = problem != std::exchange(inboxProblem_, problem) && !problem.empty();
            if (isNew)
                showStatus(problem);
            else if (!made.empty())
                showStatus(made.size() == 1 ? "'" + vault_->store().info(made.front())->title + "' is in the Inbox." : std::to_string(made.size()) + " notes came into the Inbox.");
        }
        catch (const std::exception& error)
        {
            showStatus(error.what());
        }
    }

    void MainWindow::makeHelpTree()
    {
        if (!finishPages())
            return;
        Store& store = vault_->store();
        if (const auto there = helpTree(store))
        {
            const auto notes = store.treeNotes(there->id).size();
            if (!dialogs::confirm(*this, "There is a tree '" + there->name + "' already. Overwrite it?",
                                  "Its " + std::to_string(notes) + (notes == 1 ? " note" : " notes") +
                                      " with all attachments, and its notes in the trash, are removed for good, also what you have added or changed there. Sheets of the tree stay. Then the help is written anew. This cannot be undone.\n\nCancel leaves everything as it is.",
                                  "Overwrite the tree"))
                return;
        }
        try
        {
            const Id first = writeHelp(*vault_);
            closeMissingPages();
            tree_->showTree(store.info(first)->treeId);
            tree_->reload();
            side_->setCurrentWidget(tree_);
            openNote(first, false);
            notesChanged();
            tasksChanged();
            showStatus("The help is in the tree 'Tree MD', with " + std::to_string(helpPages().size()) + " notes.");
        }
        catch (const std::exception& error)
        {
            dialogs::showError(*this, "The help was not written, and nothing was changed.", error.what());
        }
    }

    void MainWindow::showApiConsole()
    {
        if (!finishPages())
            return;
        const auto open = current();
        dialogs::showApiConsole(*this, open ? open->page->noteId() : 0, tree_->treeId(), requestDraft_, [this](const api::Request& each) { return request(each, api::Access::Write); });
    }

    void MainWindow::showTalk()
    {
        if (!environment_.settings.hasClaude())
            dialogs::showSettings(*this, "Claude");
        if (!environment_.settings.hasClaude() || !finishPages())
            return;
        const auto open = current();
        const auto link = dialogs::showTalk(*this, talk_, open ? open->page->noteId() : 0, tree_->treeId(), [this](const api::Request& each) { return request(each, api::Access::Read); },
                                            [this](const api::Request& each) { return request(each, api::Access::Write); });
        if (link)
            followLink(0, link->target, link->newTab);
    }

    bool MainWindow::replaces(const api::Request& request, Id noteId)
    {
        std::vector<std::string> path = split(request.path, '/');
        std::erase(path, "");
        if (path.size() < 2 || path[0] != "notes")
            return false;
        const auto changed = vault_->store().infoByUuid(foldCase(path[1]));
        if (!changed)
            return false;
        if (request.method == "DELETE" && path.size() == 2) // all below it goes, too
            return std::ranges::any_of(vault_->store().path(noteId), [&](const auto& each) { return each.id == changed->id; });
        return changed->id == noteId && ((request.method == "PATCH" && path.size() == 2) || path.back() == "restore");
    }

    api::Response MainWindow::request(const api::Request& request, api::Access access)
    {
        // What is being typed counts as written before the request, and is not written over by one that cannot know it. Half a title
        // is not stored, as links would follow it: the request has to wait until it is whole.
        const bool changes = access == api::Access::Write && api::isChange(request);
        const auto parts = api::partsOf(request);
        for (const auto& open : std::vector(pages_))
        {
            const bool isTyped = open->page->isModified();
            if (!open->page->save())
                return api::failure(503, "busy", "The text of '" + open->page->title() + "' could not be saved.");
            for (const auto& part : parts)
            {
                if (!changes || !replaces(part, open->page->noteId()))
                    continue;
                if (open->page->isTypingDetails())
                    return api::failure(503, "busy", "The title or a property of '" + open->page->title() + "' is being written. Try again later.");
                const bool saysWhatWasSeen = !trim(part.ifMatch).empty() && trim(part.ifMatch) != "*";
                if (isTyped && !saysWhatWasSeen && part.method != "DELETE") // what is thrown away can be taken back as it is
                    return api::failure(412, "changed_meanwhile", "'" + open->page->title() + "' was being written just now. Read it again.");
            }
        }
        auto response = api::answer(*vault_, request, access);
        if (response.changed)
        {
            // At once: the next key that is pressed must not bring the text of before back.
            closeMissingPages();
            for (const auto& open : visiblePages()) // the others when they are shown
                open->page->refresh();
            wanted_->refresh();
            notesChanged();
            tasksChanged();
            showStatus("Changed by a request.");
        }
        return response;
    }

    void MainWindow::quickNote()
    {
        const auto text = dialogs::capture(*this);
        if (!text)
            return;
        const Id id = addToInbox(*vault_, tree_->treeId(), *text);
        notesChanged();
        showStatus("'" + vault_->store().info(id)->title + "' is in the Inbox.");
        nameGiven(id, vault_->store().info(id)->title);
    }

    void MainWindow::lookForUpdateIfDue()
    {
        const std::int64_t now = nowMillis();
        if (!environment_.settings.updates || now < nextUpdateCheck_ || environment_.settings.updatesChecked == static_cast<int>(now / 86'400'000))
            return;
        nextUpdateCheck_ = now + 60 * 60'000; // if there is no connection now
        lookForUpdate(false);
    }

    void MainWindow::lookForUpdate(bool asked)
    {
        if (asked)
            showStatus("Looking for a new version…");
        const auto answered = [this, asked](const update::Answer& answer) {
            if (answer.release)
            {
                environment_.settings.updatesChecked = static_cast<int>(nowMillis() / 86'400'000);
                (void)environment_.saveSettings(environment_.settings); // if it fails, it is only asked again sooner
            }
            const bool isNew = answer.release && update::isNewer(answer.release->version, appVersion());
            if (isNew)
            {
                newRelease_ = answer.release;
                newVersion_->setText(qs("Version " + newRelease_->version + " is there"));
                newVersion_->setVisible(true);
            }
            if (!asked)
                return;
            showStatus("");
            if (isNew)
                showUpdate(*newRelease_);
            else if (answer.release)
                dialogs::inform(*this, "This is the newest version.", std::string(APP_NAME) + " " + appVersion());
            else
                dialogs::inform(*this, "It is not known whether there is a new version.", answer.error);
        };
        if (environment_.checkForUpdate)
            updateCheck_ = environment_.checkForUpdate(answered);
        else
            updateCheck_ = update::start(update::LATEST, [](std::function<void()> action) { post(std::move(action)); }, answered);
    }

    void MainWindow::showUpdate(const update::Release& release)
    {
        std::string notes = trim(release.notes);
        if (notes.size() > 900)
        {
            notes.resize(notes.rfind('\n', 900) == std::string::npos ? 0 : notes.rfind('\n', 900));
            notes += "\n…";
        }
        if (dialogs::confirm(*this, "Tree MD " + release.version + " is there. This one is " + appVersion() + ".", notes.empty() ? "The page of the release has the packages." : notes, "Open its page"))
            openExternally(release.page);
    }

    void MainWindow::reloadEncrypted()
    {
        for (const auto& each : std::vector(pages_))
            if (const auto note = vault_->store().info(each->page->noteId()); note && (note->isEncrypted || each->page->isEncrypted()))
                each->page->reload();
        updateStatus();
    }

    bool MainWindow::lockNotes()
    {
        if (!vault_->store().isUnlocked())
            return true;
        if (!finishPages())
            return false;
        vault_->store().lock();
        reloadEncrypted();
        return true;
    }

    bool MainWindow::makeReadable(Id id)
    {
        Store& store = vault_->store();
        const auto isLeftBehind = [&store, id] {
            const auto note = store.info(id);
            return note && note->isLeftBehind;
        };
        const bool before = isLeftBehind();
        if (!dialogs::unlockNotes(*this))
            return false;
        reloadEncrypted();
        if (!isLeftBehind())
            return true;
        // Who has just said that the password is forgotten is not asked for it.
        if (!before || !dialogs::recoverNotes(*this))
            return false;
        reloadEncrypted();
        return true;
    }

    void MainWindow::toggleEncrypted(const NoteInfo& note)
    {
        if (!finishPages())
            return;
        Store& store = vault_->store();
        if (note.isProtected)
            throw ModelError("The note is protected. Take the protection away first.");
        const bool encrypt = !note.isEncrypted;
        std::vector<Id> ids{note.id};
        if (const int count = store.descendantCount(note.id); count > 0)
        {
            const auto answer = dialogs::askWithDescendants(*this, encrypt ? "Encrypt '" + note.title + "'?" : "Store '" + note.title + "' readable again?",
                                                            encrypt ? "Should the notes below it be encrypted too? Protected ones are left out." : "Should the notes below it be readable again too? Protected ones are left out.", count);
            if (!answer)
                return;
            if (*answer)
                for (const Id id : store.withDescendants(note.id))
                    if (const auto below = store.info(id); id != note.id && below && !below->isProtected && !below->deleted)
                        ids.push_back(id);
        }
        else if (!encrypt && !dialogs::confirm(*this, "Store '" + note.title + "' readable again?", "Its text and its earlier states will not be encrypted any more.", "Store readable"))
            return;
        if (encrypt ? !dialogs::unlockNotes(*this) : !makeReadable(note.id))
            return;
        if (!encrypt) // notes below it that have another password stay as they are
            std::erase_if(ids, [&store](Id id) { return store.info(id)->isLeftBehind; });
        if (encrypt)
            store.encrypt(ids);
        else
            store.decrypt(ids);
        for (const auto& each : std::vector(pages_))
            if (std::ranges::find(ids, each->page->noteId()) != ids.end())
                each->page->reload();
        showStatus(encrypt ? "Encrypted. Copies of the database that were made before still have the text." : "Readable again.");
        notesChanged();
    }

    void MainWindow::showCalendar()
    {
        const auto choice = dialogs::showCalendar(*this);
        if (!choice || !finishPages())
            return;
        if (choice->note)
            openNote(*choice->note, false);
        else
        {
            const auto day = dailyNote(*vault_, tree_->treeId(), Moment::ofDay(choice->day));
            showCreated(day.id, day.caret);
            if (!day.existed)
                nameGiven(day.id, vault_->store().info(day.id)->title);
        }
    }

    void MainWindow::backUpIfDue()
    {
        const std::int64_t now = nowMillis();
        if (now < nextBackup_)
            return;
        nextBackup_ = now + 60'000;
        const Settings& settings = environment_.settings;
        try
        {
            (void)automaticBackup(*vault_, {settings.backupDays, settings.backupKeep, settings.backupFolder}, now);
        }
        catch (const std::exception& failure)
        {
            nextBackup_ = now + 60 * 60'000; // a disk that is not there, perhaps
            const std::string text = std::string("The automatic copy of the database could not be made: ") + failure.what();
            showStatus(text);
            // Once it is said so that it cannot be missed, but not into a dialog that is open.
            if (!std::exchange(backupFailureTold_, true))
                later([this, text] {
                    if (!dialogs::isOpen())
                        dialogs::showError(*this, "There is no new backup.", text + "\n\nIt is tried again every hour. The folder is in File, Settings, Backups.");
                });
        }
    }

    void MainWindow::showTasks()
    {
        tasks_->showAll();
        side_->setCurrentWidget(tasks_);
    }

    void MainWindow::tasksChanged()
    {
        // In the next frame: the caller may be a part that is made anew.
        later([this] {
            day_.clear();
            checkDue();
            for (const auto& open : visiblePages())
                open->page->rebuildDetails();
        });
    }

    void MainWindow::checkDue()
    {
        Tasks tasks(vault_->store());
        const std::string day = today();
        const auto overdue = tasks.overdue(day);
        const auto due = tasks.due(nowMillis());
        reminders_->show(due);

        const auto count = [](QPushButton* badge, std::size_t number, const std::string& text) {
            badge->setText(qs(text));
            badge->setVisible(number > 0);
        };
        const auto open = tasks.all(false);
        const auto now = static_cast<std::size_t>(std::ranges::count_if(open, [&](const Task& task) { return task.deadline == day; }));
        count(overdueBadge_, overdue.size(), std::to_string(overdue.size()) + (overdue.size() == 1 ? " task overdue" : " tasks overdue"));
        count(todayBadge_, now, std::to_string(now) + " due today");
        side_->setTitle(side_->indexOf(tasks_), overdue.empty() ? "Tasks" : "Tasks (" + std::to_string(overdue.size()) + ")");
        if (day_ != day) // also when midnight has passed
        {
            day_ = day;
            tasks_->refresh();
        }

        // Each is heard once: a task again after its next deadline, a reminder again when it was put off.
        std::set<std::string> present;
        std::vector<std::string> news;
        const auto see = [&](const std::string& key, const std::string& text) {
            present.insert(key);
            if (!announced_.contains(key))
                news.push_back(text);
        };
        for (const auto& reminder : due)
            see("reminder " + std::to_string(reminder.id) + " " + std::to_string(reminder.dueAt), "Reminder: " + (reminder.text.empty() ? reminder.noteTitle : reminder.text));
        for (const auto& task : overdue)
            see("task " + std::to_string(task.id) + " " + task.deadline, "Overdue: " + task.title);
        announced_ = std::move(present);
        const bool starting = std::exchange(starting_, false); // the user is about to look at the window
        if (news.empty())
            return;
        if (environment_.settings.sound && environment_.playSound)
            environment_.playSound();
        if (environment_.settings.notifications && environment_.notify && !starting && !isActiveWindow())
            environment_.notify(news.size() == 1 ? std::string(APP_NAME) : std::string(APP_NAME) + ": " + std::to_string(news.size()) + " things to look at", join(news, "\n"));
    }

    QMenuBar* MainWindow::buildMenu()
    {
        const auto run = [this](Command which) { return [this, which] { command(which); }; };
        auto file = menu("&File", {item("New note", "Ctrl+N", run(Command::NewSibling)), item("New note below", "Ctrl+Shift+N", run(Command::NewChild)), item("Note of today", "Ctrl+Shift+D", run(Command::DailyNote)),
                                   item("Quick note for the Inbox…", "Ctrl+Shift+A", [this] { later([this] { quickNote(); }); }), item("New note from a template…", "Ctrl+Shift+U", run(Command::FromTemplate)), item("New tree…", "", run(Command::NewTree)),
                                   line(), item("Save", "Ctrl+S",
                                                     [this] {
                                                         if (saveAll())
                                                             showStatus("Saved.");
                                                     }),
                                   item("Close tab", "Ctrl+W",
                                        [this] {
                                            if (QWidget* const tab = tabs_->currentWidget())
                                                closeTab(tab);
                                        }),
                                   line(), item("Back up the database", "", [this] { backUp(); }), item("Back up the whole vault…", "", [this] { later([this] { backUpFully(); }); }),
                                   item("Restore a full backup…", "", [this] { later([this] { restoreBackup(); }); }), item("Open another vault…", "", [this] { chooseVault(); }), item("Show the folder of the vault", "", [this] { openExternally(vault_->directory().string()); }),
                                   item("Trash…", "",
                                        [this] {
                                            if (dialogs::showTrash(*this))
                                                notesChanged();
                                        }),
                                   item("Settings…", "Ctrl+,", [this] { dialogs::showSettings(*this); }),
                                   item("Internal API…", "", [this] { later([this] { showApiConsole(); }); }),
                                   line(), item("Quit", "Ctrl+Q",
                                                     [this] {
                                                         if (mayClose())
                                                             QCoreApplication::exit();
                                                     })});
        // It says what it does to the note that it is for; see command().
        auto protect = item("Protect", "Ctrl+Shift+P", run(Command::ToggleProtected));
        auto noteMenu = menu("&Note", {item("Open by title…", "Ctrl+P",
                                            [this] {
                                                if (const auto id = chooseNote("Open a note"))
                                                    openNote(*id, false);
                                            }),
                                       item("Recently opened…", "Ctrl+J", [this] { later([this] { chooseRecent(); }); }),
                                       item("Wanted notes", "", [this] {
                                           side_->setCurrentWidget(wanted_);
                                           later([this] { wanted_->focusField(); });
                                       }),
                                       item("Sources…", "Shift+F9", run(Command::Sources)),
                                       line(), item("Rename", "F2", run(Command::Rename)), item("Duplicate…", "Shift+F2", run(Command::Duplicate)), item("Icon and colour…", "", run(Command::Appearance)), item("Favourite", "Ctrl+D", run(Command::ToggleFavorite)), item("Copy link", "Ctrl+Shift+L", run(Command::CopyLink)),
                                       item("Export as web pages…", "Ctrl+Shift+E", run(Command::ExportWeb)), item("Export as markdown files…", "Ctrl+Shift+K", run(Command::ExportMarkdown)), item("History…", "Ctrl+Shift+H", run(Command::History)), protect,
                                       menu("Encryption", {item("Encrypted", "Ctrl+Shift+X", run(Command::ToggleEncrypted)), item("Unlock the encrypted notes…", "", run(Command::Unlock)),
                                                           item("Lock them now", "", run(Command::Lock)), item("Change the password…", "", [this] { later([this] { dialogs::changePassword(*this); }); }),
                                                           item("Password forgotten…", "", [this] { later([this] {
                                                                    if (finishPages() && dialogs::replacePassword(*this))
                                                                        reloadEncrypted();
                                                                }); })})->menuAction(),
                                       line(), item("Move up", "", run(Command::MoveUp)), item("Move down", "", run(Command::MoveDown)), item("Move one level up", "", run(Command::Outdent)),
                                       item("Move below the note before", "", run(Command::Indent)), item("Move to…", "F7", run(Command::MoveTo)), line(), item("Delete", "", run(Command::Trash))});
        QObject::connect(noteMenu, &QMenu::aboutToShow, this, [this, protect] {
            const auto open = current();
            const auto note = vault_->store().info(open ? open->page->noteId() : tree_->selected().value_or(0));
            protect->setText(note && note->isProtected ? "Unprotect" : "Protect");
        });
        auto tasks = menu("&Tasks", {item("New task…", "Ctrl+F9", run(Command::NewTask)), item("New task for this note…", "", run(Command::NewNoteTask)),
                                     item("Remind me of this note…", "Ctrl+Shift+Y", run(Command::NewReminder)), line(), item("Show the tasks and reminders", "F9", [this] { showTasks(); }),
                                     item("Calendar…", "Ctrl+Shift+C", [this] { later([this] { showCalendar(); }); })});
        auto search = menu("&Search", {item("Go to a heading…", "Ctrl+Shift+O",
                                            [this] {
                                                if (const auto open = current())
                                                    open->page->chooseHeading();
                                            }),
                                       item("Find in the note or sheet", "Ctrl+F",
                                            [this] {
                                                if (const auto open = current())
                                                    open->page->showFind();
                                                else if (const auto book = currentBook())
                                                    book->page->showFind();
                                            }),
                                       item("Search all notes", "Ctrl+Shift+F",
                                            [this] {
                                                side_->setCurrentWidget(search_);
                                                later([this] { search_->focusField(); });
                                            }),
                                       item("Search with conditions…", "Shift+F3",
                                            [this] {
                                                side_->setCurrentWidget(search_);
                                                later([this] { search_->compose(); });
                                            }),
                                       item("Next spelling mistake", "Shift+F7",
                                            [this] {
                                                if (const auto open = current())
                                                    open->page->nextMistake();
                                            }),
                                       line(), item("Graph of notes…", "Ctrl+Shift+W",
                                                         [this] {
                                                             later([this] {
                                                                 const auto open = current();
                                                                 if (!finishPages())
                                                                     return;
                                                                 // Beside a sheet the note that is selected in the tree is meant.
                                                                 if (const auto chosen = dialogs::showGraph(*this, open ? open->page->noteId() : tree_->selected().value_or(0), tree_->treeId()))
                                                                     openNote(*chosen, false);
                                                             });
                                                         }),
                                       item("Replace in many notes…", "Ctrl+R",
                                                         [this] {
                                                             if (!finishPages() || !dialogs::replaceInNotes(*this, tree_->treeId()))
                                                                 return;
                                                             for (const auto& each : pages_)
                                                                 each->page->refresh();
                                                             notesChanged();
                                                         }),
                                       item("Check links and attachments…", "", [this] {
                                           if (!finishPages())
                                               return;
                                           if (const auto id = dialogs::showLinkCheck(*this))
                                               openNote(*id, false);
                                           notesChanged(); // attachments may have been removed
                                       }),
                                       item("Check the vault…", "", [this] { later([this] { checkVault(); }); })});
        using Format = NotePage::Format;
        const auto format = [this](const std::string& text, const char* keys, Format which) {
            return item(text, keys, [this, which] {
                if (const auto open = current())
                    open->page->format(which);
            });
        };
        auto headings = menu("Heading", {format("Next level", "Ctrl+H", Format::NextHeading), line(), format("Heading 1", "Ctrl+1", Format::Heading1), format("Heading 2", "Ctrl+2", Format::Heading2),
                                         format("Heading 3", "Ctrl+3", Format::Heading3), format("Heading 4", "Ctrl+4", Format::Heading4), format("Heading 5", "Ctrl+5", Format::Heading5),
                                         format("Heading 6", "Ctrl+6", Format::Heading6), format("No heading", "Ctrl+0", Format::NoHeading)});
        using edit::TableAction;
        const auto table = [this](const std::string& text, const char* keys, TableAction action) {
            return item(text, keys, [this, action] {
                if (const auto open = current())
                    open->page->editTable(action);
            });
        };
        auto tables = menu("Table", {format("New table", "Ctrl+Shift+T", Format::Table), format("From the clipboard", "", Format::TableFromClipboard), format("From a CSV file…", "", Format::TableFromFile),
                                     format("Table of notes", "", Format::TableOfNotes),
                                     table("Put the columns below each other", "", TableAction::Align), line(),
                                     table("Row above", "", TableAction::RowAbove), table("Row below", "Ctrl+Return", TableAction::RowBelow), table("Move the row up", "", TableAction::MoveRowUp),
                                     table("Move the row down", "", TableAction::MoveRowDown), table("Delete the row", "", TableAction::DeleteRow), line(),
                                     table("Column to the left", "", TableAction::ColumnLeft), table("Column to the right", "", TableAction::ColumnRight), table("Move the column left", "", TableAction::MoveColumnLeft),
                                     table("Move the column right", "", TableAction::MoveColumnRight), table("Delete the column", "", TableAction::DeleteColumn), line(),
                                     table("Align left", "", TableAction::AlignLeft), table("Centre", "", TableAction::AlignCenter), table("Align right", "", TableAction::AlignRight)});
        auto formats = menu("F&ormat", {format("Bold", "Ctrl+B", Format::Bold), format("Italic", "Ctrl+I", Format::Italic), format("Strikethrough", "Ctrl+Shift+S", Format::Strikethrough),
                                        format("Code", "Ctrl+M", Format::Code), headings->menuAction(), line(), format("Bullet list", "Ctrl+U", Format::BulletList),
                                        format("Numbered list", "Ctrl+O", Format::NumberedList), format("Task list", "Ctrl+T", Format::TaskList), format("Quotation", "Ctrl+Shift+Q", Format::Quote), line(),
                                        format("Link to an address", "Ctrl+K", Format::Link), format("Link to a note…", "Ctrl+L", Format::NoteLink), format("Attachment…", "Ctrl+Shift+I", Format::Attachment),
                                        line(), format("Code block", "Ctrl+Shift+M", Format::CodeBlock),
                                        item("Run the code block", "F5",
                                             [this] {
                                                 if (const auto open = current())
                                                     open->page->runBlock();
                                             }), tables->menuAction(), format("Horizontal line", "Ctrl+Shift+R", Format::Rule)});
        const auto claude = [this](const std::string& text, const char* keys, std::function<void(NotePage&)> action) {
            return item(text, keys, [this, action = std::move(action)] {
                if (const auto open = current())
                    action(*open->page);
            });
        };
        auto intelligence = menu("&AI", {item("Ask Claude about your notes…", "F12", [this] { later([this] { showTalk(); }); }), line(),
                                         claude("Write a new text here…", "Ctrl+G", [](NotePage& page) { page.writeWithClaude(); }), line(),
                                         claude("Correct the selected text", "Ctrl+Shift+G", [](NotePage& page) { page.askClaude(false); }),
                                         claude("Own instruction for the selected text…", "Ctrl+Shift+J", [](NotePage& page) { page.askClaude(true); }), line(),
                                         item("Settings of Claude…", "", [this] { dialogs::showSettings(*this, "Claude"); })});
        std::vector<QAction*> sizes;
        for (const int percent : {80, 90, 100, 110, 125, 150, 175, 200, 250})
            sizes.push_back(item(std::to_string(percent) + " %", "", [this, percent] {
                Settings settings = environment_.settings;
                settings.scale = percent;
                setSettings(settings);
            }));
        auto view = menu("&View", {item("Source, split, preview", "Ctrl+E", [this] { cycleMode(); }), item("Show the note at the other side", "Ctrl+Shift+B", run(Command::OpenBeside)),
                                   item("Tree or text", "F6",
                                        [this] {
                                            const auto open = current();
                                            if (!tree_->hasTreeFocus() || !open)
                                            {
                                                side_->setCurrentWidget(tree_);
                                                tree_->focusTree();
                                            }
                                            else
                                                open->page->focusEditor();
                                        }),
                                   item("Details of the note", "F4",
                                        [this] {
                                            if (const auto open = current())
                                            {
                                                const bool shown = !open->page->isDetailsShown();
                                                open->page->setDetailsShown(shown);
                                                if (!isDivided())
                                                    details_ = shown;
                                            }
                                        }),
                                   line(), item("Larger letters", "Ctrl++", [this] { zoom(1); }), item("Smaller letters", "Ctrl+-", [this] { zoom(-1); }),
                                   item("Letters of the usual size", "", [this] { zoom(0); }), line(),
                                   menu("Size of the whole interface", sizes)->menuAction(), item("Light or dark", "F8",
                                        [this] {
                                            Settings settings = environment_.settings;
                                            settings.dark = !settings.dark;
                                            setSettings(settings);
                                        }),
                                   item("Full screen", "F11", [this] { window()->setWindowState(window()->windowState() ^ Qt::WindowFullScreen); })});
        auto help = menu("&Help", {item("Keys", "F1", [this] { dialogs::showHelp(*this); }),
                                   item("Make the help tree 'Tree MD'…", "", [this] { later([this] { makeHelpTree(); }); }),
                                   item("Look for a new version…", "", [this] { later([this] { lookForUpdate(true); }); }),
                                   item("About Tree MD", "", [this] {
                                       dialogs::inform(*this, std::string(APP_NAME) + " " + appVersion(), "Markdown notes in trees.\n\nThis vault: " + vault_->directory().string());
                                   })});
        auto* bar = new QMenuBar;
        for (QMenu* each : std::initializer_list<QMenu*>{file, noteMenu, formats, buildSheetMenu(), intelligence, tasks, search, view, help})
        {
            each->setParent(bar, each->windowFlags());
            bar->addMenu(each);
        }
        return bar;
    }


    bool MainWindow::eventFilter(QObject* watched, QEvent* event)
    {
        auto* const widget = qobject_cast<QWidget*>(watched);
        if (widget == nullptr || isClosing_ || (widget != window() && !isAncestorOf(widget)) || widget->window() != window())
            return false;
        switch (event->type())
        {
        case QEvent::MouseButtonPress:
        case QEvent::Wheel: lastInput_ = nowMillis(); break;
        case QEvent::ShortcutOverride:
            // A field for text takes some of the keys of the menu for itself, such as Ctrl+K, unless it is not asked. The cells of a
            // sheet know which of them they need.
            if (const auto book = currentBook(); isTextField(widget) && !(book && book->page->isAncestorOf(widget)) && isKeyOfMenu(static_cast<QKeyEvent&>(*event)))
            {
                event->ignore();
                return true;
            }
            return false;
        case QEvent::KeyPress:
        {
            // Once, and not for each of the parts that the widget with the focus lies in.
            QWidget* const target = QApplication::focusWidget();
            if (widget != (target != nullptr ? target : window()))
                return false;
            lastInput_ = nowMillis();
            break;
        }
        default: return false;
        }
        if (event->type() != QEvent::Wheel)
            for (TabWidget* pane : panes_) // the focus may have come with Tab
                if (pane == widget || pane->isAncestorOf(widget))
                    activate(pane);
        return event->type() == QEvent::KeyPress && keyPressed(static_cast<QKeyEvent&>(*event));
    }

    bool MainWindow::isKeyOfMenu(const QKeyEvent& event) const
    {
        const QKeySequence keys(event.keyCombination());
        return std::ranges::any_of(menuBar_->findChildren<QAction*>(), [&](const QAction* action) { return action->isEnabled() && action->shortcuts().contains(keys); });
    }

    bool MainWindow::keyPressed(const QKeyEvent& event)
    {
        const bool isControl = event.modifiers() & Qt::ControlModifier, isShift = event.modifiers() & Qt::ShiftModifier, isAlt = event.modifiers() & Qt::AltModifier;
        const int key = event.key();
        // Plus and minus are at different places on different keyboards.
        if (isControl && !isAlt && (key == Qt::Key_Equal || key == Qt::Key_Plus))
            zoom(1);
        else if (isControl && !isAlt && key == Qt::Key_Minus)
            zoom(-1);
        else if (isControl && !isAlt && (key == Qt::Key_Tab || key == Qt::Key_Backtab))
            selectTab(isShift || key == Qt::Key_Backtab ? -1 : 1);
        else if (isAlt && !isControl && !isShift && !(event.modifiers() & Qt::MetaModifier))
        {
            const bool isDigit = key >= Qt::Key_0 && key <= Qt::Key_9;
            if (const auto book = currentBook(); book && !isDigit && book->page->isAncestorOf(QApplication::focusWidget()))
                return false; // no note is moved from a sheet
            if (key == Qt::Key_Up)
                command(Command::MoveUp);
            else if (key == Qt::Key_Down)
                command(Command::MoveDown);
            else if (key == Qt::Key_Left || key == Qt::Key_Right)
            {
                const bool isLeft = key == Qt::Key_Left;
                if (tree_->hasTreeFocus())
                    command(isLeft ? Command::Outdent : Command::Indent);
                else
                    go(isLeft ? -1 : 1);
            }
            else if (isDigit && key != Qt::Key_0)
            {
                if (key - Qt::Key_0 <= tabs_->count())
                    tabs_->setCurrentIndex(key - Qt::Key_1);
            }
            else
                return false;
        }
        else
            return false;
        return true;
    }

    // --- the two sides ---------------------------------------------------------------------------------------------

    TabWidget* MainWindow::makePane()
    {
        auto* pane = new TabWidget;
        pane->setObjectName("notes");
        setClass(pane, "notes-side");
        pane->setTabsClosable(true);
        pane->setMovable(true);
        pane->setMinimumWidth(px(160));
        pane->tabBar()->setSelectionBehaviorOnRemove(QTabBar::SelectLeftTab);
        QObject::connect(pane, &QTabWidget::currentChanged, this, [this, pane] {
            if (pane == tabs_)
                currentChanged();
            else if (const auto open = pageOf(pane->currentWidget()); open && !restoring_)
                open->page->refresh();
        });
        const auto closeLater = [this, pane](int index) {
            later([this, tab = QPointer(pane->widget(index))] {
                if (tab)
                    closeTab(tab);
            });
        };
        QObject::connect(pane, &QTabWidget::tabCloseRequested, this, closeLater);
        pane->setOnMiddleClick(closeLater);
        pane->tabBar()->setContextMenuPolicy(Qt::CustomContextMenu);
        QObject::connect(pane->tabBar(), &QWidget::customContextMenuRequested, this, [this, pane](QPoint place) { showTabMenu(pane, place); });
        return pane;
    }

    TabWidget* MainWindow::paneOf(const QWidget* tab) const { return panes_[1]->indexOf(tab) >= 0 ? panes_[1] : panes_[0]; }

    void MainWindow::activate(TabWidget* pane)
    {
        if (pane == tabs_ || pane->count() == 0)
            return;
        tabs_ = pane;
        arrangeSides();
        currentChanged(false);
    }

    void MainWindow::arrangeSides()
    {
        if (panes_[0]->count() == 0 && isDivided())
        {
            std::swap(panes_[0], panes_[1]); // what is left is at the left
            sides_->insertWidget(0, panes_[0]);
        }
        if (tabs_->count() == 0)
            tabs_ = panes_[0];
        const bool isNowDivided = isDivided();
        if (isNowDivided != panes_[1]->isVisibleTo(sides_))
        {
            if (!isNowDivided)
                divider_ = sides_->divider();
            panes_[0]->show();
            panes_[1]->setVisible(isNowDivided);
            if (isNowDivided)
                sides_->setDivider(divider_);
            // Two notes beside each other leave little room; F4 shows the details then.
            for (const auto& open : pages_)
                open->page->setDetailsShown(!isNowDivided && details_);
        }
        for (TabWidget* pane : panes_)
            setClass(pane, isNowDivided && pane == tabs_ ? "notes-side active-side" : "notes-side");
        center_->setCurrentWidget(pages_.empty() && books_.empty() ? static_cast<QWidget*>(noNote_) : sides_);
    }

    void MainWindow::keepDivider()
    {
        if (isDivided())
            divider_ = sides_->divider();
    }

    std::vector<MainWindow::OpenPagePtr> MainWindow::visiblePages() const
    {
        std::vector<OpenPagePtr> shown;
        for (const auto& pane : {tabs_, tabs_ == panes_[0] ? panes_[1] : panes_[0]})
            if (const auto open = pageOf(pane->currentWidget()))
                shown.push_back(open);
        return shown;
    }

    void MainWindow::showPage(const OpenPagePtr& open)
    {
        const auto before = current();
        TabWidget* const pane = paneOf(open->page);
        restoring_ = true; // once is enough, at the end
        activate(pane);
        pane->setCurrentWidget(open->page);
        restoring_ = false;
        arrangeSides();
        // The keys go to the side that is active now; a key at the other one would make that active again.
        TabWidget* const other = pane == panes_[0] ? panes_[1] : panes_[0];
        if (QWidget* const focus = window()->focusWidget(); focus != nullptr && other->isAncestorOf(focus))
            open->page->focusEditor();
        currentChanged(open != before);
    }

    void MainWindow::openBeside(Id noteId)
    {
        const auto note = vault_->store().info(noteId);
        if (!note || note->deleted)
            return;
        TabWidget* const target = tabs_ == panes_[0] ? panes_[1] : panes_[0];
        const auto found = std::ranges::find_if(pages_, [&](const OpenPagePtr& open) { return open->page->noteId() == noteId; });
        if (found == pages_.end())
        {
            const bool first = target->count() == 0;
            const auto open = addPage(noteId, target);
            if (first && tabs_->count() > 0)
            {
                // Half of the window has little room, and mostly the note is only read there.
                open->page->setMode(NotePage::Mode::Preview);
                if (const auto shown = current())
                    details_ = shown->page->isDetailsShown();
            }
            return showPage(open);
        }
        const auto open = *found;
        TabWidget* const from = paneOf(open->page);
        if (from == target)
            return showPage(open);
        if (from->count() == 1 && target->count() == 0)
        {
            // A note has one editor only, so there must be another one for the other side.
            const auto other = chooseNote("Which note shall be shown beside '" + note->title + "'?");
            if (other && *other != noteId)
                openBeside(*other);
            else if (other)
                showStatus("This note is shown already. Choose another one for the other side.");
            return;
        }
        if (!isDivided())
            details_ = open->page->isDetailsShown();
        moveTab(open->page, target);
        showPage(open);
    }

    // --- pages ---------------------------------------------------------------------------------------------------

    MainWindow::OpenPagePtr MainWindow::pageOf(const QWidget* tab) const
    {
        const auto found = std::ranges::find_if(pages_, [&](const OpenPagePtr& open) { return open->page == tab; });
        return found != pages_.end() ? *found : nullptr;
    }

    MainWindow::OpenPagePtr MainWindow::current() const { return pageOf(tabs_->currentWidget()); }

    NotePage* MainWindow::currentPage() const
    {
        const auto open = current();
        return open ? open->page : nullptr;
    }

    MainWindow::OpenPagePtr MainWindow::addPage(Id noteId, TabWidget* pane)
    {
        // Those of the session come one after the other, each with its own mode.
        auto before = restoring_ ? nullptr : pageOf(pane->currentWidget());
        if (!before && !restoring_)
            before = current();
        auto open = std::make_shared<OpenPage>();
        open->page = new NotePage(*this, noteId);
        if (before)
        {
            mode_ = before->page->mode();
            if (!isDivided())
                details_ = before->page->isDetailsShown();
        }
        open->page->setMode(mode_);
        open->page->setDetailsShown(details_ && !isDivided());
        open->history = {vault_->store().info(noteId)->uuid};
        pages_.push_back(open);
        addTab(open->page, pane);
        updateTab(*open);
        return open;
    }

    void MainWindow::addTab(QWidget* page, TabWidget* pane)
    {
        // Behind the one that is shown. It is not shown yet; the first one of a side shows itself, which nobody has to hear.
        const bool before = std::exchange(restoring_, true);
        pane->insertTab(before ? pane->count() : pane->currentIndex() + 1, page, QString());
        restoring_ = before;
    }

    void MainWindow::showTabMenu(TabWidget* pane, QPoint place)
    {
        const QPointer<QWidget> tab = pane->widget(pane->tabBar()->tabAt(place));
        if (!tab)
            return;
        const auto closeOthers = [this, tab](bool isOwnToo) {
            if (!tab)
                return;
            const TabWidget* const from = paneOf(tab); // only those of this side
            QWidgetList closing;
            for (int i = 0; i < from->count(); ++i)
                if (isOwnToo || from->widget(i) != tab)
                    closing.append(from->widget(i));
            for (QWidget* each : closing)
                closeTab(each);
        };
        auto* menu = new QMenu(this);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        const auto put = [&](const char* text, std::function<void()> action) { menu->addAction(text, this, [this, action = std::move(action)] { later(action); }); };
        put("Close", [this, tab] {
            if (tab)
                closeTab(tab);
        });
        put("Close the others", [closeOthers] { closeOthers(false); });
        put("Close all", [closeOthers] { closeOthers(true); });
        menu->addSeparator();
        put("Move to the other side", [this, tab] {
            if (tab)
                moveToOtherSide(tab);
        });
        menu->popup(pane->tabBar()->mapToGlobal(place));
    }

    void MainWindow::moveToOtherSide(QWidget* tab)
    {
        if (const auto moved = pageOf(tab))
        {
            activate(paneOf(tab));
            return openBeside(moved->page->noteId());
        }
        TabWidget *const from = paneOf(tab), *const to = from == panes_[0] ? panes_[1] : panes_[0];
        if (from->count() == 1 && to->count() == 0)
            return showStatus("Open a note first, so that there is something for both sides.");
        if (const auto shown = current(); shown && !isDivided())
            details_ = shown->page->isDetailsShown();
        moveTab(tab, to);
        restoring_ = true;
        to->setCurrentWidget(tab);
        tabs_ = to;
        restoring_ = false;
        arrangeSides();
        currentChanged();
    }

    void MainWindow::moveTab(QWidget* tab, TabWidget* to)
    {
        const bool before = std::exchange(restoring_, true);
        paneOf(tab)->removeTab(paneOf(tab)->indexOf(tab));
        to->addTab(tab, QString());
        restoring_ = before;
        if (const auto open = pageOf(tab))
            updateTab(*open);
        if (const auto book = bookOf(tab))
            updateTab(*book);
    }

    void MainWindow::removeTab(QWidget* tab)
    {
        const bool before = std::exchange(restoring_, true);
        paneOf(tab)->removeTab(paneOf(tab)->indexOf(tab));
        restoring_ = before;
        tab->hide();
        tab->deleteLater(); // the page may be what has called this
    }

    void MainWindow::updateTab(OpenPage& open)
    {
        TabWidget* const pane = paneOf(open.page);
        const int at = pane->indexOf(open.page);
        pane->setTitle(at, shortened(open.page->title(), 24));
        pane->setTabToolTip(at, qs(vault_->store().pathText(open.page->noteId())));
    }

    bool MainWindow::showIn(OpenPage& open, Id noteId, bool remember)
    {
        if (!open.page->showNote(noteId))
        {
            tree_->select(open.page->noteId()); // the status line tells why
            return false;
        }
        const std::string uuid = vault_->store().info(noteId)->uuid;
        if (remember && open.history[open.at] != uuid)
        {
            open.history.resize(open.at + 1);
            open.history.push_back(uuid);
            open.at = open.history.size() - 1;
        }
        updateTab(open);
        currentChanged(false);
        return true;
    }

    void MainWindow::openNote(Id noteId, bool newTab)
    {
        const auto note = vault_->store().info(noteId);
        if (!note || note->deleted)
        {
            showStatus("This note does not exist any more.");
            return;
        }
        // A note that is open already is shown where it is.
        const auto found = std::ranges::find_if(pages_, [&](const OpenPagePtr& open) { return open->page->noteId() == noteId; });
        const auto shown = current();
        if (found != pages_.end())
        {
            if (*found != shown)
                showPage(*found);
            else
                currentChanged();
        }
        else if (const auto last = lastPage_.lock(); !newTab && !shown && last && std::ranges::find(pages_, last) != pages_.end() && paneOf(last->page) == tabs_)
        {
            // Beside a sheet the note takes the place of the one before, as it does without the sheet.
            showPage(last);
            showIn(*last, noteId, true);
        }
        else if (newTab || !shown)
            showPage(addPage(noteId, tabs_));
        else
            showIn(*shown, noteId, true);
    }

    void MainWindow::go(int by)
    {
        const auto open = current();
        if (!open)
            return;
        for (auto at = static_cast<std::ptrdiff_t>(open->at) + by; at >= 0 && at < static_cast<std::ptrdiff_t>(open->history.size()); at += by)
        {
            const auto note = vault_->store().infoByUuid(open->history[static_cast<std::size_t>(at)]);
            if (!note || note->deleted || std::ranges::any_of(pages_, [&](const OpenPagePtr& each) { return each != open && each->page->noteId() == note->id; }))
                continue; // it was deleted, or another tab shows it now
            const std::size_t before = open->at;
            open->at = static_cast<std::size_t>(at);
            if (!showIn(*open, note->id, false))
                open->at = before;
            return;
        }
    }

    void MainWindow::closePage(QWidget* tab)
    {
        const auto open = pageOf(tab);
        if (!open)
            return;
        if (!open->page->finish())
            return; // the status line tells why; the text is only in this page
        open->page->close();
        std::erase(pages_, open);
        removeTab(tab);
        arrangeSides();
        currentChanged();
    }

    void MainWindow::closeTab(QWidget* tab)
    {
        const auto book = bookOf(tab);
        if (!book)
            return closePage(tab);
        if (!book->page->finish())
            return;
        std::erase(books_, book);
        removeTab(tab);
        arrangeSides();
        currentChanged();
    }

    // --- sheets -------------------------------------------------------------------------------------------------------

    MainWindow::OpenBookPtr MainWindow::bookOf(const QWidget* tab) const
    {
        const auto found = std::ranges::find_if(books_, [&](const OpenBookPtr& open) { return open->page == tab; });
        return found != books_.end() ? *found : nullptr;
    }

    void MainWindow::updateTab(OpenBook& open)
    {
        TabWidget* const pane = paneOf(open.page);
        const int at = pane->indexOf(open.page);
        pane->setTitle(at, shortened(open.page->title(), 24));
        pane->setTabToolTip(at, qs(open.page->title()));
    }

    MainWindow::OpenBookPtr MainWindow::addBook(Id treeId, TabWidget* pane)
    {
        auto open = std::make_shared<OpenBook>();
        open->page = new SheetPage(*this, treeId);
        books_.push_back(open);
        addTab(open->page, pane);
        updateTab(*open);
        return open;
    }

    void MainWindow::openSheets(Id treeId)
    {
        const auto tree = vault_->store().tree(treeId);
        if (!tree)
            return showStatus("There is no tree.");
        auto found = std::ranges::find_if(books_, [&](const OpenBookPtr& open) { return open->page->treeId() == treeId; });
        OpenBookPtr open;
        if (found != books_.end())
            open = *found;
        else
        {
            // Nobody wants to begin with nothing. It is not a change of the user, so it cannot be undone.
            if (sheet::Workbook book(vault_->store(), treeId); book.count() == 0)
                book.addSheet();
            open = addBook(treeId, tabs_);
        }
        TabWidget* const pane = paneOf(open->page);
        restoring_ = true;
        activate(pane);
        pane->setCurrentWidget(open->page);
        restoring_ = false;
        arrangeSides();
        currentChanged();
        ui::later(open->page, [page = open->page] { page->focusGrid(); });
    }

    QMenu* MainWindow::buildSheetMenu()
    {
        const auto in = [this](const std::string& text, std::function<void(SheetPage&)> action) {
            return item(text, "", [this, action = std::move(action)] {
                later([this, action] {
                    if (const auto open = currentBook())
                        action(*open->page);
                    else
                        showStatus("Open the sheets of the tree first (Shift+F4).");
                });
            });
        };
        return menu("Sh&eets", {
            item("Sheets of this tree", "Shift+F4", [this] { command(Command::Sheets); }), line(), in("New sheet", [](SheetPage& page) { page.addSheet(); }),
            in("Rename the sheet…", [](SheetPage& page) { page.renameSheet(); }), in("Copy the sheet", [](SheetPage& page) { page.copySheet(); }), in("Move it to the left", [](SheetPage& page) { page.moveSheet(-1); }),
            in("Move it to the right", [](SheetPage& page) { page.moveSheet(1); }), in("Delete the sheet…", [](SheetPage& page) { page.deleteSheet(); }), line(),
            in("Add a row", [](SheetPage& page) { page.addRows(1); }), in("Add 10 rows", [](SheetPage& page) { page.addRows(10); }), in("Insert rows above", [](SheetPage& page) { page.insertRows(false); }),
            in("Delete the selected rows", [](SheetPage& page) { page.deleteRows(); }), line(), in("Add a column", [](SheetPage& page) { page.addColumns(1); }),
            in("Add 10 columns", [](SheetPage& page) { page.addColumns(10); }), in("Insert columns to the left", [](SheetPage& page) { page.insertColumns(false); }),
            in("Delete the selected columns", [](SheetPage& page) { page.deleteColumns(); }), line(), in("Filter and order…", [](SheetPage& page) { page.filter(); }),
            in("Filter and sort again", [](SheetPage& page) { page.arrange(); }), in("Show all rows", [](SheetPage& page) { page.showAllRows(); }), in("Allowed values…", [](SheetPage& page) { page.editRule(); }), line(), in("New chart…", [](SheetPage& page) { page.editChart(); })});
    }

    void MainWindow::closeMissingPages()
    {
        std::vector<OpenBookPtr> goneBooks;
        for (const auto& open : books_)
            if (const auto tree = vault_->store().tree(open->page->treeId()); !tree || tree->uuid != open->page->treeUuid())
                goneBooks.push_back(open);
        // The tab that is shown next may be one that goes as well, so nothing is shown before all are gone.
        const bool before = std::exchange(restoring_, true);
        for (const auto& open : goneBooks)
        {
            open->page->grid()->cancelEdit();
            std::erase(books_, open);
            removeTab(open->page);
        }
        std::vector<OpenPagePtr> gone;
        for (const auto& open : pages_)
            if (const auto note = vault_->store().info(open->page->noteId()); !note || note->deleted)
                gone.push_back(open);
        for (const auto& open : gone)
        {
            open->page->close();
            std::erase(pages_, open);
            removeTab(open->page);
        }
        restoring_ = before;
        if (gone.empty() && goneBooks.empty())
            return;
        arrangeSides();
        currentChanged();
    }

    void MainWindow::currentChanged(bool refresh)
    {
        if (restoring_)
            return;
        const auto open = current();
        // What was written in the tab before counts now, for the links to the note of this one.
        for (const auto& each : std::vector(pages_))
            if (each != open)
                each->page->save();
        for (const auto& each : std::vector(books_))
            if (each != currentBook())
                (void)each->page->finish();
        if (open)
            lastPage_ = open;
        const auto id = open ? std::optional(open->page->noteId()) : std::nullopt;
        if (const auto book = currentBook())
            crumbs_->showPart(book->page->treeId(), "Sheets");
        else
            crumbs_->show(id);
        crumbs_->setHistory(open && open->at > 0, open && open->at + 1 < open->history.size());
        if (id)
        {
            tree_->select(id);
            if (refresh)
                open->page->refresh();
            rememberOpened(vault_->store().info(*id)->uuid);
        }
        updateTitle();
        updateStatus();
        saveSession();
    }

    QString MainWindow::title() const
    {
        const auto open = current();
        const auto book = currentBook();
        return qs(open || book ? (open ? open->page->title() : book->page->title()) + " – " + APP_NAME : std::string(APP_NAME));
    }

    void MainWindow::updateTitle() { window()->setWindowTitle(title()); }

    void MainWindow::selectTab(int by)
    {
        if (const int count = tabs_->count(); count > 1)
            tabs_->setCurrentIndex((tabs_->currentIndex() + by + count) % count);
    }

    void MainWindow::cycleMode()
    {
        if (const auto open = current())
        {
            const auto mode = open->page->mode();
            open->page->setMode(mode == NotePage::Mode::Edit ? NotePage::Mode::Split : mode == NotePage::Mode::Split ? NotePage::Mode::Preview : NotePage::Mode::Edit);
        }
    }

    void MainWindow::rememberOpened(const std::string& uuid)
    {
        constexpr std::size_t MOST = 50;
        std::erase(recent_, uuid);
        recent_.insert(recent_.begin(), uuid);
        recent_.resize(std::min(recent_.size(), MOST));
    }

    void MainWindow::chooseRecent()
    {
        std::vector<NoteInfo> notes;
        const auto shown = current();
        for (const auto& uuid : recent_)
            if (const auto note = vault_->store().infoByUuid(uuid); note && !note->deleted && (!shown || shown->page->noteId() != note->id))
                notes.push_back(*note);
        if (notes.empty())
            return showStatus("No other note was opened yet.");
        if (const auto id = dialogs::chooseRecent(*this, notes))
            openNote(*id, false);
    }

    void MainWindow::checkVault()
    {
        if (!finishPages())
            return;
        if (const auto id = dialogs::showVaultCheck(*this))
            openNote(*id, false);
    }

    void MainWindow::showPicture(const QImage& image, double width)
    {
        new PictureViewer(this, image, width, [before = QPointer(QApplication::focusWidget())] {
            if (before)
                before->setFocus();
        });
    }

    // --- the session -----------------------------------------------------------------------------------------------

    void MainWindow::saveSession()
    {
        if (restoring_)
            return;
        // In the order of the tabs, which the user can change: "<UUID>:<mode>", separated by commas.
        Store& store = vault_->store();
        const auto listOf = [&](const TabWidget* pane) {
            std::vector<std::string> notes;
            for (int i = 0; i < pane->count(); ++i)
            {
                const QWidget* const tab = pane->widget(i);
                if (const auto open = pageOf(tab))
                    if (const auto note = store.info(open->page->noteId()))
                        notes.push_back(note->uuid + ":" + std::to_string(static_cast<int>(open->page->mode())));
                if (const auto book = bookOf(tab))
                    notes.push_back(book->page->treeUuid() + ":sheets:" + std::to_string(book->page->sheetIndex()));
            }
            return join(notes, ",");
        };
        Transaction transaction(store.database());
        store.setSetting("session.tabs", listOf(panes_[0]));
        store.setSetting("session.active", std::to_string(panes_[0]->currentIndex()));
        store.setSetting("session.tabs.right", listOf(panes_[1]));
        store.setSetting("session.active.right", std::to_string(panes_[1]->currentIndex()));
        store.setSetting("session.side", tabs_ == panes_[0] ? "0" : "1");
        keepDivider();
        store.setSetting("session.sides", std::to_string(divider_));
        store.setSetting("session.recent", join(recent_, ","));
        if (const auto tree = store.tree(tree_->treeId()))
            store.setSetting("session.tree", tree->uuid);
        if (const auto open = current(); open && !isDivided()) // beside another note they are mostly hidden
            details_ = open->page->isDetailsShown();
        store.setSetting("session.details", details_ ? "1" : "0");
        store.setSetting("session.split", std::to_string(split_->divider()));
        transaction.commit();
    }

    void MainWindow::restoreSession()
    {
        restoring_ = true;
        Store& store = vault_->store();
        details_ = store.setting("session.details", "1") != "0";
        const std::string saved = store.setting("session.tabs", "?");
        for (const auto& uuid : split(store.setting("session.recent"), ','))
            if (isUuid(uuid))
                recent_.push_back(uuid);
        const std::string treeUuid = store.setting("session.tree");
        split_->setDivider(std::clamp(toDouble(store.setting("session.split", "0.22"), 0.22), 0.05, 0.8));
        const auto restore = [&](TabWidget* pane, const std::string& list, int active) {
            QWidget* selected = nullptr;
            int number = 0;
            for (const auto& entry : split(list, ','))
            {
                const auto parts = split(entry, ':');
                if (parts.size() == 3 && parts[1] == "sheets")
                {
                    for (const auto& tree : store.trees())
                        if (tree.uuid == parts.front() && std::ranges::none_of(books_, [&](const OpenBookPtr& open) { return open->page->treeId() == tree.id; }))
                        {
                            const auto open = addBook(tree.id, pane);
                            open->page->showSheet(toInt(parts[2], 0));
                            if (number == active || !selected)
                                selected = open->page;
                        }
                    ++number;
                    continue;
                }
                const auto note = store.infoByUuid(parts.front());
                if (note && !note->deleted && std::ranges::none_of(pages_, [&](const OpenPagePtr& open) { return open->page->noteId() == note->id; }))
                {
                    mode_ = modeOf(parts.size() > 1 ? toInt(parts[1], 1) : 1);
                    const auto open = addPage(note->id, pane);
                    if (number == active || !selected)
                        selected = open->page;
                }
                ++number;
            }
            if (selected != nullptr)
                pane->setCurrentWidget(selected);
        };
        restore(panes_[0], saved, toInt(store.setting("session.active"), 0));
        restore(panes_[1], store.setting("session.tabs.right"), toInt(store.setting("session.active.right"), 0));
        if (saved == "?") // the first start with this vault: show its first note
        {
            mode_ = NotePage::Mode::Split;
            if (const auto notes = store.children(tree_->treeId(), std::nullopt); !notes.empty())
                panes_[0]->setCurrentWidget(addPage(notes.front().id, panes_[0])->page);
        }
        tabs_ = store.setting("session.side") == "1" && isDivided() ? panes_[1] : panes_[0];
        divider_ = std::clamp(toDouble(store.setting("session.sides", "0.5"), 0.5), 0.1, 0.9);
        arrangeSides();
        restoring_ = false;
        currentChanged();
        if (const auto& copy = store.upgradeBackup())
            showStatus("The vault was upgraded to the format of this version. A copy of the database before is in " + copy->string() + ".");
        for (const auto& tree : store.trees())
            if (tree.uuid == treeUuid)
                tree_->showTree(tree.id);
    }

    bool MainWindow::saveAll()
    {
        bool saved = true;
        for (const auto& open : std::vector(pages_))
            saved = open->page->finish() && saved;
        for (const auto& open : std::vector(books_))
            saved = open->page->finish() && saved;
        try
        {
            saveSession();
        }
        catch (const std::exception&)
        {
            // Only which tabs are open; the texts are what counts.
        }
        return saved;
    }

    bool MainWindow::finishPages()
    {
        return std::ranges::all_of(std::vector(pages_), [](const OpenPagePtr& each) { return each->page->finish(); }) && std::ranges::all_of(std::vector(books_), [](const OpenBookPtr& each) { return each->page->finish(); });
    }

    bool MainWindow::mayClose()
    {
        return saveAll() || dialogs::confirm(*this, "Close without saving?", "Some notes or cells could not be saved. What was written last would be lost.", "Close anyway");
    }

    // --- Host --------------------------------------------------------------------------------------------------------

    void MainWindow::notesChanged()
    {
        if (refreshing_)
            return;
        // In the next frame, and once for all changes until then: the caller may be a part that is made anew.
        refreshing_ = true;
        later([this] {
            refreshing_ = false;
            closeMissingPages();
            tree_->reload();
            favorites_->refresh();
            tags_->refresh();
            search_->refresh();
            day_.clear(); // a note of a task may have another title, or be in the trash
            checkDue();
            for (const auto& open : pages_)
                updateTab(*open);
            for (const auto& each : books_)
                updateTab(*each);
            const auto open = current();
            // The tree that the user looks at stays, also when the note is in another one.
            const auto note = open ? vault_->store().info(open->page->noteId()) : std::nullopt;
            if (const auto book = currentBook())
                crumbs_->showPart(book->page->treeId(), "Sheets");
            else
                crumbs_->show(note ? std::optional(note->id) : std::nullopt);
            for (const auto& each : visiblePages())
                each->page->refresh();
            if (note && note->treeId == tree_->treeId())
                tree_->select(note->id);
            updateTitle();
            updateStatus();
            saveSession();
        });
    }

    void MainWindow::contentSaved(Id noteId)
    {
        if (!restoring_)
            for (const auto& open : visiblePages())
            {
                if (open->page->noteId() != noteId)
                    open->page->rebuildDetails(); // the notes that link to it
                else
                    open->page->refreshConnections();
            }

        if (side_->currentWidget() == search_)
            search_->refresh();
        wanted_->refresh(); // a link may want a note
        if (tablesWait_ || restoring_)
            return;
        // In the next frame: a link in the preview, which is made anew, may be what has led to this.
        tablesWait_ = true;
        later([this] {
            tablesWait_ = false;
            for (const auto& open : visiblePages())
                open->page->refreshTables();
        });
    }

    void MainWindow::pageChanged()
    {
        if (!restoring_)
            updateStatus();
    }

    void MainWindow::updateStatus()
    {
        const auto open = current();
        const auto book = currentBook();
        state_->setText(!book && !open ? "" : book ? (book->page->isWriting() ? "Being written" : "Saved") : open->page->isModified() ? "Not saved yet" : "Saved");
        counts_->setText(qs(open ? open->page->countsText() : book ? book->page->countsText() : std::string()));
    }

    std::unique_ptr<ai::Job> MainWindow::startAi(const ai::Request& request, std::function<void(const std::string&)> progress, std::function<void(const ai::Result&)> done)
    {
        if (environment_.startAi)
            return environment_.startAi(request, std::move(progress), std::move(done));
        return ai::start(request, [](std::function<void()> action) { post(std::move(action)); }, std::move(progress), std::move(done));
    }

    void MainWindow::setSettings(const Settings& settings)
    {
        const double before = scaleFactor();
        if (environment_.settings.dark != settings.dark || environment_.settings.scale != settings.scale)
            applyTheme(settings);
        if (before != scaleFactor())
            resizeMargins(this, before);
        if (environment_.settings.aiModel != settings.aiModel || environment_.settings.aiEffort != settings.aiEffort)
            environment_.aiChoice->reset(); // the last word counts
        environment_.settings = settings;
        vault_->store().setHistoryRules(settings.historyMinutes, settings.historyCount);
        environment_.spelling->use(settings.spelling);
        for (const auto& open : pages_)
            open->page->applySettings();
        for (const auto& open : books_)
            open->page->applySettings();
        if (!environment_.saveSettings(settings))
            showStatus("The settings hold now, but their file could not be written. It is tried again when Tree MD ends.");
    }

    void MainWindow::showStatus(const std::string& text)
    {
        message_->setText(qs(text));
        messageTimer_.start();
    }

    void MainWindow::searchFor(const std::string& query)
    {
        side_->setCurrentWidget(search_);
        search_->setQuery(query);
    }

    std::optional<Id> MainWindow::chooseNote(const std::string& prompt) { return dialogs::quickOpen(*this, prompt); }

    void MainWindow::renameNote(Id noteId, const std::string& title)
    {
        // Links are rewritten in the stored texts, so these must be the newest ones.
        for (const auto& open : pages_)
            if (!open->page->save())
                throw ModelError("the text of '" + open->page->title() + "' could not be saved, and links in it may have to change.");
        const auto links = vault_->store().setTitle(noteId, title);
        if (links.changed > 0 || links.untouched > 0)
        {
            std::string text = "Links to this note were changed in " + std::to_string(links.changed) + (links.changed == 1 ? " note." : " notes.");
            if (links.untouched > 0)
                text += " " + std::to_string(links.untouched) + (links.untouched == 1 ? " protected note still has" : " protected notes still have") + " the old title.";
            showStatus(text);
        }
        for (const auto& open : pages_)
            open->page->refresh();
        notesChanged();
        nameGiven(noteId, title);
    }

    void MainWindow::linkMention(Id source, Id target)
    {
        try
        {
            // The place is looked for in the stored text, so that must be the newest one.
            for (const auto& open : pages_)
                if (!open->page->save())
                    throw ModelError("the text of '" + open->page->title() + "' could not be saved.");
            const auto words = treemd::linkMention(vault_->store(), source, target);
            showStatus(!words ? "The text does not mention the note any more." : "'" + *words + "' is a link now." + (vault_->store().keepsHistory() ? " The text before is in the history." : ""));
        }
        catch (const std::exception& error)
        {
            showStatus(std::string("No link was made: ") + error.what());
        }
        for (const auto& open : pages_)
            open->page->refresh();
        contentSaved(source);
    }

    void MainWindow::nameGiven(Id noteId, const std::string& name)
    {
        later([this, noteId, name] {
            if (dialogs::isOpen())
                return nameGiven(noteId, name); // when it is closed
            Store& store = vault_->store();
            const auto note = store.info(noteId);
            const auto wanted = note ? store.wantedNamed(note->treeId, name) : std::nullopt;
            if (!wanted)
                return;
            if (dialogs::ask(*this, "Take '" + wanted->title + "' off the list of wanted notes?", "The note '" + store.pathText(noteId) + "' has this name now.", "Remove from the list", "Keep it", false) == true)
                store.removeWanted(wanted->id);
            else
                store.keepWanted(wanted->id);
            wanted_->refresh();
        });
    }

    std::optional<bool> MainWindow::askForAlias(const WantedNote& wanted)
    {
        Store& store = vault_->store();
        const auto there = store.notesNamed(wanted.treeId, wanted.title);
        std::vector<NoteInfo> others;
        std::ranges::copy_if(there, std::back_inserter(others), [](const NoteInfo& note) { return !note.alias.empty(); });
        if (others.empty())
            return false;
        // One that can lose it is named first.
        std::ranges::stable_partition(others, [](const NoteInfo& note) { return !note.isProtected; });
        const bool isFree = others.size() == there.size() && !others.back().isProtected; // when all of them have lost it
        const std::string question = "Create the note '" + wanted.title + "'?";
        const std::string text = "'" + store.pathText(others.front().id) + "' " + (others.size() == 1 ? "has" : "and " + std::to_string(others.size() - 1) + " more have") + " this name as an alias.";
        if (others.front().isProtected)
            return dialogs::confirm(*this, question, text + " It is protected and keeps the alias, so links to the name may ask which note is meant.", "Create") ? std::optional(false) : std::nullopt;
        return dialogs::ask(*this, question, text + (isFree ? " If the alias is removed, links to the name lead to the new note. If it stays, they may ask which one is meant." : " Links to the name may ask which note is meant."),
                            "Create and remove the alias", "Create only", true);
    }

    void MainWindow::openExternally(const std::string& address)
    {
        std::error_code error;
        const std::string lower = foldCase(address);
        const bool web = startsWith(lower, "http://") || startsWith(lower, "https://") || startsWith(lower, "mailto:");
        const std::filesystem::path path = startsWith(address, "file://") ? platform::pathOfFileAddress(percentDecoded(address)) : std::filesystem::path(address);
        if (!web && platform::startsProgram(path))
            showStatus("'" + address + "' is a program and is not started from here.");
        else if (web || (path.is_absolute() && std::filesystem::exists(path, error)))
            environment_.openDocument(web ? address : path.string());
        else
            showStatus("'" + address + "' cannot be opened.");
    }

    void MainWindow::followLink(Id from, const std::string& target, bool newTab)
    {
        // The preview that was clicked may be made anew by what follows.
        later([this, from, target, newTab] {
            Store& store = vault_->store();
            const auto [name, heading] = store.readLink(target);
            const auto found = store.resolveLink(target, from);
            const auto open = [&](Id id) {
                if (id != from || heading.empty() || newTab)
                    openNote(id, newTab);
                const auto shown = current();
                if (!heading.empty() && shown && shown->page->noteId() == id)
                    later([this, id, heading] { // when the page has its size
                        if (const auto there = current(); there && there->page->noteId() == id)
                            there->page->goToHeading(heading);
                    });
            };
            if (found.size() == 1)
                return open(found.front().id);
            if (found.size() > 1)
            {
                if (const auto id = dialogs::chooseAmong(*this, std::to_string(found.size()) + " notes are called '" + name + "'. Which one do you mean?", found))
                    open(*id);
                return;
            }
            if (isUuid(name))
                return showStatus("The note of this link was deleted.");
            const auto source = store.info(from);
            if (!source)
                return;
            const std::string question = "Create the note '" + name + "'?", text = "No note has this name yet. The new one is put next to '" + source->title + "'.";
            const auto wanted = store.wantedNamed(source->treeId, name);
            // Both questions at once.
            const auto answer = wanted ? dialogs::ask(*this, question, text + " The name is in the list of wanted notes.", "Create and remove from the list", "Create only", true)
                                         : dialogs::confirm(*this, question, text, "Create") ? std::optional(false) : std::nullopt;
            if (!answer)
                return;
            const Id id = store.createNote(source->treeId, source->parentId, name).id;
            if (wanted && *answer)
                store.removeWanted(wanted->id);
            else if (wanted)
                store.keepWanted(wanted->id);
            openNote(id, newTab);
            notesChanged();
        });
    }

    // --- commands ---------------------------------------------------------------------------------------------------

    void MainWindow::command(Command which, Id id)
    {
        // What is meant is what is shown now, not what is shown when it is done.
        if (id == 0 && which != Command::NewTask && which != Command::Sources) // which are for the tree or for all then
        {
            const bool tree = which == Command::RenameTree || which == Command::DeleteTree || which == Command::MoveTreeUp || which == Command::MoveTreeDown || which == Command::Sheets;
            const auto open = current();
            id = tree ? tree_->treeId() : open ? open->page->noteId() : tree_->selected().value_or(0);
        }
        // Later, because the menus and buttons that call this may be made anew by it.
        later([this, which, id] {
            try
            {
                runCommand(which, id);
            }
            catch (const std::exception& error)
            {
                dialogs::showError(*this, "That did not work.", error.what());
            }
        });
    }

    void MainWindow::zoom(int by)
    {
        Settings settings = environment_.settings;
        settings.editorFontSize = by == 0 ? Settings().editorFontSize : std::clamp(settings.editorFontSize + by, 8, 40);
        settings.previewFontSize = by == 0 ? Settings().previewFontSize : std::clamp(settings.previewFontSize + by, 8, 40);
        setSettings(settings);
        showStatus("Letters: " + std::to_string(settings.editorFontSize) + " in the source, " + std::to_string(settings.previewFontSize) + " in the preview.");
    }

    void MainWindow::showCreated(Id noteId, std::optional<std::size_t> caret)
    {
        side_->setCurrentWidget(tree_);
        tree_->reload();
        openNote(noteId, false);
        notesChanged();
        later([this, noteId, caret] {
            const auto open = current();
            if (!open || open->page->noteId() != noteId)
                return;
            if (open->page->mode() == NotePage::Mode::Preview)
                open->page->setMode(NotePage::Mode::Split);
            open->page->placeCaret(caret);
        });
    }

    void MainWindow::create(Id reference, bool child)
    {
        Store& store = vault_->store();
        if (tree_->treeId() == 0)
        {
            runCommand(Command::NewTree, 0);
            if (tree_->treeId() == 0)
                return;
        }
        const auto note = reference != 0 ? store.info(reference) : std::nullopt;
        Id created = 0;
        if (!note || note->deleted || note->treeId != tree_->treeId())
            created = store.createNote(tree_->treeId(), std::nullopt, "Untitled").id;
        else if (child)
        {
            created = store.createNote(note->treeId, note->id, "Untitled").id;
            store.setExpanded(note->id, true);
        }
        else
        {
            const auto siblings = store.children(note->treeId, note->parentId);
            const auto at = std::ranges::find_if(siblings, [&](const NoteInfo& each) { return each.id == note->id; });
            created = store.createNote(note->treeId, note->parentId, "Untitled", static_cast<int>(at - siblings.begin()) + 1).id;
        }
        side_->setCurrentWidget(tree_);
        tree_->reload();
        openNote(created, false);
        notesChanged();
        // After the refresh, which would take the focus away from the title.
        later([this] {
            if (const auto open = current())
            {
                if (open->page->mode() == NotePage::Mode::Preview)
                    open->page->setMode(NotePage::Mode::Split);
                open->page->focusTitle();
            }
        });
    }

    void MainWindow::exportTo(Id noteId, const std::filesystem::path& directory, bool asWeb)
    {
        const auto tell = [this](const std::string& header, int notes, int files, int missing, const std::filesystem::path& where, const std::string& more, const std::filesystem::path& toOpen) {
            std::string text = std::to_string(notes) + (notes == 1 ? " note" : " notes") + " and " + std::to_string(files) + (files == 1 ? " file" : " files") + " are in " + where.string() + "." + more;
            if (missing > 0)
                text += "\n" + std::to_string(missing) + " attachments are missing in the vault and could not be exported.";
            if (dialogs::confirm(*this, header, text, "Open"))
                environment_.openDocument(toOpen.string());
        };
        if (asWeb)
        {
            const auto made = exportWeb(*vault_, noteId, directory, environment_.settings.headingColors);
            tell("The web pages are ready.", made.notes, made.files, made.missing, made.directory, {}, made.index);
            return;
        }
        const auto made = exportMarkdown(*vault_, noteId, directory);
        tell("The markdown files are ready.", made.notes, made.files, made.missing, made.path,
             made.outside == 0 ? std::string() : "\n" + std::to_string(made.outside) + (made.outside == 1 ? " link leads" : " links lead") + " to no single exported note and stayed as written.",
             std::filesystem::is_directory(made.path) ? made.path : made.path.parent_path());
    }

    void MainWindow::backUp()
    {
        if (!saveAll())
            return; // the page says why
        try
        {
            std::string time = formatTime(nowMillis()); // "2026-12-24 18:05"
            std::erase(time, ':');
            std::ranges::replace(time, ' ', '-');
            const auto file = vault_->store().backUpInto(vault_->directory(), "tree-md-" + time);
            showStatus("The database is backed up.");
            dialogs::inform(*this, "The database is backed up.",
                            file.string() + "\n\nAll notes, their history, tasks and reminders are in it. The files of attachments are not; they are in " + vault_->attachmentsDirectory().string() + ".");
        }
        catch (const std::exception& failure)
        {
            dialogs::showError(*this, "The database could not be backed up.", failure.what());
        }
    }

    void MainWindow::backUpFully()
    {
        if (!saveAll())
            return;
        const std::filesystem::path before = vault_->store().setting("backup.full.folder");
        std::error_code error;
        const auto folder = dialogs::chooseFolder(*this, "Where should the backup of the whole vault be put?", std::filesystem::is_directory(before, error) ? before : std::filesystem::path());
        if (!folder)
            return;
        try
        {
            vault_->store().setSetting("backup.full.folder", folder->string());
            FullBackup backup(*vault_, FullBackup::freeFile(*vault_, *folder, nowMillis()));
            const bool done = dialogs::work(this, "The whole vault is being backed up.", [&backup](const WorkProgress& progress, const std::atomic<bool>& cancelled) { return backup.write(progress, cancelled); });
            if (!done)
            {
                showStatus("The backup was cancelled.");
                return;
            }
            showStatus("The whole vault is backed up.");
            const auto size = std::filesystem::file_size(backup.file(), error);
            std::string text = backup.file().string() + (error ? std::string() : " (" + formatSize(static_cast<std::int64_t>(size)) + ")") + "\n\nThe database and " + std::to_string(backup.attachments()) +
                               (backup.attachments() == 1 ? " attached file is" : " attached files are") + " in it, and it was read again to check it. File, Restore a full backup makes a vault of it.";
            if (backup.missing() > 0)
                text += "\n\n" + std::to_string(backup.missing()) + (backup.missing() == 1 ? " attachment has" : " attachments have") + " no file in the vault, so the backup has none either. Search, Check the vault shows which.";
            dialogs::inform(*this, "The whole vault is backed up.", text);
        }
        catch (const std::exception& failure)
        {
            dialogs::showError(*this, "The vault could not be backed up.", failure.what());
        }
    }

    void MainWindow::restoreBackup()
    {
        const auto directory = dialogs::restoreVault(this);
        if (directory && dialogs::confirm(*this, "The backup is restored.", "The vault is in " + directory->string() + ". Do you want to open it now?", "Open it") && mayClose())
            environment_.switchVault(*directory);
    }

    void MainWindow::runCommand(Command which, Id id)
    {
        Store& store = vault_->store();
        switch (which)
        {
        case Command::OpenBeside: return openBeside(id);
        case Command::Sheets: return openSheets(id);
        case Command::NewTree:
            if (const auto name = dialogs::askText(*this, "New tree", "Name:"))
            {
                tree_->showTree(store.createTree(*name).id);
                notesChanged();
            }
            return;
        case Command::Unlock:
            if (!store.hasPassword())
                showStatus("No note is encrypted.");
            else if (finishPages())
                (void)makeReadable(id);
            return;
        case Command::Lock:
            if (lockNotes())
                showStatus("The encrypted notes are locked.");
            return;
        case Command::NewTask:
        case Command::NewNoteTask:
        case Command::EditTask:
        {
            Tasks tasks(store);
            Task task;
            if (which == Command::EditTask)
            {
                const auto found = tasks.task(id);
                if (!found)
                    throw ModelError("The task does not exist any more.");
                task = *found;
            }
            else
            {
                if (tree_->treeId() == 0)
                    runCommand(Command::NewTree, 0);
                task.treeId = tree_->treeId();
                if (task.treeId == 0)
                    return;
                if (id != 0)
                    task.noteId = id;
            }
            if (const auto changed = dialogs::editTask(*this, task))
            {
                tasks.save(*changed);
                tasksChanged();
            }
            return;
        }
        case Command::DeleteTask:
        {
            Tasks tasks(store);
            if (const auto task = tasks.task(id); task && dialogs::confirm(*this, "Delete the task '" + task->title + "'?", "It cannot be brought back. A task that is done can also be ticked off.", "Delete"))
            {
                tasks.remove(id);
                tasksChanged();
            }
            return;
        }
        case Command::CreateWanted:
        case Command::CreateWantedBelow:
        {
            const auto wanted = store.wantedNote(id);
            if (!wanted || !finishPages())
                return;
            std::optional<Id> parent;
            if (const auto open = current(); open && which == Command::CreateWantedBelow)
                if (const auto shown = store.info(open->page->noteId()); shown && shown->treeId == wanted->treeId)
                    parent = shown->id;
            const auto takeAlias = askForAlias(*wanted);
            if (!takeAlias)
                return;
            const Id made = store.createWanted(id, parent, Store::AT_END, *takeAlias).id;
            if (parent)
                store.setExpanded(*parent, true);
            showCreated(made, std::nullopt);
            return;
        }
        case Command::Sources:
        {
            if (!finishPages())
                return;
            const auto note = dialogs::showSources(*this, id);
            for (const auto& each : pages_)
                each->page->refresh(); // a source may have another title now
            notesChanged();
            if (note)
                openNote(*note, false);
            return;
        }
        case Command::ShowWantedLinks:
            if (const auto wanted = store.wantedNote(id))
            {
                const auto notes = store.wantedBy(id);
                if (notes.empty())
                    showStatus("No note of this tree has a link to '" + wanted->title + "'.");
                else if (notes.size() == 1)
                    openNote(notes.front().id, false);
                else if (const auto chosen = dialogs::chooseAmong(*this, std::to_string(notes.size()) + " notes have a link to '" + wanted->title + "'. Which one do you want to see?", notes))
                    openNote(*chosen, false);
            }
            return;
        case Command::RemoveWanted:
            if (const auto wanted = store.wantedNote(id))
            {
                store.removeWanted(id);
                wanted_->refresh();
                showStatus("'" + wanted->title + "' is off the list of wanted notes.");
            }
            return;
        case Command::DailyNote:
        case Command::FromTemplate:
        {
            if (!finishPages())
                return;
            if (tree_->treeId() == 0)
                runCommand(Command::NewTree, 0);
            if (tree_->treeId() == 0)
                return;
            if (which == Command::DailyNote)
            {
                const auto day = dailyNote(*vault_, tree_->treeId(), Moment::now());
                showCreated(day.id, day.caret);
                if (!day.existed)
                    nameGiven(day.id, vault_->store().info(day.id)->title);
                return;
            }
            const auto chosen = dialogs::chooseTemplate(*this);
            if (!chosen)
                return;
            // Behind the note that is shown, as any new note.
            std::optional<Id> parent;
            int position = Store::AT_END;
            if (const auto shown = id != 0 ? store.info(id) : std::nullopt; shown && !shown->deleted && shown->treeId == tree_->treeId())
            {
                parent = shown->parentId;
                const auto siblings = store.children(shown->treeId, parent);
                position = static_cast<int>(std::ranges::find_if(siblings, [&](const NoteInfo& each) { return each.id == shown->id; }) - siblings.begin()) + 1;
            }
            const auto made = createFromTemplate(*vault_, chosen->templateId, tree_->treeId(), parent, chosen->title, position, Moment::now());
            showCreated(made.id, made.caret);
            nameGiven(made.id, vault_->store().info(made.id)->title);
            return;
        }
        case Command::RenameTree:
        {
            const auto tree = store.tree(id);
            if (!tree)
                return;
            if (const auto name = dialogs::askText(*this, "Rename the tree", "Name:", tree->name))
            {
                store.renameTree(tree->id, *name);
                notesChanged();
            }
            return;
        }
        case Command::MoveTreeUp:
        case Command::MoveTreeDown:
        {
            const auto trees = store.trees();
            const auto at = std::ranges::find_if(trees, [&](const Tree& each) { return each.id == id; });
            const auto to = (at - trees.begin()) + (which == Command::MoveTreeUp ? -1 : 1);
            if (at == trees.end() || to < 0 || to >= static_cast<std::ptrdiff_t>(trees.size()))
                return;
            store.moveTree(at->id, static_cast<int>(to));
            notesChanged();
            return;
        }
        case Command::DeleteTree:
        {
            const auto tree = store.tree(id);
            if (!tree)
                return;
            if (!finishPages())
                return; // the status line tells what cannot be stored
            const auto count = store.treeNotes(tree->id).size();
            const int filled = sheet::sheetsWithContent(store, tree->id);
            const std::string sheets = filled == 0 ? "" : filled == 1 ? " and its sheet" : " and its " + std::to_string(filled) + " sheets";
            if (!dialogs::confirm(*this, "Delete the tree '" + tree->name + "'?",
                                  "Its " + std::to_string(count) + (count == 1 ? " note" : " notes") + " with all attachments, its notes in the trash" + sheets + " are removed for good. This cannot be undone.", "Delete"))
                return;
            vault_->deleteTree(tree->id);
            notesChanged();
            return;
        }
        default: break;
        }

        if (which == Command::NewSibling || which == Command::NewChild)
            return create(id, which == Command::NewChild);
        const auto note = id != 0 ? store.info(id) : std::nullopt;
        if (!note || note->deleted)
            return;
        const bool moves = which == Command::MoveUp || which == Command::MoveDown || which == Command::Indent || which == Command::Outdent;
        if (moves && note->treeId != tree_->treeId())
            return; // the tree at the left shows another tree, so nobody would see what moves
        switch (which)
        {
        case Command::OpenInNewTab:
            if (const auto shown = current(); shown && shown->page->noteId() == id)
                showStatus("'" + note->title + "' is open in this tab already.");
            else
                openNote(id, true);
            return;
        case Command::Duplicate:
        {
            // What is written but not saved yet belongs to the copy, too.
            if (!finishPages() || (note->isEncrypted && !makeReadable(id)))
                return;
            if (const auto parent = note->parentId ? store.info(*note->parentId) : std::nullopt; parent && parent->isProtected)
                throw ModelError("The note '" + parent->title + "' is protected, so no note can be added below it.");
            const auto choice = dialogs::askCopy(*this, *store.info(id));
            if (!choice)
                return;
            const auto created = duplicateNote(*vault_, id, choice->title, choice->withDetails);
            showCreated(created.id, std::nullopt);
            nameGiven(created.id, store.info(created.id)->title);
            showStatus("This is the copy of '" + store.info(id)->title + "'.");
            return;
        }
        case Command::Rename:
            openNote(id, false);
            if (const auto page = current())
                page->page->focusTitle();
            return;
        case Command::Trash:
            store.requireWritable(id);
            if (note->childCount > 0 && !dialogs::confirm(*this, "Move '" + note->title + "' to the trash?", "The notes below it go with it. They can be restored from the trash.", "Move to the trash"))
                return;
            if (!finishPages())
                return;
            store.trashNote(id);
            showStatus("'" + note->title + "' is in the trash (File, Trash…).");
            break;
        case Command::MoveUp: store.moveAmongSiblings(id, -1); break;
        case Command::MoveDown: store.moveAmongSiblings(id, 1); break;
        case Command::Indent: store.indentNote(id); break;
        case Command::Outdent: store.outdentNote(id); break;
        case Command::MoveTo:
            if (const auto destination = dialogs::chooseDestination(*this, *note))
            {
                store.moveNote(id, destination->treeId, destination->parentId);
                if (destination->parentId)
                    store.setExpanded(*destination->parentId, true);
                tree_->showTree(destination->treeId);
            }
            break;
        case Command::ToggleFavorite: store.setFavorite(id, !note->favorite); break;
        case Command::Appearance:
        {
            if (!finishPages())
                return;
            store.requireWritable(id);
            dialogs::NoteLook present;
            for (const auto& property : store.properties(id))
                if (Store::isLook(property.key))
                    (foldCase(property.key) == "icon" ? present.icon : present.color) = property.value;
            const auto look = dialogs::chooseLook(*this, note->title, present);
            if (!look)
                return;
            store.setLook(id, look->icon, look->color);
            break;
        }
        case Command::NewReminder:
            if (const auto choice = dialogs::askReminder(*this, note->title))
            {
                Tasks tasks(store);
                const Id reminder = tasks.remind(id, choice->days, choice->text, nowMillis());
                showStatus("'" + note->title + "' comes back to mind on " + formatTime(tasks.reminder(reminder)->dueAt) + ".");
                tasksChanged();
            }
            return;
        case Command::ExportWeb:
        case Command::ExportMarkdown:
        {
            if (!finishPages())
                return;
            const auto directory = dialogs::chooseFolder(*this, which == Command::ExportWeb ? "Where should the folder with the web pages go?" : "Where should the markdown files go?");
            if (directory)
                exportTo(id, *directory, which == Command::ExportWeb);
            return;
        }
        case Command::History:
        {
            if (!finishPages())
                return;
            if (note->isEncrypted && !makeReadable(id))
                return;
            const auto version = dialogs::showHistory(*this, *note);
            if (!version)
                return;
            store.restoreVersion(*version);
            showStatus(environment_.settings.historyCount > 0 ? "The version is back. The state before is in the history too." : "The version is back.");
            for (const auto& each : pages_)
                each->page->refresh();
            break;
        }
        case Command::ToggleProtected:
        {
            if (!finishPages())
                return;
            const bool protect = !note->isProtected;
            bool descendants = false;
            if (const int count = store.descendantCount(id); count > 0)
            {
                const auto answer = dialogs::askWithDescendants(*this, protect ? "Protect '" + note->title + "'?" : "Take the protection of '" + note->title + "' away?",
                                                                protect ? "A protected note cannot be changed or deleted. Should the notes below it be protected too?"
                                                                        : "Should the notes below it be changeable again too?",
                                                                count);
                if (!answer)
                    break; // the button has switched itself already; the refresh puts it right
                descendants = *answer;
            }
            vault_->setProtected(id, protect, descendants);
            showStatus(protect ? "Protected." : "Not protected any more.");
            break;
        }
        case Command::ToggleEncrypted: toggleEncrypted(*note); return;
        case Command::CopyLink:
            copyToClipboard(store.linkTo(id));
            showStatus("The link " + store.linkTo(id) + " is in the clipboard.");
            return;
        default: return;
        }
        notesChanged();
    }

    void MainWindow::chooseVault()
    {
        dialogs::Box dialog(dialogs::owner(*this), "Vaults", "Which vault do you want to open?");
        dialog.addCancel();
        std::optional<std::filesystem::path> directory;
        auto* chooser = new VaultChooser(environment_.knownVaults(), {[&](const std::filesystem::path& chosen) {
                                                                          directory = chosen;
                                                                          dialog.accept();
                                                                      },
                                                                      environment_.forgetVault});
        dialog.setContent(chooser);
        ui::later(chooser, [chooser] { chooser->focus(); });
        (void)dialog.wait();
        if (directory && mayClose())
            environment_.switchVault(*directory);
    }
}
