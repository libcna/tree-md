// The dialogs about a vault on GitHub; what is done with the vault that is open is in MainWindowSync.cpp.
#include <QBoxLayout>
#include <QLineEdit>

#include "treemd/ui/Dialogs.hpp"
#include "treemd/ui/Widgets.hpp"

namespace treemd::ui::dialogs
{
    namespace
    {
        /// Who gets the file can try passwords as long as it likes, so it has to be a longer one than for encrypted notes.
        constexpr int LEAST_LETTERS = 12;

        constexpr const char* ABOUT_PASSWORD = "Everything is encrypted with it before it leaves this computer. You need it once on each computer. It is stored nowhere: if you forget it, nobody can read what is on GitHub, not even you. "
                                               "So write it down in another place, such as a password manager. Five words that have nothing to do with each other are good.";

        std::optional<sync::Account> chooseNewPassword(QWidget* window, const std::string& header, const std::string& text, sync::Account account)
        {
            auto *chosen = passwordField("Password"), *repeated = passwordField("The same again");
            if (!askFields(window, header, text, {chosen, repeated}, "Use it", [&]() -> std::string {
                    const std::string problem = problemOfPassword(*chosen, *repeated, LEAST_LETTERS);
                    if (problem.empty())
                        sync::choosePassword(account, str(chosen->text()));
                    return problem;
                }))
                return std::nullopt;
            return account;
        }

        std::optional<sync::Account> askPassword(QWidget* window, const std::string& header, const std::string& text, sync::Account account, const sync::Lock& lock)
        {
            auto* password = passwordField("Password");
            if (!askFields(window, header, text, {password}, "Go on", [&]() -> std::string { return sync::usePassword(account, lock, str(password->text())) ? "" : "This is not the password."; }))
                return std::nullopt;
            return account;
        }

        struct Connected
        {
            sync::Account account;
            bool isNew = false; ///< there is no version yet
        };
        /// @p mustHaveVersions: there has to be a vault already.
        std::optional<Connected> connectTo(QWidget* window, const sync::Account& present, bool mustHaveVersions)
        {
            auto* address = new LineField(qs(present.isSet() ? "https://github.com/" + present.repository : std::string()));
            address->setPlaceholderText("https://github.com/you/notes");
            auto* token = passwordField(present.isSet() ? "Token (empty: the present one)" : "Token, github_pat_…");
            sync::Account account;
            sync::Lock lock;
            const std::string text = "Tree MD keeps the vault in a private repository on GitHub, as a whole and encrypted.\n\n"
                                     "1. Make a new, private repository at https://github.com/new. It is for this vault only.\n"
                                     "2. Make a token at https://github.com/settings/personal-access-tokens/new. Choose 'Only select repositories' with this one, and at the permissions of the repository 'Contents: Read and write'.\n\n"
                                     "The token is kept in " + AppConfig::defaultFile().string() + ", which only you can read.";
            if (!askFields(window, mustHaveVersions ? "Open a vault from GitHub" : "Connect the vault with GitHub", text, {address, token}, "Connect", [&]() -> std::string {
                    const auto repository = github::repositoryOf(str(address->text()));
                    if (!repository)
                        return "This is not the address of a repository on GitHub, such as https://github.com/you/notes.";
                    account = {*repository, core::utils::trim(str(token->text())), {}, {}};
                    if (account.token.empty())
                        account.token = present.token;
                    if (account.token.empty())
                        return "The token is missing.";
                    if (!workWithGitHub(window, "The repository is being looked at.", [&](const WorkProgress&, const std::atomic<bool>& cancelled) { lock = sync::tryRepository(account.repository, account.token, github::askServer(), cancelled); }))
                        return "It was cancelled.";
                    if (mustHaveVersions && lock.box.empty())
                        return "There is no vault in this repository yet. Send it from the other computer first: File, GitHub, Send to GitHub.";
                    return "";
                }))
                return std::nullopt;
            // Another token, and the rest as it was.
            if (account.repository == present.repository && !present.box.empty() && lock.box == present.box)
                return Connected{{account.repository, account.token, present.key, present.box}, false};
            const auto complete = lock.box.empty() ? chooseNewPassword(window, "Choose a password for GitHub", ABOUT_PASSWORD, account)
                                                   : askPassword(window, "The password of the vault on GitHub", "It is the one that was chosen on the computer that sent the vault first. It is asked only once on this one.", account, lock);
            if (!complete)
                return std::nullopt;
            return Connected{*complete, lock.box.empty()};
        }
    }

