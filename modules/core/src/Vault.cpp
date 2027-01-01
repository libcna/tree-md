#include "treemd/core/Vault.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <chrono>
#include <fstream>
#include <iterator>
#include <thread>

#include "treemd/core/utils/Utils.hpp"

namespace treemd::core
{
    using namespace treemd::core::utils;
    namespace
    {
        constexpr const char* WELCOME = R"md(# Welcome to Tree MD

Tree MD keeps **markdown notes in trees**. Every note belongs to one tree and may have notes below it.

*Help, Make the help tree* writes a manual into this vault, as a tree of notes about everything that Tree MD can do.

## Finding your way

- The panel at the left shows the notes of the chosen tree. *Trees* are chosen in the box above it.
- The bar at the top shows the path to the note you are reading; click a part of it to go there.
- Notes open in tabs. The tabs are still there when you start Tree MD the next time.
- `Ctrl+P` opens a note by its title, `Ctrl+Shift+F` searches all texts, `F1` shows all keys.

## Writing

The tool bar above the text writes the markdown for you, and `Ctrl+E` switches between the source, the source
with a preview, and the preview alone.

| Markdown | Result |
| --- | --- |
| `**bold**` | **bold** |
| `*italic*` | *italic* |
| `~~struck~~` | ~~struck~~ |
| `` `code` `` | `code` |

- [x] task lists
- [ ] with check boxes that can be clicked in the preview

```cpp
std::vector<int> numbers{1, 2, 3};
```

> Quotations look like this.

## Links between notes

Write the title of another note in double brackets: `[[Another note]]`. If several notes have that title,
Tree MD asks which one you mean when you follow the link. `[[Another note|shown text]]` shows another text.
A link by the identifier of a note, as *Copy link* in the menu of a note writes it, survives renaming.

## More

- **Attachments**: drop files on a note, or press *Attach*. They are kept in the folder `attachments` of
  the vault, next to the database.
- **Tags** and **properties** (pairs of a key and a value) are in the panel at the right of a note.
- The star puts a note among your **favourites**.
- *Protected* locks a note, if you want also with all notes below it, so that nothing of it can be changed.
- `Alt+Up` and `Alt+Down` move a note among its siblings, `Alt+Right` and `Alt+Left` change its level.
)md";


        // https://www.sqlite.org/fileformat.html: the head of a database has 100 bytes, its numbers begin with the highest byte.
        using Head = std::array<char, 100>;

        std::uint32_t numberAt(const Head& head, std::size_t at)
        {
            std::uint32_t result = 0;
            for (std::size_t i = at; i < at + 4; ++i)
                result = result << 8 | static_cast<unsigned char>(head[i]);
            return result;
        }

        /// Zeros in place of what is not there.
        Head headOf(std::ifstream& in, std::streamoff at)
        {
            Head head{};
            in.clear();
            in.seekg(at);
            in.read(head.data(), head.size());
            return head;
        }

