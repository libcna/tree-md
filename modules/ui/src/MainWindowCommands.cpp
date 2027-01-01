// The part of MainWindow that does what the user asks for with a note or a tree, from whichever menu, key or panel it comes.
#include "treemd/ui/MainWindow.hpp"

#include <algorithm>

#include "treemd/core/Connections.hpp"
#include "treemd/core/Inbox.hpp"
#include "treemd/core/MarkdownExport.hpp"
#include "treemd/core/Platform.hpp"
#include "treemd/core/Templates.hpp"
#include "treemd/core/WebExport.hpp"
#include "treemd/ui/Clipboard.hpp"
#include "treemd/ui/Dialogs.hpp"

namespace treemd::ui
{
    using namespace core;
    using namespace treemd::core::utils;
    
    namespace
    {
        /// What is done with all notes that are selected in the tree.
        bool isForMany(Host::Command which)
        {
            using enum Host::Command;
            return which == MoveUp || which == MoveDown || which == Indent || which == Outdent || which == MoveTo || which == Trash || which == AddTags || which == ExportWeb || which == ExportMarkdown;
        }
    }

    void MainWindow::quickNote()
    {
        const auto text = dialogs::capture(*this);
        if (!text)
            return;
        const Id id = addToInbox(*vault_, tree_->treeId(), *text);
        notesChanged();
        showStatus("'" + vault_->store().info(id)->title + "' is in the Inbox.");
        nameGiven(id, vault_->store().info(id)->title);
    }

    void MainWindow::reloadEncrypted()
    {
        for (const auto& each : std::vector(pages_))
            if (const auto note = vault_->store().info(each->page->noteId()); note && (note->isEncrypted || each->page->isEncrypted()))
                each->page->reload();
        updateStatus();
    }

    bool MainWindow::lockNotes()
    {
        if (!vault_->store().isUnlocked())
            return true;
        if (!finishPages())
            return false;
        vault_->store().lock();
        reloadEncrypted();
        return true;
    }

    bool MainWindow::makeReadable(Id id)
    {
        Store& store = vault_->store();
        const auto isLeftBehind = [&store, id] {
            const auto note = store.info(id);
            return note && note->isLeftBehind;
        };
        const bool before = isLeftBehind();
        if (!dialogs::unlockNotes(*this))
            return false;
        reloadEncrypted();
        if (!isLeftBehind())
            return true;
        // Who has just said that the password is forgotten is not asked for it.
        if (!before || !dialogs::recoverNotes(*this))
            return false;
        reloadEncrypted();
        return true;
    }

    void MainWindow::toggleEncrypted(const NoteInfo& note)
    {
        if (!finishPages())
            return;
        Store& store = vault_->store();
        if (note.isProtected)
            throw ModelError("The note is protected. Take the protection away first.");
        const bool encrypt = !note.isEncrypted;
        std::vector<Id> ids{note.id};
        if (const int count = store.descendantCount(note.id); count > 0)
        {
            const auto answer = dialogs::askWithDescendants(*this, encrypt ? "Encrypt '" + note.title + "'?" : "Store '" + note.title + "' readable again?",
                                                            encrypt ? "Should the notes below it be encrypted too? Protected ones are left out." : "Should the notes below it be readable again too? Protected ones are left out.", count);
            if (!answer)
                return;
            if (*answer)
                for (const Id id : store.withDescendants(note.id))
                    if (const auto below = store.info(id); id != note.id && below && !below->isProtected && !below->deleted)
                        ids.push_back(id);
        }
        else if (!encrypt && !dialogs::confirm(*this, "Store '" + note.title + "' readable again?", "Its text and its earlier states will not be encrypted any more.", "Store readable"))
            return;
        if (encrypt ? !dialogs::unlockNotes(*this) : !makeReadable(note.id))
            return;
        if (!encrypt) // notes below it that have another password stay as they are
            std::erase_if(ids, [&store](Id id) { return store.info(id)->isLeftBehind; });
        if (encrypt)
            store.encrypt(ids);
        else
            store.decrypt(ids);
        for (const auto& each : std::vector(pages_))
            if (std::ranges::find(ids, each->page->noteId()) != ids.end())
                each->page->reload();
        showStatus(encrypt ? "Encrypted. Copies of the database that were made before still have the text." : "Readable again.");
        notesChanged();
    }

