#include "treemd/core/sheet/SheetValue.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <vector>

#include "treemd/core/utils/Utils.hpp"

namespace treemd::core::sheet
{
    using namespace treemd::core::utils;
    namespace
    {
        using Shape = Value::Shape;

        bool isDigit(char c) { return c >= '0' && c <= '9'; }

        /// Takes a blank from the front of a text: " ", a blank that does not break, or a narrow one.
        bool takeBlank(std::string_view& text)
        {
            for (const std::string_view blank : {" ", "\u00a0", "\u202f"})
                if (text.starts_with(blank))
                {
                    text.remove_prefix(blank.size());
                    return true;
                }
            return false;
        }

        /// A number of up to @p most digits in front of a text.
        std::optional<int> takeDigits(std::string_view& text, std::size_t least, std::size_t most)
        {
            std::size_t count = 0;
            while (count < text.size() && isDigit(text[count]))
                ++count;
            if (count < least || count > most)
                return std::nullopt;
            int number = 0;
            for (const char c : text.substr(0, count))
                number = number * 10 + (c - '0');
            text.remove_prefix(count);
            return number;
        }

        bool take(std::string_view& text, char c)
        {
            if (text.empty() || text.front() != c)
                return false;
            text.remove_prefix(1);
            return true;
        }

        std::optional<double> takeDay(std::string_view& rest)
        {
            std::string_view text = rest;
            // 2026-12-27
            if (const auto year = takeDigits(text, 4, 4); year && take(text, '-'))
            {
                const auto month = takeDigits(text, 1, 2);
                if (!month || !take(text, '-'))
                    return std::nullopt;
                const auto day = takeDigits(text, 1, 2);
                if (!day)
                    return std::nullopt;
                rest = text;
                return serialOf({*year, *month, *day});
            }
            // 27.12.2026 or 27. 12. 2026
            text = rest;
            const auto day = takeDigits(text, 1, 2);
            if (!day || !take(text, '.'))
                return std::nullopt;
            (void)takeBlank(text);
            const auto month = takeDigits(text, 1, 2);
            if (!month || !take(text, '.'))
                return std::nullopt;
            (void)takeBlank(text);
            const auto year = takeDigits(text, 4, 4);
            if (!year)
                return std::nullopt;
            rest = text;
            return serialOf({*year, *month, *day});
        }

        /// 18:05 or 18:05:30, as a part of a day.
        std::optional<double> takeTime(std::string_view& rest)
        {
            std::string_view text = rest;
            const auto hour = takeDigits(text, 1, 2);
            if (!hour || *hour > 23 || !take(text, ':'))
                return std::nullopt;
            const auto minute = takeDigits(text, 2, 2);
            if (!minute || *minute > 59)
                return std::nullopt;
            int second = 0;
            if (take(text, ':'))
            {
                const auto read = takeDigits(text, 2, 2);
                if (!read || *read > 59)
                    return std::nullopt;
                second = *read;
            }
            rest = text;
            return (*hour * 3600 + *minute * 60 + second) / 86400.0;
        }

        std::optional<Value> dayOrTime(std::string_view text)
        {
            if (const auto day = takeDay(text))
            {
                if (text.empty())
                    return Value::of(*day, Shape::Day);
                if (!takeBlank(text) && !take(text, 'T'))
                    return std::nullopt;
                const auto time = takeTime(text);
                return time && text.empty() ? std::optional(Value::of(*day + *time, Shape::Moment)) : std::nullopt;
            }
            const auto time = takeTime(text);
            return time && text.empty() ? std::optional(Value::of(*time, Shape::Time)) : std::nullopt;
        }

