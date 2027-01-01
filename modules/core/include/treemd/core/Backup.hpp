#pragma once

#include <optional>
#include <vector>

#include "treemd/core/Vault.hpp"

namespace treemd::core
{
    /// When copies of the database are made without being asked for.
    struct BackupRules
    {
        int days = 1;                 ///< a copy after so many days; 0: never
        int keep = 10;                ///< how many of these copies stay
        std::filesystem::path folder; ///< empty: "backups" in the vault
    };

    [[nodiscard]] std::filesystem::path backupFolder(const Vault& vault, const BackupRules& rules);
    /// The copies that automaticBackup() has made of this vault, the newest first. Copies that the user has made and
    /// those of other vaults in the same folder are not among them, also not those of a vault that this one is a copy of.
    [[nodiscard]] std::vector<std::filesystem::path> automaticBackups(Vault& vault, const BackupRules& rules);
    /// Makes a copy if the last one is old enough, and then removes the oldest ones beyond BackupRules::keep. The new
    /// file, or nothing if it was not time yet. Throws if the copy cannot be made; no old one is removed then.
    std::optional<std::filesystem::path> automaticBackup(Vault& vault, const BackupRules& rules, std::int64_t now);
}
