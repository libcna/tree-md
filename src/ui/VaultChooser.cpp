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
            case Kind::Unreleased: return "Of a version of Tree MD that was never released";
            case Kind::Newer: return "Of a newer version of Tree MD";
            case Kind::Foreign: return "Not a vault of Tree MD";
            case Kind::Ready: break;
            }
            return "Changed " + formatTime(state.changedAt);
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
        list_->setPrefSize(px(720), px(300));
        VBox::setVgrow(list_, Priority::ALWAYS);
        for (const auto& directory : known)
            list_->getItems().add(std::make_shared<Entry>(Entry{directory, Vault::look(directory)}));
        message_ = styledLabel("", "error-text");
        message_->setWrapText(true);
        message_->managedProperty().bind(message_->visibleProperty());

        auto other = std::make_shared<Button>("Open another folder…"), backup = std::make_shared<Button>("Restore a backup…");
        for (const auto& button : {open_, forget_, new_, other, backup})
            button->setMinWidth(Region::USE_PREF_SIZE);
        open_->setOnAction([this] { openSelected(true); });
        other->setOnAction([this] { openOther(); });
        new_->setOnAction([this] { makeNew(); });
        backup->setOnAction([this] { restore(); });
        forget_->setOnAction([this] {
            if (const auto entry = selected())
            {
                actions_.forget(entry->directory);
                list_->getItems().removeAt(list_->getSelectionModel()->getSelectedIndex());
                showSelected();
            }
        });
        auto buttons = std::make_shared<HBox>(8.0, new_, other, backup, forget_, spring(), open_);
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
        const fs::path usual = AppConfig::defaultVaultDirectory();
        std::error_code error;
        if (const auto directory = dialogs::askNewVault(window_, "New vault", "A folder of this name is made there. It holds the notes in one database, and their attachments.", "Make the vault",
                                                        fs::exists(usual, error) ? std::string() : usual.filename().string()))
            actions_.open(*directory);
    }

    void VaultChooser::restore()
    {
        if (const auto directory = dialogs::restoreVault(window_))
            actions_.open(*directory);
    }
}
