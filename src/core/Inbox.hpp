#pragma once

#include <string>
#include <vector>

#include "core/Vault.hpp"

/// Ideas that are written down in a hurry become notes below the note "Inbox", the newest first.
namespace treemd
{
    /// Makes such a note. Its title is the first line; the text is there too if it is more than that. "Inbox" is made in the
    /// tree @p treeId if the vault does not have it yet; 0 stands for the first tree.
    Id addToInbox(Vault& vault, Id treeId, const std::string& text);

    /// Leaves a text for the program that has the vault open, or will open it next: only one program can write to a vault.
    /// Throws std::runtime_error if there is no vault or the text cannot be written.
    void leaveForInbox(const std::filesystem::path& vaultDirectory, const std::string& text);
    /// Makes notes of the texts that were left. Their files are removed.
    std::vector<Id> takeInbox(Vault& vault, Id treeId);
}
