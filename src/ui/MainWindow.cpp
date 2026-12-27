#include "core/Help.hpp"
#include "core/Platform.hpp"
#include "ui/MainWindow.hpp"

#include <algorithm>

#include "core/Backup.hpp"
#include "core/Connections.hpp"
#include "core/Inbox.hpp"
#include "core/MarkdownExport.hpp"
#include "core/Templates.hpp"
#include "core/WebExport.hpp"
#include "ui/Dialogs.hpp"
#include "ui/Emoji.hpp"
#include "ui/PictureViewer.hpp"
#include "ui/VaultChooser.hpp"

namespace treemd::ui
{
    namespace
    {
        std::shared_ptr<MenuItem> item(const std::string& text, const char* keys, std::function<void()> action)
        {
            auto result = std::make_shared<MenuItem>(text);
            if (*keys != 0)
                result->setAccelerator(KeyCombination::valueOf(keys));
            result->setOnAction([action = std::move(action)] { action(); });
            return result;
        }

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

        /// The number on a key, or 0.
        int digit(const KeyCode& code)
        {
            const std::string name(code.getName());
            return !name.empty() && name.back() >= '0' && name.back() <= '9' ? name.back() - '0' : 0;
        }

        NotePage::Mode modeOf(int number) { return number == 0 ? NotePage::Mode::Edit : number == 2 ? NotePage::Mode::Preview : NotePage::Mode::Split; }
    }

    MainWindow::MainWindow(stage::Stage& stage, std::unique_ptr<Vault> vault, Environment environment) : stage_(stage), vault_(std::move(vault)), environment_(std::move(environment))
    {
        loadEmojiFont();
        applyScale(environment_.settings);
        vault_->store().setHistoryRules(environment_.settings.historyMinutes, environment_.settings.historyCount);
        environment_.spelling->use(environment_.settings.spelling);
        build();
        // CNAUI gives a popup the style sheets of its window whenever it opens, but never takes back those of the time
        // before. A menu that was open in the dark look would stay dark.
        windows_ = stage::Window::getWindows().addListener([this](const collections::ListChangeListener<stage::Window*>::Change&) {
            const std::string present = stylesheet(environment_.settings);
            for (stage::Window* window : std::vector<stage::Window*>(stage::Window::getWindows().asVector()))
                if (const auto scene = window->getScene(); scene && scene->getStylesheets().contains(present) && scene->getStylesheets().size() > 1)
                    for (const std::string& sheet : std::vector<std::string>(scene->getStylesheets().asVector()))
                        if (sheet != present && startsWith(sheet, STYLESHEET_PREFIX))
                            scene->getStylesheets().remove(sheet);
        });
    }

    MainWindow::~MainWindow()
    {
        retire();
        for (const auto& open : pages_)
            open->page->close();
        messageTimer_.stop();
        dueTimer_.stop();
        inboxTimer_.stop();
        tabSelection_.clear();
        windows_.unsubscribe();
        keys_.clear();
    }

