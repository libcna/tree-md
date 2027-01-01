#pragma once

#include <optional>
#include <string>
#include <string_view>

/// What the cells of a sheet mean: numbers, days, times and texts.
namespace treemd::core::sheet
{
    /// The most that a sheet can have. A sheet is a small one: it is held in memory and drawn anew after each change.
    inline constexpr int MOST_ROWS = 10'000, MOST_COLUMNS = 200;
    inline constexpr std::size_t MOST_BYTES = 8'000; ///< of the text of a cell

    /// A cell of a sheet. Both numbers begin with 0; the row 0 is the heading.
    struct Place
    {
        int row = 0, column = 0;
        friend auto operator<=>(const Place&, const Place&) = default;
    };
    /// "A" for 0, "AA" for 26.
    [[nodiscard]] std::string columnName(int column);
    /// The other way round, in large or small letters; nothing if it is no column that a sheet can have.
    [[nodiscard]] std::optional<int> columnOf(std::string_view name);
    /// "B7".
    [[nodiscard]] std::string placeName(const Place& place);

    /// What a cell is worth. Days and times are numbers, as in other spreadsheets: the days since 1899-12-30, and a time is the
    /// part of a day. So one can be taken from the other.
    struct Value
    {
        enum class Kind
        {
            Empty,
            Number,
            Text,
            Boolean, ///< number is 0 or 1
            Error    ///< text is "#DIV/0!" or the like
        };
        /// How a number is written.
        enum class Shape
        {
            Plain,
            Percent,
            Day,
            Time,
            Moment ///< a day with a time
        };
        Kind kind = Kind::Empty;
        Shape shape = Shape::Plain;
        double number = 0;
        std::string text;

        [[nodiscard]] static Value of(double number, Shape shape = Shape::Plain);
        [[nodiscard]] static Value of(std::string text);
        [[nodiscard]] static Value truth(bool isTrue);
        [[nodiscard]] static Value error(const char* name);
        [[nodiscard]] bool isEmpty() const { return kind == Kind::Empty; }
        [[nodiscard]] bool isNumber() const { return kind == Kind::Number; }
        [[nodiscard]] bool isText() const { return kind == Kind::Text; }
        [[nodiscard]] bool isError() const { return kind == Kind::Error; }
        /// As a formula shows it.
        [[nodiscard]] std::string shown() const;
        friend bool operator==(const Value&, const Value&) = default;
    };

    /// What a text means that the user has written into a cell and that is no formula: a number such as 3.14, 3,14, 1 250 or 20 %,
    /// a day such as 2026-12-27 or 27.12.2026, a time such as 18:05, TRUE or FALSE, or else a text. A text with ' in front is
    /// always one.
    [[nodiscard]] Value valueOf(std::string_view typed);
    /// What a cell with this text shows: the text as it was written, without a ' in front.
    [[nodiscard]] std::string shownText(const std::string& typed);
    /// A text of several lines on one, where there is no room for more: a blank stands for each line end.
    [[nodiscard]] std::string onOneLine(std::string text);
    [[nodiscard]] inline bool isFormula(std::string_view typed) { return typed.size() > 1 && typed.front() == '='; }

    /// A number with the digits that count, not more than 15: "0.3" for 0.1 + 0.2.
    [[nodiscard]] std::string numberText(double number);

    struct Day
    {
        int year = 0, month = 0, day = 0;
    };
    /// The number of a day; nothing if there is no such day.
    [[nodiscard]] std::optional<double> serialOf(const Day& day);
    /// The day of a number; nothing if it is out of the years 1 to 9999.
    [[nodiscard]] std::optional<Day> dayOf(double serial);
    /// The seconds since midnight, 0 to 86399.
    [[nodiscard]] int secondsOf(double serial);

    /// Which of two values comes first when a column is sorted: numbers, then texts without regard to case and accents,
    /// FALSE and TRUE, errors, and nothing at the end. Negative, 0 or positive.
    [[nodiscard]] int compareForOrder(const Value& a, const Value& b);
}
