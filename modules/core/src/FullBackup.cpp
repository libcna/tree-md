#include "treemd/core/FullBackup.hpp"

#include <algorithm>
#include <fstream>
#include <set>

#include "treemd/core/Platform.hpp"
#include "treemd/core/utils/Utils.hpp"
#include "treemd/core/Zip.hpp"

namespace treemd::core
{
    namespace fs = std::filesystem;
    using namespace treemd::core::utils;

    namespace
    {
        constexpr const char* INBOX = "inbox";
        struct Cancelled
        {
        };

        /// Tells how far the work is, and ends it when that is wanted.
        zip::Progress counting(const WorkProgress& progress, const std::atomic<bool>& cancelled, std::uint64_t& done, std::uint64_t all)
        {
            return [&progress, &cancelled, &done, all](std::uint64_t bytes) {
                if (cancelled)
                    throw Cancelled();
                done += bytes;
                if (progress)
                    progress(done, all);
            };
        }

        /// Whether this is the name of a file in the folder that it is put into, so that no archive can write to another place.
        bool isPlainName(const std::string& name)
        {
#if defined(_WIN32)
            constexpr std::string_view signs("/\\:\0", 4); // "C:" is a drive, and "a:b" a hidden part of the file a
#else
            constexpr std::string_view signs("/\0", 2);
#endif
            return !name.empty() && name != "." && name != ".." && name.find_first_of(signs) == std::string::npos;
        }

        /// The place of a file of the archive in the vault; empty if it does not belong into one.
        fs::path placeOf(const std::string& name)
        {
            if (name == Vault::DATABASE_FILE)
                return name;
            const auto parts = split(name, '/');
            if (parts.size() == 3 && parts[0] == Vault::ATTACHMENTS_DIRECTORY && isUuid(parts[1]) && isPlainName(parts[2]))
                return fs::path(parts[0]) / parts[1] / parts[2];
            if (parts.size() == 2 && parts[0] == INBOX && isPlainName(parts[1]))
                return fs::path(parts[0]) / parts[1];
            return {};
        }
        /// The entry of a folder, which some programs write; ours does not.
        bool isFolder(const std::string& name) { return name.ends_with('/'); }

        /// The files that a backup consists of. Throws if there is anything else in the archive, or something twice.
        std::vector<zip::Entry> filesOf(const zip::Reader& archive)
        {
            std::vector<zip::Entry> files;
            std::set<std::string> names;
            bool hasDatabase = false;
            for (const auto& entry : archive.entries())
            {
                if (isFolder(entry.name) && entry.size == 0)
                    continue;
                if (placeOf(entry.name).empty())
                    throw std::runtime_error("This is no full backup of Tree MD: '" + entry.name + "' does not belong into one.");
                if (!entry.readable)
                    throw std::runtime_error("This archive was packed by another program and is compressed. Unpack it with that program into a folder of its own, and open the folder.");
                if (!names.insert(entry.name).second)
                    throw std::runtime_error("The archive is damaged: '" + entry.name + "' is there twice.");
                hasDatabase |= entry.name == Vault::DATABASE_FILE;
                files.push_back(entry);
            }
            if (!hasDatabase)
                throw std::runtime_error("This is no full backup of Tree MD: there is no database in it. A copy of the database alone is not opened here; README.md tells how to go back to one.");
            return files;
        }

        void checkSpace(const fs::path& folder, std::uint64_t needed)
        {
            std::error_code error;
            const auto space = fs::space(folder, error);
            if (!error && space.available < needed)
                throw std::runtime_error("The disk with " + folder.string() + " is too full: " + formatSize(static_cast<std::int64_t>(needed)) + " are needed, and " + formatSize(static_cast<std::int64_t>(space.available)) + " are free.");
        }

        fs::path beside(const fs::path& file, const char* end)
        {
            fs::path other = file;
            other += end;
            return other;
        }

