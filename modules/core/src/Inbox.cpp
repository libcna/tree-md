#include "treemd/core/Inbox.hpp"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <map>
#include <optional>
#include <set>

#include "treemd/core/Platform.hpp"
#include "treemd/core/utils/Utils.hpp"

namespace treemd::core
{
    using namespace treemd::core::utils;
    namespace
    {
        /// The files that are notes already but are still there: "<name>:<mark of the text>", with "/" between them.
        constexpr const char* TAKEN = "inbox.taken";
        constexpr int LONGEST_TITLE = 80;

        /// Tells one text from another one that has come into the same file since.
        std::string markOf(std::string_view text)
        {
            std::uint64_t hash = 14695981039346656037ULL; // FNV-1a
            for (const char c : text)
                hash = (hash ^ static_cast<unsigned char>(c)) * 1099511628211ULL;
            return std::to_string(text.size()) + "-" + std::to_string(hash);
        }

        std::optional<std::string> readFile(const std::filesystem::path& file)
        {
            std::ifstream in(file, std::ios::binary);
            if (!in.is_open())
                return std::nullopt;
            std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            return in.bad() ? std::nullopt : std::optional(std::move(text));
        }

        /// Whether the file was changed in this last time. One from the future comes from a clock that was wrong.
        bool isFresh(const std::filesystem::path& file, std::chrono::seconds time)
        {
            std::error_code error;
            const auto age = std::filesystem::file_time_type::clock::now() - std::filesystem::last_write_time(file, error);
            return error || (age < time && age > -time);
        }

        /// Whether leaveForInbox() has made the file: it gets its name when it is whole. "<milliseconds>-<uuid>.txt"
        bool isOurs(const std::string& name)
        {
            const auto dash = name.find('-');
            return dash != std::string::npos && dash > 0 && name.find_first_not_of("0123456789") == dash && name.ends_with(".txt") && isUuid(std::string_view(name).substr(dash + 1, name.size() - dash - 1 - 4));
        }

        /// Whether another program may still be at work on the file: it has it open, or it has just written a part of it and
        /// opens it again for the next one. Only that wait is spared for our files: whoever has one open is waited for.
        bool isUnfinished(const std::filesystem::path& file)
        {
            return platform::isBeingWritten(file) || (!isOurs(file.filename().string()) && isFresh(file, std::chrono::seconds(5)));
        }

        std::filesystem::path folderOf(const std::filesystem::path& vault) { return vault / "inbox"; }

        /// UTF-8 with line breaks as here. What is no UTF-8 becomes "?"; another program may have written anything.
        std::string cleaned(const std::string& text)
        {
            std::string result;
            for (std::size_t at = 0; at < text.size();)
            {
                const auto byte = static_cast<unsigned char>(text[at]);
                const std::size_t length = byte < 0x80 ? 1 : byte >= 0xC2 && byte < 0xE0 ? 2 : (byte & 0xF0) == 0xE0 ? 3 : byte >= 0xF0 && byte < 0xF5 ? 4 : 0;
                bool right = length > 0 && at + length <= text.size() && byte != 0;
                for (std::size_t i = 1; right && i < length; ++i)
                    right = (static_cast<unsigned char>(text[at + i]) & 0xC0) == 0x80;
                if (!right)
                {
                    result += '?';
                    ++at;
                }
                else
                {
                    if (text[at] != '\r')
                        result.append(text, at, length);
                    at += length;
                }
            }
            return result;
        }
    }

    std::optional<NoteInfo> inboxParent(Store& store)
    {
        const std::string known = store.setting("inbox.parent");
        auto parent = known.empty() ? std::nullopt : store.infoByUuid(known);
        return parent && !parent->deleted ? parent : std::nullopt;
    }

    Id addToInbox(Vault& vault, Id treeId, const std::string& given)
    {
        Store& store = vault.store();
        const std::string text = trim(cleaned(given));
        if (text.empty())
            throw ModelError("There is no text.");
        const std::string line = trim(text.substr(0, text.find('\n')));
        // The marks of a heading or a list say nothing in a title.
        std::string title = trim(line.substr(std::min(line.find_first_not_of("#-*> "), line.size())));
        std::size_t end = 0;
        for (int letters = 0; end < title.size() && letters < LONGEST_TITLE; ++letters)
            end += static_cast<std::size_t>(utf8Length(title, end));
        const bool cut = end < title.size();
        if (cut)
            title = trim(title.substr(0, end)) + "…";

        Transaction transaction(store.database());
        auto parent = inboxParent(store);
        if (!parent)
        {
            const auto trees = store.trees();
            if (std::ranges::none_of(trees, [&](const Tree& each) { return each.id == treeId; }))
                treeId = trees.empty() ? store.createTree("Notes").id : trees.front().id;
            parent = store.createNote(treeId, std::nullopt, "Inbox");
            store.setSetting("inbox.parent", parent->uuid);
        }
        // An idea is not refused because somebody has protected the Inbox: it stands at the top of the tree then.
        const Id id = store.createNote(parent->treeId, parent->isProtected ? std::nullopt : std::optional(parent->id), title, 0).id;
        if (cut || text != title)
            store.setContent(id, text);
        if (!parent->isProtected)
            store.setExpanded(parent->id, true);
        transaction.commit();
        return id;
    }

