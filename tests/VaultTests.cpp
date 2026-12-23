#include <gtest/gtest.h>

#include <fstream>

#include "core/Util.hpp"
#include "core/Vault.hpp"

using namespace treemd;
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

    EXPECT_EQ(vault.renameAttachment(first.id, "plan (2).txt"), "plan (2) (2).txt");
    EXPECT_EQ(vault.renameAttachment(first.id, "renamed.txt"), "renamed.txt");
    EXPECT_EQ(read(vault.directory() / "attachments" / note.uuid / "renamed.txt"), "one");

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
    vault.store().setProtected(note.id, true, false);
    EXPECT_THROW(vault.attach(note.id, file("b.txt", "b")), ModelError);
    EXPECT_THROW(vault.renameAttachment(kept.id, "c.txt"), ModelError);
    EXPECT_THROW(vault.removeAttachment(kept.id), ModelError);
    const auto directory = vault.attachmentFile(kept).parent_path();
    EXPECT_EQ(std::distance(fs::directory_iterator(directory), fs::directory_iterator()), 1);
    EXPECT_EQ(read(vault.attachmentFile(kept)), "a");
}

TEST_F(VaultTest, NamesOfFilesCanStandInALink)
{
    Vault vault(root / "vault");
    const Note note = vault.store().createNote(vault.store().createTree("T").id, std::nullopt, "N");
    EXPECT_EQ(vault.attach(note.id, file("a [1]|b.txt", "a")).fileName, "a (1)-b.txt");
    EXPECT_EQ(percentDecoded("a%20b%2"), "a b%2");
    // A database that somebody has tampered with does not lead out of the vault.
    vault.store().database().execute("UPDATE attachment SET file_name = '../../../secret'");
    const auto path = vault.attachmentFile(vault.store().attachments(note.id).front());
    EXPECT_EQ(path.parent_path().parent_path(), vault.attachmentsDirectory());
}
