#include <gtest/gtest.h>

#include <fstream>

#include "RemovedDirectory.hpp"
#include "core/Backup.hpp"
#include "core/Util.hpp"

using namespace treemd;

TEST(AutomaticBackup, ComesOnceADayAndKeepsTheLastOnes)
{
    RemovedDirectory root{std::filesystem::temp_directory_path() / ("treemd-backup-" + newUuid())};
    const std::int64_t day = 24LL * 3600 * 1000;
    std::int64_t now = nowMillis();
    Vault vault(root / "vault"), other(root / "other");
    const Id note = vault.store().createNote(vault.store().createTree("T").id, std::nullopt, "N").id;
    BackupRules rules{1, 3, {}};
    const auto first = automaticBackup(vault, rules, now);
    ASSERT_TRUE(first);
    EXPECT_EQ(first->parent_path(), vault.directory() / "backups");
    EXPECT_FALSE(automaticBackup(vault, rules, now + 1000));
    EXPECT_FALSE(automaticBackup(vault, rules, now + day / 2));

    rules.folder = root / "together";
    std::filesystem::create_directories(rules.folder);
    std::ofstream(rules.folder / "tree-md-2020-01-01-0000.sqlite3") << "made by hand";
    ASSERT_TRUE(automaticBackup(other, rules, now));
    for (int i = 1; i <= 5; ++i)
    {
        vault.store().setContent(note, "day " + std::to_string(i));
        ASSERT_TRUE(automaticBackup(vault, rules, now + i * day));
    }
    const auto files = automaticBackups(vault, rules);
    ASSERT_EQ(files.size(), 3u);
    EXPECT_EQ(Store(files[0]).note(note)->content, "day 5");
    EXPECT_EQ(Store(files[2]).note(note)->content, "day 3");
    EXPECT_EQ(automaticBackups(other, rules).size(), 1u) << "that of another vault stays";
    EXPECT_TRUE(std::filesystem::exists(rules.folder / "tree-md-2020-01-01-0000.sqlite3"));

    rules.days = 0;
    EXPECT_FALSE(automaticBackup(vault, rules, now + 100 * day));
    // A folder that cannot be made: an error, and the next attempt is not put off for a day.
    rules = {1, 3, rules.folder / "tree-md-2020-01-01-0000.sqlite3" / "x"};
    EXPECT_ANY_THROW(automaticBackup(vault, rules, now + 100 * day));
    EXPECT_ANY_THROW(automaticBackup(vault, rules, now + 100 * day));
}
