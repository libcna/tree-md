// A vault on two computers, as the user sees it: two configurations and one repository.
#include "../FakeGitHub.hpp"
#include "WindowFixture.hpp"
#include "treemd/ui/App.hpp"

using namespace treemd;
using namespace treemd::test;

namespace
{
    constexpr const char* PASSWORD = "five words are quite long";

    class SyncWindowTest : public WindowTest
    {
    protected:
        void SetUp() override
        {
            github::pause = std::chrono::milliseconds(1);
            github::otherServer = server.ask();
            useComputer("home");
            UserTest::SetUp();
        }
        void TearDown() override
        {
            end();
            github::otherServer = nullptr;
            WindowTest::TearDown();
        }
        void useComputer(const std::string& name)
        {
#if defined(_WIN32)
            setVariable("APPDATA", (directory / name / "config").string());
            setVariable("LOCALAPPDATA", (directory / name / "data").string());
#else
            setVariable("XDG_CONFIG_HOME", (directory / name / "config").string());
            setVariable("XDG_DATA_HOME", (directory / name / "data").string());
#endif
        }
        /// Starts the program with the vault that was open last, or a new one, and waits until GitHub has answered.
        void start(bool isAnswered = true)
        {
            app = std::make_unique<App>();
            app->resize(1240, 780);
            app->start(AppConfig::defaultVaultDirectory());
            app->activateWindow();
            (void)QTest::qWaitForWindowActive(app.get());
            settle();
            if (isAnswered && std::ranges::any_of(server.branches(), [](const std::string& each) { return each != "main"; }))
            {
                EXPECT_TRUE(waitFor([this] { return app->content() != nullptr && !button().empty() && button() != "Asking GitHub…"; })) << button();
            }
            settle();
        }
        void end()
        {
            if (!app)
                return;
            app->stop();
            app.reset();
            settle();
        }
        MainWindow& content() { return *app->content(); }
        Store& notes() { return content().vault().store(); }
        void choose(const std::string& item)
        {
            QAction* const action = actionOf(first<QMenuBar>(app.get())->actions(), item);
            ASSERT_NE(action, nullptr) << item;
            action->trigger();
            settle();
        }
        /// What the status line says about GitHub.
        std::string button()
        {
            for (QPushButton* each : app->findChildren<QPushButton*>())
                if (hasClass(each, "link-button") && each->isVisible() && (textOf(each).find("GitHub") != std::string::npos))
                    return textOf(each);
            return {};
        }
        std::string text() { return notes().note(notes().quickFind("Welcome").front().id)->content; }
        void write(const std::string& what)
        {
            auto* const editor = styled<QPlainTextEdit>(content().currentPage(), "editor");
            editor->selectAll();
            editor->insertPlainText(qs(what));
            settle();
        }
        void answerConnection(const std::string& last)
        {
            answer([last](QWidget* pane) {
                field(pane, "https://github.com/you/notes")->setText("https://github.com/me/notes");
                field(pane, "Token, github_pat_…")->setText("github_pat_x");
                press(pane, last);
            });
        }
        /// Connects the vault of this computer and sends it.
        void connectAndSend()
        {
            answerConnection("Connect");
            answer([](QWidget* pane) {
                field(pane, "Password")->setText(PASSWORD);
                field(pane, "The same again")->setText(PASSWORD);
                press(pane, "Use it");
            });
            answerWith("Send it");
            choose("Connection…");
            ASSERT_EQ(button(), "GitHub: version 1");
        }
        /// Opens the vault on the other computer.
        void openAtWork()
        {
            useComputer("work");
            app = std::make_unique<App>();
            app->resize(1240, 780);
            app->start(std::nullopt);
            settle();
            answerConnection("Connect");
            answer([](QWidget* pane) {
                field(pane, "Password")->setText("a wrong password");
                press(pane, "Go on");
                EXPECT_TRUE(find(pane, "This is not the password."));
                field(pane, "Password")->setText(PASSWORD);
                press(pane, "Go on");
            });
            answer([](QWidget* pane) {
                auto* const name = field(pane, "Name");
                EXPECT_EQ(str(name->text()), "notes");
                name->setText("vault"); // the usual one
                press(pane, "Fetch it");
            });
            press(app.get(), "From GitHub…");
            settle();
            ASSERT_NE(app->content(), nullptr);
            EXPECT_TRUE(waitFor([this] { return button() == "GitHub: version 1"; })) << button();
        }
        /// Something is written at work and sent; then the user is at home again.
        void workAndGoHome(const std::string& what)
        {
            write(what);
            answerWith("Send them");
            EXPECT_TRUE(content().mayClose());
            end();
            useComputer("home");
        }
        int versions()
        {
            return static_cast<int>(std::ranges::count_if(server.branches(), [](const std::string& each) { return each != "main"; }));
        }

