#include "treemd/ui/NoteTree.hpp"

#include <algorithm>
#include <functional>

#include <QApplication>
#include <QDrag>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>

#include "treemd/ui/NoteLook.hpp"

namespace treemd::ui
{
    namespace
    {
        constexpr const char* NOTE_FORMAT = "application/x-tree-md-note"; ///< of a note that is dragged: the key of its panel and its number

        // What a row knows of its note, besides its text.
        enum Data
        {
            NoteId = Qt::UserRole,
            Icon,
            Color,
            Protected
        };

        QAction* add(QMenu* menu, const std::string& text, std::function<void()> action)
        {
            return menu->addAction(plain(text), menu, [action = std::move(action)] { action(); });
        }
    }

    /// The notes as rows, with everything that the mouse and the keys do there.
    class NoteTree::View : public QTreeWidget
    {
    public:
        explicit View(NoteTree& tree) : tree_(tree)
        {
            setHeaderHidden(true);
            setItemDelegate(new Painter(this));
            setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
            setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
            setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
            header()->setStretchLastSection(false);
            header()->setSectionResizeMode(QHeaderView::ResizeToContents);
            setUniformRowHeights(true);
            setDragEnabled(true);
            setAcceptDrops(true);
            setDragDropMode(QAbstractItemView::DragDrop);
            setDropIndicatorShown(false); // the rows show it
            setSelectionMode(QAbstractItemView::ExtendedSelection);
            setFocusPolicy(Qt::TabFocus); // a click gives it the keys too, but not one that asks for the menu or for another tab
        }

        [[nodiscard]] Id noteAt(QPoint place) const
        {
            const QTreeWidgetItem* item = itemAt(place);
            return item != nullptr ? item->data(0, NoteId).toLongLong() : 0;
        }
        /// Typing does not choose notes.
        void keyboardSearch(const QString&) override {}

    protected:
        /// The whole row is the note, also to the right of its title, as far as the view goes.
        void resizeEvent(QResizeEvent* event) override
        {
            QTreeWidget::resizeEvent(event);
            header()->setMinimumSectionSize(viewport()->width());
            header()->resizeSections(QHeaderView::ResizeToContents);
        }

