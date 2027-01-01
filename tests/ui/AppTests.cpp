#include <cstdlib>

#if !defined(_WIN32)
#include <csignal>
#include <spawn.h>
#include <sys/wait.h>
#endif

#include "WindowFixture.hpp"
#include "treemd/ui/App.hpp"
#include "treemd/ui/Dialogs.hpp"

using namespace treemd;
using namespace treemd::test;

namespace
{
    /// The application itself with a configuration of its own: the start and the change of vaults.
    class AppTest : public WindowTest
    {
    protected:
        void SetUp() override
        {
#if defined(_WIN32)
            setVariable("APPDATA", (directory / "config").string());
            setVariable("LOCALAPPDATA", (directory / "data").string());
#else
            setVariable("XDG_CONFIG_HOME", (directory / "config").string());
            setVariable("XDG_DATA_HOME", (directory / "data").string());
#endif
            UserTest::SetUp();
        }
        /// Starts the program, which asks for the vault.
        void launch()
        {
            app = std::make_unique<App>();
            app->resize(1240, 780);
            app->start(std::nullopt);
            app->activateWindow();
            (void)QTest::qWaitForWindowActive(app.get());
            settle();
        }
        /// The same, and opens the vault that is chosen already, or makes the usual one.
        void start()
        {
            launch();
            ASSERT_EQ(app->content(), nullptr);
            if (AppConfig().vaults().empty())
                app->openVault(AppConfig::defaultVaultDirectory());
            else
                press("Open");
            settle();
        }
        QWidget* page() { return app.get(); }
        void press(const std::string& button) { clickText(page(), button); }
        bool has(const std::string& text) { return static_cast<bool>(find(page(), text)); }
        static std::string bytes(const std::filesystem::path& file)
        {
            std::ifstream in(file, std::ios::binary);
            return {std::istreambuf_iterator<char>(in), {}};
        }
        void end()
        {
            app->stop();
            app.reset();
            settle();
        }
        std::unique_ptr<App> app;
    };
}

TEST_F(AppTest, RemembersItsVault)
{
    start();
    EXPECT_EQ(app->content()->vault().directory(), std::filesystem::canonical(AppConfig::defaultVaultDirectory()));
    EXPECT_EQ(app->content()->currentPage()->title(), "Welcome");
    app->openVault(directory / "other");
    settle();
    EXPECT_EQ(app->content()->vault().directory().filename(), "other");
    end();
    start();
    EXPECT_EQ(app->content()->vault().directory().filename(), "other");
    app->openVault(directory / "other");
    EXPECT_NE(app->content()->currentPage(), nullptr) << "opening it again changes nothing";
    end();
}

TEST_F(AppTest, KeepsItsVaultWhenAnotherOneIsBroken)
{
    start();
    auto* before = app->content();
    {
        Vault broken(directory / "broken");
        broken.store().database().execute("DROP TABLE note_property");
    }
    answerWith("OK");
    app->openVault(directory / "broken");
    settle();
    EXPECT_EQ(app->content(), before);
    EXPECT_NE(AppConfig().get("vault"), (directory / "broken").string());

    // Not even as the vault of the last time does it keep the program from starting: the list is still there.
    end();
    {
        AppConfig config;
        config.rememberVault(directory / "broken");
        EXPECT_TRUE(config.save());
    }
    answerWith("OK");
    launch();
    press("Open");
    settle();
    EXPECT_EQ(app->content(), nullptr);
    ASSERT_TRUE(has("Which vault do you want to open?"));
    app->chooser()->focus();
    settle();
    key(Qt::Key_Down);
    key(Qt::Key_Return);
    settle();
    ASSERT_NE(app->content(), nullptr);
    EXPECT_EQ(app->content()->currentPage()->title(), "Welcome");
    end();
}

TEST_F(AppTest, AMissingVaultIsNotReplacedByAnEmptyOne)
{
    {
        AppConfig config;
        config.set("vault", (directory / "unplugged" / "vault").string());
        EXPECT_TRUE(config.save());
    }
    launch();
    EXPECT_TRUE(has("Not there now"));
    key(Qt::Key_Return);
    settle();
    EXPECT_EQ(app->content(), nullptr);
    EXPECT_FALSE(std::filesystem::exists(directory / "unplugged"));
    press("Remove from the list");
    EXPECT_FALSE(has("Not there now"));
    EXPECT_TRUE(AppConfig().vaults().empty());
    end();
}

