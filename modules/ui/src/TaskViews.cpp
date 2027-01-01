#include "treemd/ui/TaskViews.hpp"

#include <algorithm>
#include <array>

#include <QCheckBox>
#include <QContextMenuEvent>
#include <QCursor>
#include <QHBoxLayout>
#include <QMenu>
#include <QPainter>

#include "treemd/core/Tasks.hpp"
#include "treemd/ui/Dialogs.hpp"

namespace treemd::ui
{

    using treemd::core::Reminder;
    
    namespace
    {
        using treemd::core::Tasks;
        using treemd::core::Task;

        constexpr std::int64_t MINUTE = 60'000, DAY = 86'400'000;

        std::string daysText(int days) { return std::to_string(days) + (days == 1 ? " day" : " days"); }

        /// Runs a change of the tasks and tells everyone, or says why it was not possible.
        void change(Host& host, const std::function<void(Tasks&)>& action)
        {
            try
            {
                Tasks tasks(host.vault().store());
                action(tasks);
            }
            catch (const std::exception& error)
            {
                host.showStatus(error.what());
            }
            host.tasksChanged();
        }

        /// A line that can be broken and is a button: the title of a task. Its text is as wide as its letters, the rest of the line
        /// does nothing.
        class TitleButton : public QAbstractButton
        {
        public:
            TitleButton(const std::string& title, const std::string& tip, const std::string& names, std::function<void()> action)
            {
                setText(plain(title));
                setTip(this, tip);
                setClass(this, names);
                setFocusPolicy(Qt::NoFocus);
                setCursor(Qt::ArrowCursor);
                QSizePolicy policy(QSizePolicy::Preferred, QSizePolicy::Preferred);
                policy.setHeightForWidth(true);
                setSizePolicy(policy);
                setAttribute(Qt::WA_Hover);
                QObject::connect(this, &QAbstractButton::clicked, this, [action = std::move(action)] { action(); });
            }
            [[nodiscard]] QSize sizeHint() const override { return fontMetrics().size(0, shownText()); }
            [[nodiscard]] QSize minimumSizeHint() const override { return {px(30), fontMetrics().height()}; }
            [[nodiscard]] bool hasHeightForWidth() const override { return true; }
            [[nodiscard]] int heightForWidth(int width) const override { return boxFor(width).height(); }

        protected:
            [[nodiscard]] bool hitButton(const QPoint& place) const override { return boxFor(width()).contains(place); }
            void paintEvent(QPaintEvent*) override
            {
                QPainter painter(this);
                QFont letters = font();
                letters.setUnderline(underMouse() && boxFor(width()).contains(mapFromGlobal(QCursor::pos())));
                painter.setFont(letters);
                painter.setPen(hasClass(this, "task-done") ? theme().dim : theme().text);
                painter.drawText(rect(), Qt::AlignLeft | Qt::AlignTop | Qt::TextWrapAnywhere | Qt::TextWordWrap, shownText());
            }

        private:
            [[nodiscard]] QString shownText() const { return text().replace("&&", "&"); }
            [[nodiscard]] QRect boxFor(int width) const { return fontMetrics().boundingRect(QRect(0, 0, width, QWIDGETSIZE_MAX), Qt::AlignLeft | Qt::AlignTop | Qt::TextWrapAnywhere | Qt::TextWordWrap, shownText()); }
        };

        /// The line of a task, with its menu.
        class TaskLine : public QFrame
        {
        public:
            explicit TaskLine(std::function<void(QMenu&)> fill) : fill_(std::move(fill)) {}

        protected:
            void contextMenuEvent(QContextMenuEvent* event) override
            {
                auto* menu = new QMenu(this);
                menu->setAttribute(Qt::WA_DeleteOnClose);
                fill_(*menu);
                menu->popup(event->globalPos());
                event->accept();
            }

        private:
            std::function<void(QMenu&)> fill_;
        };

        /// Puts the text of a line beside what is at its edge; the text gets the room that is left.
        void fillLine(QFrame* line, int spacing, QWidget* before, QWidget* text, QWidget* behind)
        {
            auto* layout = new QHBoxLayout(line);
            layout->setContentsMargins(0, 0, 0, 0);
            layout->setSpacing(spacing);
            if (before != nullptr)
                layout->addWidget(before, 0, Qt::AlignTop);
            layout->addWidget(text, 1);
            if (behind != nullptr)
                layout->addWidget(behind, 0, Qt::AlignVCenter);
        }

