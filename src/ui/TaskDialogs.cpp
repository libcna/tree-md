#include <algorithm>

#include <QCheckBox>
#include <QComboBox>
#include <QGridLayout>
#include <QLineEdit>
#include <QSpinBox>

#include "ui/Dialogs.hpp"
#include "ui/Pickers.hpp"
#include "ui/Widgets.hpp"

namespace treemd::ui::dialogs
{
    namespace
    {
        QSpinBox* daysBox(int days, int width)
        {
            auto* box = new QSpinBox;
            box->setRange(1, Tasks::MAX_DAYS);
            box->setValue(days);
            box->setFixedWidth(width);
            return box;
        }

        /// 30, 60, ... or any other number of days.
        class DaysChoice : public QWidget
        {
        public:
            /// 0 stands for never, if it is offered.
            DaysChoice(std::vector<int> offered, int value) : days_(std::move(offered)), usual_(new QComboBox), own_(daysBox(value > 0 ? value : 14, px(90)))
            {
                for (const int each : days_)
                    usual_->addItem(each == 0 ? "Never" : each == 1 ? "1 day" : QString::number(each) + " days");
                usual_->addItem("Other…");
                auto* line = new QHBoxLayout(this);
                line->setContentsMargins(0, 0, 0, 0);
                line->setSpacing(6);
                line->addWidget(usual_);
                line->addWidget(own_);
                line->addStretch(1);
                // The room for the number is always there, so that nothing moves.
                QSizePolicy policy = own_->sizePolicy();
                policy.setRetainSizeWhenHidden(true);
                own_->setSizePolicy(policy);
                const auto show = [this] { own_->setVisible(isOwn()); };
                connect(usual_, &QComboBox::currentIndexChanged, this, show);
                usual_->setCurrentIndex(static_cast<int>(std::ranges::find(days_, value) - days_.begin()));
                show();
            }
            [[nodiscard]] int value() const { return isOwn() ? own_->value() : days_[static_cast<std::size_t>(std::max(0, usual_->currentIndex()))]; }

        private:
            [[nodiscard]] bool isOwn() const { return usual_->currentIndex() == static_cast<int>(days_.size()); }
            std::vector<int> days_;
            QComboBox* usual_;
            QSpinBox* own_;
        };

        /// The names at the left and the fields at the right.
        QGridLayout* form(QWidget* content)
        {
            auto* grid = new QGridLayout(content);
            grid->setContentsMargins(0, 0, 0, 0);
            grid->setHorizontalSpacing(10);
            grid->setVerticalSpacing(8);
            grid->setColumnStretch(1, 1);
            return grid;
        }
    }

