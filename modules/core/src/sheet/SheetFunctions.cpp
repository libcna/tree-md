#include "treemd/core/sheet/SheetEvaluation.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <ctime>
#include <numbers>
#include <unordered_map>

#include "treemd/core/utils/Utils.hpp"

namespace treemd::core::sheet
{
    using namespace treemd::core::utils;
    namespace
    {
        using Shape = Value::Shape;
        using Args = const Arguments&;

        /// The way of writing that all of some numbers have, else the plain one.
        class CommonShape
        {
        public:
            void add(const Value& value)
            {
                shape_ = isFirst_ || shape_ == value.shape ? value.shape : Shape::Plain;
                isFirst_ = false;
            }
            [[nodiscard]] Shape get() const { return shape_; }

        private:
            Shape shape_ = Shape::Plain;
            bool isFirst_ = true;
        };

        struct Numbers
        {
            std::vector<double> all;
            CommonShape shape;
        };
        void addNumbers(Args args, int index, Numbers& numbers)
        {
            if (!args.has(index))
                return;
            args.each(index, [&](const Value& value, bool isCell) {
                if (isCell && !value.isNumber())
                    return; // texts between the numbers do not matter
                numbers.all.push_back(numberOf(value));
                numbers.shape.add(value);
            });
        }
        Numbers numbersOf(Args args, int from = 0)
        {
            Numbers numbers;
            for (int i = from; i < args.count(); ++i)
                addNumbers(args, i, numbers);
            return numbers;
        }
        Numbers numbersIn(Args args, int index)
        {
            Numbers numbers;
            addNumbers(args, index, numbers);
            return numbers;
        }

        double sumOf(const std::vector<double>& numbers)
        {
            double sum = 0, rest = 0; // what gets lost, by Kahan and Neumaier
            for (const double each : numbers)
            {
                const double next = sum + each;
                rest += std::abs(sum) >= std::abs(each) ? (sum - next) + each : (each - next) + sum;
                sum = next;
            }
            return std::isfinite(sum) ? sum + rest : sum;
        }
        double meanOf(const std::vector<double>& numbers)
        {
            if (numbers.empty())
                throw Fault{"#DIV/0!"};
            return sumOf(numbers) / static_cast<double>(numbers.size());
        }
        double varianceOf(const std::vector<double>& numbers, int missing)
        {
            const auto count = static_cast<double>(numbers.size()) - missing;
            if (count <= 0)
                throw Fault{"#DIV/0!"};
            const double mean = meanOf(numbers);
            std::vector<double> squares;
            for (const double each : numbers)
                squares.push_back((each - mean) * (each - mean));
            return sumOf(squares) / count;
        }

        /// The number as the user sees it, with 15 digits: 1.005 * 100 is 100.5 and not a bit less.
        double tidy(double number) { return std::isfinite(number) ? valueOf(numberText(number)).number : number; }
        enum class Direction
        {
            Nearest,
            Up, ///< away from 0
            Down
        };
        Value rounded(Args args, Direction direction)
        {
            const Value value = args.value(0);
            const double number = numberOf(value);
            const int digits = std::clamp(args.integer(1, 0), -300, 300);
            const double factor = std::pow(10, std::abs(digits)), scaled = tidy(digits >= 0 ? number * factor : number / factor);
            if (!std::isfinite(scaled))
                return Value::of(number, value.shape);
            const double whole = direction == Direction::Nearest ? std::round(scaled) : direction == Direction::Down ? std::trunc(scaled) : std::copysign(std::ceil(std::abs(scaled)), scaled);
            return Value::of(digits >= 0 ? whole / factor : whole * factor, value.shape == Shape::Percent ? Shape::Percent : Shape::Plain);
        }

        Value stepped(Args args, bool isUp)
        {
            const double number = args.number(0), step = std::abs(args.number(1, 1));
            if (step == 0)
                return Value::of(0.0);
            const double count = tidy(number / step);
            return Value::of(tidy((isUp ? std::ceil(count) : std::floor(count)) * step));
        }

        Value ofOne(Args args, double (*what)(double)) { return Value::of(what(args.number(0))); }

        // --- conditions -----------------------------------------------------------------------------------------------

        /// Whether a text fits a pattern with ? for a character and * for any number of them; ~ takes the meaning from both.
        bool fits(std::string_view text, std::string_view pattern)
        {
            std::size_t t = 0, p = 0, star = std::string_view::npos, from = 0;
            while (t < text.size())
            {
                if (p < pattern.size() && pattern[p] == '*')
                {
                    star = p++;
                    from = t;
                    continue;
                }
                if (p < pattern.size() && pattern[p] == '?')
                {
                    t += static_cast<std::size_t>(utf8Length(text, t));
                    ++p;
                    continue;
                }
                const std::size_t at = p + 1 < pattern.size() && pattern[p] == '~' ? p + 1 : p;
                if (at < pattern.size() && pattern[at] == text[t])
                {
                    ++t;
                    p = at + 1;
                    continue;
                }
                if (star == std::string_view::npos)
                    return false;
                p = star + 1;
                t = from += static_cast<std::size_t>(utf8Length(text, from));
            }
            while (p < pattern.size() && pattern[p] == '*')
                ++p;
            return p == pattern.size();
        }

        /// What COUNTIF looks for: 5, ">=5", "apple", "a*", "<>".
        class Criterion
        {
        public:
            explicit Criterion(const Value& value) : wanted_(value)
            {
                if (!value.isText())
                    return;
                std::string text = value.text;
                for (const std::string_view sign : {"<>", "<=", ">=", "<", ">", "="})
                    if (text.starts_with(sign))
                    {
                        sign_ = sign;
                        text.erase(0, sign.size());
                        break;
                    }
                wanted_ = valueOf(text);
                if (wanted_.isText())
                    wanted_.text = foldCase(wanted_.text);
            }
            [[nodiscard]] bool operator()(const Value& value) const
            {
                if (sign_.empty() || sign_ == "=")
                    return isEqual(value);
                if (sign_ == "<>")
                    return !isEqual(value);
                if (value.kind != wanted_.kind)
                    return false;
                const int order = compare(value, wanted_);
                return sign_ == "<" ? order < 0 : sign_ == ">" ? order > 0 : sign_ == "<=" ? order <= 0 : order >= 0;
            }

