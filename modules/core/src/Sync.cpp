#include "treemd/core/Sync.hpp"

#include <algorithm>
#include <fstream>
#include <map>
#include <set>

#include <nlohmann/json.hpp>

#include "treemd/core/Platform.hpp"
#include "treemd/core/utils/Utils.hpp"

namespace treemd::core::sync
{
    using namespace treemd::core::utils;
    namespace fs = std::filesystem;
    using json = nlohmann::json;
    using secrets::Fingerprint;

    namespace
    {
        constexpr std::size_t PIECE = 2 * 1024 * 1024;       ///< bytes of a file in one piece
        constexpr std::size_t SMALL = 512 * 1024;            ///< a text up to this size goes together with others
        constexpr std::size_t MOST_AT_ONCE = 3 * 1024 * 1024; ///< bytes of all these texts in one request
        constexpr std::size_t MOST_ENTRIES = 500;            ///< files in one request
        constexpr int FORMAT = 1;                            ///< of what is described in Sync.hpp

        constexpr const char* LIST = "tree-md.json";
        constexpr const char* README = "README.md";
        constexpr const char* MANIFEST = "manifest";
        constexpr const char* FILES = "files/";
        constexpr const char* README_TEXT = "# A vault of Tree MD\n\n"
                                            "Tree MD keeps the notes of one vault here, so that they can be used on several computers. Everything is encrypted; only Tree MD can read it, with the password.\n\n"
                                            "Each version of the vault is on a branch of its own. `tree-md.json` says which one is the present one. Please do not change anything here by hand.\n";

        // --- reading what others have written --------------------------------------------------------------------------------

        [[noreturn]] void damaged(const std::string& what) { throw std::runtime_error(what + " on GitHub is damaged, or it was changed by something else than Tree MD."); }

        std::string textIn(const json& object, const char* key)
        {
            const auto found = object.find(key);
            return found != object.end() && found->is_string() ? found->get<std::string>() : std::string();
        }
        std::int64_t numberIn(const json& object, const char* key)
        {
            const auto found = object.find(key);
            return found != object.end() && found->is_number_integer() ? found->get<std::int64_t>() : 0;
        }
        bool flagIn(const json& object, const char* key)
        {
            const auto found = object.find(key);
            return found != object.end() && found->is_boolean() && found->get<bool>();
        }
        json listIn(const json& object, const char* key)
        {
            const auto found = object.find(key);
            return found != object.end() && found->is_array() ? *found : json::array();
        }
        std::string written(const json& object) { return object.dump(-1, ' ', false, json::error_handler_t::replace); }

        secrets::Key keyOf(const std::string& text)
        {
            const auto key = secrets::keyOf(text);
            if (!key)
                throw std::runtime_error("The connection with GitHub has no key any more. Write the password again: File, GitHub, Connection.");
            return *key;
        }

        std::string ownerOfHead(const std::string& vault) { return "tree-md sync head " + vault; }
        std::string ownerOfManifest(const std::string& vault, int number) { return "tree-md sync manifest " + vault + " " + std::to_string(number); }
        std::string ownerOfPiece(const std::string& name) { return "tree-md sync piece " + name; }

        json toJson(const Version& version)
        {
            return {{"number", version.number}, {"branch", version.branch}, {"commit", version.commit}, {"computer", version.computer}, {"time", version.time}, {"size", version.size},
                    {"contents", version.contents}, {"format", version.format}, {"key", version.key}, {"kept", version.isKept}};
        }
        Version versionOf(const json& object)
        {
            return {static_cast<int>(numberIn(object, "number")), textIn(object, "branch"), textIn(object, "commit"), textIn(object, "computer"), numberIn(object, "time"), static_cast<std::uint64_t>(numberIn(object, "size")),
                    textIn(object, "contents"), static_cast<int>(numberIn(object, "format")), textIn(object, "key"), flagIn(object, "kept")};
        }

        std::string sealedHead(const Head& head, const secrets::Key& key)
        {
            json versions = json::array(), works = json::array();
            for (const auto& each : head.versions)
                versions.push_back(toJson(each));
            for (const auto& each : head.works)
                works.push_back({{"id", each.computer.id}, {"computer", each.computer.name}, {"since", each.since}});
            return secrets::seal(key, ownerOfHead(head.vault), written({{"versions", versions}, {"works", works}}));
        }

        /// tree-md.json as anybody can read it.
        struct Public
        {
            std::string vault, box, head;
        };
        std::optional<Head> openHead(const Public& list, const secrets::Key& key)
        {
            std::string text;
            try
            {
                text = secrets::open(key, ownerOfHead(list.vault), list.head);
            }
            catch (const std::exception&)
            {
                return std::nullopt; // locked with another password, or damaged
            }
            const auto object = json::parse(text, nullptr, false);
            Head head{list.vault, {}, {}};
            if (!object.is_object())
                damaged("The list of the versions");
            for (const auto& each : listIn(object, "versions"))
                head.versions.push_back(versionOf(each));
            for (const auto& each : listIn(object, "works"))
                head.works.push_back({{textIn(each, "id"), textIn(each, "computer")}, numberIn(each, "since")});
            if (head.versions.empty())
                damaged("The list of the versions");
            return head;
        }

        // --- the branch main ---------------------------------------------------------------------------------------------------

