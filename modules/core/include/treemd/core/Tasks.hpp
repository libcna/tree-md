#pragma once

#include <array>
#include <optional>
#include <string>
#include <vector>

#include "treemd/core/Store.hpp"

namespace treemd::core
{
    /// Days as "2026-12-23", which can be compared as they are.
    [[nodiscard]] bool isDate(const std::string& text);
    [[nodiscard]] std::string addDays(const std::string& date, int days);
    /// How many days @p to is after @p from.
    [[nodiscard]] int daysBetween(const std::string& from, const std::string& to);
    [[nodiscard]] std::string today();
    /// 0 for a Monday, 6 for a Sunday.
    [[nodiscard]] int weekdayOf(const std::string& date);
    /// "monday" to "sunday".
    [[nodiscard]] const std::array<std::string, 7>& weekdays();
    /// What Task::repeatOn has for a text such as "Monday" or " 01": a day of the week or of the month. Nothing for others.
    [[nodiscard]] std::optional<std::string> repetitionOf(const std::string& text);

    /// Something to do. It belongs to a tree and, if the user wants, to one note of it.
    struct Task
    {
        Id id = 0;
        std::string uuid;
        Id treeId = 0;
        std::optional<Id> noteId;
        std::string title, description;
        std::string group;    ///< any name; empty for none
        std::string deadline; ///< a day; empty for none
        int repeatDays = 0;   ///< it comes again after so many days; 0: only once, or on repeatOn
        /// It comes again every week on this day, "monday" to "sunday", or every month on this one, "1" to "31"; that is the
        /// last day of a month that is shorter. Empty: after repeatDays, or only once.
        std::string repeatOn{};
        bool asap = false;    ///< to be done as soon as possible
        std::int64_t doneAt = 0;     ///< 0: open. A task that repeats is never done
        std::int64_t lastDoneAt = 0; ///< of a task that repeats
        std::int64_t createdAt = 0;
        std::string treeName, noteTitle; ///< to be shown; without a title if the note is in the trash

        [[nodiscard]] bool done() const { return doneAt != 0; }
        [[nodiscard]] bool repeats() const { return repeatDays > 0 || !repeatOn.empty(); }
        /// The first day after @p day, and after the deadline, on which it comes again; empty if it does not.
        [[nodiscard]] std::string next(const std::string& day) const;
        /// "after 7 days", "every Monday", "on day 1 of every month"; empty if it does not repeat.
        [[nodiscard]] std::string repetition() const;
        /// Its last day is over.
        [[nodiscard]] bool overdue(const std::string& day) const { return !done() && !deadline.empty() && deadline < day; }
    };

    /// Brings a note back to mind at a time.
    struct Reminder
    {
        Id id = 0;
        Id noteId = 0;
        std::string text; ///< why; may be empty
        int days = 0;     ///< after how many days it was asked for
        std::int64_t dueAt = 0;
        std::string noteTitle;
        Id treeId = 0; ///< that of the note
        std::string uuid{};
    };

    /// The tasks and the reminders of a vault.
    class Tasks
    {
    public:
        static constexpr int MAX_DAYS = 36500;
        explicit Tasks(Store& store) : store_(store) {}

        /// Stores a new task (id 0) or the changes of one, and gives its id. With a note, the tree is that of the note. One that
        /// comes on certain days and has no deadline gets the first of them.
        Id save(const Task& task);
        void remove(Id id);
        [[nodiscard]] std::optional<Task> task(Id id);
        [[nodiscard]] std::optional<Task> taskByUuid(const std::string& uuid);
        /// Open tasks first: what is wanted at once, then by the deadline. Done ones follow, the last one first.
        [[nodiscard]] std::vector<Task> all(bool withDone);
        [[nodiscard]] std::vector<Task> ofNote(Id noteId, bool withDone);
        [[nodiscard]] std::vector<Task> overdue(const std::string& day);
        /// The names of groups that are in use.
        [[nodiscard]] std::vector<std::string> groups();
        /// The task is done. One that repeats gets its next deadline after @p day instead; see Task::next(). Returns that
        /// deadline; empty if the task is over.
        std::string complete(Id id, const std::string& day);
        void reopen(Id id);
        /// When a task that repeats was done last; 0: never. To take back that it was ticked off.
        void setLastDone(Id id, std::int64_t time);

        Id remind(Id noteId, int days, const std::string& text, std::int64_t now);
        [[nodiscard]] std::optional<Reminder> reminder(Id id);
        [[nodiscard]] std::optional<Reminder> reminderByUuid(const std::string& uuid);
        [[nodiscard]] std::vector<Reminder> remindersOf(Id noteId);
        /// All that are waiting or whose time has come, by their time. Without those of notes in the trash.
        [[nodiscard]] std::vector<Reminder> reminders();
        /// Those whose time has come, the oldest first. Those of notes in the trash are silent.
        [[nodiscard]] std::vector<Reminder> due(std::int64_t now);
        void snooze(Id id, std::int64_t until);
        void removeReminder(Id id);

    private:
        [[nodiscard]] std::vector<Task> read(Statement rows) const;
        Store& store_;
    };
}
