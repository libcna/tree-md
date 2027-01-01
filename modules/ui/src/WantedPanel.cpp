#include "treemd/ui/WantedPanel.hpp"

#include <algorithm>
#include <array>

#include <QLineEdit>
#include <QMenu>

#include "treemd/ui/Dialogs.hpp"

namespace treemd::ui
{
    using treemd::core::WantedNote;
    using treemd::core::NoteInfo;
    using treemd::core::Store;

    namespace
    {
        constexpr int MOST_HINTS = 8;
        constexpr const char* ORDER = "wanted.order"; ///< the setting; its value is one of KEYS
        constexpr std::array<const char*, 3> KEYS{"name", "newest", "oldest"}, NAMES{"By name", "Newest first", "Oldest first"}; // as in Order

        /// @p there are the notes of the tree that are called so already.
        std::string originOf(const WantedNote& wanted, const std::vector<NoteInfo>& there)
        {
            const std::string links = wanted.links == 0 ? "" : wanted.links == 1 ? "linked in 1 note" : "linked in " + std::to_string(wanted.links) + " notes";
            const std::string origin = wanted.byLink ? links : links.empty() ? "added by you" : "added by you, " + links;
            if (there.empty())
                return origin;
            return (there.front().alias.empty() ? "a note is called so now; " : "also an alias of '" + there.front().title + "'; ") + origin;
        }
    }

    WantedPanel::WantedPanel(Host& host, std::function<Id()> treeShown) : host_(host), treeShown_(std::move(treeShown))
    {
        setClass(this, "side-bar");
        field_ = new LineField;
        field_->setPlaceholderText("Name of a note to be made");
        setTip(field_, "Notes that you want to make in this tree one day. A link to a note that is not there puts its name here by itself.");
        QObject::connect(field_, &QLineEdit::textChanged, this, [this] { refresh(); });
        QObject::connect(field_, &QLineEdit::returnPressed, this, [this] { add(); });
        auto* line = row(4, {field_, button("Add", [this] { add(); })});
        line->layout()->setContentsMargins(6, 6, 6, 6);
        hints_ = column(1, {});
        hints_->layout()->setContentsMargins(8, 0, 8, 2);
        heading_ = styledLabel("", "side-heading");
        heading_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        order_ = new MenuButton;
        setClass(order_, "tool-button");
        order_->setFocusPolicy(Qt::NoFocus);
        setTip(order_, "The order of the list: by name, or by the time when the names came into it");
        order_->setMenu(new QMenu(order_));
        for (std::size_t i = 0; i < KEYS.size(); ++i)
            order_->menu()->addAction(NAMES[i], this, [this, i] {
                host_.vault().store().setSetting(ORDER, KEYS[i]);
                refresh();
            });
        order_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        auto* heading = row(4, {heading_, order_});
        static_cast<QBoxLayout*>(heading->layout())->setStretch(0, 1);
        heading->layout()->setContentsMargins(8, 0, 4, 2);

        list_ = new RowList;
        list_->setContextMenuPolicy(Qt::CustomContextMenu);
        QObject::connect(list_, &QWidget::customContextMenuRequested, this, [this](QPoint place) { showMenu(list_->viewport()->mapToGlobal(place)); });
        const auto act = [this](Host::Command command) {
            return [this, command] {
                if (const auto id = selected())
                    host_.command(command, *id);
            };
        };
        filterKeys(list_, [this](QKeyEvent& event) {
            const auto id = selected();
            const bool isEnter = event.key() == Qt::Key_Return || event.key() == Qt::Key_Enter;
            if (!id || (!isEnter && event.key() != Qt::Key_Delete))
                return false;
            host_.command(isEnter ? Host::Command::CreateWanted : Host::Command::RemoveWanted, *id);
            return true;
        });
        QObject::connect(list_, &QListWidget::itemDoubleClicked, this, act(Host::Command::CreateWanted));
        create_ = toolButton("Create the note", "Make the selected note and take its name off the list (Enter)", act(Host::Command::CreateWanted));
        remove_ = toolButton("Remove", "Take the name off the list (Delete)", act(Host::Command::RemoveWanted));
        QObject::connect(list_, &QListWidget::itemSelectionChanged, this, [this] { mark(); });
        mark();
        auto* actions = row(2, {create_, spring(), remove_});

        auto* all = new QVBoxLayout(this);
        all->setContentsMargins(0, 0, 0, 0);
        all->setSpacing(0);
        for (QWidget* part : {static_cast<QWidget*>(line), static_cast<QWidget*>(hints_), static_cast<QWidget*>(heading)})
            all->addWidget(part);
        all->addWidget(list_, 1);
        all->addWidget(actions);
    }

    void WantedPanel::mark()
    {
        create_->setEnabled(selected().has_value());
        remove_->setEnabled(selected().has_value());
    }

