// The part of MainWindow that keeps the tabs: notes and sheets, the two sides of the window, and which of them are open at the next start.
#include "treemd/ui/MainWindow.hpp"

#include <algorithm>

#include <QMenuBar>
#include <QStackedWidget>
#include <QTabBar>

#include "treemd/ui/Dialogs.hpp"

namespace treemd::ui
{
    using namespace treemd::core::utils;
    
    namespace
    {
        std::string shortened(const std::string& text, int characters)
        {
            std::size_t at = 0;
            for (int count = 0; at < text.size(); at += static_cast<std::size_t>(utf8Length(text, at)))
                if (count++ == characters)
                    return text.substr(0, at) + "…";
            return text;
        }

        int toInt(const std::string& text, int fallback)
        {
            try
            {
                return std::stoi(text);
            }
            catch (const std::exception&)
            {
                return fallback;
            }
        }

        double toDouble(const std::string& text, double fallback)
        {
            try
            {
                return std::stod(text);
            }
            catch (const std::exception&)
            {
                return fallback;
            }
        }

        NotePage::Mode modeOf(int number) { return number == 0 ? NotePage::Mode::Edit : number == 2 ? NotePage::Mode::Preview : NotePage::Mode::Split; }
    }

    TabWidget* MainWindow::makePane()
    {
        auto* pane = new TabWidget;
        pane->setObjectName("notes");
        setClass(pane, "notes-side");
        pane->setTabsClosable(true);
        pane->setMovable(true);
        pane->setMinimumWidth(px(160));
        pane->tabBar()->setSelectionBehaviorOnRemove(QTabBar::SelectLeftTab);
        QObject::connect(pane, &QTabWidget::currentChanged, this, [this, pane] {
            if (pane == tabs_)
                currentChanged();
            else if (const auto open = pageOf(pane->currentWidget()); open && !restoring_)
                open->page->refresh();
        });
        const auto closeLater = [this, pane](int index) {
            later([this, tab = QPointer(pane->widget(index))] {
                if (tab)
                    closeTab(tab);
            });
        };
        QObject::connect(pane, &QTabWidget::tabCloseRequested, this, closeLater);
        pane->setOnMiddleClick(closeLater);
        pane->tabBar()->setContextMenuPolicy(Qt::CustomContextMenu);
        QObject::connect(pane->tabBar(), &QWidget::customContextMenuRequested, this, [this, pane](QPoint place) { showTabMenu(pane, place); });
        return pane;
    }

    TabWidget* MainWindow::paneOf(const QWidget* tab) const { return panes_[1]->indexOf(tab) >= 0 ? panes_[1] : panes_[0]; }

    void MainWindow::activate(TabWidget* pane)
    {
        if (pane == tabs_ || pane->count() == 0)
            return;
        tabs_ = pane;
        arrangeSides();
        currentChanged(false);
    }

    void MainWindow::arrangeSides()
    {
        if (panes_[0]->count() == 0 && isDivided())
        {
            std::swap(panes_[0], panes_[1]); // what is left is at the left
            sides_->insertWidget(0, panes_[0]);
        }
        if (tabs_->count() == 0)
            tabs_ = panes_[0];
        const bool isNowDivided = isDivided();
        if (isNowDivided != panes_[1]->isVisibleTo(sides_))
        {
            if (!isNowDivided)
                divider_ = sides_->divider();
            panes_[0]->show();
            panes_[1]->setVisible(isNowDivided);
            if (isNowDivided)
                sides_->setDivider(divider_);
            // Two notes beside each other leave little room; F4 shows the details then.
            for (const auto& open : pages_)
                open->page->setDetailsShown(!isNowDivided && details_);
        }
        for (TabWidget* pane : panes_)
            setClass(pane, isNowDivided && pane == tabs_ ? "notes-side active-side" : "notes-side");
        center_->setCurrentWidget(pages_.empty() && books_.empty() ? static_cast<QWidget*>(noNote_) : sides_);
    }

    void MainWindow::keepDivider()
    {
        if (isDivided())
            divider_ = sides_->divider();
    }

