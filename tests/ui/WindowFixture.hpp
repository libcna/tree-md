#pragma once

#include <gtest/gtest.h>

#include <deque>
#include <fstream>

#if !defined(_WIN32)
#include <unistd.h>
#endif

#include <CNAUI/detail/UiHost.hpp>
#include <CNAUI/detail/UiThread.hpp>

#include "ui/Dialogs.hpp"
#include "ui/MainWindow.hpp"

namespace treemd::test
{
    using namespace treemd::ui;
    using scene::input::Modifiers;

    /// The window of tree-md in a host of CNAUI without a display. The functions of the fixture play the user:
    /// they send keys and the mouse to the host as the window system would, and look for nodes by their text.
    class WindowTest : public ::testing::Test
    {
    protected:
        /// Runs the frames of a dialog that waits for its answer, and gives the answers of the test.
        struct Platform : detail::HostPlatform
        {
            explicit Platform(WindowTest& test) : test_(test) {}
            bool runNestedFrame() override { return test_.nestedFrame(); }
            WindowTest& test_;
        };

        void SetUp() override
        {
            setVariable("ANTHROPIC_API_KEY", ""); // the key of whoever runs the tests is none of their business
            dialogs::workPatience = std::chrono::minutes(1); // what takes a moment comes without a dialog, however busy the computer is
            detail::UiThread::instance().attach();
            stage = std::make_unique<stage::Stage>();
            stage->makePrimary(host);
            open();
        }
        void TearDown() override
        {
            EXPECT_TRUE(answers.empty()) << "a dialog was expected and did not come";
            close();
            stage.reset();
            detail::UiThread::instance().detach();
            std::filesystem::remove_all(directory);
        }

        /// Starts the application with the vault of the test, as at a new start.
        void open()
        {
            auto vault = std::make_unique<Vault>(directory / "vault");
            vault->createFirstContent();
            MainWindow::Environment environment;
            environment.openDocument = [this](const std::string& address) { opened.push_back(address); };
            environment.switchVault = [this](const std::filesystem::path& other) { switched.push_back(other); };
            environment.knownVaults = [this] { return std::vector{directory / "vault"}; };
            environment.forgetVault = [](const std::filesystem::path&) {};
            environment.saveSettings = [this](const Settings& changed) {
                settings = changed;
                return canSave;
            };
            environment.clipboard = [this] { return pasted; };
            environment.playSound = [this] { ++sounds; };
            environment.notify = [this](const std::string& title, const std::string& text) { notified.push_back(title + "|" + text); };
            environment.settings = settings;
            environment.checkForUpdate = [this](std::function<void(const update::Answer&)> done) {
                updateQuestions.push_back(std::move(done));
                return std::unique_ptr<update::Check>();
            };
            // Nor for pictures: the test has to answer.
            environment.loadPicture = [this](const std::string& address, std::function<void(const web::Loaded&)> done) {
                pictureQuestions.emplace_back(address, std::move(done));
                return std::make_unique<http::Job>();
            };
            environment.spelling = std::make_shared<Spelling>(std::vector<std::filesystem::path>{TREEMD_DICTIONARIES}, directory / "words.txt");
            // No test speaks with a server: the answer is prepared, and the request is kept.
            environment.startAi = [this](const ai::Request& request, std::function<void(const std::string&)> progress, std::function<void(const ai::Result&)> done) {
                aiRequests.push_back(request);
                ai::Result next = aiResult;
                if (!aiResults.empty())
                {
                    next = aiResults.front();
                    aiResults.pop_front();
                }
                application::Platform::runLater([this, request, progress, done, result = next] {
                    if (whileAi)
                        whileAi(request);
                    progress(result.text.substr(0, 3));
                    done(result);
                });
                return std::make_unique<ai::Job>();
            };
            window = std::make_unique<MainWindow>(*stage, std::move(vault), std::move(environment));
            auto scene = std::make_shared<scene::Scene>(window->root(), 1240, 780);
            scene->getStylesheets().add(stylesheet(settings));
            stage->setScene(scene);
            window->installKeys(*scene);
            window->restoreSession();
            stage->show();
            host.resize(1240, 780);
            host.setFocused(true);
            frames(3);
        }
        void close()
        {
            if (!window)
                return;
            window->saveAll();
            stage->setScene(nullptr);
            window.reset();
        }
        void restart()
        {
            close();
            open();
        }

