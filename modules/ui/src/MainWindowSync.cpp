// The part of MainWindow that keeps the vault the same on several computers, by way of GitHub. How it works is told in core/Sync.hpp.
#include "treemd/ui/MainWindow.hpp"

#include <algorithm>
#include <thread>

#include "treemd/ui/Dialogs.hpp"

namespace treemd::ui
{
    using sync::State;
    using namespace treemd::core::utils;

    namespace
    {
        constexpr std::int64_t LOOK_AGAIN = 30 * 60'000; ///< milliseconds after which GitHub is asked again while the window is used
        constexpr std::int64_t TRY_AGAIN = 60'000;       ///< and if it has not answered yet, such as before the network is there

        class ThreadJob final : public http::Job
        {
        public:
            ~ThreadJob() override { *cancelled = true; }
            std::shared_ptr<std::atomic<bool>> cancelled = std::make_shared<std::atomic<bool>>(false);
        };
        /// Does something in a thread. @p done gets what is wrong, or nothing, in the thread of the window, unless the job is gone then.
        std::unique_ptr<http::Job> inBackground(std::function<void(const std::atomic<bool>&)> task, std::function<void(const std::string&)> done)
        {
            auto job = std::make_unique<ThreadJob>();
            std::thread([cancelled = job->cancelled, task = std::move(task), done = std::move(done)] {
                std::string problem;
                try
                {
                    task(*cancelled);
                }
                catch (const github::Cancelled&)
                {
                    return;
                }
                catch (const std::exception& failure)
                {
                    problem = failure.what();
                }
                post([cancelled, done, problem] {
                    if (!*cancelled)
                        done(problem);
                });
            }).detach();
            return job;
        }

        std::string named(const sync::Version& version) { return "version " + std::to_string(version.number) + ", which '" + version.computer + "' sent on " + formatTime(version.time); }
    }

    sync::Link MainWindow::syncLink() const { return environment_.syncLink ? environment_.syncLink() : sync::Link{}; }

    bool MainWindow::keepSyncAccount(const sync::Account& account)
    {
        const bool isKept = environment_.keepSyncAccount && environment_.keepSyncAccount(account);
        if (!isKept)
            showStatus("The connection with GitHub holds now, but the file of the settings could not be written.");
        return isKept;
    }

    void MainWindow::showSyncState()
    {
        const bool isConnected = syncLink().account.isSet();
        syncButton_->setVisible(isConnected);
        if (!isConnected)
            return;
        const int number = sync::baseOf(vault_->store()).number;
        std::string text, tip;
        if (!syncProblem_.empty())
        {
            text = hasUnsent_ ? "Not sent to GitHub" : "GitHub was not reached";
            tip = syncProblem_;
        }
        else if (!syncState_)
            text = "Asking GitHub…";
        else if (*syncState_ == State::Newer)
            text = "A newer version is on GitHub";
        else if (*syncState_ == State::Both)
            text = "Changed here and on GitHub";
        else if (*syncState_ == State::Locked)
            text = "GitHub needs the password";
        else if (*syncState_ == State::Foreign)
            text = "GitHub has another vault";
        else if (hasUnsent_ || *syncState_ != State::Same)
            text = "Not sent to GitHub";
        else
            text = "GitHub: version " + std::to_string(number);
        syncButton_->setText(plain(text));
        setTip(syncButton_, tip.empty() ? "Compare the vault with the one on GitHub" : tip);
    }

    void MainWindow::lookAtGitHub()
    {
        const auto link = syncLink();
        showSyncState();
        if (!link.account.isSet() || syncJob_)
            return;
        lastSyncLook_ = nowMillis();
        const auto local = sync::lookAt(*vault_);
        hasUnsent_ = local.isChanged();
        const auto found = std::make_shared<sync::Found>();
        syncJob_ = inBackground([link, local, found](const std::atomic<bool>& cancelled) { *found = sync::check(link, local, cancelled); },
                                [this, found, mark = local.mark](const std::string& problem) {
                                    syncJob_.reset();
                                    syncProblem_ = problem;
                                    if (problem.empty())
                                    {
                                        takeFound(*found);
                                        isSyncWaiting_ = true; // to be told as soon as no dialog is open
                                    }
                                    showSyncState();
                                    if (problem.empty())
                                        later([this] { tellFound(); });
                                });
    }

    void MainWindow::takeFound(const sync::Found& found)
    {
        syncProblem_.clear();
        found_ = found;
        syncState_ = found.state;
        if (found.known) // what the database itself does not know yet
            sync::setBase(vault_->store(), {found.known->vault, found.known->number, found.known->commit, found.known->mark});
        hasUnsent_ = sync::lookAt(*vault_).isChanged();
        const auto computer = syncLink().computer;
        isWorkTold_ = std::ranges::any_of(found.head.works, [&](const sync::Work& each) { return each.computer.id == computer.id; });
    }