    std::vector<MainWindow::OpenPagePtr> MainWindow::visiblePages() const
    {
        std::vector<OpenPagePtr> shown;
        for (const auto& pane : {tabs_, tabs_ == panes_[0] ? panes_[1] : panes_[0]})
            if (const auto open = pageOf(pane->currentWidget()))
                shown.push_back(open);
        return shown;
    }

    void MainWindow::showPage(const OpenPagePtr& open)
    {
        const auto before = current();
        TabWidget* const pane = paneOf(open->page);
        restoring_ = true; // once is enough, at the end
        activate(pane);
        pane->setCurrentWidget(open->page);
        restoring_ = false;
        arrangeSides();
        // The keys go to the side that is active now; a key at the other one would make that active again.
        TabWidget* const other = pane == panes_[0] ? panes_[1] : panes_[0];
        if (QWidget* const focus = window()->focusWidget(); focus != nullptr && other->isAncestorOf(focus))
            open->page->focusEditor();
        currentChanged(open != before);
    }

    void MainWindow::openBeside(Id noteId)
    {
        const auto note = vault_->store().info(noteId);
        if (!note || note->deleted)
            return;
        TabWidget* const target = tabs_ == panes_[0] ? panes_[1] : panes_[0];
        const auto found = std::ranges::find_if(pages_, [&](const OpenPagePtr& open) { return open->page->noteId() == noteId; });
        if (found == pages_.end())
        {
            const bool first = target->count() == 0;
            const auto open = addPage(noteId, target);
            if (first && tabs_->count() > 0)
            {
                // Half of the window has little room, and mostly the note is only read there.
                open->page->setMode(NotePage::Mode::Preview);
                if (const auto shown = current())
                    details_ = shown->page->isDetailsShown();
            }
            return showPage(open);
        }
        const auto open = *found;
        TabWidget* const from = paneOf(open->page);
        if (from == target)
            return showPage(open);
        if (from->count() == 1 && target->count() == 0)
        {
            // A note has one editor only, so there must be another one for the other side.
            const auto other = chooseNote("Which note shall be shown beside '" + note->title + "'?");
            if (other && *other != noteId)
                openBeside(*other);
            else if (other)
                showStatus("This note is shown already. Choose another one for the other side.");
            return;
        }
        if (!isDivided())
            details_ = open->page->isDetailsShown();
        moveTab(open->page, target);
        showPage(open);
    }

    MainWindow::OpenPagePtr MainWindow::pageOf(const QWidget* tab) const
    {
        const auto found = std::ranges::find_if(pages_, [&](const OpenPagePtr& open) { return open->page == tab; });
        return found != pages_.end() ? *found : nullptr;
    }

    MainWindow::OpenPagePtr MainWindow::current() const { return pageOf(tabs_->currentWidget()); }

    NotePage* MainWindow::currentPage() const
    {
        const auto open = current();
        return open ? open->page : nullptr;
    }

    MainWindow::OpenPagePtr MainWindow::addPage(Id noteId, TabWidget* pane)
    {
        // Those of the session come one after the other, each with its own mode.
        auto before = restoring_ ? nullptr : pageOf(pane->currentWidget());
        if (!before && !restoring_)
            before = current();
        auto open = std::make_shared<OpenPage>();
        open->page = new NotePage(*this, noteId);
        if (before)
        {
            mode_ = before->page->mode();
            if (!isDivided())
                details_ = before->page->isDetailsShown();
        }
        open->page->setMode(mode_);
        open->page->setDetailsShown(details_ && !isDivided());
        open->history = {vault_->store().info(noteId)->uuid};
        pages_.push_back(open);
        addTab(open->page, pane);
        updateTab(*open);
        return open;
    }

    void MainWindow::addTab(QWidget* page, TabWidget* pane)
    {
        // Behind the one that is shown. It is not shown yet; the first one of a side shows itself, which nobody has to hear.
        const bool before = std::exchange(restoring_, true);
        pane->insertTab(before ? pane->count() : pane->currentIndex() + 1, page, QString());
        restoring_ = before;
    }

