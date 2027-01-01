#include "treemd/core/TableText.hpp"

#include <algorithm>
#include <array>
#include <cstdint>

#include "treemd/core/HtmlToMarkdown.hpp"
#include "treemd/core/TableEdit.hpp"
#include "treemd/core/utils/Utils.hpp"

namespace treemd::core::table
{
    using namespace treemd::core::utils;
    namespace
    {
        void append(std::string& out, std::uint32_t code)
        {
            const auto byte = [&out](std::uint32_t value) { out += static_cast<char>(static_cast<unsigned char>(value)); };
            if (code < 0x80)
                byte(code);
            else if (code < 0x800)
            {
                byte(0xC0 | code >> 6);
                byte(0x80 | (code & 63));
            }
            else if (code < 0x10000)
            {
                byte(0xE0 | code >> 12);
                byte(0x80 | (code >> 6 & 63));
                byte(0x80 | (code & 63));
            }
            else
            {
                byte(0xF0 | code >> 18);
                byte(0x80 | (code >> 12 & 63));
                byte(0x80 | (code >> 6 & 63));
                byte(0x80 | (code & 63));
            }
        }

        std::string fromUtf16(std::string_view bytes, bool littleEnd)
        {
            const auto unit = [&](std::size_t at) {
                const auto first = static_cast<unsigned char>(bytes[at]), second = static_cast<unsigned char>(bytes[at + 1]);
                return static_cast<std::uint32_t>(littleEnd ? first | second << 8 : first << 8 | second);
            };
            std::string out;
            for (std::size_t at = 0; at + 1 < bytes.size(); at += 2)
            {
                std::uint32_t code = unit(at);
                if (code >= 0xD800 && code < 0xDC00 && at + 3 < bytes.size() && unit(at + 2) >= 0xDC00 && unit(at + 2) < 0xE000)
                {
                    code = 0x10000 + ((code - 0xD800) << 10) + (unit(at + 2) - 0xDC00);
                    at += 2;
                }
                append(out, code >= 0xD800 && code < 0xE000 ? 0xFFFD : code);
            }
            return out;
        }

        bool isUtf8(std::string_view bytes)
        {
            for (std::size_t at = 0; at < bytes.size();)
            {
                const auto first = static_cast<unsigned char>(bytes[at]);
                const std::size_t length = first < 0x80 ? 1 : first >= 0xC2 && first < 0xE0 ? 2 : first >= 0xE0 && first < 0xF0 ? 3 : first >= 0xF0 && first < 0xF5 ? 4 : 0;
                if (length == 0 || at + length > bytes.size())
                    return false;
                for (std::size_t i = 1; i < length; ++i)
                    if ((static_cast<unsigned char>(bytes[at + i]) & 0xC0) != 0x80)
                        return false;
                at += length;
            }
            return true;
        }

        /// The rows for one separator.
        Rows split(std::string_view text, char separator)
        {
            Rows rows(1);
            std::string cell;
            bool quoted = false, wasQuoted = false;
            const auto endCell = [&] {
                rows.back().push_back(wasQuoted ? cell : trim(cell));
                cell.clear();
                wasQuoted = false;
            };
            for (std::size_t i = 0; i < text.size(); ++i)
            {
                const char c = text[i];
                if (quoted)
                {
                    if (c != '"')
                        cell += c;
                    else if (i + 1 < text.size() && text[i + 1] == '"')
                        cell += text[++i];
                    else
                        quoted = false;
                }
                else if (c == '"' && trim(cell).empty() && !wasQuoted)
                {
                    cell.clear();
                    quoted = wasQuoted = true;
                }
                else if (c == separator)
                    endCell();
                else if (c == '\n' || c == '\r')
                {
                    if (c == '\r' && i + 1 < text.size() && text[i + 1] == '\n')
                        ++i;
                    endCell();
                    rows.emplace_back();
                }
                else
                    cell += c;
            }
            endCell();
            while (!rows.empty() && std::ranges::all_of(rows.back(), [](const std::string& each) { return trim(each).empty(); }))
                rows.pop_back();
            return rows;
        }

        /// How well a separator fits: the number of columns if most rows have the same, else little.
        double fitness(const Rows& rows)
        {
            if (rows.empty() || rows.front().size() < 2)
                return 0;
            const std::size_t columns = rows.front().size();
            const auto same = std::ranges::count_if(rows, [columns](const auto& row) { return row.size() == columns; });
            const double part = static_cast<double>(same) / static_cast<double>(rows.size());
            return part * part * (1 + static_cast<double>(std::min<std::size_t>(columns, 20)) / 100);
        }
    }

