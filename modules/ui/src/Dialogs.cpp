#include "treemd/ui/Dialogs.hpp"

#include <QCheckBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLineEdit>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <QScrollArea>
#include <QVBoxLayout>

#include "treemd/core/Templates.hpp"
#include "treemd/ui/Widgets.hpp"

namespace treemd::ui::dialogs
{
    using namespace treemd::core::utils;
    namespace
    {
        std::vector<QDialog*>& scopes()
        {
            static std::vector<QDialog*> open;
            return open;
        }

        /// The round sign at the right of the heading.
        class Sign : public QWidget
        {
        public:
            explicit Sign(Box::Icon icon) : icon_(icon) { setFixedSize(px(48), px(48)); }

        protected:
            void paintEvent(QPaintEvent*) override
            {
                QPainter painter(this);
                painter.setRenderHint(QPainter::Antialiasing);
                painter.setPen(Qt::NoPen);
                painter.setBrush(icon_ == Box::Icon::Error ? QColor("#cf3a34") : QColor("#2f7bd0"));
                painter.drawEllipse(rect());
                painter.scale(width() / 48.0, height() / 48.0);
                if (icon_ == Box::Icon::Error)
                {
                    painter.setPen(QPen(Qt::white, 5));
                    painter.drawLine(QPointF(16, 16), QPointF(32, 32));
                    painter.drawLine(QPointF(32, 16), QPointF(16, 32));
                    return;
                }
                QFont font = this->font();
                font.setPixelSize(34);
                font.setBold(true);
                painter.setFont(font);
                painter.setPen(Qt::white);
                painter.drawText(QRectF(0, 0, 48, 48), Qt::AlignCenter, icon_ == Box::Icon::Question ? "?" : "i");
            }

        private:
            Box::Icon icon_;
        };

        struct Pick
        {
            std::string title, detail;
            Id noteId = 0;
            Destination destination;
        };

        void fill(RowList& list, const std::vector<Pick>& picks)
        {
            list.clear();
            for (std::size_t i = 0; i < picks.size(); ++i)
            {
                Row row{{{{picks[i].title}}}, {}};
                if (!picks[i].detail.empty())
                    row.lines.push_back({{picks[i].detail, Run::Look::Small}});
                list.add(row, static_cast<qlonglong>(i));
            }
            if (!picks.empty())
                list.setCurrentRow(0);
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
        std::optional<Pick> pick(Host& host, const std::string& title, const std::string& header, const std::string& action, const std::function<std::vector<Pick>(const std::string&)>& find, bool searchable)
        {
            Box dialog(owner(host), title, header);
            dialog.addCancel();
            auto* accept = dialog.addButton(action, Box::Place::Accept);

            auto* field = new LineField;
            field->setPlaceholderText("Type a part of the title");
            auto* list = new RowList("Nothing found");
            list->setMinimumSize(px(520), px(320));
            std::vector<Pick> shown;
            const auto update = [&, list](const std::string& text) {
                shown = find(text);
                fill(*list, shown);
            };
            update("");
            QObject::connect(field, &QLineEdit::textChanged, list, [&update](const QString& text) { update(str(text)); });
            // The arrow keys move the selection while the field keeps the focus.
            filterKeys(field, [list](QKeyEvent& event) {
                const int step = event.key() == Qt::Key_Down ? 1 : event.key() == Qt::Key_Up ? -1 : event.key() == Qt::Key_PageDown ? 8 : event.key() == Qt::Key_PageUp ? -8 : 0;
                if (step == 0 || list->count() == 0)
                    return false;
                list->setCurrentRow(std::clamp(list->currentRow() + step, 0, list->count() - 1));
                return true;
            });
            QObject::connect(list, &QListWidget::itemDoubleClicked, &dialog, [&dialog, accept] { dialog.finish(accept); });

            field->setVisible(searchable);
            auto* content = column(6, {searchable ? field : nullptr, list});
            if (!searchable)
                delete field;
            dialog.setContent(content);
            dialog.setFirst(searchable ? static_cast<QWidget*>(field) : list);
            if (dialog.wait() != accept || !list->chosen().isValid())
                return std::nullopt;
            return shown[static_cast<std::size_t>(list->chosen().toLongLong())];
        }

        /// Which of the buttons was pressed; -1 if the dialog was closed.
        int message(QWidget* window, const std::string& heading, const std::string& text, Box::Icon icon, const std::vector<std::pair<std::string, Box::Place>>& buttons)
        {
            Box dialog(owner(window), APP_NAME, heading, icon);
            std::vector<QPushButton*> made;
            for (const auto& [name, place] : buttons)
                made.push_back(dialog.addButton(name, place));
            auto* content = wrappedLabel(text);
            content->setMinimumWidth(px(400));
            content->setMaximumWidth(px(640));
            content->setAlignment(Qt::AlignLeft | Qt::AlignTop);
            content->setTextInteractionFlags(Qt::TextSelectableByMouse);
            dialog.setContent(content);
            const auto pressed = std::ranges::find(made, dialog.wait());
            return pressed == made.end() ? -1 : static_cast<int>(pressed - made.begin());
        }
    }

