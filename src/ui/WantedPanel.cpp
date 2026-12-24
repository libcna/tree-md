#include "ui/WantedPanel.hpp"

#include <algorithm>
#include <array>

namespace treemd::ui
{
    namespace
    {
        constexpr int MOST_HINTS = 8;
        constexpr const char* ORDER = "wanted.order"; ///< the setting; its value is one of KEYS
        constexpr std::array<const char*, 3> KEYS{"name", "newest", "oldest"}, NAMES{"By name", "Newest first", "Oldest first"}; // as in Order

        std::string originOf(const WantedNote& wanted)
        {
            const std::string links = wanted.links == 0 ? "" : wanted.links == 1 ? "linked in 1 note" : "linked in " + std::to_string(wanted.links) + " notes";
            const std::string origin = wanted.byLink ? links : links.empty() ? "added by you" : "added by you, " + links;
            return wanted.exists ? "a note is called so now; " + origin : origin;
        }

        std::shared_ptr<MenuItem> menuItem(const std::string& text, std::function<void()> action)
        {
            auto item = std::make_shared<MenuItem>(text);
            item->setOnAction([action = std::move(action)] { action(); });
            return item;
        }

        class WantedCell : public ListCell<WantedPtr>
        {
        public:
            /// @p withDate tells whether the day on which the name has come into the list is shown.
            explicit WantedCell(std::function<bool()> withDate) : withDate_(std::move(withDate))
            {
                title_->getStyleClass().add("hit-title");
                detail_->getStyleClass().addAll("dim", "small");
                setPrefWidth(0); // as wide as the list
            }

        protected:
            void updateItem(const WantedPtr& wanted, bool empty) override
            {
                ListCell::updateItem(wanted, empty);
                if (empty || !wanted)
                {
                    setGraphic(nullptr);
                    return;
                }
                title_->setText(wanted->title);
                detail_->setText((withDate_() ? formatTime(wanted->createdAt).substr(0, 10) + "; " : "") + originOf(*wanted));
                setGraphic(box_);
            }

        private:
            std::function<bool()> withDate_;
            std::shared_ptr<Label> title_ = std::make_shared<Label>(), detail_ = std::make_shared<Label>();
            std::shared_ptr<VBox> box_ = std::make_shared<VBox>(1.0, title_, detail_);
        };
    }

    WantedPanel::WantedPanel(Host& host, std::function<Id()> treeShown) : host_(host), treeShown_(std::move(treeShown))
    {
        getStyleClass().add("side-bar");
        field_ = std::make_shared<TextField>();
        field_->setPromptText("Name of a note to be made");
        field_->setTooltip(std::make_shared<Tooltip>("Notes that you want to make in this tree one day. A link to a note that is not there puts its name here by itself."));
        field_->textProperty().addListener([this](const auto&, const std::string&, const std::string&) { refresh(); });
        field_->setOnAction([this] { add(); });
        HBox::setHgrow(field_, Priority::ALWAYS);
        auto addButton = std::make_shared<Button>("Add");
        addButton->setMinWidth(Region::USE_PREF_SIZE);
        addButton->setOnAction([this] { add(); });
        auto line = std::make_shared<HBox>(4.0, field_, addButton);
        line->setAlignment(Pos::CENTER_LEFT);
        line->setPadding(Insets(6));
        state_ = styledLabel("", "dim small");
        state_->setWrapText(true);
        hints_ = std::make_shared<VBox>(1.0);
        hints_->setPadding(Insets(0, 8, 2, 8));
        heading_ = styledLabel("", "side-heading");
        order_ = std::make_shared<MenuButton>();
        order_->getStyleClass().add("tool-button");
        order_->setMnemonicParsing(false);
        order_->setFocusTraversable(false);
        order_->setMinWidth(Region::USE_PREF_SIZE);
        order_->setTooltip(std::make_shared<Tooltip>("The order of the list: by name, or by the time when the names came into it"));
        for (std::size_t i = 0; i < KEYS.size(); ++i)
            order_->getItems().add(menuItem(NAMES[i], [this, i] {
                host_.vault().store().setSetting(ORDER, KEYS[i]);
                refresh();
            }));
        auto heading = std::make_shared<HBox>(4.0, heading_, spring(), order_);
        heading->setAlignment(Pos::CENTER_LEFT);
        heading->setPadding(Insets(0, 4, 2, 8));
        list_ = std::make_shared<ListView<WantedPtr>>();
        list_->setCellFactory([this](auto&) { return std::make_shared<WantedCell>([this] { return order() != Order::ByName; }); });
        list_->setContextMenu(menu());
        list_->addEventFilter(KeyEvent::KEY_PRESSED, [this](KeyEvent& event) {
            const auto id = selected();
            if (!id || (event.getCode() != KeyCode::ENTER && event.getCode() != KeyCode::DELETE))
                return;
            event.consume();
            host_.command(event.getCode() == KeyCode::ENTER ? Host::Command::CreateWanted : Host::Command::RemoveWanted, *id);
        });
        list_->setOnMouseClicked([this](MouseEvent& event) {
            if (const auto id = selected(); id && event.getButton() == MouseButton::PRIMARY && event.getClickCount() == 2)
                host_.command(Host::Command::CreateWanted, *id);
        });
        VBox::setVgrow(list_, Priority::ALWAYS);
        create_ = toolButton("Create the note", "Make the selected note and take its name off the list (Enter)", [this] {
            if (const auto id = selected())
                host_.command(Host::Command::CreateWanted, *id);
        });
        remove_ = toolButton("Remove", "Take the name off the list (Delete)", [this] {
            if (const auto id = selected())
                host_.command(Host::Command::RemoveWanted, *id);
        });
        const auto mark = [this] {
            create_->setDisable(!selected());
            remove_->setDisable(!selected());
        };
        list_->getSelectionModel()->selectedIndexProperty().addListener([mark](const auto&, const auto&, const auto&) { mark(); });
        mark();
        auto actions = std::make_shared<HBox>(2.0, create_, spring(), remove_);
        actions->getStyleClass().add("tree-bar");
        getChildren().addAll(std::vector<NodePtr>{line, hints_, heading, list_, actions});
    }