        void drawRow(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override
        {
            const Theme& t = theme();
            const bool isSelected = selectionModel()->isSelected(index);
            const Id note = index.data(NoteId).toLongLong();
            const bool isMeant = note == tree_.pointed_ || (note == target_ && where_ == Drop::Into);
            const QRect row(0, option.rect.top(), viewport()->width(), option.rect.height());
            painter->fillRect(row, isMeant ? t.target : !isSelected ? t.field : hasFocus() ? t.accent : t.selectionUnfocused);
            QTreeWidget::drawRow(painter, option, index);
            if (note == target_ && where_ != Drop::Into)
                painter->fillRect(QRect(row.left(), where_ == Drop::Before ? row.top() : row.bottom() - 1, row.width(), 2), t.link);
        }

        void mousePressEvent(QMouseEvent* event) override
        {
            const Id note = noteAt(event->position().toPoint());
            // Selecting would open the note in the present tab, which is neither what the menu is asked for nor another tab.
            if (event->button() == Qt::RightButton)
                return event->accept();
            if (note != 0 && event->button() == Qt::LeftButton && event->modifiers().testFlags(Qt::ControlModifier | Qt::ShiftModifier))
            {
                event->accept();
                isOtherClick_ = true;
                setFocus(Qt::MouseFocusReason);
                QTreeWidgetItem* const item = itemAt(event->position().toPoint());
                setCurrentItem(item, 0, QItemSelectionModel::Toggle);
                anchor_ = note;
                return;
            }
            if (note != 0 && event->button() == Qt::LeftButton && event->modifiers() & Qt::ShiftModifier)
            {
                event->accept();
                isOtherClick_ = true;
                setFocus(Qt::MouseFocusReason);
                return selectTo(itemAt(event->position().toPoint()));
            }
            if (note != 0 && (event->button() == Qt::MiddleButton || (event->button() == Qt::LeftButton && event->modifiers() & Qt::ControlModifier)))
            {
                event->accept();
                isOtherClick_ = true;
                return tree_.host_.command(Host::Command::OpenInNewTab, note);
            }
            setFocus(Qt::MouseFocusReason);
            if (note == 0)
            {
                // Beside the notes. The one that is shown stays selected, but no others.
                event->accept();
                isOtherClick_ = true;
                return selectOne();
            }
            // The arrow stands a little to the right of where Qt expects it.
            if (QTreeWidgetItem* const item = itemAt(event->position().toPoint()); item != nullptr && item->childCount() > 0 && event->button() == Qt::LeftButton)
                if (const int x = event->position().toPoint().x(), left = visualItemRect(item).left(); x >= left - indentation() && x < left + indentation() / 2)
                {
                    event->accept();
                    isOtherClick_ = true;
                    return item->setExpanded(!item->isExpanded());
                }
            isOtherClick_ = false;
            QTreeWidget::mousePressEvent(event);
        }
        void mouseMoveEvent(QMouseEvent* event) override
        {
            if (!isOtherClick_)
                QTreeWidget::mouseMoveEvent(event);
        }
        void mouseReleaseEvent(QMouseEvent* event) override
        {
            if (!std::exchange(isOtherClick_, false))
                QTreeWidget::mouseReleaseEvent(event);
        }
        void contextMenuEvent(QContextMenuEvent* event) override
        {
            // The key for the menu means the selected note.
            const Id pointed = event->reason() == QContextMenuEvent::Mouse ? noteAt(event->pos()) : 0;
            tree_.showMenu(pointed, event->globalPos());
            event->accept();
        }

        void keyPressEvent(QKeyEvent* event) override
        {
            const auto note = tree_.selected();
            if ((event->modifiers() & ~Qt::KeypadModifier) == Qt::ShiftModifier)
                for (const auto& [key, action] : {std::pair{Qt::Key_Up, MoveUp}, {Qt::Key_Down, MoveDown}, {Qt::Key_Home, MoveHome}, {Qt::Key_End, MoveEnd}, {Qt::Key_PageUp, MovePageUp}, {Qt::Key_PageDown, MovePageDown}})
                    if (event->key() == key)
                        return selectTo(itemFromIndex(moveCursor(action, Qt::NoModifier)));
            if ((event->modifiers() & ~Qt::ShiftModifier) == Qt::ControlModifier && (event->key() == Qt::Key_Z || event->key() == Qt::Key_Y))
                return tree_.host_.command(event->key() == Qt::Key_Y || event->modifiers() & Qt::ShiftModifier ? Host::Command::RedoMove : Host::Command::UndoMove);
            if (note && !(event->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)))
            {
                if (event->key() == Qt::Key_F2 && !(event->modifiers() & Qt::ShiftModifier))
                    return tree_.host_.command(Host::Command::Rename, *note);
                if (event->key() == Qt::Key_Delete)
                    return tree_.run(Host::Command::Trash);
                if (event->key() == Qt::Key_Escape && tree_.selection().size() > 1)
                    return selectOne();
                if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)
                    return tree_.host_.openNote(*note, false);
            }
            QTreeWidget::keyPressEvent(event);
        }

