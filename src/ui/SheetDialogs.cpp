#include "ui/SheetDialogs.hpp"

#include <algorithm>
#include <array>

#include <CNAUI/scene/control/RadioButton.hpp>

namespace treemd::ui::dialogs
{
    namespace
    {
        using sheet::Rule;
        using Kind = Rule::Kind;
        using Test = Rule::Test;

        constexpr std::array<std::pair<Kind, const char*>, 8> KINDS{{{Kind::Any, "Anything"},
                                                                     {Kind::Integer, "Integer"},
                                                                     {Kind::Decimal, "Decimal number"},
                                                                     {Kind::Date, "Date"},
                                                                     {Kind::Time, "Time"},
                                                                     {Kind::List, "List"},
                                                                     {Kind::Length, "Text length"},
                                                                     {Kind::Custom, "Custom formula"}}};
        constexpr std::array<std::pair<Test, const char*>, 9> TESTS{{{Test::None, "any"},
                                                                     {Test::Between, "between"},
                                                                     {Test::NotBetween, "not between"},
                                                                     {Test::Equal, "equal to"},
                                                                     {Test::NotEqual, "not equal to"},
                                                                     {Test::Greater, "greater than"},
                                                                     {Test::Less, "less than"},
                                                                     {Test::AtLeast, "at least"},
                                                                     {Test::AtMost, "at most"}}};

        template <typename E, std::size_t N>
        std::shared_ptr<ComboBox<std::string>> boxOf(const std::array<std::pair<E, const char*>, N>& names, E present)
        {
            auto box = std::make_shared<ComboBox<std::string>>();
            for (const auto& [which, name] : names)
            {
                box->getItems().add(name);
                if (which == present)
                    box->setValue(name);
            }
            return box;
        }
        template <typename E, std::size_t N>
        E chosen(const std::array<std::pair<E, const char*>, N>& names, const ComboBox<std::string>& box)
        {
            const std::string value = box.getValue();
            const auto found = std::ranges::find_if(names, [&](const auto& each) { return each.second == value; });
            return found != names.end() ? found->first : names.front().first;
        }

        struct Item
        {
            FilterValue value;
            std::string key; ///< that the search field looks into
            bool isShown = true;
        };
        using ItemPtr = std::shared_ptr<Item>;

        /// A value with a check box.
        class ValueCell : public ListCell<ItemPtr>
        {
        public:
            explicit ValueCell(std::function<void()> changed)
            {
                box_->setMnemonicParsing(false);
                box_->setFocusTraversable(false);
                box_->setOnAction([this, changed = std::move(changed)] {
                    if (const auto item = getItem())
                        item->isShown = box_->isSelected();
                    changed();
                });
                count_->getStyleClass().addAll("dim", "small");
                line_->setAlignment(Pos::CENTER_LEFT);
                setPrefWidth(0);
            }

        protected:
            void updateItem(const ItemPtr& item, bool empty) override
            {
                ListCell::updateItem(item, empty);
                if (empty || !item)
                {
                    setGraphic(nullptr);
                    return;
                }
                box_->setText(item->value.text.empty() ? "(empty)" : item->value.text);
                box_->setSelected(item->isShown);
                count_->setText(std::to_string(item->value.rows));
                setGraphic(line_);
            }

        private:
            std::shared_ptr<CheckBox> box_ = std::make_shared<CheckBox>();
            std::shared_ptr<Label> count_ = std::make_shared<Label>();
            std::shared_ptr<HBox> line_ = std::make_shared<HBox>(6.0, box_, spring(), count_);
        };
    }

