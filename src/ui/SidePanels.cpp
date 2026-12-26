#include "ui/SidePanels.hpp"

#include "ui/Dialogs.hpp"

namespace treemd::ui
{
    namespace
    {
        /// The piece of text that the search gives, on one line and with the words that were found in bold letters.
        std::vector<NodePtr> snippetParts(const std::string& snippet)
        {
            std::vector<NodePtr> parts;
            std::string run;
            bool found = false;
            const auto flush = [&] {
                if (run.empty())
                    return;
                auto text = std::make_shared<Text>(run);
                text->setFont(Font::font("System", found ? FontWeight::BOLD : FontWeight::NORMAL, px(11)));
                text->getStyleClass().add("snippet");
                parts.push_back(text);
                run.clear();
            };
            for (const char c : snippet)
            {
                if (c == '\x01' || c == '\x02')
                {
                    flush();
                    found = c == '\x01';
                }
                else
                    run += c == '\n' || c == '\r' || c == '\t' ? ' ' : c;
            }
            flush();
            return parts;
        }

        class RowCell : public ListCell<NoteRowPtr>
        {
        public:
            explicit RowCell(Host& host)
            {
                title_->getStyleClass().add("hit-title");
                path_->getStyleClass().addAll("dim", "small");
                // A row is as wide as the list and its text wraps, instead of a list that scrolls sideways.
                setPrefWidth(0);
                setAlignment(Pos::TOP_LEFT);
                box_->getChildren().addAll(std::vector<NodePtr>{title_, path_, snippet_});
                setOnMouseClicked([this, &host](MouseEvent& event) {
                    const auto& row = getItem();
                    if (isEmpty() || !row)
                        return;
                    if (event.getButton() == MouseButton::MIDDLE || (event.getButton() == MouseButton::PRIMARY && event.isControlDown()))
                        host.openNote(row->id, true);
                    else if (event.getButton() == MouseButton::PRIMARY)
                        host.openNote(row->id, false);
                });
            }

        protected:
            void updateItem(const NoteRowPtr& row, bool empty) override
            {
                ListCell::updateItem(row, empty);
                if (empty || !row)
                {
                    setGraphic(nullptr);
                    return;
                }
                title_->setText(row->title);
                path_->setText(row->path);
                path_->setVisible(!row->path.empty());
                path_->setManaged(!row->path.empty());
                snippet_->getChildren().setAll(snippetParts(row->snippet));
                snippet_->setVisible(!row->snippet.empty());
                snippet_->setManaged(!row->snippet.empty());
                setGraphic(box_);
            }
            /// The list asks for the height without telling the width, so the lines of the snippet are counted here.
            [[nodiscard]] double computePrefHeight(double width) const override
            {
                if (isEmpty() || !getItem() || getListView() == nullptr)
                    return ListCell::computePrefHeight(width);
                const auto insets = getInsets();
                const double room = getListView()->getWidth() - insets.getLeft() - insets.getRight() - 18; // of the scroll bar
                return std::ceil(box_->prefHeight(std::max(80.0, room)) + insets.getTop() + insets.getBottom());
            }

        private:
            std::shared_ptr<Label> title_ = std::make_shared<Label>(), path_ = std::make_shared<Label>();
            std::shared_ptr<TextFlow> snippet_ = std::make_shared<TextFlow>();
            std::shared_ptr<VBox> box_ = std::make_shared<VBox>(1.0);
        };
    }

    NoteList::NoteList(Host& host) : host_(host)
    {
        setCellFactory([&host](auto&) { return std::make_shared<RowCell>(host); });
        addEventFilter(KeyEvent::KEY_PRESSED, [this](KeyEvent& event) {
            if (event.getCode() == KeyCode::ENTER && openSelected(event.isShortcutDown()))
                event.consume();
        });
    }

    NoteRowPtr NoteList::row(const NoteInfo& note, const std::string& snippet)
    {
        auto result = std::make_shared<NoteRow>();
        result->id = note.id;
        result->title = note.title;
        // The path without the note itself.
        std::string path = host_.vault().store().pathText(note.id);
        const std::string tail = " / " + note.title;
        if (path.size() >= tail.size() && path.compare(path.size() - tail.size(), tail.size(), tail) == 0)
            path.erase(path.size() - tail.size());
        result->path = path;
        result->snippet = snippet;
        return result;
    }

