#include "core/Query.hpp"

#include <algorithm>
#include <charconv>
#include <ctime>
#include <limits>

#include "core/Platform.hpp"
#include "core/Util.hpp"

namespace treemd
{
    namespace
    {
        constexpr std::int64_t DAY = 24LL * 60 * 60 * 1000;

        std::optional<int> number(std::string_view text)
        {
            int value = 0;
            const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
            return !text.empty() && result.ec == std::errc() && result.ptr == text.data() + text.size() && value >= 0 ? std::optional(value) : std::nullopt;
        }

        /// The beginning of a day in local time; the 13th month is the first of the next year, and so on.
        std::int64_t beginOf(int year, int month, int day)
        {
            std::tm time{};
            time.tm_year = year - 1900;
            time.tm_mon = month - 1;
            time.tm_mday = day;
            time.tm_isdst = -1;
            return static_cast<std::int64_t>(std::mktime(&time)) * 1000;
        }

        /// A year, a month or a day.
        std::optional<std::pair<std::int64_t, std::int64_t>> period(const std::string& text)
        {
            const auto parts = split(text, '-');
            if (parts.empty() || parts.size() > 3 || parts[0].size() != 4)
                return std::nullopt;
            std::vector<int> numbers;
            for (const auto& part : parts)
            {
                const auto value = number(part);
                if (!value || (numbers.empty() ? *value < 1970 || *value > 2999 : part.size() > 2 || *value < 1))
                    return std::nullopt;
                numbers.push_back(*value);
            }
            if ((numbers.size() > 1 && numbers[1] > 12) || (numbers.size() > 2 && numbers[2] > 31))
                return std::nullopt;
            if (numbers.size() == 1)
                return std::pair(beginOf(numbers[0], 1, 1), beginOf(numbers[0] + 1, 1, 1));
            if (numbers.size() == 2)
                return std::pair(beginOf(numbers[0], numbers[1], 1), beginOf(numbers[0], numbers[1] + 1, 1));
            return std::pair(beginOf(numbers[0], numbers[1], numbers[2]), beginOf(numbers[0], numbers[1], numbers[2] + 1));
        }

        /// "name:value" as a condition, if it is one.
        std::optional<Query::Condition> condition(const std::string& name, const std::string& value, const std::function<bool(const std::string&)>& isProperty, std::int64_t now)
        {
            using Kind = Query::Condition::Kind;
            Query::Condition result;
            const std::string key = foldCase(name);
            if (key == "tag")
            {
                result.value = foldCase(tagName(value));
                return result.value.empty() ? std::nullopt : std::optional(result);
            }
            if (key == "changed" || key == "created")
            {
                const auto range = timeRange(value, now);
                if (range)
                {
                    result.kind = key == "changed" ? Kind::Changed : Kind::Created;
                    std::tie(result.from, result.to) = *range;
                    return result;
                }
            }
            if ((key == "tree" || key == "source") && !value.empty())
            {
                result.kind = key == "tree" ? Kind::Tree : Kind::Source;
                result.value = searchKey(value);
                return result;
            }
            if (key == "is")
            {
                const std::string what = foldCase(value);
                if (what == "favourite" || what == "favorite" || what == "protected" || what == "encrypted")
                {
                    result.kind = what == "protected" ? Kind::Protected : what == "encrypted" ? Kind::Encrypted : Kind::Favorite;
                    return result;
                }
            }
            if (!value.empty() && value.front() != ':' && isProperty && isProperty(key))
            {
                result.kind = Kind::Property;
                result.name = key;
                result.prefix = value.back() == '*';
                result.value = searchKey(result.prefix ? value.substr(0, value.size() - 1) : value);
                return result;
            }
            return std::nullopt;
        }
    }

    std::string tagName(const std::string& name)
    {
        std::string text = trim(name);
        while (!text.empty() && text.front() == '#')
            text.erase(text.begin());
        return trim(text);
    }

