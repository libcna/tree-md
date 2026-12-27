#include "ui/Dialogs.hpp"

#include "core/Templates.hpp"

#include <set>

namespace treemd::ui::dialogs
{
    namespace
    {
        std::vector<DialogPane*>& scopes()
        {
            static std::vector<DialogPane*> open;
            return open;
        }

        struct Pick
        {
            std::string title, detail;
            Id noteId = 0;
            Destination destination;
        };
        using PickPtr = std::shared_ptr<Pick>;

        class PickCell : public ListCell<PickPtr>
        {
        public:
            PickCell()
            {
                setPrefWidth(0); // as wide as the list; a long path is cut
                detail_->getStyleClass().addAll("dim", "small");
                box_->getChildren().addAll(std::vector<NodePtr>{title_, detail_});
            }

        protected:
            void updateItem(const PickPtr& pick, bool empty) override
            {
                ListCell::updateItem(pick, empty);
                if (empty || !pick)
                {
                    setGraphic(nullptr);
                    return;
                }
                title_->setText(pick->title);
                detail_->setText(pick->detail);
                detail_->setVisible(!pick->detail.empty());
                detail_->setManaged(!pick->detail.empty());
                setGraphic(box_);
            }

        private:
            std::shared_ptr<Label> title_ = std::make_shared<Label>(), detail_ = std::make_shared<Label>();
            std::shared_ptr<VBox> box_ = std::make_shared<VBox>(1.0);
        };

        std::shared_ptr<ListView<PickPtr>> pickList()
        {
            auto list = std::make_shared<ListView<PickPtr>>();
            list->setCellFactory([](auto&) { return std::make_shared<PickCell>(); });
            list->setPlaceholder(styledLabel("Nothing found", "dim"));
            list->setPrefSize(px(520), px(320));
            return list;
        }

        /// The path of a note without the note itself.
        std::string place(Host& host, const NoteInfo& note)
        {
            std::string path = host.vault().store().pathText(note.id);
            const std::string tail = " / " + note.title;
            if (path.size() >= tail.size() && path.compare(path.size() - tail.size(), tail.size(), tail) == 0)
                path.erase(path.size() - tail.size());
            return path;
        }

        /// A dialog with a field and a list that shows what @p find gives for the text of the field.
        PickPtr pick(Host& host, const std::string& title, const std::string& header, const std::string& action, const std::function<std::vector<PickPtr>(const std::string&)>& find, bool searchable)
        {
            Dialog<PickPtr> dialog;
            dialog.initOwner(owner(host));
            dialog.setTitle(title);
            dialog.setHeaderText(header);
            dialog.setResizable(true);
            const ButtonType accept(action, ButtonBar::ButtonData::OK_DONE);
            dialog.getDialogPane()->getButtonTypes().addAll(std::vector<ButtonType>{accept, ButtonType::CANCEL});

            auto field = std::make_shared<TextField>();
            field->setPromptText("Type a part of the title");
            auto list = pickList();
            const auto update = [list = list.get(), find](const std::string& text) {
                list->getItems().setAll(find(text));
                if (!list->getItems().isEmpty())
                {
                    list->getSelectionModel()->select(0);
                    list->scrollTo(0);
                }
            };
            update("");
            field->textProperty().addListener([update](const auto&, const std::string&, const std::string& text) { update(text); });
            // The arrow keys move the selection while the field keeps the focus.
            field->addEventFilter(KeyEvent::KEY_PRESSED, [list = list.get()](KeyEvent& event) {
                const int step = event.getCode() == KeyCode::DOWN ? 1 : event.getCode() == KeyCode::UP ? -1 : event.getCode() == KeyCode::PAGE_DOWN ? 8 : event.getCode() == KeyCode::PAGE_UP ? -8 : 0;
                if (step == 0 || list->getItems().isEmpty())
                    return;
                const int index = std::clamp(list->getSelectionModel()->getSelectedIndex() + step, 0, list->getItems().size() - 1);
                list->getSelectionModel()->select(index);
                list->scrollTo(index);
                event.consume();
            });
            const auto selected = [list = list.get()]() -> std::optional<PickPtr> {
                const int index = list->getSelectionModel()->getSelectedIndex();
                return index >= 0 && index < list->getItems().size() ? std::optional(list->getItems().get(index)) : std::nullopt;
            };
            list->setOnMouseClicked([&dialog, selected](MouseEvent& event) {
                if (event.getButton() == MouseButton::PRIMARY && event.getClickCount() == 2)
                    if (const auto item = selected())
                        dialog.setResult(item);
            });
            dialog.setResultConverter([accept, selected](const std::optional<ButtonType>& button) -> std::optional<PickPtr> { return button == accept ? selected() : std::nullopt; });

            auto content = std::make_shared<VBox>(6.0);
            if (searchable)
                content->getChildren().add(field);
            content->getChildren().add(list);
            VBox::setVgrow(list, Priority::ALWAYS);
            dialog.getDialogPane()->setContent(content);
            NodePtr first = searchable ? NodePtr(field) : NodePtr(list);
            dialog.setOnShown([first](DialogEvent&) { application::Platform::runLater([first] { first->requestFocus(); }); });
            return wait(dialog).value_or(nullptr);
        }
    }

