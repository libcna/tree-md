// The part of NotePage at the right: the headings of the text, tasks, tags, properties, sources, attachments and the notes that
// have something to do with this one.
#include "treemd/ui/NotePage.hpp"

#include <algorithm>
#include <utility>

#include <QBoxLayout>
#include <QGridLayout>

#include "treemd/core/Connections.hpp"
#include "treemd/core/WikiLink.hpp"
#include "treemd/ui/Clipboard.hpp"
#include "treemd/ui/Dialogs.hpp"
#include "treemd/ui/TaskViews.hpp"

namespace treemd::ui
{
    using namespace treemd::core::utils;
    namespace
    {
        constexpr const char* MENTIONS_OPEN = "details.mentions";
        constexpr const char* SIMILAR_OPEN = "details.similar";

        QLabel* heading(const std::string& text) { return cutLabel(text, "side-heading"); }

        QPushButton* link(const std::string& text, const std::string& tip, std::function<void()> action)
        {
            auto* const made = linkButton(text, std::move(action));
            made->setFocusPolicy(Qt::NoFocus);
            setTip(made, tip);
            return made;
        }

        /// A button of a tool bar that gives way in a narrow panel: its text is cut then.
        QPushButton* narrowButton(const std::string& text, const std::string& tip, std::function<void()> action)
        {
            auto* const made = link(text, tip, std::move(action));
            setClass(made, "tool-button");
            made->unsetCursor();
            return made;
        }

        QPushButton* removeButton(std::function<void()> action, const std::string& tip = {})
        {
            auto* const made = button("✕", std::move(action));
            setClass(made, "chip-remove");
            made->setFocusPolicy(Qt::NoFocus);
            setTip(made, tip);
            return made;
        }

        void add(QWidget* column, QWidget* widget) { static_cast<QBoxLayout*>(column->layout())->addWidget(widget); }
        /// The same for what is not wider than its text.
        void addLeft(QWidget* column, QWidget* widget) { static_cast<QBoxLayout*>(column->layout())->addWidget(widget, 0, Qt::AlignLeft); }

        /// A heading with buttons at the right side, which stand on the same line.
        QFrame* headLine(const std::string& text, std::initializer_list<QWidget*> buttons)
        {
            auto* const line = row(0, {heading(text), spring()});
            for (QWidget* const each : buttons)
                static_cast<QBoxLayout*>(line->layout())->addWidget(each, 0, Qt::AlignBottom);
            return line;
        }

        QFrame* padded(QWidget* widget, const QMargins& room)
        {
            auto* const around = column(0, {});
            around->layout()->setContentsMargins(room);
            addLeft(around, widget);
            return around;
        }

        /// A tag or another name of the note, with a button that takes it away.
        QFrame* chip(QWidget* name, QPushButton* remove)
        {
            auto* const made = row(0, {name, remove});
            made->layout()->setContentsMargins(px(8), 0, px(2), 0);
            setClass(made, "tag-chip");
            return made;
        }

        ColumnField* field(int columns, const std::string& text, const std::string& prompt = {})
        {
            auto* const made = new ColumnField(columns, text);
            made->setPlaceholderText(qs(prompt));
            return made;
        }
        /// One that is as wide as the panel.
        ColumnField* wideField(const std::string& prompt)
        {
            auto* const made = field(12, {}, prompt);
            made->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
            return made;
        }
    }

    void NotePage::buildDetails()
    {
        auto* const headings = new QFrame;
        contents_ = new QVBoxLayout(headings);
        contents_->setContentsMargins(0, 0, 0, 0);
        contents_->setSpacing(0);
        contents_->setAlignment(Qt::AlignTop);
        contentsScroll_ = new ScrollColumn(headings);
        setClass(contentsScroll_, "contents-scroll");
        headings->setAutoFillBackground(false); // the panel is seen behind it
        contentsScroll_->viewport()->setAutoFillBackground(false);
        contentsPart_ = column(1, {heading("Contents"), contentsScroll_});

        auto* const all = new QFrame;
        details_ = new QVBoxLayout(all);
        details_->setSpacing(4);
        details_->addWidget(contentsPart_);
        detailsScroll_ = new ScrollColumn(all, "details");
        detailsScroll_->setFrameShape(QFrame::StyledPanel);
        setClass(detailsScroll_, "details-scroll");
        detailsScroll_->setMinimumWidth(170);
    }

