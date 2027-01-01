#include "treemd/core/Tasks.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>

#include "treemd/core/Calendar.hpp"
#include "treemd/core/Templates.hpp"
#include "treemd/core/utils/Utils.hpp"

namespace treemd::core
{
    using namespace treemd::core::utils;
    namespace
    {
        using std::chrono::sys_days;
        using std::chrono::year_month_day;

        std::optional<sys_days> dayOf(const std::string& text)
        {
            int year = 0;
            unsigned month = 0, day = 0;
            char rest = 0;
            if (text.size() != 10 || text[4] != '-' || text[7] != '-' || std::sscanf(text.c_str(), "%4d-%2u-%2u%c", &year, &month, &day, &rest) != 3)
                return std::nullopt;
            const year_month_day date{std::chrono::year(year), std::chrono::month(month), std::chrono::day(day)};
            return date.ok() ? std::optional(sys_days(date)) : std::nullopt;
        }
        sys_days requireDay(const std::string& text)
        {
            const auto day = dayOf(text);
            if (!day)
                throw ModelError("'" + text + "' is not a date.");
            return *day;
        }

        const std::string SELECT_TASK = "SELECT t.id, t.uuid, t.tree_id, t.note_id, t.title, t.description, t.group_name, t.deadline, t.repeat_days, t.asap, t.done_at, t.last_done_at, t.created_at, "
                                        "tree.name, CASE WHEN n.deleted_at IS NULL THEN n.title END, t.repeat_on FROM task t JOIN tree ON tree.id = t.tree_id LEFT JOIN note n ON n.id = t.note_id ";
        constexpr const char* TASK_ORDER = " ORDER BY t.done_at != 0, t.done_at DESC, t.asap DESC, t.deadline = '', t.deadline, t.title, t.id";
        const std::string SELECT_REMINDER = "SELECT r.id, r.note_id, r.text, r.days, r.due_at, n.title, n.tree_id, r.uuid FROM reminder r JOIN note n ON n.id = r.note_id ";

        Reminder readReminder(const Statement& row)
        {
            return {row.integer(0), row.integer(1), row.text(2), row.number(3), row.integer(4), row.text(5), row.integer(6), row.text(7)};
        }
        std::vector<Reminder> readReminders(Statement rows)
        {
            std::vector<Reminder> result;
            while (rows.step())
                result.push_back(readReminder(rows));
            return result;
        }
    }

    bool isDate(const std::string& text) { return dayOf(text).has_value(); }

    std::string addDays(const std::string& date, int days)
    {
        const year_month_day result(requireDay(date) + std::chrono::days(days));
        char text[32];
        std::snprintf(text, sizeof text, "%04d-%02u-%02u", static_cast<int>(result.year()), static_cast<unsigned>(result.month()), static_cast<unsigned>(result.day()));
        return text;
    }

    int daysBetween(const std::string& from, const std::string& to) { return static_cast<int>((requireDay(to) - requireDay(from)).count()); }

    std::string today() { return Moment::now().date; }

    // 2024-01-01 was a Monday.
    int weekdayOf(const std::string& date) { return (daysBetween("2024-01-01", date) % 7 + 7) % 7; }

    const std::array<std::string, 7>& weekdays()
    {
        static const std::array<std::string, 7> NAMES{"monday", "tuesday", "wednesday", "thursday", "friday", "saturday", "sunday"};
        return NAMES;
    }

    std::optional<std::string> repetitionOf(const std::string& text)
    {
        const std::string name = foldCase(trim(text));
        if (std::ranges::contains(weekdays(), name))
            return name;
        if (name.empty() || name.size() > 2 || name.find_first_not_of("0123456789") != std::string::npos)
            return std::nullopt;
        const int day = std::stoi(name);
        return day >= 1 && day <= 31 ? std::optional(std::to_string(day)) : std::nullopt;
    }

    std::string Task::next(const std::string& day) const
    {
        const std::string from = std::max(deadline, day);
        if (from >= "9900")
            return {}; // a year has four digits here
        if (repeatDays > 0)
        {
            // From the deadline, so that a rent that is paid late does not come later every time.
            const std::string first = deadline.empty() ? day : deadline;
            return addDays(first, (daysBetween(first, from) / repeatDays + 1) * repeatDays);
        }
        if (repeatOn.empty())
            return {};
        if (const auto wanted = std::ranges::find(weekdays(), repeatOn); wanted != weekdays().end())
            return addDays(from, (static_cast<int>(wanted - weekdays().begin()) - weekdayOf(from) + 6) % 7 + 1);
        for (int months = 0;; ++months)
        {
            const std::string first = addMonths(from.substr(0, 8) + "01", months), last = addDays(addMonths(first, 1), -1);
            if (const std::string there = std::min(addDays(first, std::stoi(repeatOn) - 1), last); there > from)
                return there;
        }
    }