        /// The button that leads to a note, in a line of small texts.
        QPushButton* noteLink(Host& host, const std::string& title, Id note, const std::string& names)
        {
            auto* link = toolButton(title, "Open the note", [&host, note] { host.openNote(note, false); });
            setClass(link, names);
            return link;
        }
    }

    std::string deadlineText(const std::string& deadline, const std::string& day)
    {
        const int days = core::daysBetween(day, deadline);
        if (days < 0)
            return daysText(-days) + " overdue (" + deadline + ")";
        return days == 0 ? "today" : days == 1 ? "tomorrow" : "in " + daysText(days) + " (" + deadline + ")";
    }

    QWidget* taskRow(Host& host, const Task& task, const std::string& day, bool withNote)
    {
        auto* box = new QCheckBox;
        box->setChecked(task.done());
        box->setFocusPolicy(Qt::NoFocus);
        setTip(box, task.repeats() ? "Done; it comes again " + task.repetition() : "Done");
        QObject::connect(box, &QCheckBox::clicked, box, [&host, id = task.id, done = task.done(), title = task.title] {
            change(host, [&](Tasks& tasks) {
                if (done)
                    tasks.reopen(id);
                else if (const std::string next = tasks.complete(id, core::today()); !next.empty())
                    host.showStatus("'" + title + "' comes again on " + next + ".");
                else
                    host.showStatus("'" + title + "' is done.");
            });
        });

        auto* title = new TitleButton(task.title, task.description, task.done() ? "task-title task-done" : "task-title", [&host, id = task.id] { host.command(Host::Command::EditTask, id); });

        auto* facts = new QWidget;
        auto* flow = new FlowLayout(facts, 8, 0);
        const auto fact = [&](const std::string& text, const std::string& names) { flow->addWidget(cutLabel(text, names)); };
        if (task.asap && !task.done())
            fact("ASAP", "asap");
        if (task.done())
            fact("done " + core::utils::formatTime(task.doneAt), "dim small");
        else if (!task.deadline.empty())
            fact(deadlineText(task.deadline, day), task.overdue(day) ? "overdue small" : task.deadline == day ? "due-today small" : "dim small");
        if (task.repeats())
            fact("⟳ " + (task.repeatDays > 0 ? daysText(task.repeatDays) : task.repetition()), "dim small");
        if (!task.group.empty())
            fact("# " + task.group, "dim small");
        if (withNote && !task.noteTitle.empty())
            flow->addWidget(noteLink(host, task.noteTitle, *task.noteId, "link-button small"));
        else if (withNote)
            fact(task.treeName, "dim small");

        auto* text = column(0, {title});
        if (flow->count() > 0)
            text->layout()->addWidget(facts);
        else
            delete facts;
        auto* line = new TaskLine([&host, id = task.id, note = task.noteTitle.empty() ? std::optional<Id>() : task.noteId](QMenu& menu) {
            menu.addAction("Edit…", &menu, [&host, id] { host.command(Host::Command::EditTask, id); });
            if (note)
                menu.addAction("Open the note", &menu, [&host, note] { host.openNote(*note, false); });
            menu.addAction("Delete", &menu, [&host, id] { host.command(Host::Command::DeleteTask, id); });
        });
        setClass(line, "task-row");
        fillLine(line, 5, box, text, nullptr);
        line->layout()->setContentsMargins(0, px(3), 0, px(3));
        return line;
    }

    QWidget* reminderRow(Host& host, const Reminder& reminder, bool withNote)
    {
        const bool due = reminder.dueAt <= core::utils::nowMillis();
        const std::string said = (withNote ? "" : "Reminder ") + core::utils::formatTime(reminder.dueAt) + (reminder.text.empty() ? "" : ": " + reminder.text);
        auto* when = cutLabel(said, due ? "due-today small" : withNote ? "dim small" : "small");
        when->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        setTip(when, said); // it may be too long for the panel
        QWidget* note = nullptr;
        if (withNote)
            note = new TitleButton(reminder.noteTitle, "Open the note", "task-title", [&host, id = reminder.noteId] { host.openNote(id, false); });
        auto* remove = toolButton("✕", "Delete the reminder", [&host, id = reminder.id] { change(host, [&](Tasks& tasks) { tasks.removeReminder(id); }); });
        setClass(remove, "chip-remove");
        auto* line = new QFrame;
        fillLine(line, 4, nullptr, column(0, {note, when}), remove);
        if (withNote)
        {
            setClass(line, "task-row");
            line->layout()->setContentsMargins(0, px(3), 0, px(3));
        }
        return line;
    }