    void NoteList::show(const std::vector<NoteInfo>& notes)
    {
        std::vector<NoteRowPtr> rows;
        for (const auto& note : notes)
            rows.push_back(row(note, {}));
        getItems().setAll(rows);
    }

    void NoteList::show(const std::vector<SearchHit>& hits)
    {
        std::vector<NoteRowPtr> rows;
        for (const auto& hit : hits)
            rows.push_back(row(hit.note, hit.snippet));
        getItems().setAll(rows);
    }

    bool NoteList::openSelected(bool newTab)
    {
        const int index = getSelectionModel()->getSelectedIndex();
        if (index < 0 || index >= getItems().size())
            return false;
        host_.openNote(getItems().get(index)->id, newTab);
        return true;
    }

    SearchPanel::SearchPanel(Host& host) : host_(host)
    {
        getStyleClass().add("side-bar");
        field_ = std::make_shared<TextField>();
        field_->setPromptText("Search all notes");
        field_->setTooltip(std::make_shared<Tooltip>("Words are found by their beginning, without regard to case and accents.\n\"Several words\" in quotes must follow each other.\n\n"
                                                      "Conditions keep only some notes, and -condition the others:\n"
                                                      "tag:name    tree:garden    source:hobbit    is:favourite, is:protected, is:encrypted\n"
                                                      "changed:7d, created:2026-12, changed:>2026-12-01\n"
                                                      "status:done    a property and its value; status:do*, status:* and year:>=2020 too\n"
                                                      "title:tom    alias:tom    has:tags    parent:garden    below:garden    links-to:garden    linked-from:garden\n\n"
                                                      "OR between two of them: one has to fit. The help has all of them at 'Conditions of a search'."));
        HBox::setHgrow(field_, Priority::ALWAYS);
        count_ = styledLabel("", "dim small");
        results_ = std::make_shared<NoteList>(host);
        results_->setPlaceholder(styledLabel("Type to search.", "dim"));
        VBox::setVgrow(results_, Priority::ALWAYS);
        field_->textProperty().addListener([this](const auto&, const std::string&, const std::string&) { timer_.playFromStart(); });
        field_->setOnAction([this] {
            refresh();
            if (results_->getItems().size() > 0)
            {
                results_->getSelectionModel()->select(0);
                results_->requestFocus();
            }
        });
        timer_.setOnFinished([this] { refresh(); });
        keep_ = toolButton("Keep…", "Give this search a name, to find it here again", [this] { keepSearch(); });
        saved_ = std::make_shared<VBox>(1.0);
        auto line = std::make_shared<HBox>(count_, spring(), toolButton("Conditions…", "Put the search together from conditions (Shift+F3)", [this] { host_.later([this] { compose(); }); }), keep_);
        line->setAlignment(Pos::CENTER_LEFT);
        auto top = std::make_shared<VBox>(3.0, field_, line, saved_);
        top->getStyleClass().add("side-tools");
        getChildren().addAll(std::vector<NodePtr>{top, results_});
        refresh();
    }

    void SearchPanel::keepSearch()
    {
        const std::string query = trim(field_->getText());
        const auto name = dialogs::askText(host_, "Keep the search '" + query + "'", "Name:");
        if (!name)
            return;
        host_.vault().store().saveSearch(*name, query);
        host_.showStatus("The search is kept. It is listed here when the field is empty.");
    }

    void SearchPanel::compose(const std::optional<SavedSearch>& kept)
    {
        const auto chosen = dialogs::askQuery(host_, kept ? dialogs::QueryChoice{kept->name, kept->query} : dialogs::QueryChoice{{}, trim(field_->getText())});
        if (!chosen)
            return;
        if (Store& store = host_.vault().store(); !chosen->name.empty())
        {
            store.saveSearch(chosen->name, chosen->query);
            if (kept && kept->name != chosen->name)
                store.removeSavedSearch(kept->id); // it has another name now
            host_.showStatus("The search is kept. It is listed here when the field is empty.");
        }
        setQuery(chosen->query);
    }

