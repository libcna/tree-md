#include <gtest/gtest.h>

#include <fstream>
#include <sstream>

#include "RemovedDirectory.hpp"
#include "treemd/core/FullBackup.hpp"
#include "treemd/core/Platform.hpp"
#include "treemd/core/utils/Utils.hpp"
#include "treemd/core/Zip.hpp"

#if defined(__linux__)
#include <cerrno>
#include <fcntl.h>
#include <sys/syscall.h>
#include <unistd.h>

// These take the place of those of the system in this program, so that a test can have a file system that knows neither.
namespace
{
    bool knowsNoSafeRenaming = false;
}
extern "C" int renameat2(int fromFolder, const char* from, int toFolder, const char* to, unsigned flags) noexcept
{
    if (knowsNoSafeRenaming && flags != 0)
        return errno = EINVAL, -1;
    return static_cast<int>(syscall(SYS_renameat2, fromFolder, from, toFolder, to, flags));
}
extern "C" int link(const char* from, const char* to) noexcept
{
    if (knowsNoSafeRenaming)
        return errno = EPERM, -1;
    return static_cast<int>(syscall(SYS_linkat, AT_FDCWD, from, AT_FDCWD, to, 0));
}
#endif

using namespace treemd::core;
using namespace treemd::core::utils;

namespace fs = std::filesystem;

namespace
{
    const std::atomic<bool> GO{false};

    void write(const fs::path& file, const std::string& text)
    {
        fs::create_directories(file.parent_path());
        std::ofstream(file, std::ios::binary) << text;
    }
    std::string read(const fs::path& file)
    {
        std::ifstream in(file, std::ios::binary);
        std::ostringstream text;
        text << in.rdbuf();
        return text.str();
    }
    int count(const fs::path& folder)
    {
        return static_cast<int>(std::distance(fs::directory_iterator(folder), fs::directory_iterator()));
    }
    std::string failureOf(const std::function<void()>& work)
    {
        try
        {
            work();
        }
        catch (const std::exception& failure)
        {
            return failure.what();
        }
        return {};
    }
}

