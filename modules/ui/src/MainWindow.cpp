#include "treemd/ui/MainWindow.hpp"

#include <algorithm>

#include <QApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QMenuBar>
#include <QStackedWidget>

#include "treemd/ui/Dialogs.hpp"
#include "treemd/ui/PictureViewer.hpp"

namespace treemd::ui
{
    using namespace treemd::core::utils;
    
    namespace
    {
        /// Whether a field with a text has the keys. It would take some of those of the menu for itself.
        bool isTextField(const QObject* widget)
        {
            for (const char* name : {"QLineEdit", "QPlainTextEdit", "QTextEdit"})
                if (widget->inherits(name))
                    return true;
            return false;
        }

        /// The margins of the layouts are given for the size of the interface at the time when they are made.
        void resizeMargins(QWidget* root, double before)
        {
            for (QLayout* layout : root->findChildren<QLayout*>())
            {
                // Kept as they are at 100 %, so that nothing is lost by rounding when the size is changed again and again.
                if (!layout->property("margins").isValid())
                    layout->setProperty("margins", QVariant::fromValue(QMarginsF(layout->contentsMargins()) / before));
                layout->setContentsMargins((layout->property("margins").value<QMarginsF>() * scaleFactor()).toMargins());
            }
        }
    }

    MainWindow::MainWindow(std::unique_ptr<Vault> vault, Environment environment) : vault_(std::move(vault)), environment_(std::move(environment))
    {
        vault_->store().setHistoryRules(environment_.settings.historyMinutes, environment_.settings.historyCount);
        environment_.spelling->use(environment_.settings.spelling);
        build();
        lastInput_ = nowMillis();
        qApp->installEventFilter(this);
    }

    MainWindow::~MainWindow()
    {
        isClosing_ = true;
        restoring_ = true;
        syncJob_.reset();
        qApp->removeEventFilter(this);
        for (const auto& open : pages_)
            open->page->close();
        messageTimer_.stop();
        dueTimer_.stop();
        inboxTimer_.stop();
        // The parts go before the vault does, which they use.
        qDeleteAll(findChildren<QWidget*>(Qt::FindDirectChildrenOnly));
    }

