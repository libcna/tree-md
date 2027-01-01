#include "treemd/core/Platform.hpp"
#include "treemd/core/utils/Utils.hpp"

#include <array>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <random>

namespace treemd::core::utils
{
    const char* appVersion() { return TREEMD_VERSION; }
    using namespace treemd::core::utils;

    namespace
    {
        /// Reads the code point at @p at and moves @p at behind it. A broken sequence gives its first byte.
        char32_t decode(std::string_view text, std::size_t& at)
        {
            const auto byte = static_cast<unsigned char>(text[at]);
            const int length = utf8Length(text, at);
            if (length == 1)
            {
                ++at;
                return byte;
            }
            char32_t code = byte & (0xFF >> (length + 1));
            for (int i = 1; i < length; ++i)
                code = (code << 6) | (static_cast<unsigned char>(text[at + static_cast<std::size_t>(i)]) & 0x3F);
            at += static_cast<std::size_t>(length);
            return code;
        }

        void encode(char32_t code, std::string& out)
        {
            if (code < 0x80)
                out += static_cast<char>(code);
            else if (code < 0x800)
            {
                out += static_cast<char>(0xC0 | (code >> 6));
                out += static_cast<char>(0x80 | (code & 0x3F));
            }
            else if (code < 0x10000)
            {
                out += static_cast<char>(0xE0 | (code >> 12));
                out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
                out += static_cast<char>(0x80 | (code & 0x3F));
            }
            else
            {
                out += static_cast<char>(0xF0 | (code >> 18));
                out += static_cast<char>(0x80 | ((code >> 12) & 0x3F));
                out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
                out += static_cast<char>(0x80 | (code & 0x3F));
            }
        }

        char32_t lower(char32_t c)
        {
            if (c < 0x80)
                return c >= 'A' && c <= 'Z' ? c + 32 : c;
            if (c >= 0xC0 && c <= 0xDE && c != 0xD7)
                return c + 32;
            if (c == 0x130 || c == 0x131) // the Turkish i with and without a dot are no pair
                return c;
            if ((c >= 0x100 && c <= 0x137) || (c >= 0x14A && c <= 0x177))
                return c % 2 == 0 ? c + 1 : c;
            if ((c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E))
                return c % 2 == 1 ? c + 1 : c;
            if (c == 0x178)
                return 0xFF;
            if (c >= 0x391 && c <= 0x3A9 && c != 0x3A2) // Greek
                return c + 32;
            if (c >= 0x410 && c <= 0x42F) // Cyrillic
                return c + 32;
            if (c >= 0x400 && c <= 0x40F)
                return c + 80;
            return c;
        }

        /// The letter without its diacritic, for lower case letters of Latin-1 and Latin Extended-A.
        char32_t base(char32_t c)
        {
            if (c < 0xE0 || c > 0x17F)
                return c;
            if (c <= 0xFF)
            {
                // 0xE0 to 0xFF; 0 where the letter has no base letter (æ, ð, ÷, þ).
                static constexpr char table[33] = "aaaaaa\0ceeeeiiii\0nooooo\0ouuuuy\0y";
                const char letter = table[c - 0xE0];
                return letter != 0 ? static_cast<char32_t>(letter) : c;
            }
            struct Range
            {
                char32_t last;
                char letter;
            };
            static constexpr std::array<Range, 22> ranges{{{0x105, 'a'}, {0x10D, 'c'}, {0x111, 'd'}, {0x11B, 'e'}, {0x123, 'g'}, {0x127, 'h'}, {0x131, 'i'}, {0x133, 0},
                                                           {0x135, 'j'}, {0x138, 'k'}, {0x142, 'l'}, {0x14B, 'n'}, {0x151, 'o'}, {0x153, 0},   {0x159, 'r'}, {0x161, 's'},
                                                           {0x167, 't'}, {0x173, 'u'}, {0x175, 'w'}, {0x178, 'y'}, {0x17E, 'z'}, {0x17F, 's'}}};
            for (const auto& range : ranges)
                if (c <= range.last)
                    return range.letter != 0 ? static_cast<char32_t>(range.letter) : c;
            return c;
        }

        template <typename Map>
        std::string mapped(std::string_view text, Map map)
        {
            std::string out;
            out.reserve(text.size());
            for (std::size_t at = 0; at < text.size();)
                encode(map(decode(text, at)), out);
            return out;
        }

        bool isSpace(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v'; }
    }

    std::string newUuid()
    {
        static thread_local std::mt19937_64 engine{[] {
            std::random_device device;
            std::seed_seq seed{device(), device(), device(), device(), static_cast<unsigned>(nowMillis())};
            return std::mt19937_64(seed);
        }()};
        std::array<unsigned char, 16> bytes{};
        for (std::size_t i = 0; i < 16; i += 8)
        {
            std::uint64_t value = engine();
            for (std::size_t j = 0; j < 8; ++j, value >>= 8)
                bytes[i + j] = static_cast<unsigned char>(value & 0xFF);
        }
        bytes[6] = static_cast<unsigned char>((bytes[6] & 0x0F) | 0x40); // version 4
        bytes[8] = static_cast<unsigned char>((bytes[8] & 0x3F) | 0x80); // variant 1
        static constexpr char digits[] = "0123456789abcdef";
        std::string out;
        out.reserve(36);
        for (std::size_t i = 0; i < 16; ++i)
        {
            if (i == 4 || i == 6 || i == 8 || i == 10)
                out += '-';
            out += digits[bytes[i] >> 4];
            out += digits[bytes[i] & 0x0F];
        }
        return out;
    }