        private:
            [[nodiscard]] bool isEqual(const Value& value) const
            {
                if (wanted_.isEmpty())
                    return value.isEmpty() || (value.isText() && value.text.empty());
                if (wanted_.isText())
                    return value.isText() && fits(foldCase(value.text), wanted_.text);
                return value.kind == wanted_.kind && nearlyEqual(value.number, wanted_.number);
            }
            std::string sign_;
            Value wanted_;
        };

        /// The places in areas of the same size whose values fit all pairs of an area and a criterion from @p from on.
        template <typename Action>
        void eachFitting(Args args, int from, Action action)
        {
            std::vector<std::pair<Area, Criterion>> conditions;
            for (int i = from; i + 1 < args.count(); i += 2)
                conditions.emplace_back(args.area(i), Criterion(args.value(i + 1)));
            if ((args.count() - from) % 2 != 0)
                throw Fault{"#VALUE!"};
            const Area& first = conditions.front().first;
            for (const auto& [area, criterion] : conditions)
                if (area.height() != first.height() || area.width() != first.width())
                    throw Fault{"#VALUE!"};
            for (int row = 0; row < first.height(); ++row)
                for (int column = 0; column < first.width(); ++column)
                    if (std::ranges::all_of(conditions, [&](const auto& each) { return each.second(args.at(each.first, row, column)); }))
                        action(row, column);
        }

        Numbers fittingNumbers(Args args, const Area& of, int from)
        {
            Numbers numbers;
            eachFitting(args, from, [&](int row, int column) {
                const Value& value = args.at(of, row, column);
                if (value.isError())
                    throw Fault{"#VALUE!"};
                if (!value.isNumber())
                    return;
                numbers.all.push_back(value.number);
                numbers.shape.add(value);
            });
            return numbers;
        }
        /// SUMIF(where; criterion; [what]): the pair comes first here.
        Numbers numbersIf(Args args)
        {
            Area where = args.area(0), what = args.count() > 2 ? args.area(2) : where;
            const Criterion criterion(args.value(1));
            Numbers numbers;
            for (int row = 0; row < where.height(); ++row)
                for (int column = 0; column < where.width(); ++column)
                    if (criterion(args.at(where, row, column)))
                        if (const Value& value = args.at(what, row, column); value.isNumber())
                        {
                            numbers.all.push_back(value.number);
                            numbers.shape.add(value);
                        }
            return numbers;
        }

        // --- looking up -----------------------------------------------------------------------------------------------

        Value cellOf(Args args, const Area& area, int row, int column)
        {
            if (row < 0 || column < 0 || row >= area.height() || column >= area.width())
                throw Fault{"#REF!"};
            return args.at(area, row, column);
        }
        /// The place of a value in a row or a column, from 0. With @p isSorted that of the last one that is not greater.
        std::optional<int> placeIn(Args args, const Value& wanted, const Area& area, bool isAlongRow, int order)
        {
            const int count = isAlongRow ? area.width() : area.height();
            const auto at = [&](int i) -> const Value& { return isAlongRow ? args.at(area, 0, i) : args.at(area, i, 0); };
            if (order == 0)
            {
                const bool isPattern = wanted.isText() && wanted.text.find_first_of("*?~") != std::string::npos;
                const std::string pattern = isPattern ? foldCase(wanted.text) : std::string();
                for (int i = 0; i < count; ++i)
                    if (const Value& value = at(i); value.kind == wanted.kind && (isPattern ? fits(foldCase(value.text), pattern) : compare(value, wanted) == 0))
                        return i;
                return std::nullopt;
            }
            std::optional<int> best;
            for (int i = 0; i < count; ++i)
            {
                const Value& value = at(i);
                if (value.kind != wanted.kind)
                    continue; // such as the heading
                if (const int difference = compare(value, wanted); order > 0 ? difference > 0 : difference < 0)
                    break;
                best = i;
            }
            return best;
        }
        Value lookUp(Args args, bool isAlongRow)
        {
            const Value wanted = args.value(0);
            const Area area = args.area(1);
            const int index = args.integer(2) - 1;
            const bool isSorted = args.has(3) ? args.truth(3) : args.count() < 4;
            if (index < 0)
                throw Fault{"#VALUE!"};
            const auto found = placeIn(args, wanted, area, isAlongRow, isSorted ? 1 : 0);
            if (!found)
                throw Fault{"#N/A"};
            return isAlongRow ? cellOf(args, area, index, *found) : cellOf(args, area, *found, index);
        }

        // --- texts ----------------------------------------------------------------------------------------------------

