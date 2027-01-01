#pragma once

#include <map>
#include <optional>
#include <string>

#include "treemd/core/Vault.hpp"

namespace treemd::core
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

    /// Makes a note with the text of another one, right behind it. The files that the text shows or links to come along, as it would
    /// be broken without them. Tags, properties and sources do only @p withDetails. The rest belongs to the one note: its other names,
    /// tasks and reminders, history, star, protection, the notes below it, and files that the text does not name.
    /// The copy of an encrypted note is encrypted; the key must be there then.
    [[nodiscard]] CreatedNote duplicateNote(Vault& vault, Id noteId, const std::string& title, bool withDetails);
    /// A title for the copy of a note that no note of its tree has: "Soup (copy)", "Soup (copy 2)".
    [[nodiscard]] std::string titleOfCopy(Store& store, const NoteInfo& note);

    /// The note that has the daily notes below it, if it was made already.
    [[nodiscard]] std::optional<NoteInfo> dailyNotesParent(Store& store);
    /// The daily notes from one day to another, both included. That of 2026-12-24 is "Daily notes / 2026 / 12 / 2026-12-24". One
    /// that is right below "Daily notes", as all were up to version 0.7.1, counts, too.
    [[nodiscard]] std::map<std::string, Id> dailyNotes(Store& store, const std::string& from, const std::string& to);
    /// The note of the day, whose title is the date. It is made the first time, with those of its month and its year, and with the
    /// note "Daily notes" in the tree @p treeId if the vault does not have it yet. The newest day, month and year stand first.
    [[nodiscard]] CreatedNote dailyNote(Vault& vault, Id treeId, const Moment& moment);
    /// Puts the daily notes that are right below "Daily notes", as all were up to version 0.7.1, below their months. One whose day
    /// has another note there already stays where it is. Returns how many were moved.
    int sortDailyNotes(Store& store);
}
