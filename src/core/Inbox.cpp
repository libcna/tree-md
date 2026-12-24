#include "core/Inbox.hpp"

#include <algorithm>
#include <fstream>

#include "core/Platform.hpp"
#include "core/Util.hpp"

namespace treemd
{
    namespace
    {
        /// The names of files that are notes already but are still there, with "/" between them.
        constexpr const char* TAKEN = "inbox.taken";
        constexpr int LONGEST_TITLE = 80;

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
        std::optional<NoteInfo> parent;
        if (const std::string known = store.setting("inbox.parent"); !known.empty())
            parent = store.infoByUuid(known);
        if (!parent || parent->deleted)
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
        std::error_code error;
        for (std::filesystem::directory_iterator at(folderOf(vault.directory()), error), end; !error && at != end; at.increment(error))
        {
            std::error_code unknown;
            if (at->path().extension() != ".txt" || at->symlink_status(unknown).type() != std::filesystem::file_type::regular)
                continue;
            if (const auto size = at->file_size(unknown); unknown || size > MOST_INBOX_BYTES)
                tell("The file " + at->path().string() + " is too long for a note and stays there.");
            else
                files.push_back(at->path());
        }
        std::ranges::sort(files); // by the time in their names

        Store& store = vault.store();
        const std::string before = store.setting(TAKEN);
        std::vector<std::string> taken;
        for (const auto& name : split(before, '/'))
            if (std::ranges::any_of(files, [&](const auto& file) { return file.filename().string() == name; }))
                taken.push_back(name);
        for (const auto& file : files)
        {
            const std::string name = file.filename().string();
            if (std::ranges::find(taken, name) == taken.end())
            {
                std::ifstream in(file, std::ios::binary);
                const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
                if (in.bad() || !in.is_open())
                {
                    tell("The file " + file.string() + " cannot be read.");
                    continue;
                }
                in.close();
                if (!trim(text).empty())
                {
                    // Both or none: whatever happens to the file or the program now, there is one note.
                    Transaction transaction(store.database());
                    const Id id = addToInbox(vault, treeId, text);
                    taken.push_back(name);
                    store.setSetting(TAKEN, join(taken, "/"));
                    transaction.commit();
                    result.notes.push_back(id);
                }
            }
            if (std::filesystem::remove(file, error); error)
                tell("The file " + file.string() + " is in the vault as a note but cannot be removed: " + error.message());
            else
                std::erase(taken, name);
        }
        if (const std::string after = join(taken, "/"); after != before || !result.notes.empty())
            store.setSetting(TAKEN, after);
        return result;
    }
}
