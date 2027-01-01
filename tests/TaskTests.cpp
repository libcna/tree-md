#include <gtest/gtest.h>

#include <filesystem>

#include "treemd/core/Tasks.hpp"
#include "treemd/core/utils/Utils.hpp"

using namespace treemd::core;

namespace
{
    class TaskTest : public ::testing::Test
    {
    protected:
        Store store{":memory:"};
        Tasks tasks{store};
        Id tree = store.createTree("Home").id;

        Id add(const std::string& title, const std::string& deadline = {}, int repeat = 0, bool asap = false, std::optional<Id> note = std::nullopt)
        {
            Task task;
            task.treeId = tree;
            task.noteId = note;
            task.title = title;
            task.deadline = deadline;
            task.repeatDays = repeat;
            task.asap = asap;
            return tasks.save(task);
        }
        static std::vector<std::string> titles(const std::vector<Task>& list)
        {
            std::vector<std::string> result;
            for (const auto& task : list)
                result.push_back(task.title);
            return result;
        }
        using Titles = std::vector<std::string>;
    };
}

TEST(Dates, AreCountedByTheCalendar)
{
    EXPECT_TRUE(isDate("2028-02-29"));
    for (const char* wrong : {"2027-02-29", "2027-13-01", "2027-1-1", "", "tomorrow", "2027-01-011"})
        EXPECT_FALSE(isDate(wrong)) << wrong;
    EXPECT_EQ(addDays("2026-12-23", 30), "2027-01-22");
    EXPECT_EQ(daysBetween("2026-12-23", "2027-01-22"), 30);
    EXPECT_TRUE(isDate(today()));
}

TEST_F(TaskTest, AreOrderedByWhatIsUrgent)
{
    add("whenever");
    add("later", "2027-02-01");
    add("sooner", "2027-01-01");
    add("at once", {}, 0, true);
    const Id done = add("done", "2026-01-01");
    EXPECT_EQ(tasks.complete(done, "2026-12-23"), "");
    EXPECT_EQ(titles(tasks.all(false)), (Titles{"at once", "sooner", "later", "whenever"}));
    EXPECT_EQ(titles(tasks.all(true)).back(), "done");
    EXPECT_TRUE(tasks.overdue("2027-01-01").empty()) << "the last day still counts, and what is done is not overdue";
    EXPECT_EQ(titles(tasks.overdue("2027-01-02")), (Titles{"sooner"}));
    tasks.reopen(done);
    EXPECT_EQ(titles(tasks.overdue("2026-12-23")), (Titles{"done"}));
}

TEST_F(TaskTest, ComeAgainInTheirRhythm)
{
    const Id rent = add("rent", "2026-10-01", 30);
    EXPECT_EQ(tasks.complete(rent, "2026-10-01"), "2026-10-31");
    EXPECT_EQ(tasks.complete(rent, "2026-10-20"), "2026-11-30") << "done early";
    EXPECT_EQ(tasks.complete(rent, "2027-02-10"), "2027-02-28") << "those that were missed do not come one after another";
    EXPECT_FALSE(tasks.task(rent)->done());
    EXPECT_GT(tasks.task(rent)->lastDoneAt, 0);
    EXPECT_EQ(tasks.complete(add("without a deadline", {}, 7), "2026-12-23"), "2026-12-30");
}

