#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace treemd::core
{
    struct DiffLine
    {
        enum class Kind
        {
            Same,
            Removed, ///< only in the old text
            Added    ///< only in the new text
        };
        Kind kind = Kind::Same;
        std::string text;
        friend bool operator==(const DiffLine&, const DiffLine&) = default;
    };

    /// What has to be removed and added, line by line, to make the new text out of the old one. As few lines as possible,
    /// unless the texts are so long and so different that finding them would take too long.
    [[nodiscard]] std::vector<DiffLine> diffLines(std::string_view before, std::string_view after);
}
