#include "core/Vault.hpp"

#include <cstdlib>
#include <fstream>

#if !defined(_WIN32)
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

#include "core/Util.hpp"

namespace treemd
{
    namespace
    {
        constexpr const char* WELCOME = R"md(# Welcome to Tree MD

Tree MD keeps **markdown notes in trees**. Every note belongs to one tree and may have notes below it.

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

        std::filesystem::path home()
        {
            const char* value = std::getenv("HOME");
            return value != nullptr && *value != 0 ? std::filesystem::path(value) : std::filesystem::current_path();
        }

        std::filesystem::path xdg(const char* variable, const char* fallback)
        {
            const char* value = std::getenv(variable);
            return value != nullptr && *value == '/' ? std::filesystem::path(value) : home() / fallback;
        }
    }

#if defined(_WIN32)
    Vault::Lock::Lock(const std::filesystem::path&) {}
    Vault::Lock::~Lock() = default;
#else
    Vault::Lock::Lock(const std::filesystem::path& file)
    {
        // The system gives the lock back when the program ends, also after a crash, so the file itself may stay.
        descriptor_ = ::open(file.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
        if (descriptor_ < 0)
            throw ModelError("The file " + file.string() + " cannot be opened: " + std::strerror(errno));
        if (::flock(descriptor_, LOCK_EX | LOCK_NB) != 0)
        {
            const int error = errno;
            ::close(descriptor_);
            throw ModelError(error == EWOULDBLOCK ? std::string("The vault is open in another window of Tree MD.") : "The file " + file.string() + " cannot be locked: " + std::strerror(error));
        }
    }
    Vault::Lock::~Lock()
    {
        if (descriptor_ >= 0)
            ::close(descriptor_);
    }
#endif

    Vault::Vault(std::filesystem::path directory) : directory_(std::move(directory))
    {
        std::filesystem::create_directories(directory_);
        directory_ = std::filesystem::canonical(directory_);
        std::filesystem::create_directories(attachmentsDirectory());
        lock_ = std::make_unique<Lock>(directory_ / "tree-md.lock");
        store_ = std::make_unique<Store>(directory_ / DATABASE_FILE);
    }

    bool Vault::exists(const std::filesystem::path& directory)
    {
        std::error_code error;
        return std::filesystem::is_regular_file(directory / DATABASE_FILE, error);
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
        for (const Id id : descendants ? store_->withDescendants(noteId) : std::vector{noteId})
            for (const auto& attachment : store_->attachments(id))
            {
                using std::filesystem::perm_options;
                std::error_code error; // a file system without permissions, or a file that is not there
                std::filesystem::permissions(attachmentFile(attachment), std::filesystem::perms::owner_write, (isProtected ? perm_options::remove : perm_options::add) | perm_options::nofollow, error);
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

    AppConfig::AppConfig(std::filesystem::path file) : file_(std::move(file))
    {
        std::ifstream in(file_);
        for (std::string line; std::getline(in, line);)
        {
            const auto equals = line.find('=');
            if (equals == std::string::npos || line.front() == '#')
                continue;
            values_[trim(line.substr(0, equals))] = trim(line.substr(equals + 1));
        }
    }

    std::string AppConfig::get(const std::string& key, const std::string& fallback) const
    {
        const auto found = values_.find(key);
        return found != values_.end() ? found->second : fallback;
    }

    void AppConfig::set(const std::string& key, const std::string& value) { values_[key] = value; }

    bool AppConfig::save() const
    {
        std::error_code error;
        std::filesystem::create_directories(file_.parent_path(), error);
        // Written next to the old one and put in its place, so that there is always a whole file.
        std::filesystem::path next = file_;
        next += ".new";
        {
            std::ofstream out(next, std::ios::trunc);
            // Before anything is in it: it may hold a key that nobody else should read.
            std::filesystem::permissions(next, std::filesystem::perms::owner_read | std::filesystem::perms::owner_write, error);
            for (const auto& [key, value] : values_)
                out << key << '=' << value << '\n';
            out.close();
            if (!out)
                return false;
        }
        std::filesystem::rename(next, file_, error);
        return !error;
    }

    std::filesystem::path AppConfig::defaultFile() { return xdg("XDG_CONFIG_HOME", ".config") / "tree-md" / "config"; }
    std::filesystem::path AppConfig::defaultVaultDirectory() { return xdg("XDG_DATA_HOME", ".local/share") / "tree-md" / "vault"; }
}