    Scope::Scope(QDialog* dialog) { scopes().push_back(dialog); }
    Scope::~Scope() { scopes().pop_back(); }

    bool isOpen() { return !scopes().empty(); }

    QWidget* owner(Host& host) { return owner(host.widget()); }

    QWidget* owner(QWidget* widget)
    {
        for (auto dialog = scopes().rbegin(); dialog != scopes().rend(); ++dialog)
            if (*dialog != nullptr)
                return *dialog;
        return widget != nullptr ? widget->window() : nullptr;
    }

    // --- Box ------------------------------------------------------------------------------------------------------------

    Box::Box(QWidget* owner, const std::string& title, const std::string& heading, Icon icon) : QDialog(owner)
    {
        setWindowTitle(qs(title));
        setModal(true);
        auto* all = new QVBoxLayout(this);
        all->setContentsMargins(0, 0, 0, 0);
        all->setSpacing(0);
        const int edge = px(11);

        auto* top = new QFrame;
        setClass(top, "dialog-header");
        auto* line = new QHBoxLayout(top);
        line->setContentsMargins(edge, edge, edge, edge);
        heading_ = wrappedLabel(heading, "dialog-heading");
        heading_->setMinimumHeight(px(icon == Icon::None ? 52 : 48));
        line->addWidget(heading_, 1);
        if (icon != Icon::None)
            line->addWidget(new Sign(icon), 0, Qt::AlignVCenter);
        top->setVisible(!heading.empty());
        all->addWidget(top);

        middle_ = new QVBoxLayout;
        middle_->setContentsMargins(edge, edge, edge, edge);
        all->addLayout(middle_, 1);

        buttons_ = new QHBoxLayout;
        buttons_->setContentsMargins(edge, edge, edge, edge);
        buttons_->setSpacing(px(10));
        buttons_->addStretch(1);
        all->addLayout(buttons_);
    }

    void Box::setHeading(const std::string& text) { heading_->setText(qs(text)); }
    void Box::setContent(QWidget* content) { middle_->addWidget(content, 1); }

    QPushButton* Box::addButton(const std::string& text, Place place)
    {
        auto* made = button(text);
        made->setMinimumWidth(px(86));
        if (place == Place::Accept || (place == Place::Yes && std::ranges::none_of(placed_, [](const auto& each) { return each.first == Place::Accept; })))
            made->setDefault(true);
        connect(made, &QPushButton::clicked, this, [this, made] {
            if (!check_ || check_(made))
                finish(made);
        });
        const auto at = std::ranges::find_if(placed_, [place](const auto& each) { return each.first > place; });
        const auto index = static_cast<int>(at - placed_.begin());
        placed_.insert(at, {place, made});
        // The stretch stands behind those at the left edge.
        buttons_->insertWidget(index + (place == Place::Left ? 0 : 1), made);
        return made;
    }

    void Box::finish(QPushButton* button)
    {
        pressed_ = button;
        QDialog::done(button != nullptr ? Accepted : Rejected);
    }

    QPushButton* Box::wait()
    {
        pressed_ = nullptr;
        int widest = 0;
        for (const auto& each : placed_)
            widest = std::max(widest, each.second->sizeHint().width());
        for (const auto& each : placed_)
            each.second->setMinimumWidth(std::max(widest, each.second->minimumWidth()));
        if (!testAttribute(Qt::WA_Resized))
        {
            // As large as the content wants it, if the screen has the room; by itself Qt would stop at two thirds of the screen.
            QSize size = sizeHint();
            if (layout()->hasHeightForWidth())
                size.setHeight(layout()->totalHeightForWidth(size.width()));
            resize(size.boundedTo(screen()->availableSize() - QSize(0, px(40)))); // its title has to fit in, too
        }
        const Scope scope(this);
        exec();
        return pressed_;
    }

