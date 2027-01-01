#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "treemd/core/Vault.hpp"

/// A backup of a whole vault: one ZIP archive with the database and the files of the attachments, as they lie in the directory
/// of the vault. Unpacked by any program, it is a vault. What Tree MD has made for itself is not in it: the copies of the
/// database, the lock and the journal.
namespace treemd::core
{
    /// How far the work is: bytes that are done, of all. May be called from another thread than the one of the vault.
    using WorkProgress = std::function<void(std::uint64_t done, std::uint64_t all)>;

    /// What a backup will have in it. Exists as long as the backup is written, and takes its folder for unfinished files away then.
    class FullBackup
    {
    public:
        /// Copies the database, which has to be done by the thread that works with the vault, and looks what files there are.
        /// The archive will be @p file, which must not be there yet. Throws if the copy cannot be made or the disk is too full.
        FullBackup(Vault& vault, std::filesystem::path file);
        FullBackup(const FullBackup&) = delete;
        FullBackup& operator=(const FullBackup&) = delete;

        /// Writes the archive and reads all of it once more to see that it is right; only then it gets its name. May run in
        /// another thread, but nothing may be changed in the vault meanwhile. False if it was cancelled; throws if anything is
        /// wrong. Nothing is left behind in both cases, and nothing that is there is replaced.
        bool write(const WorkProgress& progress, const std::atomic<bool>& cancelled);

        [[nodiscard]] const std::filesystem::path& file() const { return file_; }
        [[nodiscard]] int attachments() const { return attachments_; }
        /// Attachments whose file is not in the vault, so it is not in the backup either.
        [[nodiscard]] int missing() const { return missing_; }

        /// "tree-md-full-<name of the vault>-2026-12-25-1805.zip" in @p folder, with a number if there is one already.
        [[nodiscard]] static std::filesystem::path freeFile(const Vault& vault, const std::filesystem::path& folder, std::int64_t now);

    private:
        struct Source
        {
            std::string name;
            std::filesystem::path file;
        };
        /// A new folder beside the archive for what is not finished. Nothing is written or removed outside of it before the
        /// archive is whole: what lies there under any name belongs to somebody else.
        struct Workshop
        {
            explicit Workshop(const std::filesystem::path& parent);
            ~Workshop();
            Workshop(const Workshop&) = delete;
            Workshop& operator=(const Workshop&) = delete;
            std::filesystem::path path;
        };
        /// Throws if the archive could not get its name there without the danger of replacing something: better now than when all is written.
        void tryRenaming() const;
        std::filesystem::path file_;
        Workshop workshop_;
        std::vector<Source> sources_;
        std::uint64_t bytes_ = 0;
        int attachments_ = 0, missing_ = 0;
    };

    /// Whether the archive is a full backup of a vault that this version can open. Empty, or what is wrong with it.
    [[nodiscard]] std::string whyNoFullBackup(const std::filesystem::path& file);
    /// Makes a vault of a full backup in @p directory, which must not be there or be empty. The vault gets its name only when
    /// it is whole. False if it was cancelled; throws if anything is wrong. Nothing is left behind in both cases.
    bool restoreFullBackup(const std::filesystem::path& file, const std::filesystem::path& directory, const WorkProgress& progress, const std::atomic<bool>& cancelled);
}