    std::optional<sheet::Rule> editRule(Host& host, const std::string& column, const sheet::Rule& present)
    {
        Dialog<ButtonType> dialog;
        dialog.initOwner(owner(host));
        dialog.setTitle("Allowed values");
        dialog.setHeaderText("What may stand in the column '" + column + "'?");
        dialog.setResizable(true);
        const ButtonType accept("OK", ButtonBar::ButtonData::OK_DONE);
        dialog.getDialogPane()->getButtonTypes().addAll(std::vector<ButtonType>{accept, ButtonType::CANCEL});

        auto kind = boxOf(KINDS, present.kind);
        auto test = boxOf(TESTS, present.test);
        auto first = std::make_shared<TextField>(present.kind == Kind::List || present.kind == Kind::Custom ? std::string() : present.first), second = std::make_shared<TextField>(present.second);
        first->setPrefColumnCount(12);
        second->setPrefColumnCount(12);
        auto conjunction = std::make_shared<Label>("and");
        auto bounds = std::make_shared<HBox>(6.0, test, first, conjunction, second);
        bounds->setAlignment(Pos::CENTER_LEFT);
        auto list = std::make_shared<TextArea>(present.kind == Kind::List ? present.first : std::string());
        list->setPromptText("One value in each line");
        list->setPrefRowCount(7);
        auto formula = std::make_shared<TextField>(present.kind == Kind::Custom ? present.first : std::string());
        formula->setPromptText("=B2>A2");
        auto empty = std::make_shared<CheckBox>("Empty cells are allowed");
        empty->setSelected(present.allowsEmpty);
        auto hint = styledLabel("", "dim small"), problem = styledLabel("", "error-text");
        hint->setWrapText(true);
        problem->setWrapText(true);
        auto content = std::make_shared<VBox>(8.0, kind, bounds, list, formula, hint, empty, problem);
        content->setPrefWidth(px(460));
        dialog.getDialogPane()->setContent(content);

        const auto read = [=, kind = kind.get(), test = test.get(), first = first.get(), second = second.get(), list = list.get(), formula = formula.get(), empty = empty.get()] {
            Rule rule;
            rule.kind = chosen(KINDS, *kind);
            rule.allowsEmpty = empty->isSelected();
            if (rule.kind == Kind::List)
                rule.first = list->getText();
            else if (rule.kind == Kind::Custom)
                rule.first = trim(formula->getText());
            else if (rule.kind != Kind::Any)
            {
                rule.test = chosen(TESTS, *test);
                if (rule.test != Test::None)
                    rule.first = trim(first->getText());
                if (rule.test == Test::Between || rule.test == Test::NotBetween)
                    rule.second = trim(second->getText());
            }
            return rule;
        };
        const auto show = [=, bounds = bounds.get(), first = first.get(), second = second.get(), conjunction = conjunction.get(), list = list.get(), formula = formula.get(), hint = hint.get(), problem = problem.get()] {
            const Rule rule = read();
            const auto place = [](Node& node, bool isShown) {
                node.setVisible(isShown);
                node.setManaged(isShown);
            };
            const bool isCompared = rule.kind != Kind::Any && rule.kind != Kind::List && rule.kind != Kind::Custom, hasTwo = rule.test == Test::Between || rule.test == Test::NotBetween;
            place(*bounds, isCompared);
            place(*first, isCompared && rule.test != Test::None);
            place(*conjunction, isCompared && hasTwo);
            place(*second, isCompared && hasTwo);
            place(*list, rule.kind == Kind::List);
            place(*formula, rule.kind == Kind::Custom);
            hint->setText(rule.kind == Kind::Date     ? "Days are written as 2026-12-31 or 31.12.2026."
                          : rule.kind == Kind::Time   ? "Times are written as 18:05."
                          : rule.kind == Kind::List   ? "The cells of the column offer these values: Alt+Down opens the list."
                          : rule.kind == Kind::Length ? "The number of characters in the cell."
                          : rule.kind == Kind::Custom ? "A formula that is TRUE for what is allowed. Write it for the row 2; it moves along for the others."
                                                      : "");
            place(*hint, !hint->getText().empty());
            problem->setText("");
        };
        kind->valueProperty().addListener([show](const auto&, const std::string&, const std::string&) { show(); });
        test->valueProperty().addListener([show](const auto&, const std::string&, const std::string&) { show(); });
        show();

        // A rule that means nothing is told here, and the dialog stays open.
        const auto button = dialog.getDialogPane()->lookupButton(accept);
        button->addEventFilter(event::ActionEvent::ACTION, [read, problem = problem.get()](event::ActionEvent& event) {
            const std::string wrong = sheet::problemOf(read());
            problem->setText(wrong);
            if (!wrong.empty())
                event.consume();
        });
        if (wait(dialog) != accept)
            return std::nullopt;
        return read();
    }

