#include "core/Calendar.hpp"
#include "core/Templates.hpp"
#include "ui/Dialogs.hpp"
#include "ui/TaskViews.hpp"

namespace treemd::ui::dialogs
{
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

        /// The sheet of a month and what the chosen day has.
        class Sheet : public VBox
        {
        public:
            Sheet(Host& host, std::function<void(CalendarChoice)> finish) : VBox(8.0), host_(host), finish_(std::move(finish)), day_(today())
            {
                const auto go = [this](const std::string& text, const std::string& tip, std::function<std::string()> to) { return toolButton(text, tip, [this, to = std::move(to)] { choose(to()); }); };
                month_ = std::make_shared<Label>();
                month_->getStyleClass().add("calendar-month");
                auto bar = std::make_shared<HBox>(4.0, go("◀", "The month before (Page Up)", [this] { return addMonths(day_, -1); }), go("▶", "The next month (Page Down)", [this] { return addMonths(day_, 1); }),
                                                  go("Today", "Home", [] { return today(); }), month_);
                bar->setAlignment(Pos::CENTER_LEFT);
                grid_ = std::make_shared<GridPane>();
                grid_->getStyleClass().add("calendar");
                VBox::setVgrow(grid_, Priority::ALWAYS);
                list_ = std::make_shared<VBox>(3.0);
                getChildren().addAll(std::vector<NodePtr>{bar, grid_, list_});
                setFocusTraversable(true);
                addEventFilter(KeyEvent::KEY_PRESSED, [this](KeyEvent& event) {
                    const auto to = [&]() -> std::string {
                        switch (event.getCode())
                        {
                        case KeyCode::LEFT: return addDays(day_, -1);
                        case KeyCode::RIGHT: return addDays(day_, 1);
                        case KeyCode::UP: return addDays(day_, -7);
                        case KeyCode::DOWN: return addDays(day_, 7);
                        case KeyCode::PAGE_UP: return addMonths(day_, -1);
                        case KeyCode::PAGE_DOWN: return addMonths(day_, 1);
                        case KeyCode::HOME: return today();
                        default: return {};
                        }
                    }();
                    if (event.getCode() == KeyCode::ENTER && isFocused())
                        finish_({std::nullopt, day_});
                    else if (to.empty())
                        return;
                    else
                        choose(to);
                    event.consume();
                });
                show();
            }

        private:
            void choose(const std::string& day)
            {
                if (day < "1970-01-01" || day > "2999-12-31")
                    return;
                day_ = day;
                // Later: the button or the box that was clicked is made anew.
                application::Platform::runLater([this, self = shared_from_this()] {
                    show();
                    requestFocus();
                });
            }

            void show()
            {
                static constexpr const char* WEEKDAYS[] = {"Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"};
                static constexpr const char* MONTHS[] = {"January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December"};
                const std::string first = firstOfSheet(day_), now = today(), month = day_.substr(0, 7);
                const auto days = calendar(host_.vault().store(), first, addDays(first, 41), now);
                month_->setText(std::string(MONTHS[std::stoi(day_.substr(5, 2)) - 1]) + " " + day_.substr(0, 4));
                std::vector<NodePtr> boxes;
                for (int i = 0; i < 7; ++i)
                {
                    auto name = styledLabel(WEEKDAYS[i], "dim");
                    GridPane::setColumnIndex(*name, i);
                    GridPane::setRowIndex(*name, 0);
                    boxes.push_back(name);
                }
                for (int i = 0; i < 42; ++i)
                {
                    const std::string day = addDays(first, i);
                    auto number = std::make_shared<Label>(std::to_string(std::stoi(day.substr(8))));
                    number->getStyleClass().add(day == now ? "calendar-today" : startsWith(day, month) ? "calendar-number" : "dim");
                    auto box = std::make_shared<VBox>(0.0, number);
                    box->getStyleClass().add("calendar-day");
                    if (day == day_)
                        box->getStyleClass().add("calendar-chosen");
                    if (const auto found = days.find(day); found != days.end())
                    {
                        const int count = static_cast<int>(found->second.size());
                        for (int k = 0; k < std::min(count, count > MOST_LINES ? MOST_LINES - 1 : MOST_LINES); ++k)
                        {
                            const auto& entry = found->second[static_cast<std::size_t>(k)];
                            auto line = styledLabel(sign(entry) + (entry.kind == CalendarEntry::Kind::DailyNote ? "Note" : entry.text), styleOf(entry) + " small");
                            line->setMinWidth(0);
                            box->getChildren().add(line);
                        }
                        if (count > MOST_LINES)
                            box->getChildren().add(styledLabel("… " + std::to_string(count - MOST_LINES + 1) + " more", "dim small"));
                    }
                    box->setPrefSize(px(108), px(72));
                    box->setMinSize(px(60), px(72));
                    box->setOnMouseClicked([this, day](MouseEvent& event) {
                        if (event.getClickCount() == 2)
                            finish_({std::nullopt, day});
                        else
                            choose(day);
                    });
                    GridPane::setColumnIndex(*box, i % 7);
                    GridPane::setRowIndex(*box, 1 + i / 7);
                    GridPane::setHgrow(*box, Priority::ALWAYS);
                    GridPane::setVgrow(*box, Priority::ALWAYS);
                    boxes.push_back(box);
                }
                grid_->getChildren().setAll(boxes);
                showDay(days);
            }