    void MainWindow::tellFound()
    {
        if (!isSyncWaiting_ || isClosing_ || dialogs::isOpen())
            return;
        isSyncWaiting_ = false;
        const sync::Found found = found_;
        try
        {
            switch (found.state)
            {
            case State::Newer:
                // Something may have been written since GitHub was asked.
                if (finishPages() && sync::lookAt(*vault_).isChanged())
                {
                    if (const auto now = askGitHub())
                        chooseSide(*now);
                }
                else if (dialogs::confirm(*this, "There is a newer version of this vault on GitHub.", "It is " + named(found.head.present()) + ". Nothing was changed here since version " + std::to_string(sync::baseOf(vault_->store()).number) + ", so nothing gets lost.\n\nIf you write here before you have fetched it, there will be two different vaults.", "Fetch it"))
                    fetchVersion(found, false);
                return;
            case State::Both: chooseSide(found); return;
            case State::Locked:
                if (const auto now = askGitHub())
                {
                    found_ = *now;
                    isSyncWaiting_ = true;
                    later([this] { tellFound(); });
                }
                return;
            case State::Empty:
            case State::Same:
            case State::Changed:
            case State::Foreign: break;
            }
            const auto others = found.others(syncLink().computer);
            if (others.empty())
                return;
            const auto& other = others.front();
            dialogs::Box dialog(dialogs::owner(*this), "GitHub", "'" + other.computer.name + "' has changes that are not on GitHub.");
            dialog.setFirst(dialog.addButton("Go on", dialogs::Box::Place::Cancel));
            auto* enough = dialog.addButton("Do not tell me again", dialogs::Box::Place::Left);
            auto* text = wrappedLabel("They were begun on " + formatTime(other.since) + ". If you write here now, there will be two different vaults, and you will have to choose one of them.\n\nBetter send them from there first: File, GitHub, Send to GitHub.");
            text->setMinimumWidth(px(440));
            dialog.setContent(text);
            if (dialog.wait() == enough)
                (void)dialogs::workWithGitHub(this, "GitHub is told.", [&, link = syncLink()](const WorkProgress&, const std::atomic<bool>& cancelled) { sync::forgetWork(link, other.computer.id, cancelled); });
        }
        catch (const std::exception& failure)
        {
            dialogs::showError(*this, "GitHub could not be used.", failure.what());
        }
    }

    void MainWindow::watchForChanges()
    {
        if (!syncButton_->isVisibleTo(this) || dialogs::isOpen())
            return;
        if (isSyncWaiting_)
            return tellFound();
        // Most of the time nothing was written, and that costs nothing to find out.
        if (const int changes = vault_->store().database().allChanges(); changes != seenChanges_ && !hasUnsent_)
        {
            seenChanges_ = changes;
            hasUnsent_ = sync::lookAt(*vault_).isChanged();
            if (hasUnsent_)
                showSyncState();
        }
        const std::int64_t now = nowMillis();
        // Whether there is a newer version has to be known before much is written.
        if (!syncJob_ && !syncState_ && now - lastSyncLook_ > TRY_AGAIN)
            return lookAtGitHub();
        // The other computers are told that something is being written here.
        const bool isKnown = syncState_ && *syncState_ != State::Locked && *syncState_ != State::Foreign && *syncState_ != State::Empty;
        if (isKnown && !syncJob_ && hasUnsent_ != isWorkTold_ && now >= nextWorkTold_)
        {
            nextWorkTold_ = now + TRY_AGAIN;
            syncJob_ = inBackground([link = syncLink(), hasChanges = hasUnsent_, now](const std::atomic<bool>& cancelled) { sync::tellWork(link, hasChanges, now, cancelled); },
                                    [this, hasChanges = hasUnsent_](const std::string& problem) {
                                        syncJob_.reset();
                                        syncProblem_ = problem;
                                        if (problem.empty())
                                            isWorkTold_ = hasChanges;
                                        showSyncState();
                                    });
        }
        // Who comes back to a window that was open all the time has to hear of a newer version, too.
        else if (!syncJob_ && !hasUnsent_ && isActiveWindow() && now - lastSyncLook_ > LOOK_AGAIN)
            lookAtGitHub();
    }