        void startDrag(Qt::DropActions) override
        {
            const auto notes = tree_.selection();
            if (notes.empty())
                return;
            // On X11 another program asks for the content only after the note was dropped, when exec() is over. Qt deletes the drag.
            auto* const drag = new QDrag(this);
            drag->setMimeData(tree_.contentOf(notes).release());
            drag->exec(Qt::MoveAction | Qt::CopyAction, Qt::MoveAction);
        }
        void dragEnterEvent(QDragEnterEvent* event) override
        {
            if (!tree_.notesIn(*event->mimeData()).empty())
                event->accept();
        }
        void dragMoveEvent(QDragMoveEvent* event) override
        {
            QTreeWidget::dragMoveEvent(event); // scrolls at the edges
            const auto moved = tree_.notesIn(*event->mimeData());
            const QPoint place = event->position().toPoint();
            target_ = noteAt(place);
            if (moved.empty() || std::ranges::contains(moved, target_))
                target_ = 0;
            where_ = placeIn(place);
            event->setDropAction(Qt::MoveAction);
            event->setAccepted(target_ != 0);
            viewport()->update();
        }
        void dragLeaveEvent(QDragLeaveEvent* event) override
        {
            QTreeWidget::dragLeaveEvent(event);
            target_ = 0;
            viewport()->update();
        }
        void dropEvent(QDropEvent* event) override
        {
            const auto moved = tree_.notesIn(*event->mimeData());
            const Id target = noteAt(event->position().toPoint());
            target_ = 0;
            viewport()->update();
            if (moved.empty() || target == 0)
                return;
            event->setDropAction(Qt::MoveAction);
            event->accept();
            // When the drag is over: the rows are made anew by it.
            later(this, [this, moved, target, where = placeIn(event->position().toPoint())] { tree_.drop(moved, target, where); });
            stopAutoScroll();
            setState(NoState);
        }

        void selectionChanged(const QItemSelection& now, const QItemSelection& before) override
        {
            if (const auto items = selectedItems(); items.size() == 1)
                anchor_ = items.front()->data(0, NoteId).toLongLong();
            QTreeWidget::selectionChanged(now, before);
        }

    private:
        /// All notes from the one where the selection began to this one. Qt would begin at the last one that was clicked, also
        /// after another one was opened from elsewhere.
        void selectTo(QTreeWidgetItem* item)
        {
            if (item == nullptr)
                return;
            const auto found = tree_.items_.find(anchor_);
            QTreeWidgetItem* const from = found != tree_.items_.end() && !visualItemRect(found->second).isEmpty() ? found->second : item;
            const bool isDown = visualItemRect(from).top() <= visualItemRect(item).top();
            QItemSelection all;
            for (QTreeWidgetItem* each = from; each != nullptr; each = isDown ? itemBelow(each) : itemAbove(each))
            {
                all.select(indexFromItem(each), indexFromItem(each));
                if (each == item)
                    break;
            }
            setCurrentItem(item, 0, QItemSelectionModel::NoUpdate);
            selectionModel()->select(all, QItemSelectionModel::ClearAndSelect);
            scrollToItem(item);
        }
        /// If there are several, only the one that was chosen last stays selected, and is shown.
        void selectOne()
        {
            if (selectedItems().size() > 1)
                if (const auto note = tree_.selected())
                    setCurrentItem(tree_.items_.at(*note));
        }
        [[nodiscard]] Drop placeIn(QPoint place) const
        {
            const QRect row = visualItemRect(itemAt(place));
            const double at = (place.y() - row.top()) / std::max(1.0, static_cast<double>(row.height()));
            return at < 0.28 ? Drop::Before : at > 0.72 ? Drop::Behind : Drop::Into;
        }

        /// The lock, the mark and the title of a note.
        class Painter : public QStyledItemDelegate
        {
        public:
            using QStyledItemDelegate::QStyledItemDelegate;
            void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override
            {
                const Theme& t = theme();
                const bool isAccent = option.state & QStyle::State_Selected && option.widget->hasFocus();
                QRect room = option.rect.adjusted(edge(), 0, 0, 0);
                if (index.data(Protected).toBool())
                {
                    drawLock(*painter, QRectF(room.left(), room.center().y() - px(11) / 2.0, px(8), px(11)), t.lock);
                    room.setLeft(room.left() + px(8) + space());
                }
                const std::string icon = str(index.data(Icon).toString()), color = str(index.data(Color).toString());
                if (const int wide = noteMarkWidth(icon, color, option.font); wide > 0)
                {
                    painter->save();
                    painter->setFont(option.font);
                    painter->setPen(isAccent ? t.textOnAccent : t.text);
                    paintNoteMark(*painter, QRect(room.left(), room.top(), wide, room.height()), icon, color);
                    painter->restore();
                    room.setLeft(room.left() + wide + space());
                }
                painter->setFont(option.font);
                painter->setPen(isAccent ? t.textOnAccent : t.text);
                painter->drawText(room, Qt::AlignVCenter | Qt::AlignLeft | Qt::TextSingleLine, index.data().toString());
            }
            [[nodiscard]] QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override
            {
                const QFontMetrics metrics(option.font);
                const int mark = noteMarkWidth(str(index.data(Icon).toString()), str(index.data(Color).toString()), option.font);
                return {edge() + (index.data(Protected).toBool() ? px(8) + space() : 0) + (mark > 0 ? mark + space() : 0) + metrics.horizontalAdvance(index.data().toString()) + 2 * space(),
                        metrics.height() + 1 + 2 * static_cast<int>(std::lround(letterSize() * 0.25))};
            }

