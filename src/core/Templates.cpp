#include "core/Templates.hpp"

#include <algorithm>
#include <ctime>
#include <functional>
#include <map>
#include <set>

#include "core/Markdown.hpp"
#include "core/Platform.hpp"
#include "core/Tasks.hpp"
#include "core/Sources.hpp"
#include "core/Util.hpp"

namespace treemd
{
    Moment Moment::now()
    {
        static constexpr const char* days[] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
        const std::time_t seconds = static_cast<std::time_t>(nowMillis() / 1000);
        const std::tm local = platform::localTime(seconds);
        const std::string both = formatTime(nowMillis());
        return {both.substr(0, 10), both.substr(11), days[local.tm_wday]};
    }

    Moment Moment::ofDay(const std::string& date)
    {
        static constexpr const char* days[] = {"Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday", "Sunday"};
        const int since = daysBetween("2024-01-01", date); // that was a Monday
        return {date, now().time, days[(since % 7 + 7) % 7]};
    }

    FilledText fill(const std::string& text, const std::string& title, const Moment& moment)
    {
        FilledText result;
        for (std::size_t at = 0; at < text.size();)
        {
            const auto end = text.compare(at, 2, "{{") == 0 ? text.find("}}", at) : std::string::npos;
            if (end == std::string::npos)
            {
                result.text += text[at++];
                continue;
            }
            const std::string name = foldCase(trim(text.substr(at + 2, end - at - 2)));
            if (name == "date")
                result.text += moment.date;
            else if (name == "time")
                result.text += moment.time;
            else if (name == "weekday")
                result.text += moment.weekday;
            else if (name == "title")
                result.text += title;
            else if (name == "cursor")
            {
                if (!result.caret)
                    result.caret = result.text.size();
            }
            else
                result.text += text.substr(at, end + 2 - at);
            at = end + 2;
        }
        return result;
    }

    namespace
    {
        /// Makes a note and lets @p finish write all that belongs to it: the whole of it, or nothing.
        CreatedNote made(Vault& vault, Id treeId, std::optional<Id> parentId, const std::string& title, int position, const std::function<void(CreatedNote&)>& finish)
        {
            Store& store = vault.store();
            CreatedNote created;
            std::string uuid;
            try
            {
                Transaction transaction(store.database());
                const NoteInfo note = store.createNote(treeId, parentId, title, position);
                created.id = note.id;
                created.uuid = uuid = note.uuid;
                finish(created);
                transaction.commit();
                return created;
            }
            catch (...)
            {
                // The database has nothing of the note any more, so nobody would find the files.
                if (!uuid.empty())
                    vault.discardFiles(uuid);
                throw;
            }
        }

        void copySources(Store& store, Id from, Id to)
        {
            Sources sources(store);
            for (auto citation : sources.of(from))
            {
                citation.id = 0;
                citation.noteId = to;
                (void)sources.cite(citation);
            }
        }
        void copyFile(Vault& vault, const Attachment& attachment, Id to)
        {
            std::error_code error;
            if (const auto file = vault.attachmentFile(attachment); std::filesystem::is_regular_file(file, error))
                vault.attach(to, file);
        }

        /// The addresses of all pictures and links, and what is embedded.
        void collectAddresses(const std::vector<md::Span>& spans, std::set<std::string>& addresses)
        {
            constexpr std::string_view SCHEME = "attachment:";
            for (const auto& span : spans)
            {
                if (span.kind == md::SpanKind::Image || span.kind == md::SpanKind::Link || span.kind == md::SpanKind::WikiLink)
                    addresses.insert(startsWith(span.target, SCHEME) ? span.target.substr(SCHEME.size()) : span.target);
                collectAddresses(span.children, addresses);
            }
        }
        void collectAddresses(const md::Block& block, std::set<std::string>& addresses)
        {
            collectAddresses(block.spans, addresses);
            for (const auto& child : block.children)
                collectAddresses(child, addresses);
        }
    }

