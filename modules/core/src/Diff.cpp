#include "treemd/core/Diff.hpp"

#include <algorithm>
#include <cstdint>

#include "treemd/core/utils/Utils.hpp"

namespace treemd::core
{
    using namespace treemd::core::utils;

    std::vector<DiffLine> diffLines(std::string_view before, std::string_view after)
    {
        const auto linesOf = [](std::string_view text) { return text.empty() ? std::vector<std::string>{} : split(text, '\n'); };
        const auto a = linesOf(before), b = linesOf(after);
        std::size_t head = 0, tail = 0;
        while (head < a.size() && head < b.size() && a[head] == b[head])
            ++head;
        while (tail < a.size() - head && tail < b.size() - head && a[a.size() - 1 - tail] == b[b.size() - 1 - tail])
            ++tail;

        using Kind = DiffLine::Kind;
        std::vector<DiffLine> result;
        for (std::size_t i = 0; i < head; ++i)
            result.push_back({Kind::Same, a[i]});
        const std::size_t rows = a.size() - head - tail, columns = b.size() - head - tail;
        if (rows * columns <= 4'000'000)
        {
            // The longest common subsequence: length[i][j] is that of what follows line i of the old and j of the new text.
            std::vector<std::uint32_t> length((rows + 1) * (columns + 1), 0);
            const auto at = [&](std::size_t i, std::size_t j) -> std::uint32_t& { return length[i * (columns + 1) + j]; };
            for (std::size_t i = rows; i-- > 0;)
                for (std::size_t j = columns; j-- > 0;)
                    at(i, j) = a[head + i] == b[head + j] ? at(i + 1, j + 1) + 1 : std::max(at(i + 1, j), at(i, j + 1));
            std::size_t i = 0, j = 0;
            while (i < rows || j < columns)
            {
                if (i < rows && j < columns && a[head + i] == b[head + j])
                {
                    result.push_back({Kind::Same, a[head + i]});
                    ++i;
                    ++j;
                }
                else if (i < rows && (j == columns || at(i + 1, j) >= at(i, j + 1)))
                    result.push_back({Kind::Removed, a[head + i++]});
                else
                    result.push_back({Kind::Added, b[head + j++]});
            }
        }
        else
        {
            for (std::size_t i = 0; i < rows; ++i)
                result.push_back({Kind::Removed, a[head + i]});
            for (std::size_t j = 0; j < columns; ++j)
                result.push_back({Kind::Added, b[head + j]});
        }
        for (std::size_t i = a.size() - tail; i < a.size(); ++i)
            result.push_back({Kind::Same, a[i]});
        return result;
    }
}