    // --- TasksPanel ---------------------------------------------------------------------------------------------------

    TasksPanel::TasksPanel(Host& host, std::function<Id()> treeShown) : host_(host), treeShown_(std::move(treeShown))
    {
        setClass(this, "side-bar tasks-panel");
        const auto toggle = [this](const std::string& text, const std::string& tip) {
            auto* made = toolButton(text, tip, [this] { refresh(); });
            made->setCheckable(true);
            return made;
        };
        thisTree_ = toggle("This tree", "Only the tasks of the tree that is shown");
        withDone_ = toggle("Done", "Also the tasks that are done");
        group_ = new MenuButton("Group");
        setClass(group_, "tool-button");
        group_->setFocusPolicy(Qt::NoFocus);
        group_->setMenu(new QMenu(group_));
        auto* bar = new QWidget;
        auto* flow = new FlowLayout(bar, 2);
        for (QWidget* part : {static_cast<QWidget*>(toolButton("+ Task", "New task (Ctrl+F9)", [&host] { host.command(Host::Command::NewTask); })), static_cast<QWidget*>(thisTree_), static_cast<QWidget*>(withDone_), static_cast<QWidget*>(group_)})
            flow->addWidget(part);
        auto* content = new QFrame;
        auto* room = new QVBoxLayout(content);
        room->setContentsMargins(8, 4, 8, 8);
        room->setSpacing(0);
        list_ = new QVBoxLayout;
        list_->setSpacing(0);
        room->addLayout(list_);
        room->addStretch(1);
        auto* all = new QVBoxLayout(this);
        all->setContentsMargins(0, 0, 0, 0);
        all->setSpacing(0);
        all->addWidget(bar);
        all->addWidget(new ScrollColumn(content, "side-bar"), 1);
    }

    void TasksPanel::showAll()
    {
        thisTree_->setChecked(false);
        shownGroup_.clear();
        refresh();
    }

    void TasksPanel::refresh()
    {
        Tasks tasks(host_.vault().store());
        const std::string day = core::today(), soon = core::addDays(day, 7);

        const auto groups = tasks.groups();
        if (std::ranges::find(groups, shownGroup_) == groups.end())
            shownGroup_.clear();
        group_->setText(plain(shownGroup_.empty() ? "All groups" : shownGroup_));
        group_->setVisible(!groups.empty());
        group_->menu()->clear();
        const auto choice = [this](const std::string& text, const std::string& group) {
            group_->menu()->addAction(plain(text), this, [this, group] {
                shownGroup_ = group;
                later(this, [this] { refresh(); });
            });
        };
        choice("All groups", {});
        for (const auto& group : groups)
            choice(group, group);

        constexpr std::array<const char*, 7> PARTS{"Overdue", "As soon as possible", "Today", "Within a week", "Later", "Without a deadline", "Done"};
        std::array<std::vector<QWidget*>, 7> parts;
        for (const auto& task : tasks.all(withDone_->isChecked()))
        {
            if ((thisTree_->isChecked() && task.treeId != treeShown_()) || (!shownGroup_.empty() && task.group != shownGroup_))
                continue;
            const std::size_t part = task.done() ? 6 : task.overdue(day) ? 0 : task.asap ? 1 : task.deadline.empty() ? 5 : task.deadline == day ? 2 : task.deadline <= soon ? 3 : 4;
            parts[part].push_back(taskRow(host_, task, day, true));
        }
        std::vector<QWidget*> reminders;
        if (shownGroup_.empty()) // a reminder has no group
            for (const auto& reminder : tasks.reminders())
                if (!thisTree_->isChecked() || reminder.treeId == treeShown_())
                    reminders.push_back(reminderRow(host_, reminder, true));

        clear(list_);
        const auto show = [this](const std::string& name, const std::vector<QWidget*>& rows, const std::string& names) {
            if (rows.empty())
                return;
            list_->addWidget(styledLabel(name + " (" + std::to_string(rows.size()) + ")", names));
            for (QWidget* each : rows)
                list_->addWidget(each);
        };
        for (std::size_t i = 0; i < parts.size(); ++i)
        {
            if (i == 6) // before what is done
                show("Reminders", reminders, "side-heading");
            show(PARTS[i], parts[i], i == 0 ? "side-heading overdue" : "side-heading");
        }
        if (list_->isEmpty())
            list_->addWidget(wrappedLabel("No tasks and no reminders. '+ Task' makes a task, Ctrl+Shift+Y a reminder of the note you read.", "dim"));
    }