    void Box::keyPressEvent(QKeyEvent* event)
    {
        // Enter presses the button that has the focus, else the one that agrees.
        if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)
        {
            for (const auto& [place, button] : placed_)
                if (button->hasFocus() || (button->isDefault() && std::ranges::none_of(placed_, [](const auto& each) { return each.second->hasFocus(); })))
                {
                    if (button->isEnabled())
                        button->click();
                    return;
                }
            return;
        }
        QDialog::keyPressEvent(event);
    }

    void Box::showEvent(QShowEvent* event)
    {
        QDialog::showEvent(event);
        QWidget* first = first_;
        // Without a wish the first field of the content gets the keys; without a field the button that agrees, else the first one.
        for (int i = 0; first == nullptr && i < middle_->count(); ++i)
            if (QWidget* const content = middle_->itemAt(i)->widget())
                for (auto* each : QList<QWidget*>{content} + content->findChildren<QWidget*>())
                    if (first == nullptr && (each->focusPolicy() & Qt::TabFocus) && each->isEnabled() && each->isVisibleTo(this))
                        first = each;
        if (first == nullptr && !placed_.empty() && std::ranges::none_of(placed_, [](const auto& each) { return each.second->isDefault(); }))
            first = placed_.front().second;
        if (first != nullptr)
            first->setFocus();
    }

    // --- the simple ones ------------------------------------------------------------------------------------------------

    std::optional<Id> quickOpen(Host& host, const std::string& header)
    {
        const auto chosen = pick(host, "Notes", header, "Choose", [&host](const std::string& text) {
            std::vector<Pick> picks;
            for (const auto& note : host.vault().store().quickFind(text, 60))
                picks.push_back(Pick{note.alias.empty() ? note.title : note.title + "  (" + note.alias + ")", place(host, note), note.id, {}});
            return picks;
        }, true);
        return chosen ? std::optional(chosen->noteId) : std::nullopt;
    }

    std::optional<Id> chooseRecent(Host& host, const std::vector<NoteInfo>& notes)
    {
        const auto chosen = pick(host, "Recently opened", "Which note do you want to go back to?", "Open", [&](const std::string& text) {
            std::vector<Pick> picks;
            for (const auto& note : notes)
                if (searchKey(note.title).find(searchKey(trim(text))) != std::string::npos)
                    picks.push_back(Pick{note.title, place(host, note), note.id, {}});
            return picks;
        }, true);
        return chosen ? std::optional(chosen->noteId) : std::nullopt;
    }

    std::optional<std::size_t> chooseHeading(Host& host, const std::vector<md::Heading>& headings)
    {
        const auto chosen = pick(host, "Contents", "Which heading do you want to go to?", "Go", [&](const std::string& text) {
            std::vector<Pick> picks;
            for (std::size_t i = 0; i < headings.size(); ++i)
                if (searchKey(headings[i].text).find(searchKey(trim(text))) != std::string::npos)
                    picks.push_back(Pick{std::string(static_cast<std::size_t>(headings[i].level - 1) * 4, ' ') + headings[i].text, "H" + std::to_string(headings[i].level), static_cast<Id>(i), {}});
            return picks;
        }, true);
        return chosen ? std::optional(static_cast<std::size_t>(chosen->noteId)) : std::nullopt;
    }

    std::optional<TemplateChoice> chooseTemplate(Host& host)
    {
        const auto templates = host.vault().store().notesWithTag(TEMPLATE_TAG);
        if (templates.empty())
        {
            inform(host, "There is no template yet.", "Give a note the tag 'template', and new notes can be made of it. {{date}}, {{time}}, {{weekday}} and {{title}} in it are filled in, and the caret goes to {{cursor}}. "
                                                      "A template with the title 'Daily note' is used for daily notes.");
            return std::nullopt;
        }
        const auto chosen = pick(host, "Template", "Which template should the new note be made of?", "Next", [&](const std::string& text) {
            std::vector<Pick> picks;
            for (const auto& note : templates)
                if (searchKey(note.title).find(searchKey(trim(text))) != std::string::npos)
                    picks.push_back(Pick{note.title, place(host, note), note.id, {}});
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
            std::vector<Pick> picks;
            for (const auto& note : notes)
                picks.push_back(Pick{host.vault().store().pathText(note.id), "Changed " + formatTime(note.updatedAt), note.id, {}});
            return picks;
        }, false);
        return chosen ? std::optional(chosen->noteId) : std::nullopt;
    }