        /// Removes a file or a folder that was not finished.
        struct Unfinished
        {
            fs::path path;
            bool finished = false;
            ~Unfinished()
            {
                std::error_code error;
                if (finished)
                    return;
                // Windows does not remove files that are read-only.
                for (fs::recursive_directory_iterator at(path, error), end; !error && at != end; at.increment(error))
                {
                    std::error_code ignored;
                    fs::permissions(at->path(), fs::perms::owner_write, fs::perm_options::add | fs::perm_options::nofollow, ignored);
                }
                fs::remove_all(path, error);
            }
        };
    }

    FullBackup::Workshop::Workshop(const fs::path& parent) : path(parent / ("tree-md-backup-" + newUuid() + ".part"))
    {
        if (!fs::create_directory(path)) // it was there: not ours, so nothing in it is touched
            throw std::runtime_error(path.string() + " is there already.");
        std::error_code ignored;
        fs::permissions(path, fs::perms::owner_all, ignored); // all notes will lie in it
    }
    FullBackup::Workshop::~Workshop()
    {
        std::error_code ignored;
        fs::remove_all(path, ignored);
    }

    void FullBackup::tryRenaming() const
    {
        const fs::path from = workshop_.path / "trial", to = workshop_.path / "renamed";
        if (!(std::ofstream(from) << "x").flush())
            throw std::runtime_error("The folder " + file_.parent_path().string() + " cannot be written to.");
        try
        {
            if (!platform::renameToNew(from, to))
                throw std::runtime_error(to.string() + " is there already.");
        }
        catch (const fs::filesystem_error& failure)
        {
            throw std::runtime_error("The backup cannot be saved in " + file_.parent_path().string() + ": the file system there cannot make sure that no other file is replaced (" + failure.code().message() +
                                     "). Choose a folder on another disk, and copy the backup from there.");
        }
        fs::remove(to);
    }

    FullBackup::FullBackup(Vault& vault, fs::path file) : file_(std::move(file)), workshop_(file_.parent_path())
    {
        tryRenaming();
        const fs::path database = workshop_.path / Vault::DATABASE_FILE;
        std::vector<Source> files;
        const auto collect = [&](const fs::path& folder, const std::string& name) {
            std::error_code error;
            if (!fs::exists(folder, error) && !error)
                return;
            for (const auto& each : fs::directory_iterator(folder)) // throws: a backup that cannot see everything is none
                if (each.is_regular_file())
                {
                    files.push_back({name + "/" + each.path().filename().string(), each.path()});
                    bytes_ += each.file_size();
                }
        };
        const auto attachments = vault.attachmentsDirectory();
        std::error_code error;
        if (fs::exists(attachments, error))
            for (const auto& each : fs::directory_iterator(attachments))
                if (const std::string uuid = each.path().filename().string(); each.is_directory() && isUuid(uuid))
                    collect(each.path(), std::string(Vault::ATTACHMENTS_DIRECTORY) + "/" + uuid);
        attachments_ = static_cast<int>(files.size());
        collect(vault.directory() / INBOX, INBOX);
        std::ranges::sort(files, {}, &Source::name);

        // The database has to be there as a whole, and once more in the archive.
        const auto databaseSize = fs::file_size(vault.directory() / Vault::DATABASE_FILE, error);
        checkSpace(file_.parent_path(), bytes_ + (error ? 0 : 2 * databaseSize));
        vault.store().copyTo(database);
        bytes_ += fs::file_size(database);
        sources_.push_back({Vault::DATABASE_FILE, database});
        sources_.insert(sources_.end(), files.begin(), files.end());

        auto rows = vault.store().database().query("SELECT n.uuid, a.file_name FROM attachment a JOIN note n ON n.id = a.note_id");
        std::set<std::string> names;
        for (const auto& each : files)
            names.insert(each.name);
        while (rows.step())
            missing_ += names.contains(std::string(Vault::ATTACHMENTS_DIRECTORY) + "/" + rows.text(0) + "/" + rows.text(1)) ? 0 : 1;
    }

