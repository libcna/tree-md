#include "ui/NoteTree.hpp"

#include "ui/NoteLook.hpp"

namespace treemd::ui
{
    namespace
    {
        using scene::input::DataFormat;
        using scene::input::DragEvent;
        using scene::input::TransferMode;

        const DataFormat& noteFormat()
        {
            static const DataFormat format("application/x-tree-md-note");
            return format;
        }

        class NoteCell : public TreeCell<NoteTree::NotePtr>
        {
        public:
            NoteCell(Host& host, NoteTree& tree)
            {
                setOnDragDetected([this, &host](MouseEvent& event) {
                    if (isEmpty() || !getItem())
                        return;
                    scene::input::ClipboardContent content;
                    content.put(noteFormat(), getItem()->id);
                    content.putString(host.vault().store().linkTo(getItem()->id));
                    startDragAndDrop(TransferMode::MOVE).setContent(content);
                    event.consume();
                });
                setOnDragOver([this](DragEvent& event) {
                    const Id moved = dragged(event);
                    if (moved == 0 || isEmpty() || !getItem() || getItem()->id == moved)
                        return;
                    event.acceptTransferModes(TransferMode::MOVE);
                    const auto where = place(event);
                    setStyle(where == NoteTree::Drop::Into     ? "-fx-background-color: -tm-target;"
                             : where == NoteTree::Drop::Before ? "-fx-background-color: -tm-link, -fx-control-inner-background; -fx-background-insets: 0, 2 0 0 0;"
                                                               : "-fx-background-color: -tm-link, -fx-control-inner-background; -fx-background-insets: 0, 0 0 2 0;");
                    event.consume();
                });
                setOnDragExited([this](DragEvent&) { setStyle(""); });
                setOnDragDropped([this, &tree](DragEvent& event) {
                    const Id moved = dragged(event);
                    if (moved == 0 || isEmpty() || !getItem())
                        return;
                    setStyle("");
                    tree.drop(moved, getItem()->id, place(event));
                    event.setDropCompleted(true);
                    event.consume();
                });

                // Before the tree view selects the row: this click opens another tab and leaves the selection alone.
                addEventFilter(MouseEvent::MOUSE_PRESSED, [this, &host, &tree](MouseEvent& event) {
                    const auto& note = getItem();
                    if (isEmpty() || !note)
                        return;
                    if (event.getButton() == MouseButton::SECONDARY)
                    {
                        // Selecting would open the note in the present tab, which is not what the menu is asked for.
                        event.consume();
                        tree.pointAt(note->id, shared_from_this());
                        return;
                    }
                    if (event.getButton() == MouseButton::MIDDLE || (event.getButton() == MouseButton::PRIMARY && event.isControlDown()))
                    {
                        event.consume();
                        host.command(Host::Command::OpenInNewTab, note->id);
                    }
                });
            }

        protected:
            void updateItem(const NoteTree::NotePtr& note, bool empty) override
            {
                TreeCell::updateItem(note, empty);
                setText(empty || !note ? std::string() : std::string(note->favorite ? "★ " : "") + (note->isEncrypted ? "🔑 " : "") + note->title);
                if (empty || !note)
                    return setGraphic(nullptr);
                setGraphic(nullptr); // the lock may be a part of it
                NodePtr mark = noteMark(note->icon, note->color);
                if (mark && note->isProtected)
                {
                    auto both = std::make_shared<HBox>(4.0, lock_, mark);
                    both->setAlignment(Pos::CENTER);
                    mark = both;
                }
                setGraphic(mark ? mark : note->isProtected ? NodePtr(lock_) : nullptr);
            }

        private:
            static Id dragged(const DragEvent& event)
            {
                const auto& board = event.getDragboard();
                const std::any content = board.hasContent(noteFormat()) ? board.getContent(noteFormat()) : std::any();
                const auto* id = std::any_cast<Id>(&content);
                return id != nullptr ? *id : 0;
            }
            [[nodiscard]] NoteTree::Drop place(const DragEvent& event) const
            {
                const double at = event.getY() / std::max(1.0, getHeight());
                return at < 0.28 ? NoteTree::Drop::Before : at > 0.72 ? NoteTree::Drop::Behind : NoteTree::Drop::Into;
            }
            std::shared_ptr<Region> lock_ = lockIcon();
        };

