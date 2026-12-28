#include "ui/NoteTree.hpp"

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

#include "ui/NoteLook.hpp"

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
            if (note != 0 && (event->button() == Qt::MiddleButton || (event->button() == Qt::LeftButton && event->modifiers() & Qt::ControlModifier)))
            {
                event->accept();
                isOtherClick_ = true;
                return tree_.host_.command(Host::Command::OpenInNewTab, note);
            }
            setFocus(Qt::MouseFocusReason);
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
            if (note && !(event->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)))
            {
                if (event->key() == Qt::Key_F2 && !(event->modifiers() & Qt::ShiftModifier))
                    return tree_.host_.command(Host::Command::Rename, *note);
                if (event->key() == Qt::Key_Delete)
                    return tree_.host_.command(Host::Command::Trash, *note);
                if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)
                    return tree_.host_.openNote(*note, false);
            }
            QTreeWidget::keyPressEvent(event);
        }

        void startDrag(Qt::DropActions) override
        {
            const auto note = tree_.selected();
            if (!note)
                return;
            // On X11 another program asks for the content only after the note was dropped, when exec() is over. Qt deletes the drag.
            auto* const drag = new QDrag(this);
            drag->setMimeData(tree_.contentOf(*note).release());
            drag->exec(Qt::MoveAction | Qt::CopyAction, Qt::MoveAction);
        }
        void dragEnterEvent(QDragEnterEvent* event) override
        {
            if (tree_.noteIn(*event->mimeData()) != 0)
                event->accept();
        }
        void dragMoveEvent(QDragMoveEvent* event) override
        {
            QTreeWidget::dragMoveEvent(event); // scrolls at the edges
            const Id moved = tree_.noteIn(*event->mimeData());
            const QPoint place = event->position().toPoint();
            target_ = noteAt(place);
            if (moved == 0 || target_ == moved)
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
            const Id moved = tree_.noteIn(*event->mimeData()), target = noteAt(event->position().toPoint());
            target_ = 0;
            viewport()->update();
            if (moved == 0 || target == 0)
                return;
            event->setDropAction(Qt::MoveAction);
            event->accept();
            // When the drag is over: the rows are made anew by it.
            later(this, [this, moved, target, where = placeIn(event->position().toPoint())] { tree_.drop(moved, target, where); });
            stopAutoScroll();
            setState(NoState);
        }

    private:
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
    };

    NoteTree::NoteTree(Host& host) : host_(host), key_(QByteArray::fromStdString(newUuid()))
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
            if (const auto note = selected(); note && !syncing_)
                host_.openNote(*note, false);
        });
        const auto expanded = [this](const QTreeWidgetItem* item, bool isExpanded) {
            if (!syncing_)
                host_.vault().store().setExpanded(item->data(0, NoteId).toLongLong(), isExpanded);
        };
        QObject::connect(view_, &QTreeWidget::itemExpanded, this, [expanded](QTreeWidgetItem* item) { expanded(item, true); });
        QObject::connect(view_, &QTreeWidget::itemCollapsed, this, [expanded](QTreeWidgetItem* item) { expanded(item, false); });

        const auto act = [this](Host::Command command) {
            return [this, command] {
                if (const auto note = selected())
                    host_.command(command, *note);
            };
        };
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

    void NoteTree::showMenu(Id noteId, QPoint screen)
    {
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

    std::unique_ptr<QMimeData> NoteTree::contentOf(Id note) const
    {
        auto content = std::make_unique<QMimeData>();
        content->setData(NOTE_FORMAT, key_ + ' ' + QByteArray::number(static_cast<qlonglong>(note)));
        content->setText(qs(host_.vault().store().linkTo(note)));
        return content;
    }

    Id NoteTree::noteIn(const QMimeData& content) const
    {
        const QByteArray given = content.data(NOTE_FORMAT), own = key_ + ' ';
        return given.startsWith(own) ? given.sliced(own.size()).toLongLong() : 0;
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

    void NoteTree::showNote(QTreeWidgetItem* item, const NoteInfo& note)
    {
        const QString text = qs(std::string(note.favorite ? "★ " : "") + (note.isEncrypted ? "🔑 " : "") + note.title);
        const std::pair<int, QVariant> wanted[] = {{Qt::DisplayRole, text}, {NoteId, static_cast<qlonglong>(note.id)}, {Icon, qs(note.icon)}, {Color, qs(note.color)}, {Protected, note.isProtected}};
        for (const auto& [role, value] : wanted)
            if (item->data(0, role) != value)
                item->setData(0, role, value);
    }

    void NoteTree::rebuildNotes()
    {
        const std::vector<NoteInfo> notes = host_.vault().store().treeNotes(treeId_);
        // Where the notes are the same ones at the same places, only what the rows show is changed, so that the view
        // stays where it is scrolled to.
        std::vector<std::pair<Id, Id>> places;
        for (const auto& note : notes)
            places.emplace_back(note.id, note.parentId.value_or(0));
        const bool wasSyncing = std::exchange(syncing_, true);
        const auto keep = selected();
        const bool isSame = !items_.empty() && places == places_;
        if (!isSame)
        {
            places_ = std::move(places);
            items_.clear();
            view_->clear();
            std::map<Id, std::vector<const NoteInfo*>> children; // by parent; 0 for the roots
            for (const auto& note : notes)
                children[note.parentId.value_or(0)].push_back(&note);
            const std::function<void(QTreeWidgetItem*, Id)> fill = [&](QTreeWidgetItem* parent, Id parentId) {
                for (const NoteInfo* note : children[parentId])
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
        if (!isSame && keep && items_.contains(*keep))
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
        const bool wasSyncing = std::exchange(syncing_, true);
        const auto found = noteId ? items_.find(*noteId) : items_.end();
        if (found == items_.end())
        {
            view_->clearSelection();
            view_->setCurrentItem(nullptr);
        }
        else if (!found->second->isSelected())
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
        return items.isEmpty() ? std::nullopt : std::optional<Id>(items.front()->data(0, NoteId).toLongLong());
    }
}
