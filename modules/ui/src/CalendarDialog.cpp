#include <array>

#include <QGridLayout>
#include <QKeyEvent>
#include <QMouseEvent>

#include "treemd/core/Calendar.hpp"
#include "treemd/core/Templates.hpp"
#include "treemd/ui/Dialogs.hpp"
#include "treemd/ui/Widgets.hpp"
#include "treemd/core/utils/Utils.hpp"

namespace treemd::ui::dialogs
{
    using namespace treemd::core::utils;
    namespace
    {
        constexpr int MOST_LINES = 3; ///< in the box of a day

        std::string sign(const CalendarEntry& entry)
        {
            switch (entry.kind)
            {
            case CalendarEntry::Kind::DailyNote: return "✎ ";
            case CalendarEntry::Kind::Reminder: return entry.time + " ";
            default: return entry.done ? "✓ " : entry.again ? "↻ " : "• ";
            }
        }
        std::string styleOf(const CalendarEntry& entry) { return entry.overdue ? "overdue" : entry.done || entry.again ? "dim" : entry.kind == CalendarEntry::Kind::Reminder ? "calendar-reminder" : "calendar-entry"; }

        /// The box of a day: its number and the first things that it has.
        class DayBox : public QFrame
        {
        public:
            /// @p choose is for a click, @p open for a double click.
            DayBox(std::function<void()> choose, std::function<void()> open) : choose_(std::move(choose)), open_(std::move(open))
            {
                setAttribute(Qt::WA_Hover);
                setCursor(Qt::PointingHandCursor);
                setMinimumSize(px(60), px(72));
                auto* all = new QVBoxLayout(this);
                all->setContentsMargins(px(5) + 1, px(2) + 1, px(5) + 1, px(2) + 1);
                all->setSpacing(0);
                all->addWidget(number_, 0, Qt::AlignLeft);
                for (auto*& line : lines_)
                    all->addWidget(line = cutLabel(""));
                all->addStretch(1);
            }
            [[nodiscard]] QSize sizeHint() const override { return {px(108), px(72)}; }

            void show(const std::string& number, const std::string& style, bool isChosen, const std::vector<CalendarEntry>& entries)
            {
                number_->setText(qs(number));
                setClass(number_, style);
                setClass(this, isChosen ? "calendar-day calendar-chosen" : "calendar-day");
                const int count = static_cast<int>(entries.size()), shown = count > MOST_LINES ? MOST_LINES - 1 : count;
                for (int i = 0; i < MOST_LINES; ++i)
                {
                    auto* const line = lines_[static_cast<std::size_t>(i)];
                    line->setVisible(i < count);
                    if (i < shown)
                    {
                        const auto& entry = entries[static_cast<std::size_t>(i)];
                        line->setText(qs(sign(entry) + (entry.kind == CalendarEntry::Kind::DailyNote ? "Note" : entry.text)));
                        setClass(line, styleOf(entry) + " small");
                    }
                    else if (i < count)
                    {
                        line->setText(qs("… " + std::to_string(count - shown) + " more"));
                        setClass(line, "dim small");
                    }
                }
            }

        protected:
            void mousePressEvent(QMouseEvent*) override { isPressed_ = true; }
            void mouseReleaseEvent(QMouseEvent* event) override
            {
                if (std::exchange(isPressed_, false) && rect().contains(event->position().toPoint()))
                    choose_();
            }
            void mouseDoubleClickEvent(QMouseEvent*) override { open_(); }

        private:
            std::function<void()> choose_, open_;
            QLabel* number_ = label("");
            std::array<QLabel*, MOST_LINES> lines_{};
            bool isPressed_ = false;
        };