    CreatedNote createFromTemplate(Vault& vault, Id templateId, Id treeId, std::optional<Id> parentId, const std::string& title, int position, const Moment& moment, const std::string& called)
    {
        Store& store = vault.store();
        const auto model = store.note(templateId);
        if (!model || model->deleted)
            throw ModelError("The template does not exist.");
        if (model->isEncrypted)
            throw ModelError("The template is encrypted. A note made of it would have its text readable.");
        return made(vault, treeId, parentId, title, position, [&](CreatedNote& created) {
            auto filled = fill(model->content, called.empty() ? store.info(created.id)->title : called, moment);
            store.setContent(created.id, filled.text);
            created.caret = filled.caret;
            for (const auto& tag : store.tags(templateId))
                if (foldCase(tag) != TEMPLATE_TAG)
                    store.addTag(created.id, tag);
            for (const auto& property : store.properties(templateId))
                store.setProperty(created.id, property.key, fill(property.value, called.empty() ? title : called, moment).text);
            copySources(store, templateId, created.id);
            for (const auto& attachment : store.attachments(templateId))
                copyFile(vault, attachment, created.id);
        });
    }

    CreatedNote duplicateNote(Vault& vault, Id noteId, const std::string& title, bool withDetails)
    {
        Store& store = vault.store();
        const auto original = store.note(noteId);
        if (!original || original->deleted)
            throw ModelError("The note does not exist.");
        if (original->isEncrypted && (!store.isUnlocked() || original->isLeftBehind))
            throw ModelError("The text of '" + original->title + "' is encrypted. Unlock it first.");
        const auto siblings = store.children(original->treeId, original->parentId);
        const auto place = std::ranges::find(siblings, noteId, &NoteInfo::id) - siblings.begin();
        return made(vault, original->treeId, original->parentId, title, static_cast<int>(place) + 1, [&](CreatedNote& created) {
            if (original->isEncrypted)
                store.encryptNew(created.id);
            store.setContent(created.id, original->content);
            if (withDetails)
            {
                for (const auto& tag : store.tags(noteId))
                    store.addTag(created.id, tag);
                for (const auto& property : store.properties(noteId))
                    store.setProperty(created.id, property.key, property.value);
                copySources(store, noteId, created.id);
            }
            std::set<std::string> addresses;
            collectAddresses(md::parse(original->content), addresses);
            std::map<Id, Attachment> used;
            for (const auto& address : addresses)
                for (const std::string& name : {address, percentDecoded(address)}) // as the window finds them
                    if (const auto attachment = store.attachmentByName(noteId, name))
                    {
                        used.emplace(attachment->id, *attachment);
                        break;
                    }
            for (const auto& [id, attachment] : used)
                copyFile(vault, attachment, created.id);
        });
    }

    std::string titleOfCopy(Store& store, const NoteInfo& note)
    {
        for (int number = 1;; ++number)
            if (const std::string title = note.title + (number == 1 ? " (copy)" : " (copy " + std::to_string(number) + ")"); store.notesNamed(note.treeId, title).empty())
                return title;
    }

    std::optional<NoteInfo> dailyNotesParent(Store& store)
    {
        const std::string known = store.setting("daily.parent");
        auto parent = known.empty() ? std::nullopt : store.infoByUuid(known);
        return parent && !parent->deleted ? parent : std::nullopt;
    }

    std::map<std::string, Id> dailyNotes(Store& store, const std::string& from, const std::string& to)
    {
        std::map<std::string, Id> days;
        const auto parent = dailyNotesParent(store);
        if (!parent)
            return days;
        const auto add = [&](const std::string& day, Id note) {
            if (isDate(day) && from <= day && day <= to)
                days.try_emplace(day, note);
        };
        const auto mayHave = [&](const std::string& beginning) { return from.substr(0, beginning.size()) <= beginning && beginning <= to.substr(0, beginning.size()); };
        const auto top = store.children(parent->treeId, parent->id);
        for (const auto& year : top)
            if (isDate(year.title + "-01-01") && mayHave(year.title))
                for (const auto& month : store.children(year.treeId, year.id))
                    if (const std::string both = year.title + "-" + month.title; isDate(both + "-01") && mayHave(both))
                        for (const auto& day : store.children(month.treeId, month.id))
                            add(isDate(day.title) ? day.title : both + "-" + day.title, day.id);
        for (const auto& day : top) // the others go before them
            add(day.title, day.id);
        return days;
    }

