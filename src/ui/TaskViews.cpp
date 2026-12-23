#include "ui/TaskViews.hpp"

#include <algorithm>
#include <map>

#include "ui/Dialogs.hpp"

namespace treemd::ui
{
    namespace
    {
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

        std::shared_ptr<MenuItem> menuItem(const std::string& text, std::function<void()> action)
        {
            auto item = std::make_shared<MenuItem>(text);
            item->setMnemonicParsing(false);
            item->setOnAction([action = std::move(action)] { action(); });
            return item;
        }
    }

    std::string deadlineText(const std::string& deadline, const std::string& day)
    {
        const int days = daysBetween(day, deadline);
        if (days < 0)
            return daysText(-days) + " overdue (" + deadline + ")";
        return days == 0 ? "today" : days == 1 ? "tomorrow" : "in " + daysText(days) + " (" + deadline + ")";
    }

    NodePtr taskRow(Host& host, const Task& task, const std::string& day, bool withNote)
    {
        auto box = std::make_shared<CheckBox>();
        box->setSelected(task.done());
        box->setFocusTraversable(false);
        box->setTooltip(std::make_shared<Tooltip>(task.repeatDays > 0 ? "Done; it comes again after " + daysText(task.repeatDays) : "Done"));
        box->setOnAction([&host, id = task.id, done = task.done(), title = task.title] {
            change(host, [&](Tasks& tasks) {
                if (done)
                    tasks.reopen(id);
                else if (const std::string next = tasks.complete(id, today()); !next.empty())
                    host.showStatus("'" + title + "' comes again on " + next + ".");
                else
                    host.showStatus("'" + title + "' is done.");
            });
        });

        auto title = toolButton(task.title, task.description, [&host, id = task.id] { host.command(Host::Command::EditTask, id); });
        title->getStyleClass().setAll(std::vector<std::string>{"task-title"});
        title->setWrapText(true);
        if (task.done())
            title->getStyleClass().add("task-done");

        auto facts = std::make_shared<FlowPane>(8.0, 0.0);
        const auto fact = [&](const std::string& text, const std::string& styles) { facts->getChildren().add(styledLabel(text, styles)); };
        if (task.asap && !task.done())
            fact("ASAP", "asap");
        if (task.done())
            fact("done " + formatTime(task.doneAt), "dim small");
        else if (!task.deadline.empty())
            fact(deadlineText(task.deadline, day), task.overdue(day) ? "overdue small" : task.deadline == day ? "due-today small" : "dim small");
        if (task.repeatDays > 0)
            fact("⟳ " + daysText(task.repeatDays), "dim small");
        if (!task.group.empty())
            fact("# " + task.group, "dim small");
        if (withNote && !task.noteTitle.empty())
        {
            auto note = toolButton(task.noteTitle, "Open the note", [&host, id = *task.noteId] { host.openNote(id, false); });
            note->getStyleClass().setAll(std::vector<std::string>{"link-button", "small"});
            facts->getChildren().add(note);
        }
        else if (withNote)
            fact(task.treeName, "dim small");

        auto text = std::make_shared<VBox>(title);
        if (!facts->getChildren().isEmpty())
            text->getChildren().add(facts);
        HBox::setHgrow(text, Priority::ALWAYS);
        text->setMinWidth(0);
        auto row = std::make_shared<HBox>(5.0, box, text);
        row->getStyleClass().add("task-row");
        auto menu = std::make_shared<ContextMenu>();
        menu->getItems().add(menuItem("Edit…", [&host, id = task.id] { host.command(Host::Command::EditTask, id); }));
        if (!task.noteTitle.empty())
            menu->getItems().add(menuItem("Open the note", [&host, id = *task.noteId] { host.openNote(id, false); }));
        menu->getItems().add(menuItem("Delete", [&host, id = task.id] { host.command(Host::Command::DeleteTask, id); }));
        row->setOnContextMenuRequested([menu, row = row.get()](scene::input::ContextMenuEvent& event) {
            menu->show(*row, event.getScreenX(), event.getScreenY());
            event.consume();
        });
        return row;
    }

