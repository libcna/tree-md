#include <gtest/gtest.h>

#include <atomic>
#include <fstream>
#include <thread>

#include "RemovedDirectory.hpp"
#include "treemd/core/Platform.hpp"
#include "treemd/core/utils/Utils.hpp"
#include "treemd/core/Vault.hpp"
#include "treemd/core/VaultCheck.hpp"

using namespace treemd::core;
using namespace treemd::core::utils;

namespace fs = std::filesystem;

namespace
{
    class VaultTest : public ::testing::Test
    {
    protected:
        fs::path root = fs::temp_directory_path() / ("treemd-vault-" + newUuid());

        void TearDown() override { fs::remove_all(root); }

        fs::path file(const std::string& name, const std::string& content)
        {
            fs::create_directories(root / "input");
            std::ofstream(root / "input" / name, std::ios::binary) << content;
            return root / "input" / name;
        }

        static std::string read(const fs::path& path)
        {
            std::ifstream in(path, std::ios::binary);
            return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
        }
    };
}

TEST_F(VaultTest, IsADirectoryWithADatabaseAndAttachments)
{
    EXPECT_FALSE(Vault::exists(root / "vault"));
    {
        Vault vault(root / "vault");
        vault.createFirstContent();
        vault.createFirstContent();
        EXPECT_EQ(vault.store().trees().size(), 1u);
        EXPECT_EQ(vault.store().noteCount(), 1);
    }
    EXPECT_TRUE(Vault::exists(root / "vault"));
    EXPECT_TRUE(fs::is_directory(root / "vault" / "attachments"));
    Vault again(root / "vault");
    EXPECT_EQ(again.store().noteCount(), 1) << "the first content is made once";
}

TEST_F(VaultTest, AttachmentsAreCopiedNextToTheDatabase)
{
    Vault vault(root / "vault");
    const Tree tree = vault.store().createTree("T");
    const Note note = vault.store().createNote(tree.id, std::nullopt, "Note");

    const Attachment first = vault.attach(note.id, file("plan.txt", "one"));
    const Attachment second = vault.attach(note.id, file("plan.txt", "two!"));
    EXPECT_EQ(first.fileName, "plan.txt");
    EXPECT_EQ(second.fileName, "plan (2).txt") << "a name that is taken gets a number";
    EXPECT_EQ(second.size, 4);
    EXPECT_EQ(vault.attachmentFile(first), vault.directory() / "attachments" / note.uuid / "plan.txt");
    EXPECT_EQ(read(vault.attachmentFile(second)), "two!");
    EXPECT_EQ(vault.store().attachments(note.id).size(), 2u);
    ASSERT_TRUE(vault.attachmentFile(note.id, "plan.txt").has_value());
    EXPECT_FALSE(vault.attachmentFile(note.id, "other.txt").has_value());

    const Attachment data = vault.attachData(note.id, "../evil/name.bin", std::string_view("\0\1\2", 3));
    EXPECT_EQ(data.fileName, "_evil_name.bin") << "a name cannot leave the directory of the note";
    EXPECT_EQ(vault.attachmentFile(data).parent_path(), vault.directory() / "attachments" / note.uuid);

    vault.removeAttachment(second.id);
    EXPECT_FALSE(fs::exists(vault.directory() / "attachments" / note.uuid / "plan (2).txt"));
    EXPECT_EQ(vault.store().attachments(note.id).size(), 2u);
    EXPECT_THROW(vault.attach(note.id, root / "missing.txt"), ModelError);
}

