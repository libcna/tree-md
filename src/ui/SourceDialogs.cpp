// The sources of a vault, and the places in them that a note refers to.
#include <CNAUI/scene/control/ComboBox.hpp>

#include "ui/Dialogs.hpp"

namespace treemd::ui::dialogs
{
    namespace
    {
        using SourcePtr = std::shared_ptr<Source>;
        using CitationPtr = std::shared_ptr<Citation>;

        /// Two lines: a title, and what else is known.
        template <typename T>
        class TwoLines : public ListCell<std::shared_ptr<T>>
        {
        public:
            using Texts = std::function<std::pair<std::string, std::string>(const T&)>;
            explicit TwoLines(Texts texts) : texts_(std::move(texts))
            {
                title_->getStyleClass().add("hit-title");
                detail_->getStyleClass().addAll("dim", "small");
                this->setPrefWidth(0); // as wide as the list
            }

        protected:
            void updateItem(const std::shared_ptr<T>& item, bool empty) override
            {
                ListCell<std::shared_ptr<T>>::updateItem(item, empty);
                if (empty || !item)
                {
                    this->setGraphic(nullptr);
                    return;
                }
                const auto [title, detail] = texts_(*item);
                title_->setText(title);
                detail_->setText(detail);
                this->setGraphic(box_);
            }

        private:
            Texts texts_;
            std::shared_ptr<Label> title_ = std::make_shared<Label>(), detail_ = std::make_shared<Label>();
            std::shared_ptr<VBox> box_ = std::make_shared<VBox>(1.0, title_, detail_);
        };

        std::string detailOf(const Source& source)
        {
            std::string text = source.kind;
            for (const auto& each : {source.author, source.year})
                if (!each.empty())
                    text += ", " + each;
            return text + (source.notes == 0 ? "; no note" : source.notes == 1 ? "; 1 note" : "; " + std::to_string(source.notes) + " notes");
        }

        /// A list of sources with a field that keeps those with some words.
        struct SourceList
        {
            std::shared_ptr<TextField> filter = std::make_shared<TextField>();
            std::shared_ptr<ListView<SourcePtr>> list = std::make_shared<ListView<SourcePtr>>();
            std::shared_ptr<VBox> box = std::make_shared<VBox>(px(6), filter, list);

            explicit SourceList(Store& store)
            {
                filter->setPromptText("Find a source by its title, author or address");
                list->setCellFactory([](auto&) { return std::make_shared<TwoLines<Source>>([](const Source& source) { return std::pair(source.title, detailOf(source)); }); });
                VBox::setVgrow(list, Priority::ALWAYS);
                filter->textProperty().addListener([this, &store](const auto&, const std::string&, const std::string&) { show(store); });
                // Down goes from the field into the list.
                filter->addEventFilter(KeyEvent::KEY_PRESSED, [list = list.get()](KeyEvent& event) {
                    if (event.getCode() != KeyCode::DOWN || list->getItems().isEmpty())
                        return;
                    event.consume();
                    list->requestFocus();
                    if (list->getSelectionModel()->getSelectedIndex() < 0)
                        list->getSelectionModel()->select(0);
                });
            }
            SourceList(const SourceList&) = delete;
            SourceList& operator=(const SourceList&) = delete;

            /// Shows them anew, with @p id selected, or the one that was.
            void show(Store& store, Id id = 0)
            {
                const auto before = selected();
                if (id == 0 && before)
                    id = before->id;
                std::vector<SourcePtr> rows;
                int at = -1;
                for (auto& source : Sources(store).all(filter->getText()))
                {
                    if (source.id == id)
                        at = static_cast<int>(rows.size());
                    rows.push_back(std::make_shared<Source>(std::move(source)));
                }
                list->getItems().setAll(rows);
                list->getSelectionModel()->clearSelection();
                if (at >= 0)
                {
                    list->getSelectionModel()->select(at);
                    list->scrollTo(at);
                }
            }
            [[nodiscard]] std::optional<Source> selected() const
            {
                const int index = list->getSelectionModel()->getSelectedIndex();
                return index >= 0 && index < list->getItems().size() ? std::optional(*list->getItems().get(index)) : std::nullopt;
            }
        };

        std::shared_ptr<GridPane> form()
        {
            auto grid = std::make_shared<GridPane>();
            grid->setHgap(10);
            grid->setVgap(8);
            return grid;
        }
        void addField(GridPane& grid, int row, const std::string& name, const NodePtr& node)
        {
            auto label = std::make_shared<Label>(name);
            label->setMinWidth(Region::USE_PREF_SIZE);
            grid.add(label, 0, row);
            grid.add(node, 1, row);
            GridPane::setHgrow(node, Priority::ALWAYS);
        }
        std::shared_ptr<Label> messageLabel()
        {
            auto message = styledLabel("", "error-text");
            message->setWrapText(true);
            message->setMinHeight(Region::USE_PREF_SIZE);
            return message;
        }