    std::optional<CopyChoice> askCopy(Host& host, const NoteInfo& note)
    {
        Box dialog(owner(host), APP_NAME, "Duplicate '" + note.title + "'");
        dialog.addCancel();
        auto* accept = dialog.addButton("Duplicate", Box::Place::Accept);
        auto* title = new LineField(qs(titleOfCopy(host.vault().store(), note)));
        title->setPlaceholderText("Title");
        title->setMinimumWidth(px(400));
        auto* details = new QCheckBox("Also its tags, properties and sources");
        dialog.setContent(column(8, {row(8, {label("Title:"), title}), details, styledLabel("The new note has the same text and the files that the text shows or links to.", "dim small")}));
        QObject::connect(title, &QLineEdit::textChanged, accept, [accept](const QString& now) { accept->setEnabled(!trim(str(now)).empty()); });
        title->selectAll();
        dialog.setFirst(title);
        if (dialog.wait() != accept)
            return std::nullopt;
        return CopyChoice{trim(str(title->text())), details->isChecked()};
    }

    std::optional<Destination> chooseDestination(Host& host, const std::vector<NoteInfo>& moved)
    {
        // All trees, each followed by its notes in the order of the tree, without the notes that move and what is below them.
        std::vector<Pick> all;
        Store& store = host.vault().store();
        for (const auto& tree : store.trees())
        {
            all.push_back(Pick{tree.name, "Tree, at the top level", 0, {tree.id, std::nullopt}});
            const std::function<void(std::optional<Id>, const std::string&)> add = [&](std::optional<Id> parent, const std::string& path) {
                for (const auto& note : store.children(tree.id, parent))
                {
                    if (std::ranges::contains(moved, note.id, &NoteInfo::id))
                        continue;
                    all.push_back(Pick{note.title, path, note.id, {tree.id, note.id}});
                    if (note.childCount > 0)
                        add(note.id, path + " / " + note.title);
                }
            };
            add(std::nullopt, tree.name);
        }
        const std::string question = moved.size() == 1 ? "Where should '" + moved.front().title + "' go? It becomes the last note there." : "Where should the " + std::to_string(moved.size()) + " notes go? They become the last ones there.";
        const auto chosen = pick(host, moved.size() == 1 ? "Move a note" : "Move notes", question, "Move", [&all](const std::string& text) {
            const std::string wanted = searchKey(trim(text));
            std::vector<Pick> picks;
            for (const auto& each : all)
                if (wanted.empty() || searchKey(each.title).find(wanted) != std::string::npos)
                    picks.push_back(each);
            return picks;
        }, true);
        return chosen ? std::optional(chosen->destination) : std::nullopt;
    }