    Scope::Scope(DialogPane* pane) { scopes().push_back(pane); }
    Scope::~Scope() { scopes().pop_back(); }

    bool isOpen() { return !scopes().empty(); }

    stage::Window* owner(Host& host) { return owner(static_cast<stage::Window&>(host.stage())); }

    stage::Window* owner(stage::Window& window)
    {
        for (auto pane = scopes().rbegin(); pane != scopes().rend(); ++pane)
            if (*pane != nullptr && (*pane)->getScene() != nullptr && (*pane)->getScene()->getWindow() != nullptr)
                return (*pane)->getScene()->getWindow();
        return &window;
    }

    std::optional<Id> quickOpen(Host& host, const std::string& header)
    {
        const auto chosen = pick(host, "Notes", header, "Choose", [&host](const std::string& text) {
            std::vector<PickPtr> picks;
            for (const auto& note : host.vault().store().quickFind(text, 60))
                picks.push_back(std::make_shared<Pick>(Pick{note.alias.empty() ? note.title : note.title + "  (" + note.alias + ")", place(host, note), note.id, {}}));
            return picks;
        }, true);
        return chosen ? std::optional(chosen->noteId) : std::nullopt;
    }

    std::optional<Id> chooseRecent(Host& host, const std::vector<NoteInfo>& notes)
    {
        const auto chosen = pick(host, "Recently opened", "Which note do you want to go back to?", "Open", [&](const std::string& text) {
            std::vector<PickPtr> picks;
            for (const auto& note : notes)
                if (searchKey(note.title).find(searchKey(trim(text))) != std::string::npos)
                    picks.push_back(std::make_shared<Pick>(Pick{note.title, place(host, note), note.id, {}}));
            return picks;
        }, true);
        return chosen ? std::optional(chosen->noteId) : std::nullopt;
    }

    std::optional<std::size_t> chooseHeading(Host& host, const std::vector<md::Heading>& headings)
    {
        const auto chosen = pick(host, "Contents", "Which heading do you want to go to?", "Go", [&](const std::string& text) {
            std::vector<PickPtr> picks;
            for (std::size_t i = 0; i < headings.size(); ++i)
                if (searchKey(headings[i].text).find(searchKey(trim(text))) != std::string::npos)
                    picks.push_back(std::make_shared<Pick>(Pick{std::string(static_cast<std::size_t>(headings[i].level - 1) * 4, ' ') + headings[i].text, "H" + std::to_string(headings[i].level), static_cast<Id>(i), {}}));
            return picks;
        }, true);
        return chosen ? std::optional(static_cast<std::size_t>(chosen->noteId)) : std::nullopt;
    }