    Rows readCsv(std::string_view text)
    {
        Rows best = split(text, '\t');
        double quality = fitness(best);
        for (const char separator : {';', ',', '|'})
        {
            Rows rows = split(text, separator);
            if (const double next = fitness(rows); next > quality)
            {
                best = std::move(rows);
                quality = next;
            }
        }
        std::size_t columns = 0;
        for (const auto& row : best)
            columns = std::max(columns, row.size());
        for (auto& row : best)
            row.resize(columns);
        return best;
    }

    std::optional<Rows> ofTabs(std::string_view text)
    {
        if (text.find('\t') == std::string_view::npos)
            return std::nullopt;
        Rows rows = split(text, '\t');
        if (rows.size() < 2 || rows.front().size() < 2 || std::ranges::any_of(rows, [&](const auto& row) { return row.size() != rows.front().size(); }) ||
            std::ranges::all_of(rows, [](const auto& row) { return row.front().empty(); }))
            return std::nullopt;
        return rows;
    }

    Rows literal(Rows rows)
    {
        for (auto& row : rows)
            for (auto& cell : row)
                cell = html::literal(cell, false, true);
        return rows;
    }

    std::string toMarkdown(const Rows& rows)
    {
        std::size_t columns = 0;
        for (const auto& row : rows)
            columns = std::max(columns, row.size());
        if (columns == 0)
            return {};
        std::string out;
        const auto write = [&out, columns](const std::vector<std::string>& row) {
            for (std::size_t i = 0; i < columns; ++i)
            {
                out += "| ";
                if (i < row.size())
                    out += row[i];
                out += ' ';
            }
            out += "|\n";
        };
        write(rows.front());
        write(std::vector<std::string>(columns, "---"));
        for (std::size_t i = 1; i < rows.size(); ++i)
            write(rows[i]);
        if (const auto change = edit::editTable(out, 2, edit::TableAction::Align))
            out.replace(static_cast<std::size_t>(change->start), static_cast<std::size_t>(change->end - change->start), change->replacement);
        return out;
    }

    std::string decoded(std::string_view bytes)
    {
        if (startsWith(bytes, "\xEF\xBB\xBF"))
            return std::string(bytes.substr(3));
        if (startsWith(bytes, "\xFF\xFE") || startsWith(bytes, "\xFE\xFF"))
            return fromUtf16(bytes.substr(2), bytes[0] == '\xFF');
        if (isUtf8(bytes))
            return std::string(bytes);
        static constexpr std::array<std::uint16_t, 128> LETTERS{
            0x20AC, 0xFFFD, 0x201A, 0xFFFD, 0x201E, 0x2026, 0x2020, 0x2021, 0xFFFD, 0x2030, 0x0160, 0x2039, 0x015A, 0x0164, 0x017D, 0x0179, 0xFFFD, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022,
            0x2013, 0x2014, 0xFFFD, 0x2122, 0x0161, 0x203A, 0x015B, 0x0165, 0x017E, 0x017A, 0x00A0, 0x02C7, 0x02D8, 0x0141, 0x00A4, 0x0104, 0x00A6, 0x00A7, 0x00A8, 0x00A9, 0x015E, 0x00AB,
            0x00AC, 0x00AD, 0x00AE, 0x017B, 0x00B0, 0x00B1, 0x02DB, 0x0142, 0x00B4, 0x00B5, 0x00B6, 0x00B7, 0x00B8, 0x0105, 0x015F, 0x00BB, 0x013D, 0x02DD, 0x013E, 0x017C, 0x0154, 0x00C1,
            0x00C2, 0x0102, 0x00C4, 0x0139, 0x0106, 0x00C7, 0x010C, 0x00C9, 0x0118, 0x00CB, 0x011A, 0x00CD, 0x00CE, 0x010E, 0x0110, 0x0143, 0x0147, 0x00D3, 0x00D4, 0x0150, 0x00D6, 0x00D7,
            0x0158, 0x016E, 0x00DA, 0x0170, 0x00DC, 0x00DD, 0x0162, 0x00DF, 0x0155, 0x00E1, 0x00E2, 0x0103, 0x00E4, 0x013A, 0x0107, 0x00E7, 0x010D, 0x00E9, 0x0119, 0x00EB, 0x011B, 0x00ED,
            0x00EE, 0x010F, 0x0111, 0x0144, 0x0148, 0x00F3, 0x00F4, 0x0151, 0x00F6, 0x00F7, 0x0159, 0x016F, 0x00FA, 0x0171, 0x00FC, 0x00FD, 0x0163, 0x02D9};
        std::string out;
        for (const char c : bytes)
        {
            const auto byte = static_cast<unsigned char>(c);
            append(out, byte < 0x80 ? byte : LETTERS[byte - 0x80U]);
        }
        return out;
    }
}