TEST_F(VaultTest, FilesGoWithTheirNotes)
{
    Vault vault(root / "vault");
    const Tree tree = vault.store().createTree("T");
    const Note parent = vault.store().createNote(tree.id, std::nullopt, "Parent");
    const Note child = vault.store().createNote(tree.id, parent.id, "Child");
    const Note other = vault.store().createNote(tree.id, std::nullopt, "Other");
    vault.attach(child.id, file("a.txt", "a"));
    vault.attach(other.id, file("b.txt", "b"));
    const fs::path childFiles = vault.directory() / "attachments" / child.uuid;
    const fs::path otherFiles = vault.directory() / "attachments" / other.uuid;

    vault.store().trashNote(parent.id);
    EXPECT_TRUE(fs::exists(childFiles / "a.txt")) << "the trash keeps the files";
    vault.emptyTrash();
    EXPECT_FALSE(fs::exists(childFiles));
    EXPECT_TRUE(fs::exists(otherFiles / "b.txt"));

    vault.deleteTree(tree.id);
    EXPECT_FALSE(fs::exists(otherFiles));
    EXPECT_TRUE(fs::is_directory(vault.attachmentsDirectory()));
}

TEST_F(VaultTest, TheConfigurationIsAFileOfKeysAndValues)
{
    const fs::path path = root / "config" / "tree-md" / "config";
    {
        AppConfig config(path);
        EXPECT_EQ(config.get("vault", "none"), "none");
        config.set("vault", "/some/where with blanks");
        config.set("window", "1200x800");
        EXPECT_TRUE(config.save());
    }
    AppConfig config(path);
    EXPECT_EQ(config.get("vault"), "/some/where with blanks");
    EXPECT_EQ(config.get("window"), "1200x800");
}

TEST_F(VaultTest, IsOpenInOneProgramOnly)
{
    {
        Vault vault(root / "vault");
        EXPECT_THROW(Vault{root / "vault"}, ModelError);
    }
    EXPECT_NO_THROW(Vault{root / "vault"});
}

TEST_F(VaultTest, TheFirstContentDoesNotComeBack)
{
    Vault vault(root / "vault");
    vault.createFirstContent();
    vault.deleteTree(vault.store().trees().front().id);
    vault.createFirstContent();
    EXPECT_TRUE(vault.store().trees().empty());
}

TEST_F(VaultTest, FilesOfProtectedNotesAreLeftAlone)
{
    Vault vault(root / "vault");
    const Note note = vault.store().createNote(vault.store().createTree("T").id, std::nullopt, "N");
    const Attachment kept = vault.attach(note.id, file("a.txt", "a"));
    const auto writable = [&] { return (fs::status(vault.attachmentFile(kept)).permissions() & fs::perms::owner_write) != fs::perms::none; };
    vault.setProtected(note.id, true, false);
    EXPECT_FALSE(writable()) << "other programs cannot change it by accident";
    EXPECT_THROW(vault.attach(note.id, file("b.txt", "b")), ModelError);
    EXPECT_THROW(vault.removeAttachment(kept.id), ModelError);
    const auto directory = vault.attachmentFile(kept).parent_path();
    EXPECT_EQ(std::distance(fs::directory_iterator(directory), fs::directory_iterator()), 1);
    EXPECT_EQ(read(vault.attachmentFile(kept)), "a");
    vault.setProtected(note.id, false, false);
    EXPECT_TRUE(writable());
    EXPECT_NO_THROW(vault.removeAttachment(kept.id));
    EXPECT_FALSE(fs::exists(directory)) << "nothing is left";
}

TEST_F(VaultTest, FilesOfNotesInTheTrashAreNotLockedWithTheOthers)
{
    Vault vault(root / "vault");
    Store& store = vault.store();
    const Id top = store.createNote(store.createTree("T").id, std::nullopt, "Top").id, thrown = store.createNote(store.trees().front().id, top, "Thrown").id, stays = store.createNote(store.trees().front().id, top, "Stays").id;
    const Attachment first = vault.attach(thrown, file("a.txt", "a")), second = vault.attach(stays, file("b.txt", "b"));
    const auto writable = [&](const Attachment& each) { return (fs::status(vault.attachmentFile(each)).permissions() & fs::perms::owner_write) != fs::perms::none; };
    store.trashNote(thrown);
    vault.setProtected(top, true, true);
    EXPECT_TRUE(writable(first));
    EXPECT_FALSE(writable(second));
    // So 0.5.0 has left it.
    fs::permissions(vault.attachmentFile(first), fs::perms::owner_write, fs::perm_options::remove);
    vault.restoreNote(thrown);
    EXPECT_FALSE(store.info(thrown)->isProtected);
    EXPECT_TRUE(writable(first));
    EXPECT_FALSE(writable(second)) << "another note";
    vault.setProtected(top, false, true);
    EXPECT_TRUE(writable(second));
}