        /// The repository as it was read at one moment.
        struct Place
        {
            std::string branch;
            std::optional<std::string> commit; ///< nothing: the repository is empty
            std::vector<github::File> files;
            std::optional<Public> list;
            [[nodiscard]] bool has(const char* name) const { return std::ranges::contains(files, std::string(name), &github::File::path); }
        };
        Place lookAt(github::Repository& repository)
        {
            const auto description = repository.describe();
            if (!description.isPrivate)
                throw std::runtime_error("The repository is public: everybody could fetch what is in it. Make it private on GitHub, or use another one. Nothing was sent.");
            Place place{description.branch, repository.commitOf(description.branch), {}, {}};
            if (!place.commit)
                return place;
            place.files = repository.files(*place.commit);
            const auto file = std::ranges::find(place.files, std::string(LIST), &github::File::path);
            if (file == place.files.end())
                return place;
            const auto object = json::parse(repository.read(file->hash), nullptr, false);
            if (!object.is_object() || numberIn(object, "tree-md") < 1)
                damaged("The list of the versions");
            if (numberIn(object, "tree-md") > FORMAT)
                throw std::runtime_error("The repository was written by a newer version of Tree MD. Install that one here, too.");
            place.list = Public{textIn(object, "vault"), textIn(object, "key"), textIn(object, "head")};
            if (!isUuid(place.list->vault))
                damaged("The list of the versions");
            return place;
        }

        /// Writes the list in place of the one that was read. False if somebody else has written one meanwhile.
        bool writeHead(github::Repository& repository, const Place& place, const Head& head, const Account& account, const std::string& message)
        {
            const json list = {{"tree-md", FORMAT}, {"vault", head.vault}, {"number", head.present().number}, {"branch", head.present().branch}, {"key", account.box}, {"head", sealedHead(head, keyOf(account.key))}};
            std::vector<github::NewFile> files{{LIST, {}, list.dump(2, ' ', false, json::error_handler_t::replace) + "\n"}};
            if (!place.has(README))
                files.push_back({README, {}, README_TEXT});
            const std::string tree = repository.addTree(files, repository.treeOf(*place.commit));
            return repository.moveBranch(place.branch, repository.addCommit(message, tree, {*place.commit}));
        }

        /// Lets @p change work on the list until it is written; it gives false if there is nothing to be written. Whether it was written.
        bool changeHead(const Link& link, const std::atomic<bool>& cancelled, const std::string& message, const std::function<bool(Head&)>& change)
        {
            github::Repository repository(link.account.repository, link.account.token, link.ask, cancelled);
            for (int attempt = 0; attempt < 3; ++attempt)
            {
                const Place place = lookAt(repository);
                auto head = place.list ? openHead(*place.list, keyOf(link.account.key)) : std::nullopt;
                if (!head || !change(*head))
                    return false;
                if (writeHead(repository, place, *head, link.account, message))
                    return true;
            }
            return false;
        }

        // --- files on this computer ---------------------------------------------------------------------------------------------

        std::string timeForName(std::int64_t now, bool isLong)
        {
            std::string time = formatTime(now); // "2026-12-31 19:30"
            std::ranges::replace(time, ':', '-');
            std::ranges::replace(time, ' ', '_');
            const int second = static_cast<int>(now / 1000 % 60);
            return isLong ? time + (second < 10 ? "-0" : "-") + std::to_string(second) : time;
        }

        /// Also what is read-only, which Windows does not remove otherwise.
        void removeAll(const fs::path& path)
        {
            std::error_code error;
            for (fs::recursive_directory_iterator at(path, error), end; !error && at != end; at.increment(error))
            {
                std::error_code ignored;
                fs::permissions(at->path(), fs::perms::owner_write, fs::perm_options::add | fs::perm_options::nofollow, ignored);
            }
            fs::remove_all(path, error);
        }
        void removeFile(const fs::path& file)
        {
            std::error_code ignored;
            fs::permissions(file, fs::perms::owner_write, fs::perm_options::add | fs::perm_options::nofollow, ignored);
            fs::remove(file, ignored);
        }

        bool isPlainName(const std::string& name)
        {
#if defined(_WIN32)
            constexpr std::string_view signs("/\\:\0", 4);
#else
            constexpr std::string_view signs("/\0", 2);
#endif
            return !name.empty() && name != "." && name != ".." && name.find_first_of(signs) == std::string::npos;
        }

        /// Hands a file over in pieces; an empty one has none.
        void readPieces(const fs::path& file, const std::function<void(std::string_view)>& take)
        {
            std::ifstream in(file, std::ios::binary);
            std::string piece(PIECE, '\0');
            while (in)
            {
                in.read(piece.data(), static_cast<std::streamsize>(piece.size()));
                if (in.gcount() > 0)
                    take({piece.data(), static_cast<std::size_t>(in.gcount())});
            }
            if (!in.eof())
                throw std::runtime_error(file.string() + " cannot be read.");
        }

        std::string nameOfPiece(const secrets::Key& key, std::string_view piece) { return Fingerprint(key).add("tree-md piece").add(piece).finish(); }

        /// Names without a doubt about where one ends.
        std::string framed(std::string_view text) { return std::to_string(text.size()) + ":" + std::string(text); }

        /// With what is in the attached files. It takes as long as reading them.
        std::string wholeContents(const Local& local, const std::atomic<bool>& cancelled)
        {
            Fingerprint all;
            all.add(local.contents);
            for (const auto& file : local.files)
            {
                Fingerprint content;
                readPieces(file.path, [&](std::string_view piece) {
                    if (cancelled)
                        throw github::Cancelled();
                    content.add(piece);
                });
                all.add(framed(file.note) + framed(file.name) + content.finish());
            }
            return all.finish();
        }