    namespace
    {
        /// Where the note of a year, a month or a day is among those of its kind, or is to be: behind the last one that is later.
        struct Slot
        {
            std::optional<Id> note;
            int position = 0;
        };
        Slot slotOf(Store& store, const NoteInfo& parent, const std::string& number)
        {
            Slot slot;
            int at = 0;
            for (const auto& child : store.children(parent.treeId, parent.id))
            {
                ++at;
                if (child.title == number)
                    slot.note = child.id;
                else if (child.title.size() == number.size() && child.title.find_first_not_of("0123456789") == std::string::npos && child.title > number)
                    slot.position = at;
            }
            return slot;
        }

        /// The note of the month of a day. It and that of the year are made if they are not there.
        NoteInfo monthOf(Store& store, const NoteInfo& dailyNotes, const std::string& date)
        {
            NoteInfo above = dailyNotes;
            for (const std::string& number : {date.substr(0, 4), date.substr(5, 2)})
            {
                const Slot slot = slotOf(store, above, number);
                above = slot.note ? *store.info(*slot.note) : store.createNote(above.treeId, above.id, number, slot.position);
            }
            return above;
        }
    }

    CreatedNote dailyNote(Vault& vault, Id treeId, const Moment& moment)
    {
        Store& store = vault.store();
        if (const auto known = dailyNotes(store, moment.date, moment.date); !known.empty())
            return {known.begin()->second, std::nullopt, true};
        std::optional<CreatedNote> created;
        try
        {
            Transaction transaction(store.database());
            auto parent = dailyNotesParent(store);
            if (!parent)
            {
                parent = store.createNote(treeId, std::nullopt, "Daily notes");
                store.setSetting("daily.parent", parent->uuid);
            }
            const NoteInfo month = monthOf(store, *parent, moment.date);
            for (const Id above : {parent->id, *month.parentId, month.id})
                store.setExpanded(above, true);
            const std::string day = moment.date.substr(8);
            const int position = slotOf(store, month, day).position;
            for (const auto& model : store.notesWithTag(TEMPLATE_TAG))
                if (!created && foldCase(model.title) == foldCase(DAILY_TEMPLATE))
                    created = createFromTemplate(vault, model.id, month.treeId, month.id, day, position, moment, moment.date);
            if (!created)
            {
                const NoteInfo note = store.createNote(month.treeId, month.id, day, position);
                created = CreatedNote{note.id, std::nullopt, false, note.uuid};
            }
            store.addAlias(created->id, moment.date);
            transaction.commit();
            return *created;
        }
        catch (...)
        {
            // The template was done, but not all around it: as in createFromTemplate().
            if (created)
                vault.discardFiles(created->uuid);
            throw;
        }
    }

    int sortDailyNotes(Store& store)
    {
        const auto parent = dailyNotesParent(store);
        if (!parent || parent->isProtected)
            return 0;
        Transaction transaction(store.database());
        const auto days = dailyNotes(store, "0000-01-01", "9999-12-31");
        std::map<std::string, std::optional<NoteInfo>> months; // without a note if nothing can be put below it
        int moved = 0;
        for (const auto& note : store.children(parent->treeId, parent->id))
        {
            if (!isDate(note.title) || note.isProtected || days.at(note.title) != note.id)
                continue;
            const auto [known, isNew] = months.try_emplace(note.title.substr(0, 7));
            if (isNew)
            {
                const Slot year = slotOf(store, *parent, note.title.substr(0, 4));
                if (!year.note || !store.info(*year.note)->isProtected)
                    known->second = monthOf(store, *parent, note.title);
            }
            if (!known->second || known->second->isProtected)
                continue;
            const NoteInfo& month = *known->second;
            const std::string day = note.title.substr(8);
            store.moveNote(note.id, month.treeId, month.id, slotOf(store, month, day).position);
            // Links are not written anew: they mean the note by its other name. Between the two steps it is not called so.
            const bool wasWanted = store.wantedNamed(note.treeId, note.title).has_value();
            store.setTitle(note.id, day, false);
            store.addAlias(note.id, note.title);
            if (const auto wanted = store.wantedNamed(note.treeId, note.title); wanted && !wasWanted)
                store.removeWanted(wanted->id);
            // The user has not changed it.
            store.database().run("UPDATE note SET updated_at = ? WHERE id = ?", note.updatedAt, note.id);
            ++moved;
        }
        transaction.commit();
        return moved;
    }
}