        /// Has the button store what was written. If that is refused, the dialog stays open and says why.
        void storeBy(DialogPane& pane, const ButtonType& type, Label* message, std::function<void()> store)
        {
            pane.lookupButton(type)->addEventFilter(event::ActionEvent::ACTION, [message, store = std::move(store)](event::ActionEvent& event) {
                try
                {
                    store();
                }
                catch (const std::exception& problem)
                {
                    message->setText(problem.what());
                    event.consume();
                }
            });
        }
    }

    std::optional<Id> editSource(Host& host, const Source& source)
    {
        Store& store = host.vault().store();
        Dialog<ButtonType> dialog;
        dialog.initOwner(owner(host));
        dialog.setTitle("Source");
        dialog.setHeaderText(source.id == 0 ? "New source" : "Source");
        dialog.setResizable(true);
        const ButtonType accept(source.id == 0 ? "Create" : "Save", ButtonBar::ButtonData::OK_DONE);
        dialog.getDialogPane()->getButtonTypes().addAll(std::vector<ButtonType>{accept, ButtonType::CANCEL});
        auto title = std::make_shared<TextField>(source.title);
        title->setPrefWidth(px(400));
        auto kind = std::make_shared<ComboBox<std::string>>();
        for (const char* each : Source::KINDS)
            kind->getItems().add(each);
        kind->setValue(source.kind);
        auto author = std::make_shared<TextField>(source.author), year = std::make_shared<TextField>(source.year), url = std::make_shared<TextField>(source.url);
        year->setPrefColumnCount(8);
        year->setMaxWidth(Region::USE_PREF_SIZE);
        url->setPromptText("https://…");
        auto description = std::make_shared<TextArea>(source.description);
        description->setWrapText(true);
        description->setPrefRowCount(4);
        auto grid = form();
        int row = 0;
        addField(*grid, row++, "Title", title);
        addField(*grid, row++, "Kind", kind);
        addField(*grid, row++, "Author", author);
        addField(*grid, row++, "Year", year);
        addField(*grid, row++, "Address", url);
        addField(*grid, row++, "Description", description);
        GridPane::setVgrow(description, Priority::ALWAYS);
        auto message = messageLabel();
        grid->add(message, 1, row);
        dialog.getDialogPane()->setContent(grid);
        std::optional<Id> stored;
        storeBy(*dialog.getDialogPane(), accept, message.get(), [&] {
            Source changed = source;
            changed.title = title->getText();
            changed.kind = kind->getValue();
            changed.author = author->getText();
            changed.year = year->getText();
            changed.url = url->getText();
            changed.description = description->getText();
            stored = Sources(store).save(changed);
        });
        dialog.setOnShown([title](DialogEvent&) { application::Platform::runLater([title] { title->requestFocus(); }); });
        (void)wait(dialog);
        return stored;
    }

    bool editCitation(Host& host, const Citation& citation)
    {
        Store& store = host.vault().store();
        const auto note = store.info(citation.noteId);
        Dialog<ButtonType> dialog;
        dialog.initOwner(owner(host));
        dialog.setTitle("Source");
        dialog.setHeaderText("A source of '" + (note ? note->title : std::string()) + "'");
        dialog.setResizable(true);
        const ButtonType accept(citation.id == 0 ? "Add" : "Save", ButtonBar::ButtonData::OK_DONE);
        dialog.getDialogPane()->getButtonTypes().addAll(std::vector<ButtonType>{accept, ButtonType::CANCEL});
        SourceList sources(store);
        sources.list->setPrefSize(px(480), px(220));
        sources.show(store, citation.source.id);
        auto make = toolButton("New source…", "A source that is not in the list yet", [&] {
            Source fresh;
            fresh.title = trim(sources.filter->getText());
            if (const auto made = editSource(host, fresh))
            {
                sources.filter->clear();
                sources.show(store, *made);
            }
        });
        HBox::setHgrow(sources.filter, Priority::ALWAYS);
        auto top = std::make_shared<HBox>(px(6), sources.filter, make);
        top->setAlignment(Pos::CENTER_LEFT);
        sources.box->getChildren().setAll(std::vector<NodePtr>{top, sources.list});
        auto page = std::make_shared<TextField>(citation.page), chapter = std::make_shared<TextField>(citation.chapter), remark = std::make_shared<TextField>(citation.remark);
        page->setPromptText("42 or 12–15; may stay empty");
        chapter->setPromptText("may stay empty");
        remark->setPromptText("what the note has from there");
        auto grid = form();
        addField(*grid, 0, "Page", page);
        addField(*grid, 1, "Chapter", chapter);
        addField(*grid, 2, "Remark", remark);
        auto message = messageLabel();
        grid->add(message, 1, 3);
        auto content = std::make_shared<VBox>(px(10), sources.box, grid);
        VBox::setVgrow(sources.box, Priority::ALWAYS);
        dialog.getDialogPane()->setContent(content);
        const auto button = dialog.getDialogPane()->lookupButton(accept);
        const auto check = [&sources, button = button.get()] { button->setDisable(!sources.selected()); };
        sources.list->getSelectionModel()->selectedIndexProperty().addListener([check](const auto&, const int&, const int&) { check(); });
        check();
        bool isStored = false;
        storeBy(*dialog.getDialogPane(), accept, message.get(), [&] {
            Citation changed = citation;
            changed.source = sources.selected().value();
            changed.page = page->getText();
            changed.chapter = chapter->getText();
            changed.remark = remark->getText();
            (void)Sources(store).cite(changed);
            isStored = true;
        });
        dialog.setOnShown([first = citation.id == 0 ? sources.filter : page](DialogEvent&) { application::Platform::runLater([first] { first->requestFocus(); }); });
        (void)wait(dialog);
        return isStored;
    }