    std::optional<sync::Found> MainWindow::askGitHub()
    {
        syncJob_.reset(); // what it finds is old already
        if (!finishPages())
            return std::nullopt;
        try
        {
            while (true)
            {
                const auto link = syncLink();
                const auto local = sync::lookAt(*vault_);
                sync::Found found;
                if (!dialogs::workWithGitHub(this, "GitHub is being asked.", [&](const WorkProgress&, const std::atomic<bool>& cancelled) { found = sync::check(link, local, cancelled); }))
                    return std::nullopt;
                lastSyncLook_ = nowMillis();
                takeFound(found);
                showSyncState();
                if (found.state == State::Foreign)
                    throw std::runtime_error("The repository " + link.account.repository + " has the versions of another vault. Each vault needs a repository of its own: File, GitHub, Connection.");
                if (found.state != State::Locked)
                    return found;
                const auto account = dialogs::askChangedPassword(this, link);
                if (!account)
                    return std::nullopt;
                (void)keepSyncAccount(*account);
            }
        }
        catch (const std::exception& failure)
        {
            syncProblem_ = failure.what();
            showSyncState();
            dialogs::showError(*this, "GitHub could not be asked.", std::string(failure.what()) + "\n\nNothing was changed, here or there.");
            return std::nullopt;
        }
    }

    bool MainWindow::sendVersion(int over, const std::optional<sync::Account>& next)
    {
        syncJob_.reset();
        if (!finishPages())
            return false;
        try
        {
            sync::Sending sending(*vault_);
            std::optional<sync::Base> base;
            if (!dialogs::workWithGitHub(this, "The vault is being sent to GitHub.", [&, link = syncLink()](const WorkProgress& progress, const std::atomic<bool>& cancelled) { base = sending.send(link, over, next, nowMillis(), progress, cancelled); }))
            {
                showStatus("Nothing was sent.");
                return false;
            }
            if (!base)
            {
                syncState_ = State::Both;
                showSyncState();
                dialogs::showError(*this, "Another computer has sent something in this moment.", "Nothing was written over, here or there. Try it again: Tree MD will show what is there now.");
                return false;
            }
            sync::setBase(vault_->store(), *base);
            if (next)
                (void)keepSyncAccount(*next);
            syncState_ = State::Same;
            syncProblem_.clear();
            isWorkTold_ = false;
            hasUnsent_ = sync::lookAt(*vault_).isChanged();
            showSyncState();
            showStatus("Version " + std::to_string(base->number) + " is on GitHub." +
                       (sending.missing() > 0 ? " " + std::to_string(sending.missing()) + (sending.missing() == 1 ? " attachment has" : " attachments have") + " no file in the vault; see Search, Check the vault." : ""));
            return true;
        }
        catch (const std::exception& failure)
        {
            syncProblem_ = failure.what();
            showSyncState();
            dialogs::showError(*this, "The vault could not be sent to GitHub.", std::string(failure.what()) + "\n\nThe version that was there before still holds.");
            return false;
        }
    }

    void MainWindow::fetchVersion(const sync::Found& found, bool isKept)
    {
        syncJob_.reset();
        if (!saveAll())
            return;
        try
        {
            const auto& version = found.head.present();
            const auto fetching = std::make_shared<sync::Fetching>(vault_->directory(), found.head.vault, version, sync::lookAt(*vault_).files);
            if (!dialogs::workWithGitHub(this, "Version " + std::to_string(version.number) + " is being fetched from GitHub.",
                                         [&, link = syncLink()](const WorkProgress& progress, const std::atomic<bool>& cancelled) { fetching->fetch(link, progress, cancelled); }))
            {
                showStatus("Nothing was fetched, and the vault is as it was.");
                return;
            }
            environment_.replaceVault(fetching, isKept);
        }
        catch (const std::exception& failure)
        {
            dialogs::showError(*this, "The vault could not be fetched from GitHub.", std::string(failure.what()) + "\n\nThe vault here is as it was.");
        }
    }

    bool MainWindow::chooseSide(const sync::Found& found)
    {
        const auto base = sync::baseOf(vault_->store());
        const auto& there = found.head.present();
        const std::string here = base.vault.empty()           ? "The vault that is open here has never been connected with it."
                                 : there.number < base.number ? "This vault comes from version " + std::to_string(base.number) + ", which is not the present one there any more."
                                                              : "This vault comes from version " + std::to_string(base.number) + " and has changes that were not sent.";
        const auto isThisOne = dialogs::ask(*this, base.vault.empty() ? "There is a vault on GitHub already." : "The vault was changed here and on GitHub.",
                                            "On GitHub is " + named(there) + ". " + here +
                                                "\n\nTree MD does not mix two vaults. Choose the one that you want to go on with. The other one is kept as a whole, so you can open it and copy from it what you miss:\n\n"
                                                "- If you go on with this one, it becomes the next version, and version " + std::to_string(there.number) + " stays in File, GitHub, Versions.\n"
                                                "- If you go on with that of GitHub, this one is put into a folder in 'backups' of the vault.",
                                            "Go on with this one", "Go on with that of GitHub", true);
        if (!isThisOne)
            return false;
        if (*isThisOne)
            return sendVersion(there.number);
        fetchVersion(found, true);
        return false;
    }