    void NotePage::applyScaleOfDetails()
    {
        details_->setContentsMargins(px(10), px(4), px(10), px(12));
        if (std::exchange(detailsScale_, scaleFactor()) == scaleFactor() || note_.id == 0)
            return;
        rebuildDetails();
        headings_.reset();
        updateContents();
    }

    void NotePage::updateContents()
    {
        auto headings = core::md::outline(core::md::parse(source()));
        const auto same = [](const core::md::Heading& a, const core::md::Heading& b) { return a.level == b.level && a.text == b.text; };
        if (headings_ && std::ranges::equal(headings, *headings_, same))
            return;
        clear(contents_);
        int least = 6;
        for (const auto& each : headings)
            least = std::min(least, each.level);
        int height = 0;
        for (std::size_t i = 0; i < headings.size(); ++i)
        {
            auto* const row = link(headings[i].text.empty() ? "…" : headings[i].text, {}, [this, i] { goToHeading(i); });
            setClass(row, "link-button contents-row");
            auto* const line = padded(row, QMargins(px(12) * (headings[i].level - least), 0, 0, 0));
            contents_->addWidget(line);
            height += line->sizeHint().height();
        }
        contentsScroll_->setFixedHeight(std::clamp(height, 36, px(260))); // the tags and the others below it stay in sight
        contentsPart_->setVisible(!headings.empty());
        headings_ = std::move(headings);
    }

    void NotePage::commitFields()
    {
        for (const auto& field : std::vector(fields_))
            field.take();
    }

    bool NotePage::isTypingDetails() const
    {
        const std::string title = core::utils::trim(str(title_->text()));
        return !note_.isProtected && ((!title.empty() && title != note_.title) || std::ranges::any_of(fields_, [](const Field& field) { return field.isTyped(); }));
    }

    void NotePage::rebuildDetails()
    {
        // This happens at any time, as when another program changes some other note. Half a word is neither lost nor stored then.
        const auto before = std::exchange(fields_, {});
        const QWidget* const present = window()->focusWidget();
        detailsLife_ = std::make_shared<int>(); // the fields of before lose the focus now, which does not mean that the user is done
        for (const auto& old : before)
            if (old.widget == present)
                old.widget->clearFocus();
        details_->removeWidget(contentsPart_);
        clear(details_);
        details_->addWidget(contentsPart_);
        for (QWidget* const part : {tasksPart(), tagsPart(), aliasesPart(), propertiesPart(), sourcesPart(), attachmentsPart(), backlinksPart(), linkedNotesPart_ = linkedNotesPart(),
                                    mentionsPart_ = mentionsPart(), similarPart_ = similarPart(), infoPart()})
        {
            details_->addWidget(part);
            part->show(); // a field takes the focus only then
        }
        details_->addStretch(1);
        for (const auto& old : before)
        {
            const auto now = std::ranges::find_if(fields_, [name = old.name()](const Field& field) { return field.name() == name; });
            if (now == fields_.end())
                continue;
            if (old.isNew ? !old.widget->text().isEmpty() : old.isTyped())
                now->widget->setText(old.widget->text());
            if (old.widget != present)
                continue;
            now->widget->setFocus();
            const int length = static_cast<int>(now->widget->text().size()), caret = std::min(old.widget->cursorPosition(), length);
            if (const int start = old.widget->selectionStart(); start >= 0)
            {
                const int end = std::min(old.widget->selectionEnd(), length), anchor = old.widget->cursorPosition() == start ? end : std::min(start, length);
                now->widget->setSelection(anchor, caret - anchor);
            }
            else
                now->widget->setCursorPosition(caret);
        }
    }

    void NotePage::showChangedDetails()
    {
        later([this] {
            rebuildDetails();
            host_.notesChanged();
        });
    }

    QWidget* NotePage::tagsPart()
    {
        auto* const chips = new QFrame;
        auto* const flow = new FlowLayout(chips, 4);
        for (const auto& tag : store().tags(note_.id))
        {
            auto* const name = link(tag, "Show the notes with this tag", [this, tag] { host_.searchFor(tag.find(' ') == std::string::npos ? "tag:" + tag : "tag:\"" + tag + "\""); });
            flow->addWidget(chip(name, note_.isProtected ? nullptr : removeButton([this, tag] {
                store().removeTag(note_.id, tag);
                showChangedDetails();
            })));
        }
        if (note_.isProtected)
            return column(4, {heading("Tags"), chips});
        auto* const added = wideField("Add a tag");
        connect(added, &QLineEdit::returnPressed, this, [this, added] {
            // Several tags may be given at once, with commas between them.
            bool isAdded = false;
            for (const auto& name : core::utils::split(str(added->text()), ','))
                isAdded = store().addTag(note_.id, name) || isAdded;
            added->clear();
            if (isAdded)
                showChangedDetails();
        });
        fields_.push_back({[] { return "tag"; }, added, true, [] { return false; }, [] {}});
        return column(4, {heading("Tags"), chips, added});
    }