    void MainWindow::renameNote(Id noteId, const std::string& title)
    {
        // Links are rewritten in the stored texts, so these must be the newest ones.
        for (const auto& open : pages_)
            if (!open->page->save())
                throw ModelError("the text of '" + open->page->title() + "' could not be saved, and links in it may have to change.");
        const auto links = vault_->store().setTitle(noteId, title);
        if (links.changed > 0 || links.untouched > 0)
        {
            std::string text = "Links to this note were changed in " + std::to_string(links.changed) + (links.changed == 1 ? " note." : " notes.");
            if (links.untouched > 0)
                text += " " + std::to_string(links.untouched) + (links.untouched == 1 ? " protected note still has" : " protected notes still have") + " the old title.";
            showStatus(text);
        }
        for (const auto& open : pages_)
            open->page->refresh();
        notesChanged();
        nameGiven(noteId, title);
    }

    void MainWindow::linkMention(Id source, Id target)
    {
        try
        {
            // The place is looked for in the stored text, so that must be the newest one.
            for (const auto& open : pages_)
                if (!open->page->save())
                    throw ModelError("the text of '" + open->page->title() + "' could not be saved.");
            const auto words = treemd::core::linkMention(vault_->store(), source, target);
            showStatus(!words ? "The text does not mention the note any more." : "'" + *words + "' is a link now." + (vault_->store().keepsHistory() ? " The text before is in the history." : ""));
        }
        catch (const std::exception& error)
        {
            showStatus(std::string("No link was made: ") + error.what());
        }
        for (const auto& open : pages_)
            open->page->refresh();
        contentSaved(source);
    }

    void MainWindow::nameGiven(Id noteId, const std::string& name)
    {
        later([this, noteId, name] { askAboutName(noteId, name); });
    }

    void MainWindow::askAboutName(Id noteId, const std::string& name)
    {
        // Not above another question, nor while the title is being written, which is saved now and then.
        const bool isNaming = std::ranges::any_of(pages_, [&](const auto& open) { return open->page->noteId() == noteId && open->page->isNaming(); });
        if (dialogs::isOpen() || isNaming)
            return QTimer::singleShot(200, this, [this, noteId, name] { askAboutName(noteId, name); });
        Store& store = vault_->store();
        const auto note = store.info(noteId);
        if (!note || note->deleted)
            return;
        const bool isTitle = foldCase(note->title) == foldCase(name);
        if (!isTitle && !std::ranges::contains(store.aliases(noteId), foldCase(name), foldCase))
            return; // it has got another one meanwhile
        if (const auto wanted = store.wantedNamed(note->treeId, name))
        {
            if (dialogs::ask(*this, "Take '" + wanted->title + "' off the list of wanted notes?", "The note '" + store.pathText(noteId) + "' has this name now.", "Remove from the list", "Keep it", false) == true)
                store.removeWanted(wanted->id);
            else
                store.keepWanted(wanted->id);
            wanted_->refresh();
        }
        if (isTitle)
            askForTitle(*note);
    }