    void SearchPanel::showSaved()
    {
        std::vector<NodePtr> rows;
        for (const auto& search : host_.vault().store().savedSearches())
        {
            auto name = std::make_shared<Button>(search.name);
            name->setMnemonicParsing(false);
            name->getStyleClass().add("link-button");
            name->setTooltip(std::make_shared<Tooltip>(search.query));
            name->setOnAction([this, query = search.query] { host_.later([this, query] { setQuery(query); }); });
            auto remove = std::make_shared<Button>("✕");
            remove->getStyleClass().add("chip-remove");
            remove->setFocusTraversable(false);
            remove->setTooltip(std::make_shared<Tooltip>("Forget this search"));
            remove->setOnAction([this, search] {
                host_.vault().store().removeSavedSearch(search.id);
                host_.later([this] { refresh(); });
            });
            auto change = std::make_shared<Button>("✎");
            change->getStyleClass().add("chip-remove");
            change->setFocusTraversable(false);
            change->setTooltip(std::make_shared<Tooltip>("Change its conditions or its name"));
            change->setOnAction([this, search] { host_.later([this, search] { compose(search); }); });
            auto row = std::make_shared<HBox>(2.0, name, spring(), change, remove);
            row->setAlignment(Pos::CENTER_LEFT);
            rows.push_back(row);
        }
        if (!rows.empty())
            rows.insert(rows.begin(), styledLabel("Kept searches", "side-heading"));
        saved_->getChildren().setAll(rows);
    }

    void SearchPanel::setQuery(const std::string& query)
    {
        field_->setText(query);
        refresh();
    }

    void SearchPanel::focusField()
    {
        field_->requestFocus();
        field_->selectAll();
    }

    void SearchPanel::refresh()
    {
        timer_.stop();
        const std::string query = trim(field_->getText());
        const auto show = [](const NodePtr& node, bool shown) {
            node->setVisible(shown);
            node->setManaged(shown);
        };
        show(keep_, !query.empty());
        show(saved_, query.empty());
        if (query.empty())
        {
            showSaved();
            results_->getItems().clear();
            count_->setText("");
            return;
        }
        const auto hits = host_.vault().store().search(query, 200);
        results_->show(hits);
        count_->setText(hits.empty() ? "Nothing found" : hits.size() == 1 ? "1 note" : std::to_string(hits.size()) + (hits.size() >= 200 ? "+ notes" : " notes"));
    }

    FavoritesPanel::FavoritesPanel(Host& host) : host_(host)
    {
        getStyleClass().add("side-bar");
        list_ = std::make_shared<NoteList>(host);
        list_->setPlaceholder(styledLabel("The star of a note puts it here.", "dim"));
        VBox::setVgrow(list_, Priority::ALWAYS);
        getChildren().add(list_);
    }

    void FavoritesPanel::refresh() { list_->show(host_.vault().store().favorites()); }

    TagsPanel::TagsPanel(Host& host) : host_(host)
    {
        getStyleClass().add("side-bar");
        tags_ = std::make_shared<FlowPane>(4.0, 4.0);
        tags_->setPadding(Insets(6));
        heading_ = styledLabel("", "side-heading");
        heading_->setPadding(Insets(4, 6, 2, 6));
        notes_ = std::make_shared<NoteList>(host);
        notes_->setPlaceholder(styledLabel("Choose a tag.", "dim"));
        VBox::setVgrow(notes_, Priority::ALWAYS);
        getChildren().addAll(std::vector<NodePtr>{tags_, heading_, notes_});
    }

    void TagsPanel::refresh()
    {
        std::vector<NodePtr> chips;
        bool found = false;
        for (const auto& tag : host_.vault().store().allTags())
        {
            auto chip = std::make_shared<Button>(tag.name + "  " + std::to_string(tag.notes));
            chip->setMnemonicParsing(false);
            chip->getStyleClass().add("tag-button");
            chip->setFocusTraversable(false);
            chip->setOnAction([this, name = tag.name] { showTag(name); });
            chips.push_back(chip);
            found = found || foldCase(tag.name) == foldCase(shown_);
        }
        if (chips.empty())
            chips.push_back(styledLabel("No note has a tag yet. Tags are added at the right of a note.", "dim"));
        tags_->getChildren().setAll(chips);
        if (found)
            showTag(shown_);
        else
        {
            shown_.clear();
            heading_->setText("");
            notes_->getItems().clear();
        }
    }

    void TagsPanel::showTag(const std::string& name)
    {
        shown_ = name;
        heading_->setText("Notes with the tag " + name);
        notes_->show(host_.vault().store().notesWithTag(name));
    }
}