TEST_F(VaultTest, NamesOfFilesCanStandInALink)
{
    Vault vault(root / "vault");
    const Note note = vault.store().createNote(vault.store().createTree("T").id, std::nullopt, "N");
#if defined(_WIN32)
    EXPECT_EQ(vault.attach(note.id, file("a [1]-b.txt", "a")).fileName, "a (1)-b.txt"); // no "|" in names there
    EXPECT_EQ(sanitizeFileName("a:b?.txt."), "a_b_.txt");
#else
    EXPECT_EQ(vault.attach(note.id, file("a [1]|b.txt", "a")).fileName, "a (1)-b.txt");
#endif
    EXPECT_EQ(percentDecoded("a%20b%2"), "a b%2");
    // A database that somebody has tampered with does not lead out of the vault.
    vault.store().database().execute("UPDATE attachment SET file_name = '../../../secret'");
    const auto path = vault.attachmentFile(vault.store().attachments(note.id).front());
    EXPECT_EQ(path.parent_path().parent_path(), vault.attachmentsDirectory());
}

TEST_F(VaultTest, WithoutALockItIsNotOpened)
{
    { Vault vault(root / "vault"); }
    fs::remove(root / "vault" / "tree-md.lock");
    fs::create_directory(root / "vault" / "tree-md.lock"); // something that cannot be locked as a file
    EXPECT_THROW(Vault{root / "vault"}, ModelError);
}

TEST_F(VaultTest, NothingOutsideIsRemovedThroughLinks)
{
    fs::create_directories(root / "target");
    std::error_code impossible;
    fs::create_directory_symlink(root / "target", root / "link", impossible);
    if (impossible)
        GTEST_SKIP() << "no symbolic links here: " << impossible.message();
    fs::create_directories(root / "elsewhere");
    Vault vault(root / "vault");
    const Tree tree = vault.store().createTree("T");
    const Note a = vault.store().createNote(tree.id, std::nullopt, "A");
    fs::create_directories(root / "elsewhere" / a.uuid);
    std::ofstream(root / "elsewhere" / a.uuid / "precious.txt") << "x";
    std::error_code error;
    fs::remove(vault.attachmentsDirectory());
    fs::create_directory_symlink(root / "elsewhere", vault.attachmentsDirectory());

    vault.store().addAttachment(a.id, "precious.txt", 1);
    EXPECT_THROW(vault.attach(a.id, file("b.txt", "b")), ModelError);
    try
    {
        vault.removeAttachment(vault.store().attachments(a.id).front().id);
    }
    catch (const ModelError&)
    {
    }
    EXPECT_TRUE(fs::exists(root / "elsewhere" / a.uuid / "precious.txt"));
    vault.store().trashNote(a.id);
    vault.emptyTrash();
    EXPECT_TRUE(fs::exists(root / "elsewhere" / a.uuid / "precious.txt"));
}