    void MainWindow::build()
    {
        tree_ = std::make_shared<NoteTree>(*this);
        search_ = std::make_shared<SearchPanel>(*this);
        favorites_ = std::make_shared<FavoritesPanel>(*this);
        tags_ = std::make_shared<TagsPanel>(*this);
        searchTab_ = std::make_shared<Tab>("Search", search_);
        tasks_ = std::make_shared<TasksPanel>(*this, [this] { return tree_->treeId(); });
        tasksTab_ = std::make_shared<Tab>("Tasks", tasks_);
        wanted_ = std::make_shared<WantedPanel>(*this, [this] { return tree_->treeId(); });
        wantedTab_ = std::make_shared<Tab>("Wanted", wanted_);
        tree_->setOnTreeShown([this] { wanted_->refresh(); });
        side_ = std::make_shared<TabPane>(std::make_shared<Tab>("Notes", tree_), searchTab_, std::make_shared<Tab>("★", favorites_), std::make_shared<Tab>("Tags", tags_), tasksTab_, wantedTab_);
        side_->setTabClosingPolicy(TabPane::TabClosingPolicy::UNAVAILABLE);
        side_->setMinWidth(180);
        side_->getStyleClass().add("side-tabs");

        panes_ = {makePane(), makePane()};
        tabs_ = panes_[0];
        noNote_ = styledLabel("No note is open. Choose one at the left, or press Ctrl+P.", "dim");
        center_ = std::make_shared<StackPane>(panes_[0], noNote_);

        crumbs_ = std::make_shared<Breadcrumbs>(*this, [this] { go(-1); }, [this] { go(1); }, [this](Id treeId) {
            tree_->showTree(treeId);
            side_->getSelectionModel()->select(0);
        });

        split_ = std::make_shared<SplitPane>(side_, center_);
        SplitPane::setResizableWithParent(*side_, false);
        split_->setDividerPositions(0.22);

        message_ = styledLabel("", "dim");
        state_ = styledLabel("", "dim");
        counts_ = styledLabel("", "dim");
        newVersion_ = std::make_shared<Button>();
        newVersion_->getStyleClass().add("link-button");
        newVersion_->setMinWidth(Region::USE_PREF_SIZE);
        newVersion_->setVisible(false);
        newVersion_->setManaged(false);
        newVersion_->setOnAction([this] {
            later([this] {
                if (newRelease_)
                    showUpdate(*newRelease_);
            });
        });
        auto status = std::make_shared<HBox>(message_, spring(), newVersion_, state_, counts_);
        status->getStyleClass().add("status-bar");
        messageTimer_.setOnFinished([this] { message_->setText(""); });

        root_ = std::make_shared<BorderPane>();
        const auto badge = [this](const std::string& style) {
            auto button = toolButton("", "Show the tasks (F9)", [this] { showTasks(); });
            button->getStyleClass().setAll(std::vector<std::string>{style});
            button->setMinWidth(Region::USE_PREF_SIZE);
            return button;
        };
        overdueBadge_ = badge("overdue-badge");
        todayBadge_ = badge("today-badge");
        HBox::setHgrow(crumbs_, Priority::ALWAYS);
        auto path = std::make_shared<HBox>(6.0, crumbs_, todayBadge_, overdueBadge_);
        path->getStyleClass().add("path-line");
        path->setAlignment(Pos::CENTER_LEFT);
        reminders_ = std::make_shared<ReminderBar>(*this);
        root_->setTop(std::make_shared<VBox>(buildMenu(), path, reminders_));
        root_->setCenter(split_);
        root_->setBottom(status);
        tree_->reload();
        favorites_->refresh();
        tags_->refresh();
        checkDue();
        lookForUpdateIfDue();
        dueTimer_.setOnFinished([this] {
            checkDue();
            lookForUpdateIfDue();
            backUpIfDue();
            if (dialogs::isOpen())
                lastInput_ = nowMillis(); // the user is busy there
            else if (environment_.settings.lockMinutes > 0 && nowMillis() - lastInput_ > environment_.settings.lockMinutes * 60'000LL && vault_->store().isUnlocked() && lockNotes())
                showStatus("The encrypted notes are locked again.");
            dueTimer_.playFromStart();
        });
        dueTimer_.playFromStart();
        inboxTimer_.setOnFinished([this] {
            takeIdeas();
            inboxTimer_.playFromStart();
        });
        inboxTimer_.playFromStart();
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
            side_->getSelectionModel()->select(0);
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
        if (platform::IN_BROWSER || !environment_.settings.updates || now < nextUpdateCheck_ || environment_.settings.updatesChecked == static_cast<int>(now / 86'400'000))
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
                newVersion_->setText("Version " + newRelease_->version + " is there");
                newVersion_->setVisible(true);
                newVersion_->setManaged(true);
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
            updateCheck_ = update::start(update::LATEST, [](std::function<void()> action) { application::Platform::runLater(std::move(action)); }, answered);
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
        side_->getSelectionModel()->select(tasksTab_);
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

        const auto count = [](const std::shared_ptr<Button>& badge, std::size_t number, const std::string& text) {
            badge->setText(text);
            badge->setVisible(number > 0);
            badge->setManaged(number > 0);
        };
        const auto open = tasks.all(false);
        const auto now = static_cast<std::size_t>(std::ranges::count_if(open, [&](const Task& task) { return task.deadline == day; }));
        count(overdueBadge_, overdue.size(), std::to_string(overdue.size()) + (overdue.size() == 1 ? " task overdue" : " tasks overdue"));
        count(todayBadge_, now, std::to_string(now) + " due today");
        tasksTab_->setText(overdue.empty() ? "Tasks" : "Tasks (" + std::to_string(overdue.size()) + ")");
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
        if (environment_.settings.notifications && environment_.notify && !starting && !stage_.isFocused())
            environment_.notify(news.size() == 1 ? std::string(APP_NAME) : std::string(APP_NAME) + ": " + std::to_string(news.size()) + " things to look at", join(news, "\n"));
    }

    std::shared_ptr<MenuBar> MainWindow::buildMenu()
    {
        const auto run = [this](Command which) { return [this, which] { command(which); }; };
        const auto separator = [] { return std::make_shared<SeparatorMenuItem>(); };
        const auto menu = [](const std::string& name, std::vector<std::shared_ptr<MenuItem>> items) {
            auto result = std::make_shared<Menu>(name);
            std::erase(items, nullptr); // what is not offered here
            result->getItems().addAll(std::move(items));
            return result;
        };
        auto file = menu("_File", {item("New note", "Shortcut+N", run(Command::NewSibling)), item("New note below", "Shortcut+Shift+N", run(Command::NewChild)), item("Note of today", "Shortcut+Shift+D", run(Command::DailyNote)),
                                   item("Quick note for the Inbox…", "Shortcut+Shift+A", [this] { later([this] { quickNote(); }); }), item("New note from a template…", "Shortcut+Shift+U", run(Command::FromTemplate)), item("New tree…", "", run(Command::NewTree)),
                                   separator(), item("Save", "Shortcut+S",
                                                     [this] {
                                                         if (saveAll())
                                                             showStatus("Saved.");
                                                     }),
                                   item("Close tab", "Shortcut+W",
                                        [this] {
                                            if (const auto tab = tabs_->getSelectionModel()->getSelectedItem())
                                                closeTab(tab);
                                        }),
                                   separator(), item("Back up the database", "", [this] { backUp(); }), item("Back up the whole vault…", "", [this] { later([this] { backUpFully(); }); }),
                                   item("Restore a full backup…", "", [this] { later([this] { restoreBackup(); }); }), platform::IN_BROWSER ? nullptr : item("Import from Memory Galaxy…", "", [this] { later([this] { importFromMemoryGalaxy(); }); }), item("Open another vault…", "", [this] { chooseVault(); }), platform::IN_BROWSER ? nullptr : item("Show the folder of the vault", "", [this] { openExternally(vault_->directory().string()); }),
                                   item("Trash…", "",
                                        [this] {
                                            if (dialogs::showTrash(*this))
                                                notesChanged();
                                        }),
                                   item("Settings…", "Shortcut+COMMA", [this] { dialogs::showSettings(*this); }),
                                   item("Internal API…", "", [this] { later([this] { showApiConsole(); }); }),
                                   separator(), item("Quit", "Shortcut+Q",
                                                     [this] {
                                                         if (mayClose())
                                                             application::Platform::exit();
                                                     })});
        // It says what it does to the note that it is for; see command().
        auto protect = item("Protect", "Shortcut+Shift+P", run(Command::ToggleProtected));
        auto noteMenu = menu("_Note", {item("Open by title…", "Shortcut+P",
                                            [this] {
                                                if (const auto id = chooseNote("Open a note"))
                                                    openNote(*id, false);
                                            }),
                                       item("Recently opened…", "Shortcut+J", [this] { later([this] { chooseRecent(); }); }),
                                       item("Wanted notes", "", [this] {
                                           side_->getSelectionModel()->select(wantedTab_);
                                           later([this] { wanted_->focusField(); });
                                       }),
                                       item("Sources…", "Shift+F9", run(Command::Sources)),
                                       separator(), item("Rename", "F2", run(Command::Rename)), item("Duplicate…", "Shift+F2", run(Command::Duplicate)), item("Icon and colour…", "", run(Command::Appearance)), item("Favourite", "Shortcut+D", run(Command::ToggleFavorite)), item("Copy link", "Shortcut+Shift+L", run(Command::CopyLink)),
                                       item("Export as web pages…", "Shortcut+Shift+E", run(Command::ExportWeb)), item("Export as markdown files…", "Shortcut+Shift+K", run(Command::ExportMarkdown)), item("History…", "Shortcut+Shift+H", run(Command::History)), protect,
                                       menu("Encryption", {item("Encrypted", "Shortcut+Shift+X", run(Command::ToggleEncrypted)), item("Unlock the encrypted notes…", "", run(Command::Unlock)),
                                                           item("Lock them now", "", run(Command::Lock)), item("Change the password…", "", [this] { later([this] { dialogs::changePassword(*this); }); }),
                                                           item("Password forgotten…", "", [this] { later([this] {
                                                                    if (finishPages() && dialogs::replacePassword(*this))
                                                                        reloadEncrypted();
                                                                }); })}),
                                       separator(), item("Move up", "", run(Command::MoveUp)), item("Move down", "", run(Command::MoveDown)), item("Move one level up", "", run(Command::Outdent)),
                                       item("Move below the note before", "", run(Command::Indent)), item("Move to…", "F7", run(Command::MoveTo)), separator(), item("Delete", "", run(Command::Trash))});
        noteMenu->setOnShowing([this, protect](event::Event&) {
            const auto open = current();
            const auto note = vault_->store().info(open ? open->page->noteId() : tree_->selected().value_or(0));
            protect->setText(note && note->isProtected ? "Unprotect" : "Protect");
        });
        auto tasks = menu("_Tasks", {item("New task…", "Shortcut+F9", run(Command::NewTask)), item("New task for this note…", "", run(Command::NewNoteTask)),
                                     item("Remind me of this note…", "Shortcut+Shift+Y", run(Command::NewReminder)), separator(), item("Show the tasks and reminders", "F9", [this] { showTasks(); }),
                                     item("Calendar…", "Shortcut+Shift+C", [this] { later([this] { showCalendar(); }); })});
        auto search = menu("_Search", {item("Go to a heading…", "Shortcut+Shift+O",
                                            [this] {
                                                if (const auto open = current())
                                                    open->page->chooseHeading();
                                            }),
                                       item("Find in the note", "Shortcut+F",
                                            [this] {
                                                if (const auto open = current())
                                                    open->page->showFind();
                                            }),
                                       item("Search all notes", "Shortcut+Shift+F",
                                            [this] {
                                                side_->getSelectionModel()->select(searchTab_);
                                                later([this] { search_->focusField(); });
                                            }),
                                       item("Search with conditions…", "Shift+F3",
                                            [this] {
                                                side_->getSelectionModel()->select(searchTab_);
                                                later([this] { search_->compose(); });
                                            }),
                                       item("Next spelling mistake", "Shift+F7",
                                            [this] {
                                                if (const auto open = current())
                                                    open->page->nextMistake();
                                            }),
                                       separator(), item("Graph of notes…", "Shortcut+Shift+W",
                                                         [this] {
                                                             later([this] {
                                                                 const auto open = current();
                                                                 if (!finishPages())
                                                                     return;
                                                                 if (const auto chosen = dialogs::showGraph(*this, open ? open->page->noteId() : 0, tree_->treeId()))
                                                                     openNote(*chosen, false);
                                                             });
                                                         }),
                                       item("Replace in many notes…", "Shortcut+R",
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
        auto headings = menu("Heading", {format("Next level", "Shortcut+H", Format::NextHeading), separator(), format("Heading 1", "Shortcut+1", Format::Heading1), format("Heading 2", "Shortcut+2", Format::Heading2),
                                         format("Heading 3", "Shortcut+3", Format::Heading3), format("Heading 4", "Shortcut+4", Format::Heading4), format("Heading 5", "Shortcut+5", Format::Heading5),
                                         format("Heading 6", "Shortcut+6", Format::Heading6), format("No heading", "Shortcut+0", Format::NoHeading)});
        using edit::TableAction;
        const auto table = [this](const std::string& text, const char* keys, TableAction action) {
            return item(text, keys, [this, action] {
                if (const auto open = current())
                    open->page->editTable(action);
            });
        };
        auto tables = menu("Table", {format("New table", "Shortcut+Shift+T", Format::Table), format("From the clipboard", "", Format::TableFromClipboard), format("From a CSV file…", "", Format::TableFromFile),
                                     format("Table of notes", "", Format::TableOfNotes),
                                     table("Put the columns below each other", "", TableAction::Align), separator(),
                                     table("Row above", "", TableAction::RowAbove), table("Row below", "Shortcut+ENTER", TableAction::RowBelow), table("Move the row up", "", TableAction::MoveRowUp),
                                     table("Move the row down", "", TableAction::MoveRowDown), table("Delete the row", "", TableAction::DeleteRow), separator(),
                                     table("Column to the left", "", TableAction::ColumnLeft), table("Column to the right", "", TableAction::ColumnRight), table("Move the column left", "", TableAction::MoveColumnLeft),
                                     table("Move the column right", "", TableAction::MoveColumnRight), table("Delete the column", "", TableAction::DeleteColumn), separator(),
                                     table("Align left", "", TableAction::AlignLeft), table("Centre", "", TableAction::AlignCenter), table("Align right", "", TableAction::AlignRight)});
        auto formats = menu("F_ormat", {format("Bold", "Shortcut+B", Format::Bold), format("Italic", "Shortcut+I", Format::Italic), format("Strikethrough", "Shortcut+Shift+S", Format::Strikethrough),
                                        format("Code", "Shortcut+M", Format::Code), headings, separator(), format("Bullet list", "Shortcut+U", Format::BulletList),
                                        format("Numbered list", "Shortcut+O", Format::NumberedList), format("Task list", "Shortcut+T", Format::TaskList), format("Quotation", "Shortcut+Shift+Q", Format::Quote), separator(),
                                        format("Link to an address", "Shortcut+K", Format::Link), format("Link to a note…", "Shortcut+L", Format::NoteLink), format("Attachment…", "Shortcut+Shift+I", Format::Attachment),
                                        separator(), format("Code block", "Shortcut+Shift+M", Format::CodeBlock),
                                        item("Run the code block", "F5",
                                             [this] {
                                                 if (const auto open = current())
                                                     open->page->runBlock();
                                             }), tables, format("Horizontal line", "Shortcut+Shift+R", Format::Rule)});
        const auto claude = [this](const std::string& text, const char* keys, std::function<void(NotePage&)> action) {
            return item(text, keys, [this, action = std::move(action)] {
                if (const auto open = current())
                    action(*open->page);
            });
        };
        auto intelligence = menu("_AI", {item("Ask Claude about your notes…", "F12", [this] { later([this] { showTalk(); }); }), separator(),
                                         claude("Write a new text here…", "Shortcut+G", [](NotePage& page) { page.writeWithClaude(); }), separator(),
                                         claude("Correct the selected text", "Shortcut+Shift+G", [](NotePage& page) { page.askClaude(false); }),
                                         claude("Own instruction for the selected text…", "Shortcut+Shift+J", [](NotePage& page) { page.askClaude(true); }), separator(),
                                         item("Settings of Claude…", "", [this] { dialogs::showSettings(*this, "Claude"); })});
        std::vector<std::shared_ptr<MenuItem>> sizes;
        for (const int percent : {80, 90, 100, 110, 125, 150, 175, 200, 250})
            sizes.push_back(item(std::to_string(percent) + " %", "", [this, percent] {
                Settings settings = environment_.settings;
                settings.scale = percent;
                setSettings(settings);
            }));
        auto view = menu("_View", {item("Source, split, preview", "Shortcut+E", [this] { cycleMode(); }), item("Show the note at the other side", "Shortcut+Shift+B", run(Command::OpenBeside)),
                                   item("Tree or text", "F6",
                                        [this] {
                                            const auto open = current();
                                            if (!tree_->isFocusWithin() || !open)
                                            {
                                                side_->getSelectionModel()->select(0);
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
                                   separator(), item("Larger letters", "Shortcut+PLUS", [this] { zoom(1); }), item("Smaller letters", "Shortcut+MINUS", [this] { zoom(-1); }),
                                   item("Letters of the usual size", "", [this] { zoom(0); }), separator(),
                                   menu("Size of the whole interface", sizes), item("Light or dark", "F8",
                                        [this] {
                                            Settings settings = environment_.settings;
                                            settings.dark = !settings.dark;
                                            setSettings(settings);
                                        }),
                                   item("Full screen", "F11", [this] { stage_.setFullScreen(!stage_.isFullScreen()); })});
        auto help = menu("_Help", {item("Keys", "F1", [this] { dialogs::showHelp(*this); }),
                                   item("Make the help tree 'Tree MD'…", "", [this] { later([this] { makeHelpTree(); }); }),
                                   item("Look for a new version…", "", [this] { later([this] { lookForUpdate(true); }); }),
                                   item("About Tree MD", "", [this] {
                                       dialogs::inform(*this, std::string(APP_NAME) + " " + appVersion(), "Markdown notes in trees.\n\nThis vault: " + vault_->directory().string());
                                   })});
        return std::make_shared<MenuBar>(file, noteMenu, formats, buildSheetMenu(), intelligence, tasks, search, view, help);
    }

    void MainWindow::installKeys(scene::Scene& scene)
    {
        lastInput_ = nowMillis();
        const auto active = [this](const auto&) { lastInput_ = nowMillis(); };
        keys_.emplace_back(scene.addEventFilter(KeyEvent::KEY_PRESSED, active));
        keys_.emplace_back(scene.addEventFilter(MouseEvent::MOUSE_PRESSED, active));
        keys_.emplace_back(scene.addEventFilter(scene::input::ScrollEvent::SCROLL, active));
        // A text field takes these for select all, copy, cut and redo even with Shift, so the menu has to come first.
        keys_.emplace_back(scene.addEventFilter(KeyEvent::KEY_PRESSED, [&scene](KeyEvent& event) {
            const KeyCode code = event.getCode();
            if (!event.isShortcutDown() || !event.isShiftDown() || event.isAltDown() || (code != KeyCode::A && code != KeyCode::C && code != KeyCode::X && code != KeyCode::Y))
                return;
            std::function<void()> action;
            for (const auto& [keys, run] : scene.getAccelerators())
                if (keys.match(event))
                    action = run;
            if (!action)
                return;
            event.consume();
            action();
        }));
        keys_.emplace_back(scene.addEventFilter(KeyEvent::KEY_PRESSED, [this](KeyEvent& event) {
            const KeyCode code = event.getCode();
            // Plus and minus are at different places on different keyboards.
            if (event.isShortcutDown() && !event.isAltDown() && (code == KeyCode::EQUALS || code == KeyCode::PLUS || code == KeyCode::ADD))
                zoom(1);
            else if (event.isShortcutDown() && !event.isAltDown() && (code == KeyCode::MINUS || code == KeyCode::SUBTRACT))
                zoom(-1);
            else if (event.isControlDown() && !event.isAltDown() && code == KeyCode::TAB)
                selectTab(event.isShiftDown() ? -1 : 1);
            else if (event.isAltDown() && !event.isControlDown() && !event.isShiftDown() && !event.isMetaDown())
            {
                if (const auto book = currentBook(); book && !code.isDigitKey() && book->page->isFocusWithin())
                    return; // no note is moved from a sheet
                if (code == KeyCode::UP)
                    command(Command::MoveUp);
                else if (code == KeyCode::DOWN)
                    command(Command::MoveDown);
                else if (code == KeyCode::LEFT || code == KeyCode::RIGHT)
                {
                    const bool left = code == KeyCode::LEFT;
                    if (tree_->isFocusWithin())
                        command(left ? Command::Outdent : Command::Indent);
                    else
                        go(left ? -1 : 1);
                }
                else if (code.isDigitKey() && digit(code) >= 1)
                {
                    if (digit(code) <= tabs_->getTabs().size())
                        tabs_->getSelectionModel()->select(digit(code) - 1);
                }
                else
                    return;
            }
            else
                return;
            event.consume();
        }));
    }

    // --- the two sides ---------------------------------------------------------------------------------------------

    std::shared_ptr<TabPane> MainWindow::makePane()
    {
        auto pane = std::make_shared<TabPane>();
        pane->getStyleClass().add("notes-side");
        pane->setTabClosingPolicy(TabPane::TabClosingPolicy::ALL_TABS);
        pane->setTabDragPolicy(TabPane::TabDragPolicy::REORDER);
        pane->setMinWidth(px(160));
        const std::weak_ptr<TabPane> weak = pane;
        tabSelection_.emplace_back(pane->getSelectionModel()->selectedItemProperty().addListener([this, weak](const auto&, const std::shared_ptr<Tab>&, const std::shared_ptr<Tab>& tab) {
            if (weak.lock() == tabs_)
                currentChanged();
            else if (const auto open = pageOf(tab); open && !restoring_)
                open->page->refresh();
        }));
        const auto use = [this, weak](const auto&) {
            if (const auto used = weak.lock())
                activate(used);
        };
        tabSelection_.emplace_back(pane->addEventFilter(MouseEvent::MOUSE_PRESSED, use));
        tabSelection_.emplace_back(pane->addEventFilter(KeyEvent::KEY_PRESSED, use)); // the focus may have come with Tab
        return pane;
    }

    std::shared_ptr<TabPane> MainWindow::paneOf(const std::shared_ptr<Tab>& tab) const { return panes_[1]->getTabs().contains(tab) ? panes_[1] : panes_[0]; }

    void MainWindow::activate(const std::shared_ptr<TabPane>& pane)
    {
        if (pane == tabs_ || pane->getTabs().isEmpty())
            return;
        tabs_ = pane;
        arrangeSides();
        currentChanged(false);
    }

    void MainWindow::arrangeSides()
    {
        if (panes_[0]->getTabs().isEmpty() && isDivided())
            std::swap(panes_[0], panes_[1]); // what is left is at the left
        if (tabs_->getTabs().isEmpty())
            tabs_ = panes_[0];
        const bool divided = isDivided();
        // The parts of a split pane of CNAUI cannot be taken away while it is shown, so it is made when it is needed.
        if (divided && !sides_)
        {
            for (const auto& open : pages_)
                open->page->setDetailsShown(false); // there is little room now; F4 shows them
            center_->getChildren().remove(panes_[0]);
            sides_ = std::make_shared<SplitPane>(panes_[0], panes_[1]);
            sides_->setDividerPositions(divider_);
            center_->getChildren().add(0, sides_);
        }
        else if (!divided && sides_)
        {
            keepDivider();
            center_->getChildren().remove(sides_);
            const auto before = std::exchange(sides_, nullptr);
            for (const auto& pane : panes_)
                if (auto* const parent = dynamic_cast<Pane*>(pane->getParent()))
                    parent->getChildren().remove(pane);
            center_->getChildren().add(0, panes_[0]);
            for (const auto& open : pages_)
                open->page->setDetailsShown(details_);
            application::Platform::runLater([before] {}); // its divider may be what is held with the mouse
        }
        for (const auto& pane : panes_)
        {
            auto& classes = pane->getStyleClass();
            const bool marked = divided && pane == tabs_;
            if (marked != classes.contains("active-side"))
                marked ? (void)classes.add("active-side") : (void)classes.remove(std::string("active-side"));
        }
        noNote_->setVisible(pages_.empty() && books_.empty());
    }

    void MainWindow::keepDivider()
    {
        if (!sides_)
            return;
        if (const auto positions = sides_->getDividerPositions(); !positions.empty())
            divider_ = positions.front();
    }

    std::vector<MainWindow::OpenPagePtr> MainWindow::visiblePages() const
    {
        std::vector<OpenPagePtr> shown;
        for (const auto& pane : {tabs_, tabs_ == panes_[0] ? panes_[1] : panes_[0]})
            if (const auto open = pageOf(pane->getSelectionModel()->getSelectedItem()))
                shown.push_back(open);
        return shown;
    }

    void MainWindow::showPage(const OpenPagePtr& open)
    {
        const auto before = current();
        const auto pane = paneOf(open->tab);
        restoring_ = true; // once is enough, at the end
        activate(pane);
        pane->getSelectionModel()->select(open->tab);
        restoring_ = false;
        arrangeSides();
        currentChanged(open != before);
    }

    void MainWindow::openBeside(Id noteId)
    {
        const auto note = vault_->store().info(noteId);
        if (!note || note->deleted)
            return;
        const auto target = tabs_ == panes_[0] ? panes_[1] : panes_[0];
        const auto found = std::ranges::find_if(pages_, [&](const OpenPagePtr& open) { return open->page->noteId() == noteId; });
        if (found == pages_.end())
        {
            const bool first = target->getTabs().isEmpty();
            const auto open = addPage(noteId, target);
            if (first && !tabs_->getTabs().isEmpty())
            {
                // Half of the window has little room, and mostly the note is only read there.
                open->page->setMode(NotePage::Mode::Preview);
                if (const auto shown = current())
                    details_ = shown->page->isDetailsShown();
            }
            return showPage(open);
        }
        const auto open = *found;
        const auto from = paneOf(open->tab);
        if (from == target)
            return showPage(open);
        if (from->getTabs().size() == 1 && target->getTabs().isEmpty())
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
        restoring_ = true;
        from->getTabs().remove(open->tab);
        target->getTabs().add(open->tab);
        restoring_ = false;
        showPage(open);
    }

    // --- pages ---------------------------------------------------------------------------------------------------

    MainWindow::OpenPagePtr MainWindow::pageOf(const std::shared_ptr<Tab>& tab) const
    {
        const auto found = std::ranges::find_if(pages_, [&](const OpenPagePtr& open) { return open->tab == tab; });
        return found != pages_.end() ? *found : nullptr;
    }

    MainWindow::OpenPagePtr MainWindow::current() const { return pageOf(tabs_->getSelectionModel()->getSelectedItem()); }

    NotePage* MainWindow::currentPage() const
    {
        const auto open = current();
        return open ? open->page.get() : nullptr;
    }

    MainWindow::OpenPagePtr MainWindow::addPage(Id noteId, const std::shared_ptr<TabPane>& pane)
    {
        auto before = pageOf(pane->getSelectionModel()->getSelectedItem());
        if (!before && !restoring_)
            before = current();
        auto open = std::make_shared<OpenPage>();
        open->page = std::make_shared<NotePage>(*this, noteId);
        if (before)
        {
            mode_ = before->page->mode();
            if (!isDivided())
                details_ = before->page->isDetailsShown();
        }
        open->page->setMode(mode_);
        open->page->setDetailsShown(details_ && !isDivided());
        open->tab = std::make_shared<Tab>("", open->page);
        open->history = {vault_->store().info(noteId)->uuid};
        const std::weak_ptr<Tab> weak = open->tab;
        prepareTab(open->tab, [this, weak] {
            const auto tab = weak.lock();
            const auto moved = tab ? pageOf(tab) : nullptr;
            if (!moved)
                return;
            activate(paneOf(tab));
            openBeside(moved->page->noteId());
        });
        pages_.push_back(open);
        updateTab(*open);
        const auto shown = pane->getSelectionModel()->getSelectedItem();
        const int at = shown ? pane->getTabs().indexOf(shown) : -1;
        pane->getTabs().add(at >= 0 ? at + 1 : pane->getTabs().size(), open->tab);
        return open;
    }

    void MainWindow::prepareTab(const std::shared_ptr<Tab>& tab, std::function<void()> moveToOtherSide)
    {
        const std::weak_ptr<Tab> weak = tab;
        tab->setOnCloseRequest([this, weak](event::Event& event) {
            event.consume(); // closeTab() takes the tab away itself, after saving
            later([this, weak] {
                if (const auto closed = weak.lock())
                    closeTab(closed);
            });
        });
        const auto closeOthers = [this, weak](bool own) {
            std::vector<std::shared_ptr<Tab>> closing;
            const auto kept = weak.lock();
            if (!kept)
                return;
            for (const auto& each : paneOf(kept)->getTabs()) // of this side
                if (own || each != kept)
                    closing.push_back(each);
            for (const auto& each : closing)
                closeTab(each);
        };
        auto menu = std::make_shared<ContextMenu>();
        menu->getItems().addAll(std::vector<std::shared_ptr<MenuItem>>{item("Close", "",
                                                                            [this, weak] {
                                                                                if (const auto closed = weak.lock())
                                                                                    closeTab(closed);
                                                                            }),
                                                                       item("Close the others", "", [closeOthers] { closeOthers(false); }), item("Close all", "", [closeOthers] { closeOthers(true); }),
                                                                       std::make_shared<SeparatorMenuItem>(), item("Move to the other side", "", [this, move = std::move(moveToOtherSide)] { later(move); })});
        tab->setContextMenu(menu);
    }

    void MainWindow::updateTab(OpenPage& open)
    {
        open.tab->setText(shortened(open.page->title(), 24));
        open.tab->setTooltip(std::make_shared<Tooltip>(vault_->store().pathText(open.page->noteId())));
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
        else if (const auto last = lastPage_.lock(); !newTab && !shown && last && std::ranges::find(pages_, last) != pages_.end() && paneOf(last->tab) == tabs_)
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

    void MainWindow::closePage(const std::shared_ptr<Tab>& tab)
    {
        const auto open = pageOf(tab);
        if (!open)
            return;
        if (!open->page->finish())
            return; // the status line tells why; the text is only in this page
        open->page->close();
        std::erase(pages_, open);
        restoring_ = true;
        paneOf(tab)->getTabs().remove(tab);
        restoring_ = false;
        arrangeSides();
        currentChanged();
        // The page may be what called this; it goes when the call is over.
        application::Platform::runLater([open] {});
    }

    void MainWindow::closeTab(const std::shared_ptr<Tab>& tab)
    {
        const auto book = bookOf(tab);
        if (!book)
            return closePage(tab);
        if (!book->page->finish())
            return;
        std::erase(books_, book);
        restoring_ = true;
        paneOf(tab)->getTabs().remove(tab);
        restoring_ = false;
        arrangeSides();
        currentChanged();
        application::Platform::runLater([book] {});
    }

    // --- sheets -------------------------------------------------------------------------------------------------------

    MainWindow::OpenBookPtr MainWindow::bookOf(const std::shared_ptr<Tab>& tab) const
    {
        const auto found = std::ranges::find_if(books_, [&](const OpenBookPtr& open) { return open->tab == tab; });
        return found != books_.end() ? *found : nullptr;
    }

    void MainWindow::updateTab(OpenBook& open)
    {
        open.tab->setText(shortened(open.page->title(), 24));
        open.tab->setTooltip(std::make_shared<Tooltip>(open.page->title()));
    }

    MainWindow::OpenBookPtr MainWindow::addBook(Id treeId, const std::shared_ptr<TabPane>& pane)
    {
        auto open = std::make_shared<OpenBook>();
        open->page = std::make_shared<SheetPage>(*this, treeId);
        open->tab = std::make_shared<Tab>("", open->page);
        const std::weak_ptr<Tab> weak = open->tab;
        prepareTab(open->tab, [this, weak] {
            const auto tab = weak.lock();
            if (!tab)
                return;
            const auto from = paneOf(tab), to = from == panes_[0] ? panes_[1] : panes_[0];
            if (from->getTabs().size() == 1 && to->getTabs().isEmpty())
                return showStatus("Open a note first, so that there is something for both sides.");
            if (const auto shown = current(); shown && !isDivided())
                details_ = shown->page->isDetailsShown();
            restoring_ = true;
            from->getTabs().remove(tab);
            to->getTabs().add(tab);
            to->getSelectionModel()->select(tab);
            tabs_ = to;
            restoring_ = false;
            arrangeSides();
            currentChanged();
        });
        books_.push_back(open);
        updateTab(*open);
        const auto shown = pane->getSelectionModel()->getSelectedItem();
        const int at = shown ? pane->getTabs().indexOf(shown) : -1;
        pane->getTabs().add(at >= 0 ? at + 1 : pane->getTabs().size(), open->tab);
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
        const auto pane = paneOf(open->tab);
        restoring_ = true;
        activate(pane);
        pane->getSelectionModel()->select(open->tab);
        restoring_ = false;
        arrangeSides();
        currentChanged();
        later([page = open->page] { page->focusGrid(); });
    }

    std::shared_ptr<Menu> MainWindow::buildSheetMenu()
    {
        const auto separator = [] { return std::make_shared<SeparatorMenuItem>(); };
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
        auto menu = std::make_shared<Menu>("Sh_eets");
        menu->getItems().addAll(std::vector<std::shared_ptr<MenuItem>>{
            item("Sheets of this tree", "Shift+F4", [this] { command(Command::Sheets); }), separator(), in("New sheet", [](SheetPage& page) { page.addSheet(); }),
            in("Rename the sheet…", [](SheetPage& page) { page.renameSheet(); }), in("Copy the sheet", [](SheetPage& page) { page.copySheet(); }), in("Move it to the left", [](SheetPage& page) { page.moveSheet(-1); }),
            in("Move it to the right", [](SheetPage& page) { page.moveSheet(1); }), in("Delete the sheet…", [](SheetPage& page) { page.deleteSheet(); }), separator(),
            in("Add a row", [](SheetPage& page) { page.addRows(1); }), in("Add 10 rows", [](SheetPage& page) { page.addRows(10); }), in("Insert rows above", [](SheetPage& page) { page.insertRows(false); }),
            in("Delete the selected rows", [](SheetPage& page) { page.deleteRows(); }), separator(), in("Add a column", [](SheetPage& page) { page.addColumns(1); }),
            in("Add 10 columns", [](SheetPage& page) { page.addColumns(10); }), in("Insert columns to the left", [](SheetPage& page) { page.insertColumns(false); }),
            in("Delete the selected columns", [](SheetPage& page) { page.deleteColumns(); }), separator(), in("Filter and order…", [](SheetPage& page) { page.filter(); }),
            in("Filter and sort again", [](SheetPage& page) { page.arrange(); }), in("Show all rows", [](SheetPage& page) { page.showAllRows(); }), in("Allowed values…", [](SheetPage& page) { page.editRule(); }), separator(), in("New chart…", [](SheetPage& page) { page.editChart(); })});
        return menu;
    }

    // --- pages that go ------------------------------------------------------------------------------------------------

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
            paneOf(open->tab)->getTabs().remove(open->tab);
            application::Platform::runLater([open] {});
        }
        std::vector<OpenPagePtr> gone;
        for (const auto& open : pages_)
            if (const auto note = vault_->store().info(open->page->noteId()); !note || note->deleted)
                gone.push_back(open);
        for (const auto& open : gone)
        {
            open->page->close();
            std::erase(pages_, open);
            paneOf(open->tab)->getTabs().remove(open->tab);
            application::Platform::runLater([open] {});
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

    void MainWindow::updateTitle()
    {
        const auto open = current();
        const auto book = currentBook();
        stage_.setTitle(open || book ? (open ? open->page->title() : book->page->title()) + " – " + APP_NAME : std::string(APP_NAME));
    }

    void MainWindow::selectTab(int by)
    {
        const int count = tabs_->getTabs().size();
        if (count > 1)
            tabs_->getSelectionModel()->select((tabs_->getSelectionModel()->getSelectedIndex() + by + count) % count);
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

    void MainWindow::showPicture(const std::shared_ptr<scene::image::Image>& image, double width)
    {
        Node* const owner = stage_.getScene() ? stage_.getScene()->getFocusOwner() : nullptr;
        const std::weak_ptr<Node> before = owner != nullptr ? owner->shared_from_this() : nullptr;
        std::make_shared<PictureViewer>(image, width, [before] {
            if (const auto node = before.lock(); node && node->getScene() != nullptr)
                node->requestFocus();
        })->showOver(*root_);
    }

    // --- the session -----------------------------------------------------------------------------------------------

    void MainWindow::saveSession()
    {
        if (restoring_)
            return;
        // In the order of the tabs, which the user can change: "<UUID>:<mode>", separated by commas.
        Store& store = vault_->store();
        const auto listOf = [&](const std::shared_ptr<TabPane>& pane) {
            std::vector<std::string> notes;
            for (const auto& tab : pane->getTabs())
            {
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
        store.setSetting("session.active", std::to_string(panes_[0]->getSelectionModel()->getSelectedIndex()));
        store.setSetting("session.tabs.right", listOf(panes_[1]));
        store.setSetting("session.active.right", std::to_string(panes_[1]->getSelectionModel()->getSelectedIndex()));
        store.setSetting("session.side", tabs_ == panes_[0] ? "0" : "1");
        keepDivider();
        store.setSetting("session.sides", std::to_string(divider_));
        store.setSetting("session.recent", join(recent_, ","));
        if (const auto tree = store.tree(tree_->treeId()))
            store.setSetting("session.tree", tree->uuid);
        if (const auto open = current(); open && !isDivided()) // beside another note they are mostly hidden
            details_ = open->page->isDetailsShown();
        store.setSetting("session.details", details_ ? "1" : "0");
        if (const auto positions = split_->getDividerPositions(); !positions.empty())
            store.setSetting("session.split", std::to_string(positions.front()));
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
        split_->setDividerPositions(std::clamp(toDouble(store.setting("session.split", "0.22"), 0.22), 0.05, 0.8));
        const auto restore = [&](const std::shared_ptr<TabPane>& pane, const std::string& list, int active) {
            std::shared_ptr<Tab> selected;
            int number = 0;
            for (const auto& entry : split(list, ','))
            {
                const auto parts = split(entry, ':');
                if (parts.size() == 3 && parts[1] == "sheets")
                {
                    for (const auto& tree : store.trees())
                        if (tree.uuid == parts.front() && std::ranges::none_of(books_, [&](const OpenBookPtr& open) { return open->page->treeId() == tree.id; }))
                        {
                            pane->getSelectionModel()->clearSelection();
                            const auto open = addBook(tree.id, pane);
                            open->page->showSheet(toInt(parts[2], 0));
                            if (number == active || !selected)
                                selected = open->tab;
                        }
                    ++number;
                    continue;
                }
                const auto note = store.infoByUuid(parts.front());
                if (note && !note->deleted && std::ranges::none_of(pages_, [&](const OpenPagePtr& open) { return open->page->noteId() == note->id; }))
                {
                    mode_ = modeOf(parts.size() > 1 ? toInt(parts[1], 1) : 1);
                    pane->getSelectionModel()->clearSelection(); // so that the new tab goes to the end with its own mode
                    const auto open = addPage(note->id, pane);
                    if (number == active || !selected)
                        selected = open->tab;
                }
                ++number;
            }
            if (selected)
                pane->getSelectionModel()->select(selected);
        };
        restore(panes_[0], saved, toInt(store.setting("session.active"), 0));
        restore(panes_[1], store.setting("session.tabs.right"), toInt(store.setting("session.active.right"), 0));
        if (saved == "?") // the first start with this vault: show its first note
        {
            mode_ = NotePage::Mode::Split;
            if (const auto notes = store.children(tree_->treeId(), std::nullopt); !notes.empty())
                panes_[0]->getSelectionModel()->select(addPage(notes.front().id, panes_[0])->tab);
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

        if (side_->getSelectionModel()->getSelectedItem() == searchTab_)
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
        state_->setText(book ? (book->page->grid()->isEditing() ? "Being written" : "Saved") : !open ? "" : open->page->isModified() ? "Not saved yet" : "Saved");
        counts_->setText(open ? open->page->countsText() : book ? book->page->countsText() : std::string());
    }

    std::unique_ptr<ai::Job> MainWindow::startAi(const ai::Request& request, std::function<void(const std::string&)> progress, std::function<void(const ai::Result&)> done)
    {
        if (environment_.startAi)
            return environment_.startAi(request, std::move(progress), std::move(done));
        return ai::start(request, [](std::function<void()> action) { application::Platform::runLater(std::move(action)); }, std::move(progress), std::move(done));
    }

    void MainWindow::setSettings(const Settings& settings)
    {
        applyScale(settings);
        if (const auto& scene = stage_.getScene(); scene && (environment_.settings.dark != settings.dark || environment_.settings.scale != settings.scale))
            scene->getStylesheets().setAll(stylesheet(settings));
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
        message_->setText(text);
        messageTimer_.playFromStart();
    }

    void MainWindow::searchFor(const std::string& query)
    {
        side_->getSelectionModel()->select(searchTab_);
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
        side_->getSelectionModel()->select(0);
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
        side_->getSelectionModel()->select(0);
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
            dialogs::handOver(where);
            if (platform::IN_BROWSER)
                dialogs::inform(*this, header, text);
            else if (dialogs::confirm(*this, header, text, "Open"))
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
        const auto folder = dialogs::chooseTarget(*this, "Where should the backup of the whole vault be put?", std::filesystem::is_directory(before, error) ? before : std::filesystem::path());
        if (folder.empty())
            return;
        try
        {
            if (!platform::IN_BROWSER)
                vault_->store().setSetting("backup.full.folder", folder.front().string());
            FullBackup backup(*vault_, FullBackup::freeFile(*vault_, folder.front(), nowMillis()));
            const bool done = dialogs::work(stage_, "The whole vault is being backed up.", [&backup](const WorkProgress& progress, const std::atomic<bool>& cancelled) { return backup.write(progress, cancelled); });
            if (!done)
            {
                showStatus("The backup was cancelled.");
                return;
            }
            showStatus("The whole vault is backed up.");
            const auto size = std::filesystem::file_size(backup.file(), error);
            dialogs::handOver(backup.file());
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
        const auto directory = dialogs::restoreVault(stage_);
        if (directory && dialogs::confirm(*this, "The backup is restored.", "The vault is in " + directory->string() + ". Do you want to open it now?", "Open it") && mayClose())
            environment_.switchVault(*directory);
    }

    void MainWindow::importFromMemoryGalaxy()
    {
        const auto open = current();
        if (!open || !saveAll())
            return showStatus("Open the note first that the cards are to come below.");
        Store& store = vault_->store();
        const auto below = store.info(open->page->noteId());
        if (!below || below->deleted || below->isProtected)
            return dialogs::showError(*this, "Nothing can be put below this note.", "It is protected or in the trash. Open another one.");
        const auto choice = dialogs::chooseGalaxy(*this, below->title);
        if (!choice)
            return;
        try
        {
            const auto plan = galaxy::look(store, choice->cards);
            const std::string there = plan.there == 0 ? std::string() : "\n\n" + std::to_string(plan.there) + " cards are here already and are left out.";
            if (plan.made == 0)
                return dialogs::inform(*this, "There is nothing to import.", "The space '" + choice->space + "' has no cards that are not here." + there);
            if (!dialogs::confirm(*this, "Import " + std::to_string(plan.made) + " cards of '" + choice->space + "'?",
                                  "They come below '" + below->title + "', by their first signs in " + std::to_string(plan.groups) + " notes such as 'cIMPORTMG'. " +
                                      (plan.twice.empty() ? std::string("No other note has one of their names.") : std::to_string(plan.twice.size()) + " of the names are those of other notes, too; you get a list of them.") + there +
                                      "\n\nBefore that, a copy of the database is written into the folder of the vault.",
                                  "Import"))
                return;
            std::string time = formatTime(nowMillis());
            std::erase(time, ':');
            std::ranges::replace(time, ' ', '-');
            const auto copy = store.backUpInto(vault_->directory(), "tree-md-" + time + "-before-import");
            const auto done = galaxy::bring(store, below->id, choice->cards);
            notesChanged();
            dialogs::showNames(*this, std::to_string(done.made) + " cards were imported.",
                               "The vault as it was before is in " + copy.string() + "." + (done.twice.empty() ? std::string() : "\n\nThese names belong to other notes, too. A link by one of them asks which note you mean."), done.twice);
        }
        catch (const std::exception& failure)
        {
            dialogs::showError(*this, "The cards could not be imported. Nothing was changed.", failure.what());
        }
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
            const Id made = store.createWanted(id, parent).id;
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
            const auto directory = dialogs::chooseTarget(*this, which == Command::ExportWeb ? "Where should the folder with the web pages go?" : "Where should the markdown files go?");
            if (!directory.empty())
                exportTo(id, directory.front(), which == Command::ExportWeb);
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
            scene::input::Clipboard::getSystemClipboard().setContent(scene::input::ClipboardContent().putString(store.linkTo(id)));
            showStatus("The link " + store.linkTo(id) + " is in the clipboard.");
            return;
        default: return;
        }
        notesChanged();
    }

    void MainWindow::chooseVault()
    {
        Dialog<std::filesystem::path> dialog;
        dialog.initOwner(dialogs::owner(*this));
        dialog.setTitle("Vaults");
        dialog.setHeaderText("Which vault do you want to open?");
        dialog.setResizable(true);
        dialog.getDialogPane()->getButtonTypes().add(ButtonType::CANCEL);
        dialog.setResultConverter([](const std::optional<ButtonType>&) -> std::optional<std::filesystem::path> { return std::nullopt; });
        auto chooser = std::make_shared<VaultChooser>(stage_, environment_.knownVaults(), VaultChooser::Actions{[&dialog](const std::filesystem::path& directory) { dialog.setResult(directory); }, environment_.forgetVault});
        dialog.getDialogPane()->setContent(chooser);
        dialog.setOnShown([chooser](DialogEvent&) { application::Platform::runLater([chooser] { chooser->focus(); }); });
        if (const auto directory = dialogs::wait(dialog); directory && mayClose())
            environment_.switchVault(*directory);
    }
}