    void MainWindow::askForTitle(const NoteInfo& note)
    {
        Store& store = vault_->store();
        std::vector<NoteInfo> holders, others; // that can lose the name, and that keep it
        for (const auto& each : store.notesNamed(0, note.title)) // links lead to notes of all trees
            if (each.id != note.id)
                (each.alias.empty() || each.isProtected ? others : holders).push_back(each);
        if (holders.empty() && others.empty())
            return;
        const NoteInfo& other = holders.empty() ? others.front() : holders.front();
        const std::string who = "'" + store.pathText(other.id) + "'";
        if (holders.empty())
            return showStatus(who + " is called '" + note.title + "', too. Links to this name may ask which note is meant.");
        const std::string text = who + (holders.size() == 1 ? " has" : " and " + std::to_string(holders.size() - 1) + " more have") + " the title of this note as an alias." +
                                 (others.empty() ? " If the alias is removed there, links to the name lead to this note. If it stays, they may ask which one is meant." : " Links to the name may ask which note is meant.");
        if (!dialogs::confirm(*this, "Remove the alias '" + other.alias + "' of another note?", text, "Remove the alias"))
            return;
        for (const auto& each : holders)
            store.removeAlias(each.id, each.alias);
        for (const auto& open : pages_)
            open->page->refresh();
        notesChanged();
        showStatus(who + (holders.size() == 1 ? " has" : " and others have") + " lost the alias '" + other.alias + "'.");
    }

    std::optional<bool> MainWindow::askForAlias(const WantedNote& wanted)
    {
        Store& store = vault_->store();
        const auto there = store.notesNamed(0, wanted.title); // links lead to notes of all trees
        std::vector<NoteInfo> others;
        std::ranges::copy_if(there, std::back_inserter(others), [](const NoteInfo& note) { return !note.alias.empty(); });
        if (others.empty())
            return false;
        // One that can lose it is named first.
        std::ranges::stable_partition(others, [](const NoteInfo& note) { return !note.isProtected; });
        const bool isFree = others.size() == there.size() && !others.back().isProtected; // when all of them have lost it
        const std::string question = "Create the note '" + wanted.title + "'?";
        const std::string text = "'" + store.pathText(others.front().id) + "' " + (others.size() == 1 ? "has" : "and " + std::to_string(others.size() - 1) + " more have") + " this name as an alias.";
        if (others.front().isProtected)
            return dialogs::confirm(*this, question, text + " It is protected and keeps the alias, so links to the name may ask which note is meant.", "Create") ? std::optional(false) : std::nullopt;
        return dialogs::ask(*this, question, text + (isFree ? " If the alias is removed, links to the name lead to the new note. If it stays, they may ask which one is meant." : " Links to the name may ask which note is meant."),
                            "Create and remove the alias", "Create only", true);
    }

    void MainWindow::openExternally(const std::string& address)
    {
        std::error_code error;
        const std::string lower = foldCase(address);
        const bool web = startsWith(lower, "http://") || startsWith(lower, "https://") || startsWith(lower, "mailto:");
        const std::filesystem::path path = startsWith(address, "file://") ? platform::pathOfFileAddress(percentDecoded(address)) : std::filesystem::path(address);
        if (!web && platform::startsProgram(path))
            showStatus("'" + address + "' is a program and is not started from here.");
        else if (web || (path.is_absolute() && std::filesystem::exists(path, error)))
            environment_.openDocument(web ? address : path.string());
        else
            showStatus("'" + address + "' cannot be opened.");
    }

    void MainWindow::followLink(Id from, const std::string& target, bool newTab)
    {
        // The preview that was clicked may be made anew by what follows.
        later([this, from, target, newTab] {
            Store& store = vault_->store();
            const auto [name, heading] = store.readLink(target);
            const auto found = store.resolveLink(target, from);
            const auto open = [&](Id id) {
                if (id != from || heading.empty() || newTab)
                    openNote(id, newTab);
                const auto shown = current();
                if (!heading.empty() && shown && shown->page->noteId() == id)
                    later([this, id, heading] { // when the page has its size
                        if (const auto there = current(); there && there->page->noteId() == id)
                            there->page->goToHeading(heading);
                    });
            };
            if (found.size() == 1)
                return open(found.front().id);
            if (found.size() > 1)
            {
                if (const auto id = dialogs::chooseAmong(*this, std::to_string(found.size()) + " notes are called '" + name + "'. Which one do you mean?", found))
                    open(*id);
                return;
            }
            if (isUuid(name))
                return showStatus("The note of this link was deleted.");
            const auto source = store.info(from);
            if (!source)
                return;
            const std::string question = "Create the note '" + name + "'?", text = "No note has this name yet. The new one is put next to '" + source->title + "'.";
            const auto wanted = store.wantedNamed(source->treeId, name);
            // Both questions at once.
            const auto answer = wanted ? dialogs::ask(*this, question, text + " The name is in the list of wanted notes.", "Create and remove from the list", "Create only", true)
                                         : dialogs::confirm(*this, question, text, "Create") ? std::optional(false) : std::nullopt;
            if (!answer)
                return;
            const Id id = store.createNote(source->treeId, source->parentId, name).id;
            if (wanted && *answer)
                store.removeWanted(wanted->id);
            else if (wanted)
                store.keepWanted(wanted->id);
            openNote(id, newTab);
            notesChanged();
        });
    }