TEST_F(VaultTest, FailuresLeaveFilesAndRecordsTogether)
{
    Vault vault(root / "vault");
    const Note note = vault.store().createNote(vault.store().createTree("T").id, std::nullopt, "N");
    const Attachment kept = vault.attach(note.id, file("a.txt", "a"));
    const auto directory = vault.attachmentFile(kept).parent_path();
    const auto files = [&] { return std::distance(fs::directory_iterator(directory), fs::directory_iterator()); };
    vault.store().database().execute("CREATE TEMP TRIGGER no_insert BEFORE INSERT ON attachment BEGIN SELECT RAISE(FAIL, 'full'); END;"
                                     "CREATE TEMP TRIGGER no_delete BEFORE DELETE ON attachment BEGIN SELECT RAISE(FAIL, 'full'); END;");
    EXPECT_ANY_THROW(vault.attachData(note.id, "b.txt", "b"));
    EXPECT_ANY_THROW(vault.attach(note.id, file("c.txt", "c")));
    EXPECT_ANY_THROW(vault.removeAttachment(kept.id));
    EXPECT_EQ(files(), 1);
    EXPECT_EQ(read(vault.attachmentFile(kept)), "a");
}

TEST(VaultState, IsReadFromTheHeadOfTheFile)
{
    using Kind = VaultState::Kind;
    const RemovedDirectory root{std::filesystem::temp_directory_path() / ("treemd-look-" + newUuid())};
    const auto kind = [&root](const std::string& name) { return Vault::look(root / name).kind; };
    const auto file = [&root](const std::string& name) {
        std::filesystem::create_directories(root / name);
        return root / name / Vault::DATABASE_FILE;
    };
    EXPECT_EQ(kind("nowhere"), Kind::Missing);
    std::filesystem::create_directories(root / "empty");
    EXPECT_EQ(kind("empty"), Kind::Missing);
    {
        Vault vault(root / "now");
        EXPECT_EQ(kind("now"), Kind::Ready) << "while it is open, and all is in the journal";
        vault.createFirstContent();
        EXPECT_EQ(kind("now"), Kind::Ready);
        // As after a program that was killed while it upgraded the vault.
        // Only these two: Windows does not let the files with the locks be read while the vault is open.
        for (const std::string end : {"", "-wal"})
            std::filesystem::copy_file(root / "now" / (Vault::DATABASE_FILE + end), file("killed").concat(end));
        EXPECT_EQ(kind("killed"), Kind::Ready);
        std::filesystem::remove(root / "killed" / "tree-md.sqlite3-wal");
        EXPECT_NE(kind("killed"), Kind::Ready) << "so it was the journal that told it";
        vault.store().database().execute("PRAGMA wal_checkpoint(TRUNCATE)");
        EXPECT_EQ(kind("now"), Kind::Ready);
    }
    EXPECT_EQ(kind("now"), Kind::Ready);
    EXPECT_GT(Vault::look(root / "now").changedAt, 1'700'000'000'000);
    std::filesystem::copy_file(std::filesystem::path(TREEMD_TEST_DATA) / "vault-0.1.0.sqlite3", file("old"));
    EXPECT_EQ(kind("old"), Kind::Older);
    const auto made = [&](const std::string& name, const std::string& sql) {
        Database(file(name)).execute(sql);
        return kind(name);
    };
    const std::string ours = "PRAGMA application_id = " + std::to_string(Store::APPLICATION) + "; PRAGMA user_version = ";
    EXPECT_EQ(made("newer", ours + std::to_string(Store::FORMAT + 1) + "; CREATE TABLE t(a)"), Kind::Newer);
    EXPECT_EQ(made("seven", ours + "7; CREATE TABLE t(a)"), Kind::Unreleased);
    EXPECT_FALSE(Vault::look(root / "seven").canBeOpened());
    EXPECT_EQ(made("other", "PRAGMA user_version = 5; CREATE TABLE t(a)"), Kind::Foreign);
    std::ofstream(file("text")) << "no database";
    EXPECT_EQ(kind("text"), Kind::Foreign);
}