        std::optional<Value> number(std::string_view text)
        {
            std::string digits;
            if (take(text, '-'))
                digits = "-";
            else
                (void)take(text, '+');
            // Groups of three digits may stand apart: 1 250 000.
            std::size_t group = 0;
            bool isGrouped = false;
            const std::size_t before = digits.size();
            while (!text.empty())
            {
                if (isDigit(text.front()))
                {
                    digits += text.front();
                    text.remove_prefix(1);
                    ++group;
                    continue;
                }
                std::string_view behind = text;
                if (!takeBlank(behind) || behind.empty() || !isDigit(behind.front()))
                    break;
                if (group == 0 || group > 3 || (isGrouped && group != 3))
                    return std::nullopt;
                isGrouped = true;
                group = 0;
                text = behind;
            }
            if (isGrouped && group != 3)
                return std::nullopt;
            bool hasDigits = digits.size() > before;
            if (!text.empty() && (text.front() == '.' || text.front() == ','))
            {
                text.remove_prefix(1);
                digits += '.';
                while (!text.empty() && isDigit(text.front()))
                {
                    digits += text.front();
                    text.remove_prefix(1);
                    hasDigits = true;
                }
                if (digits.back() == '.')
                    return std::nullopt; // "5." is the fifth of something
            }
            if (!hasDigits)
                return std::nullopt;
            if (!text.empty() && (text.front() == 'e' || text.front() == 'E') && !isGrouped)
            {
                std::string_view behind = text.substr(1);
                std::string exponent = "e";
                if (take(behind, '-'))
                    exponent += '-';
                else
                    (void)take(behind, '+');
                if (behind.empty() || !isDigit(behind.front()))
                    return std::nullopt;
                while (!behind.empty() && isDigit(behind.front()))
                {
                    exponent += behind.front();
                    behind.remove_prefix(1);
                }
                digits += exponent;
                text = behind;
            }
            std::string_view behind = text;
            (void)takeBlank(behind);
            const bool isPercent = behind == "%";
            if (!text.empty() && !isPercent)
                return std::nullopt;
            if (digits[before] == '.')
                digits.insert(before, "0");
            double value = 0;
            const auto read = std::from_chars(digits.data(), digits.data() + digits.size(), value);
            if (read.ec != std::errc() || read.ptr != digits.data() + digits.size() || !std::isfinite(value))
                return std::nullopt;
            return isPercent ? Value::of(value / 100, Shape::Percent) : Value::of(value);
        }

        std::string dayText(double serial)
        {
            const auto day = dayOf(serial);
            if (!day)
                return "#NUM!";
            char text[48];
            std::snprintf(text, sizeof text, "%04d-%02d-%02d", day->year, day->month, day->day);
            return text;
        }

        std::string timeText(double serial)
        {
            const int seconds = secondsOf(serial);
            char text[48];
            if (seconds % 60 == 0)
                std::snprintf(text, sizeof text, "%02d:%02d", seconds / 3600, seconds / 60 % 60);
            else
                std::snprintf(text, sizeof text, "%02d:%02d:%02d", seconds / 3600, seconds / 60 % 60, seconds % 60);
            return text;
        }

        constexpr std::chrono::sys_days BEGIN{std::chrono::year(1899) / 12 / 30};
    }

    std::string columnName(int column)
    {
        std::string name;
        for (int rest = column + 1; rest > 0; rest = (rest - 1) / 26)
            name.insert(name.begin(), static_cast<char>('A' + (rest - 1) % 26));
        return name;
    }

    std::optional<int> columnOf(std::string_view name)
    {
        if (name.empty() || name.size() > 3)
            return std::nullopt;
        int number = 0;
        for (const char c : name)
        {
            const char large = c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c;
            if (large < 'A' || large > 'Z')
                return std::nullopt;
            number = number * 26 + (large - 'A' + 1);
        }
        return number <= MOST_COLUMNS ? std::optional(number - 1) : std::nullopt;
    }

    std::string placeName(const Place& place) { return columnName(place.column) + std::to_string(place.row + 1); }

    Value Value::of(double number, Shape shape)
    {
        if (!std::isfinite(number))
            return error("#NUM!");
        Value value;
        value.kind = Kind::Number;
        value.number = number == 0 ? 0 : number; // no -0
        value.shape = shape;
        return value;
    }
    Value Value::of(std::string text)
    {
        Value value;
        value.kind = Kind::Text;
        value.text = std::move(text);
        return value;
    }
    Value Value::truth(bool isTrue)
    {
        Value value;
        value.kind = Kind::Boolean;
        value.number = isTrue ? 1 : 0;
        return value;
    }
    Value Value::error(const char* name)
    {
        Value value;
        value.kind = Kind::Error;
        value.text = name;
        return value;
    }

