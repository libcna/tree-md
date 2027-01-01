// The sources of a vault, and the places in them that a note refers to.
#include <QComboBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLineEdit>

#include "treemd/ui/Dialogs.hpp"
#include "treemd/ui/Widgets.hpp"

namespace treemd::ui::dialogs
{
    namespace
    {
        Row twoLines(const std::string& title, const std::string& detail) { return Row{{{{title, Run::Look::Bold}}, {{detail, Run::Look::Small}}}}; }

        std::string detailOf(const Source& source)
        {
            std::string text = source.kind;
            for (const auto& each : {source.author, source.year})
                if (!each.empty())
                    text += ", " + each;
            return text + (source.notes == 0 ? "; no note" : source.notes == 1 ? "; 1 note" : "; " + std::to_string(source.notes) + " notes");
        }

        /// A list of sources with a field above it that keeps those with some words. The dialog puts both into their places.
        class SourceList
        {
        public:
            SourceList(Store& store, QSize size) : store_(store), filter(new LineField), list(new Sized<RowList>(size))
            {
                filter->setPlaceholderText("Find a source by its title, author or address");
                QObject::connect(filter, &QLineEdit::textChanged, list, [this] { show(); });
                QObject::connect(list, &QListWidget::itemSelectionChanged, list, [this] { tell(); });
                // Down goes from the field into the list.
                filterKeys(filter, [this](QKeyEvent& event) {
                    if (event.key() != Qt::Key_Down || list->count() == 0)
                        return false;
                    list->setFocus();
                    if (!list->chosen().isValid())
                        list->setCurrentRow(0);
                    return true;
                });
            }
            SourceList(const SourceList&) = delete;
            SourceList& operator=(const SourceList&) = delete;

            /// What is done when another source is selected, or none.
            void onChange(std::function<void()> change) { change_ = std::move(change); }

            /// Shows them anew, with @p id selected, or the one that was.
            void show(Id id = 0)
            {
                if (id == 0)
                    id = list->chosenId();
                sources_ = Sources(store_).all(str(filter->text()));
                {
                    const QSignalBlocker silent(list);
                    list->clear();
                    for (const auto& source : sources_)
                        list->add(twoLines(source.title, detailOf(source)), QVariant::fromValue<qlonglong>(source.id));
                    if (const auto found = std::ranges::find(sources_, id, &Source::id); found != sources_.end())
                    {
                        list->setCurrentRow(static_cast<int>(found - sources_.begin()));
                        list->scrollToItem(list->currentItem());
                    }
                }
                tell();
            }
            [[nodiscard]] std::optional<Source> selected() const
            {
                const auto found = std::ranges::find(sources_, list->chosenId(), &Source::id);
                return found != sources_.end() ? std::optional(*found) : std::nullopt;
            }
            /// Lets the user write a new source, and selects it.
            void make(Host& host, const Source& source)
            {
                if (const auto made = editSource(host, source))
                {
                    filter->clear();
                    show(*made);
                }
            }

        private:
            void tell() const
            {
                if (change_)
                    change_();
            }
            Store& store_;
            std::vector<Source> sources_; ///< in the order of the list
            std::function<void()> change_;

        public:
            QLineEdit* const filter;
            RowList* const list;
        };

        /// Names and fields beside each other, and below them why something was refused.
        class Form : public QFrame
        {
        public:
            Form() : grid_(new QGridLayout(this)), message_(wrappedLabel("", "error-text"))
            {
                grid_->setContentsMargins(0, 0, 0, 0);
                grid_->setHorizontalSpacing(10);
                grid_->setVerticalSpacing(8);
                grid_->setColumnStretch(1, 1);
            }
            void add(const std::string& name, QWidget* field, Qt::Alignment alignment = {})
            {
                grid_->addWidget(label(name), rows_, 0);
                grid_->addWidget(field, rows_++, 1, alignment);
            }
            /// Has the button store what was written. If that is refused, the dialog stays open and says why.
            void storeBy(dialogs::Box& dialog, const QPushButton* accept, std::function<void()> store)
            {
                grid_->addWidget(message_, rows_, 1);
                dialog.setCheck([this, accept, store = std::move(store)](const QPushButton* pressed) {
                    if (pressed != accept)
                        return true;
                    try
                    {
                        store();
                        return true;
                    }
                    catch (const std::exception& problem)
                    {
                        message_->setText(qs(problem.what()));
                        return false;
                    }
                });
            }

        private:
            QGridLayout* grid_;
            QLabel* message_;
            int rows_ = 0;
        };

        QLineEdit* field(const std::string& text, const std::string& prompt = {})
        {
            auto* made = new LineField(qs(text));
            made->setPlaceholderText(qs(prompt));
            made->selectAll();
            return made;
        }
    }