        /// Settings of one computer. They are no content, and they stay when a version is fetched.
        bool isOwnSetting(const std::string& key)
        {
            return std::ranges::any_of(std::initializer_list<const char*>{"session.", "backup.", "vault.", "sync.", "inbox.taken"}, [&](const char* start) { return startsWith(key, start); });
        }
        /// Settings that tell only how something is shown, or what the database can find out by itself.
        bool isNoContent(const std::string& key)
        {
            return isOwnSetting(key) || startsWith(key, "details.") || key == "wanted.order" || key == "number.last" || key == "welcomed";
        }

        std::string contentsOf(Database& database)
        {
            Fingerprint all;
            std::vector<std::string> tables;
            auto names = database.query("SELECT name FROM sqlite_master WHERE type = 'table' ORDER BY name");
            while (names.step())
                // The index of the search and the links are made of the texts.
                if (const std::string name = names.text(0); !startsWith(name, "sqlite_") && !startsWith(name, "note_fts") && name != "link")
                    tables.push_back(name);
            for (const auto& table : tables)
            {
                std::vector<std::string> columns;
                std::map<std::int64_t, std::string> keys;
                auto info = database.query("SELECT name, pk FROM pragma_table_info(?)", table);
                while (info.step())
                {
                    const std::string name = info.text(0);
                    if (table == "note" && name == "expanded")
                        continue; // how the tree is shown
                    columns.push_back('"' + name + '"');
                    if (info.integer(1) > 0)
                        keys[info.integer(1)] = '"' + name + '"';
                }
                std::vector<std::string> order;
                for (const auto& [place, name] : keys)
                    order.push_back(name);
                all.add(framed(table) + framed(join(columns, ",")));
                auto rows = database.query("SELECT " + join(columns, ", ") + " FROM \"" + table + "\"" + (order.empty() ? "" : " ORDER BY " + join(order, ", ")));
                while (rows.step())
                {
                    if (table == "setting" && isNoContent(rows.text(0)))
                        continue;
                    for (int i = 0; i < static_cast<int>(columns.size()); ++i)
                        if (rows.isNull(i))
                            all.add("-");
                        else
                            all.add(framed(rows.text(i)));
                    all.add(".");
                }
            }
            return all.finish();
        }

        Local lookAt(Store& store, const fs::path& attachments)
        {
            Local local{baseOf(store), contentsOf(store.database()), {}, {}};
            Fingerprint mark;
            mark.add(local.contents);
            auto rows = store.database().query("SELECT n.uuid, a.file_name FROM attachment a JOIN note n ON n.id = a.note_id ORDER BY n.uuid, a.file_name");
            while (rows.step())
            {
                Local::File file{rows.text(0), rows.text(1), attachments / rows.text(0) / rows.text(1), 0};
                std::error_code error, noTime;
                const bool isThere = isUuid(file.note) && isPlainName(file.name) && fs::is_regular_file(file.path, error);
                file.size = isThere ? fs::file_size(file.path, error) : 0;
                const auto time = isThere ? fs::last_write_time(file.path, noTime).time_since_epoch().count() : 0;
                mark.add(framed(file.note) + framed(file.name) + framed(isThere ? std::to_string(file.size) + " " + std::to_string(time) : "missing"));
                if (isThere && !error)
                    local.files.push_back(std::move(file));
            }
            local.mark = mark.finish();
            return local;
        }

        // --- branches ---------------------------------------------------------------------------------------------------------------

        std::string branchOf(int number, std::int64_t now)
        {
            std::string digits = std::to_string(number);
            digits.insert(0, digits.size() < 4 ? 4 - digits.size() : 0, '0');
            return "v" + digits + "_" + timeForName(now, true);
        }
        /// The number of a branch that this program has named; 0 for all others, which are never touched.
        int numberOfBranch(const std::string& name)
        {
            const auto end = name.find('_');
            if (end == std::string::npos || end < 5 || end > 10 || name[0] != 'v')
                return 0;
            constexpr std::string_view FORM = "_dddd-dd-dd_dd-dd-dd";
            const auto isDigit = [](char c) { return c >= '0' && c <= '9'; };
            if (!std::ranges::all_of(name.substr(1, end - 1), isDigit) || name.size() != end + FORM.size())
                return 0;
            for (std::size_t i = 0; i < FORM.size(); ++i)
                if (FORM[i] == 'd' ? !isDigit(name[end + i]) : name[end + i] != FORM[i])
                    return 0;
            return std::stoi(name.substr(1, end - 1));
        }

        /// Removes the branches of versions that are not in the list any more, and those that a sending has left that was cut off. If
        /// it fails, the next one does it.
        void clean(github::Repository& repository, const Head& head)
        {
            try
            {
                for (const auto& name : repository.branches("v"))
                    if (const int number = numberOfBranch(name); number > 0 && number <= head.present().number && !std::ranges::contains(head.versions, name, &Version::branch))
                        repository.removeBranch(name);
            }
            catch (const github::Failure&)
            {
            }
        }

        std::string configKey(const fs::path& vault, const char* name)
        {
            std::error_code error;
            const auto place = fs::weakly_canonical(vault, error);
            return "sync." + secrets::fingerprint((error ? vault : place).string()).substr(0, 16) + "." + name;
        }
    }

    // --- the connection ----------------------------------------------------------------------------------------------------------