    WantedPanel::Order WantedPanel::order() const
    {
        const auto known = std::ranges::find(KEYS, host_.vault().store().setting(ORDER));
        return known == KEYS.end() ? Order::ByName : static_cast<Order>(known - KEYS.begin());
    }

    std::optional<Id> WantedPanel::selected() const
    {
        const int index = list_->getSelectionModel()->getSelectedIndex();
        return index >= 0 && index < list_->getItems().size() ? std::optional(list_->getItems().get(index)->id) : std::nullopt;
    }

    std::shared_ptr<ContextMenu> WantedPanel::menu()
    {
        const auto act = [this](Host::Command command) {
            return [this, command] {
                if (const auto id = selected())
                    host_.command(command, *id);
            };
        };
        auto menu = std::make_shared<ContextMenu>();
        menu->getItems().addAll(std::vector<MenuItemPtr>{menuItem("Create the note", act(Host::Command::CreateWanted)), menuItem("Create it below the note that is shown", act(Host::Command::CreateWantedBelow)),
                                                         menuItem("Notes with a link to it…", act(Host::Command::ShowWantedLinks)),
                                                         menuItem("Remove from the list", act(Host::Command::RemoveWanted))});
        return menu;
    }

    void WantedPanel::focusField()
    {
        field_->requestFocus();
        field_->selectAll();
    }

    void WantedPanel::add()
    {
        Store& store = host_.vault().store();
        const std::string name = trim(field_->getText());
        if (name.empty() || treeShown_() == 0)
            return;
        try
        {
            const bool added = store.addWanted(treeShown_(), name);
            field_->clear(); // shows the whole list again
            host_.showStatus(added ? "'" + name + "' is in the list of wanted notes." : "'" + name + "' was in the list of wanted notes already.");
        }
        catch (const std::exception& error)
        {
            host_.showStatus(error.what());
        }
        refresh();
    }

    void WantedPanel::showHints(const std::string& typed)
    {
        std::vector<NodePtr> rows;
        state_->setText("");
        if (!typed.empty())
        {
            Store& store = host_.vault().store();
            const auto same = store.notesNamed(treeShown_(), typed);
            const auto wanted = store.wantedNotes(treeShown_());
            if (!same.empty())
                state_->setText("There is a note of this name already.");
            else if (std::ranges::any_of(wanted, [&](const WantedNote& each) { return foldCase(each.title) == foldCase(typed); }))
                state_->setText("This name is in the list already.");
            const auto notes = store.quickFind(typed, MOST_HINTS, treeShown_());
            if (state_->getText().empty())
                state_->setText(notes.empty() ? "No note of this tree is called so." : "Notes of this tree with similar names:");
            rows.push_back(state_);
            for (const auto& note : notes)
            {
                auto name = std::make_shared<Button>(note.title);
                name->setMnemonicParsing(false);
                name->getStyleClass().add("link-button");
                name->setFocusTraversable(false);
                name->setTooltip(std::make_shared<Tooltip>("Open " + store.pathText(note.id)));
                name->setOnAction([this, id = note.id] { host_.openNote(id, false); });
                auto row = std::make_shared<HBox>(6.0, name);
                if (!note.alias.empty())
                    row->getChildren().add(styledLabel(note.alias, "dim small"));
                row->setAlignment(Pos::CENTER_LEFT);
                rows.push_back(row);
            }
        }
        hints_->getChildren().setAll(rows);
        hints_->setVisible(!rows.empty());
        hints_->setManaged(!rows.empty());
    }

    void WantedPanel::refresh()
    {
        const std::string typed = trim(field_->getText());
        showHints(typed);
        const auto before = selected();
        std::vector<WantedPtr> rows;
        int all = 0;
        for (const auto& wanted : host_.vault().store().wantedNotes(treeShown_()))
        {
            ++all;
            if (searchKey(wanted.title).find(searchKey(typed)) != std::string::npos)
                rows.push_back(std::make_shared<WantedNote>(wanted));
        }
        // They come by their names, and those of the same time stay so.
        const Order wish = order();
        order_->setText(NAMES[static_cast<std::size_t>(wish)]);
        if (wish != Order::ByName)
            std::ranges::stable_sort(rows, [wish](const WantedPtr& a, const WantedPtr& b) { return wish == Order::NewestFirst ? a->createdAt > b->createdAt : a->createdAt < b->createdAt; });
        list_->setPlaceholder(styledLabel(all == 0 ? "No note is wanted in this tree." : "No wanted note is called so.", "dim"));
        list_->getItems().setAll(rows);
        list_->getSelectionModel()->clearSelection();
        for (std::size_t i = 0; i < rows.size(); ++i)
            if (before && rows[i]->id == *before)
                list_->getSelectionModel()->select(static_cast<int>(i));
        const auto tree = host_.vault().store().tree(treeShown_());
        heading_->setText(tree ? "Wanted in " + tree->name + " (" + std::to_string(all) + ")" : "");
    }
}
