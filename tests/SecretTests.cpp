#include <gtest/gtest.h>

#include <fstream>

#include "RemovedDirectory.hpp"
#include "treemd/core/MarkdownExport.hpp"
#include "treemd/core/Secrets.hpp"
#include "treemd/core/Settings.hpp"
#include "treemd/core/Templates.hpp"
#include "treemd/core/Upkeep.hpp"
#include "treemd/core/utils/Utils.hpp"
#include "treemd/core/WebExport.hpp"

using namespace treemd::core;
using namespace treemd::core::utils;

namespace
{
    /// Whether any file below a directory has the bytes.
    bool found(const std::filesystem::path& directory, const std::string& wanted)
    {
        for (const auto& entry : std::filesystem::recursive_directory_iterator(directory))
            if (entry.is_regular_file())
            {
                std::ifstream in(entry.path(), std::ios::binary);
                const std::string data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
                if (data.find(wanted) != std::string::npos)
                    return true;
            }
        return false;
    }

    class SecretTest : public ::testing::Test
    {
    protected:
        RemovedDirectory root{std::filesystem::temp_directory_path() / ("treemd-secret-" + newUuid())};
        std::unique_ptr<Vault> vault = std::make_unique<Vault>(root / "vault");
        Store& store() { return vault->store(); }
        Id tree = store().createTree("T").id;
        Id add(const std::string& title, const std::string& text)
        {
            const Id id = store().createNote(tree, std::nullopt, title).id;
            store().setContent(id, text);
            return id;
        }
        void openAgain()
        {
            vault.reset();
            vault = std::make_unique<Vault>(root / "vault");
        }
    };
}

TEST(Secrets, OnlyTheRightKeyAndOwnerOpenAText)
{
    const auto key = secrets::Key::random(), other = secrets::Key::random();
    for (const std::string text : {"", "a", "ab", "abc", "Žluťoučký kůň\n\0x"})
        EXPECT_EQ(secrets::open(key, "note", secrets::seal(key, "note", text)), text);
    const std::string sealed = secrets::seal(key, "note", "secret");
    EXPECT_NE(sealed, secrets::seal(key, "note", "secret")) << "never the same twice";
    EXPECT_THROW((void)secrets::open(other, "note", sealed), std::runtime_error);
    EXPECT_THROW((void)secrets::open(key, "other", sealed), std::runtime_error);
    for (std::size_t i = 0; i < sealed.size(); i += 7)
    {
        std::string changed = sealed;
        changed[i] = changed[i] == 'A' ? 'B' : 'A';
        EXPECT_THROW((void)secrets::open(key, "note", changed), std::runtime_error) << i;
    }
    EXPECT_THROW((void)secrets::open(key, "note", ""), std::runtime_error);
    EXPECT_THROW((void)secrets::open(key, "note", "1:AAAA"), std::runtime_error);
    const std::string box = secrets::lockKey(key, "heslo");
    EXPECT_EQ(secrets::unlockKey(box, "heslo")->bytes, key.bytes);
    EXPECT_FALSE(secrets::unlockKey(box, "Heslo"));
    EXPECT_THROW((void)secrets::unlockKey("nonsense", "x"), std::runtime_error);
    EXPECT_THROW((void)secrets::unlockKey("1:4000000000:3:AAAAAAAAAAAAAAAAAAAAAA==:AAAA", "x"), std::runtime_error);
}

TEST_F(SecretTest, NothingOfTheTextStaysReadable)
{
    const Id id = add("Diary", "the wombat sleeps, see [[Other]]"), other = add("Other", "plain platypus");
    store().keepVersion(id);
    store().setContent(id, "the second quokka text [[Other]]");
    EXPECT_EQ(store().search("quokka").size(), 1u);
    EXPECT_THROW(store().encrypt({id}), ModelError) << "no password yet";
    store().choosePassword("correct horse");
    store().encrypt({id});
    EXPECT_TRUE(store().note(id)->isEncrypted);
    EXPECT_FALSE(store().note(id)->isLocked);
    EXPECT_EQ(store().note(id)->content, "the second quokka text [[Other]]") << "readable while it is unlocked";
    EXPECT_TRUE(store().search("quokka").empty());
    EXPECT_TRUE(store().backlinks(other).empty());
    EXPECT_EQ(store().search("is:encrypted").size(), 1u);
    store().keepVersion(id);
    store().setContent(id, "third numbat text");
    EXPECT_EQ(store().note(id)->content, "third numbat text");

    // With the files of the journal as well.
    for (const char* word : {"wombat", "quokka", "numbat", "correct horse"})
        EXPECT_FALSE(found(root, word)) << word;
    EXPECT_TRUE(found(root, "platypus"));

    openAgain();
    EXPECT_TRUE(store().hasPassword());
    EXPECT_FALSE(store().isUnlocked());
    EXPECT_TRUE(store().note(id)->isLocked);
    EXPECT_EQ(store().note(id)->content, "");
    EXPECT_THROW(store().setContent(id, "overwritten"), ModelError);
    store().setTitle(id, "Journal"); // needs no password
    EXPECT_FALSE(store().unlock("wrong horse"));
    EXPECT_TRUE(store().unlock("correct horse"));
    EXPECT_EQ(store().note(id)->content, "third numbat text");
    bool wombat = false;
    for (const auto& version : store().versions(id))
    {
        wombat = wombat || version.content.find("wombat") != std::string::npos;
        if (version.content.find("quokka") != std::string::npos)
            store().restoreVersion(version.id);
    }
    EXPECT_TRUE(wombat);
    EXPECT_EQ(store().note(id)->content, "the second quokka text [[Other]]");
    EXPECT_FALSE(found(root, "quokka"));

    EXPECT_FALSE(store().changePassword("wrong", "battery staple"));
    EXPECT_TRUE(store().changePassword("correct horse", "battery staple"));
    store().lock();
    EXPECT_FALSE(store().unlock("correct horse"));
    EXPECT_TRUE(store().unlock("battery staple"));
    store().decrypt({id});
    store().lock();
    EXPECT_EQ(store().note(id)->content, "the second quokka text [[Other]]");
    EXPECT_FALSE(store().versions(id).front().content.empty());
    EXPECT_EQ(store().search("quokka").size(), 1u);
    EXPECT_EQ(store().backlinks(other).size(), 1u);
}

