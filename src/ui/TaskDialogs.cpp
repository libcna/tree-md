#include <CNAUI/scene/control/ComboBox.hpp>
#include <CNAUI/scene/control/DatePicker.hpp>
#include <CNAUI/scene/control/Spinner.hpp>

#include "ui/Dialogs.hpp"

namespace treemd::ui::dialogs
{
    namespace
    {
        using Date = std::chrono::year_month_day;
        Date toDate(const std::string& text)
        {
            if (!isDate(text))
                return {};
            return {std::chrono::year(std::stoi(text.substr(0, 4))), std::chrono::month(static_cast<unsigned>(std::stoi(text.substr(5, 2)))), std::chrono::day(static_cast<unsigned>(std::stoi(text.substr(8, 2))))};
        }
        std::string toText(const Date& date)
        {
            if (!date.ok())
                return {};
            char text[32];
            std::snprintf(text, sizeof text, "%04d-%02u-%02u", static_cast<int>(date.year()), static_cast<unsigned>(date.month()), static_cast<unsigned>(date.day()));
            return text;
        }

        /// 30, 60, ... or any other number of days.
        struct DaysChoice
        {
            std::shared_ptr<ComboBox<std::string>> usual = std::make_shared<ComboBox<std::string>>();
            std::shared_ptr<Spinner<int>> own;
            std::vector<int> days;

            /// 0 stands for never, if it is offered.
            DaysChoice(std::vector<int> offered, int value) : own(std::make_shared<Spinner<int>>(1, Tasks::MAX_DAYS, value > 0 ? value : 14)), days(std::move(offered))
            {
                for (const int each : days)
                    usual->getItems().add(each == 0 ? "Never" : each == 1 ? "1 day" : std::to_string(each) + " days");
                usual->getItems().add("Other…");
                own->setEditable(true);
                own->setPrefWidth(px(90));
                const auto found = std::ranges::find(days, value);
                usual->getSelectionModel()->select(static_cast<int>(found - days.begin()));
                own->visibleProperty().bind(beans::binding::Bindings::createBooleanBinding([this] { return isOwn(); }, usual->getSelectionModel()->selectedIndexProperty()));
            }
            [[nodiscard]] bool isOwn() const { return usual->getSelectionModel()->getSelectedIndex() == static_cast<int>(days.size()); }
            [[nodiscard]] int value() const { return isOwn() ? own->getValue() : days[static_cast<std::size_t>(std::max(0, usual->getSelectionModel()->getSelectedIndex()))]; }
            [[nodiscard]] NodePtr node() const
            {
                auto line = std::make_shared<HBox>(6.0, usual, own);
                line->setAlignment(Pos::CENTER_LEFT);
                return line;
            }
        };

        std::shared_ptr<GridPane> form()
        {
            auto grid = std::make_shared<GridPane>();
            grid->setHgap(10);
            grid->setVgap(8);
            return grid;
        }

        /// Text that is typed into a spinner counts without Enter, too.
        void takeOver(Spinner<int>& spinner)
        {
            try
            {
                spinner.getValueFactory()->setValue(std::clamp(std::stoi(spinner.getEditor()->getText()), 1, Tasks::MAX_DAYS));
            }
            catch (const std::exception&)
            {
                // Not a number: the value before stays.
            }
        }
    }