    NodePtr reminderRow(Host& host, const Reminder& reminder, bool withNote)
    {
        const bool due = reminder.dueAt <= nowMillis();
        auto when = styledLabel((withNote ? "" : "Reminder ") + formatTime(reminder.dueAt) + (reminder.text.empty() ? "" : ": " + reminder.text), due ? "due-today small" : withNote ? "dim small" : "small");
        when->setMinWidth(0);
        when->setTooltip(std::make_shared<Tooltip>(when->getText())); // it may be too long for the panel
        auto text = std::make_shared<VBox>();
        text->setMinWidth(0);
        if (withNote)
        {
            auto note = toolButton(reminder.noteTitle, "Open the note", [&host, id = reminder.noteId] { host.openNote(id, false); });
            note->getStyleClass().setAll(std::vector<std::string>{"task-title"});
            note->setWrapText(true);
            text->getChildren().add(note);
        }
        text->getChildren().add(when);
        HBox::setHgrow(text, Priority::ALWAYS);
        auto remove = std::make_shared<Button>("✕");
        remove->getStyleClass().add("chip-remove");
        remove->setFocusTraversable(false);
        remove->setMinWidth(Region::USE_PREF_SIZE);
        remove->setTooltip(std::make_shared<Tooltip>("Delete the reminder"));
        remove->setOnAction([&host, id = reminder.id] { change(host, [&](Tasks& tasks) { tasks.removeReminder(id); }); });
        auto row = std::make_shared<HBox>(4.0, text, remove);
        row->setAlignment(Pos::CENTER_LEFT);
        if (withNote)
            row->getStyleClass().add("task-row");
        return row;
    }

    TasksPanel::TasksPanel(Host& host, std::function<Id()> treeShown) : host_(host), treeShown_(std::move(treeShown))
    {
        getStyleClass().add("tasks-panel");
        const auto toggle = [this](const std::string& text, const std::string& tip) {
            auto button = std::make_shared<ToggleButton>(text);
            button->getStyleClass().add("tool-button");
            button->setFocusTraversable(false);
            button->setTooltip(std::make_shared<Tooltip>(tip));
            button->setOnAction([this] { refresh(); });
            return button;
        };
        thisTree_ = toggle("This tree", "Only the tasks of the tree that is shown");
        withDone_ = toggle("Done", "Also the tasks that are done");
        group_ = std::make_shared<MenuButton>("Group");
        group_->getStyleClass().add("tool-button");
        group_->setMnemonicParsing(false);
        group_->setFocusTraversable(false);
        auto bar = std::make_shared<FlowPane>(2.0, 2.0);
        bar->getChildren().addAll(std::vector<NodePtr>{toolButton("+ Task", "New task (Ctrl+F9)", [&host] { host.command(Host::Command::NewTask); }), thisTree_, withDone_, group_});
        bar->getStyleClass().add("tree-bar");
        auto scroll = std::make_shared<ScrollPane>(list_);
        scroll->setFitToWidth(true);
        scroll->setHbarPolicy(ScrollPane::ScrollBarPolicy::NEVER);
        scroll->getStyleClass().add("contents-scroll");
        list_->setPadding(Insets(4, 8, 8, 8));
        VBox::setVgrow(scroll, Priority::ALWAYS);
        getChildren().addAll(std::vector<NodePtr>{bar, scroll});
    }

    void TasksPanel::showAll()
    {
        thisTree_->setSelected(false);
        shownGroup_.clear();
        refresh();
    }

    void TasksPanel::refresh()
    {
        Tasks tasks(host_.vault().store());
        const std::string day = today(), soon = addDays(day, 7);

        const auto groups = tasks.groups();
        if (std::ranges::find(groups, shownGroup_) == groups.end())
            shownGroup_.clear();
        group_->setText(shownGroup_.empty() ? "All groups" : shownGroup_);
        group_->setVisible(!groups.empty());
        group_->setManaged(!groups.empty());
        std::vector<std::shared_ptr<MenuItem>> choices;
        const auto choice = [this](const std::string& text, const std::string& group) {
            return menuItem(text, [this, group] {
                shownGroup_ = group;
                application::Platform::runLater([this, alive = weak_from_this()] {
                    if (!alive.expired())
                        refresh();
                });
            });
        };
        choices.push_back(choice("All groups", {}));
        for (const auto& group : groups)
            choices.push_back(choice(group, group));
        group_->getItems().setAll(choices);

        constexpr std::array<const char*, 7> PARTS{"Overdue", "As soon as possible", "Today", "Within a week", "Later", "Without a deadline", "Done"};
        std::array<std::vector<NodePtr>, 7> parts;
        for (const auto& task : tasks.all(withDone_->isSelected()))
        {
            if ((thisTree_->isSelected() && task.treeId != treeShown_()) || (!shownGroup_.empty() && task.group != shownGroup_))
                continue;
            const std::size_t part = task.done() ? 6 : task.overdue(day) ? 0 : task.asap ? 1 : task.deadline.empty() ? 5 : task.deadline == day ? 2 : task.deadline <= soon ? 3 : 4;
            parts[part].push_back(taskRow(host_, task, day, true));
        }
        std::vector<NodePtr> reminders;
        if (shownGroup_.empty()) // a reminder has no group
            for (const auto& reminder : tasks.reminders())
                if (!thisTree_->isSelected() || reminder.treeId == treeShown_())
                    reminders.push_back(reminderRow(host_, reminder, true));
        std::vector<NodePtr> rows;
        for (std::size_t i = 0; i < parts.size(); ++i)
        {
            if (i == 6 && !reminders.empty()) // before what is done
            {
                rows.push_back(styledLabel("Reminders (" + std::to_string(reminders.size()) + ")", "side-heading"));
                rows.insert(rows.end(), reminders.begin(), reminders.end());
            }
            if (!parts[i].empty())
            {
                rows.push_back(styledLabel(std::string(PARTS[i]) + " (" + std::to_string(parts[i].size()) + ")", i == 0 ? "side-heading overdue" : "side-heading"));
                rows.insert(rows.end(), parts[i].begin(), parts[i].end());
            }
        }
        if (rows.empty())
        {
            auto empty = styledLabel("No tasks and no reminders. '+ Task' makes a task, Ctrl+Shift+Y a reminder of the note you read.", "dim");
            empty->setWrapText(true);
            rows.push_back(empty);
        }
        list_->getChildren().setAll(rows);
    }