    void MainWindow::showTabMenu(TabWidget* pane, QPoint place)
    {
        const QPointer<QWidget> tab = pane->widget(pane->tabBar()->tabAt(place));
        if (!tab)
            return;
        const auto closeOthers = [this, tab](bool isOwnToo) {
            if (!tab)
                return;
            const TabWidget* const from = paneOf(tab); // only those of this side
            QWidgetList closing;
            for (int i = 0; i < from->count(); ++i)
                if (isOwnToo || from->widget(i) != tab)
                    closing.append(from->widget(i));
            for (QWidget* each : closing)
                closeTab(each);
        };
        auto* menu = new QMenu(this);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        const auto put = [&](const char* text, std::function<void()> action) { menu->addAction(text, this, [this, action = std::move(action)] { later(action); }); };
        put("Close", [this, tab] {
            if (tab)
                closeTab(tab);
        });
        put("Close the others", [closeOthers] { closeOthers(false); });
        put("Close all", [closeOthers] { closeOthers(true); });
        menu->addSeparator();
        put("Move to the other side", [this, tab] {
            if (tab)
                moveToOtherSide(tab);
        });
        menu->popup(pane->tabBar()->mapToGlobal(place));
    }

    void MainWindow::moveToOtherSide(QWidget* tab)
    {
        if (const auto moved = pageOf(tab))
        {
            activate(paneOf(tab));
            return openBeside(moved->page->noteId());
        }
        TabWidget *const from = paneOf(tab), *const to = from == panes_[0] ? panes_[1] : panes_[0];
        if (from->count() == 1 && to->count() == 0)
            return showStatus("Open a note first, so that there is something for both sides.");
        if (const auto shown = current(); shown && !isDivided())
            details_ = shown->page->isDetailsShown();
        moveTab(tab, to);
        restoring_ = true;
        to->setCurrentWidget(tab);
        tabs_ = to;
        restoring_ = false;
        arrangeSides();
        currentChanged();
    }

    void MainWindow::moveTab(QWidget* tab, TabWidget* to)
    {
        const bool before = std::exchange(restoring_, true);
        paneOf(tab)->removeTab(paneOf(tab)->indexOf(tab));
        to->addTab(tab, QString());
        restoring_ = before;
        if (const auto open = pageOf(tab))
            updateTab(*open);
        if (const auto book = bookOf(tab))
            updateTab(*book);
    }

    void MainWindow::removeTab(QWidget* tab)
    {
        const bool before = std::exchange(restoring_, true);
        paneOf(tab)->removeTab(paneOf(tab)->indexOf(tab));
        restoring_ = before;
        tab->hide();
        tab->deleteLater(); // the page may be what has called this
    }

    void MainWindow::updateTab(OpenPage& open)
    {
        TabWidget* const pane = paneOf(open.page);
        const int at = pane->indexOf(open.page);
        pane->setTitle(at, shortened(open.page->title(), 24));
        pane->setTabToolTip(at, tipOf(vault_->store().pathText(open.page->noteId())));
    }

    bool MainWindow::showIn(OpenPage& open, Id noteId, bool remember)
    {
        if (!open.page->showNote(noteId))
        {
            tree_->select(open.page->noteId()); // the status line tells why
            return false;
        }
        const std::string uuid = vault_->store().info(noteId)->uuid;
        if (remember && open.history[open.at] != uuid)
        {
            open.history.resize(open.at + 1);
            open.history.push_back(uuid);
            open.at = open.history.size() - 1;
        }
        updateTab(open);
        currentChanged(false);
        return true;
    }

    void MainWindow::openNote(Id noteId, bool newTab)
    {
        const auto note = vault_->store().info(noteId);
        if (!note || note->deleted)
        {
            showStatus("This note does not exist any more.");
            return;
        }
        // A note that is open already is shown where it is.
        const auto found = std::ranges::find_if(pages_, [&](const OpenPagePtr& open) { return open->page->noteId() == noteId; });
        const auto shown = current();
        if (found != pages_.end())
        {
            if (*found != shown)
                showPage(*found);
            else
                currentChanged();
        }
        else if (const auto last = lastPage_.lock(); !newTab && !shown && last && std::ranges::find(pages_, last) != pages_.end() && paneOf(last->page) == tabs_)
        {
            // Beside a sheet the note takes the place of the one before, as it does without the sheet.
            showPage(last);
            showIn(*last, noteId, true);
        }
        else if (newTab || !shown)
            showPage(addPage(noteId, tabs_));
        else
            showIn(*shown, noteId, true);
    }

