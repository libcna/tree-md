#pragma once

#include <optional>
#include <string>

#include "core/Vault.hpp"

namespace treemd
{
    /// Notes with this tag are templates for new notes.
    inline constexpr const char* TEMPLATE_TAG = "template";
    /// The template of this title is used for daily notes, if there is one.
    inline constexpr const char* DAILY_TEMPLATE = "Daily note";

    /// What stands for {{date}} and the like.
    struct Moment
    {
        std::string date;    ///< "2026-12-23"
        std::string time;    ///< "18:05"
        std::string weekday; ///< "Wednesday"
        [[nodiscard]] static Moment now();
        /// The present time of another day.
        [[nodiscard]] static Moment ofDay(const std::string& date);
    };

    struct FilledText
    {
        std::string text;
        std::optional<std::size_t> caret; ///< where {{cursor}} stood
    };
    /// Replaces {{date}}, {{time}}, {{weekday}}, {{title}} and {{cursor}}. Anything else in braces stays.
    [[nodiscard]] FilledText fill(const std::string& text, const std::string& title, const Moment& moment);

    struct CreatedNote
    {
        Id id = 0;
        std::optional<std::size_t> caret;
        bool existed = false; ///< nothing was made: the note was there already
        std::string uuid{};   ///< of a note that was made
    };
    /// Makes a note with the text, the properties, the attachments and the tags of a template, but for TEMPLATE_TAG.
    [[nodiscard]] CreatedNote createFromTemplate(Vault& vault, Id templateId, Id treeId, std::optional<Id> parentId, const std::string& title, int position, const Moment& moment);

    /// The note that has the daily notes below it, if it was made already.
    [[nodiscard]] std::optional<NoteInfo> dailyNotesParent(Store& store);
    /// The note of the day, whose title is the date. It is made the first time, below the note "Daily notes", which is made
    /// in the tree @p treeId if the vault does not have it yet. The newest day stands first.
    [[nodiscard]] CreatedNote dailyNote(Vault& vault, Id treeId, const Moment& moment);
}