        std::shared_ptr<MenuItem> menuItem(const std::string& text, std::function<void()> action, const char* keys = nullptr)
        {
            auto item = std::make_shared<MenuItem>(text);
            item->setMnemonicParsing(false);
            item->setOnAction([action = std::move(action)] { action(); });
            if (keys != nullptr)
                item->setAccelerator(KeyCombination::valueOf(keys));
            return item;
        }
    }

    NoteTree::NoteTree(Host& host) : host_(host)
    {
        getStyleClass().add("side-bar");
        treeButton_ = std::make_shared<MenuButton>("Tree");
        treeButton_->setMnemonicParsing(false);
        treeButton_->setMaxWidth(Region::MAX_VALUE);
        treeButton_->setTooltip(std::make_shared<Tooltip>("Choose the tree whose notes are shown; make, rename and delete trees"));
        HBox::setHgrow(treeButton_, Priority::ALWAYS);
        auto top = std::make_shared<HBox>(2.0, treeButton_, toolButton("▦", "The sheets of this tree: tables with formulas and charts (Shift+F4)", [this] { host_.command(Host::Command::Sheets, treeId_); }),
                                          toolButton("+", "New note behind the selected one (Ctrl+N)", [this] { host_.command(Host::Command::NewSibling); }),
                                          toolButton("+↳", "New note below the selected one (Ctrl+Shift+N)", [this] { host_.command(Host::Command::NewChild); }));
        top->getStyleClass().add("side-tools");
        top->setAlignment(Pos::CENTER_LEFT);

        view_ = std::make_shared<TreeView<NotePtr>>();
        view_->setShowRoot(false);
        view_->setCellFactory([this](auto&) { return std::make_shared<NoteCell>(host_, *this); });
        view_->setContextMenu(noteMenu());
        VBox::setVgrow(view_, Priority::ALWAYS);
        view_->getSelectionModel()->selectedItemProperty().addListener([this](const auto&, const Item&, const Item& item) {
            if (!syncing_ && item && item->getValue())
                host_.openNote(item->getValue()->id, false);
        });
        view_->addEventFilter(KeyEvent::KEY_PRESSED, [this](KeyEvent& event) {
            const auto note = selected();
            if (!note || event.isShortcutDown() || event.isAltDown())
                return;
            if (event.getCode() == KeyCode::F2 && !event.isShiftDown())
                host_.command(Host::Command::Rename, *note);
            else if (event.getCode() == KeyCode::DELETE)
                host_.command(Host::Command::Trash, *note);
            else if (event.getCode() == KeyCode::ENTER)
                host_.openNote(*note, false);
            else
                return;
            event.consume();
        });

        const auto act = [this](Host::Command command) {
            return [this, command] {
                if (const auto note = selected())
                    host_.command(command, *note);
            };
        };
        auto bottom = std::make_shared<HBox>(2.0, toolButton("▲", "Move the note up among its siblings (Alt+Up)", act(Host::Command::MoveUp)),
                                             toolButton("▼", "Move the note down among its siblings (Alt+Down)", act(Host::Command::MoveDown)),
                                             toolButton("◀", "Move the note one level up, behind its parent (Alt+Left)", act(Host::Command::Outdent)),
                                             toolButton("▶", "Move the note below the sibling before it (Alt+Right)", act(Host::Command::Indent)), spring(),
                                             toolButton("Delete", "Move the note and the notes below it to the trash", act(Host::Command::Trash)));
        bottom->getStyleClass().add("side-tools");
        bottom->setAlignment(Pos::CENTER_LEFT);
        getChildren().addAll(std::vector<NodePtr>{top, view_, bottom});
    }

    void NoteTree::pointAt(Id noteId, const std::shared_ptr<Node>& cell)
    {
        if (const auto before = pointedCell_.lock())
            before->setStyle("");
        pointed_ = noteId;
        pointedCell_ = cell;
        cell->setStyle("-fx-background-color: -tm-target;");
    }