    void leaveForInbox(const std::filesystem::path& vaultDirectory, const std::string& text)
    {
        if (trim(text).empty())
            throw std::runtime_error("There is no text.");
        if (text.size() > MOST_INBOX_BYTES)
            throw std::runtime_error("The text is longer than " + formatSize(static_cast<std::int64_t>(MOST_INBOX_BYTES)) + ", which is too much for a note.");
        if (!Vault::exists(vaultDirectory))
            throw std::runtime_error("There is no vault in " + vaultDirectory.string() + ".");
        const auto folder = folderOf(vaultDirectory);
        std::filesystem::create_directories(folder);
        // Whole or not at all: the program that has the vault open looks for files that end so.
        const std::string name = std::to_string(nowMillis()) + "-" + newUuid();
        const auto part = folder / (name + ".part");
        {
            std::ofstream out(part, std::ios::binary);
            out << text;
            out.close();
            if (!out || !platform::flushToDisk(part))
                throw std::runtime_error("The file " + part.string() + " cannot be written.");
        }
        std::filesystem::rename(part, folder / (name + ".txt"));
    }

    TakenIdeas takeInbox(Vault& vault, Id treeId)
    {
        TakenIdeas result;
        const auto tell = [&result](const std::string& problem) {
            if (result.problem.empty())
                result.problem = problem;
        };
        std::vector<std::filesystem::path> files;
        std::set<std::string> present;
        std::error_code error;
        const auto folder = folderOf(vault.directory());
        std::filesystem::directory_iterator at(folder, error);
        for (const std::filesystem::directory_iterator end; !error && at != end; at.increment(error))
        {
            present.insert(at->path().filename().string());
            std::error_code unknown;
            if (at->path().extension() != ".txt" || at->symlink_status(unknown).type() != std::filesystem::file_type::regular)
                continue;
            if (const auto size = at->file_size(unknown); unknown)
                tell("The file " + at->path().string() + " cannot be read.");
            else if (size > MOST_INBOX_BYTES)
                tell("The file " + at->path().string() + " is too long for a note and stays there.");
            else
                files.push_back(at->path());
        }
        const bool isWhole = !error;
        if (error && error != std::errc::no_such_file_or_directory)
            tell("The folder " + folder.string() + " cannot be read: " + error.message());
        std::ranges::sort(files); // by the time in their names

        Store& store = vault.store();
        const std::string before = store.setting(TAKEN);
        std::map<std::string, std::string> taken; // from the name to the mark
        for (const auto& each : split(before, '/'))
            if (const auto colon = each.rfind(':'); colon != std::string::npos)
                // Only who has seen the whole folder knows that a file is gone: it may be a disk that is away for a while.
                if (const std::string name = each.substr(0, colon); !isWhole || present.contains(name))
                    taken[name] = each.substr(colon + 1);
        const auto written = [&taken] {
            std::vector<std::string> all;
            for (const auto& [name, mark] : taken)
                all.push_back(name + ":" + mark);
            return join(all, "/");
        };
        for (const auto& file : files)
        {
            const std::string name = file.filename().string();
            if (isUnfinished(file))
            {
                if (!isFresh(file, std::chrono::minutes(1)))
                    tell("The file " + file.string() + " is open in another program and comes into the Inbox when it is closed.");
                continue;
            }
            const auto text = readFile(file);
            if (!text)
            {
                tell("The file " + file.string() + " cannot be read.");
                continue;
            }
            const std::string mark = markOf(*text);
            if (const auto known = taken.find(name); known == taken.end() || known->second != mark)
            {
                if (trim(*text).empty())
                {
                    if (isFresh(file, std::chrono::minutes(1)))
                        continue; // somebody may be about to write into it
                }
                else
                {
                    // Both or none: whatever happens to the file or the program now, there is one note.
                    Transaction transaction(store.database());
                    const Id id = addToInbox(vault, treeId, *text);
                    taken[name] = mark;
                    store.setSetting(TAKEN, written());
                    transaction.commit();
                    result.notes.push_back(id);
                }
            }
            if (isUnfinished(file) || readFile(file) != text)
                continue; // it was written to meanwhile, and comes in the next time with its new text
            if (std::filesystem::remove(file, error); error)
                tell("The file " + file.string() + " is in the vault as a note but cannot be removed: " + error.message());
            else
                taken.erase(name);
        }
        if (const std::string after = written(); after != before || !result.notes.empty())
            store.setSetting(TAKEN, after);
        return result;
    }
}
