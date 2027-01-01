#include "treemd/ui/SidePanels.hpp"

#include <QKeyEvent>
#include <QLineEdit>
#include <QMouseEvent>

#include "treemd/ui/Dialogs.hpp"

namespace treemd::ui
{
    using treemd::core::Store;
    namespace
    {
        /// The parts of a panel below each other.
        QVBoxLayout* stack(QFrame* panel)
        {
            setClass(panel, "side-bar");
            auto* layout = new QVBoxLayout(panel);
            layout->setContentsMargins(0, 0, 0, 0);
            layout->setSpacing(0);
            return layout;
        }

        /// A small button beside a kept search.
        QPushButton* smallButton(const std::string& text, const std::string& tip, std::function<void()> action)
        {
            auto* made = toolButton(text, tip, std::move(action));
            setClass(made, "chip-remove");
            return made;
        }

        std::string countText(std::size_t hits, std::size_t most) { return hits == 0 ? "Nothing found" : hits == 1 ? "1 note" : std::to_string(hits) + (hits >= most ? "+ notes" : " notes"); }
    }

    // --- NoteList -----------------------------------------------------------------------------------------------------

    NoteList::NoteList(Host& host, const std::string& placeholder) : RowList(placeholder), host_(host) {}

    void NoteList::addNote(const NoteInfo& note, const std::string& snippet)
    {
        // The path without the note itself.
        std::string path = host_.vault().store().pathText(note.id);
        if (const std::string tail = " / " + note.title; path.ends_with(tail))
            path.erase(path.size() - tail.size());
        Row row{.lines = {{{note.title, Run::Look::Bold}}}, .end = {}, .snippet = snippetRuns(snippet)};
        if (!path.empty())
            row.lines.push_back({{path, Run::Look::Small}});
        add(row, QVariant::fromValue<qlonglong>(note.id));
    }

    void NoteList::show(const std::vector<NoteInfo>& notes)
    {
        clear();
        for (const auto& note : notes)
            addNote(note, {});
    }

    void NoteList::show(const std::vector<SearchHit>& hits)
    {
        clear();
        for (const auto& hit : hits)
            addNote(hit.note, hit.snippet);
    }

    bool NoteList::openSelected(bool newTab)
    {
        if (!chosen().isValid())
            return false;
        host_.openNote(chosenId(), newTab);
        return true;
    }

    void NoteList::keyPressEvent(QKeyEvent* event)
    {
        if ((event->key() != Qt::Key_Return && event->key() != Qt::Key_Enter) || !openSelected(event->modifiers() & Qt::ControlModifier))
            RowList::keyPressEvent(event);
    }

    void NoteList::mouseReleaseEvent(QMouseEvent* event)
    {
        RowList::mouseReleaseEvent(event);
        const QVariant note = dataAt(row(itemAt(event->position().toPoint())));
        if (note.isValid() && (event->button() == Qt::LeftButton || event->button() == Qt::MiddleButton))
            host_.openNote(note.toLongLong(), event->button() == Qt::MiddleButton || event->modifiers() & Qt::ControlModifier);
    }

    // --- SearchPanel --------------------------------------------------------------------------------------------------

    SearchPanel::SearchPanel(Host& host) : host_(host)
    {
        field_ = new LineField;
        field_->setPlaceholderText("Search all notes");
        setTip(field_, "Words are found by their beginning, without regard to case and accents.\n\"Several words\" in quotes must follow each other.\n\n"
                       "Conditions keep only some notes, and -condition the others:\n"
                       "tag:name    tree:garden    source:hobbit    is:favourite, is:protected, is:encrypted\n"
                       "changed:7d, created:2026-12, changed:>2026-12-01\n"
                       "status:done    a property and its value; status:do*, status:* and year:>=2020 too\n"
                       "title:tom    alias:tom    has:tags    parent:garden    below:garden    links-to:garden    linked-from:garden\n\n"
                       "OR between two of them: one has to fit. The help has all of them at 'Conditions of a search'.");
        count_ = styledLabel("", "dim small");
        results_ = new NoteList(host, "Type to search.");
        timer_.setSingleShot(true);
        timer_.setInterval(140);
        QObject::connect(&timer_, &QTimer::timeout, this, [this] { refresh(); });
        QObject::connect(field_, &QLineEdit::textChanged, this, [this] { timer_.start(); });
        QObject::connect(field_, &QLineEdit::returnPressed, this, [this] {
            refresh();
            if (results_->count() > 0)
            {
                results_->setCurrentRow(0);
                results_->setFocus();
            }
        });
        keep_ = toolButton("Keep…", "Give this search a name, to find it here again", [this] { keepSearch(); });
        saved_ = column(1, {});
        auto* line = row(0, {count_, spring(), toolButton("Conditions…", "Put the search together from conditions (Shift+F3)", [this] { host_.later([this] { compose(); }); }), keep_});
        auto* top = column(3, {field_, line, saved_});
        top->layout()->setContentsMargins(px(6), px(4), px(6), px(4));
        auto* all = stack(this);
        all->addWidget(top);
        all->addWidget(results_, 1);
        refresh();
    }

