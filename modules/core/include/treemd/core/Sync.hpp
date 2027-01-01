#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "treemd/core/FullBackup.hpp"
#include "treemd/core/GitHub.hpp"
#include "treemd/core/Secrets.hpp"
#include "treemd/core/Vault.hpp"

/// One vault on several computers, by way of a private repository on GitHub. A vault goes there and comes back as a whole: no note is
/// changed or put together from two, so nothing can go wrong between them.
///
/// Each time that it is sent it becomes a version with a number, on a branch of its own without a past:
///
///     v0013_2026-12-31_19-30-05
///         manifest          what the version consists of
///         files/<name>      pieces of the database and of the attachments
///     main
///         tree-md.json      which version is the present one, and those before it
///         README.md
///
/// All of it but numbers and times is encrypted here before it is sent. Pieces are named by a keyed hash of what is in them, so one
/// that did not change since the version before is not sent again.
///
/// What keeps one computer from writing over the work of the other:
/// - A computer knows from which version its vault comes (Base) and whether it was changed since. Clocks play no part in it.
/// - It sends only if this is still the present version, and otherwise tells the user (State::Both).
/// - The branch main is moved only from the commit that was read before; GitHub refuses it if another computer was faster.
/// - A version counts only when main names it. Before that it is read back and checked.
namespace treemd::core::sync
{
    /// The branches of so many versions stay; older ones are removed.
    inline constexpr std::size_t MOST_VERSIONS = 30;
    /// So many copies of what a version from GitHub took the place of stay in the vault.
    inline constexpr std::size_t MOST_COPIES = 3;

    /// How a vault is connected on this computer. It is kept in the configuration, never in the vault, which goes to GitHub.
    struct Account
    {
        std::string repository; ///< "owner/name"; empty: the vault is not connected
        std::string token;
        std::string key; ///< of the versions, see secrets::textOf()
        std::string box; ///< the same key, locked with the password
        [[nodiscard]] bool isSet() const { return !repository.empty(); }
        bool operator==(const Account&) const = default;
    };
    [[nodiscard]] Account accountOf(const AppConfig& config, const std::filesystem::path& vault);
    /// An account that is not set takes the connection away.
    void keepAccount(AppConfig& config, const std::filesystem::path& vault, const Account& account);

    struct Computer
    {
        std::string id;
        std::string name;
    };
    /// This one. It gets its identifier the first time, as two computers may have the same name.
    [[nodiscard]] Computer thisComputer(AppConfig& config);

    struct Link
    {
        Account account;
        Computer computer;
        github::Ask ask = github::askServer();
    };

    /// The version that the vault on this computer comes from. It is kept in the database, so a copy of that which is put back
    /// knows how old it is.
    struct Base
    {
        std::string vault; ///< an identifier that all computers share; empty if the vault was never sent or fetched
        int number = 0;
        std::string commit;
        std::string mark; ///< see Local::mark
        bool operator==(const Base&) const = default;
    };
    [[nodiscard]] Base baseOf(Store& store);
    void setBase(Store& store, const Base& base);

    /// What there is on this computer, as seen at one moment.
    struct Local
    {
        struct File
        {
            std::string note; ///< the UUID
            std::string name;
            std::filesystem::path path;
            std::uint64_t size = 0;
        };
        Base base;
        std::string contents; ///< a hash of all that belongs to the notes in the database
        std::string mark;     ///< the same with the names, sizes and times of the attached files. Another mark: something was changed
        std::vector<File> files;
        [[nodiscard]] bool isChanged() const { return base.vault.empty() || mark != base.mark; }
    };
    /// To be called in the thread that works with the vault. It reads the database, but not the attached files.
    [[nodiscard]] Local lookAt(Vault& vault);

    struct Version
    {
        int number = 0;
        std::string branch, commit;
        std::string computer; ///< its name
        std::int64_t time = 0;
        std::uint64_t size = 0;
        std::string contents; ///< a hash of the notes and the attached files, the same on each computer
        int format = 0;       ///< of the database
        std::string key;      ///< that it is encrypted with: it stays when the password is changed
        bool isKept = false;  ///< another one was preferred to it, so it is not removed by itself
    };
    /// A computer with changes that it has not sent yet.
    struct Work
    {
        Computer computer;
        std::int64_t since = 0;
    };
    /// What tree-md.json says.
    struct Head
    {
        std::string vault;
        std::vector<Version> versions; ///< the present one first
        std::vector<Work> works;
        [[nodiscard]] const Version& present() const { return versions.front(); }
    };