    std::optional<Task> editTask(Host& host, const Task& task)
    {
        Store& store = host.vault().store();
        Dialog<ButtonType> dialog;
        dialog.initOwner(owner(host));
        dialog.setTitle("Task");
        dialog.setHeaderText(task.id == 0 ? "New task" : "Task");
        dialog.setResizable(true);
        const ButtonType accept(task.id == 0 ? "Create" : "Save", ButtonBar::ButtonData::OK_DONE);
        dialog.getDialogPane()->getButtonTypes().addAll(std::vector<ButtonType>{accept, ButtonType::CANCEL});

        auto grid = form();
        int row = 0;
        const auto field = [&](const std::string& name, const NodePtr& node) {
            auto label = std::make_shared<Label>(name);
            label->setMinWidth(Region::USE_PREF_SIZE);
            grid->add(label, 0, row);
            grid->add(node, 1, row++);
            GridPane::setHgrow(node, Priority::ALWAYS);
        };
        auto title = std::make_shared<TextField>(task.title);
        title->setPrefWidth(px(400));
        field("Title", title);
        auto deadline = std::make_shared<DatePicker>(toDate(task.deadline));
        deadline->setPromptText("none");
        deadline->setPrefWidth(px(150));
        auto message = styledLabel("", "error-text");
        const auto setDay = [deadline](int days) { return [deadline, days] { deadline->setValue(toDate(addDays(today(), days))); }; };
        auto when = std::make_shared<HBox>(3.0, deadline, toolButton("Today", "", setDay(0)), toolButton("+7", "In a week", setDay(7)), toolButton("+30", "In 30 days", setDay(30)),
                                           toolButton("None", "Without a deadline", [deadline] { deadline->setValue(Date{}); }));
        when->setAlignment(Pos::CENTER_LEFT);
        field("Deadline", when);
        const DaysChoice repeat({0, 30, 60, 90, 180, 360}, task.repeatDays);
        field("Repeats every", repeat.node());
        auto asap = std::make_shared<CheckBox>("ASAP: as soon as possible");
        asap->setSelected(task.asap);
        field("", asap);
        auto group = std::make_shared<ComboBox<std::string>>();
        group->setEditable(true);
        group->getItems().setAll(Tasks(store).groups());
        group->setValue(task.group);
        group->setPrefWidth(px(220));
        field("Group", group);

        // The task belongs to a tree, and with a note to the tree of that note.
        auto noteId = std::make_shared<std::optional<Id>>(task.noteId);
        const auto trees = store.trees();
        auto tree = std::make_shared<ComboBox<std::string>>();
        for (const auto& each : trees)
            tree->getItems().add(each.name);
        const auto selectTree = [tree = tree.get(), trees](Id id) {
            for (std::size_t i = 0; i < trees.size(); ++i)
                if (trees[i].id == id)
                    tree->getSelectionModel()->select(static_cast<int>(i));
        };
        auto noteName = std::make_shared<Label>();
        noteName->setMinWidth(0);
        const auto showNote = [&store, noteId, selectTree, tree = tree.get(), noteName = noteName.get()] {
            const auto info = *noteId ? store.info(**noteId) : std::nullopt;
            noteName->setText(info ? info->title + (info->deleted ? " (in the trash)" : "") : "none");
            tree->setDisable(info.has_value());
            if (info)
                selectTree(info->treeId);
        };
        selectTree(task.treeId);
        showNote();
        field("Tree", tree);
        auto noteLine = std::make_shared<HBox>(3.0, noteName, toolButton("Choose…", "Bind the task to a note", [&host, noteId, showNote] {
                                                   if (const auto chosen = host.chooseNote("Which note does the task belong to?"))
                                                   {
                                                       *noteId = chosen;
                                                       showNote();
                                                   }
                                               }),
                                               toolButton("None", "Only the tree", [noteId, showNote] {
                                                   noteId->reset();
                                                   showNote();
                                               }));
        noteLine->setAlignment(Pos::CENTER_LEFT);
        field("Note", noteLine);
        auto description = std::make_shared<TextArea>(task.description);
        description->setWrapText(true);
        description->setPrefRowCount(5);
        description->setPrefWidth(px(400));
        field("Description", description);
        GridPane::setVgrow(description, Priority::ALWAYS);
        grid->add(message, 1, row);
        dialog.getDialogPane()->setContent(grid);

        if (const auto button = dialog.getDialogPane()->lookupButton(accept))
        {
            const auto check = [button = button.get(), title = title.get()] { button->setDisable(trim(title->getText()).empty()); };
            check();
            title->textProperty().addListener([check](const auto&, const std::string&, const std::string&) { check(); });
            button->addEventFilter(event::ActionEvent::ACTION, [deadline = deadline.get(), message = message.get()](event::ActionEvent& event) {
                try
                {
                    deadline->commitValue();
                }
                catch (const std::exception&)
                {
                    message->setText("The deadline is not a date. Choose one from the calendar.");
                    event.consume();
                }
            });
        }
        dialog.setOnShown([title](DialogEvent&) { application::Platform::runLater([title] { title->requestFocus(); }); });
        if (wait(dialog) != accept)
            return std::nullopt;
        takeOver(*repeat.own);
        Task result = task;
        result.title = trim(title->getText());
        result.deadline = toText(deadline->getValue());
        result.repeatDays = repeat.value();
        result.asap = asap->isSelected();
        result.group = trim(group->getEditor()->getText());
        result.description = description->getText();
        result.noteId = *noteId;
        if (const int index = tree->getSelectionModel()->getSelectedIndex(); index >= 0)
            result.treeId = trees[static_cast<std::size_t>(index)].id;
        return result;
    }

    std::optional<ReminderChoice> askReminder(Host& host, const std::string& noteTitle)
    {
        Dialog<ButtonType> dialog;
        dialog.initOwner(owner(host));
        dialog.setTitle("Reminder");
        dialog.setHeaderText("Remind me of '" + noteTitle + "'");
        const ButtonType accept("Remind me", ButtonBar::ButtonData::OK_DONE);
        dialog.getDialogPane()->getButtonTypes().addAll(std::vector<ButtonType>{accept, ButtonType::CANCEL});
        auto grid = form();
        const DaysChoice days({1, 3, 7, 14, 30, 60, 90, 180, 360}, 7);
        auto text = std::make_shared<TextField>();
        text->setPromptText("why, if you want");
        text->setPrefWidth(px(320));
        grid->add(std::make_shared<Label>("After"), 0, 0);
        grid->add(days.node(), 1, 0);
        grid->add(std::make_shared<Label>("Text"), 0, 1);
        grid->add(text, 1, 1);
        dialog.getDialogPane()->setContent(grid);
        dialog.setOnShown([text](DialogEvent&) { application::Platform::runLater([text] { text->requestFocus(); }); });
        if (wait(dialog) != accept)
            return std::nullopt;
        takeOver(*days.own);
        return ReminderChoice{days.value(), trim(text->getText())};
    }

    std::optional<int> askDays(Host& host, const std::string& question, int initial)
    {
        Dialog<ButtonType> dialog;
        dialog.initOwner(owner(host));
        dialog.setTitle(APP_NAME);
        dialog.setHeaderText(question);
        dialog.getDialogPane()->getButtonTypes().addAll(std::vector<ButtonType>{ButtonType::OK, ButtonType::CANCEL});
        auto days = std::make_shared<Spinner<int>>(1, Tasks::MAX_DAYS, initial);
        days->setEditable(true);
        days->setPrefWidth(px(100));
        auto line = std::make_shared<HBox>(8.0, days, std::make_shared<Label>("days"));
        line->setAlignment(Pos::CENTER_LEFT);
        dialog.getDialogPane()->setContent(line);
        if (wait(dialog) != ButtonType::OK)
            return std::nullopt;
        takeOver(*days);
        return days->getValue();
    }
}
