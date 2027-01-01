// The part of MainWindow that makes the menus.
#include "treemd/ui/MainWindow.hpp"

#include <algorithm>

#include <QApplication>
#include <QKeyEvent>
#include <QMenuBar>

#include "treemd/core/Help.hpp"
#include "treemd/ui/Dialogs.hpp"

namespace treemd::ui
{
    using namespace treemd::core::utils;
    
    namespace
    {
        QAction* item(const std::string& text, const char* keys, std::function<void()> action)
        {
            auto* made = new QAction(qs(text));
            if (*keys != 0)
                made->setShortcut(QKeySequence(keys));
            QObject::connect(made, &QAction::triggered, made, [action = std::move(action)] { action(); });
            return made;
        }

        QAction* line()
        {
            auto* made = new QAction;
            made->setSeparator(true);
            return made;
        }

        /// nullptr among the items is left out: what is not offered here.
        QMenu* menu(const char* name, const std::vector<QAction*>& items)
        {
            auto* made = new QMenu(name);
            for (QAction* each : items)
                if (each != nullptr)
                {
                    if (each->menu() != nullptr)
                        each->menu()->setParent(made, each->menu()->windowFlags());
                    else
                        each->setParent(made);
                    made->addAction(each);
                }
            return made;
        }
    }

    QMenuBar* MainWindow::buildMenu()
    {
        const auto run = [this](Command which) { return [this, which] { command(which); }; };
        auto file = menu("&File", {item("New note", "Ctrl+N", run(Command::NewSibling)), item("New note below", "Ctrl+Shift+N", run(Command::NewChild)), item("Note of today", "Ctrl+Shift+D", run(Command::DailyNote)),
                                   item("Quick note for the Inbox…", "Ctrl+Shift+A", [this] { later([this] { quickNote(); }); }), item("New note from a template…", "Ctrl+Shift+U", run(Command::FromTemplate)), item("New tree…", "", run(Command::NewTree)),
                                   line(), item("Save", "Ctrl+S",
                                                     [this] {
                                                         if (saveAll())
                                                             showStatus("Saved.");
                                                     }),
                                   item("Close tab", "Ctrl+W",
                                        [this] {
                                            if (QWidget* const tab = tabs_->currentWidget())
                                                closeTab(tab);
                                        }),
                                   line(), item("Back up the database", "", [this] { backUp(); }), item("Back up the whole vault…", "", [this] { later([this] { backUpFully(); }); }),
                                   item("Restore a full backup…", "", [this] { later([this] { restoreBackup(); }); }), item("Open another vault…", "", [this] { chooseVault(); }),
                                   menu("GitHub", {item("Send to GitHub", "", [this] { later([this] { synchronize(SyncWish::Send); }); }), item("Fetch from GitHub", "", [this] { later([this] { synchronize(SyncWish::Fetch); }); }), line(),
                                                   item("Versions…", "", [this] { later([this] { showVersions(); }); }), item("Connection…", "", [this] { later([this] { showConnection(); }); }), line(),
                                                   item("Open a vault from GitHub…", "", [this] { later([this] { openFromGitHub(); }); })})->menuAction(), item("Show the folder of the vault", "", [this] { openExternally(vault_->directory().string()); }),
                                   item("Trash…", "",
                                        [this] {
                                            if (dialogs::showTrash(*this))
                                                notesChanged();
                                        }),
                                   item("Settings…", "Ctrl+,", [this] { dialogs::showSettings(*this); }),
                                   item("Internal API…", "", [this] { later([this] { showApiConsole(); }); }),
                                   line(), item("Quit", "Ctrl+Q",
                                                     [this] {
                                                         if (mayClose())
                                                             QCoreApplication::exit();
                                                     })});
        // It says what it does to the note that it is for; see command().
        auto protect = item("Protect", "Ctrl+Shift+P", run(Command::ToggleProtected));
        auto undo = item("Undo the last move", "", run(Command::UndoMove)), redo = item("Move again", "", run(Command::RedoMove));
        auto noteMenu = menu("&Note", {item("Open by title…", "Ctrl+P",
                                            [this] {
                                                if (const auto id = chooseNote("Open a note"))
                                                    openNote(*id, false);
                                            }),
                                       item("Recently opened…", "Ctrl+J", [this] { later([this] { chooseRecent(); }); }),
                                       item("Wanted notes", "", [this] {
                                           side_->setCurrentWidget(wanted_);
                                           later([this] { wanted_->focusField(); });
                                       }),
                                       item("Sources…", "Shift+F9", run(Command::Sources)),
                                       line(), item("Rename", "F2", run(Command::Rename)), item("Duplicate…", "Shift+F2", run(Command::Duplicate)), item("Icon and colour…", "", run(Command::Appearance)), item("Favourite", "Ctrl+D", run(Command::ToggleFavorite)), item("Copy link", "Ctrl+Shift+L", run(Command::CopyLink)),
                                       item("Export as web pages…", "Ctrl+Shift+E", run(Command::ExportWeb)), item("Export as markdown files…", "Ctrl+Shift+K", run(Command::ExportMarkdown)), item("History…", "Ctrl+Shift+H", run(Command::History)), protect,
                                       menu("Encryption", {item("Encrypted", "Ctrl+Shift+X", run(Command::ToggleEncrypted)), item("Unlock the encrypted notes…", "", run(Command::Unlock)),
                                                           item("Lock them now", "", run(Command::Lock)), item("Change the password…", "", [this] { later([this] { dialogs::changePassword(*this); }); }),
                                                           item("Password forgotten…", "", [this] { later([this] {
                                                                    if (finishPages() && dialogs::replacePassword(*this))
                                                                        reloadEncrypted();
                                                                }); })})->menuAction(),
                                       line(), item("Move up", "", run(Command::MoveUp)), item("Move down", "", run(Command::MoveDown)), item("Move one level up", "", run(Command::Outdent)),
                                       item("Move below the note before", "", run(Command::Indent)), item("Move to…", "F7", run(Command::MoveTo)), undo, redo, line(), item("Delete", "", run(Command::Trash))});
        QObject::connect(noteMenu, &QMenu::aboutToShow, this, [this, protect, undo, redo] {
            const auto name = [](QAction* action, const std::string& verb, const std::string& change) {
                action->setText(plain(verb + (change.empty() ? "" : ": " + change)));
                action->setEnabled(!change.empty());
            };
            name(undo, "Undo", treeChanges_.undoName());
            name(redo, "Redo", treeChanges_.redoName());
            const auto open = current();
            const auto note = vault_->store().info(open ? open->page->noteId() : tree_->selected().value_or(0));
            protect->setText(note && note->isProtected ? "Unprotect" : "Protect");
        });
        auto tasks = menu("&Tasks", {item("New task…", "Ctrl+F9", run(Command::NewTask)), item("New task for this note…", "", run(Command::NewNoteTask)),
                                     item("Remind me of this note…", "Ctrl+Shift+Y", run(Command::NewReminder)), line(), item("Show the tasks and reminders", "F9", [this] { showTasks(); }),
                                     item("Calendar…", "Ctrl+Shift+C", [this] { later([this] { showCalendar(); }); })});
        auto search = menu("&Search", {item("Go to a heading…", "Ctrl+Shift+O",
                                            [this] {
                                                if (const auto open = current())
                                                    open->page->chooseHeading();
                                            }),
                                       item("Find in the note or sheet", "Ctrl+F",
                                            [this] {
                                                if (const auto open = current())
                                                    open->page->showFind();
                                                else if (const auto book = currentBook())
                                                    book->page->showFind();
                                            }),
                                       item("Search all notes", "Ctrl+Shift+F",
                                            [this] {
                                                side_->setCurrentWidget(search_);
                                                later([this] { search_->focusField(); });
                                            }),
                                       item("Search with conditions…", "Shift+F3",
                                            [this] {
                                                side_->setCurrentWidget(search_);
                                                later([this] { search_->compose(); });
                                            }),
                                       item("Next spelling mistake", "Shift+F7",
                                            [this] {
                                                if (const auto open = current())
                                                    open->page->nextMistake();
                                            }),
                                       line(), item("Graph of notes…", "Ctrl+Shift+W",
                                                         [this] {
                                                             later([this] {
                                                                 const auto open = current();
                                                                 if (!finishPages())
                                                                     return;
                                                                 // Beside a sheet the note that is selected in the tree is meant.
                                                                 if (const auto chosen = dialogs::showGraph(*this, open ? open->page->noteId() : tree_->selected().value_or(0), tree_->treeId()))
                                                                     openNote(*chosen, false);
                                                             });
                                                         }),
                                       item("Replace in many notes…", "Ctrl+R",
                                                         [this] {
                                                             if (!finishPages() || !dialogs::replaceInNotes(*this, tree_->treeId()))
                                                                 return;
                                                             for (const auto& each : pages_)
                                                                 each->page->refresh();
                                                             notesChanged();
                                                         }),
                                       item("Check links and attachments…", "", [this] {
                                           if (!finishPages())
                                               return;
                                           if (const auto id = dialogs::showLinkCheck(*this))
                                               openNote(*id, false);
                                           notesChanged(); // attachments may have been removed
                                       }),
                                       item("Check the vault…", "", [this] { later([this] { checkVault(); }); })});
        using Format = NotePage::Format;
        const auto format = [this](const std::string& text, const char* keys, Format which) {
            return item(text, keys, [this, which] {
                if (const auto open = current())
                    open->page->format(which);
            });
        };
        auto headings = menu("Heading", {format("Next level", "Ctrl+H", Format::NextHeading), line(), format("Heading 1", "Ctrl+1", Format::Heading1), format("Heading 2", "Ctrl+2", Format::Heading2),
                                         format("Heading 3", "Ctrl+3", Format::Heading3), format("Heading 4", "Ctrl+4", Format::Heading4), format("Heading 5", "Ctrl+5", Format::Heading5),
                                         format("Heading 6", "Ctrl+6", Format::Heading6), format("No heading", "Ctrl+0", Format::NoHeading)});
        using edit::TableAction;
        const auto table = [this](const std::string& text, const char* keys, TableAction action) {
            return item(text, keys, [this, action] {
                if (const auto open = current())
                    open->page->editTable(action);
            });
        };
        auto tables = menu("Table", {format("New table", "Ctrl+Shift+T", Format::Table), format("From the clipboard", "", Format::TableFromClipboard), format("From a CSV file…", "", Format::TableFromFile),
                                     format("Table of notes", "", Format::TableOfNotes),
                                     table("Put the columns below each other", "", TableAction::Align), line(),
                                     table("Row above", "", TableAction::RowAbove), table("Row below", "Ctrl+Return", TableAction::RowBelow), table("Move the row up", "", TableAction::MoveRowUp),
                                     table("Move the row down", "", TableAction::MoveRowDown), table("Delete the row", "", TableAction::DeleteRow), line(),
                                     table("Column to the left", "", TableAction::ColumnLeft), table("Column to the right", "", TableAction::ColumnRight), table("Move the column left", "", TableAction::MoveColumnLeft),
                                     table("Move the column right", "", TableAction::MoveColumnRight), table("Delete the column", "", TableAction::DeleteColumn), line(),
                                     table("Align left", "", TableAction::AlignLeft), table("Centre", "", TableAction::AlignCenter), table("Align right", "", TableAction::AlignRight)});
        auto formats = menu("F&ormat", {format("Bold", "Ctrl+B", Format::Bold), format("Italic", "Ctrl+I", Format::Italic), format("Strikethrough", "Ctrl+Shift+S", Format::Strikethrough),
                                        format("Code", "Ctrl+M", Format::Code), headings->menuAction(), line(), format("Bullet list", "Ctrl+U", Format::BulletList),
                                        format("Numbered list", "Ctrl+O", Format::NumberedList), format("Task list", "Ctrl+T", Format::TaskList), format("Quotation", "Ctrl+Shift+Q", Format::Quote), line(),
                                        format("Link to an address", "Ctrl+K", Format::Link), format("Link to a note…", "Ctrl+L", Format::NoteLink), format("Attachment…", "Ctrl+Shift+I", Format::Attachment),
                                        line(), format("Code block", "Ctrl+Shift+M", Format::CodeBlock),
                                        item("Run the code block", "F5",
                                             [this] {
                                                 if (const auto open = current())
                                                     open->page->runBlock();
                                             }), tables->menuAction(), format("Horizontal line", "Ctrl+Shift+R", Format::Rule)});
        const auto claude = [this](const std::string& text, const char* keys, std::function<void(NotePage&)> action) {
            return item(text, keys, [this, action = std::move(action)] {
                if (const auto open = current())
                    action(*open->page);
            });
        };
        auto intelligence = menu("&AI", {item("Ask Claude about your notes…", "F12", [this] { later([this] { showTalk(); }); }), line(),
                                         claude("Write a new text here…", "Ctrl+G", [](NotePage& page) { page.writeWithClaude(); }), line(),
                                         claude("Correct the selected text", "Ctrl+Shift+G", [](NotePage& page) { page.askClaude(false); }),
                                         claude("Own instruction for the selected text…", "Ctrl+Shift+J", [](NotePage& page) { page.askClaude(true); }), line(),
                                         item("Settings of Claude…", "", [this] { dialogs::showSettings(*this, "Claude"); })});
        std::vector<QAction*> sizes;
        for (const int percent : {80, 90, 100, 110, 125, 150, 175, 200, 250})
            sizes.push_back(item(std::to_string(percent) + " %", "", [this, percent] {
                Settings settings = environment_.settings;
                settings.scale = percent;
                setSettings(settings);
            }));
        auto view = menu("&View", {item("Source, split, preview", "Ctrl+E", [this] { cycleMode(); }), item("Show the note at the other side", "Ctrl+Shift+B", run(Command::OpenBeside)),
                                   item("Tree or text", "F6",
                                        [this] {
                                            const auto open = current();
                                            if (!tree_->hasTreeFocus() || !open)
                                            {
                                                side_->setCurrentWidget(tree_);
                                                tree_->focusTree();
                                            }
                                            else
                                                open->page->focusEditor();
                                        }),
                                   item("Details of the note", "F4",
                                        [this] {
                                            if (const auto open = current())
                                            {
                                                const bool shown = !open->page->isDetailsShown();
                                                open->page->setDetailsShown(shown);
                                                if (!isDivided())
                                                    details_ = shown;
                                            }
                                        }),
                                   line(), item("Larger letters", "Ctrl++", [this] { zoom(1); }), item("Smaller letters", "Ctrl+-", [this] { zoom(-1); }),
                                   item("Letters of the usual size", "", [this] { zoom(0); }), line(),
                                   menu("Size of the whole interface", sizes)->menuAction(), item("Light or dark", "F8",
                                        [this] {
                                            Settings settings = environment_.settings;
                                            settings.dark = !settings.dark;
                                            setSettings(settings);
                                        }),
                                   item("Full screen", "F11", [this] { window()->setWindowState(window()->windowState() ^ Qt::WindowFullScreen); })});
        auto help = menu("&Help", {item("Keys", "F1", [this] { dialogs::showHelp(*this); }),
                                   item("Make the help tree 'Tree MD'…", "", [this] { later([this] { makeHelpTree(); }); }),
                                   item("Look for a new version…", "", [this] { later([this] { lookForUpdate(true); }); }),
                                   item("About Tree MD", "", [this] {
                                       dialogs::inform(*this, std::string(APP_NAME) + " " + appVersion(), "Markdown notes in trees.\n\nThis vault: " + vault_->directory().string());
                                   })});
        auto* bar = new QMenuBar;
        for (QMenu* each : std::initializer_list<QMenu*>{file, noteMenu, formats, buildSheetMenu(), intelligence, tasks, search, view, help})
        {
            each->setParent(bar, each->windowFlags());
            bar->addMenu(each);
        }
        return bar;
    }