    bool isUuid(std::string_view text)
    {
        if (text.size() != 36)
            return false;
        for (std::size_t i = 0; i < 36; ++i)
        {
            const char c = text[i];
            if (i == 8 || i == 13 || i == 18 || i == 23)
            {
                if (c != '-')
                    return false;
            }
            else if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')))
                return false;
        }
        return true;
    }

    std::int64_t nowMillis() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count(); }

    std::string formatTime(std::int64_t millis)
    {
        const std::time_t seconds = static_cast<std::time_t>(millis / 1000);
        const std::tm local = platform::localTime(seconds);
        char buffer[32];
        std::strftime(buffer, sizeof buffer, "%Y-%m-%d %H:%M", &local);
        return buffer;
    }

    std::string trim(std::string_view text)
    {
        std::size_t first = 0, last = text.size();
        while (first < last && isSpace(text[first]))
            ++first;
        while (last > first && isSpace(text[last - 1]))
            --last;
        return std::string(text.substr(first, last - first));
    }

    std::vector<std::string> split(std::string_view text, char separator)
    {
        std::vector<std::string> parts;
        std::size_t start = 0;
        while (true)
        {
            const auto at = text.find(separator, start);
            if (at == std::string_view::npos)
            {
                parts.emplace_back(text.substr(start));
                return parts;
            }
            parts.emplace_back(text.substr(start, at - start));
            start = at + 1;
        }
    }

    std::string join(const std::vector<std::string>& parts, std::string_view separator)
    {
        std::string out;
        for (std::size_t i = 0; i < parts.size(); ++i)
        {
            if (i > 0)
                out += separator;
            out += parts[i];
        }
        return out;
    }

    bool startsWith(std::string_view text, std::string_view prefix) { return text.substr(0, prefix.size()) == prefix; }

    std::string foldCase(std::string_view text) { return mapped(text, lower); }

    std::string searchKey(std::string_view text)
    {
        return mapped(text, [](char32_t c) { return base(lower(c)); });
    }

    int utf8Length(std::string_view text, std::size_t at)
    {
        const auto byte = static_cast<unsigned char>(text[at]);
        int length = byte < 0x80 ? 1 : (byte >> 5) == 0x6 ? 2 : (byte >> 4) == 0xE ? 3 : (byte >> 3) == 0x1E ? 4 : 1;
        if (at + static_cast<std::size_t>(length) > text.size())
            return 1;
        for (int i = 1; i < length; ++i)
            if ((static_cast<unsigned char>(text[at + static_cast<std::size_t>(i)]) & 0xC0) != 0x80)
                return 1;
        return length;
    }

    int countWords(std::string_view text)
    {
        int words = 0;
        bool inside = false;
        for (const char c : text)
        {
            if (isSpace(c))
                inside = false;
            else if (!inside)
            {
                inside = true;
                ++words;
            }
        }
        return words;
    }

    int countCharacters(std::string_view text)
    {
        int count = 0;
        for (const char c : text)
            if ((static_cast<unsigned char>(c) & 0xC0) != 0x80)
                ++count;
        return count;
    }

    std::string percentDecoded(std::string_view text)
    {
        const auto digit = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; };
        std::string out;
        for (std::size_t i = 0; i < text.size(); ++i)
        {
            if (text[i] == '%' && i + 2 < text.size() && digit(text[i + 1]) >= 0 && digit(text[i + 2]) >= 0)
            {
                out += static_cast<char>(digit(text[i + 1]) * 16 + digit(text[i + 2]));
                i += 2;
            }
            else
                out += text[i];
        }
        return out;
    }

    std::string sanitizeFileName(std::string_view name)
    {
#if defined(_WIN32)
        constexpr bool WINDOWS = true;
#else
        constexpr bool WINDOWS = false;
#endif
        std::string out;
        for (const char c : name)
        {
            const auto byte = static_cast<unsigned char>(c);
            if (byte < 0x20 || byte == 0x7F || c == '/' || c == '\\' || (WINDOWS && std::string_view(":*?\"<>").find(c) != std::string_view::npos))
                out += '_'; // ":" would even write into a hidden part of another file there
            else
                out += c == '[' ? '(' : c == ']' ? ')' : c == '|' ? '-' : c;
        }
        out = trim(out);
        while (!out.empty() && out.front() == '.')
            out.erase(out.begin());
        while (WINDOWS && !out.empty() && out.back() == '.')
            out.pop_back();
        if (out.empty())
            out = "file";
        if (out.size() > 200) // keep the extension of a very long name
        {
            const auto dot = out.rfind('.');
            const std::string extension = dot != std::string::npos && out.size() - dot <= 16 ? out.substr(dot) : std::string();
            std::size_t cut = 200 - extension.size();
            while (cut > 0 && (static_cast<unsigned char>(out[cut]) & 0xC0) == 0x80)
                --cut;
            out = out.substr(0, cut) + extension;
        }
        return out;
    }

    std::string formatSize(std::int64_t bytes)
    {
        char buffer[32];
        if (bytes < 1024)
            std::snprintf(buffer, sizeof buffer, "%lld B", static_cast<long long>(bytes));
        else if (bytes < 1024 * 1024)
            std::snprintf(buffer, sizeof buffer, "%.0f kB", static_cast<double>(bytes) / 1024.0);
        else if (bytes < 1024LL * 1024 * 1024)
            std::snprintf(buffer, sizeof buffer, "%.1f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
        else
            std::snprintf(buffer, sizeof buffer, "%.2f GB", static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0));
        return buffer;
    }
}