    bool FullBackup::write(const WorkProgress& progress, const std::atomic<bool>& cancelled)
    {
        Unfinished part{workshop_.path / "archive.zip"};
        std::uint64_t done = 0;
        const auto count = counting(progress, cancelled, done, 2 * bytes_); // written and read again
        try
        {
            {
                zip::Writer archive(part.path);
                for (const auto& source : sources_)
                {
                    count(0);
                    archive.add(source.name, source.file, count);
                }
                archive.finish();
            }
            if (!platform::flushToDisk(part.path))
                throw std::runtime_error("The backup could not be written to the disk.");
            zip::Reader archive(part.path);
            if (filesOf(archive).size() != sources_.size())
                throw std::runtime_error("The backup does not have all files in it.");
            for (const auto& entry : archive.entries())
            {
                count(0);
                archive.read(entry, {}, count);
            }
        }
        catch (const Cancelled&)
        {
            return false;
        }
        if (!platform::renameToNew(part.path, file_))
            throw std::runtime_error(file_.string() + " is there already.");
        part.finished = true;
        return true;
    }

    fs::path FullBackup::freeFile(const Vault& vault, const fs::path& folder, std::int64_t now)
    {
        std::string time = formatTime(now); // "2026-12-25 18:05"
        std::erase(time, ':');
        std::ranges::replace(time, ' ', '-');
        const std::string name = "tree-md-full-" + sanitizeFileName(vault.directory().filename().string()) + "-" + time;
        fs::path file = folder / (name + ".zip");
        for (int i = 2; fs::exists(file); ++i)
            file = folder / (name + "-" + std::to_string(i) + ".zip");
        return file;
    }

    std::string whyNoFullBackup(const fs::path& file)
    {
        try
        {
            const zip::Reader archive(file);
            (void)filesOf(archive);
            return {};
        }
        catch (const std::exception& failure)
        {
            return failure.what();
        }
    }

    bool restoreFullBackup(const fs::path& file, const fs::path& wanted, const WorkProgress& progress, const std::atomic<bool>& cancelled)
    {
        if (fs::exists(fs::symlink_status(wanted)) && !(fs::is_directory(wanted) && fs::is_empty(wanted)))
            throw std::runtime_error(wanted.string() + " is there already, and it is not empty.");
        // A link to an empty folder stays, and the vault comes to where it leads.
        const fs::path directory = fs::is_symlink(wanted) ? fs::canonical(wanted) : wanted;
        zip::Reader archive(file);
        const auto files = filesOf(archive);
        std::uint64_t all = 0, done = 0;
        for (const auto& entry : files)
            all += std::min(entry.size, UINT64_MAX - all);
        fs::create_directories(directory.parent_path());
        checkSpace(directory.parent_path(), all);

        Unfinished part{beside(directory, ".restoring"), true}; // not ours to remove before it was made here
        if (fs::exists(fs::symlink_status(part.path)) || !fs::create_directory(part.path))
            throw std::runtime_error(part.path.string() + " is there already. It may be left of an attempt that was cut off; look into it, and remove it.");
        part.finished = false;
        const auto count = counting(progress, cancelled, done, all);
        try
        {
            for (const auto& entry : files)
            {
                count(0);
                const fs::path target = part.path / placeOf(entry.name);
                fs::create_directories(target.parent_path());
                archive.read(entry, target, count);
            }
        }
        catch (const Cancelled&)
        {
            return false;
        }
        switch (Vault::look(part.path).kind)
        {
        case VaultState::Kind::Unreleased: throw std::runtime_error("The backup is of a version of Tree MD that was never released.");
        case VaultState::Kind::Newer: throw std::runtime_error("The backup is of a newer version of Tree MD.");
        case VaultState::Kind::Foreign:
        case VaultState::Kind::Missing: throw std::runtime_error("The database in the backup is not one of Tree MD.");
        case VaultState::Kind::Ready:
        case VaultState::Kind::Older: break;
        }
        // An empty folder may be there. What came meanwhile belongs to somebody else.
        if (!platform::moveFolder(part.path, directory))
            throw std::runtime_error(directory.string() + " is there now, and it is no empty folder. It was left as it is, and nothing was restored.");
        part.finished = true;
        return true;
    }
}
