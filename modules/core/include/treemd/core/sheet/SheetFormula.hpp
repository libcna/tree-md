#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "treemd/core/sheet/Sheets.hpp"

/// Formulas as LibreOffice Calc has them: =SUM(B2:B10)*2, with "." in numbers and ";" between arguments. Names of functions are
/// the English ones. A cell of another sheet is Sheet2.A1 or 'My sheet'.A1.
namespace treemd::core::sheet
{
    /// What a formula says about other cells: B2, $B$2, B2:C9, A:A, each also of another sheet.
    struct Reference
    {
        struct Point
        {
            int row = 0, column = 0;
            bool isRowFixed = false, isColumnFixed = false; ///< with a $: it stays when the formula is copied
        };
        std::string sheet; ///< empty for the sheet of the formula
        Point from, to;    ///< the same for a single cell
        bool isRange = false;
        bool isColumns = false; ///< whole columns; the rows mean nothing
        [[nodiscard]] std::string text() const;
    };
    /// The formula with its references changed; all else stays as it was written. If @p change says false, the cells are gone and
    /// #REF! stands there.
    [[nodiscard]] std::string withReferences(const std::string& formula, const std::function<bool(Reference&)>& change);

    /// What is wrong with the writing of a formula, as a sentence for the user; empty if nothing is.
    [[nodiscard]] std::string problemOfFormula(const std::string& formula);

    /// Whether a formula may have a text as its result. False only if that is sure without calculating it, as for =SUM(B2:B10)/2.
    [[nodiscard]] bool mayBeText(const std::string& formula);

    struct FunctionInfo
    {
        std::string name, arguments; ///< "ROUND", "number; [digits]"
    };
    [[nodiscard]] std::vector<FunctionInfo> functionList();

    struct Formula;

    /// Calculates the cells of a book. A value is calculated when it is asked for and kept; for another state of the book there has
    /// to be another calculator. Chains of formulas may be as long as they like.
    class Calculator
    {
    public:
        explicit Calculator(Book book);
        ~Calculator();
        Calculator(const Calculator&) = delete;
        Calculator& operator=(const Calculator&) = delete;

        [[nodiscard]] const Value& value(int sheet, const Place& place);
        /// A formula that stands in no cell, as if it stood in this one.
        [[nodiscard]] Value evaluate(const std::string& formula, int sheet, const Place& place);

        [[nodiscard]] const Book& book() const { return book_; }
        /// -1 if there is no sheet of this name.
        [[nodiscard]] int sheetOf(const std::string& name) const;

    private:
        struct Slot
        {
            enum class State : unsigned char
            {
                Unknown,
                OnPath, ///< it waits for the cells that it needs
                Known
            };
            Value value;
            State state = State::Unknown;
        };
        struct Key
        {
            int sheet;
            Place place;
        };
        struct Step;
        [[nodiscard]] Slot* slot(int sheet, const Place& place);
        /// Puts a formula on the path, and behind it those that are surely needed for it.
        void begin(Key key);
        /// Calculates the last one of the path, which is not on it any more then.
        void finishLast();
        /// Calculates all of the path but so many.
        void finish(std::size_t kept);
        void finishAll();
        /// Takes the last one off the path, as a part of a circle or as not calculated.
        void giveUp(bool isCircle);

        Book book_;
        std::vector<Step> path_; ///< the formulas that are being calculated; each one has asked for the next
        int nested_ = 0;         ///< how much of the stack of the program they take
        std::size_t textBytes_ = 0; ///< of all calculated texts
        std::vector<std::vector<std::vector<Slot>>> slots_; ///< by sheet, row and column, as long as the rows are
    };
}