    std::optional<Id> showSources(Host& host, Id source)
    {
        Store& store = host.vault().store();
        Dialog<ButtonType> dialog;
        dialog.initOwner(owner(host));
        dialog.setTitle("Sources");
        dialog.setHeaderText("Sources, and the notes that refer to them");
        dialog.setResizable(true);
        dialog.getDialogPane()->getButtonTypes().add(ButtonType::CLOSE);
        std::optional<Id> chosen;
        SourceList sources(store);
        sources.box->setPrefSize(px(360), px(420));
        auto about = styledLabel("", "dim");
        about->setWrapText(true);
        about->setMinHeight(Region::USE_PREF_SIZE);
        auto notes = std::make_shared<ListView<CitationPtr>>();
        notes->setPrefSize(px(360), px(240));
        notes->setCellFactory([&store](auto&) {
            return std::make_shared<TwoLines<Citation>>([&store](const Citation& citation) {
                const std::string place = citation.place();
                return std::pair(store.pathText(citation.noteId), place + (place.empty() || citation.remark.empty() ? "" : "; ") + citation.remark);
            });
        });
        VBox::setVgrow(notes, Priority::ALWAYS);
        const auto open = [&, notes = notes.get()] {
            const int index = notes->getSelectionModel()->getSelectedIndex();
            if (index < 0 || index >= notes->getItems().size())
                return;
            chosen = notes->getItems().get(index)->noteId;
            dialog.setResult(ButtonType::CLOSE);
        };
        notes->setOnMouseClicked([open](MouseEvent& event) {
            if (event.getButton() == MouseButton::PRIMARY && event.getClickCount() == 2)
                open();
        });
        notes->addEventFilter(KeyEvent::KEY_PRESSED, [open](KeyEvent& event) {
            if (event.getCode() != KeyCode::ENTER)
                return;
            event.consume();
            open();
        });
        auto add = toolButton("New…", "Add a source", [&] {
            if (const auto made = editSource(host, {}))
            {
                sources.filter->clear();
                sources.show(store, *made);
            }
        });
        auto edit = toolButton("Edit…", "Change the source; the notes that refer to it stay as they are", [&] {
            if (const auto present = sources.selected(); present && editSource(host, *present))
                sources.show(store);
        });
        auto visit = toolButton("Open the address", "Opens it in the browser", [&] {
            if (const auto present = sources.selected(); present && !present->url.empty())
                host.openExternally(present->url);
        });
        auto remove = toolButton("Remove", "Remove a source that no note refers to", [&] {
            const auto present = sources.selected();
            if (!present || !confirm(host, "Remove the source '" + present->title + "'?", "It is gone for good.", "Remove"))
                return;
            try
            {
                Sources(store).remove(present->id);
            }
            catch (const std::exception& problem)
            {
                showError(host, "The source stays.", problem.what());
            }
            sources.show(store);
        });
        const auto showNotes = [&store, &sources, notes = notes.get(), about = about.get(), edit = edit.get(), visit = visit.get(), remove = remove.get()] {
            const auto present = sources.selected();
            std::vector<CitationPtr> rows;
            if (present)
                for (auto& each : Sources(store).to(present->id))
                    rows.push_back(std::make_shared<Citation>(std::move(each)));
            notes->getItems().setAll(rows);
            about->setText(!present ? "Choose a source." : present->text() + (present->url.empty() ? "" : "\n" + present->url) + (present->description.empty() ? "" : "\n" + present->description));
            edit->setDisable(!present);
            visit->setDisable(!present || present->url.empty());
            remove->setDisable(!present);
        };
        sources.list->getSelectionModel()->selectedIndexProperty().addListener([showNotes](const auto&, const int&, const int&) { showNotes(); });
        sources.show(store, source);
        showNotes();
        auto buttons = std::make_shared<HBox>(px(2), add, edit, visit, spring(), remove);
        buttons->setAlignment(Pos::CENTER_LEFT);
        auto left = std::make_shared<VBox>(px(6), sources.box, buttons);
        VBox::setVgrow(sources.box, Priority::ALWAYS);
        auto right = std::make_shared<VBox>(px(6), about, styledLabel("Notes that refer to it; a double click opens one", "side-heading"), notes);
        HBox::setHgrow(left, Priority::ALWAYS);
        HBox::setHgrow(right, Priority::ALWAYS);
        dialog.getDialogPane()->setContent(std::make_shared<HBox>(px(12), left, right));
        dialog.setOnShown([field = sources.filter](DialogEvent&) { application::Platform::runLater([field] { field->requestFocus(); }); });
        (void)wait(dialog);
        return chosen;
    }
}
