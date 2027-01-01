// The user of the tests: presses keys, moves the mouse, answers dialogs and looks for what is shown by its text.
#pragma once

#include <gtest/gtest.h>

#include <deque>
#include <functional>

#if !defined(_WIN32)
#include <unistd.h>
#endif

#include <QAbstractItemView>
#include <QAbstractScrollArea>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QElapsedTimer>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QMimeData>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QTabBar>
#include <QTest>
#include <QTextBlock>
#include <QTextEdit>
#include <QTreeView>
#include <QUrl>

#include "treemd/ui/Dialogs.hpp"
#include "treemd/ui/Ui.hpp"
#include "treemd/ui/Widgets.hpp"

namespace treemd::test
{
    using namespace treemd::ui;

    /// Something that is shown: a widget, or a place in one, such as a row of a list, a tab or a piece of text.
    struct Shown
    {
        QWidget* widget = nullptr;
        QRect box; ///< in the coordinates of the widget
        explicit operator bool() const { return widget != nullptr; }
        QWidget* operator->() const { return widget; }
        [[nodiscard]] QPoint center() const { return box.center(); }
        [[nodiscard]] QPoint onScreen() const { return widget->mapToGlobal(center()); }
    };

    class UserTest : public ::testing::Test
    {
    protected:
        void SetUp() override
        {
            setVariable("ANTHROPIC_API_KEY", ""); // the key of whoever runs the tests is none of their business
            dialogs::workPatience = std::chrono::minutes(1); // what takes a moment comes without a dialog, however busy the computer is
            watching_ = std::make_unique<QObject>();
            watch();
        }
        void TearDown() override
        {
            EXPECT_TRUE(answers.empty()) << "a dialog was expected and did not come";
            watching_.reset();
        }

        // --- time ---------------------------------------------------------------------------------------------------

        /// Lets everything happen that is due.
        static void settle()
        {
            for (int i = 0; i < 4; ++i)
            {
                QCoreApplication::sendPostedEvents();
                QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
                QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
            }
        }
        /// Lets time pass, so that timers end.
        static void wait(int milliseconds) { QTest::qWait(milliseconds); }
        /// Waits until something is so, but not forever.
        static bool waitFor(const std::function<bool()>& isSo, int milliseconds = 5000) { return QTest::qWaitFor(isSo, milliseconds); }

        // --- keys and mouse -------------------------------------------------------------------------------------------