    QWidget* NotePage::aliasesPart()
    {
        auto* const chips = new QFrame;
        auto* const flow = new FlowLayout(chips, 4);
        for (const auto& alias : store().aliases(note_.id))
        {
            auto* const name = cutLabel(alias);
            setTip(name, "[[" + alias + "]] leads to this note, too");
            flow->addWidget(chip(name, note_.isProtected ? nullptr : removeButton([this, alias] {
                store().removeAlias(note_.id, alias);
                showChangedDetails();
            })));
        }
        if (note_.isProtected)
            return column(4, {heading("Aliases"), chips});
        auto* const added = wideField("Add another name");
        setTip(added, "Links and searches find the note by it as by its title.");
        connect(added, &QLineEdit::returnPressed, this, [this, field = QPointer(added)] {
            const std::string name = core::utils::trim(str(field->text())); // may have a comma in it, so there is one at a time
            if (name.empty())
                return;
            try
            {
                const auto same = store().resolveLink(name); // before it is this note, too
                const auto other = std::ranges::find_if(same, [this](const core::NoteInfo& each) { return each.id != note_.id; });
                if (other != same.end() && !core::utils::isUuid(name) &&
                    !dialogs::confirm(host_, "Call this note '" + name + "', too?",
                                      "'" + store().pathText(other->id) + "' is called so already. Links to this name will ask which note is meant.", "Add the alias"))
                    return;
                if (!store().addAlias(note_.id, name))
                    return host_.showStatus("The note is called '" + name + "' already.");
            }
            catch (const std::exception& error)
            {
                return host_.showStatus(error.what());
            }
            if (field) // the details may have been made anew while the user was asked
                field->clear();
            host_.nameGiven(note_.id, name);
            showChangedDetails();
        });
        fields_.push_back({[] { return "alias"; }, added, true, [] { return false; }, [] {}});
        return column(4, {heading("Aliases"), chips, added});
    }