        void frame(int milliseconds = 16)
        {
            now += std::chrono::milliseconds(milliseconds);
            detail::UiThread::instance().pump(now);
            host.pulse();
            (void)host.frame();
        }
        void frames(int count)
        {
            for (int i = 0; i < count; ++i)
                frame();
        }
        /// Lets time pass, so that timers end.
        void wait(int milliseconds)
        {
            for (int passed = 0; passed < milliseconds; passed += 50)
                frame(50);
        }

        // --- the user ---------------------------------------------------------------------------------------------

        static Modifiers ctrl(bool shift = false)
        {
            Modifiers modifiers;
            modifiers.control = true;
            modifiers.shift = shift;
            return modifiers;
        }
        static Modifiers alt()
        {
            Modifiers modifiers;
            modifiers.alt = true;
            return modifiers;
        }
        void key(KeyCode code, const Modifiers& modifiers = {})
        {
            host.keyPressed(code, modifiers);
            host.keyReleased(code, modifiers);
            frames(2);
        }
        void type(const std::string& text)
        {
            for (std::size_t at = 0; at < text.size();)
            {
                const auto length = static_cast<std::size_t>(utf8Length(text, at));
                host.keyTyped(text.substr(at, length));
                at += length;
            }
            frame();
        }
        static geometry::Point2D center(const Node& node)
        {
            const auto bounds = node.localToScreen(node.getLayoutBounds());
            return {bounds.getCenterX(), bounds.getCenterY()};
        }
        void click(geometry::Point2D place, MouseButton button = MouseButton::PRIMARY, const Modifiers& modifiers = {})
        {
            host.mouseMoved(place, modifiers);
            host.mousePressed(place, button, modifiers);
            frame();
            host.mouseReleased(place, button, modifiers);
            frames(3);
        }
        void click(const Node& node, MouseButton button = MouseButton::PRIMARY, const Modifiers& modifiers = {}) { click(center(node), button, modifiers); }
        /// Clicks what shows this text inside of @p in.
        void clickText(const std::shared_ptr<scene::Parent>& in, const std::string& text, const Modifiers& modifiers = {})
        {
            const auto node = find(in, text);
            ASSERT_NE(node, nullptr) << "nothing shows '" << text << "'";
            click(*node, MouseButton::PRIMARY, modifiers);
        }
        /// Fires a button. For one that opens a dialog from inside of a dialog: with a single host the click on the inner
        /// one would come while that on the outer one is still being worked on.
        static void press(const std::shared_ptr<scene::Parent>& in, const std::string& text)
        {
            const auto button = std::dynamic_pointer_cast<Button>(find(in, text));
            ASSERT_NE(button, nullptr) << text;
            ASSERT_FALSE(button->isDisabled()) << text;
            button->fire();
        }
        static std::shared_ptr<MenuItem> itemOf(const collections::ObservableList<MenuItemPtr>& items, const std::string& text)
        {
            for (const auto& item : items)
            {
                if (item->getText() == text)
                    return item;
                if (const auto sub = std::dynamic_pointer_cast<Menu>(item))
                    if (const auto found = itemOf(sub->getItems(), text))
                        return found;
            }
            return nullptr;
        }
        /// Chooses an item of the context menu that is open.
        void chooseFromMenu(const std::string& text)
        {
            for (stage::Window* each : std::vector<stage::Window*>(stage::Window::getWindows().asVector()))
                if (auto* open = dynamic_cast<ContextMenu*>(each); open != nullptr && open->isShowing())
                    if (const auto item = itemOf(open->getItems(), text))
                    {
                        open->hide();
                        item->fire();
                        frames(2);
                        return;
                    }
            ADD_FAILURE() << "no open menu has the item '" << text << "'";
        }
        /// Chooses an item of the menu of the window.
        void menu(const std::string& text)
        {
            const std::function<std::shared_ptr<MenuItem>(const collections::ObservableList<MenuItemPtr>&)> search = [&](const auto& items) -> std::shared_ptr<MenuItem> {
                for (const auto& item : items)
                {
                    if (item->getText() == text)
                        return item;
                    if (const auto sub = std::dynamic_pointer_cast<Menu>(item))
                        if (const auto found = search(sub->getItems()))
                            return found;
                }
                return nullptr;
            };
            for (const auto& each : lookup<MenuBar>(window->root(), ".menu-bar")->getMenus())
                if (const auto item = search(each->getItems()))
                {
                    item->fire();
                    frames(2);
                    return;
                }
            ADD_FAILURE() << "no menu has the item '" << text << "'";
        }
        void drag(const Node& from, geometry::Point2D to)
        {
            const auto start = center(from);
            host.mouseMoved(start);
            host.mousePressed(start);
            frame();
            for (int step = 1; step <= 4; ++step)
            {
                host.mouseMoved({start.getX() + (to.getX() - start.getX()) * step / 4, start.getY() + (to.getY() - start.getY()) * step / 4});
                frame();
            }
            host.mouseReleased(to);
            frames(3);
        }