    void MainWindow::go(int by)
    {
        const auto open = current();
        if (!open)
            return;
        for (auto at = static_cast<std::ptrdiff_t>(open->at) + by; at >= 0 && at < static_cast<std::ptrdiff_t>(open->history.size()); at += by)
        {
            const auto note = vault_->store().infoByUuid(open->history[static_cast<std::size_t>(at)]);
            if (!note || note->deleted || std::ranges::any_of(pages_, [&](const OpenPagePtr& each) { return each != open && each->page->noteId() == note->id; }))
                continue; // it was deleted, or another tab shows it now
            const std::size_t before = open->at;
            open->at = static_cast<std::size_t>(at);
            if (!showIn(*open, note->id, false))
                open->at = before;
            return;
        }
    }

    void MainWindow::closePage(QWidget* tab)
    {
        const auto open = pageOf(tab);
        if (!open)
            return;
        if (!open->page->finish())
            return; // the status line tells why; the text is only in this page
        open->page->close();
        std::erase(pages_, open);
        removeTab(tab);
        arrangeSides();
        currentChanged();
    }

    void MainWindow::closeTab(QWidget* tab)
    {
        const auto book = bookOf(tab);
        if (!book)
            return closePage(tab);
        if (!book->page->finish())
            return;
        std::erase(books_, book);
        removeTab(tab);
        arrangeSides();
        currentChanged();
    }

    MainWindow::OpenBookPtr MainWindow::bookOf(const QWidget* tab) const
    {
        const auto found = std::ranges::find_if(books_, [&](const OpenBookPtr& open) { return open->page == tab; });
        return found != books_.end() ? *found : nullptr;
    }

    void MainWindow::updateTab(OpenBook& open)
    {
        TabWidget* const pane = paneOf(open.page);
        const int at = pane->indexOf(open.page);
        pane->setTitle(at, shortened(open.page->title(), 24));
        pane->setTabToolTip(at, tipOf(open.page->title()));
    }

    MainWindow::OpenBookPtr MainWindow::addBook(Id treeId, TabWidget* pane)
    {
        auto open = std::make_shared<OpenBook>();
        open->page = new SheetPage(*this, treeId);
        books_.push_back(open);
        addTab(open->page, pane);
        updateTab(*open);
        return open;
    }

    void MainWindow::openSheets(Id treeId)
    {
        const auto tree = vault_->store().tree(treeId);
        if (!tree)
            return showStatus("There is no tree.");
        auto found = std::ranges::find_if(books_, [&](const OpenBookPtr& open) { return open->page->treeId() == treeId; });
        OpenBookPtr open;
        if (found != books_.end())
            open = *found;
        else
        {
            // Nobody wants to begin with nothing. It is not a change of the user, so it cannot be undone.
            if (sheet::Workbook book(vault_->store(), treeId); book.count() == 0)
                book.addSheet();
            open = addBook(treeId, tabs_);
        }
        TabWidget* const pane = paneOf(open->page);
        restoring_ = true;
        activate(pane);
        pane->setCurrentWidget(open->page);
        restoring_ = false;
        arrangeSides();
        currentChanged();
        ui::later(open->page, [page = open->page] { page->focusGrid(); });
    }

    void MainWindow::closeMissingPages()
    {
        std::vector<OpenBookPtr> goneBooks;
        for (const auto& open : books_)
            if (const auto tree = vault_->store().tree(open->page->treeId()); !tree || tree->uuid != open->page->treeUuid())
                goneBooks.push_back(open);
        // The tab that is shown next may be one that goes as well, so nothing is shown before all are gone.
        const bool before = std::exchange(restoring_, true);
        for (const auto& open : goneBooks)
        {
            open->page->grid()->cancelEdit();
            std::erase(books_, open);
            removeTab(open->page);
        }
        std::vector<OpenPagePtr> gone;
        for (const auto& open : pages_)
            if (const auto note = vault_->store().info(open->page->noteId()); !note || note->deleted)
                gone.push_back(open);
        for (const auto& open : gone)
        {
            open->page->close();
            std::erase(pages_, open);
            removeTab(open->page);
        }
        restoring_ = before;
        if (gone.empty() && goneBooks.empty())
            return;
        arrangeSides();
        currentChanged();
    }