    bool Query::asksForTime() const
    {
        return std::ranges::any_of(conditions, [](const Condition& each) { return each.kind == Condition::Kind::Changed || each.kind == Condition::Kind::Created; });
    }

    std::optional<std::pair<std::int64_t, std::int64_t>> timeRange(const std::string& text, std::int64_t now)
    {
        constexpr std::int64_t FOREVER = std::numeric_limits<std::int64_t>::max();
        const std::string wanted = foldCase(trim(text));
        if (wanted.empty())
            return std::nullopt;
        if (wanted == "today" || wanted == "yesterday")
        {
            const std::tm day = platform::localTime(static_cast<std::time_t>(now / 1000));
            const int back = wanted == "today" ? 0 : 1;
            return std::pair(beginOf(day.tm_year + 1900, day.tm_mon + 1, day.tm_mday - back), beginOf(day.tm_year + 1900, day.tm_mon + 1, day.tm_mday - back + 1));
        }
        if (const char unit = wanted.back(); unit == 'd' || unit == 'w' || unit == 'm' || unit == 'y')
        {
            const auto count = number(std::string_view(wanted).substr(0, wanted.size() - 1));
            if (!count || *count > 100000)
                return std::nullopt;
            return std::pair(now - *count * (unit == 'd' ? DAY : unit == 'w' ? 7 * DAY : unit == 'm' ? 30 * DAY : 365 * DAY), FOREVER);
        }
        const std::size_t sign = wanted[0] != '<' && wanted[0] != '>' ? 0 : wanted.size() > 1 && wanted[1] == '=' ? 2 : 1;
        const auto range = period(trim(wanted.substr(sign)));
        if (!range || sign == 0)
            return range;
        const bool with = sign == 2;
        return wanted[0] == '<' ? std::pair(std::int64_t{0}, with ? range->second : range->first) : std::pair(with ? range->first : range->second, FOREVER);
    }

    Query parseQuery(const std::string& text, const std::function<bool(const std::string&)>& isProperty, std::int64_t now)
    {
        Query result;
        const auto blank = [](char c) { return c == ' ' || c == '\t' || c == '\n'; };
        // From a quote to the next one, or to the end; @p at then stands behind it.
        const auto quoted = [&text](std::size_t& at) {
            const auto close = text.find('"', at + 1);
            const std::string inside = text.substr(at + 1, close == std::string::npos ? std::string::npos : close - at - 1);
            at = close == std::string::npos ? text.size() : close + 1;
            return inside;
        };
        for (std::size_t at = 0; at < text.size();)
        {
            if (blank(text[at]))
            {
                ++at;
                continue;
            }
            if (text[at] == '"')
            {
                if (const std::string phrase = quoted(at); !trim(phrase).empty())
                    result.terms.push_back({phrase, true});
                continue;
            }
            const std::size_t begin = at;
            const bool negated = text[at] == '-';
            std::size_t end = at;
            while (end < text.size() && !blank(text[end]) && text[end] != ':')
                ++end;
            if (end < text.size() && text[end] == ':' && end > at + (negated ? 1 : 0))
            {
                const std::string name = text.substr(at + (negated ? 1 : 0), end - at - (negated ? 1 : 0));
                std::size_t next = end + 1;
                std::string value;
                if (next < text.size() && text[next] == '"')
                    value = quoted(next);
                else
                    while (next < text.size() && !blank(text[next]))
                        value += text[next++];
                if (auto found = condition(name, trim(value), isProperty, now))
                {
                    found->negated = negated;
                    result.conditions.push_back(std::move(*found));
                    at = next;
                    continue;
                }
                if (foldCase(name) == "tag") // that is being typed
                {
                    at = next;
                    continue;
                }
            }
            while (at < text.size() && !blank(text[at]))
                ++at;
            result.terms.push_back({text.substr(begin, at - begin), false});
        }
        return result;
    }
}