    std::optional<TemplateChoice> chooseTemplate(Host& host)
    {
        const auto templates = host.vault().store().notesWithTag(TEMPLATE_TAG);
        if (templates.empty())
        {
            Alert alert(Alert::AlertType::INFORMATION, "Give a note the tag 'template', and new notes can be made of it. {{date}}, {{time}}, {{weekday}} and {{title}} in it are filled in, and the caret goes to {{cursor}}. "
                                                       "A template with the title 'Daily note' is used for daily notes.");
            alert.initOwner(owner(host));
            alert.setTitle(APP_NAME);
            alert.setHeaderText("There is no template yet.");
            (void)wait(alert);
            return std::nullopt;
        }
        const auto chosen = pick(host, "Template", "Which template should the new note be made of?", "Next", [&](const std::string& text) {
            std::vector<PickPtr> picks;
            for (const auto& note : templates)
                if (searchKey(note.title).find(searchKey(trim(text))) != std::string::npos)
                    picks.push_back(std::make_shared<Pick>(Pick{note.title, place(host, note), note.id, {}}));
            return picks;
        }, true);
        if (!chosen)
            return std::nullopt;
        const auto title = askText(host, "New note of the template '" + chosen->title + "'", "Title:");
        return title ? std::optional(TemplateChoice{chosen->noteId, *title}) : std::nullopt;
    }

    std::optional<Id> chooseAmong(Host& host, const std::string& question, const std::vector<NoteInfo>& notes)
    {
        const auto chosen = pick(host, "Which note?", question, "Open", [&](const std::string&) {
            std::vector<PickPtr> picks;
            for (const auto& note : notes)
                picks.push_back(std::make_shared<Pick>(Pick{host.vault().store().pathText(note.id), "Changed " + formatTime(note.updatedAt), note.id, {}}));
            return picks;
        }, false);
        return chosen ? std::optional(chosen->noteId) : std::nullopt;
    }

    std::optional<CopyChoice> askCopy(Host& host, const NoteInfo& note)
    {
        Dialog<ButtonType> dialog;
        dialog.initOwner(owner(host));
        dialog.setTitle(APP_NAME);
        dialog.setHeaderText("Duplicate '" + note.title + "'");
        const ButtonType accept("Duplicate", ButtonBar::ButtonData::OK_DONE);
        dialog.getDialogPane()->getButtonTypes().addAll(std::vector<ButtonType>{accept, ButtonType::CANCEL});
        auto title = std::make_shared<TextField>(titleOfCopy(host.vault().store(), note));
        title->setPromptText("Title");
        title->setPrefWidth(px(400));
        HBox::setHgrow(title, Priority::ALWAYS);
        auto label = std::make_shared<Label>("Title:");
        label->setMinWidth(Region::USE_PREF_SIZE);
        auto line = std::make_shared<HBox>(8.0, label, title);
        line->setAlignment(Pos::CENTER_LEFT);
        auto details = std::make_shared<CheckBox>("Also its tags, properties and sources");
        auto text = styledLabel("The new note has the same text and the files that the text shows or links to.", "dim small");
        dialog.getDialogPane()->setContent(std::make_shared<VBox>(8.0, line, details, text));
        if (const auto button = dialog.getDialogPane()->lookupButton(accept))
            title->textProperty().addListener([button = button.get()](const auto&, const std::string&, const std::string& now) { button->setDisable(trim(now).empty()); });
        dialog.setOnShown([title](DialogEvent&) {
            application::Platform::runLater([title] {
                title->requestFocus();
                title->selectAll();
            });
        });
        if (wait(dialog) != accept || trim(title->getText()).empty())
            return std::nullopt;
        return CopyChoice{trim(title->getText()), details->isSelected()};
    }

