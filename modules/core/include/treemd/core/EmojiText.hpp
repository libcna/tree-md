#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace treemd::core
{
    /// A part of a text: letters, or one emoji with everything that belongs to it, such as the colour of the skin, the
    /// members of a family or the two letters of a flag.
    struct TextPiece
    {
        std::string text;
        bool emoji = false;
        friend bool operator==(const TextPiece&, const TextPiece&) = default;
    };

    /// Signs such as ❤ and ☺ are emoji only when the text asks for it (U+FE0F behind them), as Unicode says.
    [[nodiscard]] std::vector<TextPiece> splitEmoji(std::string_view text);
}
