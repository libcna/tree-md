#include <gtest/gtest.h>

#include <fstream>

#include "RemovedDirectory.hpp"
#include "treemd/core/Backup.hpp"
#include "treemd/core/utils/Utils.hpp"

using namespace treemd;

TEST(AutomaticBackup, ComesOnceADayAndKeepsTheLastOnes)
{
    RemovedDirectory root{std::filesystem::temp_directory_path() / ("treemd-backup-" + treemd::core::utils::newUuid())};
    const std::int64_t day = 24LL * 3600 * 1000;
    std::int64_t now = treemd::core::utils::nowMillis();
    treemd::core::Vault vault(root / "vault"), other(root / "other");
    const treemd::core::Id note = vault.store().createNote(vault.store().createTree("T").id, std::nullopt, "N").id;
    treemd::core::BackupRules rules{1, 3, {}};
    const auto first = treemd::core::automaticBackup(vault, rules, now);
    ASSERT_TRUE(first);
    EXPECT_EQ(first->parent_path(), vault.directory() / "backups");
    EXPECT_FALSE(treemd::core::automaticBackup(vault, rules, now + 1000));
    EXPECT_FALSE(treemd::core::automaticBackup(vault, rules, now + day / 2));

    rules.folder = root / "together";
    std::filesystem::create_directories(rules.folder);
    std::ofstream(rules.folder / "tree-md-2020-01-01-0000.sqlite3") << "made by hand";
    ASSERT_TRUE(treemd::core::automaticBackup(other, rules, now));
    for (int i = 1; i <= 5; ++i)
    {
        vault.store().setContent(note, "day " + std::to_string(i));
        ASSERT_TRUE(treemd::core::automaticBackup(vault, rules, now + i * day));
    }
    const auto files = treemd::core::automaticBackups(vault, rules);
    ASSERT_EQ(files.size(), 3u);
    EXPECT_EQ(treemd::core::Store(files[0]).note(note)->content, "day 5");
    EXPECT_EQ(treemd::core::Store(files[2]).note(note)->content, "day 3");
    EXPECT_EQ(treemd::core::automaticBackups(other, rules).size(), 1u) << "that of another vault stays";
    EXPECT_TRUE(std::filesystem::exists(rules.folder / "tree-md-2020-01-01-0000.sqlite3"));

    rules.days = 0;
    EXPECT_FALSE(treemd::core::automaticBackup(vault, rules, now + 100 * day));
    // A folder that cannot be made: an error, and the next attempt is not put off for a day.
    rules = {1, 3, rules.folder / "tree-md-2020-01-01-0000.sqlite3" / "x"};
    EXPECT_ANY_THROW(treemd::core::automaticBackup(vault, rules, now + 100 * day));
    EXPECT_ANY_THROW(treemd::core::automaticBackup(vault, rules, now + 100 * day));
}

TEST(AutomaticBackup, AClockThatGoesBackRemovesNotTheNewOne)
{
    RemovedDirectory root{std::filesystem::temp_directory_path() / ("treemd-backup-" + treemd::core::utils::newUuid())};
    const std::int64_t day = 24LL * 3600 * 1000, now = treemd::core::utils::nowMillis();
    treemd::core::Vault vault(root / "vault");
    for (const int keep : {1, 2})
    {
        const treemd::core::BackupRules rules{1, keep, {}};
        ASSERT_TRUE(treemd::core::automaticBackup(vault, rules, now + 400 * day)) << "a clock that is wrong";
        std::vector<std::filesystem::path> made;
        for (int i = 0; i < 3; ++i)
        {
            const auto file = treemd::core::automaticBackup(vault, rules, now + i * day);
            ASSERT_TRUE(file);
            EXPECT_TRUE(std::filesystem::exists(*file));
            made.push_back(*file);
        }
        const auto files = treemd::core::automaticBackups(vault, rules);
        ASSERT_EQ(files.size(), static_cast<std::size_t>(keep));
        EXPECT_EQ(files.front(), made.back());
    }
}

TEST(AutomaticBackup, ACopyOfAVaultLeavesTheBackupsOfTheOriginal)
{
    RemovedDirectory root{std::filesystem::temp_directory_path() / ("treemd-backup-" + treemd::core::utils::newUuid())};
    const std::int64_t day = 24LL * 3600 * 1000, now = treemd::core::utils::nowMillis();
    treemd::core::BackupRules together{1, 2, root / "together"}, own{1, 2, {}};
    {
        treemd::core::Vault vault(root / "vault");
        // As version 0.3.0 has left it: with an identifier, but no place.
        vault.store().setSetting("vault.id", "0123456789abcdef");
        std::filesystem::create_directories(vault.directory() / "backups");
        std::ofstream(vault.directory() / "backups" / "tree-md-auto-01234567-2026-01-01-000000.sqlite3") << "of 0.3.0";
        EXPECT_EQ(automaticBackups(vault, own).size(), 1u) << "those in the vault itself are known again";
        for (int i = 0; i < 2; ++i)
            ASSERT_TRUE(treemd::core::automaticBackup(vault, together, now + i * day));
    }
    std::filesystem::copy(root / "vault", root / "copy", std::filesystem::copy_options::recursive);
    treemd::core::Vault vault(root / "vault"), copy(root / "copy");
    EXPECT_EQ(treemd::core::automaticBackups(vault, together).size(), 2u);
    EXPECT_TRUE(treemd::core::automaticBackups(copy, together).empty());
    for (int i = 2; i < 6; ++i)
        ASSERT_TRUE(treemd::core::automaticBackup(copy, together, now + i * day));
    EXPECT_EQ(treemd::core::automaticBackups(copy, together).size(), 2u);
    EXPECT_EQ(treemd::core::automaticBackups(vault, together).size(), 2u) << "nobody has removed them";
    // In the folder of the vault itself all are its own, also those that were copied with it.
    EXPECT_EQ(treemd::core::automaticBackups(copy, own).size(), 1u);
}