        private:
            static int space() { return 4; }
            static int edge() { return static_cast<int>(std::lround(letterSize() * 0.85)); } ///< between the arrow and the title
        };

        NoteTree& tree_;
        Id target_ = 0; ///< the note below what is dragged
        Drop where_ = Drop::Into;
        bool isOtherClick_ = false; ///< the button that is held has opened another tab
        Id anchor_ = 0; ///< where the selection of several notes began
    };

    NoteTree::NoteTree(Host& host) : host_(host), key_(QByteArray::fromStdString(core::utils::newUuid()))
    {
        setClass(this, "side-bar");
        treeButton_ = new MenuButton("Tree");
        setTip(treeButton_, "Choose the tree whose notes are shown; make, rename and delete trees");
        treeButton_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        treeButton_->setMenu(new QMenu(treeButton_));
        auto* top = row(2, {treeButton_, toolButton("▦", "The sheets of this tree: tables with formulas and charts (Shift+F4)", [this] { host_.command(Host::Command::Sheets, treeId_); }),
                            toolButton("+", "New note behind the selected one (Ctrl+N)", [this] { host_.command(Host::Command::NewSibling); }),
                            toolButton("+↳", "New note below the selected one (Ctrl+Shift+N)", [this] { host_.command(Host::Command::NewChild); })});
        top->layout()->setContentsMargins(px(6), px(4), px(6), px(4));

        view_ = new View(*this);
        QObject::connect(view_, &QTreeWidget::itemSelectionChanged, this, [this] {
            if (syncing_)
                return;
            if (const auto notes = selection(); notes.size() == 1)
                host_.openNote(notes.front(), false);
            else if (!notes.empty())
                host_.showStatus(std::to_string(notes.size()) + " notes are selected.");
        });
        const auto expanded = [this](const QTreeWidgetItem* item, bool isExpanded) {
            if (!syncing_)
                host_.vault().store().setExpanded(item->data(0, NoteId).toLongLong(), isExpanded);
        };
        QObject::connect(view_, &QTreeWidget::itemExpanded, this, [expanded](QTreeWidgetItem* item) { expanded(item, true); });
        QObject::connect(view_, &QTreeWidget::itemCollapsed, this, [this, expanded](QTreeWidgetItem* item) {
            expanded(item, false);
            if (syncing_ || view_->selectedItems().size() < 2)
                return;
            // Nothing is done with notes that nobody sees to be selected.
            const bool wasSyncing = std::exchange(syncing_, true);
            for (QTreeWidgetItem* each : view_->selectedItems())
                for (const QTreeWidgetItem* above = each->parent(); above != nullptr; above = above->parent())
                    if (above == item)
                        each->setSelected(false);
            syncing_ = wasSyncing;
            if (view_->selectedItems().isEmpty())
                view_->setCurrentItem(item);
        });

        const auto act = [this](Host::Command command) { return [this, command] { run(command); }; };
        auto* bottom = row(2, {toolButton("▲", "Move the note up among its siblings (Alt+Up)", act(Host::Command::MoveUp)), toolButton("▼", "Move the note down among its siblings (Alt+Down)", act(Host::Command::MoveDown)),
                               toolButton("◀", "Move the note one level up, behind its parent (Alt+Left)", act(Host::Command::Outdent)),
                               toolButton("▶", "Move the note below the sibling before it (Alt+Right)", act(Host::Command::Indent)), spring(),
                               toolButton("Delete", "Move the note and the notes below it to the trash", act(Host::Command::Trash))});
        bottom->layout()->setContentsMargins(px(6), px(4), px(6), px(4));
        auto* all = new QVBoxLayout(this);
        all->setContentsMargins(0, 0, 0, 0);
        all->setSpacing(0);
        all->addWidget(top);
        all->addWidget(view_, 1);
        all->addWidget(bottom);
    }

    void NoteTree::focusTree() { view_->setFocus(); }
    bool NoteTree::hasTreeFocus() const { return isAncestorOf(QApplication::focusWidget()); }

    void NoteTree::run(Host::Command command)
    {
        if (const auto notes = selection(); notes.size() > 1)
            host_.commandForAll(command, notes);
        else if (!notes.empty())
            host_.command(command, notes.front());
    }

    void NoteTree::showMenuForAll(QPoint screen)
    {
        auto* menu = new QMenu(this);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        const auto put = [&](const std::string& text, Host::Command command) { add(menu, text, [this, command, notes = selection()] { host_.commandForAll(command, notes); }); };
        using enum Host::Command;
        menu->addAction(qs(std::to_string(selection().size()) + " notes"))->setEnabled(false);
        menu->addSeparator();
        put("Add tags…", AddTags);
        put("Export as web pages…", ExportWeb);
        put("Export as markdown files…", ExportMarkdown);
        menu->addSeparator();
        put("Move up", MoveUp);
        put("Move down", MoveDown);
        put("Move one level up", Outdent);
        put("Move below the note before", Indent);
        put("Move to…", MoveTo);
        menu->addSeparator();
        put("Delete", Trash);
        menu->popup(screen);
    }

    void NoteTree::showMenu(Id noteId, QPoint screen)
    {
        if (const auto notes = selection(); notes.size() > 1 && (noteId == 0 || std::ranges::contains(notes, noteId)))
            return showMenuForAll(screen);
        const auto meant = noteId != 0 ? std::optional(noteId) : selected();
        const auto note = meant ? host_.vault().store().info(*meant) : std::nullopt;
        if (noteId != 0)
            pointed_ = noteId;
        view_->viewport()->update();

        auto* menu = new QMenu(this);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        const auto put = [&](const std::string& text, Host::Command command) {
            add(menu, text, [this, command, meant] {
                if (meant)
                    host_.command(command, *meant);
            });
        };
        using enum Host::Command;
        put("Open in a new tab", OpenInNewTab);
        put("Open beside the note that is shown", OpenBeside);
        menu->addSeparator();
        put("New note below this one", NewChild);
        put("New note behind this one", NewSibling);
        menu->addSeparator();
        put("Rename", Rename);
        put("Duplicate…", Duplicate);
        put("Icon and colour…", Appearance);
        put("Favourite", ToggleFavorite);
        put("Export as web pages…", ExportWeb);
        put("Export as markdown files…", ExportMarkdown);
        put("History…", History);
        put(note && note->isProtected ? "Unprotect" : "Protect", ToggleProtected);
        put("Copy link", CopyLink);
        put("New task…", NewTask);
        put("Remind me…", NewReminder);
        menu->addSeparator();
        put("Move up", MoveUp);
        put("Move down", MoveDown);
        put("Move one level up", Outdent);
        put("Move below the note before", Indent);
        put("Move to…", MoveTo);
        menu->addSeparator();
        put("Delete", Trash);
        QObject::connect(menu, &QMenu::aboutToHide, this, [this] {
            pointed_.reset();
            view_->viewport()->update();
        });
        menu->popup(screen);
    }

    std::unique_ptr<QMimeData> NoteTree::contentOf(const std::vector<Id>& notes) const
    {
        QByteArray numbers = key_;
        std::vector<std::string> links;
        for (const Id note : notes)
        {
            numbers += ' ' + QByteArray::number(static_cast<qlonglong>(note));
            links.push_back(host_.vault().store().linkTo(note));
        }
        auto content = std::make_unique<QMimeData>();
        content->setData(NOTE_FORMAT, numbers);
        content->setText(qs(core::utils::join(links, "\n")));
        return content;
    }

    std::vector<Id> NoteTree::notesIn(const QMimeData& content) const
    {
        const QByteArray given = content.data(NOTE_FORMAT), own = key_ + ' ';
        std::vector<Id> notes;
        if (given.startsWith(own))
            for (const QByteArray& number : given.sliced(own.size()).split(' '))
                notes.push_back(number.toLongLong());
        return notes;
    }

    void NoteTree::tellPlace(Host& host, const std::vector<Id>& moved)
    {
        core::Store& store = host.vault().store();
        const auto first = moved.empty() ? std::nullopt : store.info(moved.front());
        if (!first)
            return;
        const std::string place = first->parentId ? "below " + store.pathText(*first->parentId) : "at the top of " + store.tree(first->treeId)->name;
        host.showStatus((moved.size() == 1 ? "'" + first->title + "' is " : std::to_string(moved.size()) + " notes are ") + place + " now. Ctrl+Z in the tree takes it back.");
    }

    void NoteTree::drop(const std::vector<Id>& moved, Id target, Drop where)
    {
        core::Store& store = host_.vault().store();
        const auto to = store.info(target);
        if (!to || moved.empty() || std::ranges::contains(moved, target))
            return;
        try
        {
            bool isMoved = false;
            if (where == Drop::Into)
            {
                isMoved = host_.treeChanges().moveTo(moved, to->treeId, to->id);
                store.setExpanded(to->id, true);
            }
            else
            {
                auto siblings = store.children(to->treeId, to->parentId);
                std::erase_if(siblings, [&](const core::NoteInfo& each) { return std::ranges::contains(moved, each.id); });
                auto before = std::ranges::find(siblings, target, &core::NoteInfo::id);
                if (where == Drop::Behind)
                    ++before;
                isMoved = host_.treeChanges().moveTo(moved, to->treeId, to->parentId, before == siblings.end() ? std::nullopt : std::optional(before->id));
            }
            if (isMoved)
                tellPlace(host_, moved);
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
        if (std::ranges::none_of(trees, [this](const core::Tree& tree) { return tree.id == treeId_; }))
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
        // Not at once: an item of the menu may be what has led to this.
        auto* menu = new QMenu(treeButton_);
        std::string current = "No tree";
        for (const auto& tree : host_.vault().store().trees())
        {
            if (tree.id == treeId_)
                current = tree.name;
            add(menu, (tree.id == treeId_ ? "● " : "    ") + tree.name, [this, id = tree.id] {
                showTree(id);
                host_.notesChanged();
            });
        }
        const auto put = [&](const std::string& text, Host::Command command, bool isOfThis = true) { add(menu, text, [this, command, isOfThis] { host_.command(command, isOfThis ? treeId_ : 0); }); };
        menu->addSeparator();
        put("Sheets of this tree", Host::Command::Sheets);
        menu->addSeparator();
        put("New tree…", Host::Command::NewTree, false);
        put("Rename this tree…", Host::Command::RenameTree);
        put("Move this tree up", Host::Command::MoveTreeUp);
        put("Move this tree down", Host::Command::MoveTreeDown);
        put("Delete this tree…", Host::Command::DeleteTree);
        QMenu* const before = treeButton_->menu();
        treeButton_->setMenu(menu);
        before->deleteLater();
        treeButton_->setText(plain(current));
    }

    void NoteTree::showNote(QTreeWidgetItem* item, const core::NoteInfo& note)
    {
        const QString text = qs(std::string(note.favorite ? "★ " : "") + (note.isEncrypted ? "🔑 " : "") + note.title);
        const std::pair<int, QVariant> wanted[] = {{Qt::DisplayRole, text}, {NoteId, static_cast<qlonglong>(note.id)}, {Icon, qs(note.icon)}, {Color, qs(note.color)}, {Protected, note.isProtected}};
        for (const auto& [role, value] : wanted)
            if (item->data(0, role) != value)
                item->setData(0, role, value);
    }

    void NoteTree::rebuildNotes()
    {
        const std::vector<core::NoteInfo> notes = host_.vault().store().treeNotes(treeId_);
        // Where the notes are the same ones at the same places, only what the rows show is changed, so that the view
        // stays where it is scrolled to.
        std::vector<std::pair<Id, Id>> places;
        for (const auto& note : notes)
            places.emplace_back(note.id, note.parentId.value_or(0));
        const bool wasSyncing = std::exchange(syncing_, true);
        const auto keep = selection();
        const bool isSame = !items_.empty() && places == places_;
        if (!isSame)
        {
            places_ = std::move(places);
            items_.clear();
            view_->clear();
            std::map<Id, std::vector<const core::NoteInfo*>> children; // by parent; 0 for the roots
            for (const auto& note : notes)
                children[note.parentId.value_or(0)].push_back(&note);
            const std::function<void(QTreeWidgetItem*, Id)> fill = [&](QTreeWidgetItem* parent, Id parentId) {
                for (const core::NoteInfo* note : children[parentId])
                    fill(items_[note->id] = new QTreeWidgetItem(parent), note->id);
            };
            fill(view_->invisibleRootItem(), 0);
        }
        for (const auto& note : notes)
        {
            // A note whose parents are all in the trash is in no place of the tree.
            const auto found = items_.find(note.id);
            if (found == items_.end())
                continue;
            showNote(found->second, note);
            if (note.childCount > 0 && found->second->isExpanded() != note.expanded)
                found->second->setExpanded(note.expanded);
        }
        syncing_ = wasSyncing;
        // Not a note of the tree that was shown before: selecting it would bring that tree back.
        if (isSame)
            return;
        if (keep.size() == 1 && items_.contains(keep.front()))
            select(keep.front());
        else if (keep.size() > 1)
            selectAll(keep);
    }

    void NoteTree::selectAll(const std::vector<Id>& notes)
    {
        const bool wasSyncing = std::exchange(syncing_, true);
        view_->clearSelection();
        for (const Id id : notes)
            if (const auto found = items_.find(id); found != items_.end())
            {
                for (QTreeWidgetItem* above = found->second->parent(); above != nullptr; above = above->parent())
                    above->setExpanded(true);
                view_->setCurrentItem(found->second, 0, QItemSelectionModel::Select);
            }
        syncing_ = wasSyncing;
    }

    void NoteTree::reveal(const std::vector<Id>& notes)
    {
        const auto first = notes.empty() ? std::nullopt : host_.vault().store().info(notes.front());
        if (!first || first->deleted)
            return;
        showTree(first->treeId);
        const auto found = items_.find(first->id);
        if (found == items_.end())
            return;
        if (notes.size() > 1)
            selectAll(notes);
        const bool wasSyncing = std::exchange(syncing_, true);
        for (QTreeWidgetItem* above = found->second->parent(); above != nullptr; above = above->parent())
            above->setExpanded(true);
        syncing_ = wasSyncing;
        view_->scrollToItem(found->second);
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
        const bool wasSyncing = std::exchange(syncing_, true);
        const auto found = noteId ? items_.find(*noteId) : items_.end();
        if (found == items_.end())
        {
            view_->clearSelection();
            view_->setCurrentItem(nullptr);
        }
        else if (!found->second->isSelected() || view_->selectedItems().size() > 1)
        {
            // Selecting expands what is above the note; that is not remembered as the user's wish.
            for (QTreeWidgetItem* above = found->second->parent(); above != nullptr; above = above->parent())
                above->setExpanded(true);
            view_->setCurrentItem(found->second);
            view_->scrollToItem(found->second);
        }
        syncing_ = wasSyncing;
    }

    std::optional<Id> NoteTree::selected() const
    {
        const auto items = view_->selectedItems();
        if (items.isEmpty())
            return std::nullopt;
        const QTreeWidgetItem* const last = view_->currentItem();
        return (last != nullptr && last->isSelected() ? last : items.front())->data(0, NoteId).toLongLong();
    }

    std::vector<Id> NoteTree::selection() const
    {
        std::vector<Id> notes;
        for (QTreeWidgetItemIterator each(view_, QTreeWidgetItemIterator::Selected); *each != nullptr; ++each)
            notes.push_back((*each)->data(0, NoteId).toLongLong());
        return notes;
    }
}