    Account accountOf(const AppConfig& config, const fs::path& vault)
    {
        return {config.get(configKey(vault, "repository")), config.get(configKey(vault, "token")), config.get(configKey(vault, "key")), config.get(configKey(vault, "box"))};
    }

    void keepAccount(AppConfig& config, const fs::path& vault, const Account& account)
    {
        for (const auto& [name, value] : std::initializer_list<std::pair<const char*, std::string>>{{"repository", account.repository}, {"token", account.token}, {"key", account.key}, {"box", account.box}})
            if (account.isSet())
                config.set(configKey(vault, name), value);
            else
                config.remove(configKey(vault, name));
    }

    Computer thisComputer(AppConfig& config)
    {
        if (!isUuid(config.get("sync.computer")))
            config.set("sync.computer", newUuid());
        const std::string name = platform::computerName();
        return {config.get("sync.computer"), name.empty() ? "a computer without a name" : name};
    }

    Lock tryRepository(const std::string& repository, const std::string& token, const github::Ask& ask, const std::atomic<bool>& cancelled)
    {
        github::Repository there(repository, token, ask, cancelled);
        Place place = lookAt(there);
        if (place.list)
        {
            // Only now it is known whether the token may write. This leaves nothing behind that anybody could see.
            (void)there.addText("tree-md");
            return {place.list->box};
        }
        for (const auto& file : place.files)
            if (file.path != README && file.path != "LICENSE" && file.path != ".gitignore")
                throw std::runtime_error("There are other files in " + repository + ", such as " + file.path + ". Tree MD needs a repository of its own.");
        if (!place.commit)
            there.begin(README, README_TEXT, "A vault of Tree MD");
        else
            (void)there.addText("tree-md");
        return {};
    }

    void choosePassword(Account& account, const std::string& password)
    {
        const auto key = secrets::Key::random();
        account.key = secrets::textOf(key);
        account.box = secrets::lockKey(key, password);
    }

    bool usePassword(Account& account, const Lock& lock, const std::string& password)
    {
        const auto key = secrets::unlockKey(lock.box, password);
        if (!key)
            return false;
        account.key = secrets::textOf(*key);
        account.box = lock.box;
        return true;
    }

    Lock lockOf(const Link& link, const std::atomic<bool>& cancelled)
    {
        github::Repository repository(link.account.repository, link.account.token, link.ask, cancelled);
        const auto place = lookAt(repository);
        return {place.list ? place.list->box : std::string()};
    }

    // --- comparing ---------------------------------------------------------------------------------------------------------------

    Base baseOf(Store& store)
    {
        Base base{store.setting("sync.vault"), 0, store.setting("sync.commit"), store.setting("sync.mark")};
        try
        {
            base.number = std::stoi(store.setting("sync.number", "0"));
        }
        catch (const std::exception&)
        {
            return {};
        }
        return isUuid(base.vault) ? base : Base{};
    }

    void setBase(Store& store, const Base& base)
    {
        Transaction transaction(store.database());
        store.setSetting("sync.vault", base.vault);
        store.setSetting("sync.number", std::to_string(base.number));
        store.setSetting("sync.commit", base.commit);
        store.setSetting("sync.mark", base.mark);
        transaction.commit();
    }

    Local lookAt(Vault& vault) { return lookAt(vault.store(), vault.attachmentsDirectory()); }

    std::vector<Work> Found::others(const Computer& computer) const
    {
        std::vector<Work> result;
        std::ranges::copy_if(head.works, std::back_inserter(result), [&](const Work& work) { return work.computer.id != computer.id; });
        return result;
    }

    namespace
    {
        Found compare(const Place& place, const Account& account, const Local& local, const std::atomic<bool>& cancelled)
        {
            if (!place.list)
                return {State::Empty, {}, {}};
            if (!local.base.vault.empty() && local.base.vault != place.list->vault)
                return {State::Foreign, {}, {}};
            auto head = openHead(*place.list, keyOf(account.key));
            if (!head)
                return {State::Locked, {}, {}};
            const Version there = head->present();
            const bool isBase = local.base.vault == head->vault && local.base.number == there.number && local.base.commit == there.commit;
            if (isBase)
                return {local.isChanged() ? State::Changed : State::Same, std::move(*head), {}};
            // The last sending may have been cut off after GitHub had it all.
            if (!there.contents.empty() && wholeContents(local, cancelled) == there.contents)
            {
                Base known{head->vault, there.number, there.commit, local.mark};
                return {State::Same, std::move(*head), std::move(known)};
            }
            // A number that is lower than it was, or the same for something else, is nothing that Tree MD does: the user has to look at it.
            const bool isNewer = !local.isChanged() && there.number > local.base.number;
            return {isNewer ? State::Newer : State::Both, std::move(*head), {}};
        }
    }

    Found check(const Link& link, const Local& local, const std::atomic<bool>& cancelled)
    {
        github::Repository repository(link.account.repository, link.account.token, link.ask, cancelled);
        return compare(lookAt(repository), link.account, local, cancelled);
    }

    void tellWork(const Link& link, bool hasChanges, std::int64_t now, const std::atomic<bool>& cancelled)
    {
        (void)changeHead(link, cancelled, hasChanges ? "Changes on a computer" : "No changes on a computer", [&](Head& head) {
            const bool isTold = std::ranges::any_of(head.works, [&](const Work& each) { return each.computer.id == link.computer.id; });
            if (isTold == hasChanges)
                return false;
            if (hasChanges)
                head.works.push_back({link.computer, now});
            else
                std::erase_if(head.works, [&](const Work& each) { return each.computer.id == link.computer.id; });
            return true;
        });
    }