    QWidget* NotePage::propertiesPart()
    {
        auto* const table = new QFrame;
        auto* const grid = new QGridLayout(table);
        grid->setContentsMargins(0, 0, 0, 0);
        grid->setHorizontalSpacing(4);
        grid->setVerticalSpacing(3);
        int row = 0;
        const auto valueField = [](const std::string& text, const std::string& prompt = {}) {
            auto* const made = field(12, text, prompt);
            made->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
            return made;
        };
        for (const auto& property : store().properties(note_.id))
        {
            auto* const key = field(7, property.key);
            auto* const value = valueField(property.value);
            key->setCursorPosition(0);
            value->setCursorPosition(0);
            key->setReadOnly(note_.isProtected);
            value->setReadOnly(note_.isProtected);
            grid->addWidget(key, row, 0);
            grid->addWidget(value, row, 1);
            if (note_.isProtected)
            {
                ++row;
                continue;
            }
            // The fields belong to this note, also when the page shows another one by the time they lose the focus.
            const auto name = std::make_shared<std::string>(property.key);
            const auto takeKey = [this, id = note_.id, name, key] {
                const std::string wanted = core::utils::trim(str(key->text()));
                if (wanted == *name)
                    return false;
                if (store().renameProperty(id, *name, wanted))
                {
                    if (core::Store::isLook(*name) || core::Store::isLook(wanted))
                        host_.notesChanged(); // the tree shows it
                    *name = wanted;
                    return true;
                }
                key->setText(qs(*name));
                return false;
            };
            // Only what was changed in this field: the value may have been given a new one elsewhere.
            const auto known = std::make_shared<std::string>(property.value);
            const auto takeValue = [this, id = note_.id, name, known, value] {
                const std::string typed = str(value->text());
                if (typed == *known)
                    return;
                for (const auto& stored : store().properties(id))
                    if (stored.key == *name)
                        store().setProperty(id, *name, typed);
                *known = typed;
                if (core::Store::isLook(*name))
                    host_.notesChanged();
            };
            // The user is done with a field with Enter, or by going elsewhere.
            const auto commitKey = [this, takeKey] {
                if (takeKey())
                    later([this] { rebuildDetails(); });
            };
            connect(key, &QLineEdit::returnPressed, this, commitKey);
            connect(value, &QLineEdit::returnPressed, this, takeValue);
            onFocusLost(key, detailsLife_, commitKey);
            onFocusLost(value, detailsLife_, takeValue);
            fields_.push_back({[name] { return "key of " + *name; }, key, false, [key, name] { return core::utils::trim(str(key->text())) != *name; }, [takeKey] { (void)takeKey(); }});
            fields_.push_back({[name] { return "value of " + *name; }, value, false, [value, known] { return str(value->text()) != *known; }, takeValue});
            grid->addWidget(removeButton([this, id = note_.id, name] {
                                store().removeProperty(id, *name);
                                if (core::Store::isLook(*name))
                                    host_.notesChanged();
                                later([this] { rebuildDetails(); });
                            }),
                            row, 2);
            ++row;
        }
        if (note_.isProtected)
            return column(4, {heading("Properties"), table});
        auto* const newKey = field(7, {}, "Key");
        auto* const newValue = valueField({}, "Value");
        const auto take = [this, id = note_.id, newKey, newValue] {
            const std::string key = str(newKey->text());
            if (core::utils::trim(key).empty())
                return false;
            store().setProperty(id, key, str(newValue->text()));
            if (core::Store::isLook(key))
                host_.notesChanged();
            newKey->clear();
            newValue->clear();
            return true;
        };
        // Without Enter it counts when both are there.
        const auto isWhole = [newKey, newValue] { return !core::utils::trim(str(newKey->text())).empty() && !newValue->text().isEmpty(); };
        fields_.push_back({[] { return "new value"; }, newValue, true, [] { return false; }, [] {}});
        fields_.push_back({[] { return "new key"; }, newKey, true, isWhole, [isWhole, take] {
                               if (isWhole())
                                   (void)take();
                           }});
        connect(newKey, &QLineEdit::returnPressed, newValue, [newValue] { newValue->setFocus(); });
        connect(newValue, &QLineEdit::returnPressed, this, [this, take, newKey] {
            newKey->setFocus(); // for the next one, or because it is missing
            if (take())
                later([this] { rebuildDetails(); });
        });
        grid->addWidget(newKey, row, 0);
        grid->addWidget(newValue, row, 1);
        return column(4, {heading("Properties"), table});
    }

    void NotePage::editSource(const core::Citation& citation)
    {
        if (!dialogs::editCitation(host_, citation))
            return;
        rebuildDetails();
        host_.notesChanged();
    }

    QWidget* NotePage::sourcesPart()
    {
        auto* const box = column(2, {});
        if (note_.isProtected)
            add(box, headLine("Sources", {}));
        else
            add(box, headLine("Sources", {narrowButton("Add a source…", "Say from which book, page of the web or the like this note has something", [this] {
                                  later([this] {
                                      core::Citation citation;
                                      citation.noteId = note_.id;
                                      editSource(citation);
                                  });
                              })}));
        for (const auto& citation : core::Sources(store()).of(note_.id))
        {
            auto* const name = link(citation.source.title, citation.text() + (citation.source.url.empty() ? "" : "\n" + citation.source.url),
                                    [this, id = citation.source.id] { later([this, id] { host_.command(Host::Command::Sources, id); }); });
            name->setMaximumWidth(170);
            QWidget *change = nullptr, *remove = nullptr;
            if (!note_.isProtected)
            {
                change = narrowButton("Edit", "Another page, chapter or remark", [this, citation] { later([this, citation] { editSource(citation); }); });
                remove = removeButton(
                    [this, id = citation.id] {
                        core::Sources(store()).removeCitation(id);
                        showChangedDetails();
                    },
                    "The note does not refer to it any more; the source stays");
            }
            add(box, row(2, {name, spring(), change, remove}));
            if (const std::string place = citation.place(); !place.empty() || !citation.remark.empty())
            {
                auto* const detail = wrappedLabel(place + (place.empty() || citation.remark.empty() ? "" : "; ") + citation.remark, "dim small");
                detail->setContentsMargins(4, 0, 0, 3);
                add(box, detail);
            }
        }
        return box;
    }

