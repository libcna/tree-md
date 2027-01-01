#pragma once

#include <fstream>

#include <QSplitter>

#include "User.hpp"
#include "treemd/ui/EditorText.hpp"
#include "treemd/ui/MainWindow.hpp"

namespace treemd::test
{
    using namespace treemd::core::utils;
    
    /// The window of tree-md, without a display.
    class WindowTest : public UserTest
    {
    protected:
        void SetUp() override
        {
            UserTest::SetUp();
            open();
        }
        void TearDown() override
        {
            close();
            UserTest::TearDown();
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
                post([this, request, progress, done, result = next] {
                    if (whileAi)
                        whileAi(request);
                    progress(result.text.substr(0, 3));
                    done(result);
                });
                return std::make_unique<ai::Job>();
            };
            applyTheme(settings);
            window = new MainWindow(std::move(vault), std::move(environment));
            window->resize(1240, 780);
            window->restoreSession();
            window->show();
            window->activateWindow();
            (void)QTest::qWaitForWindowActive(window);
            settle();
        }
        void close()
        {
            if (window == nullptr)
                return;
            window->saveAll();
            delete window;
            window = nullptr;
            settle();
        }
        void restart()
        {
            close();
            open();
        }

        /// Chooses an item of the menu of the window.
        void menu(const std::string& text)
        {
            QAction* const action = actionOf(first<QMenuBar>(window)->actions(), text);
            ASSERT_NE(action, nullptr) << "no menu has the item '" << text << "'";
            action->trigger();
            settle();
        }
        /// One of the menus at the top.
        [[nodiscard]] QMenu* menuOf(const std::string& title) const
        {
            QAction* const action = actionOf(first<QMenuBar>(window)->actions(), title);
            return action == nullptr ? nullptr : action->menu();
        }
        [[nodiscard]] bool shows(const std::string& text) const { return static_cast<bool>(find(window, text)); }