        /// The sheet of a month and what the chosen day has.
        class Sheet : public QWidget
        {
        public:
            Sheet(Host& host, std::function<void(CalendarChoice)> finish) : host_(host), finish_(std::move(finish)), day_(today())
            {
                setFocusPolicy(Qt::StrongFocus);
                const auto go = [this](const std::string& text, const std::string& tip, std::function<std::string()> to) { return toolButton(text, tip, [this, to = std::move(to)] { choose(to()); }); };
                month_ = styledLabel("", "calendar-month");
                auto* all = new QVBoxLayout(this);
                all->setContentsMargins(0, 0, 0, 0);
                all->setSpacing(8);
                all->addWidget(row(4, {go("◀", "The month before (Page Up)", [this] { return addMonths(day_, -1); }), go("▶", "The next month (Page Down)", [this] { return addMonths(day_, 1); }),
                                       go("Today", "Home", [] { return today(); }), month_, spring()}));

                static constexpr const char* WEEKDAYS[] = {"Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"};
                auto* sheet = new QFrame;
                setClass(sheet, "calendar");
                auto* grid = new QGridLayout(sheet);
                grid->setContentsMargins(0, 0, 0, 0);
                grid->setSpacing(3);
                for (int i = 0; i < 7; ++i)
                {
                    grid->addWidget(styledLabel(WEEKDAYS[i], "dim"), 0, i);
                    grid->setColumnStretch(i, 1);
                }
                for (int i = 0; i < 42; ++i)
                {
                    const auto day = [this, i] { return addDays(firstOfSheet(day_), i); };
                    auto*& box = boxes_[static_cast<std::size_t>(i)];
                    box = new DayBox([this, day] { choose(day()); }, [this, day] { finish_({std::nullopt, day()}); });
                    grid->addWidget(box, 1 + i / 7, i % 7);
                    grid->setRowStretch(1 + i / 7, 1);
                }
                all->addWidget(sheet, 1);

                auto* entries = new QWidget;
                entries->setMinimumHeight(px(96));
                list_ = new QVBoxLayout(entries);
                list_->setContentsMargins(0, 0, 0, 0);
                list_->setSpacing(3);
                all->addWidget(entries);
                show();
            }

        protected:
            void keyPressEvent(QKeyEvent* event) override
            {
                if (!moveBy(*event))
                    QWidget::keyPressEvent(event);
            }

        private:
            /// Goes to another day; false if the key does not mean that.
            bool moveBy(const QKeyEvent& event)
            {
                const auto to = [&]() -> std::string {
                    switch (event.key())
                    {
                    case Qt::Key_Left: return addDays(day_, -1);
                    case Qt::Key_Right: return addDays(day_, 1);
                    case Qt::Key_Up: return addDays(day_, -7);
                    case Qt::Key_Down: return addDays(day_, 7);
                    case Qt::Key_PageUp: return addMonths(day_, -1);
                    case Qt::Key_PageDown: return addMonths(day_, 1);
                    case Qt::Key_Home: return today();
                    default: return {};
                    }
                }();
                if ((event.key() == Qt::Key_Return || event.key() == Qt::Key_Enter) && hasFocus())
                    finish_({std::nullopt, day_});
                else if (to.empty())
                    return false;
                else
                    choose(to);
                return true;
            }

            void choose(const std::string& day)
            {
                if (day < "1970-01-01" || day > "2999-12-31")
                    return;
                day_ = day;
                show();
                setFocus();
            }

            void show()
            {
                static constexpr const char* MONTHS[] = {"January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December"};
                const std::string first = firstOfSheet(day_), now = today(), month = day_.substr(0, 7);
                const auto days = calendar(host_.vault().store(), first, addDays(first, 41), now);
                month_->setText(qs(std::string(MONTHS[std::stoi(day_.substr(5, 2)) - 1]) + " " + day_.substr(0, 4)));
                for (int i = 0; i < 42; ++i)
                {
                    const std::string day = addDays(first, i);
                    const auto found = days.find(day);
                    boxes_[static_cast<std::size_t>(i)]->show(std::to_string(std::stoi(day.substr(8))), day == now ? "calendar-today" : startsWith(day, month) ? "calendar-number" : "dim", day == day_,
                                                              found == days.end() ? std::vector<CalendarEntry>() : found->second);
                }
                const auto found = days.find(day_);
                showDay(found == days.end() ? std::vector<CalendarEntry>() : found->second);
            }