    QWidget* NotePage::attachmentsPart()
    {
        auto* const box = column(2, {});
        if (note_.isProtected)
            add(box, headLine("Attachments", {}));
        else
            add(box, headLine("Attachments", {narrowButton("Attach…", "Copy files into the vault as attachments of this note", [this] { chooseAttachments(); })}));
        const auto attachments = store().attachments(note_.id);
        for (const auto& attachment : attachments)
        {
            const std::string file = host_.vault().attachmentFile(attachment).string();
            auto* const name = link(attachment.fileName, file + "\n" + core::utils::formatSize(attachment.size), [this, file] { host_.openExternally(file); });
            name->setMaximumWidth(150);
            QWidget *insert = nullptr, *remove = nullptr;
            if (!note_.isProtected)
            {
                insert = narrowButton("Insert", "Write this attachment into the text", [this, file = attachment.fileName] {
                    modify([&file](const std::string& text, int start, int end) { return core::edit::insertText(text, start, end, "![[" + file + "]]"); });
                });
                remove = removeButton(
                    [this, attachment] {
                        if (!dialogs::confirm(host_, "Remove '" + attachment.fileName + "'?", "The file in the vault is deleted.", "Remove"))
                            return;
                        try
                        {
                            host_.vault().removeAttachment(attachment.id);
                        }
                        catch (const std::exception& error)
                        {
                            dialogs::showError(host_, "That did not work.", error.what());
                        }
                        later([this] { refresh(); });
                    },
                    "Remove the attachment and its file");
            }
            add(box, row(2, {name, spring(), insert, remove}));
        }
        if (attachments.empty())
            add(box, cutLabel(note_.isProtected ? "None" : "Drop files here or on the text.", "dim small"));
        return box;
    }

    QWidget* NotePage::tasksPart()
    {
        core::Tasks tasks(store());
        auto* const top = new QFrame;
        auto* const line = new FlowLayout(top, 2, 0); // the buttons go to the next line in a narrow panel
        auto* const name = padded(heading("Tasks"), QMargins(0, 0, 0, px(2))); // so all of them write on the same line
        auto* const task = narrowButton("+ Task", "New task for this note", [this] { host_.command(Host::Command::NewTask, note_.id); });
        auto* const reminder = narrowButton("+ Reminder", "Bring this note back to mind after some days (Ctrl+Shift+Y)", [this] { host_.command(Host::Command::NewReminder, note_.id); });
        for (QWidget* const each : std::initializer_list<QWidget*>{name, task, reminder})
        {
            line->addWidget(each);
            line->setAlignment(each, Qt::AlignBottom);
        }
        auto* const box = column(1, {top});
        const std::string day = core::today();
        for (const auto& each : tasks.ofNote(note_.id, false))
            add(box, taskRow(host_, each, day, false));
        for (const auto& each : tasks.remindersOf(note_.id))
            add(box, reminderRow(host_, each, false));
        return box;
    }

    QWidget* NotePage::notesPart(const std::string& name, const std::vector<core::NoteInfo>& notes, const std::string& none)
    {
        auto* const box = column(1, {heading(name)});
        for (const auto& note : notes)
            addLeft(box, link(note.title, store().pathText(note.id), [this, id = note.id] { host_.openNote(id, false); }));
        if (notes.empty())
            add(box, cutLabel(none, "dim small"));
        return box;
    }

    QWidget* NotePage::backlinksPart() { return notesPart("Linked from", store().backlinks(note_.id), "No other note links here."); }

    QWidget* NotePage::linkedNotesPart() { return notesPart("Linked to", store().linkedNotes(note_.id), "No links to other notes."); }

    QPushButton* NotePage::opener(const std::string& name, const std::string& setting, const std::string& tooltip)
    {
        const bool isOpen = !store().setting(setting).empty();
        auto* const made = link((isOpen ? "▾ " : "▸ ") + name, tooltip, [this, setting, isOpen] {
            store().setSetting(setting, isOpen ? "" : "open");
            later([this] { refreshConnections(); }); // the button is a part of it
        });
        setClass(made, "side-toggle");
        made->unsetCursor();
        return made;
    }