    // --- ReminderBar --------------------------------------------------------------------------------------------------

    ReminderBar::ReminderBar(Host& host) : host_(host)
    {
        setClass(this, "reminder-bar");
        auto* rows = new QVBoxLayout(this);
        rows->setContentsMargins(px(10), px(5), px(10), px(6));
        rows->setSpacing(1);
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        hide();
    }

    void ReminderBar::show(const std::vector<Reminder>& due)
    {
        const auto same = [](const Reminder& a, const Reminder& b) { return a.id == b.id && a.noteTitle == b.noteTitle; };
        if (std::ranges::equal(due, shown_, same))
            return; // a menu of a row may be open
        shown_ = due;
        constexpr std::size_t MOST = 3;
        clear(layout());
        for (std::size_t i = 0; i < std::min(MOST, due.size()); ++i)
            layout()->addWidget(row(due[i]));
        if (due.size() > MOST)
            layout()->addWidget(styledLabel("and " + std::to_string(due.size() - MOST) + " more, which come when these are settled", "dim small"));
        setVisible(!due.empty());
    }

    QWidget* ReminderBar::row(const Reminder& reminder)
    {
        auto* why = label(reminder.text);
        why->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);

        auto* later = new MenuButton("Later");
        later->setFocusPolicy(Qt::NoFocus);
        auto* menu = new QMenu(later);
        later->setMenu(menu);
        const auto putOff = [this, id = reminder.id](std::int64_t time) {
            change(host_, [&](Tasks& tasks) { tasks.snooze(id, core::utils::nowMillis() + time); });
            host_.showStatus("The reminder comes back at " + core::utils::formatTime(core::utils::nowMillis() + time) + ".");
        };
        const auto until = [&](const char* text, std::int64_t time) { menu->addAction(text, this, [putOff, time] { putOff(time); }); };
        until("In 10 minutes", 10 * MINUTE);
        until("In an hour", 60 * MINUTE);
        until("In 3 hours", 180 * MINUTE);
        menu->addSeparator();
        until("Tomorrow", DAY);
        until("In 3 days", 3 * DAY);
        until("In a week", 7 * DAY);
        until("In 30 days", 30 * DAY);
        menu->addAction("In … days", this, [this, putOff] {
            host_.later([this, putOff] {
                if (const auto days = dialogs::askDays(host_, "After how many days shall it come back?", 14))
                    putOff(*days * DAY);
            });
        });
        menu->addSeparator();
        menu->addAction("Make a task of it", this, [this, reminder] {
            host_.later([this, reminder] {
                Task task;
                task.noteId = reminder.noteId;
                task.title = reminder.text.empty() ? reminder.noteTitle : reminder.text;
                if (const auto made = dialogs::editTask(host_, task))
                    change(host_, [&](Tasks& tasks) {
                        tasks.save(*made);
                        tasks.removeReminder(reminder.id);
                    });
            });
        });
        auto* done = button("Done", [this, id = reminder.id] { change(host_, [&](Tasks& tasks) { tasks.removeReminder(id); }); });
        done->setFocusPolicy(Qt::NoFocus);
        setTip(done, "The reminder has done its work and is deleted");
        auto* line = ui::row(8, {label("Reminder:"), noteLink(host_, reminder.noteTitle, reminder.noteId, "link-button"), why, later, done});
        static_cast<QBoxLayout*>(line->layout())->setStretchFactor(why, 1);
        return line;
    }
}
