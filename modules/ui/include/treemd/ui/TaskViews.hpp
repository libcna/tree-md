#pragma once

#include "treemd/core/Tasks.hpp"
#include "treemd/ui/Widgets.hpp"

class QVBoxLayout;

namespace treemd::ui
{
    /// "3 days overdue", "today", "in 5 days (2026-12-28)", ...
    [[nodiscard]] std::string deadlineText(const std::string& deadline, const std::string& day);

    /// A line with a task: its box, its title, which opens it, and what is known of it. @p withNote names the note, too.
    [[nodiscard]] QWidget* taskRow(Host& host, const core::Task& task, const std::string& day, bool withNote);

    /// A line with a reminder: when it comes, why, and a button that deletes it. @p withNote names the note, too.
    [[nodiscard]] QWidget* reminderRow(Host& host, const core::Reminder& reminder, bool withNote);

    /// All tasks and reminders of the vault or of the tree that is shown, in parts from what is overdue to what has time.
    class TasksPanel : public QFrame
    {
    public:
        /// @p treeShown tells which tree the user looks at.
        TasksPanel(Host& host, std::function<Id()> treeShown);
        void refresh();
        /// Takes away what may hide a task: the choice of a tree and of a group.
        void showAll();

    private:
        Host& host_;
        std::function<Id()> treeShown_;
        QPushButton *thisTree_ = nullptr, *withDone_ = nullptr;
        MenuButton* group_ = nullptr;
        std::string shownGroup_;
        QVBoxLayout* list_ = nullptr;
    };

    /// Stands above the notes as long as there are reminders whose time has come. Each stays until the user puts it off or
    /// confirms it.
    class ReminderBar : public QFrame
    {
    public:
        explicit ReminderBar(Host& host);
        void show(const std::vector<core::Reminder>& due);

    private:
        [[nodiscard]] QWidget* row(const core::Reminder& reminder);
        Host& host_;
        std::vector<core::Reminder> shown_;
    };
}
