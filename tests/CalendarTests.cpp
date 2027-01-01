#include <gtest/gtest.h>

#include <chrono>
#include <fstream>
#include <thread>

#include "RemovedDirectory.hpp"
#include "treemd/core/Calendar.hpp"
#include "treemd/core/Inbox.hpp"
#include "treemd/core/Platform.hpp"
#include "treemd/core/Tasks.hpp"
#include "treemd/core/Templates.hpp"
#include "treemd/core/utils/Utils.hpp"

using namespace treemd::core;
using namespace treemd::core::utils;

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
    std::vector<Id> order;
    for (const auto& note : store.children(tree, store.info(late)->parentId))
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
    EXPECT_EQ(days.at("2026-12-24")[0].id, late);
    EXPECT_EQ(days.at("2026-12-24")[0].text, "2026-12-24");
    EXPECT_TRUE(days.at("2026-12-24")[1].done);
    Task monthly;
    monthly.treeId = tree;
    monthly.title = "monthly";
    monthly.deadline = "2025-12-31";
    monthly.repeatOn = "31";
    const Id last = tasks.save(monthly);
    const auto with = calendar(store, "2027-01-25", "2027-03-07", "2026-12-24");
    ASSERT_TRUE(with.contains("2027-01-31") && with.contains("2027-02-28"));
    ASSERT_EQ(with.at("2027-02-28").size(), 2u) << "a Sunday, too";
    EXPECT_EQ(with.at("2027-02-28").front().text, "monthly");
    EXPECT_TRUE(with.at("2027-02-28").front().again);
    EXPECT_EQ(with.size(), 6u) << "the Sundays, as both last days are Sundays";
    tasks.remove(last);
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
    for (const auto then = nowMillis(); nowMillis() == then;) // the names of the files, and so their order, begin with the time
        std::this_thread::yield();
    leaveForInbox(root, "and another");
    std::ofstream(root / "inbox" / "half.part") << "half";
    const auto made = takeInbox(vault, tree).notes;
    ASSERT_EQ(made.size(), 2u);
    EXPECT_EQ(store.pathText(made[0]), "T / Inbox / from outside");
    EXPECT_TRUE(takeInbox(vault, tree).notes.empty());
    EXPECT_TRUE(std::filesystem::exists(root / "inbox" / "half.part"));
    EXPECT_THROW(leaveForInbox(root / "nowhere", "x"), std::runtime_error);
    EXPECT_FALSE(std::filesystem::exists(root / "nowhere"));
}

TEST_F(DailyTest, AnIdeaBecomesOneNoteAlsoIfItsFileStays)
{
    using std::filesystem::perms;
    leaveForInbox(root, "only once");
    const auto inbox = std::filesystem::path(root) / "inbox";
    std::filesystem::permissions(inbox, perms::owner_read | perms::owner_exec);
    if (std::ofstream(inbox / "probe"))
    {
        std::filesystem::permissions(inbox, perms::owner_all);
        GTEST_SKIP() << "this system or this user is not stopped by permissions";
    }
    const auto first = takeInbox(vault, tree);
    EXPECT_EQ(first.notes.size(), 1u);
    EXPECT_NE(first.problem.find("cannot be removed"), std::string::npos);
    const auto again = takeInbox(vault, tree);
    EXPECT_TRUE(again.notes.empty());
    EXPECT_EQ(again.problem, first.problem) << "as long as the file is there";
    std::filesystem::permissions(inbox, perms::owner_all);
    EXPECT_TRUE(takeInbox(vault, tree).notes.empty());
    EXPECT_TRUE(std::filesystem::is_empty(inbox));
    EXPECT_EQ(store.setting("inbox.taken"), "");
    EXPECT_EQ(store.quickFind("only once").size(), 1u);
}

TEST_F(DailyTest, AnotherTextInAFileThatStaysIsNotLost)
{
    using std::filesystem::perms;
    const auto inbox = std::filesystem::path(root) / "inbox", away = std::filesystem::path(root) / "away";
    std::filesystem::create_directories(inbox);
    const auto write = [&](const std::string& text) {
        std::ofstream(inbox / "a:b.txt") << text;
        std::filesystem::last_write_time(inbox / "a:b.txt", std::filesystem::file_time_type::clock::now() - std::chrono::minutes(2));
    };
#if defined(_WIN32)
    GTEST_SKIP() << "a folder cannot be made read-only here";
#endif
    write("the first text");
    std::filesystem::permissions(inbox, perms::owner_read | perms::owner_exec);
    if (std::ofstream(inbox / "probe"))
    {
        std::filesystem::permissions(inbox, perms::owner_all);
        GTEST_SKIP() << "this user is not stopped by permissions";
    }
    EXPECT_EQ(takeInbox(vault, tree).notes.size(), 1u);
    write("the second text");
    const auto second = takeInbox(vault, tree).notes;
    ASSERT_EQ(second.size(), 1u);
    EXPECT_EQ(store.note(second[0])->title, "the second text");
    EXPECT_TRUE(takeInbox(vault, tree).notes.empty());

    // While the folder cannot be read or is away, nothing is forgotten.
    std::filesystem::permissions(inbox, perms::none);
    EXPECT_NE(takeInbox(vault, tree).problem.find("cannot be read"), std::string::npos);
    std::filesystem::permissions(inbox, perms::owner_all); // a folder that is read-only cannot be moved
    std::filesystem::rename(inbox, away);
    EXPECT_EQ(takeInbox(vault, tree).problem, "");
    std::filesystem::rename(away, inbox);
    EXPECT_TRUE(takeInbox(vault, tree).notes.empty());
    EXPECT_TRUE(std::filesystem::is_empty(inbox));
    EXPECT_EQ(store.setting("inbox.taken"), "");
    EXPECT_EQ(store.quickFind("the").size(), 2u);
}