TEST(AppConfigVaults, TheLastOneIsInFront)
{
    const RemovedDirectory root{std::filesystem::temp_directory_path() / ("treemd-config-" + newUuid())};
    AppConfig config(root / "config");
    config.set("vault", "/a"); // as 0.2.0 wrote it
    EXPECT_EQ(config.vaults(), (std::vector<std::filesystem::path>{"/a"}));
    config.rememberVault("/b");
    config.rememberVault("/a");
    config.rememberVault("/c");
    ASSERT_TRUE(config.save());
    AppConfig again(root / "config");
    EXPECT_EQ(again.vaults(), (std::vector<std::filesystem::path>{"/c", "/a", "/b"}));
    EXPECT_EQ(again.get("vault"), "/c") << "tree-md --capture and older versions read it";
    again.forgetVault("/c");
    EXPECT_EQ(again.get("vault"), "/a");
    for (int i = 0; i < 20; ++i)
        again.rememberVault("/v" + std::to_string(i));
    EXPECT_EQ(again.vaults().size(), 10u);
}

TEST_F(VaultTest, TheCheckFindsWhatIsMissing)
{
    Vault vault(root / "vault");
    Store& store = vault.store();
    const Id tree = store.createTree("T").id, note = store.createNote(tree, std::nullopt, "Note").id, trashed = store.createNote(tree, std::nullopt, "Gone").id;
    store.setContent(note, "words");
    const Attachment whole = vault.attach(note, file("whole.txt", "one")), cut = vault.attach(note, file("cut.txt", "four")), lost = vault.attach(trashed, file("lost.txt", "x"));
    store.trashNote(trashed);
    auto report = checkVault(vault);
    EXPECT_TRUE(report.isSound()) << (report.database.empty() ? "" : report.database.front());
    EXPECT_EQ(report.notes, 2);
    EXPECT_EQ(report.attachments, 3);
    EXPECT_EQ(report.bytes, 8);
    EXPECT_TRUE(report.strangers.empty());

    std::ofstream(vault.attachmentFile(cut), std::ios::binary) << "fo";
    fs::remove(vault.attachmentFile(lost));
    std::ofstream(vault.attachmentsDirectory() / "stranger.txt") << "?";
    report = checkVault(vault);
    EXPECT_FALSE(report.isSound());
    ASSERT_EQ(report.files.size(), 2u);
    EXPECT_EQ(report.files[0].attachment.id, cut.id);
    EXPECT_FALSE(report.files[0].missing);
    EXPECT_EQ(report.files[0].size, 2);
    EXPECT_EQ(report.files[1].attachment.id, lost.id);
    EXPECT_TRUE(report.files[1].missing);
    EXPECT_TRUE(report.files[1].note.deleted);
    ASSERT_EQ(report.strangers.size(), 1u);
    EXPECT_EQ(report.strangers[0].filename(), "stranger.txt");
    EXPECT_TRUE(fs::exists(vault.attachmentFile(whole))) << "nothing is changed";

    // An index of the search that does not have what the notes have.
    store.database().run("INSERT INTO note_fts(note_fts, rowid, title, content) VALUES ('delete', ?, 'Note', 'words')", note);
    EXPECT_TRUE(store.search("words").empty());
    EXPECT_TRUE(checkVault(vault).searchDamaged);
    EXPECT_TRUE(checkVault(vault).database.empty());
    store.rebuildSearch();
    EXPECT_FALSE(checkVault(vault).searchDamaged);
    EXPECT_EQ(store.search("words").size(), 1u);
    // A row that belongs to nothing.
    store.database().execute("PRAGMA foreign_keys = OFF; INSERT INTO note_property(note_id, key, value) VALUES (999, 'a', 'b'); PRAGMA foreign_keys = ON;");
    ASSERT_EQ(checkVault(vault).database.size(), 1u);
    EXPECT_NE(checkVault(vault).database[0].find("note_property"), std::string::npos);
}

