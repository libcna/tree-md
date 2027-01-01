#pragma once

#include <array>
#include <filesystem>
#include <string>

#include "treemd/core/Vault.hpp"

namespace treemd::core
{
    struct WebExport
    {
        std::filesystem::path directory; ///< the new directory with everything in it
        std::filesystem::path index;     ///< the page of the note that was exported, where one begins to read; of several the contents
        int notes = 0, files = 0;
        int missing = 0; ///< attachments whose files are not in the vault
    };

    /// Writes a note and all notes below it as web pages into a new directory inside of @p parent:
    ///
    ///     index.html        the note itself
    ///     pages/*.html      the notes below it, one page each
    ///     contents.html     all of them as a tree
    ///     tags.html         the tags with their notes, if there are any
    ///     files/<UUID>/     the attachments of each note
    ///     style.css
    ///
    /// A page has the path to the note, the tree around it, its tags, properties, text, attachments, the notes below it and
    /// those that link to it. The pages need no server and no scripts. Links between exported notes lead to their
    /// pages; links to other notes become plain text, so that nothing tells of notes that are not exported but their titles
    /// in the text itself. Nothing that exists is overwritten. Throws ModelError or std::filesystem::filesystem_error and
    /// leaves nothing behind if it fails.
    ///
    /// Several notes, none of which is below another one, go into one directory with the name of their tree. All of them are in
    /// "pages" then, and index.html has the tree of them.
    [[nodiscard]] WebExport exportWeb(Vault& vault, const std::vector<Id>& notes, const std::filesystem::path& parent, const std::array<std::string, 6>& headingColors);
}
