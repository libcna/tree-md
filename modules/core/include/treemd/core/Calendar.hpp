#pragma once

#include <map>
#include <string>
#include <vector>

#include "treemd/core/Store.hpp"

namespace treemd::core
{
    /// Something that belongs to a day.
    struct CalendarEntry
    {
        enum class Kind
        {
            DailyNote, ///< id: the note
            Task,      ///< id: the task, at its deadline
            Reminder   ///< id: the reminder
        };
        Kind kind = Kind::DailyNote;
        Id id = 0;
        Id noteId = 0; ///< the note it belongs to; 0 for a task of a tree
        std::string text;
        std::string time;     ///< of a reminder, "18:05"
        bool done = false;    ///< a task
        bool overdue = false; ///< a task
        bool again = false;   ///< a day on which a task that repeats will come again after its next deadline
    };
    /// What belongs to the days from @p from to @p to, both included. Days without anything are missing.
    [[nodiscard]] std::map<std::string, std::vector<CalendarEntry>> calendar(Store& store, const std::string& from, const std::string& to, const std::string& today);

    /// The Monday of the week in which the month of @p day begins: the first day of a sheet of six weeks.
    [[nodiscard]] std::string firstOfSheet(const std::string& day);
    /// The same day of another month, or its last day if it is shorter.
    [[nodiscard]] std::string addMonths(const std::string& day, int months);
}