    ReminderBar::ReminderBar(Host& host) : VBox(1.0), host_(host)
    {
        getStyleClass().add("reminder-bar");
        setVisible(false);
        setManaged(false);
    }

    void ReminderBar::show(const std::vector<Reminder>& due)
    {
        const auto same = [](const Reminder& a, const Reminder& b) { return a.id == b.id && a.noteTitle == b.noteTitle; };
        if (std::ranges::equal(due, shown_, same))
            return; // a menu of a row may be open
        shown_ = due;
        constexpr std::size_t MOST = 3;
        std::vector<NodePtr> rows;
        for (std::size_t i = 0; i < std::min(MOST, due.size()); ++i)
            rows.push_back(row(due[i]));
        if (due.size() > MOST)
            rows.push_back(styledLabel("and " + std::to_string(due.size() - MOST) + " more, which come when these are settled", "dim small"));
        getChildren().setAll(rows);
        setVisible(!due.empty());
        setManaged(!due.empty());
    }

    NodePtr ReminderBar::row(const Reminder& reminder)
    {
        auto note = toolButton(reminder.noteTitle, "Open the note", [this, id = reminder.noteId] { host_.openNote(id, false); });
        note->getStyleClass().setAll(std::vector<std::string>{"link-button"});
        auto why = std::make_shared<Label>(reminder.text);
        why->setMinWidth(0);

        const auto until = [this, id = reminder.id](std::int64_t time) {
            return [this, id, time] {
                change(host_, [&](Tasks& tasks) { tasks.snooze(id, nowMillis() + time); });
                host_.showStatus("The reminder comes back at " + formatTime(nowMillis() + time) + ".");
            };
        };
        auto later = std::make_shared<MenuButton>("Later");
        later->setFocusTraversable(false);
        later->getItems().addAll(std::vector<std::shared_ptr<MenuItem>>{
            menuItem("In 10 minutes", until(10 * MINUTE)), menuItem("In an hour", until(60 * MINUTE)), menuItem("In 3 hours", until(180 * MINUTE)), std::make_shared<SeparatorMenuItem>(), menuItem("Tomorrow", until(DAY)),
            menuItem("In 3 days", until(3 * DAY)), menuItem("In a week", until(7 * DAY)), menuItem("In 30 days", until(30 * DAY)),
            menuItem("In … days", [this, until] {
                host_.later([this, until] {
                    if (const auto days = dialogs::askDays(host_, "After how many days shall it come back?", 14))
                        until(*days * DAY)();
                });
            }),
            std::make_shared<SeparatorMenuItem>(), menuItem("Make a task of it", [this, reminder] {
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
            })});
        auto done = std::make_shared<Button>("Done");
        done->setFocusTraversable(false);
        done->setTooltip(std::make_shared<Tooltip>("The reminder has done its work and is deleted"));
        done->setOnAction([this, id = reminder.id] { change(host_, [&](Tasks& tasks) { tasks.removeReminder(id); }); });
        for (const NodePtr& each : std::vector<NodePtr>{later, done})
            std::static_pointer_cast<Region>(each)->setMinWidth(Region::USE_PREF_SIZE);
        auto line = std::make_shared<HBox>(8.0, std::make_shared<Label>("Reminder:"), note, why, spring(), later, done);
        line->setAlignment(Pos::CENTER_LEFT);
        return line;
    }
}
