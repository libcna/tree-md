#pragma once

#include <optional>
#include <string_view>
#include <vector>

#include "treemd/core/Vault.hpp"

/// The help is a tree of notes in the vault of the user, where it can be read, searched and linked like all others.
namespace treemd::core
{
    inline constexpr const char* HELP_TREE = "Tree MD";

    /// The tree of this name, if there is one. It may be one that the user has made for something else.
    [[nodiscard]] std::optional<Tree> helpTree(Store& store);
    /// Makes the tree and returns its first note. A tree of this name is replaced: all its notes are removed for good, also those
    /// that the user has added; its sheets stay. The new one takes its place in the list. All or nothing: throws ModelError if one of the notes
    /// is protected.
    Id writeHelp(Vault& vault);

    /// A note of the help. "[[Title]]" in its text means another one of them.
    struct HelpPage
    {
        int level; ///< 0 for a root, 1 for a note below the last one of level 0, and so on
        const char* title;
        const char* icon;
        std::string_view text;
    };
    [[nodiscard]] const std::vector<HelpPage>& helpPages();
}
