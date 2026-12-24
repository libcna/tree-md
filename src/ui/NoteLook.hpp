#pragma once

#include "core/EmojiText.hpp"
#include "ui/Ui.hpp"

namespace treemd::ui
{
    /// The colours that are offered for notes: their names and values.
    [[nodiscard]] const std::vector<std::pair<std::string, std::string>>& noteColors();
    /// "#rrggbb" for such a text or for a name.
    [[nodiscard]] std::optional<std::string> noteColor(const std::string& text);
    /// Whether a text can be the icon of a note: one emoji, or one or two letters.
    [[nodiscard]] bool isNoteIcon(const std::string& text);
    /// What the tree shows before the title: a dot in the colour, and the icon. nullptr if there is neither.
    [[nodiscard]] NodePtr noteMark(const std::string& icon, const std::string& color);
}