    std::shared_ptr<ContextMenu> NoteTree::noteMenu()
    {
        const auto act = [this](Host::Command command) {
            return [this, command] {
                if (menuNote_)
                    host_.command(command, *menuNote_);
            };
        };
        auto menu = std::make_shared<ContextMenu>();
        auto protect = menuItem("Protect", act(Host::Command::ToggleProtected));
        menu->setOnShowing([this, protect](stage::WindowEvent&) {
            menuNote_ = pointed_ ? pointed_ : selected(); // the key for the menu means the selected note
            pointed_.reset();
            const auto note = menuNote_ ? host_.vault().store().info(*menuNote_) : std::nullopt;
            protect->setText(note && note->isProtected ? "Unprotect" : "Protect");
        });
        menu->setOnHidden([this](stage::WindowEvent&) {
            if (const auto cell = pointedCell_.lock())
                cell->setStyle("");
            pointedCell_.reset();
        });
        menu->getItems().addAll(std::vector<std::shared_ptr<MenuItem>>{
            menuItem("Open in a new tab", act(Host::Command::OpenInNewTab)), menuItem("Open beside the note that is shown", act(Host::Command::OpenBeside)), std::make_shared<SeparatorMenuItem>(),
            menuItem("New note below this one", act(Host::Command::NewChild)), menuItem("New note behind this one", act(Host::Command::NewSibling)),
            std::make_shared<SeparatorMenuItem>(), menuItem("Rename", act(Host::Command::Rename)), menuItem("Duplicate…", act(Host::Command::Duplicate)), menuItem("Icon and colour…", act(Host::Command::Appearance)), menuItem("Favourite", act(Host::Command::ToggleFavorite)),
            menuItem("Export as web pages…", act(Host::Command::ExportWeb)), menuItem("Export as markdown files…", act(Host::Command::ExportMarkdown)), menuItem("History…", act(Host::Command::History)), protect,
            menuItem("Copy link", act(Host::Command::CopyLink)), menuItem("New task…", act(Host::Command::NewTask)), menuItem("Remind me…", act(Host::Command::NewReminder)), std::make_shared<SeparatorMenuItem>(), menuItem("Move up", act(Host::Command::MoveUp)),
            menuItem("Move down", act(Host::Command::MoveDown)), menuItem("Move one level up", act(Host::Command::Outdent)),
            menuItem("Move below the note before", act(Host::Command::Indent)), menuItem("Move to…", act(Host::Command::MoveTo)), std::make_shared<SeparatorMenuItem>(),
            menuItem("Delete", act(Host::Command::Trash))});
        return menu;
    }

    void NoteTree::drop(Id moved, Id target, Drop where)
    {
        Store& store = host_.vault().store();
        const auto to = store.info(target);
        if (!to || moved == target)
            return;
        try
        {
            if (where == Drop::Into)
            {
                store.moveNote(moved, to->treeId, to->id);
                store.setExpanded(to->id, true);
            }
            else
            {
                auto siblings = store.children(to->treeId, to->parentId);
                std::erase_if(siblings, [moved](const NoteInfo& each) { return each.id == moved; });
                const auto at = std::ranges::find_if(siblings, [target](const NoteInfo& each) { return each.id == target; });
                store.moveNote(moved, to->treeId, to->parentId, static_cast<int>(at - siblings.begin()) + (where == Drop::Behind ? 1 : 0));
            }
            host_.notesChanged();
        }
        catch (const std::exception& error)
        {
            host_.showStatus(error.what());
        }
    }

    void NoteTree::reload()
    {
        const auto trees = host_.vault().store().trees();
        if (std::ranges::none_of(trees, [this](const Tree& tree) { return tree.id == treeId_; }))
            treeId_ = trees.empty() ? 0 : trees.front().id;
        rebuildTreeMenu();
        rebuildNotes();
        if (onTreeShown_)
            onTreeShown_();
    }

    void NoteTree::showTree(Id treeId)
    {
        if (treeId == treeId_)
            return;
        treeId_ = treeId;
        reload();
    }