    std::optional<Task> editTask(Host& host, const Task& task)
    {
        Store& store = host.vault().store();
        Box dialog(owner(host), "Task", task.id == 0 ? "New task" : "Task");
        dialog.addCancel();
        auto* accept = dialog.addButton(task.id == 0 ? "Create" : "Save", Box::Place::Accept);

        auto* content = new QWidget;
        auto* grid = form(content);
        int count = 0;
        const auto field = [&](const std::string& name, QWidget* widget) {
            grid->addWidget(label(name), count, 0);
            grid->addWidget(widget, count++, 1, qobject_cast<QCheckBox*>(widget) != nullptr || qobject_cast<QComboBox*>(widget) != nullptr ? Qt::AlignLeft | Qt::AlignVCenter : Qt::Alignment());
        };
        auto* title = new QLineEdit(qs(task.title));
        title->setMinimumWidth(px(400));
        field("Title", title);
        auto* deadline = new DateField(task.deadline);
        deadline->setPlaceholderText("none");
        deadline->setFixedWidth(px(150));
        const auto setDay = [deadline](int days) { return [deadline, days] { deadline->setDate(addDays(today(), days)); }; };
        field("Deadline", row(3, {deadline, toolButton("Today", "", setDay(0)), toolButton("+7", "In a week", setDay(7)), toolButton("+30", "In 30 days", setDay(30)),
                                  toolButton("None", "Without a deadline", [deadline] { deadline->clear(); }), spring()}));
        auto* repeat = new DaysChoice({0, 30, 60, 90, 180, 360}, task.repeatDays);
        field("Repeats every", repeat);
        auto* asap = new QCheckBox("ASAP: as soon as possible");
        asap->setChecked(task.asap);
        field("", asap);
        auto* group = new QComboBox;
        group->setEditable(true);
        group->setInsertPolicy(QComboBox::NoInsert);
        group->setCompleter(nullptr); // a new group may begin as another one does
        for (const auto& each : Tasks(store).groups())
            group->addItem(qs(each));
        group->setEditText(qs(task.group));
        group->setFixedWidth(px(220));
        field("Group", group);

        // The task belongs to a tree, and with a note to the tree of that note.
        std::optional<Id> noteId = task.noteId;
        const auto trees = store.trees();
        auto* tree = new QComboBox;
        for (const auto& each : trees)
            tree->addItem(qs(each.name));
        const auto selectTree = [&](Id id) {
            for (std::size_t i = 0; i < trees.size(); ++i)
                if (trees[i].id == id)
                    tree->setCurrentIndex(static_cast<int>(i));
        };
        auto* noteName = cutLabel("");
        const auto showNote = [&] {
            const auto info = noteId ? store.info(*noteId) : std::nullopt;
            noteName->setText(qs(info ? info->title + (info->deleted ? " (in the trash)" : "") : "none"));
            tree->setDisabled(info.has_value());
            if (info)
                selectTree(info->treeId);
        };
        selectTree(task.treeId);
        showNote();
        field("Tree", tree);
        field("Note", row(3, {noteName, toolButton("Choose…", "Bind the task to a note", [&] {
                                  if (const auto chosen = host.chooseNote("Which note does the task belong to?"))
                                  {
                                      noteId = chosen;
                                      showNote();
                                  }
                              }),
                              toolButton("None", "Only the tree", [&] {
                                  noteId.reset();
                                  showNote();
                              }),
                              spring()}));
        auto* description = new TextArea;
        description->setPlainText(qs(task.description));
        description->setMinimumSize(px(400), 5 * description->fontMetrics().lineSpacing() + px(9));
        grid->setRowStretch(count, 1);
        field("Description", description);
        auto* message = styledLabel("", "error-text");
        grid->addWidget(message, count, 1);
        dialog.setContent(content);

        const auto check = [accept, title] { accept->setEnabled(!trim(str(title->text())).empty()); };
        check();
        QObject::connect(title, &QLineEdit::textChanged, accept, check);
        dialog.setCheck([&](QPushButton* pressed) {
            const bool isRight = pressed != accept || deadline->date();
            if (!isRight)
                message->setText("The deadline is not a date. Choose one from the calendar.");
            return isRight;
        });
        dialog.setFirst(title);
        if (dialog.wait() != accept)
            return std::nullopt;
        Task result = task;
        result.title = trim(str(title->text()));
        result.deadline = deadline->date().value_or("");
        result.repeatDays = repeat->value();
        result.asap = asap->isChecked();
        result.group = trim(str(group->currentText()));
        result.description = str(description->toPlainText());
        result.noteId = noteId;
        if (const int index = tree->currentIndex(); index >= 0)
            result.treeId = trees[static_cast<std::size_t>(index)].id;
        return result;
    }

    std::optional<ReminderChoice> askReminder(Host& host, const std::string& noteTitle)
    {
        Box dialog(owner(host), "Reminder", "Remind me of '" + noteTitle + "'");
        dialog.addCancel();
        auto* accept = dialog.addButton("Remind me", Box::Place::Accept);
        auto* content = new QWidget;
        auto* grid = form(content);
        auto* days = new DaysChoice({1, 3, 7, 14, 30, 60, 90, 180, 360}, 7);
        auto* text = new QLineEdit;
        text->setPlaceholderText("why, if you want");
        text->setMinimumWidth(px(320));
        grid->addWidget(label("After"), 0, 0);
        grid->addWidget(days, 0, 1);
        grid->addWidget(label("Text"), 1, 0);
        grid->addWidget(text, 1, 1);
        dialog.setContent(content);
        dialog.setFirst(text);
        if (dialog.wait() != accept)
            return std::nullopt;
        return ReminderChoice{days->value(), trim(str(text->text()))};
    }

    std::optional<int> askDays(Host& host, const std::string& question, int initial)
    {
        Box dialog(owner(host), APP_NAME, question);
        dialog.addCancel();
        auto* accept = dialog.addButton("OK", Box::Place::Accept);
        auto* days = daysBox(initial, px(100));
        dialog.setContent(row(8, {days, label("days"), spring()}));
        return dialog.wait() == accept ? std::optional(days->value()) : std::nullopt;
    }
}
