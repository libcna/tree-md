#include "ui/VaultChooser.hpp"

#include "core/Platform.hpp"
#include "ui/Dialogs.hpp"

namespace treemd::ui
{
    namespace
    {
        namespace fs = std::filesystem;

        std::string describe(const VaultState& state)
        {
            using Kind = VaultState::Kind;
            switch (state.kind)
            {
            case Kind::Missing: return "Not there now";
            case Kind::Older: return "Of an older version; opening upgrades it";
            case Kind::Newer: return "Of a newer version of Tree MD";
            case Kind::Foreign: return "Not a vault of Tree MD";
            case Kind::Ready: break;
            }
            return "Changed " + formatTime(state.changedAt);
        }

        /// Asks for the name and the place of a new vault until they can be used.
        std::optional<fs::path> askNewVault(stage::Window& window)
        {
            const ButtonType make("Make the vault", ButtonBar::ButtonData::OK_DONE);
            Dialog<ButtonType> dialog;
            dialog.initOwner(dialogs::owner(window));
            dialog.setTitle("New vault");
            dialog.setHeaderText("New vault");
            dialog.getDialogPane()->getButtonTypes().addAll(std::vector<ButtonType>{make, ButtonType::CANCEL});
            const fs::path usual = AppConfig::defaultVaultDirectory();
            std::error_code error;
            auto name = std::make_shared<TextField>(fs::exists(usual, error) ? std::string() : usual.filename().string());
            name->setPromptText("Name");
            auto place = std::make_shared<TextField>(usual.parent_path().string());
            place->setPrefColumnCount(34);
            HBox::setHgrow(place, Priority::ALWAYS);
            auto choose = std::make_shared<Button>("Choose…");
            choose->setMinWidth(Region::USE_PREF_SIZE);
            choose->setOnAction([&window, place] {
                if (const auto folder = dialogs::chooseFolder(window, "Where should the vault be?", place->getText()))
                    place->setText(folder->string());
            });
            auto wrong = styledLabel("", "error-text");
            wrong->setWrapText(true);
            wrong->setPrefWidth(px(460));
            auto text = std::make_shared<Label>("A folder of this name is made there. It holds the notes in one database, and their attachments.");
            text->setWrapText(true);
            text->setPrefWidth(px(460));
            auto placeLine = std::make_shared<HBox>(6.0, place, choose);
            placeLine->setAlignment(Pos::CENTER_LEFT);
            dialog.getDialogPane()->setContent(std::make_shared<VBox>(8.0, text, std::make_shared<Label>("Name"), name, std::make_shared<Label>("Place"), placeLine, wrong));
            std::optional<fs::path> made;
            dialog.getDialogPane()->lookupButton(make)->addEventFilter(event::ActionEvent::ACTION, [&](event::ActionEvent& event) {
                const std::string wanted = trim(name->getText());
                const fs::path folder = trim(place->getText());
                std::string problem;
                std::error_code failure;
                if (wanted.empty())
                    problem = "The vault needs a name.";
                else if (sanitizeFileName(wanted) != wanted)
                    problem = "A folder cannot have this name.";
                else if (!folder.is_absolute())
                    problem = "The place has to be a whole path.";
                else if (Vault::exists(folder / wanted))
                    problem = "There is a vault of this name already.";
                else if (fs::exists(folder / wanted, failure) && !(fs::is_directory(folder / wanted, failure) && fs::is_empty(folder / wanted, failure)))
                    problem = "There is a folder or a file of this name already, and it is not empty.";
                if (problem.empty())
                {
                    made = folder / wanted;
                    return;
                }
                wrong->setText(problem);
                name->requestFocus();
                event.consume();
            });
            dialog.setOnShown([name](DialogEvent&) { application::Platform::runLater([name] { name->requestFocus(); }); });
            (void)dialogs::wait(dialog);
            return made;
        }
    }

    class VaultChooser::Cell : public ListCell<EntryPtr>
    {
    public:
        Cell()
        {
            name_->setStyle("-fx-font-weight: bold;");
            state_->getStyleClass().addAll("dim", "small");
            state_->setMinWidth(Region::USE_PREF_SIZE);
            path_->getStyleClass().addAll("dim", "small");
            path_->setTextOverrun(scene::control::OverrunStyle::CENTER_ELLIPSIS);
            auto line = std::make_shared<HBox>(8.0, name_, spring(), state_);
            line->setAlignment(Pos::CENTER_LEFT);
            box_->getChildren().addAll(std::vector<NodePtr>{line, path_});
            box_->setPadding(Insets(px(4), px(4), px(4), px(4)));
            setPrefWidth(0);
            // What the cell shows is as wide as its content otherwise, and the state would not be at the right.
            widthProperty().addListener([this](const auto&, const double&, const double& width) { box_->setPrefWidth(std::max(0.0, width - getInsets().getLeft() - getInsets().getRight())); });
        }

    protected:
        void updateItem(const EntryPtr& entry, bool empty) override
        {
            ListCell::updateItem(entry, empty);
            setGraphic(empty || !entry ? nullptr : NodePtr(box_));
            if (empty || !entry)
                return;
            name_->setText(entry->directory.filename().string());
            state_->setText(describe(entry->state));
            path_->setText(entry->directory.string());
        }

