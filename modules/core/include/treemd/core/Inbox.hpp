#pragma once

#include <optional>
#include <string>
#include <vector>

#include "treemd/core/Vault.hpp"

/// Ideas that are written down in a hurry become notes below the note "Inbox", the newest first.
namespace treemd::core
{
    /// The note "Inbox", if it was made already. A vault has one.
    [[nodiscard]] std::optional<NoteInfo> inboxParent(Store& store);
    /// Makes such a note. Its title is the first line; the text is there too if it is more than that. "Inbox" is made in the
    /// tree @p treeId if the vault does not have it yet; 0 stands for the first tree.
    Id addToInbox(Vault& vault, Id treeId, const std::string& text);

    inline constexpr std::size_t MOST_INBOX_BYTES = 16 * 1024 * 1024;

    /// Leaves a text for the program that has the vault open, or will open it next: only one program can write to a vault.
    /// Throws std::runtime_error if there is no vault, the text is longer than MOST_INBOX_BYTES, or it cannot be written.
    void leaveForInbox(const std::filesystem::path& vaultDirectory, const std::string& text);
    struct TakenIdeas
    {
        std::vector<Id> notes;
        std::string problem; ///< what the user has to know of files that stay there; the same each time as long as they do
    };
    /// Makes notes of the texts that were left. Their files are removed. One that cannot be removed becomes only one note:
    /// the vault remembers it together with the note. If another text comes into such a file, that is a note of its own.
    /// A file that another program is still writing is left for the next time.
    TakenIdeas takeInbox(Vault& vault, Id treeId);
}
