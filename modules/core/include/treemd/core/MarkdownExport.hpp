#pragma once

#include <filesystem>
#include <string>

#include "treemd/core/Vault.hpp"

namespace treemd::core
{
    struct MarkdownExport
    {
        std::filesystem::path path; ///< what was made: a directory, or one file for a note that has nothing but its text
        std::filesystem::path note; ///< the file of the note that was exported, the first one of several
        int notes = 0, files = 0;
        int missing = 0; ///< attachments whose files are not in the vault
        int outside = 0; ///< links that lead to no note of the export, or not to a certain one
    };

    /// Writes a note and all notes below it as markdown files, whose directories are the tree:
    ///
    ///     Book/Book.md            a note with notes below it or attachments has a directory,
    ///     Book/cover.png          in which its attachments are
    ///     Book/Chapter 1.md       and the notes below it
    ///     Book/Chapter 2/Chapter 2.md
    ///
    /// Each file begins with what programs for markdown (Obsidian, Hugo, Pandoc, ...) know as front matter, in YAML: title,
    /// tags, properties, times, the order among its siblings, and the UUID. Then comes the text as it is, but for its links,
    /// which become links of plain markdown to the files: "[[Chapter 1|there]]" is "[there](<Chapter 1.md>)" then. A link
    /// that leads to no exported note stays as it was. Nothing that exists is overwritten. Throws ModelError or
    /// std::filesystem::filesystem_error and leaves nothing behind if it fails.
    ///
    /// Several notes, none of which is below another one, go into one directory with the name of their tree.
    [[nodiscard]] MarkdownExport exportMarkdown(Vault& vault, const std::vector<Id>& notes, const std::filesystem::path& parent);
}