    void forgetWork(const Link& link, const std::string& computerId, const std::atomic<bool>& cancelled)
    {
        (void)changeHead(link, cancelled, "No changes on a computer", [&](Head& head) { return std::erase_if(head.works, [&](const Work& each) { return each.computer.id == computerId; }) > 0; });
    }

    void removeVersion(const Link& link, int number, const std::atomic<bool>& cancelled)
    {
        std::string branch;
        const bool isRemoved = changeHead(link, cancelled, "Version " + std::to_string(number) + " is removed", [&](Head& head) {
            const auto found = std::ranges::find(head.versions, number, &Version::number);
            if (found == head.versions.end() || found == head.versions.begin())
                return false;
            branch = found->branch;
            head.versions.erase(found);
            return true;
        });
        // Not before the list does without it.
        if (isRemoved && numberOfBranch(branch) == number)
            github::Repository(link.account.repository, link.account.token, link.ask, cancelled).removeBranch(branch);
    }

    // --- sending -------------------------------------------------------------------------------------------------------------------

    Workshop::Workshop(const fs::path& parent)
    {
        // What a program has left that was cut off. Only one has the vault open, so nothing here is in use.
        std::error_code error;
        for (fs::directory_iterator at(parent, error), end; !error && at != end; at.increment(error))
            if (const std::string name = at->path().filename().string(); startsWith(name, "tree-md-sync-") && name.ends_with(".part") && isUuid(name.substr(13, name.size() - 18)) && Vault::exists(parent))
                removeAll(at->path());
        path_ = parent / ("tree-md-sync-" + newUuid() + ".part");
        if (!fs::create_directory(path_))
            throw std::runtime_error(path_.string() + " is there already.");
        fs::permissions(path_, fs::perms::owner_all, error); // all notes will lie in it
    }
    Workshop::~Workshop() { removeAll(path_); }

    Sending::Sending(Vault& vault) : workshop_(vault.directory()), database_(workshop_.path() / Vault::DATABASE_FILE), local_(lookAt(vault))
    {
        vault.store().copyTo(database_);
        auto count = vault.store().database().query("SELECT count(*) FROM attachment");
        missing_ = (count.step() ? count.number(0) : 0) - static_cast<int>(local_.files.size());
    }

    namespace
    {
        /// Puts the files of a version together: what GitHub has already is only named, small ones go together, and large ones alone.
        class Parcel
        {
        public:
            Parcel(github::Repository& repository, const secrets::Key& key, const std::vector<github::File>& there) : repository_(repository), key_(key)
            {
                for (const auto& file : there)
                    there_[file.path] = file.hash;
            }
            /// The name of the piece. True if it was not there.
            std::pair<std::string, bool> add(std::string_view piece)
            {
                std::string name = nameOfPiece(key_, piece);
                const std::string path = FILES + name;
                if (!paths_.insert(path).second)
                    return {name, false};
                if (const auto found = there_.find(path); found != there_.end())
                {
                    put({path, found->second});
                    return {name, false};
                }
                fresh_.insert(path);
                std::string text = secrets::seal(key_, ownerOfPiece(name), piece);
                if (text.size() > SMALL)
                    put({path, repository_.addText(text)});
                else
                    put({path, {}, std::move(text)});
                return {name, true};
            }
            void addText(const std::string& path, std::string text) { put({path, {}, std::move(text)}); }
            /// The tree of all that was added.
            std::string finish()
            {
                flush();
                return tree_;
            }
            [[nodiscard]] const std::set<std::string>& fresh() const { return fresh_; }

        private:
            void put(github::NewFile file)
            {
                bytes_ += file.text.size();
                waiting_.push_back(std::move(file));
                if (bytes_ >= MOST_AT_ONCE || waiting_.size() >= MOST_ENTRIES)
                    flush();
            }
            void flush()
            {
                if (waiting_.empty())
                    return;
                tree_ = repository_.addTree(waiting_, tree_);
                waiting_.clear();
                bytes_ = 0;
            }
            github::Repository& repository_;
            const secrets::Key& key_;
            std::map<std::string, std::string> there_;
            std::set<std::string> paths_, fresh_;
            std::vector<github::NewFile> waiting_;
            std::size_t bytes_ = 0;
            std::string tree_;
        };

        std::string openedPiece(github::Repository& repository, const secrets::Key& key, const std::string& name, const std::string& hash)
        {
            std::string piece;
            try
            {
                piece = secrets::open(key, ownerOfPiece(name), repository.read(hash));
            }
            catch (const github::Failure&)
            {
                throw;
            }
            catch (const std::runtime_error&)
            {
                damaged("A file");
            }
            if (nameOfPiece(key, piece) != name)
                damaged("A file");
            return piece;
        }

        std::string openedManifest(github::Repository& repository, const secrets::Key& key, const std::string& vault, int number, const std::string& hash)
        {
            const std::string text = repository.read(hash);
            try
            {
                return secrets::open(key, ownerOfManifest(vault, number), text);
            }
            catch (const std::runtime_error&)
            {
                damaged("Version " + std::to_string(number));
            }
        }

        std::map<std::string, std::string> hashesOf(const std::vector<github::File>& files)
        {
            std::map<std::string, std::string> hashes;
            for (const auto& file : files)
                hashes[file.path] = file.hash;
            return hashes;
        }
    }