            void showDay(const std::vector<CalendarEntry>& entries)
            {
                clear(list_);
                const bool hasNote = std::ranges::any_of(entries, [](const auto& entry) { return entry.kind == CalendarEntry::Kind::DailyNote; });
                list_->addWidget(row(6, {styledLabel(Moment::ofDay(day_).weekday + ", " + day_, "side-heading"), spring(),
                                         toolButton(hasNote ? "Open the note" : "Make the note", "The note of this day (Enter, or a double click)", [this] { finish_({std::nullopt, day_}); }),
                                         toolButton("+ Task", "A task with this day as its deadline", [this] {
                                             Task task;
                                             task.deadline = day_;
                                             editAndSave(task);
                                         })}));
                for (const auto& entry : entries)
                {
                    if (entry.kind == CalendarEntry::Kind::DailyNote)
                        continue;
                    auto* link = linkButton(sign(entry) + entry.text, [this, entry] {
                        if (entry.kind != CalendarEntry::Kind::Task)
                            finish_({entry.noteId, {}});
                        else if (const auto task = Tasks(host_.vault().store()).task(entry.id))
                            editAndSave(*task);
                    });
                    filterKeys(link, [this](QKeyEvent& event) { return moveBy(event); });
                    const std::string note = entry.noteId != 0 ? host_.vault().store().pathText(entry.noteId) : "";
                    const std::string kind = entry.kind == CalendarEntry::Kind::Reminder ? "reminder" : entry.done ? "done" : entry.overdue ? "overdue" : entry.again ? "comes again" : "deadline";
                    list_->addWidget(row(6, {link, cutLabel(kind + (note.empty() ? "" : "  ·  " + note), "dim small"), spring()}));
                }
                list_->addStretch(1);
            }

            void editAndSave(Task task)
            {
                Store& store = host_.vault().store();
                if (task.id == 0)
                {
                    const auto trees = store.trees();
                    if (trees.empty())
                        return;
                    task.treeId = trees.front().id;
                }
                if (const auto changed = editTask(host_, task))
                    try
                    {
                        (void)Tasks(store).save(*changed);
                        host_.tasksChanged();
                    }
                    catch (const std::exception& error)
                    {
                        showError(host_, "The task could not be stored.", error.what());
                    }
                choose(day_);
            }

            Host& host_;
            std::function<void(CalendarChoice)> finish_;
            std::string day_;
            QLabel* month_;
            std::array<DayBox*, 42> boxes_{};
            QVBoxLayout* list_;
        };
    }

    std::optional<CalendarChoice> showCalendar(Host& host)
    {
        Box dialog(owner(host), "Calendar", "");
        dialog.addClose();
        std::optional<CalendarChoice> chosen;
        auto* sheet = new Sheet(host, [&](const CalendarChoice& choice) {
            chosen = choice;
            dialog.finish(nullptr);
        });
        dialog.setContent(sheet);
        dialog.setFirst(sheet);
        (void)dialog.wait();
        return chosen;
    }

    std::optional<std::string> capture(Host& host)
    {
        Box dialog(owner(host), "Quick note", "");
        dialog.addCancel();
        auto* keep = dialog.addButton("Keep", Box::Place::Accept);
        auto* text = captureField();
        dialog.setContent(column(6, {styledLabel("It becomes a note below \"Inbox\". The first line is its title.", "dim"), text}));
        filterKeys(text, [&dialog, keep](QKeyEvent& event) {
            const bool isDone = (event.key() == Qt::Key_Return || event.key() == Qt::Key_Enter) && event.modifiers() & Qt::ControlModifier;
            if (isDone)
                dialog.finish(keep);
            return isDone;
        });
        dialog.setFirst(text);
        if (dialog.wait() != keep || trim(textOf(*text)).empty())
            return std::nullopt;
        return textOf(*text);
    }

    QPlainTextEdit* captureField()
    {
        auto* text = new TextArea("What is on your mind? Ctrl+Enter keeps it.");
        text->setMinimumSize(px(460), px(150));
        return text;
    }
}