    QWidget* NotePage::mentionsPart()
    {
        auto* const box = column(1, {});
        addLeft(box, opener("Unlinked mentions", MENTIONS_OPEN, "Places where a text has the name of a note but no link to it"));
        if (store().setting(MENTIONS_OPEN).empty())
            return box;
        const core::Mentions found = unlinkedMentions(store(), note_.id);
        const auto list = [&](const std::string& title, const std::vector<core::Mention>& mentions, bool isHere, bool more) {
            if (mentions.empty())
                return;
            add(box, cutLabel(title, "dim small"));
            for (const auto& mention : mentions)
            {
                auto* const name = link(mention.note.title, store().pathText(mention.note.id), [this, id = mention.note.id] { host_.openNote(id, false); });
                name->setMaximumWidth(px(150));
                QWidget* end = nullptr;
                if (mention.canLink)
                    end = narrowButton("Link", isHere ? "Make a link of these words" : "Make a link to this note of these words, in the other one", [this, isHere, id = mention.note.id] {
                        later([this, isHere, id] { host_.linkMention(isHere ? note_.id : id, isHere ? id : note_.id); });
                    });
                else if (!isHere)
                {
                    end = lockIcon();
                    end->setAttribute(Qt::WA_TransparentForMouseEvents, false);
                    setTip(end, "This note is protected.");
                }
                add(box, row(2, {name, spring(), end}));
                QString words;
                for (const Run& part : snippetRuns(mention.before + "\x01" + mention.phrase + "\x02" + mention.after))
                    words += part.look == Run::Look::SoftBold ? "<b>" + qs(part.text).toHtmlEscaped() + "</b>" : qs(part.text).toHtmlEscaped();
                auto* const snippet = wrappedLabel("", "snippet small");
                snippet->setTextFormat(Qt::RichText);
                snippet->setText(words);
                add(box, snippet);
            }
            if (more)
                add(box, cutLabel("There may be more.", "dim small"));
        };
        list("In this note", found.here, true, found.moreHere);
        list("In other notes", found.elsewhere, false, found.moreElsewhere);
        std::string rest;
        if (found.here.empty() && found.elsewhere.empty())
            rest = "None in this tree.";
        for (const auto& name : found.tooCommon)
            rest += (rest.empty() ? "" : " ") + ("'" + name + "' is in too many notes to be looked for.");
        if (note_.isEncrypted)
            rest += (rest.empty() ? std::string() : " ") + "The text of this note is encrypted and was not looked at.";
        if (!rest.empty())
            add(box, wrappedLabel(rest, "dim small"));
        return box;
    }

    QWidget* NotePage::similarPart()
    {
        auto* const box = column(1, {});
        addLeft(box, opener("Similar notes", SIMILAR_OPEN, "Notes with the same seldom words or tags, without those that a link connects with this one"));
        if (store().setting(SIMILAR_OPEN).empty())
            return box;
        const auto notes = similarNotes(store(), note_.id);
        for (const auto& similar : notes)
        {
            std::string both;
            if (!similar.words.empty())
                both += "\nBoth have: " + core::utils::join(similar.words, ", ");
            if (!similar.tags.empty())
                both += "\nTags of both: " + core::utils::join(similar.tags, ", ");
            addLeft(box, link(similar.note.title, store().pathText(similar.note.id) + both, [this, id = similar.note.id] { host_.openNote(id, false); }));
        }
        if (notes.empty())
            add(box, cutLabel("None in this tree.", "dim small"));
        return box;
    }

    void NotePage::refreshConnections()
    {
        const auto renew = [this](QWidget*& part, QWidget* now) {
            delete details_->replaceWidget(part, now);
            now->show();
            part->hide();
            part->deleteLater();
            part = now;
        };
        renew(linkedNotesPart_, linkedNotesPart());
        renew(mentionsPart_, mentionsPart());
        renew(similarPart_, similarPart());
    }

    QWidget* NotePage::infoPart()
    {
        auto* const history = narrowButton("History", "Earlier states of this note (Ctrl+Shift+H)", [this] { host_.command(Host::Command::History, note_.id); });
        auto* const copy = narrowButton("Copy link", "Copy a link to this note, to paste it into another note", [this] {
            copyToClipboard(store().linkTo(note_.id));
            host_.showStatus("The link " + store().linkTo(note_.id) + " is in the clipboard.");
        });
        auto* const id = cutLabel(note_.uuid, "dim small");
        setTip(id, "The identifier of this note; it never changes");
        return column(1, {headLine("Note", {history, copy}), cutLabel("Created " + formatTime(note_.createdAt), "dim small"),
                          cutLabel("Changed " + core::utils::formatTime(note_.updatedAt), "dim small"), id});
    }
}