        std::vector<std::string> charactersOf(const std::string& text)
        {
            std::vector<std::string> characters;
            for (std::size_t at = 0; at < text.size();)
            {
                const auto length = static_cast<std::size_t>(utf8Length(text, at));
                characters.push_back(text.substr(at, length));
                at += length;
            }
            return characters;
        }
        std::string part(const std::string& text, int from, int count)
        {
            if (from < 0 || count < 0)
                throw Fault{"#VALUE!"};
            const auto characters = charactersOf(text);
            std::string result;
            for (auto i = static_cast<std::size_t>(from); i < characters.size() && count > 0; ++i, --count)
                result += characters[i];
            return result;
        }
        /// The capital letter: the one whose small letter this is. foldCase() knows the small letters.
        std::string capital(const std::string& character)
        {
            if (character.size() == 1)
                return character[0] >= 'a' && character[0] <= 'z' ? std::string(1, static_cast<char>(character[0] - 'a' + 'A')) : character;
            if (character.size() != 2 || foldCase(character) != character)
                return character;
            const int code = (static_cast<unsigned char>(character[0]) & 0x1F) << 6 | (static_cast<unsigned char>(character[1]) & 0x3F);
            for (const int distance : {32, 1, 80, 37, 38, 63, 64, -121})
                if (const int other = code - distance; other >= 0x80 && other < 0x800)
                    if (const std::string candidate{static_cast<char>(0xC0 | other >> 6), static_cast<char>(0x80 | (other & 0x3F))}; foldCase(candidate) == character)
                        return candidate;
            return character;
        }
        std::string upper(const std::string& text)
        {
            std::string result;
            for (const auto& each : charactersOf(text))
                result += capital(each);
            return result;
        }
        std::string proper(const std::string& text)
        {
            std::string result;
            bool isInside = false;
            for (const auto& each : charactersOf(text))
            {
                const std::string small = foldCase(each);
                const bool isLetter = small != each || capital(small) != small;
                result += isLetter && !isInside ? capital(small) : small;
                isInside = isLetter;
            }
            return result;
        }
        Value found(Args args, bool isExact)
        {
            std::string what = args.text(0), in = args.text(1);
            const int from = args.integer(2, 1) - 1;
            const auto characters = charactersOf(in);
            if (from < 0 || from > static_cast<int>(characters.size()))
                throw Fault{"#VALUE!"};
            if (!isExact)
                what = foldCase(what);
            std::string rest;
            for (auto i = static_cast<std::size_t>(from); i < characters.size(); ++i)
                rest += characters[i];
            const auto fold = [&](const std::string& text) { return isExact ? text : foldCase(text); };
            if (!isExact && what.find_first_of("*?~") != std::string::npos)
            {
                for (std::size_t at = 0, number = 1; at <= rest.size(); at += at < rest.size() ? static_cast<std::size_t>(utf8Length(rest, at)) : 1, ++number)
                    if (fits(fold(rest.substr(at)), what + "*"))
                        return Value::of(from + static_cast<double>(number));
                throw Fault{"#VALUE!"};
            }
            const std::string folded = fold(rest);
            const auto at = folded.find(what);
            if (at == std::string::npos)
                throw Fault{"#VALUE!"};
            return Value::of(from + countCharacters(std::string_view(folded).substr(0, at)) + 1.0);
        }
        std::string joined(Args args, const std::string& between, bool withoutEmpty, int from)
        {
            std::string result;
            bool isFirst = true;
            for (int i = from; i < args.count(); ++i)
                args.each(i, [&](const Value& value, bool) {
                    const std::string text = textOf(value);
                    if (withoutEmpty && text.empty())
                        return;
                    if (!isFirst)
                        result += between;
                    isFirst = false;
                    result += text;
                    if (result.size() > MOST_RESULT)
                        throw Fault{"#VALUE!"};
                });
            return result;
        }

        // --- days and times -------------------------------------------------------------------------------------------