        FakeGitHub server;
        std::unique_ptr<App> app;
    };
}

TEST_F(SyncWindowTest, AVaultGoesFromOneComputerToTheOtherAndBack)
{
    start();
    EXPECT_EQ(button(), "") << "who does not use it sees nothing of it";
    answer([](QWidget* pane) {
        field(pane, "https://github.com/you/notes")->setText("notes");
        press(pane, "Connect");
        EXPECT_TRUE(find(pane, "This is not the address of a repository on GitHub, such as https://github.com/you/notes."));
        field(pane, "https://github.com/you/notes")->setText("https://github.com/me/notes");
        press(pane, "Connect");
        EXPECT_TRUE(find(pane, "The token is missing."));
        field(pane, "Token, github_pat_…")->setText("github_pat_x");
        press(pane, "Connect");
    });
    answer([](QWidget* pane) {
        field(pane, "Password")->setText("short");
        press(pane, "Use it");
        EXPECT_NE(textsIn(pane).find("At least 12 characters"), std::string::npos);
        field(pane, "Password")->setText(PASSWORD);
        press(pane, "Use it");
        EXPECT_TRUE(find(pane, "The two passwords are not the same."));
        field(pane, "The same again")->setText(PASSWORD);
        press(pane, "Use it");
    });
    answerWith("Send it");
    choose("Send to GitHub"); // it asks for the connection first
    EXPECT_EQ(button(), "GitHub: version 1");
    EXPECT_EQ(versions(), 1);
    EXPECT_TRUE(content().mayClose()) << "there is nothing to ask";
    end();

    openAtWork();
    EXPECT_NE(text().find("# Welcome"), std::string::npos);
    write("written at work");
    EXPECT_TRUE(waitFor([this] { return button() == "Not sent to GitHub"; }));
    answerWith("Cancel");
    EXPECT_FALSE(content().mayClose());
    EXPECT_EQ(versions(), 1);
    answerWith("Send them");
    EXPECT_TRUE(content().mayClose());
    EXPECT_EQ(versions(), 2);
    end();

    useComputer("home");
    answer([](QWidget* pane) {
        EXPECT_TRUE(find(pane, "There is a newer version of this vault on GitHub."));
        press(pane, "Fetch it");
    });
    start();
    EXPECT_TRUE(waitFor([this] { return app->content() != nullptr && button() == "GitHub: version 2"; })) << button();
    EXPECT_EQ(text(), "written at work");
    EXPECT_EQ(str(styled<QPlainTextEdit>(content().currentPage(), "editor")->toPlainText()), "written at work");
    EXPECT_EQ(content().vault().directory(), std::filesystem::canonical(AppConfig::defaultVaultDirectory()));
}

