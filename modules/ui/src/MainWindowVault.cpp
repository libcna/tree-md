// The part of MainWindow that looks after the vault as a whole: backups, tasks that are due, the Inbox, new versions, requests and Claude.
#include "treemd/ui/MainWindow.hpp"

#include <algorithm>

#include "treemd/core/Backup.hpp"
#include "treemd/core/Help.hpp"
#include "treemd/core/Inbox.hpp"
#include "treemd/core/Templates.hpp"
#include "treemd/ui/Dialogs.hpp"
#include "treemd/ui/VaultChooser.hpp"

namespace treemd::ui
{
    using namespace treemd::core::utils;
    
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

    void MainWindow::checkVault()
    {
        if (!finishPages())
            return;
        if (const auto id = dialogs::showVaultCheck(*this))
            openNote(*id, false);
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
