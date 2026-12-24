#include <gtest/gtest.h>

#include <fstream>

#include "RemovedDirectory.hpp"
#include "core/Calendar.hpp"
#include "core/Inbox.hpp"
#include "core/Tasks.hpp"
#include "core/Templates.hpp"
#include "core/Util.hpp"

using namespace treemd;

namespace
{
    class DailyTest : public ::testing::Test
    {
    protected:
        RemovedDirectory root{std::filesystem::temp_directory_path() / ("treemd-daily-" + newUuid())};
        Vault vault{root};
        Store& store = vault.store();
        Id tree = store.createTree("T").id;
    };
}

TEST(Calendar, KnowsMonths)
{
    EXPECT_EQ(firstOfSheet("2026-12-24"), "2026-11-30");
    EXPECT_EQ(firstOfSheet("2026-06-01"), "2026-06-01") << "a month that begins with a Monday";
    EXPECT_EQ(firstOfSheet("2021-08-15"), "2021-07-26");
    EXPECT_EQ(addMonths("2026-12-24", 1), "2027-01-24");
    EXPECT_EQ(addMonths("2026-03-31", -1), "2026-02-28");
    EXPECT_EQ(addMonths("2024-01-31", 1), "2024-02-29");
    EXPECT_EQ(Moment::ofDay("2026-12-24").weekday, "Thursday");
}

TEST_F(DailyTest, TheDaysHaveTheirNotesTasksAndReminders)
{
    const Id late = dailyNote(vault, tree, Moment::ofDay("2026-12-24")).id;
    const Id early = dailyNote(vault, tree, Moment::ofDay("2026-12-01")).id;
    const Id middle = dailyNote(vault, tree, Moment::ofDay("2026-12-10")).id;
    EXPECT_TRUE(dailyNote(vault, tree, Moment::ofDay("2026-12-10")).existed);
    const auto parent = dailyNotesParent(store);
    ASSERT_TRUE(parent);
    std::vector<Id> order;
    for (const auto& note : store.children(tree, parent->id))
        order.push_back(note.id);
    EXPECT_EQ(order, (std::vector<Id>{late, middle, early})) << "the newest day first, whenever its note was made";

    Tasks tasks(store);
    Task task;
    task.treeId = tree;
    task.title = "weekly";
    task.deadline = "2026-12-20";
    task.repeatDays = 7;
    tasks.save(task);
    task = {};
    task.treeId = tree;
    task.title = "done";
    task.deadline = "2026-12-24";
    (void)tasks.complete(tasks.save(task), "2026-12-24");
    tasks.remind(late, 1, "look", nowMillis());

    const auto days = calendar(store, "2026-11-30", "2027-01-10", "2026-12-24");
    ASSERT_TRUE(days.contains("2026-12-20"));
    EXPECT_TRUE(days.at("2026-12-20").front().overdue);
    ASSERT_TRUE(days.contains("2026-12-27"));
    EXPECT_TRUE(days.at("2026-12-27").front().again);
    EXPECT_TRUE(days.contains("2027-01-03") && days.contains("2027-01-10"));
    ASSERT_GE(days.at("2026-12-24").size(), 2u);
    EXPECT_EQ(days.at("2026-12-24")[0].kind, CalendarEntry::Kind::DailyNote);
    EXPECT_TRUE(days.at("2026-12-24")[1].done);
    // A sheet far behind the deadline has the right days too.
    const auto later = calendar(store, "2027-06-28", "2027-08-08", "2026-12-24");
    ASSERT_TRUE(later.contains("2027-07-04"));
    EXPECT_EQ(later.size(), 6u);
    const std::string tomorrow = formatTime(tasks.reminders().front().dueAt).substr(0, 10);
    const auto present = calendar(store, tomorrow, tomorrow, today());
    ASSERT_TRUE(present.contains(tomorrow));
    EXPECT_EQ(present.at(tomorrow).back().text, "look");
}

TEST_F(DailyTest, IdeasGoToTheInbox)
{
    const Id first = addToInbox(vault, tree, "# Buy milk\r\n");
    const Id second = addToInbox(vault, tree, "A longer idea\n\nwith a text \xff.");
    const auto note = store.note(second);
    EXPECT_EQ(store.pathText(first), "T / Inbox / Buy milk");
    EXPECT_EQ(note->title, "A longer idea");
    EXPECT_EQ(note->content, "A longer idea\n\nwith a text ?.");
    EXPECT_EQ(store.children(tree, note->parentId).front().id, second) << "the newest first";
    const auto title = store.note(addToInbox(vault, 0, std::string(200, 'x')))->title;
    EXPECT_EQ(title, std::string(80, 'x') + "…");
    EXPECT_THROW(addToInbox(vault, tree, " \n"), ModelError);
    store.setProtected(*note->parentId, true, false);
    EXPECT_EQ(store.pathText(addToInbox(vault, tree, "still kept")), "T / still kept");
    store.setProtected(*note->parentId, false, false);

    // From another program.
    leaveForInbox(root, "from outside");
    leaveForInbox(root, "and another");
    std::ofstream(root / "inbox" / "half.part") << "half";
    const auto made = takeInbox(vault, tree);
    ASSERT_EQ(made.size(), 2u);
    EXPECT_EQ(store.pathText(made[0]), "T / Inbox / from outside");
    EXPECT_TRUE(takeInbox(vault, tree).empty());
    EXPECT_TRUE(std::filesystem::exists(root / "inbox" / "half.part"));
    EXPECT_THROW(leaveForInbox(root / "nowhere", "x"), std::runtime_error);
    EXPECT_FALSE(std::filesystem::exists(root / "nowhere"));
}