        /// The head in the journal (the write-ahead log), if the first page was changed since the journal was last carried over:
        /// so it is while the vault is open, and after a program that did not end as it should.
        std::optional<Head> newestHead(std::ifstream& journal)
        {
            const Head start = headOf(journal, 0);
            if ((numberAt(start, 0) & ~1U) != 0x377f0682)
                return std::nullopt;
            const std::streamoff page = numberAt(start, 8);
            std::optional<Head> result, waiting;
            for (std::streamoff at = 32;; at += 24 + page)
            {
                // Before each page: its number, the size of the database if a transaction ends with it, and two marks. Frames
                // with other marks than the journal are left from before.
                const Head frame = headOf(journal, at);
                if (numberAt(frame, 0) == 0 || numberAt(frame, 8) != numberAt(start, 16) || numberAt(frame, 12) != numberAt(start, 20))
                    return result;
                if (numberAt(frame, 0) == 1)
                    waiting = headOf(journal, at + 24);
                if (numberAt(frame, 4) != 0 && waiting)
                    result = waiting;
            }
        }
    }

    Vault::Vault(std::filesystem::path directory) : directory_(std::move(directory))
    {
        std::filesystem::create_directories(directory_);
        directory_ = std::filesystem::canonical(directory_);
        std::filesystem::create_directories(attachmentsDirectory());
        const auto file = directory_ / "tree-md.lock";
        try
        {
            lock_ = std::make_unique<platform::FileLock>(file);
        }
        catch (const std::runtime_error& failure)
        {
            throw ModelError(failure.what());
        }
        if (!lock_->held())
            throw ModelError("The vault is open in another window of Tree MD.");
        store_ = std::make_unique<Store>(directory_ / DATABASE_FILE);
    }

    bool Vault::exists(const std::filesystem::path& directory)
    {
        std::error_code error;
        return std::filesystem::is_regular_file(directory / DATABASE_FILE, error);
    }

    VaultState Vault::look(const std::filesystem::path& directory)
    {
        using Kind = VaultState::Kind;
        if (!exists(directory))
            return {};
        VaultState state{Kind::Foreign, 0};
        const auto file = directory / DATABASE_FILE;
        // The newest changes may still be in the journal beside it.
        for (const char* end : {"", "-wal"})
        {
            std::error_code error;
            auto part = file;
            part += end;
            if (const auto time = std::filesystem::last_write_time(part, error); !error)
                state.changedAt = std::max<std::int64_t>(state.changedAt, std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::file_clock::to_sys(time).time_since_epoch()).count());
        }
        std::ifstream in(file, std::ios::binary);
        const Head written = headOf(in, 0);
        auto journal = file;
        journal += "-wal";
        std::ifstream changes(journal, std::ios::binary);
        const Head head = newestHead(changes).value_or(written);
        std::error_code error;
        if (std::filesystem::file_size(file, error) == 0 && !error && std::string_view(head.data(), 1) == std::string_view("\0", 1))
            state.kind = Kind::Ready; // an empty file is an empty database
        else if (std::string_view(head.data(), 16) == std::string_view("SQLite format 3\0", 16))
            if (const auto format = numberAt(head, 60); numberAt(head, 68) == Store::APPLICATION && format > 0)
                state.kind = format == Store::FORMAT ? Kind::Ready : format == Store::UNRELEASED ? Kind::Unreleased : format < Store::FORMAT ? Kind::Older : Kind::Newer;
        return state;
    }

    void Vault::createFirstContent()
    {
        // Once only: who deletes all trees does not want this one back.
        if (!store_->trees().empty() || store_->setting("welcomed") == "1")
            return;
        store_->setSetting("welcomed", "1");
        const Tree tree = store_->createTree("Notes");
        const Note welcome = store_->createNote(tree.id, std::nullopt, "Welcome");
        store_->setContent(welcome.id, WELCOME);
    }

    std::filesystem::path Vault::ownDirectory(const std::string& noteUuid) const
    {
        if (!isUuid(noteUuid))
            throw ModelError("The note has a broken identifier.");
        std::error_code error;
        const auto directory = noteDirectory(noteUuid);
        for (const auto& path : {attachmentsDirectory(), directory})
            if (std::filesystem::is_symlink(std::filesystem::symlink_status(path, error)))
                throw ModelError(path.string() + " is a symbolic link; files there are not changed.");
        return directory;
    }

    void Vault::setProtected(Id noteId, bool isProtected, bool descendants)
    {
        store_->setProtected(noteId, isProtected, descendants);
        matchFiles(descendants ? store_->withDescendants(noteId) : std::vector{noteId});
    }

    void Vault::restoreNote(Id noteId)
    {
        store_->restoreNote(noteId);
        // Up to 0.5.0 the files of a note in the trash were locked with the notes around it, but not the note.
        matchFiles(store_->withDescendants(noteId));
    }

    void Vault::matchFiles(const std::vector<Id>& notes)
    {
        store_->database().afterCommit([this, notes] { matchFilesNow(notes); });
    }
    void Vault::matchFilesNow(const std::vector<Id>& notes)
    {
        for (const Id id : notes)
        {
            const auto note = store_->info(id);
            if (!note || note->deleted)
                continue; // what is in the trash is not protected with the notes around it
            for (const auto& attachment : store_->attachments(id))
            {
                using std::filesystem::perm_options;
                std::error_code error; // a file system without permissions, or a file that is not there
                std::filesystem::permissions(attachmentFile(attachment), std::filesystem::perms::owner_write, (note->isProtected ? perm_options::remove : perm_options::add) | perm_options::nofollow, error);
            }
        }
    }

    void Vault::purgeNote(Id noteId) { removeFiles(store_->purgeNote(noteId)); }
    void Vault::emptyTrash() { removeFiles(store_->emptyTrash()); }
    void Vault::deleteTree(Id treeId) { removeFiles(store_->deleteTree(treeId)); }

    void Vault::removeFiles(const std::vector<std::string>& noteUuids)
    {
        for (const auto& uuid : noteUuids)
        {
            try
            {
                std::error_code error;
                std::filesystem::remove_all(ownDirectory(uuid), error);
            }
            catch (const ModelError&)
            {
                // Not a directory of this vault: it is left alone.
            }
        }
    }

    namespace
    {
        constexpr int MOST_VAULTS = 10;
        std::string vaultKey(int number) { return number == 1 ? "vault" : "vault." + std::to_string(number); }
    }

    AppConfig::AppConfig(std::filesystem::path file) : file_(std::move(file)), values_(read(file_).value_or(Values())) {}

    std::optional<AppConfig::Values> AppConfig::read(const std::filesystem::path& file)
    {
        std::ifstream in(file);
        // On Windows it cannot be opened in the moment in which another program puts a new one in its place.
        std::error_code error;
        for (int i = 0; i < 10 && !in && std::filesystem::exists(file, error); ++i)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            in.clear();
            in.open(file);
        }
        if (!in)
            return std::nullopt;
        Values values;
        for (std::string line; std::getline(in, line);)
        {
            const auto equals = line.find('=');
            if (equals == std::string::npos || line.front() == '#')
                continue;
            values[trim(line.substr(0, equals))] = trim(line.substr(equals + 1));
        }
        return in.bad() ? std::nullopt : std::optional(std::move(values));
    }

    std::string AppConfig::get(const std::string& key, const std::string& fallback) const
    {
        const auto found = values_.find(key);
        return found != values_.end() ? found->second : fallback;
    }

    std::vector<std::filesystem::path> AppConfig::vaults() const { return vaultsIn(values_); }

    std::vector<std::filesystem::path> AppConfig::vaultsIn(const Values& values)
    {
        // "vault" is the last one; the others are "vault.2" and so on. Before 0.3.0 there was only the last one.
        std::vector<std::filesystem::path> result;
        for (int i = 1; i <= MOST_VAULTS; ++i)
            if (const auto found = values.find(vaultKey(i)); found != values.end() && !found->second.empty() && std::ranges::find(result, std::filesystem::path(found->second)) == result.end())
                result.emplace_back(found->second);
        if (result.empty() && Vault::exists(defaultVaultDirectory()))
            result.push_back(defaultVaultDirectory());
        return result;
    }

    void AppConfig::apply(const Changes& changes, Values& values)
    {
        for (const auto& [key, value] : changes)
            if (value)
                values[key] = *value;
            else
                values.erase(key);
    }

    void AppConfig::apply(const VaultChange& change, Values& values)
    {
        auto known = vaultsIn(values);
        std::erase(known, change.directory);
        if (change.isKnown)
            known.insert(known.begin(), change.directory);
        for (int i = 1; i <= MOST_VAULTS; ++i)
            if (const auto at = static_cast<std::size_t>(i - 1); at < known.size())
                values[vaultKey(i)] = known[at].string();
            else
                values.erase(vaultKey(i));
    }

    void AppConfig::rememberVault(const std::filesystem::path& directory)
    {
        refreshVaults();
        vaultChanges_.push_back({directory, true});
        apply(vaultChanges_.back(), values_);
    }

    void AppConfig::forgetVault(const std::filesystem::path& directory)
    {
        refreshVaults();
        vaultChanges_.push_back({directory, false});
        apply(vaultChanges_.back(), values_);
    }

    void AppConfig::refreshVaults()
    {
        auto now = read(file_);
        if (!now)
            return;
        apply(changes_, *now);
        for (const auto& change : vaultChanges_)
            apply(change, *now);
        takeVaults(*now);
    }

    void AppConfig::takeVaults(const Values& from)
    {
        const auto isVault = [](const auto& each) { return each.first == "vault" || startsWith(each.first, "vault."); };
        std::erase_if(values_, isVault);
        std::ranges::copy_if(from, std::inserter(values_, values_.end()), isVault);
    }

    void AppConfig::set(const std::string& key, const std::string& value)
    {
        if (const auto known = values_.find(key); known != values_.end() && known->second == value)
            return;
        values_[key] = value;
        changes_[key] = value;
    }

    void AppConfig::remove(const std::string& key)
    {
        if (values_.erase(key) > 0)
            changes_[key] = std::nullopt;
    }

    bool AppConfig::save()
    {
        std::error_code error;
        std::filesystem::create_directories(file_.parent_path(), error);
        // One program after the other: each reads what the one before it has written.
        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        std::unique_ptr<platform::FileLock> lock;
        std::filesystem::path lockFile = file_;
        lockFile += ".lock";
        try
        {
            for (lock = std::make_unique<platform::FileLock>(lockFile); !lock->held(); lock = std::make_unique<platform::FileLock>(lockFile))
            {
                if (std::chrono::steady_clock::now() >= end)
                    return false;
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
        }
        catch (const std::exception&)
        {
            return false; // the lock file cannot be opened: another program may be writing now
        }
        auto now = read(file_);
        // What cannot be read is not written over: nobody knows what is in it.
        if (!now && (std::filesystem::exists(file_, error) || error))
            return false;
        Values merged = now ? std::move(*now) : values_;
        apply(changes_, merged);
        for (const auto& change : vaultChanges_)
            apply(change, merged);
        // Written next to the old one and put in its place, so that there is always a whole file.
        std::filesystem::path next = file_;
        next += ".new";
        {
            std::ofstream out(next, std::ios::trunc);
            // Before anything is in it: it may hold a key that nobody else should read.
            std::filesystem::permissions(next, std::filesystem::perms::owner_read | std::filesystem::perms::owner_write, error);
            for (const auto& [key, value] : merged)
                out << key << '=' << value << '\n';
            out.close();
            if (!out)
                return false;
        }
        // Windows refuses it while another program reads the old one, which takes no time.
        for (std::filesystem::rename(next, file_, error); error; std::filesystem::rename(next, file_, error))
        {
            if (error != std::errc::permission_denied || std::chrono::steady_clock::now() >= end)
                return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        changes_.clear();
        vaultChanges_.clear();
        takeVaults(merged);
        return true;
    }

    std::filesystem::path AppConfig::defaultFile() { return platform::configDirectory() / "config"; }
    std::filesystem::path AppConfig::defaultVaultDirectory() { return platform::dataDirectory() / "vault"; }
}
