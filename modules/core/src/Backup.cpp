#include "treemd/core/Backup.hpp"

#include <algorithm>

#include "treemd/core/Platform.hpp"
#include "treemd/core/utils/Utils.hpp"

namespace treemd::core
{
    using namespace treemd::core::utils;

    namespace
    {
        constexpr const char* LAST = "backup.automatic.last";

        constexpr std::string_view NAME = "tree-md-auto-";
        constexpr std::size_t MARK = 8; ///< letters of an identifier in a name

        /// The identifiers of this vault, the present one first. "tree-md-auto-1a2b3c4d-": several vaults may use one folder,
        /// so each has a mark of its own. A copy of a vault has the settings of the original, but it is another vault, and
        /// must not remove the backups of the original: so an identifier holds for one place only.
        std::vector<std::string> identifiers(Vault& vault)
        {
            Store& store = vault.store();
            std::error_code error;
            const auto directory = std::filesystem::weakly_canonical(vault.directory(), error);
            const std::string place = (error ? vault.directory() : directory).string() + "|" + platform::computerName();
            std::vector<std::string> ids;
            for (const auto& former : split(store.setting("vault.id.former"), ','))
                if (former.size() >= MARK)
                    ids.push_back(former);
            std::string id = store.setting("vault.id");
            if (id.size() < MARK || store.setting("vault.place") != place)
            {
                Transaction transaction(store.database());
                if (id.size() >= MARK)
                {
                    ids.insert(ids.begin(), id);
                    ids.resize(std::min<std::size_t>(ids.size(), 10));
                    store.setSetting("vault.id.former", join(ids, ","));
                }
                id = newUuid();
                store.setSetting("vault.id", id);
                store.setSetting("vault.place", place);
                transaction.commit();
            }
            ids.insert(ids.begin(), id);
            return ids;
        }

        std::string startOfName(const std::string& id) { return std::string(NAME) + id.substr(0, MARK) + "-"; }
        /// The time in the name of a backup, to the second.
        std::string timeIn(const std::filesystem::path& file) { return file.stem().string().substr(NAME.size() + MARK + 1); }
    }

    std::filesystem::path backupFolder(const Vault& vault, const BackupRules& rules) { return rules.folder.empty() ? vault.directory() / "backups" : rules.folder; }

    std::vector<std::filesystem::path> automaticBackups(Vault& vault, const BackupRules& rules)
    {
        auto ids = identifiers(vault);
        if (!rules.folder.empty())
            ids.resize(1); // what has a former mark may belong to the vault that this one is a copy of
        std::vector<std::filesystem::path> files;
        std::error_code error;
        for (std::filesystem::directory_iterator at(backupFolder(vault, rules), error), end; !error && at != end; at.increment(error))
        {
            const std::string name = at->path().filename().string();
            std::error_code unknown;
            if (std::ranges::any_of(ids, [&](const std::string& id) { return startsWith(name, startOfName(id)); }) && at->path().extension() == ".sqlite3" && at->symlink_status(unknown).type() == std::filesystem::file_type::regular)
                files.push_back(at->path());
        }
        std::ranges::sort(files, [](const auto& a, const auto& b) { return timeIn(a) > timeIn(b); });
        return files;
    }

    std::optional<std::filesystem::path> automaticBackup(Vault& vault, const BackupRules& rules, std::int64_t now)
    {
        if (rules.days <= 0)
            return std::nullopt;
        Store& store = vault.store();
        std::int64_t last = 0;
        try
        {
            last = std::stoll(store.setting(LAST, "0"));
        }
        catch (const std::exception&)
        {
            // Not a number: as if there was none.
        }
        // A little less than whole days: who starts the program every morning does not start it at the same minute. A time
        // in the future comes from a clock that was wrong.
        const std::int64_t wait = rules.days * 24LL * 60 * 60 * 1000 - 2LL * 60 * 60 * 1000;
        if (last <= now && now - last < wait)
            return std::nullopt;

        const auto folder = backupFolder(vault, rules);
        std::filesystem::create_directories(folder);
        std::string time = formatTime(now); // "2026-12-23 18:05"
        std::erase(time, ':');
        std::ranges::replace(time, ' ', '-');
        const int second = static_cast<int>(now / 1000 % 60);
        time += (second < 10 ? "0" : "") + std::to_string(second);
        const auto file = store.backUpInto(folder, startOfName(identifiers(vault).front()) + time);
        store.setSetting(LAST, std::to_string(now));

        // The new one is never removed. Those with a time that is still to come are from a clock that was wrong, or this one is:
        // they go first, or no new one could stay beside them.
        auto files = automaticBackups(vault, rules);
        std::ranges::stable_partition(files, [&](const auto& each) { return timeIn(each) <= time; });
        std::ranges::stable_partition(files, [&](const auto& each) { return each.filename() == file.filename(); });
        std::error_code error;
        for (std::size_t i = static_cast<std::size_t>(std::max(1, rules.keep)); i < files.size(); ++i)
            std::filesystem::remove(files[i], error);
        return file;
    }
}