    std::optional<Destination> chooseDestination(Host& host, const NoteInfo& moved)
    {
        // All trees, each followed by its notes in the order of the tree, without the note that moves and what is below it.
        std::vector<PickPtr> all;
        Store& store = host.vault().store();
        for (const auto& tree : store.trees())
        {
            all.push_back(std::make_shared<Pick>(Pick{tree.name, "Tree, at the top level", 0, {tree.id, std::nullopt}}));
            const std::function<void(std::optional<Id>, const std::string&)> add = [&](std::optional<Id> parent, const std::string& path) {
                for (const auto& note : store.children(tree.id, parent))
                {
                    if (note.id == moved.id)
                        continue;
                    all.push_back(std::make_shared<Pick>(Pick{note.title, path, note.id, {tree.id, note.id}}));
                    if (note.childCount > 0)
                        add(note.id, path + " / " + note.title);
                }
            };
            add(std::nullopt, tree.name);
        }
        const auto chosen = pick(host, "Move a note", "Where should '" + moved.title + "' go? It becomes the last note there.", "Move", [&all](const std::string& text) {
            const std::string wanted = searchKey(trim(text));
            std::vector<PickPtr> picks;
            for (const auto& each : all)
                if (wanted.empty() || searchKey(each->title).find(wanted) != std::string::npos)
                    picks.push_back(each);
            return picks;
        }, true);
        return chosen ? std::optional(chosen->destination) : std::nullopt;
    }

    bool showTrash(Host& host)
    {
        bool changed = false;
        Dialog<ButtonType> dialog;
        dialog.initOwner(owner(host));
        dialog.setTitle("Trash");
        dialog.setHeaderText("Deleted notes stay here until they are removed for good.");
        dialog.setResizable(true);
        dialog.getDialogPane()->getButtonTypes().add(ButtonType::CLOSE);
        auto list = pickList();
        list->setPlaceholder(styledLabel("The trash is empty.", "dim"));
        const auto update = [&host, list = list.get()] {
            std::vector<PickPtr> picks;
            for (const auto& note : host.vault().store().trash())
                picks.push_back(std::make_shared<Pick>(Pick{note.title, "Deleted " + formatTime(note.deletedAt) + " from " + place(host, note), note.id, {}}));
            list->getItems().setAll(picks);
            if (!picks.empty())
                list->getSelectionModel()->select(0);
        };
        update();
        const auto selected = [list = list.get()]() -> Id {
            const int index = list->getSelectionModel()->getSelectedIndex();
            return index >= 0 && index < list->getItems().size() ? list->getItems().get(index)->noteId : 0;
        };
        const auto act = [&host, &changed, update](const std::function<void()>& action) {
            try
            {
                action();
                changed = true;
            }
            catch (const std::exception& error)
            {
                showError(host, "That did not work.", error.what());
            }
            update();
        };
        auto restore = std::make_shared<Button>("Restore");
        restore->setOnAction([&host, act, selected] {
            if (const Id id = selected())
                act([&] { host.vault().restoreNote(id); });
        });
        auto remove = std::make_shared<Button>("Delete for good");
        remove->setOnAction([&host, act, selected] {
            const Id id = selected();
            if (id != 0 && confirm(host, "Delete this note for good?", "The note, the notes below it and their attachments cannot be brought back.", "Delete"))
                act([&] { host.vault().purgeNote(id); });
        });
        auto empty = std::make_shared<Button>("Empty the trash");
        empty->setOnAction([&host, act, list = list.get()] {
            if (!list->getItems().isEmpty() && confirm(host, "Delete all notes in the trash for good?", "The notes and their attachments cannot be brought back.", "Delete all"))
                act([&] { host.vault().emptyTrash(); });
        });
        // Nothing to do without a selected note, or without any.
        restore->disableProperty().bind(list->getSelectionModel()->selectedIndexProperty().lessThan(0));
        remove->disableProperty().bind(list->getSelectionModel()->selectedIndexProperty().lessThan(0));
        auto content = std::make_shared<VBox>(8.0, list, std::make_shared<HBox>(6.0, restore, remove, spring(), empty));
        VBox::setVgrow(list, Priority::ALWAYS);
        dialog.getDialogPane()->setContent(content);
        (void)wait(dialog);
        return changed;
    }

    std::optional<std::string> askText(Host& host, const std::string& header, const std::string& label, const std::string& initial)
    {
        return askText(static_cast<stage::Window&>(host.stage()), header, label, initial);
    }