TEST_F(SyncWindowTest, WithChangesOnBothSidesTheUserChooses)
{
    start();
    connectAndSend();
    end();
    openAtWork();
    workAndGoHome("written at work");

    // Not now: it is written at home, too.
    answerWith("Cancel");
    start();
    EXPECT_EQ(button(), "A newer version is on GitHub");
    write("written at home");
    answer([](QWidget* pane) {
        EXPECT_TRUE(find(pane, "The vault was changed here and on GitHub."));
        press(pane, "Cancel");
    });
    choose("Send to GitHub");
    EXPECT_EQ(versions(), 2);
    EXPECT_EQ(text(), "written at home");

    std::string told;
    answerWith("Go on with that of GitHub");
    answer([&told](QWidget* pane) {
        told = textsIn(pane);
        press(pane, "OK");
    });
    choose("Fetch from GitHub");
    EXPECT_TRUE(waitFor([this] { return app->content() != nullptr && button() == "GitHub: version 2"; })) << button();
    EXPECT_EQ(text(), "written at work");
    EXPECT_NE(told.find("not-sent-"), std::string::npos) << told;
    std::filesystem::path kept;
    for (const auto& each : std::filesystem::directory_iterator(content().vault().directory() / "backups"))
        if (startsWith(each.path().filename().string(), "not-sent-"))
            kept = each.path();
    {
        Vault vault(kept);
        EXPECT_EQ(vault.store().note(vault.store().quickFind("Welcome").front().id)->content, "written at home");
    }

    // The other way: this vault becomes the next version, and the one that was there stays.
    write("home once more");
    ASSERT_TRUE(content().saveAll());
    answerWith("Go without sending");
    EXPECT_TRUE(content().mayClose());
    end();
    useComputer("work");
    answer([](QWidget* pane) {
        EXPECT_NE(textsIn(pane).find("has changes that are not on GitHub."), std::string::npos) << textsIn(pane);
        press(pane, "Go on");
    });
    start();
    EXPECT_EQ(button(), "GitHub: version 2");
    workAndGoHome("work once more");
    answerWith("Go on with this one");
    start();
    EXPECT_TRUE(waitFor([this] { return button() == "GitHub: version 4"; })) << button();
    EXPECT_EQ(text(), "home once more");
    EXPECT_EQ(versions(), 4);
}

TEST_F(SyncWindowTest, WithoutAConnectionTheVaultIsUsedAsAlways)
{
    start();
    connectAndSend();
    end();
    server.before = [](const http::Question&) { return std::optional(http::Answer{0, {}, "no network", 0}); };
    start();
    EXPECT_EQ(button(), "GitHub was not reached");
    write("without a network");
    EXPECT_TRUE(waitFor([this] { return button() == "Not sent to GitHub"; }));
    answerWith("Send them");
    answer([](QWidget* pane) {
        EXPECT_TRUE(find(pane, "GitHub could not be asked."));
        press(pane, "OK");
    });
    EXPECT_FALSE(content().mayClose());
    answerWith("Go without sending");
    EXPECT_TRUE(content().mayClose());
    end();
    server.before = nullptr;
    start();
    EXPECT_EQ(button(), "Not sent to GitHub");
    choose("Send to GitHub");
    EXPECT_EQ(button(), "GitHub: version 2");
}

TEST_F(SyncWindowTest, AnOlderVaultCanBeSentOverANewerOne)
{
    start();
    connectAndSend();
    end();
    openAtWork();
    workAndGoHome("written at work");
    answerWith("Cancel");
    start();
    EXPECT_EQ(button(), "A newer version is on GitHub");
    answerWith("Cancel");
    choose("Send to GitHub");
    EXPECT_EQ(versions(), 2);
    answerWith("Send this older one");
    choose("Send to GitHub");
    EXPECT_EQ(button(), "GitHub: version 3");
    EXPECT_EQ(versions(), 3) << "the one that was there stays";
    EXPECT_NE(text().find("# Welcome"), std::string::npos);
}