    void MainWindow::synchronize(SyncWish wish)
    {
        if (!syncLink().account.isSet())
        {
            showConnection();
            return;
        }
        const auto found = askGitHub();
        if (!found)
            return;
        const std::string number = found->head.versions.empty() ? "" : std::to_string(found->head.present().number);
        switch (found->state)
        {
        case State::Empty:
            if (wish != SyncWish::Fetch || dialogs::confirm(*this, "There is nothing on GitHub yet.", "Do you want to send this vault?", "Send it"))
                (void)sendVersion(0);
            break;
        case State::Changed:
            if (wish == SyncWish::Send || dialogs::confirm(*this, "This vault has changes that are not on GitHub.", "There is nothing newer there than version " + number + ", which it comes from.", "Send them"))
                (void)sendVersion(0);
            break;
        case State::Same: dialogs::inform(*this, "This vault is the same as on GitHub.", "It is version " + number + "."); break;
        case State::Newer:
        {
            // Who wants to send an older vault may have put back a backup of it, and mean it.
            const auto isFetched = wish == SyncWish::Fetch ? std::optional(true)
                                   : wish == SyncWish::Send
                                       ? dialogs::ask(*this, "There is a newer version of this vault on GitHub.",
                                                      "It is " + named(found->head.present()) + ". This vault is still version " + std::to_string(sync::baseOf(vault_->store()).number) + ", without changes.\n\nIf you send this older one, it becomes the next version, and version " + number + " stays in File, GitHub, Versions.",
                                                      "Fetch the newer one", "Send this older one", true)
                                       : std::optional(dialogs::confirm(*this, "There is a newer version of this vault on GitHub.", "It is " + named(found->head.present()) + ". Nothing was changed here since, so nothing gets lost.", "Fetch it"));
            if (isFetched == true)
                fetchVersion(*found, false);
            else if (isFetched == false && wish == SyncWish::Send)
                (void)sendVersion(found->head.present().number);
            break;
        }
        case State::Both: (void)chooseSide(*found); break;
        case State::Locked:
        case State::Foreign: break; // askGitHub() has told it
        }
    }

    void MainWindow::showConnection()
    {
        const auto present = syncLink().account;
        if (present.isSet())
        {
            dialogs::Box dialog(dialogs::owner(*this), "GitHub", "This vault is connected with " + present.repository + ".");
            dialog.setFirst(dialog.addClose());
            auto* change = dialog.addButton("Another token or repository…", dialogs::Box::Place::Other);
            auto* password = dialog.addButton("Another password…", dialogs::Box::Place::Other);
            auto* disconnect = dialog.addButton("Disconnect…", dialogs::Box::Place::Left);
            auto* text = wrappedLabel("The vault goes there as a whole and encrypted. File, GitHub, Send to GitHub makes a new version of it, and Fetch from GitHub gets the one of another computer. Nothing is sent or fetched without your consent.");
            text->setMinimumWidth(px(440));
            dialog.setContent(text);
            const auto* const pressed = dialog.wait();
            if (pressed == password)
            {
                const auto found = askGitHub();
                if (!found)
                    return;
                if (found->state == State::Newer || found->state == State::Both)
                    dialogs::inform(*this, "There is something newer on GitHub.", "Fetch it first, or choose between the two vaults: File, GitHub, Fetch from GitHub. Then change the password.");
                else if (const auto next = dialogs::askNewPassword(this, present))
                    (void)sendVersion(0, next);
                return;
            }
            if (pressed == disconnect)
            {
                if (dialogs::confirm(*this, "Disconnect this vault from GitHub?", "This computer forgets the token and the key. The vault here and the versions on GitHub stay as they are.", "Disconnect"))
                {
                    syncJob_.reset();
                    (void)keepSyncAccount({});
                    syncState_.reset();
                    showSyncState();
                }
                return;
            }
            if (pressed != change)
                return;
        }
        const auto account = dialogs::askConnection(this, present);
        if (!account)
            return;
        syncJob_.reset();
        (void)keepSyncAccount(*account);
        syncState_.reset();
        syncProblem_.clear();
        const auto found = askGitHub();
        if (!found)
        {
            // With the vault of somebody else it stays connected as it was.
            if (syncState_ == State::Foreign)
            {
                (void)keepSyncAccount(present);
                syncState_.reset();
                lookAtGitHub();
            }
            return;
        }
        if (found->state == State::Empty)
        {
            if (dialogs::confirm(*this, "The vault is connected with " + account->repository + ".", "Do you want to send it there now? On the other computer choose File, GitHub, Open a vault from GitHub.", "Send it"))
                (void)sendVersion(0);
        }
        else if (found->state == State::Both)
            (void)chooseSide(*found);
        else
            showStatus("The vault is connected with " + account->repository + ".");
    }

