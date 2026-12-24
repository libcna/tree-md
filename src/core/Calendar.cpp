#include "core/Calendar.hpp"

#include <chrono>
#include <cstdio>

#include "core/Tasks.hpp"
#include "core/Templates.hpp"
#include "core/Util.hpp"

namespace treemd
{
    std::map<std::string, std::vector<CalendarEntry>> calendar(Store& store, const std::string& from, const std::string& to, const std::string& today)
    {
        std::map<std::string, std::vector<CalendarEntry>> days;
        const auto within = [&](const std::string& day) { return from <= day && day <= to; };
        if (const auto parent = dailyNotesParent(store))
            for (const auto& note : store.children(parent->treeId, parent->id))
                if (isDate(note.title) && within(note.title))
                    days[note.title].push_back({CalendarEntry::Kind::DailyNote, note.id, note.id, note.title, {}, false, false, false});
        Tasks tasks(store);
        for (const auto& task : tasks.all(true))
        {
            if (task.deadline.empty())
                continue;
            CalendarEntry entry{CalendarEntry::Kind::Task, task.id, task.noteId.value_or(0), task.title, {}, task.done(), task.overdue(today), false};
            if (within(task.deadline))
                days[task.deadline].push_back(entry);
            if (task.repeatDays <= 0 || task.done())
                continue;
            entry.again = true;
            entry.overdue = false;
            // The first time that is not before the sheet; a sheet has 42 days.
            const int gap = daysBetween(task.deadline, from);
            for (int after = std::max(1, (gap + task.repeatDays - 1) / task.repeatDays) * task.repeatDays;; after += task.repeatDays)
            {
                const std::string day = addDays(task.deadline, after);
                if (day > to || after > Tasks::MAX_DAYS)
                    break;
                if (within(day) && day > today)
                    days[day].push_back(entry);
            }
        }
        for (const auto& reminder : tasks.reminders())
        {
            const std::string time = formatTime(reminder.dueAt);
            if (within(time.substr(0, 10)))
                days[time.substr(0, 10)].push_back({CalendarEntry::Kind::Reminder, reminder.id, reminder.noteId, reminder.text.empty() ? reminder.noteTitle : reminder.text, time.substr(11), false, false, false});
        }
        return days;
    }

    std::string firstOfSheet(const std::string& day)
    {
        const std::string first = day.substr(0, 8) + "01";
        // 2024-01-01 was a Monday.
        const int weekday = (daysBetween("2024-01-01", first) % 7 + 7) % 7;
        return addDays(first, -weekday);
    }

    std::string addMonths(const std::string& day, int months)
    {
        int year = 0;
        unsigned month = 1, number = 1;
        if (!isDate(day) || std::sscanf(day.c_str(), "%4d-%2u-%2u", &year, &month, &number) != 3)
            throw ModelError("'" + day + "' is not a date.");
        const auto wanted = std::chrono::year(year) / std::chrono::month(month) + std::chrono::months(months);
        const unsigned last = static_cast<unsigned>(std::chrono::year_month_day_last(wanted.year() / wanted.month() / std::chrono::last).day());
        char text[32];
        std::snprintf(text, sizeof text, "%04d-%02u-%02u", static_cast<int>(wanted.year()), static_cast<unsigned>(wanted.month()), std::min(number, last));
        return text;
    }
}
