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
            ::setenv("XDG_CONFIG_HOME", (directory / "config").c_str(), 1);
            ::setenv("XDG_DATA_HOME", (directory / "data").c_str(), 1);
            detail::UiThread::instance().attach();
            stage = std::make_unique<stage::Stage>();
            stage->makePrimary(host);
        }
        void start()
        {
            app = std::make_unique<App>();
            app->start(*stage);
            host.resize(1240, 780);
            host.setFocused(true);
            frames(3);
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

    // Not even as the vault of the last time does it keep the program from starting.
    end();
    {
        AppConfig config;
        config.set("vault", (directory / "broken").string());
        config.save();
    }
    answerWith("OK");
    start();
    frames(4);
    ASSERT_NE(app->window(), nullptr);
    EXPECT_NE(app->window()->currentPage(), nullptr);
    end();
}

TEST_F(AppTest, AMissingVaultIsNotReplacedByAnEmptyOne)
{
    {
        AppConfig config;
        config.set("vault", (directory / "unplugged" / "vault").string());
        config.save();
    }
    answerWith("OK");
    start();
    frames(4);
    EXPECT_FALSE(std::filesystem::exists(directory / "unplugged"));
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