    std::optional<FilterChoice> chooseFilter(Host& host, const std::string& column, const std::vector<FilterValue>& values, const FilterChoice& present)
    {
        Dialog<ButtonType> dialog;
        dialog.initOwner(owner(host));
        dialog.setTitle("Filter and order");
        dialog.setHeaderText("Which rows are shown, by the column '" + column + "'?");
        dialog.setResizable(true);
        const ButtonType accept("OK", ButtonBar::ButtonData::OK_DONE);
        dialog.getDialogPane()->getButtonTypes().addAll(std::vector<ButtonType>{accept, ButtonType::CANCEL});

        std::vector<ItemPtr> all;
        for (const auto& each : values)
            all.push_back(std::make_shared<Item>(Item{each, searchKey(each.text), !present.shown || present.shown->contains(each.text)}));

        auto group = std::make_shared<ToggleGroup>();
        const auto order = [&](const std::string& text, bool isChosen) {
            auto button = std::make_shared<RadioButton>(text);
            button->setToggleGroup(group);
            button->setSelected(isChosen);
            return button;
        };
        auto none = order("As in the sheet", !present.isDescending), rising = order("Ascending", present.isDescending == false), falling = order("Descending", present.isDescending == true);
        auto orders = std::make_shared<HBox>(12.0, std::make_shared<Label>("Order:"), none, rising, falling);
        orders->setAlignment(Pos::CENTER_LEFT);

        auto field = std::make_shared<TextField>();
        field->setPromptText("Find a value");
        auto list = std::make_shared<ListView<ItemPtr>>();
        list->setPrefHeight(px(300));
        VBox::setVgrow(list, Priority::ALWAYS);
        auto state = styledLabel("", "dim small");
        const auto count = [&all, state = state.get()] {
            int rows = 0, shown = 0;
            for (const auto& each : all)
            {
                rows += each->value.rows;
                shown += each->isShown ? each->value.rows : 0;
            }
            state->setText(std::to_string(shown) + " of " + std::to_string(rows) + " rows");
        };
        list->setCellFactory([count](auto&) { return std::make_shared<ValueCell>(count); });
        const auto fill = [&all, list = list.get(), field = field.get()] {
            const std::string wanted = searchKey(trim(field->getText()));
            std::vector<ItemPtr> found;
            for (const auto& each : all)
                if (wanted.empty() || each->key.find(wanted) != std::string::npos)
                    found.push_back(each);
            list->getItems().setAll(found);
        };
        field->textProperty().addListener([fill](const auto&, const std::string&, const std::string&) { fill(); });
        // The buttons are for what the field has found.
        const auto mark = [list = list.get(), count](bool isShown) {
            for (const auto& each : list->getItems())
                each->isShown = isShown;
            list->refresh();
            count();
        };
        list->addEventFilter(KeyEvent::KEY_PRESSED, [list = list.get(), count](KeyEvent& event) {
            const int index = list->getSelectionModel()->getSelectedIndex();
            if (event.getCode() != KeyCode::SPACE || index < 0 || index >= list->getItems().size())
                return;
            auto& item = *list->getItems().get(index);
            item.isShown = !item.isShown;
            list->refresh();
            count();
            event.consume();
        });
        auto buttons = std::make_shared<HBox>(6.0, toolButton("All", "Show the rows of all values that are in the list", [mark] { mark(true); }),
                                              toolButton("None", "Leave out the rows of all values that are in the list", [mark] { mark(false); }), spring(), state);
        buttons->setAlignment(Pos::CENTER_LEFT);
        fill();
        count();
        auto content = std::make_shared<VBox>(8.0, orders, field, buttons, list);
        content->setPrefWidth(px(420));
        dialog.getDialogPane()->setContent(content);
        dialog.setOnShown([field](DialogEvent&) { application::Platform::runLater([field] { field->requestFocus(); }); });
        if (wait(dialog) != accept)
            return std::nullopt;
        FilterChoice choice;
        if (!none->isSelected())
            choice.isDescending = falling->isSelected();
        if (std::ranges::any_of(all, [](const ItemPtr& each) { return !each->isShown; }))
        {
            choice.shown.emplace();
            for (const auto& each : all)
                if (each->isShown)
                    choice.shown->insert(each->value.text);
        }
        return choice;
    }
}