TEST_F(DailyTest, AFileThatIsStillWrittenIsLeftAlone)
{
    const auto inbox = std::filesystem::path(root) / "inbox", file = inbox / "outside.txt";
    std::filesystem::create_directories(inbox);
    const auto isOld = [&] { std::filesystem::last_write_time(file, std::filesystem::file_time_type::clock::now() - std::chrono::minutes(2)); };
    std::ofstream out(file);
    out << "The first part" << std::flush;
    EXPECT_TRUE(takeInbox(vault, tree).notes.empty());
    // Also if the other program takes its time.
    isOld();
    EXPECT_TRUE(platform::isBeingWritten(file));
    const auto waiting = takeInbox(vault, tree);
    EXPECT_TRUE(waiting.notes.empty());
    EXPECT_NE(waiting.problem.find("is open in another program"), std::string::npos);
    out << " and the second" << std::flush;
    out.close();
    EXPECT_FALSE(platform::isBeingWritten(file));
    EXPECT_TRUE(takeInbox(vault, tree).notes.empty()) << "it may be opened again for more";
    std::ofstream(file, std::ios::app) << " and the third";
    EXPECT_TRUE(takeInbox(vault, tree).notes.empty());
    isOld();
    const auto taken = takeInbox(vault, tree);
    ASSERT_EQ(taken.notes.size(), 1u);
    EXPECT_EQ(taken.problem, "");
    EXPECT_EQ(store.note(taken.notes[0])->title, "The first part and the second and the third");
    EXPECT_FALSE(std::filesystem::exists(file));
}

TEST_F(DailyTest, NoNameOfAFileHidesThatItIsWritten)
{
    const auto inbox = std::filesystem::path(root) / "inbox";
    std::filesystem::create_directories(inbox);
    // The first one is as long as a name that Tree MD gives and begins with a number, too; the second one is such a name.
    const std::string looksLike = "2026-12-24-project-meeting-notes-december.txt", same = "1798132930000-" + newUuid() + ".txt";
    for (const auto& name : {looksLike, same})
    {
        SCOPED_TRACE(name);
        const auto file = inbox / name;
        std::ofstream out(file);
        out << "The first part" << std::flush;
        EXPECT_TRUE(takeInbox(vault, tree).notes.empty());
        out << " and the second" << std::flush;
        out.close();
        if (name == looksLike)
        {
            EXPECT_TRUE(takeInbox(vault, tree).notes.empty()) << "it may be opened again for more";
            std::filesystem::last_write_time(file, std::filesystem::file_time_type::clock::now() - std::chrono::minutes(2));
        }
        const auto taken = takeInbox(vault, tree);
        ASSERT_EQ(taken.notes.size(), 1u);
        EXPECT_EQ(store.note(taken.notes[0])->title, "The first part and the second");
        EXPECT_FALSE(std::filesystem::exists(file));
    }
}

TEST_F(DailyTest, AnEmptyFileWaitsForItsText)
{
    const auto inbox = std::filesystem::path(root) / "inbox";
    std::filesystem::create_directories(inbox);
    std::ofstream(inbox / "1.txt").flush();
    EXPECT_TRUE(takeInbox(vault, tree).notes.empty());
    EXPECT_TRUE(std::filesystem::exists(inbox / "1.txt")) << "somebody may be about to write it";
    std::filesystem::last_write_time(inbox / "1.txt", std::filesystem::file_time_type::clock::now() - std::chrono::hours(1));
    EXPECT_TRUE(takeInbox(vault, tree).notes.empty());
    EXPECT_FALSE(std::filesystem::exists(inbox / "1.txt"));
}

TEST_F(DailyTest, TooLongATextIsRefusedAtOnce)
{
    EXPECT_THROW(leaveForInbox(root, std::string(MOST_INBOX_BYTES + 1, 'x')), std::runtime_error);
    EXPECT_FALSE(std::filesystem::exists(std::filesystem::path(root) / "inbox"));
    // One that 0.3.0 has let in is not taken, but it is told.
    std::filesystem::create_directories(std::filesystem::path(root) / "inbox");
    std::ofstream(std::filesystem::path(root) / "inbox" / "1.txt") << std::string(MOST_INBOX_BYTES + 1, 'x');
    const auto taken = takeInbox(vault, tree);
    EXPECT_TRUE(taken.notes.empty());
    EXPECT_NE(taken.problem.find("too long"), std::string::npos);
}