    void MainWindow::currentChanged(bool refresh)
    {
        if (restoring_)
            return;
        const auto open = current();
        // What was written in the tab before counts now, for the links to the note of this one.
        for (const auto& each : std::vector(pages_))
            if (each != open)
                each->page->save();
        for (const auto& each : std::vector(books_))
            if (each != currentBook())
                (void)each->page->finish();
        if (open)
            lastPage_ = open;
        const auto id = open ? std::optional(open->page->noteId()) : std::nullopt;
        if (const auto book = currentBook())
            crumbs_->showPart(book->page->treeId(), "Sheets");
        else
            crumbs_->show(id);
        crumbs_->setHistory(open && open->at > 0, open && open->at + 1 < open->history.size());
        if (id)
        {
            tree_->select(id);
            if (refresh)
                open->page->refresh();
            rememberOpened(vault_->store().info(*id)->uuid);
        }
        updateTitle();
        updateStatus();
        saveSession();
    }

    void MainWindow::selectTab(int by)
    {
        if (const int count = tabs_->count(); count > 1)
            tabs_->setCurrentIndex((tabs_->currentIndex() + by + count) % count);
    }

    void MainWindow::cycleMode()
    {
        if (const auto open = current())
        {
            const auto mode = open->page->mode();
            open->page->setMode(mode == NotePage::Mode::Edit ? NotePage::Mode::Split : mode == NotePage::Mode::Split ? NotePage::Mode::Preview : NotePage::Mode::Edit);
        }
    }

    void MainWindow::rememberOpened(const std::string& uuid)
    {
        constexpr std::size_t MOST = 50;
        std::erase(recent_, uuid);
        recent_.insert(recent_.begin(), uuid);
        recent_.resize(std::min(recent_.size(), MOST));
    }

    void MainWindow::chooseRecent()
    {
        std::vector<NoteInfo> notes;
        const auto shown = current();
        for (const auto& uuid : recent_)
            if (const auto note = vault_->store().infoByUuid(uuid); note && !note->deleted && (!shown || shown->page->noteId() != note->id))
                notes.push_back(*note);
        if (notes.empty())
            return showStatus("No other note was opened yet.");
        if (const auto id = dialogs::chooseRecent(*this, notes))
            openNote(*id, false);
    }

    void MainWindow::saveSession()
    {
        if (restoring_)
            return;
        // In the order of the tabs, which the user can change: "<UUID>:<mode>", separated by commas.
        Store& store = vault_->store();
        const auto listOf = [&](const TabWidget* pane) {
            std::vector<std::string> notes;
            for (int i = 0; i < pane->count(); ++i)
            {
                const QWidget* const tab = pane->widget(i);
                if (const auto open = pageOf(tab))
                    if (const auto note = store.info(open->page->noteId()))
                        notes.push_back(note->uuid + ":" + std::to_string(static_cast<int>(open->page->mode())));
                if (const auto book = bookOf(tab))
                    notes.push_back(book->page->treeUuid() + ":sheets:" + std::to_string(book->page->sheetIndex()));
            }
            return join(notes, ",");
        };
        Transaction transaction(store.database());
        store.setSetting("session.tabs", listOf(panes_[0]));
        store.setSetting("session.active", std::to_string(panes_[0]->currentIndex()));
        store.setSetting("session.tabs.right", listOf(panes_[1]));
        store.setSetting("session.active.right", std::to_string(panes_[1]->currentIndex()));
        store.setSetting("session.side", tabs_ == panes_[0] ? "0" : "1");
        keepDivider();
        store.setSetting("session.sides", std::to_string(divider_));
        store.setSetting("session.recent", join(recent_, ","));
        if (const auto tree = store.tree(tree_->treeId()))
            store.setSetting("session.tree", tree->uuid);
        if (const auto open = current(); open && !isDivided()) // beside another note they are mostly hidden
            details_ = open->page->isDetailsShown();
        store.setSetting("session.details", details_ ? "1" : "0");
        store.setSetting("session.split", std::to_string(split_->divider()));
        transaction.commit();
    }