        // --- what is shown -----------------------------------------------------------------------------------------

        /// The first visible node that shows this text: a label, a button, a cell or a piece of text.
        static NodePtr find(const NodePtr& in, const std::string& text)
        {
            if (!in || !in->isVisible())
                return nullptr;
            if (const auto labeled = std::dynamic_pointer_cast<Labeled>(in); labeled && labeled->getText() == text)
                return in;
            if (const auto piece = std::dynamic_pointer_cast<Text>(in); piece && piece->getText() == text)
                return in;
            for (const auto& child : in->childNodes())
                if (auto found = find(child, text))
                    return found;
            return nullptr;
        }
        [[nodiscard]] bool shows(const std::string& text) const { return find(window->root(), text) != nullptr; }
        template <typename T>
        static std::shared_ptr<T> lookup(const std::shared_ptr<scene::Parent>& in, const std::string& selector)
        {
            return std::dynamic_pointer_cast<T>(in->lookup(selector));
        }
        /// The field with this prompt.
        /// Of the environment; an empty value takes the variable away.
        static void setVariable(const std::string& name, const std::string& value)
        {
#if defined(_WIN32)
            _putenv_s(name.c_str(), value.c_str());
#else
            value.empty() ? ::unsetenv(name.c_str()) : ::setenv(name.c_str(), value.c_str(), 1);
#endif
        }
        /// Whether rights of files keep the one who runs the tests from nothing, or a folder has none that would.
        static bool mayWriteEverywhere()
        {
#if defined(_WIN32)
            return true;
#else
            return ::geteuid() == 0;
#endif
        }
        /// The first field of several lines.
        static std::shared_ptr<TextArea> fieldArea(const NodePtr& in)
        {
            if (const auto found = std::dynamic_pointer_cast<TextArea>(in))
                return found;
            for (const auto& child : in->childNodes())
                if (auto found = fieldArea(child))
                    return found;
            return nullptr;
        }
        static std::string textsIn(const NodePtr& in)
        {
            const auto labeled = std::dynamic_pointer_cast<Labeled>(in);
            std::string text = labeled && in->isVisible() ? "[" + labeled->getText() + "] " : std::string();
            for (const auto& child : in->childNodes())
                text += textsIn(child);
            return text;
        }
        static std::shared_ptr<TextField> field(const NodePtr& in, const std::string& prompt)
        {
            if (const auto found = std::dynamic_pointer_cast<TextField>(in); found && found->getPromptText() == prompt)
                return found;
            for (const auto& child : in->childNodes())
                if (auto found = field(child, prompt))
                    return found;
            return nullptr;
        }
        /// The field that has this text.
        static std::shared_ptr<TextField> fieldWith(const NodePtr& in, const std::string& text)
        {
            if (const auto found = std::dynamic_pointer_cast<TextField>(in); found && found->getText() == text)
                return found;
            for (const auto& child : in->childNodes())
                if (auto found = fieldWith(child, text))
                    return found;
            return nullptr;
        }

        [[nodiscard]] std::shared_ptr<NotePage> page() const { return std::static_pointer_cast<NotePage>(window->currentPage()->shared_from_this()); }
        [[nodiscard]] std::shared_ptr<TextArea> editor() const { return lookup<TextArea>(page(), ".editor"); }
        [[nodiscard]] std::shared_ptr<TextField> title() const { return lookup<TextField>(page(), ".note-title"); }
        [[nodiscard]] std::vector<std::string> tabs() const
        {
            std::vector<std::string> names;
            const auto pane = std::dynamic_pointer_cast<TabPane>(tabPane(window->root()));
            for (const auto& tab : pane->getTabs())
                names.push_back(tab->getText());
            return names;
        }
        static NodePtr tabPane(const NodePtr& in)
        {
            if (const auto pane = std::dynamic_pointer_cast<TabPane>(in); pane && pane->getTabClosingPolicy() == TabPane::TabClosingPolicy::ALL_TABS)
                return pane;
            for (const auto& child : in->childNodes())
                if (auto found = tabPane(child))
                    return found;
            return nullptr;
        }