    bool showTrash(Host& host)
    {
        bool changed = false;
        Box dialog(owner(host), "Trash", "Deleted notes stay here until they are removed for good.");
        dialog.addClose();
        auto* list = new RowList("The trash is empty.");
        list->setMinimumSize(px(520), px(320));
        std::vector<Pick> picks;
        const auto update = [&, list] {
            picks.clear();
            for (const auto& note : host.vault().store().trash())
                picks.push_back(Pick{note.title, "Deleted " + formatTime(note.deletedAt) + " from " + place(host, note), note.id, {}});
            fill(*list, picks);
        };
        const auto selected = [&, list]() -> Id { return list->chosen().isValid() ? picks[static_cast<std::size_t>(list->chosenId())].noteId : 0; };
        const auto act = [&](const std::function<void()>& action) {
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
        auto* restore = button("Restore", [&] {
            if (const Id id = selected())
                act([&] { host.vault().restoreNote(id); });
        });
        auto* remove = button("Delete for good", [&] {
            const Id id = selected();
            if (id != 0 && confirm(host, "Delete this note for good?", "The note, the notes below it and their attachments cannot be brought back.", "Delete"))
                act([&] { host.vault().purgeNote(id); });
        });
        auto* empty = button("Empty the trash", [&, list] {
            if (list->count() > 0 && confirm(host, "Delete all notes in the trash for good?", "The notes and their attachments cannot be brought back.", "Delete all"))
                act([&] { host.vault().emptyTrash(); });
        });
        // Nothing to do without a selected note, or without any.
        const auto enable = [list, restore, remove] {
            restore->setEnabled(list->chosen().isValid());
            remove->setEnabled(list->chosen().isValid());
        };
        QObject::connect(list, &QListWidget::itemSelectionChanged, list, enable);
        update();
        enable();
        dialog.setContent(column(8, {list, row(6, {restore, remove, spring(), empty})}));
        (void)dialog.wait();
        return changed;
    }

    std::optional<std::string> askText(Host& host, const std::string& header, const std::string& label, const std::string& initial) { return askText(host.widget(), header, label, initial); }

    std::optional<std::string> askText(QWidget* window, const std::string& header, const std::string& label, const std::string& initial)
    {
        Box dialog(owner(window), APP_NAME, header);
        dialog.addCancel();
        auto* accept = dialog.addButton("OK", Box::Place::Accept);
        auto* field = new LineField(qs(initial));
        field->setMinimumWidth(px(260));
        field->selectAll();
        dialog.setContent(row(10, {ui::label(label), field}));
        dialog.setFirst(field);
        if (dialog.wait() != accept || trim(str(field->text())).empty())
            return std::nullopt;
        return trim(str(field->text()));
    }

    bool confirm(Host& host, const std::string& header, const std::string& text, const std::string& action)
    {
        return message(host.widget(), header, text, Box::Icon::Question, {{action, Box::Place::Accept}, {"Cancel", Box::Place::Cancel}}) == 0;
    }

    std::optional<bool> ask(Host& host, const std::string& header, const std::string& text, const std::string& yes, const std::string& no, bool mayCancel)
    {
        std::vector<std::pair<std::string, Box::Place>> names{{yes, Box::Place::Yes}, {no, mayCancel ? Box::Place::No : Box::Place::Cancel}};
        if (mayCancel)
            names.emplace_back("Cancel", Box::Place::Cancel);
        const int answer = message(host.widget(), header, text, Box::Icon::Question, names);
        if (answer == 0)
            return true;
        return answer == 1 || !mayCancel ? std::optional(false) : std::nullopt;
    }

    std::optional<bool> askWithDescendants(Host& host, const std::string& header, const std::string& text, int descendants)
    {
        return ask(host, header, text, descendants == 1 ? "Also the note below it" : "Also all " + std::to_string(descendants) + " notes below it", "This note only", true);
    }

    void inform(Host& host, const std::string& header, const std::string& text) { (void)message(host.widget(), header, text, Box::Icon::Information, {{"OK", Box::Place::Accept}}); }
    void showError(Host& host, const std::string& header, const std::string& text) { showError(host.widget(), header, text); }
    void showError(QWidget* window, const std::string& header, const std::string& text) { (void)message(window, header, text, Box::Icon::Error, {{"OK", Box::Place::Accept}}); }

    void showHelp(Host& host)
    {
        static constexpr const char* keys[][2] = {
            {"Ctrl+N, Ctrl+Shift+N", "New note behind the selected one, below it"},
            {"Ctrl+Shift+D, Ctrl+Shift+U", "Note of today, new note from a template"},
            {"Ctrl+P", "Open a note by its title"},
            {"Ctrl+Shift+O", "Go to a heading of the note"},
            {"Ctrl+Shift+F, Ctrl+F", "Search all notes, find in the note or the sheet"},
            {"Shift+F3", "Put a search together from conditions, and keep it under a name"},
            {"Shift+F4", "The sheets of the tree"},
            {"F2, Ctrl+D, Alt+Down", "In a sheet: change the cell, fill down, choose from the allowed values or filter"},
            {"Alt+Enter", "In a cell that is being written: a new line"},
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
            {"Shift+click, Ctrl+Shift+click", "In the tree: select the notes up to this one, select one more"},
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
            {"Ctrl+Z, Ctrl+Y", "Undo, redo; in the tree: of what was moved or deleted there"},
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
        Box dialog(owner(host), "Keys", std::string("Keys of ") + APP_NAME);
        dialog.addClose();
        auto* content = new QWidget;
        auto* grid = new QGridLayout(content);
        grid->setContentsMargins(0, 0, px(10), 0);
        grid->setHorizontalSpacing(18);
        grid->setVerticalSpacing(5);
        int row = 0;
        for (const auto& [key, meaning] : keys)
        {
            grid->addWidget(styledLabel(key, "hit-title"), row, 0);
            grid->addWidget(label(meaning), row++, 1);
        }
        auto* scroll = new ScrollColumn(content);
        const int room = dialog.screen()->availableGeometry().height() - px(200);
        scroll->setMinimumSize(content->sizeHint().width() + px(20), std::min(content->sizeHint().height(), room));
        dialog.setContent(scroll);
        (void)dialog.wait();
    }
}