TEST_F(AppTest, NothingIsOpenedBeforeTheUserSaysWhat)
{
    // The first start makes nothing by itself.
    launch();
    EXPECT_FALSE(std::filesystem::exists(directory / "data"));
    answer([this](QWidget* pane) {
        const auto name = field(pane, "Name");
        ASSERT_NE(name, nullptr);
        name->setText("a/b");
        WindowTest::press(pane, "Make the vault");
        settle();
        EXPECT_TRUE(find(pane, "A folder cannot have this name."));
        name->setText("mine");
        WindowTest::press(pane, "Make the vault");
    });
    press("New vault…");
    settle();
    ASSERT_NE(app->content(), nullptr);
    EXPECT_EQ(app->content()->vault().directory(), std::filesystem::canonical(directory / "data" / "tree-md" / "mine"));
    end();

    // A vault of an older version, as of the program that is in daily use, stays as it is until it is chosen.
    const auto old = directory / "old", file = old / Vault::DATABASE_FILE;
    std::filesystem::create_directories(old);
    std::filesystem::copy_file(std::filesystem::path(TREEMD_TEST_DATA) / "vault-0.1.1.sqlite3", file);
    {
        AppConfig config;
        config.rememberVault(old);
        EXPECT_TRUE(config.save());
    }
    const std::string before = bytes(file);
    launch();
    wait(500);
    EXPECT_EQ(app->content(), nullptr);
    EXPECT_TRUE(has("Of an older version; opening upgrades it"));
    EXPECT_FALSE(has("Open"));
    key(Qt::Key_Return);
    settle();
    EXPECT_EQ(app->content(), nullptr) << "the enter key alone upgrades nothing";
    end();
    EXPECT_EQ(bytes(file), before);
    EXPECT_EQ(std::distance(std::filesystem::directory_iterator(old), {}), 1) << "no lock, no journal, no copy";

    launch();
    press("Upgrade and open");
    settle();
    ASSERT_NE(app->content(), nullptr);
    end();
    EXPECT_EQ(Vault::look(old).kind, VaultState::Kind::Ready);
    EXPECT_EQ(AppConfig().vaults().size(), 2u);
}

TEST_F(AppTest, AFullBackupIsRestoredBeforeAnyVaultIsOpen)
{
    dialogs::workPatience = std::chrono::minutes(1);
    {
        Vault vault(directory / "old");
        vault.store().createNote(vault.store().createTree("T").id, std::nullopt, "Kept");
        const std::atomic<bool> go = false;
        ASSERT_TRUE(FullBackup(vault, directory / "all.zip").write({}, go));
    }
    launch();
    answerWithPath(directory / "all.zip");
    answer([this](QWidget* pane) {
        EXPECT_EQ(str(field(pane, "Name")->text()), "all");
        WindowTest::press(pane, "Restore");
    });
    press("Restore a backup…");
    settle();
    ASSERT_NE(app->content(), nullptr);
    EXPECT_EQ(app->content()->vault().directory(), std::filesystem::canonical(AppConfig::defaultVaultDirectory().parent_path() / "all"));
    EXPECT_EQ(app->content()->vault().store().quickFind("Kept").size(), 1u);
    end();
}

TEST_F(AppTest, DailyNotesOfAnOlderVersionGoToTheirMonths)
{
    Id day = 0;
    {
        Vault vault(AppConfig::defaultVaultDirectory());
        Store& store = vault.store();
        const Id tree = store.createTree("Notes").id, parent = store.createNote(tree, std::nullopt, "Daily notes").id;
        store.setSetting("daily.parent", store.info(parent)->uuid);
        day = store.createNote(tree, parent, "2026-12-24").id;
    }
    start();
    EXPECT_EQ(app->content()->vault().store().pathText(day), "Notes / Daily notes / 2026 / 12 / 2026-12-24");
    end();
}

TEST_F(AppTest, TextsAreSavedWhenTheVaultChangesAndAtTheEnd)
{
    start();
    const auto open = [this] { return app->content()->currentPage(); };
    auto* const text = styled<QPlainTextEdit>(open(), "editor");
    text->moveCursor(QTextCursor::End);
    text->insertPlainText("last words");
    end();
    start();
    EXPECT_NE(app->content()->vault().store().note(open()->noteId())->content.find("last words"), std::string::npos);
    end();
}

#if !defined(_WIN32)
TEST_F(AppTest, AVaultIsFoundAgainWhoseNameIsNoUtf8)
{
    const auto vault = directory / "not\xFFutf";
    start();
    app->openVault(vault);
    settle();
    EXPECT_EQ(app->content()->vault().directory(), std::filesystem::canonical(vault));
    end();
    start();
    EXPECT_EQ(app->content()->vault().directory(), std::filesystem::canonical(vault));
    end();
}

TEST_F(AppTest, TheProgramOpensTheVaultThatItIsGiven)
{
    std::string program = (platform::programDirectory() / "tree-md").string();
    if (!std::filesystem::exists(program))
        GTEST_SKIP() << "the program is not built";
    std::filesystem::create_directories(directory);
    const auto vault = directory / "not\xFFutf";
    std::string argument = vault.string();
    char* arguments[] = {program.data(), argument.data(), nullptr};
    struct Started
    {
        pid_t id = 0;
        ~Started()
        {
            if (id > 0 && kill(id, SIGKILL) == 0)
                waitpid(id, nullptr, 0);
        }
    } started; // it ends with the test, whatever happens
    ASSERT_EQ(posix_spawn(&started.id, program.c_str(), nullptr, nullptr, arguments, environ), 0);
    const auto isThere = [&] {
        std::error_code error;
        for (const auto& each : std::filesystem::directory_iterator(directory, error))
            if (std::filesystem::exists(each.path() / "tree-md.sqlite3", error))
                return true;
        return false;
    };
    EXPECT_TRUE(waitFor(isThere, 20000));
    EXPECT_TRUE(std::filesystem::exists(vault / "tree-md.sqlite3")) << "and not another one, with a sign in place of the byte";
}
#endif