    std::optional<std::string> askText(stage::Window& window, const std::string& header, const std::string& label, const std::string& initial)
    {
        TextInputDialog dialog(initial);
        dialog.initOwner(owner(window));
        dialog.setTitle(APP_NAME);
        dialog.setHeaderText(header);
        dialog.setContentText(label);
        const auto answer = wait(dialog);
        if (!answer || trim(*answer).empty())
            return std::nullopt;
        return trim(*answer);
    }

    bool confirm(Host& host, const std::string& header, const std::string& text, const std::string& action)
    {
        const ButtonType accept(action, ButtonBar::ButtonData::OK_DONE);
        Alert alert(Alert::AlertType::CONFIRMATION, text, accept, ButtonType::CANCEL);
        alert.initOwner(owner(host));
        alert.setTitle(APP_NAME);
        alert.setHeaderText(header);
        return wait(alert) == accept;
    }

    std::optional<bool> ask(Host& host, const std::string& header, const std::string& text, const std::string& yes, const std::string& no, bool mayCancel)
    {
        const ButtonType accept(yes, ButtonBar::ButtonData::YES), refuse(no, mayCancel ? ButtonBar::ButtonData::NO : ButtonBar::ButtonData::CANCEL_CLOSE);
        Alert alert(Alert::AlertType::CONFIRMATION, text, accept, refuse);
        if (mayCancel)
            alert.getButtonTypes().add(ButtonType::CANCEL);
        alert.initOwner(owner(host));
        alert.setTitle(APP_NAME);
        alert.setHeaderText(header);
        const auto answer = wait(alert);
        if (answer == accept)
            return true;
        return answer == refuse || !mayCancel ? std::optional(false) : std::nullopt;
    }

    std::optional<bool> askWithDescendants(Host& host, const std::string& header, const std::string& text, int descendants)
    {
        const ButtonType one("This note only", ButtonBar::ButtonData::NO);
        const ButtonType all(descendants == 1 ? "Also the note below it" : "Also all " + std::to_string(descendants) + " notes below it", ButtonBar::ButtonData::YES);
        Alert alert(Alert::AlertType::CONFIRMATION, text, all, one, ButtonType::CANCEL);
        alert.initOwner(owner(host));
        alert.setTitle(APP_NAME);
        alert.setHeaderText(header);
        const auto answer = wait(alert);
        if (answer == all)
            return true;
        return answer == one ? std::optional(false) : std::nullopt;
    }

    void inform(Host& host, const std::string& header, const std::string& text)
    {
        Alert alert(Alert::AlertType::INFORMATION, text);
        alert.initOwner(owner(host));
        alert.setTitle(APP_NAME);
        alert.setHeaderText(header);
        (void)wait(alert);
    }

    void showError(Host& host, const std::string& header, const std::string& text) { showError(static_cast<stage::Window&>(host.stage()), header, text); }

    void showError(stage::Window& window, const std::string& header, const std::string& text)
    {
        Alert alert(Alert::AlertType::ERROR, text);
        alert.initOwner(owner(window));
        alert.setTitle(APP_NAME);
        alert.setHeaderText(header);
        (void)wait(alert);
    }