    void MainWindow::restoreSession()
    {
        restoring_ = true;
        Store& store = vault_->store();
        details_ = store.setting("session.details", "1") != "0";
        const std::string saved = store.setting("session.tabs", "?");
        for (const auto& uuid : split(store.setting("session.recent"), ','))
            if (isUuid(uuid))
                recent_.push_back(uuid);
        const std::string treeUuid = store.setting("session.tree");
        split_->setDivider(std::clamp(toDouble(store.setting("session.split", "0.22"), 0.22), 0.05, 0.8));
        const auto restore = [&](TabWidget* pane, const std::string& list, int active) {
            QWidget* selected = nullptr;
            int number = 0;
            for (const auto& entry : split(list, ','))
            {
                const auto parts = split(entry, ':');
                if (parts.size() == 3 && parts[1] == "sheets")
                {
                    for (const auto& tree : store.trees())
                        if (tree.uuid == parts.front() && std::ranges::none_of(books_, [&](const OpenBookPtr& open) { return open->page->treeId() == tree.id; }))
                        {
                            const auto open = addBook(tree.id, pane);
                            open->page->showSheet(toInt(parts[2], 0));
                            if (number == active || !selected)
                                selected = open->page;
                        }
                    ++number;
                    continue;
                }
                const auto note = store.infoByUuid(parts.front());
                if (note && !note->deleted && std::ranges::none_of(pages_, [&](const OpenPagePtr& open) { return open->page->noteId() == note->id; }))
                {
                    mode_ = modeOf(parts.size() > 1 ? toInt(parts[1], 1) : 1);
                    const auto open = addPage(note->id, pane);
                    if (number == active || !selected)
                        selected = open->page;
                }
                ++number;
            }
            if (selected != nullptr)
                pane->setCurrentWidget(selected);
        };
        restore(panes_[0], saved, toInt(store.setting("session.active"), 0));
        restore(panes_[1], store.setting("session.tabs.right"), toInt(store.setting("session.active.right"), 0));
        if (saved == "?") // the first start with this vault: show its first note
        {
            mode_ = NotePage::Mode::Split;
            if (const auto notes = store.children(tree_->treeId(), std::nullopt); !notes.empty())
                panes_[0]->setCurrentWidget(addPage(notes.front().id, panes_[0])->page);
        }
        tabs_ = store.setting("session.side") == "1" && isDivided() ? panes_[1] : panes_[0];
        divider_ = std::clamp(toDouble(store.setting("session.sides", "0.5"), 0.5), 0.1, 0.9);
        arrangeSides();
        restoring_ = false;
        currentChanged();
        if (const auto& copy = store.upgradeBackup())
            showStatus("The vault was upgraded to the format of this version. A copy of the database before is in " + copy->string() + ".");
        for (const auto& tree : store.trees())
            if (tree.uuid == treeUuid)
                tree_->showTree(tree.id);
        lookAtGitHub();
    }

    bool MainWindow::saveAll()
    {
        bool saved = true;
        for (const auto& open : std::vector(pages_))
            saved = open->page->finish() && saved;
        for (const auto& open : std::vector(books_))
            saved = open->page->finish() && saved;
        try
        {
            saveSession();
        }
        catch (const std::exception&)
        {
            // Only which tabs are open; the texts are what counts.
        }
        return saved;
    }

    bool MainWindow::finishPages()
    {
        return std::ranges::all_of(std::vector(pages_), [](const OpenPagePtr& each) { return each->page->finish(); }) && std::ranges::all_of(std::vector(books_), [](const OpenBookPtr& each) { return each->page->finish(); });
    }

    bool MainWindow::mayClose()
    {
        return (saveAll() || dialogs::confirm(*this, "Close without saving?", "Some notes or cells could not be saved. What was written last would be lost.", "Close anyway")) && mayLeaveUnsent();
    }
}