        static Qt::KeyboardModifiers ctrl(bool shift = false) { return shift ? Qt::ControlModifier | Qt::ShiftModifier : Qt::ControlModifier; }
        static Qt::KeyboardModifiers alt() { return Qt::AltModifier; }
        static QWidget* keyTarget()
        {
            if (QWidget* popup = QApplication::activePopupWidget())
                return popup;
            if (QWidget* focus = QApplication::focusWidget())
                return focus;
            if (QWidget* active = QApplication::activeWindow())
                return active;
            // Without a display no window becomes active when the one before it is closed, as on a desktop.
            QWidget* next = QApplication::activeModalWidget();
            for (QWidget* each : QApplication::topLevelWidgets())
                if (next == nullptr && each->isVisible() && each->windowType() == Qt::Window)
                    next = each;
            if (next == nullptr)
                return nullptr;
            next->activateWindow();
            (void)QTest::qWaitForWindowActive(next, 1000);
            return QApplication::focusWidget() != nullptr ? QApplication::focusWidget() : next;
        }
        static void key(Qt::Key code, Qt::KeyboardModifiers modifiers = Qt::NoModifier)
        {
            QWidget* const target = keyTarget();
            ASSERT_NE(target, nullptr) << "nothing has the keys";
            QTest::keyClick(target, code, modifiers);
            settle();
        }
        static void type(const std::string& text)
        {
            const QString letters = qs(text);
            for (qsizetype i = 0; i < letters.size(); ++i)
            {
                QWidget* const target = keyTarget();
                ASSERT_NE(target, nullptr) << "nothing has the keys";
                const qsizetype length = letters[i].isHighSurrogate() ? 2 : 1;
                QTest::sendKeyEvent(QTest::Click, target, length == 1 && letters[i].unicode() < 128 ? QTest::asciiToKey(static_cast<char>(letters[i].unicode())) : Qt::Key_unknown, letters.mid(i, length), Qt::NoModifier);
                i += length - 1;
            }
            settle();
        }
        static void click(const Shown& what, Qt::MouseButton button = Qt::LeftButton, Qt::KeyboardModifiers modifiers = Qt::NoModifier)
        {
            ASSERT_TRUE(what);
            QTest::mouseMove(what.widget, what.center());
            QTest::mouseClick(what.widget, button, modifiers, what.center());
            settle();
        }
        static void click(QWidget* widget, Qt::MouseButton button = Qt::LeftButton, Qt::KeyboardModifiers modifiers = Qt::NoModifier) { click(Shown{widget, widget->rect()}, button, modifiers); }
        static void pointAt(QWidget* widget, QPoint place)
        {
            QMouseEvent move(QEvent::MouseMove, place, widget->mapToGlobal(place), Qt::NoButton, Qt::NoButton, {});
            QApplication::sendEvent(widget, &move);
            settle();
        }
        /// Turns the wheel by so many pixels; down is less than 0.
        static void wheel(QWidget* over, int by, Qt::KeyboardModifiers modifiers = Qt::NoModifier)
        {
            if (auto* const area = qobject_cast<QAbstractScrollArea*>(over))
                over = area->viewport();
            const QPoint place = over->rect().center();
            QWheelEvent event(place, over->mapToGlobal(place), {}, QPoint(0, by * 3), Qt::NoButton, modifiers, Qt::NoScrollPhase, false);
            QApplication::sendEvent(over, &event);
            settle();
        }
        /// Turns it until nothing moves any more.
        static void wheelToEnd(QAbstractScrollArea* over, bool isDown)
        {
            for (int before = -1; before != over->verticalScrollBar()->value();)
            {
                before = over->verticalScrollBar()->value();
                wheel(over, isDown ? -1000 : 1000);
            }
        }
        /// The places of a widget over which the pointer becomes a hand, from left to right.
        static std::vector<QPoint> clickable(QWidget* widget)
        {
            std::vector<QPoint> places;
            for (int x = 3; x < widget->width(); x += 6)
                for (int y = 3; y < widget->height(); y += 6)
                {
                    QMouseEvent move(QEvent::MouseMove, QPoint(x, y), widget->mapToGlobal(QPoint(x, y)), Qt::NoButton, Qt::NoButton, {});
                    QApplication::sendEvent(widget, &move);
                    if (widget->cursor().shape() == Qt::PointingHandCursor)
                        places.emplace_back(x, y);
                }
            return places;
        }
        /// Drags what is shown to a place of the screen.
        static void drag(const Shown& from, QPoint to)
        {
            ASSERT_TRUE(from);
            QTest::mousePress(from.widget, Qt::LeftButton, {}, from.center());
            const QPoint start = from.center(), end = from.widget->mapFromGlobal(to);
            for (int step = 1; step <= 4; ++step)
            {
                QMouseEvent move(QEvent::MouseMove, start + (end - start) * step / 4, from.widget->mapToGlobal(start + (end - start) * step / 4), Qt::NoButton, Qt::LeftButton, {});
                QApplication::sendEvent(from.widget, &move);
            }
            QTest::mouseRelease(from.widget, Qt::LeftButton, {}, end);
            settle();
        }
        /// Drops files on a widget, as from a file manager.
        static void dropFiles(QWidget* on, const std::vector<std::filesystem::path>& files)
        {
            QMimeData data;
            QList<QUrl> addresses;
            for (const auto& file : files)
                addresses.append(urlOf(file.string()));
            data.setUrls(addresses);
            if (auto* const area = qobject_cast<QAbstractScrollArea*>(on))
                on = area->viewport();
            const QPoint place = on->rect().center();
            QDragEnterEvent enter(place, Qt::CopyAction, &data, Qt::LeftButton, {});
            QApplication::sendEvent(on, &enter);
            QDragMoveEvent move(place, Qt::CopyAction, &data, Qt::LeftButton, {});
            QApplication::sendEvent(on, &move);
            QDropEvent drop(place, Qt::CopyAction, &data, Qt::LeftButton, {});
            QApplication::sendEvent(on, &drop);
            settle();
        }
        static void doubleClick(const Shown& what)
        {
            ASSERT_TRUE(what);
            QTest::mouseClick(what.widget, Qt::LeftButton, {}, what.center());
            QTest::mouseDClick(what.widget, Qt::LeftButton, {}, what.center());
            settle();
        }
        /// Asks for the menu of a place, as with the right button.
        static void askForMenu(const Shown& what)
        {
            ASSERT_TRUE(what);
            QTest::mousePress(what.widget, Qt::RightButton, {}, what.center());
            QContextMenuEvent event(QContextMenuEvent::Mouse, what.center(), what.onScreen());
            QApplication::sendEvent(what.widget, &event);
            QTest::mouseRelease(what.widget, Qt::RightButton, {}, what.center());
            settle();
        }
        /// Clicks what shows this text inside of @p in.
        static void clickText(QWidget* in, const std::string& text, Qt::KeyboardModifiers modifiers = Qt::NoModifier)
        {
            const Shown shown = find(in, text);
            ASSERT_TRUE(shown) << "nothing shows '" << text << "': " << textsIn(in);
            click(shown, Qt::LeftButton, modifiers);
        }
        /// Presses a button that has to be there and enabled.
        static void press(QWidget* in, const std::string& text)
        {
            auto* const button = qobject_cast<QAbstractButton*>(find(in, text).widget);
            ASSERT_NE(button, nullptr) << text << ": " << textsIn(in);
            ASSERT_TRUE(button->isEnabled()) << text;
            button->click();
            settle();
        }
        static QAction* actionOf(const QList<QAction*>& actions, const std::string& text)
        {
            for (QAction* action : actions)
            {
                if (str(action->text().replace("&&", "&")) == text)
                    return action;
                if (action->menu() != nullptr)
                {
                    Q_EMIT action->menu()->aboutToShow();
                    if (QAction* found = actionOf(action->menu()->actions(), text))
                        return found;
                }
            }
            return nullptr;
        }
        static QMenu* openMenu() { return qobject_cast<QMenu*>(QApplication::activePopupWidget()); }
        /// Chooses an item of the menu that is open.
        static void chooseFromMenu(const std::string& text)
        {
            QMenu* const open = openMenu();
            ASSERT_NE(open, nullptr) << "no menu is open";
            QAction* const action = actionOf(open->actions(), text);
            ASSERT_NE(action, nullptr) << "the open menu has no item '" << text << "'";
            ASSERT_TRUE(action->isEnabled()) << text;
            // As a click does it: the action comes while the menu goes.
            open->close();
            action->trigger();
            settle();
        }