        static std::vector<std::string> titlesOf(const std::vector<NoteInfo>& notes)
        {
            std::vector<std::string> names;
            for (const auto& note : notes)
                names.push_back(note.title);
            return names;
        }
        [[nodiscard]] Store& store() const { return window->vault().store(); }
        [[nodiscard]] Id treeId() const { return store().trees().front().id; }
        Id add(const std::string& name, const std::string& content = {}, std::optional<Id> parent = std::nullopt)
        {
            const Id id = store().createNote(treeId(), parent, name).id;
            if (!content.empty())
                store().setContent(id, content);
            if (parent)
                store().setExpanded(*parent, true);
            window->notesChanged();
            frames(3);
            return id;
        }
        void show(Id note, bool newTab = false)
        {
            window->openNote(note, newTab);
            frames(3);
        }

        // --- dialogs -------------------------------------------------------------------------------------------------

        /// What the user does in the next dialog; it gets the pane of the dialog.
        void answer(std::function<void(const std::shared_ptr<scene::Parent>&)> action) { answers.push_back(std::move(action)); }
        void answerWith(const std::string& button)
        {
            answer([this, button](const std::shared_ptr<scene::Parent>& pane) { clickText(pane, button); });
        }
        /// Types a path into the dialog that asks for a file or a folder.
        void answerWithPath(const std::filesystem::path& path, const std::string& button = {})
        {
            answer([this, path, button](const std::shared_ptr<scene::Parent>& pane) {
                const auto place = std::dynamic_pointer_cast<TextField>(pane->lookup(".text-field"));
                place->requestFocus();
                place->setText(path.string());
                key(KeyCode::ENTER); // a file is chosen by it
                if (!button.empty())
                    clickText(pane, button);
            });
        }
        bool nestedFrame()
        {
            frame();
            if (++waiting < 5) // the dialog is laid out first
                return true;
            waiting = 0;
            if (answers.empty())
            {
                ADD_FAILURE() << "a dialog came that the test does not expect: " << textsIn(host.layers().back()->getScene()->getRoot());
                return false;
            }
            // Every dialog must belong to the one below it; otherwise they block each other as windows of their own.
            const stage::Stage* below = stage.get();
            for (const auto* layer : host.layers())
                if (const auto* dialog = dynamic_cast<const stage::Stage*>(layer); dialog && dialog != stage.get() && dialog->getModality() != stage::Modality::NONE)
                {
                    EXPECT_EQ(dialog->getOwner(), below) << "the dialog '" << dialog->getTitle() << "' blocks another one";
                    below = dialog;
                }
            const auto action = std::move(answers.front());
            answers.pop_front();
            action(host.layers().back()->getScene()->getRoot());
            return true;
        }

        std::filesystem::path directory = std::filesystem::temp_directory_path() / ("treemd-ui-" + newUuid());
        Platform platform{*this};
        detail::UiHost host{platform};
        std::unique_ptr<stage::Stage> stage;
        std::unique_ptr<MainWindow> window;
        Settings settings;               ///< as the application keeps them from one start to the next
        bool canSave = true;             ///< whether their file can be written
        int sounds = 0;
        std::vector<std::string> notified; ///< how often something was heard
        Host::Pasted pasted;             ///< what the clipboard has besides text
        std::function<void(const ai::Request&)> whileAi; ///< done before the answer comes
        std::vector<ai::Request> aiRequests;
        ai::Result aiResult;             ///< what "Claude" answers
        std::deque<ai::Result> aiResults; ///< the same, one after the other; then comes aiResult
        std::vector<std::function<void(const update::Answer&)>> updateQuestions; ///< that wait for an answer
        std::vector<std::pair<std::string, std::function<void(const web::Loaded&)>>> pictureQuestions;
        std::vector<std::filesystem::path> switched; ///< vaults that were chosen in place of this one
        std::vector<std::string> opened; ///< what was given to the programs of the system
        std::deque<std::function<void(const std::shared_ptr<scene::Parent>&)>> answers;
        int waiting = 0;
        detail::UiThread::Clock::time_point now = detail::UiThread::Clock::now();
    };
}