    std::string Task::repetition() const
    {
        if (repeatDays > 0)
            return "after " + std::to_string(repeatDays) + (repeatDays == 1 ? " day" : " days");
        if (repeatOn.empty())
            return {};
        if (std::ranges::contains(weekdays(), repeatOn))
            return "every " + std::string(1, static_cast<char>(repeatOn[0] - 'a' + 'A')) + repeatOn.substr(1);
        return repeatOn == "31" ? "on the last day of every month" : "on day " + repeatOn + " of every month";
    }

    std::vector<Task> Tasks::read(Statement rows) const
    {
        std::vector<Task> result;
        while (rows.step())
        {
            Task task;
            task.id = rows.integer(0);
            task.uuid = rows.text(1);
            task.treeId = rows.integer(2);
            task.noteId = rows.optionalInteger(3);
            task.title = rows.text(4);
            task.description = rows.text(5);
            task.group = rows.text(6);
            task.deadline = rows.text(7);
            task.repeatDays = rows.number(8);
            task.asap = rows.flag(9);
            task.doneAt = rows.integer(10);
            task.lastDoneAt = rows.integer(11);
            task.createdAt = rows.integer(12);
            task.treeName = rows.text(13);
            task.noteTitle = rows.isNull(14) ? std::string() : rows.text(14);
            task.repeatOn = rows.text(15);
            result.push_back(std::move(task));
        }
        return result;
    }

    Id Tasks::save(const Task& task)
    {
        Transaction transaction(store_.database());
        const std::string title = trim(task.title);
        if (title.empty())
            throw ModelError("A task needs a title.");
        if (!task.deadline.empty())
            (void)requireDay(task.deadline);
        if (task.repeatDays < 0 || task.repeatDays > MAX_DAYS)
            throw ModelError("A task can repeat after 1 to " + std::to_string(MAX_DAYS) + " days, or not at all.");
        const auto repeatOn = task.repeatOn.empty() ? std::optional(std::string()) : repetitionOf(task.repeatOn);
        if (!repeatOn || (task.repeatDays > 0 && !repeatOn->empty()))
            throw ModelError("A task can come again on a day of the week or on a day of the month from 1 to 31, and not after some days then.");
        Task begun = task;
        begun.repeatOn = *repeatOn;
        const std::string deadline = task.deadline.empty() && !repeatOn->empty() ? begun.next(addDays(today(), -1)) : task.deadline;
        Id treeId = task.treeId;
        if (task.noteId)
        {
            const auto note = store_.info(*task.noteId);
            if (!note)
                throw ModelError("The note does not exist.");
            treeId = note->treeId;
        }
        else if (!store_.tree(treeId))
            throw ModelError("The tree does not exist.");
        Id id = task.id;
        if (id == 0)
        {
            store_.database().run("INSERT INTO task(uuid, tree_id, note_id, title, description, group_name, deadline, repeat_days, repeat_on, asap, created_at) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)", newUuid(), treeId, task.noteId, title,
                                  task.description, trim(task.group), deadline, task.repeatDays, *repeatOn, task.asap, nowMillis());
            id = store_.database().lastInsertId();
        }
        else
        {
            if (!this->task(id))
                throw ModelError("The task does not exist any more.");
            store_.database().run("UPDATE task SET tree_id = ?, note_id = ?, title = ?, description = ?, group_name = ?, deadline = ?, repeat_days = ?, repeat_on = ?, asap = ? WHERE id = ?", treeId, task.noteId, title, task.description,
                                  trim(task.group), deadline, task.repeatDays, *repeatOn, task.asap, id);
        }
        transaction.commit();
        return id;
    }

    void Tasks::remove(Id id) { store_.database().run("DELETE FROM task WHERE id = ?", id); }

    std::optional<Task> Tasks::task(Id id)
    {
        auto found = read(store_.database().query(SELECT_TASK + "WHERE t.id = ?", id));
        return found.empty() ? std::nullopt : std::optional(std::move(found.front()));
    }