            void showDay(const std::map<std::string, std::vector<CalendarEntry>>& days)
            {
                const auto found = days.find(day_);
                const auto entries = found == days.end() ? std::vector<CalendarEntry>() : found->second;
                const bool hasNote = std::ranges::any_of(entries, [](const auto& entry) { return entry.kind == CalendarEntry::Kind::DailyNote; });
                auto head = std::make_shared<HBox>(6.0, styledLabel(Moment::ofDay(day_).weekday + ", " + day_, "side-heading"), spring(),
                                                   toolButton(hasNote ? "Open the note" : "Make the note", "The note of this day (Enter, or a double click)", [this] { finish_({std::nullopt, day_}); }),
                                                   toolButton("+ Task", "A task with this day as its deadline", [this] {
                                                       Task task;
                                                       task.deadline = day_;
                                                       editAndSave(task);
                                                   }));
                head->setAlignment(Pos::CENTER_LEFT);
                std::vector<NodePtr> rows{head};
                for (const auto& entry : entries)
                {
                    if (entry.kind == CalendarEntry::Kind::DailyNote)
                        continue;
                    auto link = std::make_shared<Button>(sign(entry) + entry.text);
                    link->setMnemonicParsing(false);
                    link->getStyleClass().add("link-button");
                    if (entry.kind == CalendarEntry::Kind::Task)
                        link->setOnAction([this, id = entry.id] {
                            if (const auto task = Tasks(host_.vault().store()).task(id))
                                editAndSave(*task);
                        });
                    else
                        link->setOnAction([this, id = entry.noteId] { finish_({id, {}}); });
                    const std::string note = entry.noteId != 0 ? host_.vault().store().pathText(entry.noteId) : "";
                    auto row = std::make_shared<HBox>(6.0, link, styledLabel((entry.kind == CalendarEntry::Kind::Reminder ? "reminder" : entry.done ? "done" : entry.overdue ? "overdue" : entry.again ? "comes again" : "deadline") + (note.empty() ? "" : "  ·  " + note), "dim small"));
                    row->setAlignment(Pos::CENTER_LEFT);
                    rows.push_back(row);
                }
                list_->getChildren().setAll(rows);
                list_->setMinHeight(px(96));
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
            std::shared_ptr<Label> month_;
            std::shared_ptr<GridPane> grid_;
            std::shared_ptr<VBox> list_;
        };
    }

    std::optional<CalendarChoice> showCalendar(Host& host)
    {
        Dialog<CalendarChoice> dialog;
        dialog.initOwner(owner(host));
        dialog.setTitle("Calendar");
        dialog.setResizable(true);
        dialog.getDialogPane()->getButtonTypes().add(ButtonType::CLOSE);
        dialog.setResultConverter([](const std::optional<ButtonType>&) -> std::optional<CalendarChoice> { return std::nullopt; });
        const auto sheet = std::make_shared<Sheet>(host, [&dialog](const CalendarChoice& choice) { dialog.setResult(choice); });
        dialog.getDialogPane()->setContent(sheet);
        dialog.setOnShown([sheet](DialogEvent&) { application::Platform::runLater([sheet] { sheet->requestFocus(); }); });
        return wait(dialog);
    }

    std::optional<std::string> capture(Host& host)
    {
        const ButtonType keep("Keep", ButtonBar::ButtonData::OK_DONE);
        Dialog<ButtonType> dialog;
        dialog.initOwner(owner(host));
        dialog.setTitle("Quick note");
        dialog.getDialogPane()->getButtonTypes().addAll(std::vector<ButtonType>{keep, ButtonType::CANCEL});
        auto text = captureField();
        dialog.getDialogPane()->setContent(std::make_shared<VBox>(6.0, styledLabel("It becomes a note below \"Inbox\". The first line is its title.", "dim"), text));
        text->addEventFilter(KeyEvent::KEY_PRESSED, [&dialog, keep](KeyEvent& event) {
            if (event.getCode() == KeyCode::ENTER && event.isShortcutDown())
            {
                dialog.setResult(keep);
                event.consume();
            }
        });
        dialog.setOnShown([text](DialogEvent&) { application::Platform::runLater([text] { text->requestFocus(); }); });
        if (wait(dialog) != keep || trim(text->getText()).empty())
            return std::nullopt;
        return text->getText();
    }

    std::shared_ptr<TextArea> captureField()
    {
        auto text = std::make_shared<TextArea>();
        text->setWrapText(true);
        text->setPromptText("What is on your mind? Ctrl+Enter keeps it.");
        text->setPrefSize(px(460), px(150));
        return text;
    }
}
