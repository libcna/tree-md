#include "treemd/core/EmojiText.hpp"

#include <algorithm>
#include <array>
#include <utility>

#include "treemd/core/utils/Utils.hpp"

namespace treemd::core
{
    namespace
    {
        constexpr char32_t JOINER = 0x200D, EMOJI_STYLE = 0xFE0F, TEXT_STYLE = 0xFE0E, KEYCAP = 0x20E3;

        /// Signs that are shown as emoji without being asked (Emoji_Presentation of Unicode); blocks that have nearly
        /// nothing else are taken as a whole.
        bool isEmoji(char32_t c)
        {
            static constexpr std::array<std::pair<char32_t, char32_t>, 46> ranges{{
                {0x231A, 0x231B},   {0x23E9, 0x23EC},   {0x23F0, 0x23F0},   {0x23F3, 0x23F3},   {0x25FD, 0x25FE},   {0x2614, 0x2615},   {0x2648, 0x2653},   {0x267F, 0x267F},
                {0x2693, 0x2693},   {0x26A1, 0x26A1},   {0x26AA, 0x26AB},   {0x26BD, 0x26BE},   {0x26C4, 0x26C5},   {0x26CE, 0x26CE},   {0x26D4, 0x26D4},   {0x26EA, 0x26EA},
                {0x26F2, 0x26F3},   {0x26F5, 0x26F5},   {0x26FA, 0x26FA},   {0x26FD, 0x26FD},   {0x2705, 0x2705},   {0x270A, 0x270B},   {0x2728, 0x2728},   {0x274C, 0x274C},
                {0x274E, 0x274E},   {0x2753, 0x2755},   {0x2757, 0x2757},   {0x2795, 0x2797},   {0x27B0, 0x27B0},   {0x27BF, 0x27BF},   {0x2B1B, 0x2B1C},   {0x2B50, 0x2B50},
                {0x2B55, 0x2B55},   {0x1F004, 0x1F004}, {0x1F0CF, 0x1F0CF}, {0x1F18E, 0x1F18E}, {0x1F191, 0x1F19A}, {0x1F201, 0x1F201}, {0x1F21A, 0x1F21A}, {0x1F22F, 0x1F22F},
                {0x1F232, 0x1F236}, {0x1F238, 0x1F23A}, {0x1F250, 0x1F251}, {0x1F300, 0x1F64F}, {0x1F680, 0x1F6FF}, {0x1F7E0, 0x1FAFF},
            }};
            return std::ranges::any_of(ranges, [c](const auto& range) { return c >= range.first && c <= range.second; });
        }
        bool isFlagLetter(char32_t c) { return c >= 0x1F1E6 && c <= 0x1F1FF; }
        bool isSkin(char32_t c) { return c >= 0x1F3FB && c <= 0x1F3FF; }
        bool isTag(char32_t c) { return c >= 0xE0020 && c <= 0xE007F; }
        bool hasKeycap(char32_t c) { return (c >= '0' && c <= '9') || c == '#' || c == '*'; }
    }

    std::vector<TextPiece> splitEmoji(std::string_view text)
    {
        std::vector<char32_t> chars;
        std::vector<std::size_t> places;
        for (std::size_t at = 0; at < text.size();)
        {
            const auto length = static_cast<std::size_t>(utils::utf8Length(text, at));
            const auto byte = static_cast<unsigned char>(text[at]);
            char32_t code = length == 1 ? byte : byte & (0xFFu >> (length + 1));
            for (std::size_t i = 1; i < length; ++i)
                code = (code << 6) | (static_cast<unsigned char>(text[at + i]) & 0x3Fu);
            chars.push_back(code);
            places.push_back(at);
            at += length;
        }
        places.push_back(text.size());
        const auto at = [&](std::size_t i) { return i < chars.size() ? chars[i] : U'\0'; };

        /// The end of the emoji that starts at @p i; @p i itself if there is none.
        const auto emojiEnd = [&](std::size_t i) {
            if (hasKeycap(at(i)))
            {
                const std::size_t next = at(i + 1) == EMOJI_STYLE ? i + 2 : i + 1;
                return at(next) == KEYCAP ? next + 1 : i;
            }
            if (isFlagLetter(at(i)))
                return isFlagLetter(at(i + 1)) ? i + 2 : i;
            std::size_t end = i;
            while (true)
            {
                if (at(end + 1) == TEXT_STYLE || !(isEmoji(at(end)) || (at(end) >= 0xA9 && at(end + 1) == EMOJI_STYLE) || (end > i && at(end) >= 0x2600 && at(end) < 0x2800)))
                    return end > i ? end - 1 : i; // a joiner with nothing behind it does not belong to the emoji
                ++end;
                if (at(end) == EMOJI_STYLE)
                    ++end;
                if (isSkin(at(end)))
                    ++end;
                while (isTag(at(end)))
                    ++end;
                if (at(end) != JOINER)
                    return end;
                ++end;
            }
        };

        std::vector<TextPiece> pieces;
        std::size_t letters = 0;
        const auto add = [&](std::size_t from, std::size_t to, bool emoji) {
            if (to > from)
                pieces.push_back({std::string(text.substr(places[from], places[to] - places[from])), emoji});
        };
        for (std::size_t i = 0; i < chars.size();)
        {
            const std::size_t end = emojiEnd(i);
            if (end == i)
            {
                ++i;
                continue;
            }
            add(letters, i, false);
            add(i, end, true);
            i = letters = end;
        }
        add(letters, chars.size(), false);
        return pieces;
    }
}