TEST_F(SyncWindowTest, AVaultIsNotConnectedWithTheRepositoryOfAnother)
{
    start();
    connectAndSend();
    // The repository gets the versions of another vault.
    end();
    std::filesystem::rename(AppConfig::defaultVaultDirectory(), directory / "aside");
    server.refs.clear();
    std::filesystem::remove_all(AppConfig::defaultFile().parent_path());
    start();
    connectAndSend();
    end();
    std::filesystem::remove_all(AppConfig::defaultVaultDirectory());
    std::filesystem::rename(directory / "aside", AppConfig::defaultVaultDirectory());
    start();
    EXPECT_EQ(button(), "GitHub has another vault");
    answer([](QWidget* pane) {
        EXPECT_NE(textsIn(pane).find("has the versions of another vault"), std::string::npos) << textsIn(pane);
        press(pane, "OK");
    });
    choose("Send to GitHub");
    EXPECT_EQ(versions(), 1);
}

TEST_F(SyncWindowTest, TheVersionsCanBeOpenedAndRemoved)
{
    start();
    connectAndSend();
    write("second");
    choose("Send to GitHub");
    ASSERT_EQ(button(), "GitHub: version 2");
    answer([this](QWidget* pane) {
        EXPECT_FALSE(find(pane, "Remove it…")->isEnabled()) << "the present one stays";
        click(find(pane, "Version 1"));
        press(pane, "Make a vault of it…");
    });
    answer([](QWidget* pane) {
        EXPECT_EQ(str(field(pane, "Name")->text()), "vault-version-1");
        press(pane, "Fetch it");
    });
    answerWith("Open it");
    choose("Versions…");
    EXPECT_TRUE(waitFor([this] { return app->content() != nullptr && content().vault().directory().filename() == "vault-version-1"; }));
    settle();
    EXPECT_NE(text().find("# Welcome"), std::string::npos);
    EXPECT_EQ(button(), "") << "it is not connected";
    end();

    start();
    answer([this](QWidget* pane) {
        click(find(pane, "Version 1"));
        press(pane, "Remove it…");
    });
    answerWith("Remove it");
    choose("Versions…");
    EXPECT_EQ(versions(), 1);
}

TEST_F(SyncWindowTest, ThePasswordAndTheConnectionCanBeChanged)
{
    start();
    connectAndSend();
    end();
    openAtWork();
    end();
    useComputer("home");
    start();
    answerWith("Another password…");
    answer([](QWidget* pane) {
        field(pane, "Password")->setText("quite another password");
        field(pane, "The same again")->setText("quite another password");
        press(pane, "Use it");
    });
    choose("Connection…");
    EXPECT_EQ(button(), "GitHub: version 2");
    answerWith("Disconnect…");
    answerWith("Disconnect");
    choose("Connection…");
    EXPECT_EQ(button(), "");
    end();
    std::ifstream config(AppConfig::defaultFile());
    EXPECT_EQ(std::string(std::istreambuf_iterator<char>(config), {}).find("github_pat_x"), std::string::npos);

    useComputer("work");
    answer([](QWidget* pane) {
        EXPECT_TRUE(find(pane, "The vault on GitHub has another password now"));
        field(pane, "Password")->setText("quite another password");
        press(pane, "Go on");
    });
    start();
    EXPECT_TRUE(waitFor([this] { return button() == "GitHub: version 2"; })) << button();
    end();
    start();
    EXPECT_EQ(button(), "GitHub: version 2") << "it is asked once";
}

TEST_F(SyncWindowTest, AVaultThatIsReplacedWhileItsFilesAreGoneStaysOpen)
{
    start();
    connectAndSend();
    end();
    openAtWork();
    workAndGoHome("written at work");
    // The folder for the copy cannot be made: nothing is replaced, and the vault is open again.
    std::filesystem::remove_all(AppConfig::defaultVaultDirectory() / "backups");
    std::ofstream(AppConfig::defaultVaultDirectory() / "backups") << "a file";
    answerWith("Fetch it");
    answer([](QWidget* pane) {
        EXPECT_TRUE(find(pane, "The version from GitHub could not be put in the place of the vault."));
        press(pane, "OK");
    });
    answerWith("Cancel"); // it is offered again
    start();
    EXPECT_TRUE(waitFor([this] { return answers.empty() && app->content() != nullptr; }));
    settle();
    EXPECT_NE(text().find("# Welcome"), std::string::npos);
}