    void showHelp(Host& host)
    {
        static constexpr const char* keys[][2] = {
            {"Ctrl+N, Ctrl+Shift+N", "New note behind the selected one, below it"},
            {"Ctrl+Shift+D, Ctrl+Shift+U", "Note of today, new note from a template"},
            {"Ctrl+P", "Open a note by its title"},
            {"Ctrl+Shift+O", "Go to a heading of the note"},
            {"Ctrl+Shift+F, Ctrl+F", "Search all notes, find in the note"},
            {"Shift+F3", "Put a search together from conditions, and keep it under a name"},
            {"Shift+F4", "The sheets of the tree"},
            {"F2, Ctrl+D, Alt+Down", "In a sheet: change the cell, fill down, choose from the allowed values or filter"},
            {"Ctrl+Page Up, Ctrl+Page Down", "In a sheet: the sheet before, the next one"},
            {"Ctrl+Shift+W", "The notes and their links as a picture"},
            {"F5", "Run the block of code at the caret"},
            {"Ctrl+Shift+X", "Encrypt the text of the note, or store it readable again"},
            {"Ctrl+Shift+A", "Quick note for the Inbox"},
            {"Ctrl+Shift+C", "Calendar"},
            {"Shift+F7", "The next word that is spelled wrong"},
            {"Tab, Shift+Tab", "In a table: the next cell, the one before"},
            {"Ctrl+Enter", "In a table: a row below"},
            {"Ctrl+R", "Replace a text in many notes"},
            {"Ctrl+W", "Close the tab"},
            {"Ctrl+Tab, Ctrl+Shift+Tab, Alt+1 to 9", "Next tab, previous tab, a tab by its number"},
            {"Ctrl+click, middle click", "Open in a new tab"},
            {"Alt+Left, Alt+Right", "Back and forward; in the tree: change the level of the note"},
            {"Alt+Up, Alt+Down", "Move the note among its siblings"},
            {"Ctrl+J", "Recently opened notes; the one before is chosen already"},
            {"Ctrl+Shift+B", "Show the note at the other side of the window, beside another one"},
            {"F2, F7, Delete", "Rename, move elsewhere, move to the trash (in the tree)"},
            {"Shift+F2", "Duplicate the note under another title"},
            {"Ctrl+D, Ctrl+Shift+L", "Favourite, copy a link to the note"},
            {"Ctrl+F9, F9", "New task, show the tasks and reminders"},
            {"Ctrl+Shift+Y", "Bring the note back to mind after some days"},
            {"Ctrl+Shift+E, Ctrl+Shift+K", "Export the note and all below it as web pages, as markdown files"},
            {"Ctrl+Shift+H", "History: earlier states of the note, and back to one of them"},
            {"Ctrl+Shift+P", "Protect the note against changes, or take the protection away"},
            {"Ctrl+E, F4, F6", "Source, split, preview; details; tree or text"},
            {"Ctrl+,, F8", "Settings; light or dark"},
            {"Ctrl+S", "Save now (notes are saved by themselves too)"},
            {"Ctrl++, Ctrl+-, Ctrl+wheel", "Larger letters, smaller letters"},
            {"Ctrl+Z, Ctrl+Y", "Undo, redo"},
            {"Ctrl+V", "Paste: a picture as an attachment, a part of a web page or a table as markdown"},
            {"Ctrl+Shift+V", "Paste the plain text"},
            {"[[, ![[", "Suggest notes to link to, attachments to show"},
            {"Ctrl+B, Ctrl+I, Ctrl+Shift+S, Ctrl+M", "Bold, italic, strikethrough, code"},
            {"Ctrl+H, Ctrl+1 to 6, Ctrl+0", "Next level of heading, heading of a level, none"},
            {"Ctrl+U, Ctrl+O, Ctrl+T, Ctrl+Shift+Q", "Bullets, numbers, tasks, quotation"},
            {"Ctrl+K, Ctrl+L, Ctrl+Shift+I", "Link to an address, to a note; attachment"},
            {"F12", "Claude: ask about your notes, or for changes of them"},
            {"Shift+F9", "All sources"},
            {"Ctrl+G", "Claude: write a new text where the caret is"},
            {"Ctrl+Shift+G, Ctrl+Shift+J", "Claude: correct the selected text, do something else with it"},
            {"Ctrl+Shift+M, Ctrl+Shift+T, Ctrl+Shift+R", "Code block, table, horizontal line"},
            {"Tab, Shift+Tab", "Move the lines right or left"},
        };
        Dialog<ButtonType> dialog;
        dialog.initOwner(owner(host));
        dialog.setTitle("Keys");
        dialog.setHeaderText(std::string("Keys of ") + APP_NAME);
        dialog.getDialogPane()->getButtonTypes().add(ButtonType::CLOSE);
        auto grid = std::make_shared<GridPane>();
        grid->setHgap(18);
        grid->setVgap(5);
        int row = 0;
        for (const auto& [key, meaning] : keys)
        {
            grid->add(styledLabel(key, "hit-title"), 0, row);
            grid->add(std::make_shared<Label>(meaning), 1, row++);
        }
        dialog.getDialogPane()->setContent(grid);
        (void)wait(dialog);
    }
}