        // --- what is shown -----------------------------------------------------------------------------------------------

        static std::string textOf(const QAbstractButton* button) { return str(button->text().replace("&&", "&")); }

        /// Where a row of a list has this text besides that of its first line.
        static QRect partOf(QAbstractItemView* view, const QModelIndex& index, const std::string& text)
        {
            if (dynamic_cast<RowList*>(view) == nullptr)
                return {};
            const Row& row = RowList::rowOf(index);
            const auto has = [&](const std::vector<ui::Run>& runs) {
                std::string line;
                for (const ui::Run& run : runs)
                {
                    if (run.text == text)
                        return true;
                    line += run.text;
                }
                return line == text;
            };
            const bool isThere = row.end == text || has(row.snippet) || std::ranges::any_of(row.lines, has);
            return isThere ? view->visualRect(index) : QRect();
        }
        /// The first visible place that shows this text: a label, a button, a tab, a row of a list or of a tree, or a paragraph or
        /// a piece of one, such as a link.
        static Shown find(QWidget* in, const std::string& text)
        {
            if (in == nullptr || !in->isVisible())
                return {};
            const QString wanted = qs(text);
            if (const auto* label = qobject_cast<QLabel*>(in); label != nullptr && label->text() == wanted)
                return {in, in->rect()};
            if (const auto* button = qobject_cast<QAbstractButton*>(in); button != nullptr && textOf(button) == text)
                return {in, in->rect()};
            if (auto* tabs = qobject_cast<QTabBar*>(in))
                for (int i = 0; i < tabs->count(); ++i)
                    if (tabs->isTabVisible(i) && tabs->tabText(i).replace("&&", "&") == wanted)
                        return {in, tabs->tabRect(i)};
            if (auto* view = qobject_cast<QAbstractItemView*>(in); view != nullptr && view->model() != nullptr)
            {
                const std::function<Shown(const QModelIndex&)> search = [&](const QModelIndex& parent) -> Shown {
                    for (int i = 0; i < view->model()->rowCount(parent); ++i)
                    {
                        const QModelIndex index = view->model()->index(i, 0, parent);
                        if (const QRect part = partOf(view, index, text); !part.isEmpty())
                            return {view->viewport(), part};
                        if (index.data().toString() == wanted && !view->visualRect(index).isEmpty())
                            return {view->viewport(), view->visualRect(index)};
                        if (const auto* tree = qobject_cast<QTreeView*>(view); tree != nullptr && !tree->isExpanded(index))
                            continue;
                        if (const Shown below = search(index))
                            return below;
                    }
                    return {};
                };
                if (const Shown row = search({}))
                    return row;
            }
            if (auto* edit = qobject_cast<QTextEdit*>(in))
            {
                const auto boxOf = [edit](int from, int to) {
                    QTextCursor cursor(edit->document());
                    cursor.setPosition(from);
                    const QRect first = edit->cursorRect(cursor);
                    cursor.setPosition(to);
                    const QRect last = edit->cursorRect(cursor);
                    return first.top() == last.top() ? first.united(last) : QRect(first.topLeft(), QSize(10, first.height()));
                };
                for (QTextBlock block = edit->document()->begin(); block.isValid(); block = block.next())
                {
                    if (block.text() == wanted)
                        return {edit->viewport(), boxOf(block.position(), block.position() + block.length() - 1)};
                    for (auto piece = block.begin(); !piece.atEnd(); ++piece)
                        if (piece.fragment().text() == wanted)
                            return {edit->viewport(), boxOf(piece.fragment().position(), piece.fragment().position() + piece.fragment().length())};
                }
            }
            for (QObject* child : in->children())
                if (auto* widget = qobject_cast<QWidget*>(child); widget != nullptr && !widget->isWindow())
                    if (const Shown found = find(widget, text))
                        return found;
            return {};
        }
        /// All texts of labels and buttons that are shown, for messages and for looking for a part of one.
        static std::string textsIn(QWidget* in)
        {
            std::string all;
            if (in == nullptr || !in->isVisible())
                return all;
            if (const auto* label = qobject_cast<QLabel*>(in); label != nullptr)
                all = "[" + str(label->text()) + "] ";
            else if (const auto* button = qobject_cast<QAbstractButton*>(in); button != nullptr)
                all = "[" + textOf(button) + "] ";
            for (QObject* child : in->children())
                if (auto* widget = qobject_cast<QWidget*>(child); widget != nullptr && !widget->isWindow())
                    all += textsIn(widget);
            return all;
        }
        /// The first widget of a type below @p in that fits, whether it is shown or not.
        template <typename T>
        static T* first(QWidget* in, const std::function<bool(T*)>& fits = {})
        {
            for (QWidget* child : in->findChildren<QWidget*>())
                if (T* const each = dynamic_cast<T*>(child); each != nullptr && (!fits || fits(each)))
                    return each;
            return nullptr;
        }
        /// The first widget of a class of the rules in Theme.cpp.
        template <typename T = QWidget>
        static T* styled(QWidget* in, const std::string& name)
        {
            return first<T>(in, [&](T* each) { return hasClass(each, name); });
        }
        /// The field with this prompt.
        static QLineEdit* field(QWidget* in, const std::string& prompt)
        {
            return first<QLineEdit>(in, [&](QLineEdit* each) { return each->placeholderText() == qs(prompt); });
        }
        /// The field that has this text.
        static QLineEdit* fieldWith(QWidget* in, const std::string& text)
        {
            return first<QLineEdit>(in, [&](QLineEdit* each) { return each->text() == qs(text); });
        }
        /// How far something is scrolled down, from 0 to 1.
        static double scrolled(const QAbstractScrollArea* area)
        {
            const QScrollBar* const bar = area->verticalScrollBar();
            return bar->maximum() == 0 ? 0 : static_cast<double>(bar->value()) / bar->maximum();
        }
        /// The first field of several lines that can be written into.
        static QPlainTextEdit* fieldArea(QWidget* in) { return first<QPlainTextEdit>(in); }