    std::optional<Base> Sending::send(const Link& link, int over, const std::optional<Account>& next, std::int64_t now, const WorkProgress& progress, const std::atomic<bool>& cancelled)
    {
        github::Repository repository(link.account.repository, link.account.token, link.ask, cancelled);
        Place place = lookAt(repository);
        const Account& account = next ? *next : link.account;
        const secrets::Key key = keyOf(account.key);

        const Found found = compare(place, link.account, local_, cancelled);
        if (found.state == State::Locked)
            throw std::runtime_error("The password was changed on another computer. Write the new one into File, GitHub, Connection.");
        if (found.state == State::Foreign)
            throw std::runtime_error("The repository has the versions of another vault. Each vault needs a repository of its own.");
        const bool isPreferred = found.state == State::Newer || found.state == State::Both;
        if (isPreferred)
        {
            if (over == 0 || found.head.present().number != over)
                return std::nullopt;
        }
        else if (found.state == State::Same && !next)
            return found.known ? found.known : local_.base;
        if (found.state == State::Empty && !place.commit)
        {
            repository.begin(README, README_TEXT, "A vault of Tree MD");
            place = lookAt(repository);
        }
        if (!place.commit)
            throw std::runtime_error("The repository is still empty, though Tree MD has written into it. Try it again in a moment.");

        Head head = found.head;
        if (head.versions.empty())
            head.vault = local_.base.vault.empty() ? newUuid() : local_.base.vault;
        Version version;
        version.number = std::max(local_.base.number, head.versions.empty() ? 0 : head.present().number) + 1;
        version.branch = branchOf(version.number, now);
        version.computer = link.computer.name;
        version.time = now;
        version.contents = wholeContents(local_, cancelled);
        version.format = Store::FORMAT;
        version.key = account.key;

        // Every file is read once, and what is sent of it is read back.
        std::uint64_t done = 0;
        version.size = fs::file_size(database_);
        for (const auto& file : local_.files)
            version.size += file.size;
        const auto count = [&](std::uint64_t bytes) {
            done += bytes;
            if (progress)
                progress(std::min(done, 2 * version.size), 2 * version.size);
        };
        Parcel parcel(repository, key, head.versions.empty() || next ? std::vector<github::File>() : repository.files(head.present().commit));
        const auto pack = [&](const fs::path& file) {
            json pieces = json::array();
            readPieces(file, [&](std::string_view piece) {
                const auto [name, isFresh] = parcel.add(piece);
                pieces.push_back(name);
                count(isFresh ? piece.size() : 2 * piece.size());
            });
            return pieces;
        };
        json manifest = {{"database", {{"pieces", pack(database_)}}}, {"files", json::array()}};
        for (const auto& file : local_.files)
        {
            std::error_code error;
            const bool isReadOnly = (fs::status(file.path, error).permissions() & fs::perms::owner_write) == fs::perms::none;
            manifest["files"].push_back({{"note", file.note}, {"name", secrets::base64(file.name)}, {"readOnly", isReadOnly}, {"pieces", pack(file.path)}});
        }
        const std::string manifestText = written(manifest);
        parcel.addText(MANIFEST, secrets::seal(key, ownerOfManifest(head.vault, version.number), manifestText));
        version.commit = repository.addCommit("Version " + std::to_string(version.number), parcel.finish(), {});

        // It has to be there, whole, and open with the key.
        const auto hashes = hashesOf(repository.files(version.commit));
        const auto hashAt = [&](const std::string& path) {
            const auto at = hashes.find(path);
            if (at == hashes.end())
                throw std::runtime_error("GitHub did not store all files. The version before is still the present one; try it again.");
            return at->second;
        };
        if (openedManifest(repository, key, head.vault, version.number, hashAt(MANIFEST)) != manifestText)
            damaged("The new version");
        for (const auto& path : parcel.fresh())
            count(openedPiece(repository, key, path.substr(std::string_view(FILES).size()), hashAt(path)).size());

        // The branch comes first: what no branch leads to may be thrown away by GitHub.
        for (int later = 1; !repository.addBranch(version.branch, version.commit); ++later)
        {
            // Left of a sending in the same second that was cut off.
            if (later == 20)
                throw std::runtime_error("There is a branch " + version.branch + " already. Try it again in a moment.");
            version.branch = branchOf(version.number, now + later * 1000);
        }
        // If this throws, nobody knows about the branch, and the next sending removes it.
        for (int attempt = 1;; ++attempt)
        {
            Head made = head;
            if (isPreferred)
                made.versions.front().isKept = true;
            made.versions.insert(made.versions.begin(), version);
            std::size_t ordinary = 0;
            std::erase_if(made.versions, [&](const Version& each) { return !each.isKept && ++ordinary > MOST_VERSIONS; });
            std::erase_if(made.works, [&](const Work& each) { return each.computer.id == link.computer.id; });
            if (writeHead(repository, place, made, account, "Version " + std::to_string(version.number)))
            {
                clean(repository, made);
                return Base{made.vault, version.number, version.commit, local_.mark};
            }
            // Somebody has written the list since it was read. It may only tell that a computer has changes, or has none any more.
            const std::string before = head.versions.empty() ? "" : head.present().commit;
            place = lookAt(repository);
            const auto there = place.list ? openHead(*place.list, keyOf(link.account.key)) : std::nullopt;
            if (attempt == 5 || !there || before.empty() || there->vault != head.vault || there->present().commit != before)
            {
                repository.removeBranch(version.branch);
                return std::nullopt;
            }
            head = *there;
        }
    }