TEST_F(TaskTest, ComeOnCertainDays)
{
    const auto task = [this](const std::string& on, const std::string& deadline) {
        Task made;
        made.treeId = tree;
        made.title = on;
        made.repeatOn = on;
        made.deadline = deadline;
        return tasks.save(made);
    };
    // 2026-12-28 is a Monday.
    EXPECT_EQ(weekdayOf("2026-12-28"), 0);
    EXPECT_EQ(weekdayOf("2023-12-31"), 6);
    const Id week = task(" Monday", "2026-12-28");
    EXPECT_EQ(tasks.task(week)->repeatOn, "monday");
    EXPECT_EQ(tasks.task(week)->repetition(), "every Monday");
    EXPECT_EQ(tasks.complete(week, "2026-12-28"), "2027-01-04");
    EXPECT_EQ(tasks.complete(week, "2027-01-02"), "2027-01-11") << "done early";
    EXPECT_EQ(tasks.complete(week, "2027-02-10"), "2027-02-15") << "those that were missed do not come one after another";
    EXPECT_FALSE(tasks.task(week)->done());
    EXPECT_EQ(tasks.complete(task("sunday", "2026-12-28"), "2026-12-28"), "2027-01-03") << "the first deadline may be another day";

    const Id month = task("01", "2026-12-01");
    EXPECT_EQ(tasks.task(month)->repeatOn, "1");
    EXPECT_EQ(tasks.task(month)->repetition(), "on day 1 of every month");
    EXPECT_EQ(tasks.complete(month, "2026-12-20"), "2027-01-01");
    const Id last = task("31", "2026-12-31");
    EXPECT_EQ(tasks.task(last)->repetition(), "on the last day of every month");
    EXPECT_EQ(tasks.complete(last, "2027-01-31"), "2027-02-28");
    EXPECT_EQ(tasks.complete(last, "2027-02-28"), "2027-03-31") << "not the 28th from now on";
    EXPECT_EQ(tasks.complete(task("30", "2028-01-30"), "2028-01-30"), "2028-02-29");
    EXPECT_EQ(tasks.complete(task("15", "2027-03-31"), "2027-03-31"), "2027-04-15");

    // Without a deadline it begins on the next of its days, which may be this one.
    const std::string begin = tasks.task(task(weekdays()[static_cast<std::size_t>(weekdayOf(today()))], {}))->deadline;
    EXPECT_EQ(begin, today());
    const std::string next = tasks.task(task("1", {}))->deadline;
    EXPECT_EQ(next.substr(8), "01");
    EXPECT_GE(next, today());
    EXPECT_LE(daysBetween(today(), next), 31);

    for (const char* wrong : {"someday", "0", "32", "-1", "1.5", "mon"})
        EXPECT_THROW(task(wrong, {}), ModelError) << wrong;
    Task both;
    both.treeId = tree;
    both.title = "both";
    both.repeatOn = "monday";
    both.repeatDays = 7;
    EXPECT_THROW(tasks.save(both), ModelError);
    // At the end of the years with four digits it is done at last.
    EXPECT_EQ(tasks.complete(task("monday", "9999-12-31"), "2026-12-28"), "");
    EXPECT_EQ(Task{}.next("2026-12-28"), "");
    EXPECT_EQ(Task{}.repetition(), "");
}

TEST_F(TaskTest, FollowTheirNote)
{
    const Id other = store.createTree("Work").id;
    const Id parent = store.createNote(tree, std::nullopt, "Parent").id, note = store.createNote(tree, parent, "Note").id;
    const Id task = add("t", {}, 0, false, note);
    EXPECT_EQ(tasks.task(task)->noteTitle, "Note");
    store.moveNote(parent, other, std::nullopt);
    EXPECT_EQ(tasks.task(task)->treeId, other) << "with the tree of the note";
    store.trashNote(parent);
    EXPECT_EQ(tasks.task(task)->noteTitle, "");
    (void)store.emptyTrash();
    ASSERT_TRUE(tasks.task(task).has_value()) << "the work is still to be done";
    EXPECT_FALSE(tasks.task(task)->noteId.has_value());
    (void)store.deleteTree(other);
    EXPECT_FALSE(tasks.task(task).has_value());
}

TEST_F(TaskTest, RefuseWhatMakesNoSense)
{
    EXPECT_THROW(add("  "), ModelError);
    EXPECT_THROW(add("x", "soon"), ModelError);
    EXPECT_THROW(add("x", {}, -1), ModelError);
    Task nowhere;
    nowhere.title = "x";
    EXPECT_THROW(tasks.save(nowhere), ModelError);
    Task changed = *tasks.task(add("x"));
    changed.group = " garden ";
    changed.description = "two\nlines";
    tasks.save(changed);
    EXPECT_EQ(tasks.groups(), (Titles{"garden"}));
    EXPECT_EQ(tasks.task(changed.id)->description, "two\nlines");
    tasks.remove(changed.id);
    EXPECT_THROW(tasks.save(changed), ModelError);
}

TEST_F(TaskTest, RemindersComeWhenTheirDaysAreOver)
{
    constexpr std::int64_t DAY = 86'400'000, NOW = 1'000 * DAY;
    const Id note = store.createNote(tree, std::nullopt, "Note").id;
    const Id reminder = tasks.remind(note, 3, " look again ", NOW);
    EXPECT_TRUE(tasks.due(NOW + 3 * DAY - 1).empty());
    ASSERT_EQ(tasks.due(NOW + 3 * DAY).size(), 1u);
    EXPECT_EQ(tasks.due(NOW + 3 * DAY)[0].text, "look again");
    EXPECT_EQ(tasks.due(NOW + 3 * DAY)[0].noteTitle, "Note");
    tasks.snooze(reminder, NOW + 5 * DAY);
    EXPECT_TRUE(tasks.due(NOW + 4 * DAY).empty());
    ASSERT_EQ(tasks.reminders().size(), 1u);
    EXPECT_EQ(tasks.reminders()[0].treeId, tree);
    store.trashNote(note);
    EXPECT_TRUE(tasks.reminders().empty());
    EXPECT_TRUE(tasks.due(NOW + 9 * DAY).empty()) << "a note in the trash is silent";
    store.restoreNote(note);
    EXPECT_EQ(tasks.due(NOW + 9 * DAY).size(), 1u);
    tasks.removeReminder(reminder);
    EXPECT_TRUE(tasks.remindersOf(note).empty());
    EXPECT_THROW(tasks.remind(note, 0, "", NOW), ModelError);
}