    void MainWindow::command(Command which, Id id)
    {
        if (id == 0 && isForMany(which) && tree_->hasTreeFocus())
            if (const auto notes = tree_->selection(); notes.size() > 1)
                return commandForAll(which, notes);
        // What is meant is what is shown now, not what is shown when it is done.
        if (id == 0 && which != Command::NewTask && which != Command::Sources) // which are for the tree or for all then
        {
            const bool tree = which == Command::RenameTree || which == Command::DeleteTree || which == Command::MoveTreeUp || which == Command::MoveTreeDown || which == Command::Sheets;
            const auto open = current();
            id = tree ? tree_->treeId() : open ? open->page->noteId() : tree_->selected().value_or(0);
        }
        // Later, because the menus and buttons that call this may be made anew by it.
        later([this, which, id] {
            try
            {
                runCommand(which, id);
            }
            catch (const std::exception& error)
            {
                dialogs::showError(*this, "That did not work.", error.what());
            }
        });
    }

    void MainWindow::commandForAll(Command which, const std::vector<Id>& notes)
    {
        later([this, which, notes] {
            try
            {
                runForAll(which, notes);
            }
            catch (const std::exception& error)
            {
                dialogs::showError(*this, "That did not work.", error.what());
            }
        });
    }

    void MainWindow::showCreated(Id noteId, std::optional<std::size_t> caret)
    {
        side_->setCurrentWidget(tree_);
        tree_->reload();
        openNote(noteId, false);
        notesChanged();
        later([this, noteId, caret] {
            const auto open = current();
            if (!open || open->page->noteId() != noteId)
                return;
            if (open->page->mode() == NotePage::Mode::Preview)
                open->page->setMode(NotePage::Mode::Split);
            open->page->placeCaret(caret);
        });
    }

    void MainWindow::create(Id reference, bool child)
    {
        Store& store = vault_->store();
        if (tree_->treeId() == 0)
        {
            runCommand(Command::NewTree, 0);
            if (tree_->treeId() == 0)
                return;
        }
        const auto note = reference != 0 ? store.info(reference) : std::nullopt;
        Id created = 0;
        if (!note || note->deleted || note->treeId != tree_->treeId())
            created = store.createNote(tree_->treeId(), std::nullopt, "Untitled").id;
        else if (child)
        {
            created = store.createNote(note->treeId, note->id, "Untitled").id;
            store.setExpanded(note->id, true);
        }
        else
        {
            const auto siblings = store.children(note->treeId, note->parentId);
            const auto at = std::ranges::find_if(siblings, [&](const NoteInfo& each) { return each.id == note->id; });
            created = store.createNote(note->treeId, note->parentId, "Untitled", static_cast<int>(at - siblings.begin()) + 1).id;
        }
        side_->setCurrentWidget(tree_);
        tree_->reload();
        openNote(created, false);
        notesChanged();
        // After the refresh, which would take the focus away from the title.
        later([this] {
            if (const auto open = current())
            {
                if (open->page->mode() == NotePage::Mode::Preview)
                    open->page->setMode(NotePage::Mode::Split);
                open->page->focusTitle();
            }
        });
    }