    // --- fetching ------------------------------------------------------------------------------------------------------------------

    Fetching::Fetching(const fs::path& parent, std::string vault, Version version, std::vector<Local::File> present)
        : workshop_(parent), vault_(std::move(vault)), version_(std::move(version)), present_(std::move(present))
    {
        if (version_.format > Store::FORMAT)
            throw std::runtime_error("Version " + std::to_string(version_.number) + " was sent by a newer version of Tree MD. Install that one here, too, and try it again. Nothing was changed.");
    }

    void Fetching::fetch(const Link& link, const WorkProgress& progress, const std::atomic<bool>& cancelled)
    {
        github::Repository repository(link.account.repository, link.account.token, link.ask, cancelled);
        const secrets::Key key = keyOf(version_.key);
        const auto hashes = hashesOf(repository.files(version_.commit));
        const auto hashAt = [&](const std::string& path) {
            const auto at = hashes.find(path);
            if (at == hashes.end())
                damaged("Version " + std::to_string(version_.number));
            return at->second;
        };
        const auto manifest = json::parse(openedManifest(repository, key, vault_, version_.number, hashAt(MANIFEST)), nullptr, false);
        if (!manifest.is_object() || !manifest.contains("database"))
            damaged("Version " + std::to_string(version_.number));

        std::uint64_t done = 0;
        const auto count = [&](std::uint64_t bytes) {
            done += bytes;
            if (progress)
                progress(std::min(done, version_.size), version_.size);
        };
        const auto unpack = [&](const json& pieces, const fs::path& target) {
            fs::create_directories(target.parent_path());
            std::ofstream out(target, std::ios::binary | std::ios::trunc);
            for (const auto& each : pieces)
            {
                const std::string name = each.is_string() ? each.get<std::string>() : std::string();
                const std::string piece = openedPiece(repository, key, name, hashAt(FILES + name));
                out.write(piece.data(), static_cast<std::streamsize>(piece.size()));
                count(piece.size());
            }
            out.close();
            if (!out || !platform::flushToDisk(target))
                throw std::runtime_error(target.string() + " cannot be written. The disk may be full.");
        };

        const fs::path database = workshop_.path() / Vault::DATABASE_FILE;
        unpack(listIn(manifest["database"], "pieces"), database);
        for (const auto& each : listIn(manifest, "files"))
        {
            Attached file{textIn(each, "note"), secrets::unBase64(textIn(each, "name")), flagIn(each, "readOnly"), false};
            if (!isUuid(file.note) || !isPlainName(file.name))
                damaged("Version " + std::to_string(version_.number));
            const json pieces = listIn(each, "pieces");
            const auto here = std::ranges::find_if(present_, [&](const Local::File& other) { return other.note == file.note && other.name == file.name; });
            if (here != present_.end())
            {
                json own = json::array();
                readPieces(here->path, [&](std::string_view piece) { own.push_back(nameOfPiece(key, piece)); });
                file.isPresent = own == pieces;
            }
            if (file.isPresent)
                count(here->size);
            else
                unpack(pieces, workshop_.path() / Vault::ATTACHMENTS_DIRECTORY / file.note / file.name);
            files_.push_back(std::move(file));
        }

        switch (Vault::look(workshop_.path()).kind)
        {
        case VaultState::Kind::Ready:
        case VaultState::Kind::Older: break;
        case VaultState::Kind::Newer: throw std::runtime_error("The version was sent by a newer version of Tree MD.");
        default: damaged("The database of version " + std::to_string(version_.number));
        }
        Database opened(database);
        auto sound = opened.query("PRAGMA integrity_check");
        if (!sound.step() || sound.text(0) != "ok")
            damaged("The database of version " + std::to_string(version_.number));
    }

    namespace
    {
        void setReadOnly(const fs::path& file, bool isReadOnly)
        {
            std::error_code ignored;
            fs::permissions(file, fs::perms::owner_write, (isReadOnly ? fs::perm_options::remove : fs::perm_options::add) | fs::perm_options::nofollow, ignored);
        }
        /// After a database was closed: what is beside it would be taken for a part of the one that comes into its place.
        void requireNoJournal(const fs::path& database)
        {
            for (const char* end : {"-wal", "-journal"})
            {
                fs::path beside = database;
                beside += end;
                std::error_code error;
                if (fs::exists(beside, error) && fs::file_size(beside, error) > 0)
                    throw std::runtime_error("Another program has the database of the vault open. Close it, and try it again.");
                fs::remove(beside, error);
            }
            fs::path shared = database;
            shared += "-shm";
            std::error_code ignored;
            fs::remove(shared, ignored);
        }
    }

    void Fetching::makeVault(const fs::path& directory, bool isConnected)
    {
        for (const auto& file : files_)
            setReadOnly(workshop_.path() / Vault::ATTACHMENTS_DIRECTORY / file.note / file.name, file.isReadOnly);
        fs::create_directories(workshop_.path() / Vault::ATTACHMENTS_DIRECTORY);
        {
            Store store(workshop_.path() / Vault::DATABASE_FILE);
            store.database().run("DELETE FROM setting WHERE key LIKE 'sync.%' OR key LIKE 'backup.%' OR key LIKE 'vault.%' OR key LIKE 'inbox.taken%'");
            if (isConnected)
                setBase(store, base(lookAt(store, workshop_.path() / Vault::ATTACHMENTS_DIRECTORY).mark));
        }
        requireNoJournal(workshop_.path() / Vault::DATABASE_FILE);
        fs::create_directories(directory.parent_path());
        if (!platform::moveFolder(workshop_.path(), directory))
            throw std::runtime_error(directory.string() + " is there now, and it is no empty folder. It was left as it is.");
    }

