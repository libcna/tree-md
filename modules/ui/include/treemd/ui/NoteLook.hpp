#pragma once

#include "treemd/core/EmojiText.hpp"
#include "treemd/ui/Ui.hpp"

namespace treemd::ui
{
    /// The colours that are offered for notes: their names and values.
    [[nodiscard]] const std::vector<std::pair<std::string, std::string>>& noteColors();
    /// "#rrggbb" for such a text or for a name.
    [[nodiscard]] std::optional<std::string> noteColor(const std::string& text);
    /// Whether a text can be the icon of a note: one emoji, or one or two letters.
    [[nodiscard]] bool isNoteIcon(const std::string& text);
    /// What the tree shows before the title: a dot in the colour, and the icon. How wide that is; 0 if there is neither.
    [[nodiscard]] int noteMarkWidth(const std::string& icon, const std::string& color, const QFont& font);
    void paintNoteMark(QPainter& painter, const QRect& box, const std::string& icon, const std::string& color);
}