    void MainWindow::exportTo(const std::vector<Id>& exported, const std::filesystem::path& directory, bool asWeb)
    {
        const auto tell = [this](const std::string& header, int notes, int files, int missing, const std::filesystem::path& where, const std::string& more, const std::filesystem::path& toOpen) {
            std::string text = std::to_string(notes) + (notes == 1 ? " note" : " notes") + " and " + std::to_string(files) + (files == 1 ? " file" : " files") + " are in " + where.string() + "." + more;
            if (missing > 0)
                text += "\n" + std::to_string(missing) + " attachments are missing in the vault and could not be exported.";
            if (dialogs::confirm(*this, header, text, "Open"))
                environment_.openDocument(toOpen.string());
        };
        if (asWeb)
        {
            const auto made = exportWeb(*vault_, exported, directory, environment_.settings.headingColors);
            tell("The web pages are ready.", made.notes, made.files, made.missing, made.directory, {}, made.index);
            return;
        }
        const auto made = exportMarkdown(*vault_, exported, directory);
        tell("The markdown files are ready.", made.notes, made.files, made.missing, made.path,
             made.outside == 0 ? std::string() : "\n" + std::to_string(made.outside) + (made.outside == 1 ? " link leads" : " links lead") + " to no single exported note and stayed as written.",
             std::filesystem::is_directory(made.path) ? made.path : made.path.parent_path());
    }

    void MainWindow::runForAll(Command which, const std::vector<Id>& given)
    {
        Store& store = vault_->store();
        std::vector<NoteInfo> notes;
        // What is below another one of them goes with it. Tags are not handed down, so each note gets them.
        for (const Id id : which == Command::AddTags ? given : treeChanges_.topmost(given))
            if (const auto note = store.info(id); note && !note->deleted)
                notes.push_back(*note);
        if (notes.empty())
            return;
        std::vector<Id> ids;
        for (const auto& note : notes)
            ids.push_back(note.id);
        const bool isOne = notes.size() == 1;
        const std::string what = isOne ? "'" + notes.front().title + "'" : std::to_string(notes.size()) + " notes";
        switch (which)
        {
        case Command::MoveUp:
        case Command::MoveDown:
        case Command::Indent:
        case Command::Outdent:
        {
            if (notes.front().treeId != tree_->treeId())
                return; // the tree at the left shows another tree, so nobody would see what moves
            using enum TreeChanges::Step;
            if (!treeChanges_.move(ids, which == Command::MoveUp ? Up : which == Command::MoveDown ? Down : which == Command::Indent ? Indent : Outdent))
                return;
            break;
        }
        case Command::MoveTo:
        {
            const auto destination = dialogs::chooseDestination(*this, notes);
            if (!destination)
                return;
            if (treeChanges_.moveTo(ids, destination->treeId, destination->parentId))
                NoteTree::tellPlace(*this, ids);
            if (destination->parentId)
                store.setExpanded(*destination->parentId, true);
            tree_->showTree(destination->treeId);
            notesChanged();
            later([this, ids] { tree_->reveal(ids); });
            return;
        }
        case Command::Trash:
        {
            for (const Id id : ids)
                store.requireWritable(id);
            const bool hasMore = std::ranges::any_of(notes, [](const NoteInfo& note) { return note.childCount > 0; });
            const std::string more = !hasMore ? "" : isOne ? "The notes below it go with it. " : "The notes below them go with them. ";
            if ((!isOne || hasMore) && !dialogs::confirm(*this, "Move " + what + " to the trash?", more + "They can be restored from the trash.", "Move to the trash"))
                return;
            if (!finishPages())
                return;
            treeChanges_.trash(ids);
            showStatus(what + (isOne ? " is" : " are") + " in the trash (File, Trash…). Ctrl+Z in the tree takes it back.");
            break;
        }
        case Command::AddTags:
        {
            if (!finishPages())
                return;
            for (const Id id : ids)
                store.requireWritable(id);
            const auto text = dialogs::askText(*this, "Add tags to " + what, "Tags, with commas between them:");
            if (!text)
                return;
            int changed = 0;
            Transaction transaction(store.database());
            for (const Id id : ids)
            {
                bool isAdded = false;
                for (const auto& name : split(*text, ','))
                    isAdded = store.addTag(id, name) || isAdded;
                changed += isAdded ? 1 : 0;
            }
            transaction.commit();
            showStatus(changed == 0 ? "They have these tags already." : std::to_string(changed) + (changed == 1 ? " note has" : " notes have") + " new tags.");
            break;
        }
        case Command::ExportWeb:
        case Command::ExportMarkdown:
            if (!finishPages())
                return;
            if (const auto directory = dialogs::chooseFolder(*this, which == Command::ExportWeb ? "Where should the folder with the web pages go?" : "Where should the markdown files go?"))
                exportTo(ids, *directory, which == Command::ExportWeb);
            return;
        default: return;
        }
        notesChanged();
    }