    Fetching::Copy Fetching::replace(const fs::path& vault, bool isKept, std::int64_t now)
    {
        const platform::FileLock lock(vault / "tree-md.lock");
        if (!lock.held())
            throw std::runtime_error("The vault is open in another window of Tree MD.");
        const fs::path database = vault / Vault::DATABASE_FILE, attachments = vault / Vault::ATTACHMENTS_DIRECTORY;

        // First a copy of all that is there.
        const fs::path copies = vault / "backups";
        try
        {
            // Something may have been written since the user was asked, such as by a request of a program.
            Store store(database);
            isKept = isKept || lookAt(store, attachments).isChanged();
        }
        catch (const std::exception& failure)
        {
            throw std::runtime_error(std::string("The vault cannot be read, so nothing was changed. ") + failure.what());
        }
        const std::string start = isKept ? "not-sent-" : "before-fetching-";
        fs::path copy = copies / (start + timeForName(now, true));
        for (int i = 2; fs::exists(copy); ++i)
            copy = copies / (start + timeForName(now, true) + "-" + std::to_string(i));
        fs::create_directories(copy);
        std::vector<std::pair<std::string, std::string>> settings;
        std::vector<Local::File> before;
        try
        {
            Store store(database);
            store.copyTo(copy / Vault::DATABASE_FILE);
            if (fs::exists(attachments))
                fs::copy(attachments, copy / Vault::ATTACHMENTS_DIRECTORY, fs::copy_options::recursive | fs::copy_options::skip_symlinks);
            before = lookAt(store, attachments).files;
            auto rows = store.database().query("SELECT key, value FROM setting");
            while (rows.step())
                if (isOwnSetting(rows.text(0)))
                    settings.emplace_back(rows.text(0), rows.text(1));
        }
        catch (const std::exception& failure)
        {
            removeAll(copy);
            throw std::runtime_error(std::string("The vault could not be copied before, so nothing was changed. ") + failure.what());
        }

        try
        {
            putInPlace(vault, settings, before);
        }
        catch (const std::exception& failure)
        {
            throw std::runtime_error(std::string(failure.what()) + "\n\nThe vault as it was before is in " + copy.string() + ".");
        }
        if (!isKept)
        {
            std::vector<fs::path> old;
            std::error_code error;
            for (fs::directory_iterator at(copies, error), end; !error && at != end; at.increment(error))
                if (startsWith(at->path().filename().string(), start) && at->is_directory())
                    old.push_back(at->path());
            std::ranges::sort(old, std::greater());
            for (std::size_t i = MOST_COPIES; i < old.size(); ++i)
                if (old[i] != copy)
                    removeAll(old[i]);
        }
        return {copy, isKept};
    }

    void Fetching::putInPlace(const fs::path& vault, const std::vector<std::pair<std::string, std::string>>& settings, const std::vector<Local::File>& before)
    {
        const fs::path database = vault / Vault::DATABASE_FILE, attachments = vault / Vault::ATTACHMENTS_DIRECTORY, next = workshop_.path() / Vault::DATABASE_FILE;
        // The files, and the database at last: it comes in one moment, and with it the vault knows its new version. If it ends
        // before that, the vault still has the old version, and is asked again.
        for (const auto& file : files_)
        {
            const fs::path folder = attachments / file.note, target = folder / file.name;
            std::error_code error;
            if (fs::is_symlink(fs::symlink_status(attachments, error)) || fs::is_symlink(fs::symlink_status(folder, error)))
                throw std::runtime_error(folder.string() + " is a symbolic link; files there are not changed.");
            if (!file.isPresent)
            {
                fs::create_directories(folder);
                removeFile(target);
                fs::rename(workshop_.path() / Vault::ATTACHMENTS_DIRECTORY / file.note / file.name, target);
            }
            setReadOnly(target, file.isReadOnly);
        }
        std::set<std::pair<std::string, std::string>> wanted;
        {
            Store store(next);
            Transaction transaction(store.database());
            std::vector<std::string> theirs;
            auto rows = store.database().query("SELECT key FROM setting");
            while (rows.step())
                if (isOwnSetting(rows.text(0)))
                    theirs.push_back(rows.text(0));
            for (const auto& key : theirs)
                store.database().run("DELETE FROM setting WHERE key = ?", key);
            for (const auto& [key, value] : settings)
                store.setSetting(key, value);
            transaction.commit();
            setBase(store, base(lookAt(store, attachments).mark));
            auto recorded = store.database().query("SELECT n.uuid, a.file_name FROM attachment a JOIN note n ON n.id = a.note_id");
            while (recorded.step())
                wanted.emplace(recorded.text(0), recorded.text(1));
        }
        requireNoJournal(next);
        requireNoJournal(database);
        if (!platform::flushToDisk(next))
            throw std::runtime_error("The database could not be written to the disk.");
        fs::rename(next, database);

        // What only the old one had. It is in the copy.
        for (const auto& file : before)
            if (!wanted.contains({file.note, file.name}))
            {
                removeFile(file.path);
                std::error_code ignored;
                fs::remove(file.path.parent_path(), ignored); // only if it is empty
            }
    }
}