TEST_F(SecretTest, AForgottenPasswordIsReplaced)
{
    const Id first = add("First", "wombat"), second = add("Second", "quokka"), fixed = add("Fixed", "numbat");
    store().choosePassword("correct horse");
    store().encrypt({first, fixed});
    store().setProtected(fixed, true, false);
    store().setContent(first, "wombat again");
    store().keepVersion(first);

    // While the notes are unlocked nothing is lost.
    EXPECT_EQ(store().replacePassword("battery staple"), 0);
    store().lock();
    EXPECT_FALSE(store().unlock("correct horse"));
    ASSERT_TRUE(store().unlock("battery staple"));
    EXPECT_EQ(store().note(first)->content, "wombat again");
    store().lock();

    // Now it is.
    EXPECT_EQ(store().replacePassword("purple monkey"), 2);
    EXPECT_TRUE(store().isUnlocked());
    store().encrypt({second});
    for (int round = 0; round < 2; ++round)
    {
        EXPECT_TRUE(store().note(first)->isLeftBehind);
        EXPECT_TRUE(store().note(first)->isLocked);
        EXPECT_EQ(store().note(first)->content, "");
        EXPECT_FALSE(store().info(second)->isLeftBehind);
        EXPECT_EQ(store().note(second)->content, "quokka");
        EXPECT_FALSE(store().versions(first).empty());
        EXPECT_THROW(store().setContent(first, "overwritten"), ModelError);
        EXPECT_THROW(store().restoreVersion(store().versions(first).front().id), ModelError);
        EXPECT_THROW(store().decrypt({second, first}), ModelError);
        EXPECT_TRUE(store().info(second)->isEncrypted) << "all or none";
        store().setTitle(first, "Renamed"); // needs no password
        store().keepVersion(first);
        openAgain();
        EXPECT_THROW((void)store().recover("battery staple"), ModelError) << "the present password comes first";
        EXPECT_FALSE(store().unlock("battery staple"));
        ASSERT_TRUE(store().unlock("purple monkey"));
    }

    // Forgotten once more: both passwords are kept apart.
    store().lock();
    EXPECT_EQ(store().replacePassword("third password"), 1);
    EXPECT_EQ(store().recover("nonsense"), 0);
    EXPECT_EQ(store().recover("battery staple"), 2);
    EXPECT_EQ(store().recover("battery staple"), 0) << "not needed any more";
    EXPECT_EQ(store().note(first)->content, "wombat again");
    EXPECT_EQ(store().note(fixed)->content, "numbat");
    EXPECT_TRUE(store().note(second)->isLocked);
    bool before = false;
    for (const auto& version : store().versions(first))
        before = before || version.content == "wombat again";
    EXPECT_TRUE(before) << "the history comes back, too";
    openAgain();
    ASSERT_TRUE(store().unlock("third password"));
    EXPECT_EQ(store().note(first)->content, "wombat again") << "with the present password";
    EXPECT_EQ(store().recover("purple monkey"), 1);
    EXPECT_EQ(store().note(second)->content, "quokka");
    for (const char* word : {"wombat", "quokka", "numbat"})
        EXPECT_FALSE(found(root, word)) << word;
}

TEST_F(SecretTest, OtherPartsLeaveEncryptedNotesAlone)
{
    const Id id = add("Model", "wombat {{date}}"), locked = add("Fixed", "x");
    store().addTag(id, TEMPLATE_TAG);
    store().setProtected(locked, true, false);
    store().choosePassword("correct horse");
    EXPECT_THROW(store().encrypt({id, locked}), ModelError);
    EXPECT_FALSE(store().info(id)->isEncrypted) << "all or none";
    store().encrypt({id});
    // Even now, while the text could be read.
    EXPECT_THROW((void)createFromTemplate(*vault, id, tree, std::nullopt, "N", 0, Moment::now()), ModelError);
    EXPECT_EQ(planReplace(store(), {"wombat", "x"}).encrypted, 1);
    EXPECT_EQ(applyReplace(store(), {"wombat", "x"}, {id}), 0);
    for (const char* name : {"web", "markdown"})
        std::filesystem::create_directories(root / name);
    (void)exportWeb(*vault, {id}, root / "web", Settings().headingColors);
    (void)exportMarkdown(*vault, {id}, root / "markdown");
    EXPECT_FALSE(found(root, "wombat"));
    EXPECT_TRUE(found(root / "web", "encrypted"));
    EXPECT_TRUE(found(root / "markdown", "encrypted"));
}