TEST(AppConfigVaults, SeveralProgramsKeepWhatTheOthersSet)
{
    const RemovedDirectory root{std::filesystem::temp_directory_path() / ("treemd-config-" + newUuid())};
    const auto file = root / "config";
    AppConfig first(file), second(file);
    first.set("scale", "100"); // the usual value, which is not in the file
    first.takeAsKnown();
    second.set("scale", "150");
    second.set("vault", "/second");
    ASSERT_TRUE(second.save());
    first.set("scale", "100"); // as all settings are set when one of them is changed
    first.set("look", "dark");
    first.rememberVault("/first");
    ASSERT_TRUE(first.save());
    second.set("window.width", "800"); // when it is closed
    ASSERT_TRUE(second.save());
    const AppConfig now(file);
    EXPECT_EQ(now.get("scale"), "150");
    EXPECT_EQ(now.get("look"), "dark");
    EXPECT_EQ(now.get("window.width"), "800");
    EXPECT_EQ(now.vaults(), (std::vector<std::filesystem::path>{"/first", "/second"})) << "quick notes go to the vault that was opened last";
    second.forgetVault("/second");
    ASSERT_TRUE(second.save());
    EXPECT_EQ(AppConfig(file).vaults(), (std::vector<std::filesystem::path>{"/first"}));
}

TEST(AppConfigVaults, VaultsThatAreOpenedAtOnceAreAllKnown)
{
    const RemovedDirectory root{std::filesystem::temp_directory_path() / ("treemd-config-" + newUuid())};
    const auto file = root / "config";
    AppConfig first(file);
    first.set("vault", "/old");
    ASSERT_TRUE(first.save());
    AppConfig second(file), third(file);
    // Each has made its list before the others have written theirs.
    first.rememberVault("/first");
    second.rememberVault("/second");
    third.forgetVault("/old");
    ASSERT_TRUE(first.save());
    ASSERT_TRUE(second.save());
    ASSERT_TRUE(third.save());
    EXPECT_EQ(AppConfig(file).vaults(), (std::vector<std::filesystem::path>{"/second", "/first"}));
    EXPECT_EQ(third.vaults(), AppConfig(file).vaults()) << "it knows what it has written";

    // Many at the same time.
    std::vector<std::jthread> threads;
    std::atomic<int> written = 0;
    for (int i = 0; i < 6; ++i)
        threads.emplace_back([&, i] {
            AppConfig config(file);
            config.rememberVault("/t" + std::to_string(i));
            config.set("key" + std::to_string(i), "x");
            written += config.save();
        });
    threads.clear();
    EXPECT_EQ(written, 6);
    const AppConfig now(file);
    EXPECT_EQ(now.vaults().size(), 8u);
    for (int i = 0; i < 6; ++i)
        EXPECT_EQ(now.get("key" + std::to_string(i)), "x");
}

TEST(AppConfigVaults, NothingIsWrittenWithoutTheLock)
{
    const RemovedDirectory root{std::filesystem::temp_directory_path() / ("treemd-config-" + newUuid())};
    const auto file = root / "config";
    AppConfig config(file);
    config.set("vault", "/old");
    ASSERT_TRUE(config.save());
    config.set("look", "dark");
    config.rememberVault("/new");
    {
        const platform::FileLock other(root / "config.lock");
        ASSERT_TRUE(other.held());
        EXPECT_FALSE(config.save());
        EXPECT_EQ(AppConfig(file).get("look"), "");
    }
    // Nor if the lock cannot even be asked for.
    std::filesystem::remove(root / "config.lock");
    std::filesystem::create_directory(root / "config.lock");
    EXPECT_FALSE(config.save());
    EXPECT_EQ(AppConfig(file).get("look"), "");
    std::filesystem::remove(root / "config.lock");
    ASSERT_TRUE(config.save()) << "the changes were kept";
    EXPECT_EQ(AppConfig(file).get("look"), "dark");
    EXPECT_EQ(AppConfig(file).vaults(), (std::vector<std::filesystem::path>{"/new", "/old"}));
}