    std::optional<Task> Tasks::taskByUuid(const std::string& uuid)
    {
        auto found = read(store_.database().query(SELECT_TASK + "WHERE t.uuid = ?", uuid));
        return found.empty() ? std::nullopt : std::optional(std::move(found.front()));
    }

    std::vector<Task> Tasks::all(bool withDone) { return read(store_.database().query(SELECT_TASK + "WHERE (t.done_at = 0 OR ?)" + TASK_ORDER, withDone)); }
    std::vector<Task> Tasks::ofNote(Id noteId, bool withDone) { return read(store_.database().query(SELECT_TASK + "WHERE t.note_id = ? AND (t.done_at = 0 OR ?)" + TASK_ORDER, noteId, withDone)); }
    std::vector<Task> Tasks::overdue(const std::string& day) { return read(store_.database().query(SELECT_TASK + "WHERE t.done_at = 0 AND t.deadline != '' AND t.deadline < ?" + TASK_ORDER, day)); }

    std::vector<std::string> Tasks::groups()
    {
        std::vector<std::string> names;
        auto rows = store_.database().query("SELECT DISTINCT group_name FROM task WHERE group_name != '' ORDER BY skey(group_name), group_name");
        while (rows.step())
            names.push_back(rows.text(0));
        return names;
    }

    std::string Tasks::complete(Id id, const std::string& day)
    {
        Transaction transaction(store_.database());
        const auto found = task(id);
        if (!found)
            throw ModelError("The task does not exist any more.");
        const std::string next = found->next(day);
        if (!next.empty())
            store_.database().run("UPDATE task SET deadline = ?, last_done_at = ? WHERE id = ?", next, nowMillis(), id);
        else if (!found->done())
            store_.database().run("UPDATE task SET done_at = ? WHERE id = ?", nowMillis(), id);
        transaction.commit();
        return next;
    }

    void Tasks::reopen(Id id) { store_.database().run("UPDATE task SET done_at = 0 WHERE id = ?", id); }

    void Tasks::setLastDone(Id id, std::int64_t time) { store_.database().run("UPDATE task SET last_done_at = ? WHERE id = ?", time, id); }

    Id Tasks::remind(Id noteId, int days, const std::string& text, std::int64_t now)
    {
        const auto note = store_.info(noteId);
        if (!note || note->deleted)
            throw ModelError("The note does not exist.");
        if (days < 1 || days > MAX_DAYS)
            throw ModelError("A note can be brought to mind after 1 to " + std::to_string(MAX_DAYS) + " days.");
        store_.database().run("INSERT INTO reminder(uuid, note_id, text, days, due_at, created_at) VALUES (?, ?, ?, ?, ?, ?)", newUuid(), noteId, trim(text), days, now + days * std::int64_t{86'400'000}, now);
        return store_.database().lastInsertId();
    }

    std::optional<Reminder> Tasks::reminder(Id id)
    {
        auto rows = store_.database().query(SELECT_REMINDER + "WHERE r.id = ?", id);
        return rows.step() ? std::optional(readReminder(rows)) : std::nullopt;
    }
    std::optional<Reminder> Tasks::reminderByUuid(const std::string& uuid)
    {
        auto rows = store_.database().query(SELECT_REMINDER + "WHERE r.uuid = ?", uuid);
        return rows.step() ? std::optional(readReminder(rows)) : std::nullopt;
    }
    std::vector<Reminder> Tasks::remindersOf(Id noteId) { return readReminders(store_.database().query(SELECT_REMINDER + "WHERE r.note_id = ? ORDER BY r.due_at, r.id", noteId)); }
    std::vector<Reminder> Tasks::reminders() { return readReminders(store_.database().query(SELECT_REMINDER + "WHERE n.deleted_at IS NULL ORDER BY r.due_at, r.id")); }
    std::vector<Reminder> Tasks::due(std::int64_t now) { return readReminders(store_.database().query(SELECT_REMINDER + "WHERE r.due_at <= ? AND n.deleted_at IS NULL ORDER BY r.due_at, r.id", now)); }
    void Tasks::snooze(Id id, std::int64_t until) { store_.database().run("UPDATE reminder SET due_at = ? WHERE id = ?", until, id); }
    void Tasks::removeReminder(Id id) { store_.database().run("DELETE FROM reminder WHERE id = ?", id); }
}
