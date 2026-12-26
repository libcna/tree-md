#include "core/Templates.hpp"

#include <ctime>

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

    CreatedNote createFromTemplate(Vault& vault, Id templateId, Id treeId, std::optional<Id> parentId, const std::string& title, int position, const Moment& moment)
    {
        Store& store = vault.store();
        const auto model = store.note(templateId);
        if (!model || model->deleted)
            throw ModelError("The template does not exist.");
        if (model->isEncrypted)
            throw ModelError("The template is encrypted. A note made of it would have its text readable.");
        CreatedNote created;
        std::string uuid;
        try
        {
            Transaction transaction(store.database());
            const NoteInfo note = store.createNote(treeId, parentId, title, position);
            created.id = note.id;
            created.uuid = uuid = note.uuid;
            auto filled = fill(model->content, store.info(created.id)->title, moment);
            store.setContent(created.id, filled.text);
            created.caret = filled.caret;
            for (const auto& tag : store.tags(templateId))
                if (foldCase(tag) != TEMPLATE_TAG)
                    store.addTag(created.id, tag);
            for (const auto& property : store.properties(templateId))
                store.setProperty(created.id, property.key, fill(property.value, title, moment).text);
            Sources sources(store);
            for (auto citation : sources.of(templateId))
            {
                citation.id = 0;
                citation.noteId = created.id;
                (void)sources.cite(citation);
            }
            for (const auto& attachment : store.attachments(templateId))
            {
                std::error_code error;
                if (const auto file = vault.attachmentFile(attachment); std::filesystem::is_regular_file(file, error))
                    vault.attach(created.id, file);
            }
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

    std::optional<NoteInfo> dailyNotesParent(Store& store)
    {
        const std::string known = store.setting("daily.parent");
        auto parent = known.empty() ? std::nullopt : store.infoByUuid(known);
        return parent && !parent->deleted ? parent : std::nullopt;
    }

    CreatedNote dailyNote(Vault& vault, Id treeId, const Moment& moment)
    {
        Store& store = vault.store();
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
            int position = 0, at = 0; // behind the last of the later days
            for (const auto& child : store.children(parent->treeId, parent->id))
            {
                if (child.title == moment.date)
                    return {child.id, std::nullopt, true};
                ++at;
                if (isDate(child.title) && child.title > moment.date)
                    position = at;
            }
            store.setExpanded(parent->id, true);
            for (const auto& model : store.notesWithTag(TEMPLATE_TAG))
                if (!created && foldCase(model.title) == foldCase(DAILY_TEMPLATE))
                    created = createFromTemplate(vault, model.id, parent->treeId, parent->id, moment.date, position, moment);
            if (!created)
            {
                const NoteInfo note = store.createNote(parent->treeId, parent->id, moment.date, position);
                created = CreatedNote{note.id, std::nullopt, false, note.uuid};
            }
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
}
