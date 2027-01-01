#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "treemd/core/Vault.hpp"

// Whether a vault is whole: its database, and the files of its attachments. Nothing is changed.
namespace treemd::core
{
    struct WrongFile
    {
        NoteInfo note; ///< it may be in the trash
        Attachment attachment;
        bool missing = false;    ///< else the file has another size than when it was attached
        std::int64_t size = 0;   ///< of the file
    };
    struct VaultReport
    {
        std::vector<std::string> database; ///< what is wrong in it, as sentences; empty for a sound one
        bool searchDamaged = false;        ///< the index of the search does not fit the texts; Store::rebuildSearch() helps
        std::vector<WrongFile> files;
        std::vector<std::filesystem::path> strangers; ///< files among the attachments that belong to no note
        int notes = 0, attachments = 0;               ///< how many were looked at
        std::int64_t bytes = 0;                       ///< of the attachments that are there
        [[nodiscard]] bool isSound() const { return database.empty() && !searchDamaged && files.empty(); }
    };
    [[nodiscard]] VaultReport checkVault(Vault& vault);
}
