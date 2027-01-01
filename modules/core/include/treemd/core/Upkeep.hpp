#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "treemd/core/Vault.hpp"

// Looking after many notes at once: links that lead nowhere, files that nobody shows, and one text in place of another.
namespace treemd::core
{
    struct BrokenLink
    {
        NoteInfo source;
        std::string target; ///< a title that no note has, or the UUID of a note that is gone
    };
    struct LooseAttachment
    {
        NoteInfo note;
        Attachment attachment;
        bool missing = false; ///< its file is not there; else the text of the note does not mention it
    };
    /// What Upkeep finds. The texts of encrypted notes are not looked into.
    struct LinkReport
    {
        std::vector<BrokenLink> broken;
        std::vector<NoteInfo> alone; ///< notes without a link to or from another note
        std::vector<LooseAttachment> attachments;
    };
    [[nodiscard]] LinkReport checkLinks(Vault& vault);

    /// @name Replacing a text in many notes
    /// @{
    struct ReplaceOptions
    {
        std::string wanted, replacement;
        bool matchCase = false, wholeWords = false;
        Id treeId = 0; ///< only notes of this tree; 0: of all
    };
    struct TextPlace
    {
        std::size_t at = 0, length = 0;
        friend bool operator==(const TextPlace&, const TextPlace&) = default;
    };
    [[nodiscard]] std::vector<TextPlace> findAll(std::string_view text, const ReplaceOptions& options);
    [[nodiscard]] std::string replaceAll(std::string_view text, const ReplaceOptions& options);

    struct ReplaceHit
    {
        NoteInfo note;
        int count = 0;
        std::string before, after; ///< the first line that changes
    };
    struct ReplacePlan
    {
        std::vector<ReplaceHit> hits;
        int isProtected = 0; ///< notes that have the text but are protected
        int encrypted = 0;   ///< notes that were not looked into
    };
    /// What would change in the texts of the notes. Titles are not touched, and nothing is written.
    [[nodiscard]] ReplacePlan planReplace(Store& store, const ReplaceOptions& options);
    /// Changes these notes, all or none. Their states before are kept as versions. Returns how many places were changed.
    int applyReplace(Store& store, const ReplaceOptions& options, const std::vector<Id>& notes);
    /// @}
}