    void SearchPanel::keepSearch()
    {
        const std::string query = core::utils::trim(str(field_->text()));
        const auto name = dialogs::askText(host_, "Keep the search '" + query + "'", "Name:");
        if (!name)
            return;
        host_.vault().store().saveSearch(*name, query);
        host_.showStatus("The search is kept. It is listed here when the field is empty.");
    }

    void SearchPanel::compose(const std::optional<SavedSearch>& kept)
    {
        const auto chosen = dialogs::askQuery(host_, kept ? dialogs::QueryChoice{kept->name, kept->query} : dialogs::QueryChoice{{}, core::utils::trim(str(field_->text()))});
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
        clear(saved_->layout());
        const auto searches = host_.vault().store().savedSearches();
        if (!searches.empty())
            saved_->layout()->addWidget(styledLabel("Kept searches", "side-heading"));
        for (const auto& search : searches)
        {
            auto* name = button(search.name, [this, query = search.query] { host_.later([this, query] { setQuery(query); }); });
            setClass(name, "link-button");
            setTip(name, search.query);
            saved_->layout()->addWidget(row(2, {name, spring(), smallButton("✎", "Change its conditions or its name", [this, search] { host_.later([this, search] { compose(search); }); }),
                                                smallButton("✕", "Forget this search", [this, search] {
                                                    host_.vault().store().removeSavedSearch(search.id);
                                                    host_.later([this] { refresh(); });
                                                })}));
        }
    }

    void SearchPanel::setQuery(const std::string& query)
    {
        field_->setText(qs(query));
        refresh();
    }

    void SearchPanel::focusField()
    {
        field_->setFocus();
        field_->selectAll();
    }

    void SearchPanel::refresh()
    {
        constexpr std::size_t MOST = 200;
        timer_.stop();
        const std::string query = core::utils::trim(str(field_->text()));
        keep_->setVisible(!query.empty());
        saved_->setVisible(query.empty());
        if (query.empty())
        {
            showSaved();
            results_->clear();
            count_->clear();
            return;
        }
        const auto hits = host_.vault().store().search(query, MOST);
        results_->show(hits);
        count_->setText(qs(countText(hits.size(), MOST)));
    }

    // --- FavoritesPanel -----------------------------------------------------------------------------------------------

    FavoritesPanel::FavoritesPanel(Host& host) : host_(host), list_(new NoteList(host, "The star of a note puts it here.")) { stack(this)->addWidget(list_); }

    void FavoritesPanel::refresh() { list_->show(host_.vault().store().favorites()); }

    // --- TagsPanel ----------------------------------------------------------------------------------------------------

    TagsPanel::TagsPanel(Host& host) : host_(host)
    {
        auto* chips = new QWidget;
        tags_ = new FlowLayout(chips, 4);
        tags_->setContentsMargins(6, 6, 6, 6);
        heading_ = styledLabel("", "side-heading");
        heading_->setContentsMargins(6, 4, 6, 2);
        notes_ = new NoteList(host, "Choose a tag.");
        auto* all = stack(this);
        all->addWidget(chips);
        all->addWidget(heading_);
        all->addWidget(notes_, 1);
    }

    void TagsPanel::refresh()
    {
        clear(tags_);
        bool isShownThere = false;
        const auto tags = host_.vault().store().allTags();
        for (const auto& tag : tags)
        {
            auto* chip = button(tag.name + "  " + std::to_string(tag.notes), [this, name = tag.name] { showTag(name); });
            setClass(chip, "tag-button");
            chip->setFocusPolicy(Qt::NoFocus);
            tags_->addWidget(chip);
            isShownThere = isShownThere || core::utils::foldCase(tag.name) == core::utils::foldCase(shown_);
        }
        if (tags.empty())
            tags_->addWidget(styledLabel("No note has a tag yet. Tags are added at the right of a note.", "dim"));
        if (isShownThere)
            return showTag(shown_);
        shown_.clear();
        heading_->clear();
        notes_->clear();
    }

    void TagsPanel::showTag(const std::string& name)
    {
        shown_ = name;
        heading_->setText(qs("Notes with the tag " + name));
        notes_->show(host_.vault().store().notesWithTag(name));
    }
}
