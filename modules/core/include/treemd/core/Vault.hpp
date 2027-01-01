#pragma once

#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "treemd/core/Platform.hpp"
#include "treemd/core/Store.hpp"

namespace treemd::core
{
    /// What can be said of a vault without opening it.
    struct VaultState
    {
        enum class Kind
        {
            Missing, ///< there is no database
            Ready,
            Older,  ///< opening it upgrades it, and older versions of the program cannot open it any more
            Newer,  ///< this version cannot open it
            Unreleased, ///< see Store::UNRELEASED
            Foreign ///< the database is of another program, or damaged
        };
        Kind kind = Kind::Missing;
        std::int64_t changedAt = 0; ///< the time of the file
        [[nodiscard]] bool canBeOpened() const { return kind == Kind::Ready || kind == Kind::Older; }
    };

    /// A directory that holds everything of one collection of notes:
    ///
    ///     <vault>/tree-md.sqlite3                    the notes (see Store)
    ///     <vault>/attachments/<UUID of the note>/    the files attached to one note, under their own names
    ///     <vault>/tree-md.lock                       locked by the program that has the vault open
    ///
    /// The files of a note stay where they are when the note is renamed or moved, because the directory is named by
    /// the UUID of the note, which never changes. They can be opened with any other program.
    class Vault
    {
    public:
        static constexpr const char* DATABASE_FILE = "tree-md.sqlite3";
        static constexpr const char* ATTACHMENTS_DIRECTORY = "attachments";

        /// Opens the vault in a directory and creates what is missing, the directory included. Throws ModelError if
        /// another program has it open, or if that cannot be found out: two editors would write over each other's texts.
        explicit Vault(std::filesystem::path directory);

        [[nodiscard]] const std::filesystem::path& directory() const { return directory_; }
        [[nodiscard]] std::filesystem::path attachmentsDirectory() const { return directory_ / ATTACHMENTS_DIRECTORY; }
        [[nodiscard]] Store& store() { return *store_; }
        /// Whether a directory holds a vault already.
        [[nodiscard]] static bool exists(const std::filesystem::path& directory);
        /// Only reads a few bytes of the database and its journal, so nothing changes and no lock is needed.
        [[nodiscard]] static VaultState look(const std::filesystem::path& directory);

        /// Removes the directories of notes that are not there any more.
        void removeFiles(const std::vector<std::string>& noteUuids);
        /// Makes the files of notes read-only if the note is protected, and writable if not. Those of notes in the trash stay.
        /// Within a transaction it waits until that is committed.
        void matchFiles(const std::vector<Id>& notes);
        void matchFilesNow(const std::vector<Id>& notes);
        /// A first tree with a note that explains the application, if the vault is new.
        void createFirstContent();

        /// @name Attachments
        /// @{
        /// Copies a file into the vault and records it. If the note has a file of that name already, the new one
        /// gets a number: "plan (2).pdf".
        Attachment attach(Id noteId, const std::filesystem::path& source);
        /// The same for data that is not in a file yet.
        Attachment attachData(Id noteId, const std::string& fileName, std::string_view data);
        [[nodiscard]] std::filesystem::path attachmentFile(const Attachment& attachment);
        /// The file of the attachment of that name, if the note has it.
        [[nodiscard]] std::optional<std::filesystem::path> attachmentFile(Id noteId, const std::string& fileName);
        /// Removes the record and the file.
        void removeAttachment(Id attachmentId);
        /// @}

        /// Store::setProtected(), which also makes the files of the notes read-only, so that programs that open them do not
        /// change them by accident.
        void setProtected(Id noteId, bool isProtected, bool descendants);
        /// Store::restoreNote(), and the files of the notes are read-only or not as the notes are protected or not.
        void restoreNote(Id noteId);

        /// @name Removing for good, files included
        /// @{
        void purgeNote(Id noteId);
        void emptyTrash();
        void deleteTree(Id treeId);
        /// The files of a note that could not be made after all.
        void discardFiles(const std::string& noteUuid) { removeFiles({noteUuid}); }
        /// @}

    private:
        [[nodiscard]] std::filesystem::path noteDirectory(const std::string& noteUuid) const { return attachmentsDirectory() / noteUuid; }
        /// The same for changing something there. Throws ModelError if it is a symbolic link or lies behind one: what is
        /// changed would be somewhere else.
        [[nodiscard]] std::filesystem::path ownDirectory(const std::string& noteUuid) const;
        [[nodiscard]] std::string freeName(Id noteId, const std::filesystem::path& directory, const std::string& wanted);

        std::filesystem::path directory_;
        std::unique_ptr<platform::FileLock> lock_;
        std::unique_ptr<Store> store_;
    };

    /// What the application remembers apart from any vault: which vault was open and where the window was. A file
    /// of lines "key=value". Several programs may be open at once, each with its own vault: save() writes only what this
    /// one has changed, and leaves what the others have written.
    class AppConfig
    {
    public:
        /// Reads the file if it exists.
        explicit AppConfig(std::filesystem::path file = defaultFile());
        [[nodiscard]] std::string get(const std::string& key, const std::string& fallback = {}) const;
        void set(const std::string& key, const std::string& value);
        void remove(const std::string& key);
        /// Says that the values are what this program goes by, and not changes of it: save() does not write them over those of
        /// another program. For values that are not in the file because they are the usual ones.
        void takeAsKnown() { changes_.clear(); }
        /// Writes the changes into the file. False if it could not be written, or if it could not be locked in two seconds,
        /// as when another program keeps it; the changes are kept then, and the next save() writes them.
        [[nodiscard]] bool save();

        /// The vaults that were open, the last one first.
        [[nodiscard]] std::vector<std::filesystem::path> vaults() const;
        /// Puts a vault at the front of vaults(), which keeps ten.
        void rememberVault(const std::filesystem::path& directory);
        void forgetVault(const std::filesystem::path& directory);
        /// Reads the vaults that other programs have opened since.
        void refreshVaults();

        /// "config" in platform::configDirectory().
        [[nodiscard]] static std::filesystem::path defaultFile();
        /// "vault" in platform::dataDirectory(): where a vault is made if the user names no other place.
        [[nodiscard]] static std::filesystem::path defaultVaultDirectory();

    private:
        using Values = std::map<std::string, std::string>;
        using Changes = std::map<std::string, std::optional<std::string>>;
        /// What was done to the list of vaults. The list itself is made when the file is locked: another program may have
        /// changed it since this one has read it.
        struct VaultChange
        {
            std::filesystem::path directory;
            bool isKnown = true; ///< false: to be forgotten
        };
        [[nodiscard]] static std::vector<std::filesystem::path> vaultsIn(const Values& values);
        static void apply(const Changes& changes, Values& values);
        static void apply(const VaultChange& change, Values& values);
        void takeVaults(const Values& from);
        /// Nothing if the file is not there or cannot be read.
        [[nodiscard]] static std::optional<Values> read(const std::filesystem::path& file);
        std::filesystem::path file_;
        Values values_; ///< as this program sees them
        Changes changes_; ///< since the last save(); nothing: the key was removed
        std::vector<VaultChange> vaultChanges_; ///< since the last save(), in their order
    };
}
