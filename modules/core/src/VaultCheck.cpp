#include "treemd/core/VaultCheck.hpp"

#include <algorithm>
#include <map>
#include <set>

namespace treemd::core
{
    namespace fs = std::filesystem;

    VaultReport checkVault(Vault& vault)
    {
        constexpr int MOST = 100; ///< findings of SQLite; a damaged file has them without end
        Store& store = vault.store();
        Database& database = store.database();
        VaultReport report;
        try
        {
            auto rows = database.query("PRAGMA integrity_check(" + std::to_string(MOST) + ")");
            while (rows.step())
                if (rows.text(0) != "ok")
                    report.database.push_back(rows.text(0));
        }
        catch (const SqlError& error)
        {
            report.database.push_back(error.what());
        }
        try
        {
            auto rows = database.query("PRAGMA foreign_key_check");
            while (rows.step() && report.database.size() < MOST)
                report.database.push_back("A row of the table '" + rows.text(0) + "' belongs to a row of '" + rows.text(2) + "' that is not there.");
        }
        catch (const SqlError& error)
        {
            report.database.push_back(error.what());
        }
        report.searchDamaged = !store.isSearchSound();

        std::set<fs::path> known;
        try
        {
            if (auto count = database.query("SELECT count(*) FROM note"); count.step())
                report.notes = count.number(0);
            std::map<Id, NoteInfo> notes;
            for (const auto& attachment : store.allAttachments())
            {
                auto note = notes.find(attachment.noteId);
                if (note == notes.end())
                    note = notes.emplace(attachment.noteId, store.info(attachment.noteId).value_or(NoteInfo{})).first;
                const fs::path file = vault.attachmentFile(attachment);
                known.insert(file.lexically_normal());
                ++report.attachments;
                std::error_code error;
                const bool there = fs::is_regular_file(file, error);
                const auto size = there ? static_cast<std::int64_t>(fs::file_size(file, error)) : 0;
                if (!there)
                    report.files.push_back({note->second, attachment, true, 0});
                else if (size != attachment.size)
                    report.files.push_back({note->second, attachment, false, size});
                report.bytes += size;
            }
        }
        catch (const SqlError& error)
        {
            report.database.push_back(error.what());
        }

        std::error_code error;
        for (fs::recursive_directory_iterator at(vault.attachmentsDirectory(), fs::directory_options::skip_permission_denied, error), end; !error && at != end; at.increment(error))
            if (std::error_code ignored; !at->is_directory(ignored) && !known.contains(at->path().lexically_normal()))
                report.strangers.push_back(at->path());
        std::ranges::sort(report.strangers);
        return report;
    }
}