TEST(Zip, GivesBackWhatWasPutIn)
{
    RemovedDirectory root{fs::temp_directory_path() / ("treemd-zip-" + newUuid())};
    std::string big;
    for (int i = 0; i < 200'000; ++i)
        big += static_cast<char>(i * 7 + i / 256);
    write(root / "big", big);
    write(root / "empty", "");
    write(root / "small", "123456789"); // whose CRC-32 is the one that the standard gives
    fs::permissions(root / "small", fs::perms::owner_write, fs::perm_options::remove);
    // Also with everything in the form for more than 4 GB.
    for (const std::uint64_t large : {std::uint64_t{0xFFFF0000}, std::uint64_t{5}})
    {
        const auto file = root / ("archive" + std::to_string(large) + ".zip");
        {
            zip::Writer archive(file, large);
            archive.add("a/big", root / "big");
            archive.add("a/empty", root / "empty");
            archive.add("Žluťoučký kůň.txt", root / "small");
            EXPECT_ANY_THROW(archive.add("none", root / "none"));
            archive.finish();
        }
        zip::Reader archive(file);
        ASSERT_EQ(archive.entries().size(), 3u);
        EXPECT_EQ(archive.entries()[2].name, "Žluťoučký kůň.txt");
        EXPECT_EQ(archive.entries()[2].crc, 0xCBF43926U);
        EXPECT_TRUE(archive.entries()[2].readOnly);
        EXPECT_FALSE(archive.entries()[0].readOnly);
        const auto out = root / ("out" + std::to_string(large));
        fs::create_directories(out);
        std::uint64_t bytes = 0;
        archive.read(archive.entries()[0], out / "0", [&](std::uint64_t more) { bytes += more; });
        archive.read(archive.entries()[1], out / "1");
        archive.read(archive.entries()[2], out / "2");
        EXPECT_EQ(bytes, big.size());
        EXPECT_EQ(read(out / "0"), big);
        EXPECT_EQ(read(out / "1"), "");
        EXPECT_EQ(read(out / "2"), "123456789");
        EXPECT_EQ(std::chrono::floor<std::chrono::seconds>(fs::last_write_time(out / "0")), std::chrono::floor<std::chrono::seconds>(fs::last_write_time(root / "big")));
        EXPECT_ANY_THROW(archive.read(archive.entries()[1], out / "0")) << "what is there is not replaced";
        EXPECT_EQ(read(out / "0"), big);
    }
}

TEST(Zip, ADamagedArchiveIsAnErrorAndNothingWorse)
{
    RemovedDirectory root{fs::temp_directory_path() / ("treemd-zip-" + newUuid())};
    write(root / "one", "The first text");
    write(root / "two", "The second one");
    for (const std::uint64_t large : {std::uint64_t{0xFFFF0000}, std::uint64_t{5}})
    {
        zip::Writer archive(root / "good.zip", large);
        archive.add("one", root / "one");
        archive.add("two", root / "two");
        archive.finish();
        const std::string good = read(root / "good.zip");
        const auto works = [&](const std::string& bytes) {
            write(root / "bad.zip", bytes);
            return failureOf([&] {
                       zip::Reader reader(root / "bad.zip");
                       if (reader.entries().size() != 2)
                           throw std::runtime_error("not all");
                       for (const auto& entry : reader.entries())
                           reader.read(entry);
                   }).empty();
        };
        ASSERT_TRUE(works(good));
        for (std::size_t length = 0; length < good.size(); ++length)
            EXPECT_FALSE(works(good.substr(0, length))) << length;
        // Whatever byte is wrong: no crash. A changed text is always noticed.
        for (std::size_t at = 0; at < good.size(); ++at)
            for (const char other : {'\0', '\xFF', '\x7F'})
            {
                std::string bad = good;
                bad[at] = other;
                (void)works(bad);
            }
        std::string bad = good;
        bad[good.find("second")] = 'S';
        EXPECT_FALSE(works(bad));
    }
}

TEST(FullBackup, HasTheNotesAndTheFilesAndMakesAVaultOfThem)
{
    RemovedDirectory root{fs::temp_directory_path() / ("treemd-full-" + newUuid())};
    fs::path file;
    std::string uuid;
    {
        Vault vault(root / "My vault");
        Store& store = vault.store();
        const Id tree = store.createTree("T").id;
        const auto note = store.createNote(tree, std::nullopt, "With files"), locked = store.createNote(tree, std::nullopt, "Locked"), gone = store.createNote(tree, std::nullopt, "Gone");
        uuid = note.uuid;
        store.setContent(note.id, "The text");
        (void)vault.attachData(note.id, "plán.txt", "the plan");
        (void)vault.attachData(locked.id, "kept.bin", std::string(300'000, 'x'));
        vault.setProtected(locked.id, true, false);
        fs::remove(vault.attachmentFile(vault.attachData(gone.id, "lost.txt", "lost")));
        write(root / "My vault" / "inbox" / "idea.txt", "An idea");
        write(root / "My vault" / "backups" / "old.sqlite3", "old");
        write(root / "My vault" / "attachments" / "of nobody.txt", "x");

        fs::create_directories(root / "disk");
        file = FullBackup::freeFile(vault, root / "disk", nowMillis());
        EXPECT_TRUE(startsWith(file.filename().string(), "tree-md-full-My vault-20")) << file;
        FullBackup backup(vault, file);
        EXPECT_EQ(backup.attachments(), 2);
        EXPECT_EQ(backup.missing(), 1);
        std::uint64_t last = 0, whole = 0;
        ASSERT_TRUE(backup.write([&](std::uint64_t done, std::uint64_t all) {
            EXPECT_GE(done, last);
            last = done;
            whole = all;
        }, GO));
        EXPECT_EQ(last, whole);
        EXPECT_NE(FullBackup::freeFile(vault, root / "disk", nowMillis()), file);
        store.setContent(note.id, "Changed after the backup");
    }
    EXPECT_EQ(count(root / "disk"), 1) << "nothing is left beside the archive";
    EXPECT_EQ(whyNoFullBackup(file), "");

    ASSERT_TRUE(restoreFullBackup(file, root / "new" / "Restored", {}, GO));
    EXPECT_EQ(count(root / "new"), 1);
    EXPECT_FALSE(fs::exists(root / "new" / "Restored" / "backups"));
    EXPECT_EQ(read(root / "new" / "Restored" / "inbox" / "idea.txt"), "An idea");
    {
        Vault vault(root / "new" / "Restored");
        const auto note = vault.store().infoByUuid(uuid);
        ASSERT_TRUE(note);
        EXPECT_EQ(vault.store().note(note->id)->content, "The text");
        const auto plan = vault.attachmentFile(note->id, "plán.txt");
        ASSERT_TRUE(plan);
        EXPECT_EQ(read(*plan), "the plan");
        const auto locked = vault.store().resolveLink("Locked").front();
        EXPECT_EQ(fs::status(*vault.attachmentFile(locked.id, "kept.bin")).permissions() & fs::perms::owner_write, fs::perms::none) << "it is still protected";
    }
    // Not over anything that is there, but into an empty folder.
    EXPECT_NE(failureOf([&] { (void)restoreFullBackup(file, root / "new" / "Restored", {}, GO); }), "");
    fs::create_directories(root / "new" / "Empty");
    EXPECT_TRUE(restoreFullBackup(file, root / "new" / "Empty", {}, GO));
    EXPECT_TRUE(Vault::look(root / "new" / "Empty").canBeOpened());
}

TEST(FullBackup, LeavesNothingBehindWhenItIsCancelledOrFails)
{
    RemovedDirectory root{fs::temp_directory_path() / ("treemd-full-" + newUuid())};
    Vault vault(root / "vault");
    const auto note = vault.store().createNote(vault.store().createTree("T").id, std::nullopt, "N");
    (void)vault.attachData(note.id, "a.bin", std::string(600'000, 'a'));
    vault.setProtected(note.id, true, false);
    fs::create_directories(root / "disk");
    const auto file = root / "disk" / "b.zip";
    // At any time, also while it is read again.
    for (const int calls : {0, 1, 3, 8})
    {
        std::atomic<bool> cancelled = calls == 0;
        int heard = 0;
        FullBackup backup(vault, file);
        EXPECT_FALSE(backup.write([&](std::uint64_t, std::uint64_t) { cancelled = ++heard >= calls; }, cancelled)) << calls;
        EXPECT_FALSE(fs::exists(file));
    }
    EXPECT_EQ(count(root / "disk"), 0);
    {
        FullBackup backup(vault, file);
        ASSERT_TRUE(backup.write({}, GO));
        EXPECT_NE(failureOf([&] { (void)backup.write({}, GO); }), "") << "nothing is replaced";
    }
    for (const int calls : {0, 2, 4})
    {
        std::atomic<bool> cancelled = calls == 0;
        int heard = 0;
        EXPECT_FALSE(restoreFullBackup(file, root / "disk" / "again", [&](std::uint64_t, std::uint64_t) { cancelled = ++heard >= calls; }, cancelled)) << calls;
    }
    std::string bytes = read(file);
    bytes[bytes.find("aaaaaaaa") + 500'000] = 'b';
    write(root / "disk" / "bad.zip", bytes);
    EXPECT_NE(failureOf([&] { (void)restoreFullBackup(root / "disk" / "bad.zip", root / "disk" / "again", {}, GO); }), "");
    EXPECT_EQ(count(root / "disk"), 2) << "only the two archives";
}

TEST(FullBackup, WhatLiesBesideTheArchiveIsLeftAlone)
{
    RemovedDirectory root{fs::temp_directory_path() / ("treemd-full-" + newUuid())};
    Vault vault(root / "vault");
    (void)vault.store().createTree("T");
    const auto file = root / "disk" / "backup.zip";
    // Of the user, under names that something unfinished could have.
    write(root / "disk" / "backup.zip.part" / "mine.txt", "mine");
    write(root / "disk" / "backup.zip.database.part", "mine, too");
    for (const bool cancel : {true, false})
    {
        const std::atomic<bool> cancelled = cancel;
        FullBackup backup(vault, file);
        EXPECT_EQ(backup.write({}, cancelled), !cancel);
    }
    EXPECT_EQ(whyNoFullBackup(file), "");
    // One that came while the backup was written.
    {
        FullBackup backup(vault, root / "disk" / "second.zip");
        write(root / "disk" / "second.zip", "came meanwhile");
        EXPECT_NE(failureOf([&] { (void)backup.write({}, GO); }), "");
    }
    EXPECT_EQ(read(root / "disk" / "second.zip"), "came meanwhile");
    EXPECT_EQ(read(root / "disk" / "backup.zip.part" / "mine.txt"), "mine");
    EXPECT_EQ(read(root / "disk" / "backup.zip.database.part"), "mine, too");
    EXPECT_EQ(count(root / "disk"), 4);
    // The same for what is restored.
    write(root / "disk" / "vault.restoring" / "mine.txt", "mine");
    EXPECT_NE(failureOf([&] { (void)restoreFullBackup(file, root / "disk" / "vault", {}, GO); }), "");
    EXPECT_EQ(read(root / "disk" / "vault.restoring" / "mine.txt"), "mine");
}

TEST(FullBackup, WhatComesToTheTargetMeanwhileIsLeftAlone)
{
    RemovedDirectory root{fs::temp_directory_path() / ("treemd-full-" + newUuid())};
    {
        Vault vault(root / "vault");
        (void)vault.store().createTree("T");
        FullBackup backup(vault, root / "backup.zip");
        ASSERT_TRUE(backup.write({}, GO));
    }
    const auto target = root / "disk" / "vault";
    // Something is put there while the archive is unpacked.
    const auto restoring = [&](const std::function<void()>& meanwhile) {
        bool isDone = false;
        return failureOf([&] {
            (void)restoreFullBackup(root / "backup.zip", target, [&](auto&&...) {
                if (!std::exchange(isDone, true))
                    meanwhile();
            }, GO);
        });
    };
    EXPECT_NE(restoring([&] { write(target, "mine"); }), "");
    EXPECT_TRUE(fs::is_regular_file(target));
    EXPECT_EQ(read(target), "mine");
    EXPECT_EQ(count(root / "disk"), 1) << "nothing unfinished is left";
    fs::remove(target);
    EXPECT_NE(restoring([&] { write(target / "mine.txt", "mine"); }), "");
    EXPECT_EQ(read(target / "mine.txt"), "mine");
    EXPECT_EQ(count(target), 1);
    fs::remove_all(target);
    // An empty folder is what may be there, before and meanwhile.
    EXPECT_EQ(restoring([&] { fs::create_directory(target); }), "");
    EXPECT_TRUE(fs::exists(target / Vault::DATABASE_FILE));
    fs::remove_all(target);
    fs::create_directory(target);
    EXPECT_EQ(restoring([] {}), "");
    EXPECT_TRUE(fs::exists(target / Vault::DATABASE_FILE));
#if !defined(_WIN32)
    fs::remove_all(target);
    fs::create_directory(root / "disk" / "real");
    fs::create_directory_symlink("real", target);
    EXPECT_EQ(restoring([] {}), "");
    EXPECT_TRUE(fs::is_symlink(target));
    EXPECT_TRUE(fs::exists(root / "disk" / "real" / Vault::DATABASE_FILE));
    fs::remove(target);
    EXPECT_NE(restoring([&] { fs::create_directory_symlink("real", target); }), "");
    EXPECT_TRUE(fs::is_symlink(target));
#endif
}

#if defined(__linux__)
TEST(FullBackup, NothingIsWrittenWhereAFileCouldBeReplaced)
{
    RemovedDirectory root{fs::temp_directory_path() / ("treemd-full-" + newUuid())};
    Vault vault(root / "vault");
    (void)vault.store().createTree("T");
    fs::create_directory(root / "disk");
    {
        FullBackup backup(vault, root / "disk" / "backup.zip");
        knowsNoSafeRenaming = true;
        EXPECT_NE(failureOf([&] { (void)backup.write({}, GO); }), "");
    }
    const std::string why = failureOf([&] { FullBackup backup(vault, root / "disk" / "backup.zip"); });
    write(root / "from", "x");
    EXPECT_THROW((void)platform::renameToNew(root / "from", root / "to"), fs::filesystem_error);
    knowsNoSafeRenaming = false;
    EXPECT_NE(why.find("another disk"), std::string::npos) << why;
    EXPECT_EQ(count(root / "disk"), 0);
    EXPECT_TRUE(fs::exists(root / "from"));
    EXPECT_FALSE(fs::exists(root / "to"));
}
#endif

TEST(FullBackup, AnArchiveCannotWriteToAnotherPlace)
{
    RemovedDirectory root{fs::temp_directory_path() / ("treemd-full-" + newUuid())};
    {
        Vault vault(root / "vault");
        vault.store().createTree("T");
    }
    const auto database = root / "vault" / Vault::DATABASE_FILE;
    write(root / "x", "x");
    const std::string folder = "attachments/" + newUuid();
    for (const std::string name : {"../x", "/x", "x", "attachments/x", "attachments/../x", "attachments/../../x", "inbox/../x", "inbox/..", "attachments/not-a-uuid/x", "tree-md.sqlite3-wal", "backups/x"})
    {
        zip::Writer archive(root / "a.zip");
        archive.add(Vault::DATABASE_FILE, database);
        archive.add(name, root / "x");
        archive.finish();
        EXPECT_NE(whyNoFullBackup(root / "a.zip"), "") << name;
        EXPECT_NE(failureOf([&] { (void)restoreFullBackup(root / "a.zip", root / "out" / "v", {}, GO); }), "") << name;
        EXPECT_FALSE(fs::exists(root / "out")) << name;
    }
    const auto why = [&](const std::vector<std::pair<std::string, fs::path>>& files) {
        {
            zip::Writer archive(root / "a.zip");
            for (const auto& [name, file] : files)
                archive.add(name, file);
            archive.finish();
        }
        return failureOf([&] { (void)restoreFullBackup(root / "a.zip", root / "out" / "v", {}, GO); });
    };
    EXPECT_NE(why({{folder + "/x", root / "x"}}).find("no database"), std::string::npos);
    EXPECT_NE(why({{Vault::DATABASE_FILE, database}, {folder + "/x", root / "x"}, {folder + "/x", root / "x"}}).find("twice"), std::string::npos);
    EXPECT_NE(why({{Vault::DATABASE_FILE, root / "x"}}).find("not one of Tree MD"), std::string::npos);
    EXPECT_EQ(count(root / "out"), 0);
    EXPECT_EQ(why({{Vault::DATABASE_FILE, database}, {folder + "/x", root / "x"}}), "");
    EXPECT_TRUE(fs::exists(root / "out" / "v" / folder / "x"));
    write(root / "text.zip", "This is no archive");
    EXPECT_NE(whyNoFullBackup(root / "text.zip").find("is not a ZIP archive"), std::string::npos);
}