    bool MainWindow::isKeyOfMenu(const QKeyEvent& event) const
    {
        const QKeySequence keys(event.keyCombination());
        return std::ranges::any_of(menuBar_->findChildren<QAction*>(), [&](const QAction* action) { return action->isEnabled() && action->shortcuts().contains(keys); });
    }

    QMenu* MainWindow::buildSheetMenu()
    {
        const auto in = [this](const std::string& text, std::function<void(SheetPage&)> action) {
            return item(text, "", [this, action = std::move(action)] {
                later([this, action] {
                    if (const auto open = currentBook())
                        action(*open->page);
                    else
                        showStatus("Open the sheets of the tree first (Shift+F4).");
                });
            });
        };
        return menu("Sh&eets", {
            item("Sheets of this tree", "Shift+F4", [this] { command(Command::Sheets); }), line(), in("New sheet", [](SheetPage& page) { page.addSheet(); }),
            in("Rename the sheet…", [](SheetPage& page) { page.renameSheet(); }), in("Copy the sheet", [](SheetPage& page) { page.copySheet(); }), in("Move it to the left", [](SheetPage& page) { page.moveSheet(-1); }),
            in("Move it to the right", [](SheetPage& page) { page.moveSheet(1); }), in("Delete the sheet…", [](SheetPage& page) { page.deleteSheet(); }), line(),
            in("Add a row", [](SheetPage& page) { page.addRows(1); }), in("Add 10 rows", [](SheetPage& page) { page.addRows(10); }), in("Insert rows above", [](SheetPage& page) { page.insertRows(false); }),
            in("Delete the selected rows", [](SheetPage& page) { page.deleteRows(); }), line(), in("Add a column", [](SheetPage& page) { page.addColumns(1); }),
            in("Add 10 columns", [](SheetPage& page) { page.addColumns(10); }), in("Insert columns to the left", [](SheetPage& page) { page.insertColumns(false); }),
            in("Delete the selected columns", [](SheetPage& page) { page.deleteColumns(); }), line(), in("Filter and order…", [](SheetPage& page) { page.filter(); }),
            in("Filter and sort again", [](SheetPage& page) { page.arrange(); }), in("Show all rows", [](SheetPage& page) { page.showAllRows(); }), in("Allowed values…", [](SheetPage& page) { page.editRule(); }), line(), in("New chart…", [](SheetPage& page) { page.editChart(); })});
    }
}