    bool workWithGitHub(QWidget* window, const std::string& header, const std::function<void(const WorkProgress&, const std::atomic<bool>&)>& task)
    {
        return work(window, header, [&](const WorkProgress& progress, const std::atomic<bool>& cancelled) {
            try
            {
                task(progress, cancelled);
                return true;
            }
            catch (const github::Cancelled&)
            {
                return false;
            }
        });
    }

    std::optional<sync::Account> askConnection(QWidget* window, const sync::Account& present)
    {
        const auto connected = connectTo(window, present, false);
        return connected ? std::optional(connected->account) : std::nullopt;
    }

    std::optional<sync::Account> askChangedPassword(QWidget* window, const sync::Link& link)
    {
        sync::Lock lock;
        if (!workWithGitHub(window, "The repository is being looked at.", [&](const WorkProgress&, const std::atomic<bool>& cancelled) { lock = sync::lockOf(link, cancelled); }))
            return std::nullopt;
        return askPassword(window, "The vault on GitHub has another password now", "It was changed on another computer. Write the new one.", link.account, lock);
    }

    std::optional<sync::Account> askNewPassword(QWidget* window, const sync::Account& present)
    {
        return chooseNewPassword(window, "Another password for GitHub",
                                 std::string(ABOUT_PASSWORD) + "\n\nThe vault is sent again with it at once, and the other computers ask for it. Versions that are there already still open with the password of before, until they are removed.", present);
    }

    std::optional<FetchedVault> fetchVault(QWidget* window)
    {
        try
        {
            const auto connected = connectTo(window, {}, true);
            if (!connected)
                return std::nullopt;
            sync::Link link;
            link.account = connected->account;
            sync::Found found;
            if (!workWithGitHub(window, "The repository is being looked at.", [&](const WorkProgress&, const std::atomic<bool>& cancelled) { found = sync::check(link, {}, cancelled); }))
                return std::nullopt;
            if (found.head.versions.empty())
                throw std::runtime_error("The vault in the repository cannot be read.");
            const sync::Version& version = found.head.present();
            const auto directory = askNewVault(window, "Open a vault from GitHub", "Version " + std::to_string(version.number) + ", which '" + version.computer + "' sent on " + core::utils::formatTime(version.time) + ", is put into a new folder of this name.", "Fetch it",
                                               link.account.repository.substr(link.account.repository.find('/') + 1));
            if (!directory)
                return std::nullopt;
            std::filesystem::create_directories(directory->parent_path());
            sync::Fetching fetching(directory->parent_path(), found.head.vault, version);
            if (!workWithGitHub(window, "The vault is being fetched from GitHub.", [&](const WorkProgress& progress, const std::atomic<bool>& cancelled) { fetching.fetch(link, progress, cancelled); }))
                return std::nullopt;
            fetching.makeVault(*directory, true);
            return FetchedVault{*directory, link.account};
        }
        catch (const std::exception& failure)
        {
            showError(window, "The vault could not be fetched from GitHub.", failure.what());
            return std::nullopt;
        }
    }

    std::optional<VersionChoice> showVersions(Host& host, const std::string& repository, const std::vector<sync::Version>& versions, int number)
    {
        Box dialog(owner(host), "Versions on GitHub", "The versions of this vault in " + repository);
        dialog.addClose();
        auto* open = dialog.addButton("Make a vault of it…", Box::Place::Accept);
        auto* remove = dialog.addButton("Remove it…", Box::Place::Left);
        auto* list = new Sized<RowList>(QSize(px(560), px(320)));
        for (const auto& each : versions)
        {
            std::string about = "from " + each.computer + ", " + core::utils::formatSize(static_cast<std::int64_t>(each.size));
            if (each.number == versions.front().number)
                about += ", the present one";
            if (each.number == number)
                about += ", this vault comes from it";
            if (each.isKept)
                about += "; another one was preferred to it, so it stays until you remove it";
            list->add({.lines = {{{"Version " + std::to_string(each.number), Run::Look::Bold}}, {{about, Run::Look::Small}}}, .end = core::utils::formatTime(each.time), .snippet = {}}, each.number);
        }
        const auto show = [=, present = versions.front().number] { remove->setEnabled(list->chosen().isValid() && list->chosen().toInt() != present); };
        QObject::connect(list, &QListWidget::itemSelectionChanged, list, show);
        list->setCurrentRow(0);
        show();
        auto* text = wrappedLabel("The last " + std::to_string(sync::MOST_VERSIONS) + " versions stay. One of them becomes a vault of its own in a new folder; the vault that is open is not touched.", "dim");
        dialog.setContent(column(8, {list, text}));
        dialog.setFirst(list);
        const auto* const pressed = dialog.wait();
        if ((pressed != open && pressed != remove) || !list->chosen().isValid())
            return std::nullopt;
        return VersionChoice{list->chosen().toInt(), pressed == remove};
    }
}