    void MainWindow::showVersions()
    {
        if (!syncLink().account.isSet())
        {
            showConnection();
            return;
        }
        const auto found = askGitHub();
        if (!found)
            return;
        if (found->head.versions.empty())
        {
            dialogs::inform(*this, "There is nothing on GitHub yet.", "File, GitHub, Send to GitHub makes the first version.");
            return;
        }
        const auto choice = dialogs::showVersions(*this, syncLink().account.repository, found->head.versions, sync::baseOf(vault_->store()).number);
        if (!choice)
            return;
        const auto version = *std::ranges::find(found->head.versions, choice->number, &sync::Version::number);
        try
        {
            if (choice->isRemoved)
            {
                if (dialogs::confirm(*this, "Remove version " + std::to_string(version.number) + " from GitHub?", "It is from '" + version.computer + "', of " + formatTime(version.time) + ". This cannot be undone.", "Remove it") &&
                    dialogs::workWithGitHub(this, "The version is being removed.", [&, link = syncLink()](const WorkProgress&, const std::atomic<bool>& cancelled) { sync::removeVersion(link, version.number, cancelled); }))
                    showStatus("Version " + std::to_string(version.number) + " is removed.");
                return;
            }
            const auto directory = dialogs::askNewVault(this, "Make a vault of version " + std::to_string(version.number), "It comes into a new folder of this name, and is not connected with GitHub. The vault that is open is not touched.", "Fetch it",
                                                        vault_->directory().filename().string() + "-version-" + std::to_string(version.number));
            if (!directory)
                return;
            std::filesystem::create_directories(directory->parent_path());
            sync::Fetching fetching(directory->parent_path(), found->head.vault, version);
            if (!dialogs::workWithGitHub(this, "Version " + std::to_string(version.number) + " is being fetched from GitHub.", [&, link = syncLink()](const WorkProgress& progress, const std::atomic<bool>& cancelled) { fetching.fetch(link, progress, cancelled); }))
                return;
            fetching.makeVault(*directory, false);
            if (dialogs::confirm(*this, "Version " + std::to_string(version.number) + " is a vault of its own now.", "It is in " + directory->string() + ". Do you want to open it now?", "Open it") && mayClose())
                environment_.switchVault(*directory);
        }
        catch (const std::exception& failure)
        {
            dialogs::showError(*this, "It could not be done.", failure.what());
        }
    }

    void MainWindow::openFromGitHub()
    {
        const auto fetched = dialogs::fetchVault(this);
        if (!fetched)
            return;
        if (environment_.connectVault)
            environment_.connectVault(fetched->directory, fetched->account);
        if (dialogs::confirm(*this, "The vault is here.", "It is in " + fetched->directory.string() + ". Do you want to open it now?", "Open it") && mayClose())
            environment_.switchVault(fetched->directory);
    }

    bool MainWindow::mayLeaveUnsent()
    {
        const auto link = syncLink();
        if (!link.account.isSet() || !sync::lookAt(*vault_).isChanged())
            return true;
        const auto isSent = dialogs::ask(*this, "Send the changes to GitHub before you go?", "The other computers do not have them otherwise. They stay in this vault in any case.", "Send them", "Go without sending", true);
        if (!isSent)
            return false;
        if (*isSent)
        {
            const auto found = askGitHub();
            if (!found)
                return false;
            return found->state == State::Same || (found->state == State::Both ? chooseSide(*found) : sendVersion(0));
        }
        // The others are to know of it. Without a connection there is no waiting for it.
        if (!isWorkTold_ && syncProblem_.empty() && syncState_ && *syncState_ != State::Empty)
        {
            syncJob_.reset();
            try
            {
                (void)dialogs::workWithGitHub(this, "GitHub is told that there are changes here.", [&](const WorkProgress&, const std::atomic<bool>& cancelled) { sync::tellWork(link, true, nowMillis(), cancelled); });
            }
            catch (const std::exception&)
            {
                // It is only a hint; what counts is compared when something is sent.
            }
        }
        return true;
    }
}