    std::optional<Id> editSource(Host& host, const Source& source)
    {
        Store& store = host.vault().store();
        Box dialog(owner(host), "Source", source.id == 0 ? "New source" : "Source");
        dialog.addCancel();
        auto* accept = dialog.addButton(source.id == 0 ? "Create" : "Save", Box::Place::Accept);
        auto *title = field(source.title), *author = field(source.author), *year = field(source.year), *url = field(source.url, "https://…");
        auto* kind = new QComboBox;
        for (const char* each : Source::KINDS)
            kind->addItem(each);
        kind->setCurrentText(qs(source.kind));
        year->setFixedWidth(px(118));
        auto* description = new Sized<TextArea>(QSize(px(547), px(84)));
        setText(*description, source.description);
        auto* form = new Form;
        form->add("Title", title);
        form->add("Kind", kind, Qt::AlignLeft);
        form->add("Author", author);
        form->add("Year", year, Qt::AlignLeft);
        form->add("Address", url);
        form->add("Description", description);
        std::optional<Id> stored;
        form->storeBy(dialog, accept, [&] {
            Source changed = source;
            changed.title = str(title->text());
            changed.kind = str(kind->currentText());
            changed.author = str(author->text());
            changed.year = str(year->text());
            changed.url = str(url->text());
            changed.description = textOf(*description);
            stored = Sources(store).save(changed);
        });
        dialog.setContent(form);
        dialog.setFirst(title);
        (void)dialog.wait();
        return stored;
    }

    bool editCitation(Host& host, const Citation& citation)
    {
        Store& store = host.vault().store();
        const auto note = store.info(citation.noteId);
        Box dialog(owner(host), "Source", "A source of '" + (note ? note->title : std::string()) + "'");
        dialog.addCancel();
        auto* accept = dialog.addButton(citation.id == 0 ? "Add" : "Save", Box::Place::Accept);
        SourceList sources(store, QSize(px(480), px(220)));
        auto* make = toolButton("New source…", "A source that is not in the list yet", [&] {
            Source fresh;
            fresh.title = core::utils::trim(str(sources.filter->text()));
            sources.make(host, fresh);
        });
        auto *page = field(citation.page, "42 or 12–15; may stay empty"), *chapter = field(citation.chapter, "may stay empty"), *remark = field(citation.remark, "what the note has from there");
        auto* form = new Form;
        form->add("Page", page);
        form->add("Chapter", chapter);
        form->add("Remark", remark);
        sources.onChange([&] { accept->setEnabled(sources.selected().has_value()); });
        sources.show(citation.source.id);
        bool isStored = false;
        form->storeBy(dialog, accept, [&] {
            Citation changed = citation;
            changed.source = sources.selected().value();
            changed.page = str(page->text());
            changed.chapter = str(chapter->text());
            changed.remark = str(remark->text());
            (void)Sources(store).cite(changed);
            isStored = true;
        });
        dialog.setContent(column(px(10), {column(px(6), {row(px(6), {sources.filter, make}), sources.list}), form}));
        dialog.setFirst(citation.id == 0 ? sources.filter : page);
        (void)dialog.wait();
        return isStored;
    }

    std::optional<Id> showSources(Host& host, Id source)
    {
        Store& store = host.vault().store();
        Box dialog(owner(host), "Sources", "Sources, and the notes that refer to them");
        auto* close = dialog.addClose();
        std::optional<Id> chosen;
        SourceList sources(store, QSize(px(360), px(390)));
        auto* about = wrappedLabel("", "dim");
        auto* notes = new Sized<RowList>(QSize(px(360), px(240)));
        const auto open = [&, notes] {
            if (!notes->chosen().isValid())
                return;
            chosen = notes->chosenId();
            dialog.finish(close);
        };
        QObject::connect(notes, &QListWidget::itemDoubleClicked, notes, open);
        filterKeys(notes, [open](QKeyEvent& event) {
            if (event.key() != Qt::Key_Return && event.key() != Qt::Key_Enter)
                return false;
            open();
            return true;
        });
        auto* add = toolButton("New…", "Add a source", [&] { sources.make(host, {}); });
        auto* edit = toolButton("Edit…", "Change the source; the notes that refer to it stay as they are", [&] {
            if (const auto present = sources.selected(); present && editSource(host, *present))
                sources.show();
        });
        auto* visit = toolButton("Open the address", "Opens it in the browser", [&] {
            if (const auto present = sources.selected(); present && !present->url.empty())
                host.openExternally(present->url);
        });
        auto* remove = toolButton("Remove", "Remove a source that no note refers to", [&] {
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
            sources.show();
        });
        sources.onChange([&, about, notes, edit, visit, remove] {
            const auto present = sources.selected();
            notes->clear();
            if (present)
                for (const auto& each : Sources(store).to(present->id))
                {
                    const std::string place = each.place();
                    notes->add(twoLines(store.pathText(each.noteId), place + (place.empty() || each.remark.empty() ? "" : "; ") + each.remark), QVariant::fromValue<qlonglong>(each.noteId));
                }
            about->setText(qs(!present ? "Choose a source." : present->text() + (present->url.empty() ? "" : "\n" + present->url) + (present->description.empty() ? "" : "\n" + present->description)));
            edit->setEnabled(present.has_value());
            visit->setEnabled(present && !present->url.empty());
            remove->setEnabled(present.has_value());
        });
        sources.show(source);
        auto* both = row(px(12), {column(px(6), {sources.filter, sources.list, row(px(2), {add, edit, visit, spring(), remove})}), column(px(6), {about, styledLabel("Notes that refer to it; a double click opens one", "side-heading"), notes})});
        for (QWidget* half : both->findChildren<QWidget*>(Qt::FindDirectChildrenOnly))
            static_cast<QBoxLayout*>(both->layout())->setStretchFactor(half, 1);
        dialog.setContent(both);
        dialog.setFirst(sources.filter);
        (void)dialog.wait();
        return chosen;
    }
}