        // --- dialogs --------------------------------------------------------------------------------------------------------

        /// What the user does in the next dialog.
        void answer(std::function<void(QWidget*)> action) { answers.push_back(std::move(action)); }
        void answerWith(const std::string& button)
        {
            answer([button](QWidget* dialog) { press(dialog, button); });
        }
        /// Types a path into the dialog that asks for a file or a folder.
        void answerWithPath(const std::filesystem::path& path, const std::string& button = {})
        {
            answer([path, button](QWidget* dialog) {
                auto* const place = first<QLineEdit>(dialog);
                ASSERT_NE(place, nullptr);
                place->setFocus();
                place->setText(qs(path.string()));
                QTest::keyClick(place, Qt::Key_Return); // a file is chosen by it
                if (!button.empty())
                    press(dialog, button);
            });
        }
        std::deque<std::function<void(QWidget*)>> answers;

        // --- surroundings -----------------------------------------------------------------------------------------------------

        /// Of the environment; an empty value takes the variable away.
        static void setVariable(const std::string& name, const std::string& value) { value.empty() ? qunsetenv(name.c_str()) : qputenv(name.c_str(), QByteArray::fromStdString(value)); }
        /// Whether rights of files keep the one who runs the tests from nothing, or a folder has none that would.
        static bool mayWriteEverywhere()
        {
#if defined(_WIN32)
            return true;
#else
            return ::geteuid() == 0;
#endif
        }