        [[nodiscard]] NotePage* page() const { return window->currentPage(); }
        [[nodiscard]] QPlainTextEdit* editor() const { return styled<QPlainTextEdit>(page(), "editor"); }
        [[nodiscard]] std::string source() const { return treemd::ui::textOf(*editor()); }
        /// Writes a text in place of the present one, or behind it, as the user would do it.
        void write(const std::string& text) const
        {
            editor()->selectAll();
            editor()->insertPlainText(qs(text));
            settle();
        }
        void append(const std::string& text) const
        {
            editor()->moveCursor(QTextCursor::End);
            editor()->insertPlainText(qs(text));
        }
        /// @name Places in the source, as bytes
        /// @{
        void selectSource(std::size_t from, std::size_t to) const
        {
            const std::string text = source();
            QTextCursor cursor(editor()->document());
            cursor.setPosition(static_cast<int>(placeOf(text, from)));
            cursor.setPosition(static_cast<int>(placeOf(text, to)), QTextCursor::KeepAnchor);
            editor()->setTextCursor(cursor);
        }
        void replaceSource(std::size_t from, std::size_t to, const std::string& text) const
        {
            selectSource(from, to);
            editor()->insertPlainText(qs(text));
        }
        /// How far the source is scrolled down, in pixels.
        [[nodiscard]] double sourceScrolled() const { return editor()->verticalScrollBar()->value() * editor()->fontMetrics().lineSpacing(); }
        void caretTo(std::size_t place) const { selectSource(place, place); }
        [[nodiscard]] int caret() const { return byteAt(editor()->textCursor().position()); }
        [[nodiscard]] int selectionStart() const { return byteAt(editor()->textCursor().selectionStart()); }
        [[nodiscard]] int selectionEnd() const { return byteAt(editor()->textCursor().selectionEnd()); }
        [[nodiscard]] std::string selectedSource() const { return source().substr(static_cast<std::size_t>(selectionStart()), static_cast<std::size_t>(selectionEnd() - selectionStart())); }
        /// @}
        [[nodiscard]] QLineEdit* title() const { return styled<QLineEdit>(page(), "note-title"); }
        [[nodiscard]] std::string titleText() const { return str(title()->text()); }
        [[nodiscard]] MarkdownView* preview() const { return first<MarkdownView>(page()); }
        /// How the letters of a paragraph or of a piece of one are written in the preview.
        [[nodiscard]] QTextCharFormat formatInPreview(const std::string& text) const
        {
            for (QTextBlock block = preview()->document()->begin(); block.isValid(); block = block.next())
                for (auto piece = block.begin(); !piece.atEnd(); ++piece)
                    if (piece.fragment().text() == qs(text))
                        return piece.fragment().charFormat();
            ADD_FAILURE() << "the preview does not show '" << text << "'";
            return {};
        }
        /// Clicks the first check box of the preview.
        void clickCheckBox() const
        {
            const auto boxes = preview()->checkBoxes();
            ASSERT_FALSE(boxes.empty());
            click(Shown{preview()->viewport(), boxes.front()});
        }
        /// The left or the right side with its tabs.
        [[nodiscard]] TabWidget* sideAt(int side) const
        {
            for (const QSplitter* each : window->findChildren<QSplitter*>())
                if (auto* const pane = dynamic_cast<TabWidget*>(each->widget(side)); pane != nullptr && pane->objectName() == "notes")
                    return pane;
            return nullptr;
        }
        /// The titles of the tabs at the left side, or at the only one.
        [[nodiscard]] std::vector<std::string> tabs(int side = 0) const
        {
            std::vector<std::string> names;
            const TabWidget* const pane = sideAt(side);
            for (int i = 0; pane != nullptr && i < pane->count(); ++i)
                names.push_back(pane->title(i));
            return names;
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
            settle();
            return id;
        }
        /// Drops a note on what is shown in the tree, so many pixels below its middle. Without a display nothing can be dragged with
        /// the mouse, so the tree is told what it would be told then.
        void dropNote(Id note, const Shown& on, int below) const { EXPECT_TRUE(drop(*first<NoteTree>(window)->contentOf({note}), on, below)); }
        /// The same for whatever is dragged. Returns whether it was taken.
        static bool drop(const QMimeData& data, const Shown& on, int below)
        {
            if (!on)
            {
                ADD_FAILURE() << "there is nothing to drop it on";
                return false;
            }
            const QPoint place = on.center() + QPoint(0, below);
            QDragEnterEvent enter(place, Qt::MoveAction, &data, Qt::LeftButton, {});
            QApplication::sendEvent(on.widget, &enter);
            QDragMoveEvent move(place, Qt::MoveAction, &data, Qt::LeftButton, {});
            QApplication::sendEvent(on.widget, &move);
            QDropEvent drop(place, Qt::MoveAction, &data, Qt::LeftButton, {});
            QApplication::sendEvent(on.widget, &drop);
            settle();
            return enter.isAccepted() && move.isAccepted() && drop.isAccepted();
        }
        void show(Id note, bool newTab = false)
        {
            window->openNote(note, newTab);
            settle();
        }

    private:
        [[nodiscard]] int byteAt(int place) const { return treemd::ui::byteAt(*editor(), place); }

    protected:
        std::filesystem::path directory = std::filesystem::temp_directory_path() / ("treemd-ui-" + newUuid());
        MainWindow* window = nullptr;
        Settings settings;               ///< as the application keeps them from one start to the next
        bool canSave = true;             ///< whether their file can be written
        int sounds = 0;                  ///< how often something was heard
        std::vector<std::string> notified;
        Host::Pasted pasted;             ///< what the clipboard has besides text
        std::function<void(const ai::Request&)> whileAi; ///< done before the answer comes
        std::vector<ai::Request> aiRequests;
        ai::Result aiResult;             ///< what "Claude" answers
        std::deque<ai::Result> aiResults; ///< the same, one after the other; then comes aiResult
        std::vector<std::function<void(const update::Answer&)>> updateQuestions; ///< that wait for an answer
        std::vector<std::pair<std::string, std::function<void(const web::Loaded&)>>> pictureQuestions;
        std::vector<std::filesystem::path> switched; ///< vaults that were chosen in place of this one
        std::vector<std::string> opened; ///< what was given to the programs of the system
    };
}
