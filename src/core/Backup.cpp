#include "core/Backup.hpp"

#include <algorithm>

#include "core/Util.hpp"

namespace treemd
{
    namespace
    {
        constexpr const char* LAST = "backup.automatic.last";

        /// "tree-md-auto-1a2b3c4d-": several vaults may use one folder, so each has a mark of its own.
        std::string prefix(Vault& vault)
        {
            std::string id = vault.store().setting("vault.id");
            if (id.empty())
            {
                id = newUuid();
                vault.store().setSetting("vault.id", id);
            }
            return "tree-md-auto-" + id.substr(0, 8) + "-";
        }
    }

    std::filesystem::path backupFolder(const Vault& vault, const BackupRules& rules) { return rules.folder.empty() ? vault.directory() / "backups" : rules.folder; }

    std::vector<std::filesystem::path> automaticBackups(Vault& vault, const BackupRules& rules)
    {
        const std::string begin = prefix(vault);
        std::vector<std::filesystem::path> files;
        std::error_code error;
        for (std::filesystem::directory_iterator at(backupFolder(vault, rules), error), end; !error && at != end; at.increment(error))
            if (startsWith(at->path().filename().string(), begin) && at->path().extension() == ".sqlite3" && at->symlink_status(error).type() == std::filesystem::file_type::regular)
                files.push_back(at->path());
        // The names have the time in them, to the second.
        std::ranges::sort(files, std::ranges::greater());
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
        const auto file = store.backUpInto(folder, prefix(vault) + time + (second < 10 ? "0" : "") + std::to_string(second));
        store.setSetting(LAST, std::to_string(now));

        const auto files = automaticBackups(vault, rules);
        std::error_code error;
        for (std::size_t i = static_cast<std::size_t>(std::max(1, rules.keep)); i < files.size(); ++i)
            std::filesystem::remove(files[i], error);
        return file;
    }
}