    void MainWindow::takeBack(bool isBack)
    {
        const std::string name = isBack ? treeChanges_.undoName() : treeChanges_.redoName();
        if (name.empty())
            return showStatus(isBack ? "No note was moved or deleted that could be brought back." : "Nothing was taken back that could be done again.");
        if (!finishPages())
            return;
        const auto notes = isBack ? treeChanges_.undo() : treeChanges_.redo();
        const auto first = vault_->store().info(notes.front());
        showStatus((isBack ? "Taken back: " : "Done again: ") + name + (notes.size() == 1 && !first->deleted ? ". It is at " + vault_->store().pathText(first->id) : "") + ".");
        notesChanged();
        later([this, notes] { tree_->reveal(notes); });
    }

    void MainWindow::runCommand(Command which, Id id)
    {
        Store& store = vault_->store();
        switch (which)
        {
        case Command::OpenBeside: return openBeside(id);
        case Command::UndoMove: return takeBack(true);
        case Command::RedoMove: return takeBack(false);
        case Command::Sheets: return openSheets(id);
        case Command::NewTree:
            if (const auto name = dialogs::askText(*this, "New tree", "Name:"))
            {
                tree_->showTree(store.createTree(*name).id);
                notesChanged();
            }
            return;
        case Command::Unlock:
            if (!store.hasPassword())
                showStatus("No note is encrypted.");
            else if (finishPages())
                (void)makeReadable(id);
            return;
        case Command::Lock:
            if (lockNotes())
                showStatus("The encrypted notes are locked.");
            return;
        case Command::NewTask:
        case Command::NewNoteTask:
        case Command::EditTask:
        {
            Tasks tasks(store);
            Task task;
            if (which == Command::EditTask)
            {
                const auto found = tasks.task(id);
                if (!found)
                    throw ModelError("The task does not exist any more.");
                task = *found;
            }
            else
            {
                if (tree_->treeId() == 0)
                    runCommand(Command::NewTree, 0);
                task.treeId = tree_->treeId();
                if (task.treeId == 0)
                    return;
                if (id != 0)
                    task.noteId = id;
            }
            if (const auto changed = dialogs::editTask(*this, task))
            {
                tasks.save(*changed);
                tasksChanged();
            }
            return;
        }
        case Command::DeleteTask:
        {
            Tasks tasks(store);
            if (const auto task = tasks.task(id); task && dialogs::confirm(*this, "Delete the task '" + task->title + "'?", "It cannot be brought back. A task that is done can also be ticked off.", "Delete"))
            {
                tasks.remove(id);
                tasksChanged();
            }
            return;
        }
        case Command::CreateWanted:
        case Command::CreateWantedBelow:
        {
            const auto wanted = store.wantedNote(id);
            if (!wanted || !finishPages())
                return;
            std::optional<Id> parent;
            if (const auto open = current(); open && which == Command::CreateWantedBelow)
                if (const auto shown = store.info(open->page->noteId()); shown && shown->treeId == wanted->treeId)
                    parent = shown->id;
            const auto takeAlias = askForAlias(*wanted);
            if (!takeAlias)
                return;
            const Id made = store.createWanted(id, parent, Store::AT_END, *takeAlias).id;
            if (parent)
                store.setExpanded(*parent, true);
            showCreated(made, std::nullopt);
            return;
        }
        case Command::Sources:
        {
            if (!finishPages())
                return;
            const auto note = dialogs::showSources(*this, id);
            for (const auto& each : pages_)
                each->page->refresh(); // a source may have another title now
            notesChanged();
            if (note)
                openNote(*note, false);
            return;
        }
        case Command::ShowWantedLinks:
            if (const auto wanted = store.wantedNote(id))
            {
                const auto notes = store.wantedBy(id);
                if (notes.empty())
                    showStatus("No note of this tree has a link to '" + wanted->title + "'.");
                else if (notes.size() == 1)
                    openNote(notes.front().id, false);
                else if (const auto chosen = dialogs::chooseAmong(*this, std::to_string(notes.size()) + " notes have a link to '" + wanted->title + "'. Which one do you want to see?", notes))
                    openNote(*chosen, false);
            }
            return;
        case Command::RemoveWanted:
            if (const auto wanted = store.wantedNote(id))
            {
                store.removeWanted(id);
                wanted_->refresh();
                showStatus("'" + wanted->title + "' is off the list of wanted notes.");
            }
            return;
        case Command::DailyNote:
        case Command::FromTemplate:
        {
            if (!finishPages())
                return;
            if (tree_->treeId() == 0)
                runCommand(Command::NewTree, 0);
            if (tree_->treeId() == 0)
                return;
            if (which == Command::DailyNote)
            {
                const auto day = dailyNote(*vault_, tree_->treeId(), Moment::now());
                showCreated(day.id, day.caret);
                if (!day.existed)
                    nameGiven(day.id, vault_->store().info(day.id)->title);
                return;
            }
            const auto chosen = dialogs::chooseTemplate(*this);
            if (!chosen)
                return;
            // Behind the note that is shown, as any new note.
            std::optional<Id> parent;
            int position = Store::AT_END;
            if (const auto shown = id != 0 ? store.info(id) : std::nullopt; shown && !shown->deleted && shown->treeId == tree_->treeId())
            {
                parent = shown->parentId;
                const auto siblings = store.children(shown->treeId, parent);
                position = static_cast<int>(std::ranges::find_if(siblings, [&](const NoteInfo& each) { return each.id == shown->id; }) - siblings.begin()) + 1;
            }
            const auto made = createFromTemplate(*vault_, chosen->templateId, tree_->treeId(), parent, chosen->title, position, Moment::now());
            showCreated(made.id, made.caret);
            nameGiven(made.id, vault_->store().info(made.id)->title);
            return;
        }
        case Command::RenameTree:
        {
            const auto tree = store.tree(id);
            if (!tree)
                return;
            if (const auto name = dialogs::askText(*this, "Rename the tree", "Name:", tree->name))
            {
                store.renameTree(tree->id, *name);
                notesChanged();
            }
            return;
        }
        case Command::MoveTreeUp:
        case Command::MoveTreeDown:
        {
            const auto trees = store.trees();
            const auto at = std::ranges::find_if(trees, [&](const Tree& each) { return each.id == id; });
            const auto to = (at - trees.begin()) + (which == Command::MoveTreeUp ? -1 : 1);
            if (at == trees.end() || to < 0 || to >= static_cast<std::ptrdiff_t>(trees.size()))
                return;
            store.moveTree(at->id, static_cast<int>(to));
            notesChanged();
            return;
        }
        case Command::DeleteTree:
        {
            const auto tree = store.tree(id);
            if (!tree)
                return;
            if (!finishPages())
                return; // the status line tells what cannot be stored
            const auto count = store.treeNotes(tree->id).size();
            const int filled = sheet::sheetsWithContent(store, tree->id);
            const std::string sheets = filled == 0 ? "" : filled == 1 ? " and its sheet" : " and its " + std::to_string(filled) + " sheets";
            if (!dialogs::confirm(*this, "Delete the tree '" + tree->name + "'?",
                                  "Its " + std::to_string(count) + (count == 1 ? " note" : " notes") + " with all attachments, its notes in the trash" + sheets + " are removed for good. This cannot be undone.", "Delete"))
                return;
            vault_->deleteTree(tree->id);
            notesChanged();
            return;
        }
        default: break;
        }

        if (which == Command::NewSibling || which == Command::NewChild)
            return create(id, which == Command::NewChild);
        const auto note = id != 0 ? store.info(id) : std::nullopt;
        if (!note || note->deleted)
            return;
        if (isForMany(which))
            return runForAll(which, {id});
        switch (which)
        {
        case Command::OpenInNewTab:
            if (const auto shown = current(); shown && shown->page->noteId() == id)
                showStatus("'" + note->title + "' is open in this tab already.");
            else
                openNote(id, true);
            return;
        case Command::Duplicate:
        {
            // What is written but not saved yet belongs to the copy, too.
            if (!finishPages() || (note->isEncrypted && !makeReadable(id)))
                return;
            if (const auto parent = note->parentId ? store.info(*note->parentId) : std::nullopt; parent && parent->isProtected)
                throw ModelError("The note '" + parent->title + "' is protected, so no note can be added below it.");
            const auto choice = dialogs::askCopy(*this, *store.info(id));
            if (!choice)
                return;
            const auto created = duplicateNote(*vault_, id, choice->title, choice->withDetails);
            showCreated(created.id, std::nullopt);
            nameGiven(created.id, store.info(created.id)->title);
            showStatus("This is the copy of '" + store.info(id)->title + "'.");
            return;
        }
        case Command::Rename:
            openNote(id, false);
            if (const auto page = current())
                page->page->focusTitle();
            return;
        case Command::ToggleFavorite: store.setFavorite(id, !note->favorite); break;
        case Command::Appearance:
        {
            if (!finishPages())
                return;
            store.requireWritable(id);
            dialogs::NoteLook present;
            for (const auto& property : store.properties(id))
                if (Store::isLook(property.key))
                    (foldCase(property.key) == "icon" ? present.icon : present.color) = property.value;
            const auto look = dialogs::chooseLook(*this, note->title, present);
            if (!look)
                return;
            store.setLook(id, look->icon, look->color);
            break;
        }
        case Command::NewReminder:
            if (const auto choice = dialogs::askReminder(*this, note->title))
            {
                Tasks tasks(store);
                const Id reminder = tasks.remind(id, choice->days, choice->text, nowMillis());
                showStatus("'" + note->title + "' comes back to mind on " + formatTime(tasks.reminder(reminder)->dueAt) + ".");
                tasksChanged();
            }
            return;
        case Command::History:
        {
            if (!finishPages())
                return;
            if (note->isEncrypted && !makeReadable(id))
                return;
            const auto version = dialogs::showHistory(*this, *note);
            if (!version)
                return;
            store.restoreVersion(*version);
            showStatus(environment_.settings.historyCount > 0 ? "The version is back. The state before is in the history too." : "The version is back.");
            for (const auto& each : pages_)
                each->page->refresh();
            break;
        }
        case Command::ToggleProtected:
        {
            if (!finishPages())
                return;
            const bool protect = !note->isProtected;
            bool descendants = false;
            if (const int count = store.descendantCount(id); count > 0)
            {
                const auto answer = dialogs::askWithDescendants(*this, protect ? "Protect '" + note->title + "'?" : "Take the protection of '" + note->title + "' away?",
                                                                protect ? "A protected note cannot be changed or deleted. Should the notes below it be protected too?"
                                                                        : "Should the notes below it be changeable again too?",
                                                                count);
                if (!answer)
                    break; // the button has switched itself already; the refresh puts it right
                descendants = *answer;
            }
            vault_->setProtected(id, protect, descendants);
            showStatus(protect ? "Protected." : "Not protected any more.");
            break;
        }
        case Command::ToggleEncrypted: toggleEncrypted(*note); return;
        case Command::CopyLink:
            copyToClipboard(store.linkTo(id));
            showStatus("The link " + store.linkTo(id) + " is in the clipboard.");
            return;
        default: return;
        }
        notesChanged();
    }
}