        Day day(Args args, int index)
        {
            const auto found = dayOf(std::floor(args.number(index)));
            if (!found)
                throw Fault{"#NUM!"};
            return *found;
        }
        std::chrono::year_month monthsLater(int year, int month, int by) { return std::chrono::year(year) / std::chrono::month(static_cast<unsigned>(month)) + std::chrono::months(by); }
        double serial(std::chrono::year_month month, int inMonth)
        {
            const int year = static_cast<int>(month.year());
            const auto first = serialOf({year, static_cast<int>(static_cast<unsigned>(month.month())), 1});
            if (!first)
                throw Fault{"#NUM!"};
            return *first + inMonth - 1;
        }
        int lastOf(std::chrono::year_month month) { return static_cast<int>(static_cast<unsigned>((month / std::chrono::last).day())); }
        double monthLater(const Day& from, int by, bool isEnd)
        {
            if (std::abs(by) > 100'000)
                throw Fault{"#NUM!"};
            const auto month = monthsLater(from.year, from.month, by);
            return serial(month, isEnd ? lastOf(month) : std::min(from.day, lastOf(month)));
        }
        /// 1 for Monday to 7 for Sunday.
        int weekday(double serial) { return static_cast<int>(std::fmod(std::fmod(std::floor(serial) - 2, 7) + 7, 7)) + 1; }
        double now()
        {
            const std::time_t seconds = static_cast<std::time_t>(nowMillis() / 1000);
            std::tm parts{};
#if defined(_WIN32)
            localtime_s(&parts, &seconds);
#else
            localtime_r(&seconds, &parts);
#endif
            return *serialOf({parts.tm_year + 1900, parts.tm_mon + 1, parts.tm_mday}) + (parts.tm_hour * 3600 + parts.tm_min * 60 + parts.tm_sec) / 86400.0;
        }
        Value dateDifference(Args args)
        {
            const Day from = day(args, 0), to = day(args, 1);
            const double days = std::floor(args.number(1)) - std::floor(args.number(0));
            if (days < 0)
                throw Fault{"#NUM!"};
            const int months = (to.year - from.year) * 12 + to.month - from.month - (to.day < from.day ? 1 : 0);
            const std::string unit = foldCase(args.text(2));
            if (unit == "d")
                return Value::of(days);
            if (unit == "m")
                return Value::of(static_cast<double>(months));
            if (unit == "y")
                return Value::of(static_cast<double>(months / 12));
            if (unit == "ym")
                return Value::of(static_cast<double>(months % 12));
            if (unit == "md")
                return Value::of(std::floor(args.number(1)) - monthLater(from, months, false));
            if (unit == "yd")
                return Value::of(std::floor(args.number(1)) - monthLater(from, months / 12 * 12, false));
            throw Fault{"#NUM!"};
        }
        Value workingDays(Args args)
        {
            const double from = std::floor(args.number(0)), to = std::floor(args.number(1));
            if (std::abs(to - from) > 1e6)
                throw Fault{"#NUM!"};
            std::vector<double> free;
            if (args.count() > 2)
                for (const double each : numbersIn(args, 2).all)
                    free.push_back(std::floor(each));
            int count = 0;
            for (double each = std::min(from, to); each <= std::max(from, to); ++each)
                if (weekday(each) < 6 && std::ranges::find(free, each) == free.end())
                    ++count;
            return Value::of(static_cast<double>(from <= to ? count : -count));
        }
        Value isoWeek(Args args)
        {
            // The week belongs to the year that its Thursday is in.
            const double thursday = std::floor(args.number(0)) - weekday(args.number(0)) + 4;
            const auto date = dayOf(thursday);
            if (!date)
                throw Fault{"#NUM!"};
            return Value::of(std::floor((thursday - *serialOf({date->year, 1, 1})) / 7) + 1);
        }

        /// TEXT(): the common forms, such as "0.00", "# ##0", "0 %", "DD.MM.YYYY" and "HH:MM".
        std::string formatted(const Value& value, const std::string& format)
        {
            if (value.isText())
                return value.text;
            const double number = numberOf(value);
            const std::string folded = foldCase(format);
            const auto digits = [](int what, std::size_t width) {
                std::string text = std::to_string(what);
                return text.size() < width ? std::string(width - text.size(), '0') + text : text;
            };
            std::string result;
            if (folded.find_first_of("0#") == std::string::npos)
            {
                const auto date = dayOf(number + 0.5 / 86400);
                if (!date)
                    throw Fault{"#NUM!"};
                const int seconds = secondsOf(number);
                bool isTime = false; // m is a minute behind an hour
                for (std::size_t at = 0; at < format.size();)
                {
                    if (format[at] == '"')
                    {
                        const auto end = std::min(format.find('"', at + 1), format.size());
                        result += format.substr(at + 1, end - at - 1);
                        at = end + 1;
                        continue;
                    }
                    std::size_t length = 1;
                    while (at + length < folded.size() && folded[at + length] == folded[at])
                        ++length;
                    const std::size_t width = std::min<std::size_t>(length, 2);
                    switch (folded[at])
                    {
                    case 'y': result += length > 2 ? digits(date->year, 4) : digits(date->year % 100, 2); break;
                    case 'd': result += digits(date->day, width); break;
                    case 'h':
                        result += digits(seconds / 3600, width);
                        isTime = true;
                        break;
                    case 's': result += digits(seconds % 60, width); break;
                    case 'm': result += digits(isTime || folded.find('s', at) != std::string::npos ? seconds / 60 % 60 : date->month, width); break;
                    default: result += format.substr(at, length); break;
                    }
                    if (folded[at] == 'm' || folded[at] == 'd')
                        isTime = false;
                    at += length;
                }
                return result;
            }
            // Letters around the digits stay.
            const auto first = format.find_first_of("0#");
            auto last = first;
            for (auto at = first; at < format.size() && std::string_view("0#., ").find(format[at]) != std::string_view::npos; ++at)
                if (format[at] == '0' || format[at] == '#')
                    last = at;
            const std::string pattern = format.substr(first, last - first + 1);
            const auto point = pattern.find('.');
            const std::string whole = pattern.substr(0, point), behind = point == std::string::npos ? "" : pattern.substr(point + 1);
            const bool isPercent = format.find('%') != std::string::npos;
            const int most = std::min<int>(static_cast<int>(behind.size()), 12), least = static_cast<int>(std::ranges::count(behind, '0'));
            const double factor = std::pow(10, most), shown = std::round(tidy(std::abs(number) * (isPercent ? 100 : 1) * factor));
            if (!(shown < 1e15))
                return textOf(Value::of(number));
            std::string all = digits(static_cast<int>(0), 1);
            char text[32];
            std::snprintf(text, sizeof text, "%.0f", shown);
            all = text;
            const auto width = static_cast<std::size_t>(most) + std::max<std::size_t>(1, static_cast<std::size_t>(std::ranges::count(whole, '0')));
            if (all.size() < width)
                all.insert(0, width - all.size(), '0');
            std::string left = all.substr(0, all.size() - static_cast<std::size_t>(most)), right = all.substr(all.size() - static_cast<std::size_t>(most));
            while (static_cast<int>(right.size()) > least && right.ends_with('0'))
                right.pop_back();
            if (const auto separator = whole.find_first_of(", "); separator != std::string::npos)
                for (int at = static_cast<int>(left.size()) - 3; at > 0; at -= 3)
                    left.insert(static_cast<std::size_t>(at), 1, whole[separator]);
            std::string around = format.substr(0, first) + "\x01" + format.substr(last + 1);
            std::erase(around, '"');
            const std::string body = (number < 0 && shown > 0 ? "-" : "") + left + (right.empty() ? "" : "." + right);
            return around.replace(around.find('\x01'), 1, body);
        }

        Value truthOfAll(Args args, const std::function<bool(int, int)>& result)
        {
            int count = 0, right = 0;
            for (int i = 0; i < args.count(); ++i)
                args.each(i, [&](const Value& value, bool isCell) {
                    if (isCell && (value.isText() || value.isEmpty()))
                        return;
                    ++count;
                    right += truthOf(value) ? 1 : 0;
                });
            if (count == 0)
                throw Fault{"#VALUE!"};
            return Value::truth(result(count, right));
        }

        Value extreme(Args args, bool isLargest)
        {
            const auto numbers = numbersOf(args);
            if (numbers.all.empty())
                return Value::of(0.0);
            return Value::of(isLargest ? std::ranges::max(numbers.all) : std::ranges::min(numbers.all), numbers.shape.get());
        }
        Value ranked(Args args, bool isLargest)
        {
            auto numbers = numbersIn(args, 0);
            const int which = args.integer(1);
            if (which < 1 || which > static_cast<int>(numbers.all.size()))
                throw Fault{"#NUM!"};
            std::ranges::sort(numbers.all);
            return Value::of(numbers.all[isLargest ? numbers.all.size() - static_cast<std::size_t>(which) : static_cast<std::size_t>(which) - 1], numbers.shape.get());
        }

        const std::vector<Function>& functions()
        {
            static const std::vector<Function> ALL{
                // Numbers
                {"SUM", 1, -1, "numbers", [](Args a) -> Operand { const auto n = numbersOf(a); return Value::of(sumOf(n.all), n.shape.get()); }},
                {"PRODUCT", 1, -1, "numbers", [](Args a) -> Operand {
                     const auto n = numbersOf(a);
                     double result = n.all.empty() ? 0 : 1;
                     for (const double each : n.all)
                         result *= each;
                     return Value::of(result);
                 }},
                {"SUMPRODUCT", 1, -1, "cells; [cells]…", [](Args a) -> Operand {
                     std::vector<Area> areas;
                     for (int i = 0; i < a.count(); ++i)
                         areas.push_back(a.area(i));
                     std::vector<double> products;
                     for (const Area& each : areas)
                         if (each.height() != areas.front().height() || each.width() != areas.front().width())
                             throw Fault{"#VALUE!"};
                     for (int row = 0; row < areas.front().height(); ++row)
                         for (int column = 0; column < areas.front().width(); ++column)
                         {
                             double product = 1;
                             for (const Area& each : areas)
                             {
                                 const Value& value = a.at(each, row, column);
                                 if (value.isError())
                                     throw Fault{"#VALUE!"};
                                 product *= value.isNumber() ? value.number : 0;
                             }
                             products.push_back(product);
                         }
                     return Value::of(sumOf(products));
                 }},
                {"AVERAGE", 1, -1, "numbers", [](Args a) -> Operand { const auto n = numbersOf(a); return Value::of(meanOf(n.all), n.shape.get()); }},
                {"MEDIAN", 1, -1, "numbers", [](Args a) -> Operand {
                     auto n = numbersOf(a);
                     if (n.all.empty())
                         throw Fault{"#NUM!"};
                     std::ranges::sort(n.all);
                     const std::size_t half = n.all.size() / 2;
                     return Value::of(n.all.size() % 2 == 1 ? n.all[half] : (n.all[half - 1] + n.all[half]) / 2, n.shape.get());
                 }},
                {"MIN", 1, -1, "numbers", [](Args a) -> Operand { return extreme(a, false); }},
                {"MAX", 1, -1, "numbers", [](Args a) -> Operand { return extreme(a, true); }},
                {"LARGE", 2, 2, "numbers; which", [](Args a) -> Operand { return ranked(a, true); }},
                {"SMALL", 2, 2, "numbers; which", [](Args a) -> Operand { return ranked(a, false); }},
                {"RANK", 2, 3, "number; numbers; [1 for the smallest first]", [](Args a) -> Operand {
                     const double number = a.number(0);
                     const auto n = numbersIn(a, 1);
                     const bool isRising = a.number(2, 0) != 0;
                     if (std::ranges::none_of(n.all, [&](double each) { return nearlyEqual(each, number); }))
                         throw Fault{"#N/A"};
                     return Value::of(1.0 + static_cast<double>(std::ranges::count_if(n.all, [&](double each) { return !nearlyEqual(each, number) && (isRising ? each < number : each > number); })));
                 }},
                {"COUNT", 1, -1, "values", [](Args a) -> Operand {
                     int count = 0;
                     for (int i = 0; i < a.count(); ++i)
                     {
                         const Operand each = a.operand(i);
                         if (const auto* value = std::get_if<Value>(&each))
                         {
                             count += value->isNumber() ? 1 : 0;
                             continue;
                         }
                         const Area& area = std::get<Area>(each);
                         for (int row = 0; row < area.height(); ++row)
                             for (int column = 0; column < area.width(); ++column)
                                 count += a.at(area, row, column).isNumber() ? 1 : 0;
                     }
                     return Value::of(static_cast<double>(count));
                 }},
                {"COUNTA", 1, -1, "values", [](Args a) -> Operand {
                     int count = 0;
                     for (int i = 0; i < a.count(); ++i)
                     {
                         const Operand each = a.operand(i);
                         if (const auto* value = std::get_if<Value>(&each))
                         {
                             count += value->isEmpty() ? 0 : 1;
                             continue;
                         }
                         const Area& area = std::get<Area>(each);
                         for (int row = 0; row < area.height(); ++row)
                             for (int column = 0; column < area.width(); ++column)
                                 count += a.at(area, row, column).isEmpty() ? 0 : 1;
                     }
                     return Value::of(static_cast<double>(count));
                 }},
                {"COUNTBLANK", 1, 1, "cells", [](Args a) -> Operand {
                     const Area area = a.area(0);
                     int count = 0;
                     for (int row = 0; row < area.height(); ++row)
                         for (int column = 0; column < area.width(); ++column)
                             if (const Value& value = a.at(area, row, column); value.isEmpty() || (value.isText() && value.text.empty()))
                                 ++count;
                     return Value::of(static_cast<double>(count));
                 }},
                {"STDEV", 1, -1, "numbers", [](Args a) -> Operand { return Value::of(std::sqrt(varianceOf(numbersOf(a).all, 1))); }},
                {"STDEVP", 1, -1, "numbers", [](Args a) -> Operand { return Value::of(std::sqrt(varianceOf(numbersOf(a).all, 0))); }},
                {"VAR", 1, -1, "numbers", [](Args a) -> Operand { return Value::of(varianceOf(numbersOf(a).all, 1)); }},
                {"VARP", 1, -1, "numbers", [](Args a) -> Operand { return Value::of(varianceOf(numbersOf(a).all, 0)); }},
                {"ABS", 1, 1, "number", [](Args a) -> Operand { const Value v = a.value(0); return Value::of(std::abs(numberOf(v)), v.shape); }},
                {"SIGN", 1, 1, "number", [](Args a) -> Operand { const double n = a.number(0); return Value::of(n > 0 ? 1.0 : n < 0 ? -1.0 : 0.0); }},
                {"ROUND", 1, 2, "number; [digits]", [](Args a) -> Operand { return rounded(a, Direction::Nearest); }},
                {"ROUNDUP", 1, 2, "number; [digits]", [](Args a) -> Operand { return rounded(a, Direction::Up); }},
                {"ROUNDDOWN", 1, 2, "number; [digits]", [](Args a) -> Operand { return rounded(a, Direction::Down); }},
                {"TRUNC", 1, 2, "number; [digits]", [](Args a) -> Operand { return rounded(a, Direction::Down); }},
                {"INT", 1, 1, "number", [](Args a) -> Operand { return Value::of(std::floor(tidy(a.number(0)))); }},
                {"CEILING", 1, 2, "number; [step]", [](Args a) -> Operand { return stepped(a, true); }},
                {"FLOOR", 1, 2, "number; [step]", [](Args a) -> Operand { return stepped(a, false); }},
                {"MOD", 2, 2, "number; divisor", [](Args a) -> Operand {
                     const double number = a.number(0), by = a.number(1);
                     if (by == 0)
                         throw Fault{"#DIV/0!"};
                     return Value::of(tidy(number - by * std::floor(tidy(number / by))));
                 }},
                {"POWER", 2, 2, "number; exponent", [](Args a) -> Operand { return Value::of(std::pow(a.number(0), a.number(1))); }},
                {"SQRT", 1, 1, "number", [](Args a) -> Operand { return ofOne(a, std::sqrt); }},
                {"EXP", 1, 1, "number", [](Args a) -> Operand { return ofOne(a, std::exp); }},
                {"LN", 1, 1, "number", [](Args a) -> Operand { return ofOne(a, std::log); }},
                {"LOG10", 1, 1, "number", [](Args a) -> Operand { return ofOne(a, std::log10); }},
                {"LOG", 1, 2, "number; [base]", [](Args a) -> Operand {
                     const double base = a.number(1, 10);
                     return Value::of(base == 10 ? std::log10(a.number(0)) : base == 2 ? std::log2(a.number(0)) : std::log(a.number(0)) / std::log(base));
                 }},
                {"PI", 0, 0, "", [](Args) -> Operand { return Value::of(std::numbers::pi); }},
                {"SIN", 1, 1, "angle", [](Args a) -> Operand { return ofOne(a, std::sin); }},
                {"COS", 1, 1, "angle", [](Args a) -> Operand { return ofOne(a, std::cos); }},
                {"TAN", 1, 1, "angle", [](Args a) -> Operand { return ofOne(a, std::tan); }},
                {"ASIN", 1, 1, "number", [](Args a) -> Operand { return ofOne(a, std::asin); }},
                {"ACOS", 1, 1, "number", [](Args a) -> Operand { return ofOne(a, std::acos); }},
                {"ATAN", 1, 1, "number", [](Args a) -> Operand { return ofOne(a, std::atan); }},
                {"RADIANS", 1, 1, "degrees", [](Args a) -> Operand { return Value::of(a.number(0) * std::numbers::pi / 180); }},
                {"DEGREES", 1, 1, "angle", [](Args a) -> Operand { return Value::of(a.number(0) * 180 / std::numbers::pi); }},
                // Conditions
                {"IF", 1, 3, "condition; [then]; [else]", [](Args a) -> Operand {
                     const bool isTrue = a.truth(0);
                     const int index = isTrue ? 1 : 2;
                     if (index >= a.count())
                         return Value::truth(isTrue);
                     return a.has(index) ? a.operand(index) : Operand(Value::of(0.0));
                 }},
                {"IFS", 2, -1, "condition; value; [condition; value]…", [](Args a) -> Operand {
                     for (int i = 0; i + 1 < a.count(); i += 2)
                         if (a.truth(i))
                             return a.operand(i + 1);
                     throw Fault{"#N/A"};
                 }},
                {"SWITCH", 3, -1, "value; case; result; [case; result]…; [otherwise]", [](Args a) -> Operand {
                     const Value value = a.value(0);
                     int i = 1;
                     for (; i + 1 < a.count(); i += 2)
                         if (compare(value, a.value(i)) == 0)
                             return a.operand(i + 1);
                     if (i < a.count())
                         return a.operand(i);
                     throw Fault{"#N/A"};
                 }},
                {"CHOOSE", 2, -1, "number; values", [](Args a) -> Operand {
                     const int which = a.integer(0);
                     if (which < 1 || which >= a.count())
                         throw Fault{"#VALUE!"};
                     return a.operand(which);
                 }},
                {"IFERROR", 2, 2, "value; otherwise", [](Args a) -> Operand { const Value v = a.anyValue(0); return v.isError() ? a.operand(1) : Operand(v); }},
                {"IFNA", 2, 2, "value; otherwise", [](Args a) -> Operand { const Value v = a.anyValue(0); return v.isError() && v.text == "#N/A" ? a.operand(1) : Operand(v); }},
                {"AND", 1, -1, "conditions", [](Args a) -> Operand { return truthOfAll(a, [](int count, int right) { return count == right; }); }},
                {"OR", 1, -1, "conditions", [](Args a) -> Operand { return truthOfAll(a, [](int, int right) { return right > 0; }); }},
                {"XOR", 1, -1, "conditions", [](Args a) -> Operand { return truthOfAll(a, [](int, int right) { return right % 2 == 1; }); }},
                {"NOT", 1, 1, "condition", [](Args a) -> Operand { return Value::truth(!a.truth(0)); }},
                {"COUNTIF", 2, 2, "cells; criterion", [](Args a) -> Operand {
                     int count = 0;
                     eachFitting(a, 0, [&](int, int) { ++count; });
                     return Value::of(static_cast<double>(count));
                 }},
                {"COUNTIFS", 2, -1, "cells; criterion; [cells; criterion]…", [](Args a) -> Operand {
                     int count = 0;
                     eachFitting(a, 0, [&](int, int) { ++count; });
                     return Value::of(static_cast<double>(count));
                 }},
                {"SUMIF", 2, 3, "cells; criterion; [numbers]", [](Args a) -> Operand { const auto n = numbersIf(a); return Value::of(sumOf(n.all), n.shape.get()); }},
                {"SUMIFS", 3, -1, "numbers; cells; criterion; [cells; criterion]…", [](Args a) -> Operand { const auto n = fittingNumbers(a, a.area(0), 1); return Value::of(sumOf(n.all), n.shape.get()); }},
                {"AVERAGEIF", 2, 3, "cells; criterion; [numbers]", [](Args a) -> Operand { const auto n = numbersIf(a); return Value::of(meanOf(n.all), n.shape.get()); }},
                {"AVERAGEIFS", 3, -1, "numbers; cells; criterion; [cells; criterion]…", [](Args a) -> Operand { const auto n = fittingNumbers(a, a.area(0), 1); return Value::of(meanOf(n.all), n.shape.get()); }},
                // Looking up
                {"VLOOKUP", 3, 4, "value; cells; column; [FALSE for an exact one]", [](Args a) -> Operand { return lookUp(a, false); }},
                {"HLOOKUP", 3, 4, "value; cells; row; [FALSE for an exact one]", [](Args a) -> Operand { return lookUp(a, true); }},
                {"XLOOKUP", 3, 4, "value; where; results; [otherwise]", [](Args a) -> Operand {
                     const Area where = a.area(1), results = a.area(2);
                     const bool isAlongRow = where.height() == 1 && where.width() > 1;
                     const auto at = placeIn(a, a.value(0), where, isAlongRow, 0);
                     if (at)
                         return isAlongRow ? cellOf(a, results, 0, *at) : cellOf(a, results, *at, 0);
                     if (a.has(3))
                         return a.operand(3);
                     throw Fault{"#N/A"};
                 }},
                {"MATCH", 2, 3, "value; cells; [0 for an exact one]", [](Args a) -> Operand {
                     const Area area = a.area(1);
                     if (area.height() != 1 && area.width() != 1)
                         throw Fault{"#N/A"};
                     const auto at = placeIn(a, a.value(0), area, area.height() == 1 && area.width() > 1, a.integer(2, 1));
                     if (!at)
                         throw Fault{"#N/A"};
                     return Value::of(*at + 1.0);
                 }},
                {"INDEX", 2, 3, "cells; row; [column]", [](Args a) -> Operand {
                     Area area = a.area(0);
                     int row = a.integer(1, 0), column = a.integer(2, 0);
                     if (a.count() == 2 && area.height() == 1 && area.width() > 1)
                         std::swap(row, column); // the only number counts along a single row
                     if (row < 0 || column < 0 || row > area.height() || column > area.width())
                         throw Fault{"#REF!"};
                     if (row > 0)
                         area.top = area.bottom = area.top + row - 1;
                     if (column > 0)
                         area.left = area.right = area.left + column - 1;
                     return area;
                 }},
                {"ROW", 0, 1, "[cell]", [](Args a) -> Operand { return Value::of((a.has(0) ? a.area(0).top : a.place().row) + 1.0); }},
                {"COLUMN", 0, 1, "[cell]", [](Args a) -> Operand { return Value::of((a.has(0) ? a.area(0).left : a.place().column) + 1.0); }},
                {"ROWS", 1, 1, "cells", [](Args a) -> Operand { return Value::of(static_cast<double>(a.area(0).height())); }},
                {"COLUMNS", 1, 1, "cells", [](Args a) -> Operand { return Value::of(static_cast<double>(a.area(0).width())); }},
                // Texts
                {"LEN", 1, 1, "text", [](Args a) -> Operand { return Value::of(static_cast<double>(countCharacters(a.text(0)))); }},
                {"LEFT", 1, 2, "text; [characters]", [](Args a) -> Operand { return Value::of(part(a.text(0), 0, a.integer(1, 1))); }},
                {"RIGHT", 1, 2, "text; [characters]", [](Args a) -> Operand {
                     const std::string text = a.text(0);
                     const int count = a.integer(1, 1);
                     return Value::of(part(text, std::max(0, countCharacters(text) - count), count));
                 }},
                {"MID", 3, 3, "text; from; characters", [](Args a) -> Operand { return Value::of(part(a.text(0), a.integer(1) - 1, a.integer(2))); }},
                {"UPPER", 1, 1, "text", [](Args a) -> Operand { return Value::of(upper(a.text(0))); }},
                {"LOWER", 1, 1, "text", [](Args a) -> Operand { return Value::of(foldCase(a.text(0))); }},
                {"PROPER", 1, 1, "text", [](Args a) -> Operand { return Value::of(proper(a.text(0))); }},
                {"TRIM", 1, 1, "text", [](Args a) -> Operand {
                     std::string result;
                     for (const auto& word : split(a.text(0), ' '))
                         if (!word.empty())
                             result += (result.empty() ? "" : " ") + word;
                     return Value::of(result);
                 }},
                {"CONCAT", 1, -1, "texts", [](Args a) -> Operand { return Value::of(joined(a, "", false, 0)); }},
                {"CONCATENATE", 1, -1, "texts", [](Args a) -> Operand { return Value::of(joined(a, "", false, 0)); }},
                {"TEXTJOIN", 3, -1, "between; TRUE without empty ones; texts", [](Args a) -> Operand { return Value::of(joined(a, a.text(0), a.truth(1), 2)); }},
                {"SUBSTITUTE", 3, 4, "text; old; new; [which]", [](Args a) -> Operand {
                     const std::string text = a.text(0), old = a.text(1), other = a.text(2);
                     const int which = a.integer(3, 0);
                     if (old.empty())
                         return Value::of(text);
                     std::string result;
                     std::size_t from = 0;
                     int number = 0;
                     for (std::size_t at; (at = text.find(old, from)) != std::string::npos; from = at + old.size())
                     {
                         result += text.substr(from, at - from) + (which == 0 || ++number == which ? other : old);
                         if (result.size() > MOST_RESULT)
                             throw Fault{"#VALUE!"};
                     }
                     return Value::of(result + text.substr(from));
                 }},
                {"REPLACE", 4, 4, "text; from; characters; new", [](Args a) -> Operand {
                     const std::string text = a.text(0);
                     const int from = a.integer(1) - 1, count = a.integer(2);
                     return Value::of(part(text, 0, from) + a.text(3) + part(text, from + count, countCharacters(text)));
                 }},
                {"FIND", 2, 3, "what; text; [from]", [](Args a) -> Operand { return found(a, true); }},
                {"SEARCH", 2, 3, "what; text; [from]", [](Args a) -> Operand { return found(a, false); }},
                {"EXACT", 2, 2, "text; text", [](Args a) -> Operand { return Value::truth(a.text(0) == a.text(1)); }},
                {"REPT", 2, 2, "text; times", [](Args a) -> Operand {
                     const std::string text = a.text(0);
                     const int times = a.integer(1);
                     if (times < 0 || static_cast<double>(times) * static_cast<double>(text.size()) > static_cast<double>(MOST_RESULT))
                         throw Fault{"#VALUE!"};
                     std::string result;
                     for (int i = 0; i < times && !text.empty(); ++i)
                         result += text;
                     return Value::of(result);
                 }},
                {"VALUE", 1, 1, "text", [](Args a) -> Operand { return Value::of(a.number(0)); }},
                {"TEXT", 2, 2, "value; form", [](Args a) -> Operand { return Value::of(formatted(a.value(0), a.text(1))); }},
                // Days and times
                {"TODAY", 0, 0, "", [](Args) -> Operand { return Value::of(std::floor(now()), Shape::Day); }},
                {"NOW", 0, 0, "", [](Args) -> Operand { return Value::of(now(), Shape::Moment); }},
                {"DATE", 3, 3, "year; month; day", [](Args a) -> Operand {
                     const int year = a.integer(0), month = a.integer(1), day = a.integer(2);
                     if (year < 1 || year > 9999 || std::abs(month) > 100'000)
                         throw Fault{"#NUM!"};
                     return Value::of(serial(monthsLater(year, 1, month - 1), day), Shape::Day);
                 }},
                {"DATEVALUE", 1, 1, "text", [](Args a) -> Operand { return Value::of(std::floor(a.number(0)), Shape::Day); }},
                {"YEAR", 1, 1, "day", [](Args a) -> Operand { return Value::of(static_cast<double>(day(a, 0).year)); }},
                {"MONTH", 1, 1, "day", [](Args a) -> Operand { return Value::of(static_cast<double>(day(a, 0).month)); }},
                {"DAY", 1, 1, "day", [](Args a) -> Operand { return Value::of(static_cast<double>(day(a, 0).day)); }},
                {"TIME", 3, 3, "hours; minutes; seconds", [](Args a) -> Operand { return Value::of((a.number(0) * 3600 + a.number(1) * 60 + a.number(2)) / 86400, Shape::Time); }},
                {"HOUR", 1, 1, "time", [](Args a) -> Operand { return Value::of(static_cast<double>(secondsOf(a.number(0)) / 3600)); }},
                {"MINUTE", 1, 1, "time", [](Args a) -> Operand { return Value::of(static_cast<double>(secondsOf(a.number(0)) / 60 % 60)); }},
                {"SECOND", 1, 1, "time", [](Args a) -> Operand { return Value::of(static_cast<double>(secondsOf(a.number(0)) % 60)); }},
                {"WEEKDAY", 1, 2, "day; [2 for 1 on Monday]", [](Args a) -> Operand {
                     const int number = weekday(a.number(0)), type = a.integer(1, 1);
                     if (type < 1 || type > 3)
                         throw Fault{"#NUM!"};
                     return Value::of(static_cast<double>(type == 1 ? number % 7 + 1 : type == 2 ? number : number - 1));
                 }},
                {"ISOWEEKNUM", 1, 1, "day", [](Args a) -> Operand { return isoWeek(a); }},
                {"EDATE", 2, 2, "day; months", [](Args a) -> Operand { return Value::of(monthLater(day(a, 0), a.integer(1), false), Shape::Day); }},
                {"EOMONTH", 2, 2, "day; months", [](Args a) -> Operand { return Value::of(monthLater(day(a, 0), a.integer(1), true), Shape::Day); }},
                {"DAYS", 2, 2, "to; from", [](Args a) -> Operand { return Value::of(std::floor(a.number(0)) - std::floor(a.number(1))); }},
                {"DATEDIF", 3, 3, "from; to; \"d\", \"m\" or \"y\"", [](Args a) -> Operand { return dateDifference(a); }},
                {"NETWORKDAYS", 2, 3, "from; to; [holidays]", [](Args a) -> Operand { return workingDays(a); }},
                // What a value is
                {"ISBLANK", 1, 1, "value", [](Args a) -> Operand { return Value::truth(a.anyValue(0).isEmpty()); }},
                {"ISNUMBER", 1, 1, "value", [](Args a) -> Operand { return Value::truth(a.anyValue(0).isNumber()); }},
                {"ISTEXT", 1, 1, "value", [](Args a) -> Operand { return Value::truth(a.anyValue(0).isText()); }},
                {"ISLOGICAL", 1, 1, "value", [](Args a) -> Operand { return Value::truth(a.anyValue(0).kind == Value::Kind::Boolean); }},
                {"ISERROR", 1, 1, "value", [](Args a) -> Operand { return Value::truth(a.anyValue(0).isError()); }},
                {"ISNA", 1, 1, "value", [](Args a) -> Operand { return Value::truth(a.anyValue(0).text == "#N/A" && a.anyValue(0).isError()); }},
                {"ISEVEN", 1, 1, "number", [](Args a) -> Operand { return Value::truth(std::fmod(std::trunc(a.number(0)), 2) == 0); }},
                {"ISODD", 1, 1, "number", [](Args a) -> Operand { return Value::truth(std::fmod(std::trunc(a.number(0)), 2) != 0); }},
                {"NA", 0, 0, "", [](Args) -> Operand { throw Fault{"#N/A"}; }},
            };
            return ALL;
        }
    }

    const Function* functionNamed(const std::string& name)
    {
        static const auto BY_NAME = [] {
            std::unordered_map<std::string, const Function*> names;
            for (const Function& each : functions())
                names.emplace(foldCase(each.name), &each);
            // The newer names of the same ones.
            for (const auto& [other, known] : {std::pair{"stdev.s", "stdev"}, {"stdev.p", "stdevp"}, {"var.s", "var"}, {"var.p", "varp"}, {"rank.eq", "rank"}, {"ceiling.math", "ceiling"}, {"floor.math", "floor"}})
                names.emplace(other, names.at(known));
            return names;
        }();
        const auto found = BY_NAME.find(foldCase(name));
        return found != BY_NAME.end() ? found->second : nullptr;
    }

    std::vector<FunctionInfo> functionList()
    {
        std::vector<FunctionInfo> list;
        for (const Function& each : functions())
            list.push_back({each.name, each.arguments});
        return list;
    }
}