    void NoteTree::rebuildTreeMenu()
    {
        std::vector<std::shared_ptr<MenuItem>> items;
        std::string current = "No tree";
        for (const auto& tree : host_.vault().store().trees())
        {
            if (tree.id == treeId_)
                current = tree.name;
            items.push_back(menuItem((tree.id == treeId_ ? "● " : "    ") + tree.name, [this, id = tree.id] {
                showTree(id);
                host_.notesChanged();
            }));
        }
        items.push_back(std::make_shared<SeparatorMenuItem>());
        items.push_back(menuItem("Sheets of this tree", [this] { host_.command(Host::Command::Sheets, treeId_); }));
        items.push_back(std::make_shared<SeparatorMenuItem>());
        items.push_back(menuItem("New tree…", [this] { host_.command(Host::Command::NewTree); }));
        items.push_back(menuItem("Rename this tree…", [this] { host_.command(Host::Command::RenameTree, treeId_); }));
        items.push_back(menuItem("Move this tree up", [this] { host_.command(Host::Command::MoveTreeUp, treeId_); }));
        items.push_back(menuItem("Move this tree down", [this] { host_.command(Host::Command::MoveTreeDown, treeId_); }));
        items.push_back(menuItem("Delete this tree…", [this] { host_.command(Host::Command::DeleteTree, treeId_); }));
        treeButton_->getItems().setAll(items);
        treeButton_->setText(current);
    }

    void NoteTree::rebuildNotes()
    {
        std::vector<NoteInfo> notes = host_.vault().store().treeNotes(treeId_);
        // Where the notes are the same ones at the same places, only what the rows show is changed, so that the view
        // stays where it is scrolled to.
        std::vector<std::pair<Id, Id>> places;
        for (const auto& note : notes)
            places.emplace_back(note.id, note.parentId.value_or(0));
        if (view_->getRoot() && places == places_)
        {
            syncing_ = true;
            for (auto& note : notes)
            {
                const auto& item = items_.at(note.id);
                if (item->isExpanded() != note.expanded && note.childCount > 0)
                    item->setExpanded(note.expanded);
                if (item->getValue()->title != note.title || item->getValue()->favorite != note.favorite || item->getValue()->isProtected != note.isProtected || item->getValue()->isEncrypted != note.isEncrypted || item->getValue()->icon != note.icon || item->getValue()->color != note.color)
                    item->setValue(std::make_shared<NoteInfo>(std::move(note)));
            }
            syncing_ = false;
            return;
        }
        places_ = std::move(places);
        const auto keep = selected();
        syncing_ = true;
        watched_.clear();
        items_.clear();
        auto root = std::make_shared<TreeItem<NotePtr>>(nullptr);
        std::map<Id, std::vector<NotePtr>> children; // by parent; 0 for the roots
        for (auto& note : notes)
            children[note.parentId.value_or(0)].push_back(std::make_shared<NoteInfo>(std::move(note)));
        const std::function<void(const Item&, Id)> fill = [&](const Item& parent, Id parentId) {
            const auto found = children.find(parentId);
            if (found == children.end())
                return;
            for (const auto& note : found->second)
            {
                auto item = std::make_shared<TreeItem<NotePtr>>(note);
                items_[note->id] = item;
                parent->getChildren().add(item);
                fill(item, note->id);
                item->setExpanded(note->expanded);
                watched_.emplace_back(item->expandedProperty().addListener([this, id = note->id](const auto&, const bool&, const bool& expanded) {
                    if (!syncing_)
                        host_.vault().store().setExpanded(id, expanded);
                }));
            }
        };
        fill(root, 0);
        root->setExpanded(true);
        view_->setRoot(root);
        syncing_ = false;
        // Not a note of the tree that was shown before: selecting it would bring that tree back.
        if (keep && items_.contains(*keep))
            select(keep);
    }

    void NoteTree::select(std::optional<Id> noteId)
    {
        if (noteId)
        {
            if (const auto note = host_.vault().store().info(*noteId); note && !note->deleted && note->treeId != treeId_)
            {
                treeId_ = note->treeId;
                rebuildTreeMenu();
                rebuildNotes();
            }
        }
        syncing_ = true;
        const auto found = noteId ? items_.find(*noteId) : items_.end();
        if (found == items_.end())
            view_->getSelectionModel()->clearSelection();
        else if (view_->getSelectionModel()->getSelectedItem() != found->second)
        {
            // Selecting expands what is above the note; that is not remembered as the user's wish.
            view_->getSelectionModel()->select(found->second);
            if (const int row = view_->getRow(found->second); row >= 0)
                view_->scrollTo(row);
        }
        syncing_ = false;
    }

    std::optional<Id> NoteTree::selected() const
    {
        const auto item = view_->getSelectionModel()->getSelectedItem();
        return item && item->getValue() ? std::optional(item->getValue()->id) : std::nullopt;
    }
}