    std::string Value::shown() const
    {
        switch (kind)
        {
        case Kind::Empty: return {};
        case Kind::Text:
        case Kind::Error: return text;
        case Kind::Boolean: return number != 0 ? "TRUE" : "FALSE";
        case Kind::Number: break;
        }
        switch (shape)
        {
        case Shape::Plain: return numberText(number);
        case Shape::Percent: return numberText(number * 100) + " %";
        case Shape::Day: return dayText(number);
        case Shape::Time: return timeText(number);
        case Shape::Moment: return dayText(std::floor(number + 0.5 / 86400)) + " " + timeText(number);
        }
        return {};
    }

    Value valueOf(std::string_view typed)
    {
        if (typed.empty())
            return {};
        if (typed.front() == '\'')
            return Value::of(std::string(typed.substr(1)));
        const std::string text = trim(typed);
        if (text.empty())
            return Value::of(std::string(typed));
        const char first = text.front();
        if (isDigit(first) || first == '-' || first == '+' || first == '.' || first == ',')
        {
            if (auto found = dayOrTime(text))
                return *found;
            if (auto found = number(text))
                return *found;
        }
        else if (text.size() <= 5)
        {
            const std::string folded = foldCase(text);
            if (folded == "true" || folded == "false")
                return Value::truth(folded == "true");
        }
        return Value::of(std::string(typed));
    }

    std::string shownText(const std::string& typed) { return !typed.empty() && typed.front() == '\'' ? typed.substr(1) : typed; }

    std::string onOneLine(std::string text)
    {
        std::ranges::replace(text, '\n', ' ');
        return text;
    }

    std::string numberText(double number)
    {
        char text[64];
        std::snprintf(text, sizeof text, "%.15G", number == 0 ? 0.0 : number);
        std::string result = text;
        std::ranges::replace(result, ',', '.'); // whatever the language of the system
        return result;
    }

    std::optional<double> serialOf(const Day& day)
    {
        const std::chrono::year_month_day date{std::chrono::year(day.year), std::chrono::month(static_cast<unsigned>(day.month)), std::chrono::day(static_cast<unsigned>(day.day))};
        if (day.year < 1 || day.year > 9999 || day.month < 1 || day.day < 1 || !date.ok())
            return std::nullopt;
        return static_cast<double>((std::chrono::sys_days(date) - BEGIN).count());
    }

    std::optional<Day> dayOf(double serial)
    {
        if (!(serial > -700'000 && serial < 3'000'000))
            return std::nullopt;
        const std::chrono::year_month_day date{BEGIN + std::chrono::days(static_cast<int>(std::floor(serial)))};
        const Day day{static_cast<int>(date.year()), static_cast<int>(static_cast<unsigned>(date.month())), static_cast<int>(static_cast<unsigned>(date.day()))};
        return day.year >= 1 && day.year <= 9999 ? std::optional(day) : std::nullopt;
    }

    int secondsOf(double serial)
    {
        const auto seconds = static_cast<int>(std::floor((serial - std::floor(serial)) * 86400 + 0.5));
        return seconds % 86400;
    }

    int compareForOrder(const Value& a, const Value& b)
    {
        const auto rank = [](const Value& value) {
            switch (value.kind)
            {
            case Value::Kind::Number: return 0;
            case Value::Kind::Text: return 1;
            case Value::Kind::Boolean: return 2;
            case Value::Kind::Error: return 3;
            case Value::Kind::Empty: break;
            }
            return 4;
        };
        if (rank(a) != rank(b))
            return rank(a) - rank(b);
        if (a.kind == Value::Kind::Number || a.kind == Value::Kind::Boolean)
            return a.number < b.number ? -1 : a.number > b.number ? 1 : 0;
        const std::string first = searchKey(a.text), second = searchKey(b.text);
        return first == second ? a.text.compare(b.text) : first.compare(second);
    }
}