    WantedPanel::Order WantedPanel::order() const
    {
        const auto known = std::ranges::find(KEYS, host_.vault().store().setting(ORDER));
        return known == KEYS.end() ? Order::ByName : static_cast<Order>(known - KEYS.begin());
    }

    std::optional<Id> WantedPanel::selected() const { return list_->chosen().isValid() ? std::optional(list_->chosenId()) : std::nullopt; }

    void WantedPanel::showMenu(QPoint screen)
    {
        auto* menu = new QMenu(this);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        const auto put = [&](const char* text, Host::Command command) {
            menu->addAction(text, this, [this, command] {
                if (const auto id = selected())
                    host_.command(command, *id);
            });
        };
        put("Create the note", Host::Command::CreateWanted);
        put("Create it below the note that is shown", Host::Command::CreateWantedBelow);
        put("Notes with a link to it…", Host::Command::ShowWantedLinks);
        put("Remove from the list", Host::Command::RemoveWanted);
        menu->popup(screen);
    }

    void WantedPanel::focusField()
    {
        field_->setFocus();
        field_->selectAll();
    }

    void WantedPanel::add()
    {
        Store& store = host_.vault().store();
        const std::string name = core::utils::trim(str(field_->text()));
        if (name.empty() || treeShown_() == 0)
            return;
        try
        {
            const Id tree = treeShown_();
            const auto there = store.wantedNamed(tree, name) ? std::vector<NoteInfo>() : store.notesNamed(tree, name);
            if (!there.empty())
            {
                const NoteInfo& first = there.front();
                const std::string text = "'" + store.pathText(first.id) + "' " + (first.alias.empty() ? "has this title already. When there are two such notes, links to the name may ask which one is meant."
                                                                                                    : "has this name as an alias. Links to it lead there until the new note is made.");
                if (!dialogs::confirm(host_, "Do you want another note called '" + name + "'?", text, "Add to the list"))
                    return;
            }
            const bool added = store.addWanted(tree, name, !there.empty());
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
        clear(hints_->layout());
        hints_->setVisible(!typed.empty());
        if (typed.empty())
            return;
        Store& store = host_.vault().store();
        const auto notes = store.quickFind(typed, MOST_HINTS, treeShown_());
        std::string state = notes.empty() ? "No note of this tree is called so." : "Notes of this tree with similar names:";
        if (store.wantedNamed(treeShown_(), typed))
            state = "This name is in the list already.";
        else if (const auto there = store.notesNamed(treeShown_(), typed); !there.empty())
            state = there.front().alias.empty() ? "There is a note of this name already." : "A note has this name as an alias already.";
        hints_->layout()->addWidget(wrappedLabel(state, "dim small"));
        for (const auto& note : notes)
        {
            auto* name = toolButton(note.title, "Open " + store.pathText(note.id), [this, id = note.id] { host_.openNote(id, false); });
            setClass(name, "link-button");
            hints_->layout()->addWidget(row(6, {name, note.alias.empty() ? nullptr : styledLabel(note.alias, "dim small"), spring()}));
        }
    }

    void WantedPanel::refresh()
    {
        const std::string typed = core::utils::trim(str(field_->text()));
        showHints(typed);
        const auto before = selected();
        Store& store = host_.vault().store();
        const auto all = store.wantedNotes(treeShown_());
        std::vector<WantedNote> shown;
        std::ranges::copy_if(all, std::back_inserter(shown), [key = core::utils::searchKey(typed)](const WantedNote& wanted) { return core::utils::searchKey(wanted.title).contains(key); });
        // They come by their names, and those of the same time stay so.
        const Order wish = order();
        order_->setText(NAMES[static_cast<std::size_t>(wish)]);
        if (wish != Order::ByName)
            std::ranges::stable_sort(shown, [wish](const WantedNote& a, const WantedNote& b) { return wish == Order::NewestFirst ? a.createdAt > b.createdAt : a.createdAt < b.createdAt; });
        list_->setPlaceholder(all.empty() ? "No note is wanted in this tree." : "No wanted note is called so.");
        list_->clear();
        for (const auto& wanted : shown)
        {
            // The day on which the name has come into the list is told where that is the order.
            const std::string day = wish == Order::ByName ? "" : core::utils::formatTime(wanted.createdAt).substr(0, 10) + "; ";
            auto* item = list_->add({.lines = {{{wanted.title, Run::Look::Bold}}, {{day + originOf(wanted, wanted.exists ? store.notesNamed(wanted.treeId, wanted.title) : std::vector<NoteInfo>()), Run::Look::Small}}}, .end = {}, .snippet = {}}, QVariant::fromValue<qlonglong>(wanted.id));
            if (before == wanted.id)
                list_->setCurrentItem(item);
        }
        mark();
        const auto tree = store.tree(treeShown_());
        heading_->setText(tree ? qs("Wanted in " + tree->name + " (" + std::to_string(all.size()) + ")") : QString());
    }
}