    private:
        std::shared_ptr<Label> name_ = std::make_shared<Label>(), state_ = std::make_shared<Label>(), path_ = std::make_shared<Label>();
        std::shared_ptr<VBox> box_ = std::make_shared<VBox>(1.0);
    };

    VaultChooser::VaultChooser(stage::Window& window, const std::vector<fs::path>& known, Actions actions) : window_(window), actions_(std::move(actions))
    {
        setSpacing(px(10));
        list_->setCellFactory([](auto&) { return std::make_shared<Cell>(); });
        auto nothing = styledLabel("There is no vault yet. Make a new one, or open the folder of one that you have.", "dim");
        nothing->setWrapText(true);
        nothing->setPadding(Insets(px(20)));
        list_->setPlaceholder(nothing);
        list_->setPrefSize(px(620), px(300));
        VBox::setVgrow(list_, Priority::ALWAYS);
        for (const auto& directory : known)
            list_->getItems().add(std::make_shared<Entry>(Entry{directory, Vault::look(directory)}));
        message_ = styledLabel("", "error-text");
        message_->setWrapText(true);
        message_->managedProperty().bind(message_->visibleProperty());

        auto other = std::make_shared<Button>("Open another folder…");
        for (const auto& button : {open_, forget_, new_, other})
            button->setMinWidth(Region::USE_PREF_SIZE);
        open_->setOnAction([this] { openSelected(true); });
        other->setOnAction([this] { openOther(); });
        new_->setOnAction([this] { makeNew(); });
        forget_->setOnAction([this] {
            if (const auto entry = selected())
            {
                actions_.forget(entry->directory);
                list_->getItems().removeAt(list_->getSelectionModel()->getSelectedIndex());
                showSelected();
            }
        });
        auto buttons = std::make_shared<HBox>(8.0, new_, other, forget_, spring(), open_);
        buttons->setAlignment(Pos::CENTER_LEFT);
        getChildren().addAll(std::vector<NodePtr>{list_, message_, buttons});

        list_->getSelectionModel()->selectedIndexProperty().addListener([this](const auto&, const int&, const int&) { showSelected(); });
        list_->setOnMouseClicked([this](MouseEvent& event) {
            if (event.getButton() == MouseButton::PRIMARY && event.getClickCount() == 2)
                openSelected(false);
        });
        list_->addEventFilter(KeyEvent::KEY_PRESSED, [this](KeyEvent& event) {
            if (event.getCode() != KeyCode::ENTER)
                return;
            openSelected(false);
            event.consume();
        });
        if (!known.empty())
            list_->getSelectionModel()->select(0);
        showSelected();
    }

    void VaultChooser::focus()
    {
        if (list_->getItems().isEmpty())
            new_->requestFocus();
        else
            list_->requestFocus();
    }

    VaultChooser::EntryPtr VaultChooser::selected() const
    {
        const int index = list_->getSelectionModel()->getSelectedIndex();
        return index >= 0 && index < list_->getItems().size() ? list_->getItems().get(index) : nullptr;
    }

    void VaultChooser::showSelected()
    {
        const auto entry = selected();
        say("");
        forget_->setDisable(!entry);
        open_->setDisable(!entry || !entry->state.canBeOpened());
        open_->setText(entry && entry->state.kind == VaultState::Kind::Older ? "Upgrade and open" : "Open");
    }

    void VaultChooser::say(const std::string& text)
    {
        message_->setText(text);
        message_->setVisible(!text.empty());
    }

    void VaultChooser::openSelected(bool upgrade)
    {
        const auto entry = selected();
        if (!entry)
            return;
        // The disk may have gone or come since the list was made.
        entry->state = Vault::look(entry->directory);
        list_->refresh();
        showSelected();
        if (entry->state.kind == VaultState::Kind::Older && !upgrade)
        {
            // Not by a double click or the enter key, which are quickly done.
            say("Older versions of Tree MD cannot open this vault any more after it is upgraded. Press the button to do it.");
            open_->requestFocus();
        }
        else if (entry->state.canBeOpened())
            actions_.open(entry->directory);
        else
            say(entry->directory.string() + ": " + describe(entry->state) + ".");
    }

    void VaultChooser::openOther()
    {
        const auto entry = selected();
        const auto directory = dialogs::chooseFolder(window_, "Which folder is the vault?", entry ? entry->directory.parent_path() : AppConfig::defaultVaultDirectory().parent_path());
        if (!directory)
            return;
        // It is only put into the list, where it says what opening would do.
        const VaultState state = Vault::look(*directory);
        if (state.kind == VaultState::Kind::Missing)
        {
            say("There is no vault in " + directory->string() + ".");
            return;
        }
        auto& items = list_->getItems();
        int index = 0;
        while (index < items.size() && items.get(index)->directory != *directory)
            ++index;
        if (index == items.size())
            items.add(index = 0, std::make_shared<Entry>(Entry{*directory, state}));
        list_->getSelectionModel()->clearSelection();
        list_->getSelectionModel()->select(index);
        list_->scrollTo(index);
        showSelected();
        if (state.kind == VaultState::Kind::Ready)
            actions_.open(*directory);
    }

    void VaultChooser::makeNew()
    {
        if (const auto directory = askNewVault(window_))
            actions_.open(*directory);
    }
}