    private:
        /// Looks again and again whether a dialog waits for its answer. An action may open the next dialog and wait for it, so each
        /// look is asked for anew before the action of this one begins.
        void watch()
        {
            QTimer::singleShot(5, watching_.get(), [this] {
                auto* const dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
                const bool isReady = dialog != nullptr && dialog->isVisible() && dialog != busy_ && ++waiting_ >= 4; // it is laid out first
                if (!isReady)
                {
                    watch();
                    return;
                }
                waiting_ = 0;
                if (answers.empty())
                {
                    ADD_FAILURE() << "a dialog came that the test does not expect: " << str(dialog->windowTitle()) << " " << textsIn(dialog);
                    watch();
                    dialog->reject();
                    return;
                }
                for (const QLineEdit* each : dialog->findChildren<QLineEdit*>())
                    EXPECT_TRUE(each->maxLength() > 32767 || each->parentWidget()->inherits("QAbstractSpinBox")) << "a longer text would be cut off in " << str(dialog->windowTitle()) << " " << str(each->placeholderText());
                const auto action = std::move(answers.front());
                answers.pop_front();
                const QPointer<QDialog> before = std::exchange(busy_, dialog);
                watch();
                const QPointer<QObject> still = watching_.get();
                action(dialog);
                if (still)
                    busy_ = before;
            });
        }
        std::unique_ptr<QObject> watching_;
        QPointer<QDialog> busy_; ///< that an action works on now
        int waiting_ = 0;
    };
}
