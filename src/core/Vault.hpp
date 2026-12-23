#pragma once

#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/Store.hpp"

namespace treemd
{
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

        /// @name Removing for good, files included
        /// @{
        void purgeNote(Id noteId);
        void emptyTrash();
        void deleteTree(Id treeId);
        /// @}

    private:
        [[nodiscard]] std::filesystem::path noteDirectory(const std::string& noteUuid) const { return attachmentsDirectory() / noteUuid; }
        /// The same for changing something there. Throws ModelError if it is a symbolic link or lies behind one: what is
        /// changed would be somewhere else.
        [[nodiscard]] std::filesystem::path ownDirectory(const std::string& noteUuid) const;
        [[nodiscard]] std::string freeName(Id noteId, const std::filesystem::path& directory, const std::string& wanted);
        void removeFiles(const std::vector<std::string>& noteUuids);

        /// Holds the lock file as long as it exists.
        class Lock
        {
        public:
            explicit Lock(const std::filesystem::path& file);
            ~Lock();
            Lock(const Lock&) = delete;
            Lock& operator=(const Lock&) = delete;

        private:
            int descriptor_ = -1;
        };

        std::filesystem::path directory_;
        std::unique_ptr<Lock> lock_;
        std::unique_ptr<Store> store_;
    };

    /// What the application remembers apart from any vault: which vault was open and where the window was. A file
    /// of lines "key=value".
    class AppConfig
    {
    public:
        /// Reads the file if it exists.
        explicit AppConfig(std::filesystem::path file = defaultFile());
        [[nodiscard]] std::string get(const std::string& key, const std::string& fallback = {}) const;
        void set(const std::string& key, const std::string& value);
        /// Writes the file; false if it could not be written.
        bool save() const;

        /// $XDG_CONFIG_HOME/tree-md/config, or ~/.config/tree-md/config.
        [[nodiscard]] static std::filesystem::path defaultFile();
        /// $XDG_DATA_HOME/tree-md/vault, or ~/.local/share/tree-md/vault: the vault that is opened the first time.
        [[nodiscard]] static std::filesystem::path defaultVaultDirectory();

    private:
        std::filesystem::path file_;
        std::map<std::string, std::string> values_;
    };
}
