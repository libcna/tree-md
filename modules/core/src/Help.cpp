#include "treemd/core/Help.hpp"

#include <algorithm>
#include <map>

#include "treemd/core/utils/Utils.hpp"
#include "treemd/core/WikiLink.hpp"

namespace treemd::core
{
    using namespace treemd::core::utils;
    std::optional<Tree> helpTree(Store& store)
    {
        for (const auto& tree : store.trees())
            if (foldCase(tree.name) == foldCase(HELP_TREE))
                return tree;
        return std::nullopt;
    }

    Id writeHelp(Vault& vault)
    {
        Store& store = vault.store();
        std::vector<std::string> removed;
        Transaction transaction(store.database());
        const auto before = helpTree(store);
        const Tree tree = store.createTree(HELP_TREE);

        // All notes first, as they link to each other. By identifier: the user may have notes with the same titles.
        std::map<std::string, std::string> links;
        std::vector<Id> notes, above;
        for (const auto& page : helpPages())
        {
            above.resize(static_cast<std::size_t>(page.level));
            const NoteInfo note = store.createNote(tree.id, above.empty() ? std::nullopt : std::optional(above.back()), page.title);
            above.push_back(note.id);
            notes.push_back(note.id);
            links[page.title] = note.uuid;
        }
        for (std::size_t i = 0; i < notes.size(); ++i)
        {
            const HelpPage& page = helpPages()[i];
            const std::string text(page.text);
            std::string linked;
            std::size_t from = 0;
            for (const auto& link : scanWikiLinks(text))
                if (const auto target = links.find(link.target); target != links.end())
                {
                    linked += text.substr(from, link.begin - from) + formatWikiLink(target->second, link.text());
                    from = link.end;
                }
            const Store::HistoryPause pause(store, notes[i]);
            store.setContent(notes[i], linked + text.substr(from));
            if (page.icon[0] != '\0')
                store.setProperty(notes[i], "icon", page.icon);
        }
        store.setExpanded(notes.front(), true);
        if (before)
        {
            // Last, as the numbers of what is gone may be given anew: a tab must not show another note all at once.
            store.moveTree(tree.id, before->position);
            // Sheets are always the user's own: the help has none.
            store.database().run("UPDATE sheet SET tree_id = ? WHERE tree_id = ?", tree.id, before->id);
            removed = store.deleteTree(before->id);
        }
        transaction.commit();
        vault.removeFiles(removed); // only now: before, everything could still have stayed as it was
        return notes.front();
    }
}