    void MainWindow::build()
    {
        tree_ = new NoteTree(*this);
        search_ = new SearchPanel(*this);
        favorites_ = new FavoritesPanel(*this);
        tags_ = new TagsPanel(*this);
        tasks_ = new TasksPanel(*this, [this] { return tree_->treeId(); });
        wanted_ = new WantedPanel(*this, [this] { return tree_->treeId(); });
        tree_->setOnTreeShown([this] { wanted_->refresh(); });
        side_ = new TabWidget;
        setClass(side_, "side-tabs");
        side_->setMinimumWidth(180);
        for (const auto& [panel, name] : std::initializer_list<std::pair<QWidget*, const char*>>{{tree_, "Notes"}, {search_, "Search"}, {favorites_, "★"}, {tags_, "Tags"}, {tasks_, "Tasks"}, {wanted_, "Wanted"}})
            side_->addTab(panel, name);

        panes_ = {makePane(), makePane()};
        tabs_ = panes_[0];
        sides_ = new Splitter;
        sides_->addWidget(panes_[0]);
        sides_->addWidget(panes_[1]);
        panes_[1]->hide();
        noNote_ = styledLabel("No note is open. Choose one at the left, or press Ctrl+P.", "dim");
        noNote_->setAlignment(Qt::AlignCenter);
        center_ = new QStackedWidget;
        center_->addWidget(sides_);
        center_->addWidget(noNote_);

        crumbs_ = new Breadcrumbs(*this, [this] { go(-1); }, [this] { go(1); }, [this](Id treeId) {
            tree_->showTree(treeId);
            side_->setCurrentWidget(tree_);
        });

        split_ = new Splitter;
        split_->addWidget(side_);
        split_->addWidget(center_);
        split_->setStretchFactor(0, 0); // the notes get what the window grows by
        split_->setStretchFactor(1, 1);
        split_->setDivider(0.22);

        message_ = styledLabel("", "dim");
        state_ = styledLabel("", "dim");
        counts_ = styledLabel("", "dim");
        newVersion_ = button({}, [this] {
            later([this] {
                if (newRelease_)
                    showUpdate(*newRelease_);
            });
        });
        setClass(newVersion_, "link-button");
        newVersion_->hide();
        syncButton_ = button({}, [this] { later([this] { synchronize(SyncWish::Either); }); });
        setClass(syncButton_, "link-button");
        syncButton_->hide();
        auto* status = row(14, {message_, newVersion_, syncButton_, state_, counts_});
        static_cast<QBoxLayout*>(status->layout())->setStretchFactor(message_, 1);
        status->layout()->setContentsMargins(px(10), px(4), px(10), px(3));
        setClass(status, "status-bar");
        messageTimer_.setSingleShot(true);
        messageTimer_.setInterval(6000);
        QObject::connect(&messageTimer_, &QTimer::timeout, this, [this] { message_->clear(); });

        const auto badge = [this](const char* name) {
            auto* made = toolButton("", "Show the tasks (F9)", [this] { showTasks(); });
            setClass(made, name);
            return made;
        };
        overdueBadge_ = badge("overdue-badge");
        todayBadge_ = badge("today-badge");
        auto* path = row(6, {crumbs_, todayBadge_, overdueBadge_});
        static_cast<QBoxLayout*>(path->layout())->setStretchFactor(crumbs_, 1);
        path->layout()->setContentsMargins(0, 0, px(8), 0);
        setClass(path, "path-line");
        reminders_ = new ReminderBar(*this);

        menuBar_ = buildMenu();
        auto* all = new QVBoxLayout(this);
        all->setContentsMargins(0, 0, 0, 0);
        all->setSpacing(0);
        for (QWidget* part : {static_cast<QWidget*>(menuBar_), static_cast<QWidget*>(path), static_cast<QWidget*>(reminders_)})
            all->addWidget(part);
        all->addWidget(split_, 1);
        all->addWidget(status);

        tree_->reload();
        favorites_->refresh();
        tags_->refresh();
        checkDue();
        lookForUpdateIfDue();
        QObject::connect(&dueTimer_, &QTimer::timeout, this, [this] {
            checkDue();
            lookForUpdateIfDue();
            backUpIfDue();
            if (dialogs::isOpen())
                lastInput_ = nowMillis(); // the user is busy there
            else if (environment_.settings.lockMinutes > 0 && nowMillis() - lastInput_ > environment_.settings.lockMinutes * 60'000LL && vault_->store().isUnlocked() && lockNotes())
                showStatus("The encrypted notes are locked again.");
        });
        dueTimer_.start(20'000);
        QObject::connect(&inboxTimer_, &QTimer::timeout, this, [this] {
            takeIdeas();
            watchForChanges();
        });
        inboxTimer_.start(2000);
    }


    bool MainWindow::eventFilter(QObject* watched, QEvent* event)
    {
        auto* const widget = qobject_cast<QWidget*>(watched);
        if (widget == nullptr || isClosing_ || (widget != window() && !isAncestorOf(widget)) || widget->window() != window())
            return false;
        switch (event->type())
        {
        case QEvent::MouseButtonPress:
        case QEvent::Wheel: lastInput_ = nowMillis(); break;
        case QEvent::ShortcutOverride:
            // A field for text takes some of the keys of the menu for itself, such as Ctrl+K, unless it is not asked. The cells of a
            // sheet know which of them they need.
            if (const auto book = currentBook(); isTextField(widget) && !(book && book->page->isAncestorOf(widget)) && isKeyOfMenu(static_cast<QKeyEvent&>(*event)))
            {
                event->ignore();
                return true;
            }
            return false;
        case QEvent::KeyPress:
        {
            // Once, and not for each of the parts that the widget with the focus lies in.
            QWidget* const target = QApplication::focusWidget();
            if (widget != (target != nullptr ? target : window()))
                return false;
            lastInput_ = nowMillis();
            break;
        }
        default: return false;
        }
        if (event->type() != QEvent::Wheel)
            for (TabWidget* pane : panes_) // the focus may have come with Tab
                if (pane == widget || pane->isAncestorOf(widget))
                    activate(pane);
        return event->type() == QEvent::KeyPress && keyPressed(static_cast<QKeyEvent&>(*event));
    }

    bool MainWindow::keyPressed(const QKeyEvent& event)
    {
        const bool isControl = event.modifiers() & Qt::ControlModifier, isShift = event.modifiers() & Qt::ShiftModifier, isAlt = event.modifiers() & Qt::AltModifier;
        const int key = event.key();
        // Plus and minus are at different places on different keyboards.
        if (isControl && !isAlt && (key == Qt::Key_Equal || key == Qt::Key_Plus))
            zoom(1);
        else if (isControl && !isAlt && key == Qt::Key_Minus)
            zoom(-1);
        else if (isControl && !isAlt && (key == Qt::Key_Tab || key == Qt::Key_Backtab))
            selectTab(isShift || key == Qt::Key_Backtab ? -1 : 1);
        else if (isAlt && !isControl && !isShift && !(event.modifiers() & Qt::MetaModifier))
        {
            const bool isDigit = key >= Qt::Key_0 && key <= Qt::Key_9;
            if (const auto book = currentBook(); book && !isDigit && book->page->isAncestorOf(QApplication::focusWidget()))
                return false; // no note is moved from a sheet
            if (key == Qt::Key_Up)
                command(Command::MoveUp);
            else if (key == Qt::Key_Down)
                command(Command::MoveDown);
            else if (key == Qt::Key_Left || key == Qt::Key_Right)
            {
                const bool isLeft = key == Qt::Key_Left;
                if (tree_->hasTreeFocus())
                    command(isLeft ? Command::Outdent : Command::Indent);
                else
                    go(isLeft ? -1 : 1);
            }
            else if (isDigit && key != Qt::Key_0)
            {
                if (key - Qt::Key_0 <= tabs_->count())
                    tabs_->setCurrentIndex(key - Qt::Key_1);
            }
            else
                return false;
        }
        else
            return false;
        return true;
    }

    QString MainWindow::title() const
    {
        const auto open = current();
        const auto book = currentBook();
        return qs(open || book ? (open ? open->page->title() : book->page->title()) + " – " + APP_NAME : std::string(APP_NAME));
    }

    void MainWindow::updateTitle() { window()->setWindowTitle(title()); }

    void MainWindow::showPicture(const QImage& image, double width)
    {
        new PictureViewer(this, image, width, [before = QPointer(QApplication::focusWidget())] {
            if (before)
                before->setFocus();
        });
    }

    void MainWindow::notesChanged()
    {
        if (refreshing_)
            return;
        // In the next frame, and once for all changes until then: the caller may be a part that is made anew.
        refreshing_ = true;
        later([this] {
            refreshing_ = false;
            closeMissingPages();
            tree_->reload();
            favorites_->refresh();
            tags_->refresh();
            search_->refresh();
            day_.clear(); // a note of a task may have another title, or be in the trash
            checkDue();
            for (const auto& open : pages_)
                updateTab(*open);
            for (const auto& each : books_)
                updateTab(*each);
            const auto open = current();
            // The tree that the user looks at stays, also when the note is in another one.
            const auto note = open ? vault_->store().info(open->page->noteId()) : std::nullopt;
            if (const auto book = currentBook())
                crumbs_->showPart(book->page->treeId(), "Sheets");
            else
                crumbs_->show(note ? std::optional(note->id) : std::nullopt);
            for (const auto& each : visiblePages())
                each->page->refresh();
            // Several selected notes stay selected: the user may not be done with them.
            if (note && note->treeId == tree_->treeId() && tree_->selection().size() < 2)
                tree_->select(note->id);
            updateTitle();
            updateStatus();
            saveSession();
        });
    }

    void MainWindow::contentSaved(Id noteId)
    {
        if (!restoring_)
            for (const auto& open : visiblePages())
            {
                if (open->page->noteId() != noteId)
                    open->page->rebuildDetails(); // the notes that link to it
                else
                    open->page->refreshConnections();
            }

        if (side_->currentWidget() == search_)
            search_->refresh();
        wanted_->refresh(); // a link may want a note
        if (tablesWait_ || restoring_)
            return;
        // In the next frame: a link in the preview, which is made anew, may be what has led to this.
        tablesWait_ = true;
        later([this] {
            tablesWait_ = false;
            for (const auto& open : visiblePages())
                open->page->refreshTables();
        });
    }

    void MainWindow::pageChanged()
    {
        if (!restoring_)
            updateStatus();
    }

    void MainWindow::updateStatus()
    {
        const auto open = current();
        const auto book = currentBook();
        state_->setText(!book && !open ? "" : book ? (book->page->isWriting() ? "Being written" : "Saved") : open->page->isModified() ? "Not saved yet" : "Saved");
        counts_->setText(qs(open ? open->page->countsText() : book ? book->page->countsText() : std::string()));
    }

    std::unique_ptr<ai::Job> MainWindow::startAi(const ai::Request& request, std::function<void(const std::string&)> progress, std::function<void(const ai::Result&)> done)
    {
        if (environment_.startAi)
            return environment_.startAi(request, std::move(progress), std::move(done));
        return ai::start(request, [](std::function<void()> action) { post(std::move(action)); }, std::move(progress), std::move(done));
    }

    void MainWindow::setSettings(const Settings& settings)
    {
        const double before = scaleFactor();
        if (environment_.settings.dark != settings.dark || environment_.settings.scale != settings.scale)
            applyTheme(settings);
        if (before != scaleFactor())
            resizeMargins(this, before);
        if (environment_.settings.aiModel != settings.aiModel || environment_.settings.aiEffort != settings.aiEffort)
            environment_.aiChoice->reset(); // the last word counts
        environment_.settings = settings;
        vault_->store().setHistoryRules(settings.historyMinutes, settings.historyCount);
        environment_.spelling->use(settings.spelling);
        for (const auto& open : pages_)
            open->page->applySettings();
        for (const auto& open : books_)
            open->page->applySettings();
        if (!environment_.saveSettings(settings))
            showStatus("The settings hold now, but their file could not be written. It is tried again when Tree MD ends.");
    }

    void MainWindow::showStatus(const std::string& text)
    {
        message_->setText(qs(text));
        messageTimer_.start();
    }

    void MainWindow::searchFor(const std::string& query)
    {
        side_->setCurrentWidget(search_);
        search_->setQuery(query);
    }

    std::optional<Id> MainWindow::chooseNote(const std::string& prompt) { return dialogs::quickOpen(*this, prompt); }

    void MainWindow::zoom(int by)
    {
        Settings settings = environment_.settings;
        settings.editorFontSize = by == 0 ? Settings().editorFontSize : std::clamp(settings.editorFontSize + by, 8, 40);
        settings.previewFontSize = by == 0 ? Settings().previewFontSize : std::clamp(settings.previewFontSize + by, 8, 40);
        setSettings(settings);
        showStatus("Letters: " + std::to_string(settings.editorFontSize) + " in the source, " + std::to_string(settings.previewFontSize) + " in the preview.");
    }
}
