// How a formula is held and calculated. Only for SheetFormula.cpp and SheetFunctions.cpp.
#pragma once

#include <variant>

#include "treemd/core/sheet/SheetFormula.hpp"

namespace treemd::core::sheet
{
    class Evaluation;
    struct Term;

    /// Cells of a sheet, from and to inclusive, inside of the sheet. There are none if it is empty.
    struct Area
    {
        int sheet = 0, top = 0, left = 0, bottom = -1, right = -1;
        [[nodiscard]] int height() const { return bottom - top + 1; }
        [[nodiscard]] int width() const { return right - left + 1; }
        [[nodiscard]] bool isSingle() const { return height() == 1 && width() == 1; }
        [[nodiscard]] bool isEmpty() const { return height() <= 0 || width() <= 0; }
    };
    using Operand = std::variant<Value, Area>;

    /// The most bytes that a calculated text can have. Formulas that double a text one after the other would take all memory.
    inline constexpr std::size_t MOST_RESULT = MOST_BYTES * 4;

    /// Ends the calculation of a formula with an error as its value.
    struct Fault
    {
        const char* name;
    };

    /// The arguments of a function. They are calculated when they are asked for, so that IF leaves out what is not wanted.
    class Arguments
    {
    public:
        Arguments(Evaluation& evaluation, const std::vector<Term>& terms) : evaluation_(evaluation), terms_(terms) {}
        [[nodiscard]] int count() const;
        /// Whether something stands there: not for the second one in IF(A1;;3).
        [[nodiscard]] bool has(int index) const;
        [[nodiscard]] Operand operand(int index) const;
        /// One value. An error in it ends the calculation.
        [[nodiscard]] Value value(int index) const;
        /// One value, which may be an error.
        [[nodiscard]] Value anyValue(int index) const;
        [[nodiscard]] double number(int index) const;
        [[nodiscard]] double number(int index, double otherwise) const { return has(index) ? number(index) : otherwise; }
        [[nodiscard]] int integer(int index) const; ///< cut off
        [[nodiscard]] int integer(int index, int otherwise) const { return has(index) ? integer(index) : otherwise; }
        [[nodiscard]] std::string text(int index) const;
        [[nodiscard]] bool truth(int index) const;
        /// Cells; #VALUE! if something else stands there.
        [[nodiscard]] Area area(int index) const;
        [[nodiscard]] const Value& at(const Area& area, int row, int column) const; ///< from 0, inside of the area
        /// All values of an argument, those of cells one after the other. The second is whether it came out of a cell.
        void each(int index, const std::function<void(const Value&, bool)>& action) const;
        [[nodiscard]] Place place() const;

    private:
        Evaluation& evaluation_;
        const std::vector<Term>& terms_;
    };

    struct Function
    {
        const char* name;
        int least, most; ///< arguments; -1: as many as there are
        const char* arguments;
        Operand (*run)(const Arguments&);
    };
    /// By its name in any case; nullptr if there is none.
    [[nodiscard]] const Function* functionNamed(const std::string& name);

    struct Term
    {
        enum class Kind
        {
            Constant,
            Missing, ///< an argument that is left out
            Cells,
            Negative,
            Percent,
            Chain, ///< parts with an operator between each two, from the left to the right
            Call
        };
        enum class Operator
        {
            Add,
            Subtract,
            Multiply,
            Divide,
            Power,
            Join,
            Equal,
            NotEqual,
            Less,
            Greater,
            AtMost,
            AtLeast
        };
        Kind kind = Kind::Missing;
        Value constant;
        std::size_t reference = 0;
        const Function* function = nullptr;
        std::vector<Term> parts;
        std::vector<Operator> operators;
    };

    struct Formula
    {
        Term root;
        std::vector<Reference> references;
        int depth = 0; ///< of brackets in brackets
        std::optional<std::size_t> first; ///< the reference that is read before all else, as A1 in =A1+B1; none if a function comes first
        std::string problem;           ///< if it cannot be calculated at all
        const char* error = "#ERROR!"; ///< what the cell shows then
    };
    [[nodiscard]] std::shared_ptr<const Formula> formulaOf(const std::string& text);

    class Evaluation
    {
    public:
        Evaluation(Calculator& calculator, const Formula& formula, int sheet, const Place& place) : calculator_(calculator), formula_(formula), sheet_(sheet), place_(place) {}
        [[nodiscard]] Value result();
        [[nodiscard]] Operand operand(const Term& term);
        /// One value, which may be an error.
        [[nodiscard]] Value single(const Term& term);
        [[nodiscard]] const Value& cell(int sheet, const Place& place) { return calculator_.value(sheet, place); }
        [[nodiscard]] const Place& place() const { return place_; }
        /// Where a reference points to; nothing if there is no such sheet.
        [[nodiscard]] static std::optional<Area> areaOf(const Calculator& calculator, const Reference& reference, int sheet);

    private:
        Calculator& calculator_;
        const Formula& formula_;
        int sheet_;
        Place place_;
    };

    /// @name What values are in a calculation
    /// @{
    [[nodiscard]] double numberOf(const Value& value); ///< also of "12"; #VALUE! for other texts
    [[nodiscard]] std::string textOf(const Value& value);
    [[nodiscard]] bool truthOf(const Value& value);
    /// As the operators = and < see it: without regard to upper and lower case; numbers come before texts.
    [[nodiscard]] int compare(const Value& a, const Value& b);
    [[nodiscard]] bool nearlyEqual(double a, double b);
    /// @}
}