    enum class State
    {
        Empty,   ///< nothing was sent yet
        Same,
        Changed, ///< only here
        Newer,   ///< only there is something new
        Both,    ///< here and there: the user has to choose
        Locked,  ///< the password was changed on another computer
        Foreign  ///< the repository has the versions of another vault
    };
    struct Found
    {
        State state = State::Empty;
        Head head; ///< if it can be read
        std::optional<Base> known; ///< with State::Same: there is the same as here, though the vault does not know it yet. To be kept.
        /// The other computers that have not sent their changes.
        [[nodiscard]] std::vector<Work> others(const Computer& computer) const;
    };
    /// Compares this vault with the repository. In a thread of its own, like all that follows with @p cancelled; all of it
    /// throws std::runtime_error if something is wrong, and github::Cancelled.
    [[nodiscard]] Found check(const Link& link, const Local& local, const std::atomic<bool>& cancelled);

    /// @name Connecting
    /// @{
    /// What is found in a repository before the password is known.
    struct Lock
    {
        std::string box; ///< empty: nothing was sent there yet, so the password is still to be chosen
    };
    /// Sees whether the repository can be used: it is private, the token may write, and nothing else lies in it.
    [[nodiscard]] Lock tryRepository(const std::string& repository, const std::string& token, const github::Ask& ask, const std::atomic<bool>& cancelled);
    /// Puts a new key and its box into the account. This takes a moment.
    void choosePassword(Account& account, const std::string& password);
    /// The same with the key of the repository. False for a wrong password.
    [[nodiscard]] bool usePassword(Account& account, const Lock& lock, const std::string& password);
    /// Reads the box of the repository again, after State::Locked.
    [[nodiscard]] Lock lockOf(const Link& link, const std::atomic<bool>& cancelled);
    /// @}

    /// Tells the other computers that this one has changes, or that it has none any more. Nothing is written if they know.
    void tellWork(const Link& link, bool hasChanges, std::int64_t now, const std::atomic<bool>& cancelled);
    /// Takes a computer from the list of those with changes: it does not exist any more, perhaps.
    void forgetWork(const Link& link, const std::string& computerId, const std::atomic<bool>& cancelled);
    /// Removes a version that is not the present one.
    void removeVersion(const Link& link, int number, const std::atomic<bool>& cancelled);

    /// A folder for what is not finished, in the vault. It is gone when this is.
    class Workshop
    {
    public:
        explicit Workshop(const std::filesystem::path& parent);
        ~Workshop();
        Workshop(const Workshop&) = delete;
        Workshop& operator=(const Workshop&) = delete;
        [[nodiscard]] const std::filesystem::path& path() const { return path_; }

    private:
        std::filesystem::path path_;
    };

    /// Sends the vault as a new version.
    class Sending
    {
    public:
        /// Copies the database. To be called in the thread that works with the vault.
        explicit Sending(Vault& vault);
        /// The base that the vault has afterwards, to be kept with setBase(). Nothing if there is a newer version than the one that
        /// the vault comes from: then nothing was changed there. The user may have decided against the version @p over; it is
        /// kept beside the new one. With @p next the new version and the list are locked with another password.
        [[nodiscard]] std::optional<Base> send(const Link& link, int over, const std::optional<Account>& next, std::int64_t now, const WorkProgress& progress, const std::atomic<bool>& cancelled);
        /// Attachments without a file in the vault, which are not in the version either.
        [[nodiscard]] int missing() const { return missing_; }

    private:
        Workshop workshop_;
        std::filesystem::path database_;
        Local local_;
        int missing_ = 0;
    };

    /// Fetches a version.
    class Fetching
    {
    public:
        /// @p parent is where the unfinished folder is put: the vault itself, or the folder in which a new one will be. The files
        /// of @p present are not fetched again if they are the same.
        Fetching(const std::filesystem::path& parent, std::string vault, Version version, std::vector<Local::File> present = {});
        /// Fetches all pieces, and checks that they are what was sent and that the database is sound.
        void fetch(const Link& link, const WorkProgress& progress, const std::atomic<bool>& cancelled);
        /// Makes a vault of it, in a folder that is empty or not there yet. With @p isConnected the vault knows from which version
        /// it comes.
        void makeVault(const std::filesystem::path& directory, bool isConnected);
        struct Copy
        {
            std::filesystem::path path;
            bool isKept = false; ///< it has something that is nowhere else, so it is never removed by itself
        };
        /// Puts it in the place of a vault that no program has open. All that was there is copied into a folder in the vault before, which is
        /// a vault, too. That folder is kept with @p isKept, and also if the vault has changes that were not sent.
        Copy replace(const std::filesystem::path& vault, bool isKept, std::int64_t now);
        [[nodiscard]] const Version& version() const { return version_; }

    private:
        struct Attached
        {
            std::string note, name;
            bool isReadOnly = false;
            bool isPresent = false; ///< the vault has this very file already
        };
        void putInPlace(const std::filesystem::path& vault, const std::vector<std::pair<std::string, std::string>>& settings, const std::vector<Local::File>& before);
        [[nodiscard]] Base base(const std::string& mark) const { return {vault_, version_.number, version_.commit, mark}; }
        Workshop workshop_;
        std::string vault_;
        Version version_;
        std::vector<Local::File> present_;
        std::vector<Attached> files_;
    };
}
