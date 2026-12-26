#include <cstdlib>

#include "WindowFixture.hpp"
#include "ui/App.hpp"
#include "ui/Dialogs.hpp"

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
            setVariable("ANTHROPIC_API_KEY", "");
            detail::UiThread::instance().attach();
            stage = std::make_unique<stage::Stage>();
            stage->makePrimary(host);
        }
        /// Starts the program, which asks for the vault.
        void launch()
        {
            app = std::make_unique<App>();
            app->start(*stage);
            host.resize(1240, 780);
            host.setFocused(true);
            frames(3);
        }
        /// The same, and opens the vault that is chosen already, or makes the usual one.
        void start()
        {
            launch();
            ASSERT_EQ(app->window(), nullptr);
            if (AppConfig().vaults().empty())
                app->openVault(AppConfig::defaultVaultDirectory());
            else
                press("Open");
            frames(4);
        }
        std::shared_ptr<scene::Parent> page() { return stage->getScene()->getRoot(); }
        void press(const std::string& button) { clickText(page(), button); }
        bool has(const std::string& text) { return find(page(), text) != nullptr; }
        static std::string bytes(const std::filesystem::path& file)
        {
            std::ifstream in(file, std::ios::binary);
            return {std::istreambuf_iterator<char>(in), {}};
        }
        void end()
        {
            app->stop();
            stage->hide();
            stage->setScene(nullptr);
            app.reset();
        }
        std::unique_ptr<App> app;
    };
}

TEST_F(AppTest, RemembersItsVault)
{
    start();
    EXPECT_EQ(app->window()->vault().directory(), std::filesystem::canonical(AppConfig::defaultVaultDirectory()));
    EXPECT_EQ(app->window()->currentPage()->title(), "Welcome");
    app->openVault(directory / "other");
    frames(3);
    EXPECT_EQ(app->window()->vault().directory().filename(), "other");
    end();
    start();
    EXPECT_EQ(app->window()->vault().directory().filename(), "other");
    app->openVault(directory / "other");
    EXPECT_NE(app->window()->currentPage(), nullptr) << "opening it again changes nothing";
    end();
}

TEST_F(AppTest, KeepsItsVaultWhenAnotherOneIsBroken)
{
    start();
    auto* before = app->window();
    {
        Vault broken(directory / "broken");
        broken.store().database().execute("DROP TABLE note_property");
    }
    answerWith("OK");
    app->openVault(directory / "broken");
    frames(4);
    EXPECT_EQ(app->window(), before);
    EXPECT_EQ(app->window()->root()->getScene(), stage->getScene().get());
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
    frames(6);
    EXPECT_EQ(app->window(), nullptr);
    ASSERT_TRUE(has("Which vault do you want to open?"));
    app->chooser()->focus();
    frames(2);
    key(KeyCode::DOWN);
    key(KeyCode::ENTER);
    frames(4);
    ASSERT_NE(app->window(), nullptr);
    EXPECT_EQ(app->window()->currentPage()->title(), "Welcome");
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
    key(KeyCode::ENTER);
    frames(4);
    EXPECT_EQ(app->window(), nullptr);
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
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        const auto name = field(pane, "Name");
        ASSERT_NE(name, nullptr);
        name->setText("a/b");
        WindowTest::press(pane, "Make the vault");
        frames(2);
        EXPECT_NE(find(pane, "A folder cannot have this name."), nullptr);
        name->setText("mine");
        WindowTest::press(pane, "Make the vault");
    });
    press("New vault…");
    frames(4);
    ASSERT_NE(app->window(), nullptr);
    EXPECT_EQ(app->window()->vault().directory(), std::filesystem::canonical(directory / "data" / "tree-md" / "mine"));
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
    EXPECT_EQ(app->window(), nullptr);
    EXPECT_TRUE(has("Of an older version; opening upgrades it"));
    EXPECT_FALSE(has("Open"));
    key(KeyCode::ENTER);
    frames(4);
    EXPECT_EQ(app->window(), nullptr) << "the enter key alone upgrades nothing";
    end();
    EXPECT_EQ(bytes(file), before);
    EXPECT_EQ(std::distance(std::filesystem::directory_iterator(old), {}), 1) << "no lock, no journal, no copy";

    launch();
    press("Upgrade and open");
    frames(4);
    ASSERT_NE(app->window(), nullptr);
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
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        EXPECT_EQ(field(pane, "Name")->getText(), "all");
        WindowTest::press(pane, "Restore");
    });
    press("Restore a backup…");
    frames(6);
    ASSERT_NE(app->window(), nullptr);
    EXPECT_EQ(app->window()->vault().directory(), std::filesystem::canonical(AppConfig::defaultVaultDirectory().parent_path() / "all"));
    EXPECT_EQ(app->window()->vault().store().quickFind("Kept").size(), 1u);
    end();
}

TEST_F(AppTest, TextsAreSavedWhenTheVaultChangesAndAtTheEnd)
{
    start();
    const auto open = [this] { return app->window()->currentPage(); };
    lookup<TextArea>(std::static_pointer_cast<NotePage>(open()->shared_from_this()), ".editor")->appendText("last words");
    end();
    start();
    EXPECT_NE(app->window()->vault().store().note(open()->noteId())->content.find("last words"), std::string::npos);
    end();
}
