#include <gtest/gtest.h>

#include <filesystem>

#include "core/Tasks.hpp"
#include "core/Util.hpp"

using namespace treemd;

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
