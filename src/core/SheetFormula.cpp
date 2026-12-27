#include "core/SheetEvaluation.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <unordered_map>

#include "core/Util.hpp"

namespace treemd::sheet
{
    namespace
    {
        constexpr int MOST_DEPTH = 60; ///< of brackets in brackets; the stack is small in a browser

        bool isDigit(char c) { return c >= '0' && c <= '9'; }
        bool isLetter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
        bool isNamePart(char c) { return isDigit(c) || isLetter(c) || c == '_' || static_cast<unsigned char>(c) >= 0x80; }

        struct Token
        {
            enum class Kind
            {
                Number,
                Text,
                Name,
                Cells,
                Error,
                Sign, ///< an operator, a bracket or ;
                End
            };
            Kind kind = Kind::End;
            std::string text;
            double number = 0;
            Reference reference;
            std::size_t begin = 0, end = 0;
        };

        struct Problem
        {
            std::string text;
            const char* error = "#ERROR!";
        };

        /// Cuts a formula into its parts.
        class Reader
        {
        public:
            explicit Reader(std::string_view text) : text_(text), at_(text.starts_with('=') ? 1 : 0) {}

            Token next()
            {
                while (at_ < text_.size() && blank(at_) > 0)
                    at_ += blank(at_);
                Token token;
                token.begin = at_;
                if (at_ < text_.size())
                    read(token);
                token.end = at_;
                return token;
            }

        private:
            [[nodiscard]] char peek(std::size_t at) const { return at < text_.size() ? text_[at] : '\0'; }
            [[nodiscard]] std::size_t blank(std::size_t at) const
            {
                if (peek(at) == ' ' || peek(at) == '\t' || peek(at) == '\n')
                    return 1;
                return text_.substr(at).starts_with("\u00a0") ? 2 : text_.substr(at).starts_with("\u202f") ? 3 : 0;
            }

            void read(Token& token)
            {
                const char c = peek(at_);
                if (isDigit(c) || (c == '.' && isDigit(peek(at_ + 1))))
                    return readNumber(token);
                if (c == '"')
                    return readText(token);
                if (c == '#')
                    return readError(token);
                if (c == '\'')
                {
                    const std::size_t end = text_.find('\'', at_ + 1);
                    if (end == std::string_view::npos || (peek(end + 1) != '.' && peek(end + 1) != '!'))
                        throw Problem{"After a name in ' ' stands a point and a cell, such as 'My sheet'.A1. A text stands in \" \"."};
                    const std::string sheet(text_.substr(at_ + 1, end - at_ - 1));
                    std::size_t at = end + 2;
                    if (!cells(at, token.reference))
                        throw Problem{"After '" + sheet + "'. stands a cell, such as A1 or A1:B5."};
                    token.reference.sheet = sheet;
                    token.kind = Token::Kind::Cells;
                    at_ = at;
                    return;
                }
                if (isNamePart(c) || c == '$')
                    return readName(token);
                token.kind = Token::Kind::Sign;
                for (const std::string_view sign : {"<>", "<=", ">=", "<", ">", "=", "+", "-", "*", "/", "^", "&", "%", "(", ")", ";"})
                    if (text_.substr(at_).starts_with(sign))
                    {
                        token.text = sign;
                        at_ += sign.size();
                        return;
                    }
                if (c == ',')
                    throw Problem{"Between the arguments of a function stands ';', and numbers in formulas have a point: 3.14."};
                throw Problem{"'" + std::string(text_.substr(at_, static_cast<std::size_t>(utf8Length(text_, at_)))) + "' has no meaning in a formula."};
            }

            void readNumber(Token& token)
            {
                std::size_t end = at_;
                while (isDigit(peek(end)))
                    ++end;
                if (peek(end) == '.')
                    do
                        ++end;
                    while (isDigit(peek(end)));
                if ((peek(end) == 'e' || peek(end) == 'E') && (isDigit(peek(end + 1)) || ((peek(end + 1) == '-' || peek(end + 1) == '+') && isDigit(peek(end + 2)))))
                {
                    end += 2;
                    while (isDigit(peek(end)))
                        ++end;
                }
                std::string digits(text_.substr(at_, end - at_));
                std::erase(digits, '+');
                if (digits.front() == '.')
                    digits.insert(digits.begin(), '0');
                const auto read = std::from_chars(digits.data(), digits.data() + digits.size(), token.number);
                if (read.ec != std::errc())
                    throw Problem{"The number " + digits + " is too large."};
                if (peek(end) == ',' && isDigit(peek(end + 1)))
                    throw Problem{"Numbers in formulas have a point, such as 3.14. Between the arguments of a function stands ';'."};
                token.kind = Token::Kind::Number;
                at_ = end;
            }

            void readText(Token& token)
            {
                for (std::size_t at = at_ + 1; at < text_.size(); ++at)
                    if (text_[at] != '"')
                        token.text += text_[at];
                    else if (peek(at + 1) == '"')
                        token.text += text_[at++];
                    else
                    {
                        token.kind = Token::Kind::Text;
                        at_ = at + 1;
                        return;
                    }
                throw Problem{"A text has a \" also at its end."};
            }

            void readError(Token& token)
            {
                for (const std::string_view error : {"#REF!", "#N/A", "#VALUE!", "#DIV/0!", "#NAME?", "#NUM!", "#CYCLE!", "#ERROR!"})
                    if (text_.substr(at_).starts_with(error))
                    {
                        token.kind = Token::Kind::Error;
                        token.text = error;
                        at_ += error.size();
                        return;
                    }
                throw Problem{"'#' has no meaning in a formula."};
            }

            void readName(Token& token)
            {
                // The name of a sheet, a point and a cell.
                std::size_t end = at_;
                while (isNamePart(peek(end)))
                    ++end;
                if (end > at_ && (peek(end) == '.' || peek(end) == '!'))
                    if (std::size_t at = end + 1; cells(at, token.reference))
                    {
                        token.reference.sheet = std::string(text_.substr(at_, end - at_));
                        token.kind = Token::Kind::Cells;
                        at_ = at;
                        return;
                    }
                if (std::size_t at = at_; cells(at, token.reference))
                {
                    token.kind = Token::Kind::Cells;
                    at_ = at;
                    return;
                }
                if (end == at_)
                    throw Problem{"After '$' stands a cell, such as $A$1."};
                while (isNamePart(peek(end)) || (peek(end) == '.' && isNamePart(peek(end + 1))))
                    ++end;
                token.kind = Token::Kind::Name;
                token.text = std::string(text_.substr(at_, end - at_));
                at_ = end;
            }

            [[nodiscard]] bool column(std::size_t& at, Reference::Point& point) const
            {
                std::size_t from = at;
                point.isColumnFixed = peek(from) == '$';
                from += point.isColumnFixed ? 1 : 0;
                std::size_t end = from;
                while (isLetter(peek(end)))
                    ++end;
                const auto found = columnOf(text_.substr(from, end - from));
                if (!found)
                    return false;
                point.column = *found;
                at = end;
                return true;
            }
            [[nodiscard]] bool cell(std::size_t& at, Reference::Point& point) const
            {
                std::size_t end = at;
                if (!column(end, point))
                    return false;
                point.isRowFixed = peek(end) == '$';
                end += point.isRowFixed ? 1 : 0;
                int row = 0;
                const std::size_t from = end;
                for (; isDigit(peek(end)) && row <= MOST_ROWS; ++end)
                    row = row * 10 + (peek(end) - '0');
                if (end == from || row < 1 || row > MOST_ROWS || !isOver(end))
                    return false;
                point.row = row - 1;
                at = end;
                return true;
            }
            /// Nothing of a longer name or of a function follows.
            [[nodiscard]] bool isOver(std::size_t at) const { return !isNamePart(peek(at)) && peek(at) != '(' && peek(at) != '$'; }
            [[nodiscard]] bool cells(std::size_t& at, Reference& reference) const
            {
                reference = {};
                std::size_t end = at;
                if (cell(end, reference.from))
                {
                    reference.to = reference.from;
                    if (std::size_t behind = end + 1; peek(end) == ':' && cell(behind, reference.to))
                    {
                        reference.isRange = true;
                        end = behind;
                    }
                    at = end;
                    return true;
                }
                end = at;
                if (!column(end, reference.from) || peek(end) != ':' || !column(++end, reference.to) || !isOver(end))
                    return false;
                reference.isRange = reference.isColumns = true;
                at = end;
                return true;
            }

            std::string_view text_;
            std::size_t at_;
        };

        /// Makes the tree of a formula.
        class Parser
        {
        public:
            Parser(std::string_view text, Formula& formula) : reader_(text), formula_(formula) { token_ = reader_.next(); }
            void run()
            {
                formula_.root = chain(0);
                if (token_.kind != Token::Kind::End)
                    throw Problem{is(")") ? "There is a ')' without its '('." : is(";") ? "';' stands only between the arguments of a function." : "An operator is missing, such as + or *."};
            }

        private:
            using Operator = Term::Operator;
            [[nodiscard]] bool is(std::string_view sign) const { return token_.kind == Token::Kind::Sign && token_.text == sign; }
            void advance() { token_ = reader_.next(); }
            void deeper()
            {
                if (++depth_ > MOST_DEPTH)
                    throw Problem{"The formula has too many brackets in brackets."};
            }

            /// The operators of a level, those that bind weakest first.
            [[nodiscard]] std::optional<Operator> operatorOf(int level) const
            {
                static const std::vector<std::vector<std::pair<std::string_view, Operator>>> LEVELS{
                    {{"=", Operator::Equal}, {"<>", Operator::NotEqual}, {"<", Operator::Less}, {">", Operator::Greater}, {"<=", Operator::AtMost}, {">=", Operator::AtLeast}},
                    {{"&", Operator::Join}},
                    {{"+", Operator::Add}, {"-", Operator::Subtract}},
                    {{"*", Operator::Multiply}, {"/", Operator::Divide}},
                    {{"^", Operator::Power}}};
                for (const auto& [sign, which] : LEVELS[static_cast<std::size_t>(level)])
                    if (is(sign))
                        return which;
                return std::nullopt;
            }

            Term chain(int level)
            {
                if (level == 5)
                    return sign();
                Term first = chain(level + 1);
                if (!operatorOf(level))
                    return first;
                Term result;
                result.kind = Term::Kind::Chain;
                result.parts.push_back(std::move(first));
                while (const auto which = operatorOf(level))
                {
                    advance();
                    result.operators.push_back(*which);
                    result.parts.push_back(chain(level + 1));
                }
                return result;
            }

            /// Binds stronger than ^, as in other spreadsheets: -2^2 is 4.
            Term sign()
            {
                bool isNegative = false;
                for (; is("-") || is("+"); advance())
                    isNegative = isNegative != is("-");
                Term term = primary();
                int percents = 0;
                for (; is("%"); advance())
                    if (++percents > 3)
                        throw Problem{"There are too many '%'."};
                const auto around = [&](Term::Kind kind) {
                    Term outer;
                    outer.kind = kind;
                    outer.parts.push_back(std::move(term));
                    term = std::move(outer);
                };
                for (; percents > 0; --percents)
                    around(Term::Kind::Percent);
                if (isNegative)
                    around(Term::Kind::Negative);
                return term;
            }

            Term primary()
            {
                Term term;
                const Token token = token_;
                switch (token.kind)
                {
                case Token::Kind::Number:
                    term.kind = Term::Kind::Constant;
                    term.constant = Value::of(token.number);
                    advance();
                    return term;
                case Token::Kind::Text:
                    term.kind = Term::Kind::Constant;
                    term.constant = Value::of(token.text);
                    advance();
                    return term;
                case Token::Kind::Error:
                    term.kind = Term::Kind::Constant;
                    term.constant = Value::error(token.text.c_str());
                    advance();
                    return term;
                case Token::Kind::Cells:
                    term.kind = Term::Kind::Cells;
                    term.reference = formula_.references.size();
                    formula_.references.push_back(token.reference);
                    advance();
                    return term;
                case Token::Kind::Name: return name();
                case Token::Kind::Sign:
                    if (is("("))
                    {
                        advance();
                        deeper();
                        term = chain(0);
                        close();
                        return term;
                    }
                    if (is(")") || is(";"))
                        throw Problem{"Something is missing before '" + token.text + "'."};
                    throw Problem{"Something is missing before or after '" + token.text + "'."};
                case Token::Kind::End: break;
                }
                throw Problem{"The formula is not finished."};
            }

            void close()
            {
                if (!is(")"))
                    throw Problem{token_.kind == Token::Kind::End ? "A ')' is missing." : is(";") ? "';' stands only between the arguments of a function." : "An operator is missing, such as + or *."};
                advance();
                --depth_;
            }

            Term name()
            {
                const std::string text = token_.text, folded = foldCase(text);
                advance();
                Term term;
                if (!is("("))
                {
                    if (folded != "true" && folded != "false")
                        throw Problem{"'" + text + "' is neither a cell nor a function. A text stands in \" \".", "#NAME?"};
                    term.kind = Term::Kind::Constant;
                    term.constant = Value::truth(folded == "true");
                    return term;
                }
                advance();
                deeper();
                term.kind = Term::Kind::Call;
                term.function = functionNamed(text);
                if (term.function == nullptr)
                    throw Problem{"There is no function '" + text + "'.", "#NAME?"};
                while (!is(")"))
                {
                    term.parts.push_back(is(";") ? Term() : chain(0));
                    if (!is(";"))
                        break;
                    advance();
                    if (is(")"))
                        term.parts.emplace_back();
                }
                close();
                const auto count = static_cast<int>(term.parts.size());
                if (count < term.function->least || (term.function->most >= 0 && count > term.function->most))
                    throw Problem{std::string(term.function->name) + " is written as " + term.function->name + "(" + term.function->arguments + ")."};
                return term;
            }

            Reader reader_;
            Formula& formula_;
            Token token_;
            int depth_ = 0;
        };

        std::string pointText(const Reference::Point& point, bool withRow)
        {
            std::string text = (point.isColumnFixed ? "$" : "") + columnName(point.column);
            if (withRow)
                text += (point.isRowFixed ? "$" : "") + std::to_string(point.row + 1);
            return text;
        }
    }

    std::string Reference::text() const
    {
        std::string result;
        if (!sheet.empty())
        {
            const bool isPlain = !isDigit(sheet.front()) && std::ranges::all_of(sheet, isNamePart);
            result = (isPlain ? sheet : "'" + sheet + "'") + ".";
        }
        result += pointText(from, !isColumns);
        return isRange ? result + ":" + pointText(to, !isColumns) : result;
    }

    std::string withReferences(const std::string& formula, const std::function<bool(Reference&)>& change)
    {
        if (!isFormula(formula))
            return formula;
        std::string result;
        std::size_t done = 0;
        try
        {
            Reader reader(formula);
            for (Token token = reader.next(); token.kind != Token::Kind::End; token = reader.next())
            {
                if (token.kind != Token::Kind::Cells)
                    continue;
                const std::string before = token.reference.text();
                const bool isThere = change(token.reference);
                if (const std::string now = isThere ? token.reference.text() : "#REF!"; now != before)
                {
                    result += formula.substr(done, token.begin - done) + now;
                    done = token.end;
                }
            }
        }
        catch (const Problem&)
        {
            return formula; // nobody knows what it means
        }
        return result + formula.substr(done);
    }

    namespace
    {
        /// What stands in no function: that may leave its arguments out.
        void findNeeded(const Term& term, Formula& formula)
        {
            if (term.kind == Term::Kind::Cells && !formula.references[term.reference].isRange)
                formula.needed.push_back(term.reference);
            if (term.kind != Term::Kind::Call)
                for (const Term& part : term.parts)
                    findNeeded(part, formula);
        }
    }

    std::shared_ptr<const Formula> formulaOf(const std::string& text)
    {
        static std::unordered_map<std::string, std::shared_ptr<const Formula>> known;
        if (const auto found = known.find(text); found != known.end())
            return found->second;
        auto formula = std::make_shared<Formula>();
        try
        {
            Parser(text, *formula).run();
            findNeeded(formula->root, *formula);
        }
        catch (const Problem& problem)
        {
            formula->root = {};
            formula->references.clear();
            formula->problem = problem.text;
            formula->error = problem.error;
        }
        if (known.size() > 40'000)
            known.clear();
        known.emplace(text, formula);
        return formula;
    }

    std::string problemOfFormula(const std::string& formula) { return isFormula(formula) ? formulaOf(formula)->problem : std::string(); }

    // --- values -------------------------------------------------------------------------------------------------------

    double numberOf(const Value& value)
    {
        switch (value.kind)
        {
        case Value::Kind::Empty: return 0;
        case Value::Kind::Number:
        case Value::Kind::Boolean: return value.number;
        case Value::Kind::Text:
            if (const Value read = valueOf(value.text); read.isNumber())
                return read.number;
            break;
        case Value::Kind::Error: break;
        }
        throw Fault{"#VALUE!"};
    }

    std::string textOf(const Value& value) { return value.shown(); }

    bool truthOf(const Value& value)
    {
        if (value.isText())
        {
            const std::string folded = foldCase(value.text);
            if (folded == "true" || folded == "false")
                return folded == "true";
        }
        return numberOf(value) != 0;
    }

    bool nearlyEqual(double a, double b) { return a == b || std::abs(a - b) <= 4e-15 * std::max(std::abs(a), std::abs(b)); }

    int compare(const Value& a, const Value& b)
    {
        // Nothing is as good as 0, "" and FALSE.
        const auto filled = [](const Value& value, const Value& other) {
            if (!value.isEmpty())
                return value;
            return other.isText() ? Value::of(std::string()) : other.kind == Value::Kind::Boolean ? Value::truth(false) : Value::of(0.0);
        };
        const Value first = filled(a, b), second = filled(b, a);
        if (first.isText() && second.isText())
        {
            const std::string x = foldCase(first.text), y = foldCase(second.text);
            if (x == y)
                return 0;
            const std::string plainX = searchKey(x), plainY = searchKey(y);
            return plainX == plainY ? x.compare(y) : plainX.compare(plainY);
        }
        if (first.kind == second.kind && nearlyEqual(first.number, second.number))
            return 0;
        return compareForOrder(first, second);
    }

    // --- the calculation ----------------------------------------------------------------------------------------------

    namespace
    {
        using Shape = Value::Shape;
        bool isDayLike(const Value& value) { return value.isNumber() && (value.shape == Shape::Day || value.shape == Shape::Moment); }

        Value calculated(Term::Operator which, const Value& a, const Value& b)
        {
            using Operator = Term::Operator;
            switch (which)
            {
            case Operator::Join:
            {
                const std::string first = textOf(a), second = textOf(b);
                if (first.size() + second.size() > MOST_RESULT)
                    throw Fault{"#VALUE!"};
                return Value::of(first + second);
            }
            case Operator::Equal: return Value::truth(compare(a, b) == 0);
            case Operator::NotEqual: return Value::truth(compare(a, b) != 0);
            case Operator::Less: return Value::truth(compare(a, b) < 0);
            case Operator::Greater: return Value::truth(compare(a, b) > 0);
            case Operator::AtMost: return Value::truth(compare(a, b) <= 0);
            case Operator::AtLeast: return Value::truth(compare(a, b) >= 0);
            default: break;
            }
            // A day in quotation marks counts as a day, too.
            const auto read = [](const Value& value) { return value.isText() ? valueOf(value.text) : value; };
            const Value first = read(a), second = read(b);
            const double x = numberOf(first), y = numberOf(second);
            switch (which)
            {
            case Operator::Multiply: return Value::of(x * y);
            case Operator::Divide:
                if (y == 0)
                    throw Fault{"#DIV/0!"};
                return Value::of(x / y);
            case Operator::Power:
                if (x == 0 && y == 0)
                    return Value::of(1.0);
                return Value::of(std::pow(x, y)); // what is no number becomes #NUM!
            default: break;
            }
            const bool isSum = which == Operator::Add;
            double result = isSum ? x + y : x - y;
            if (std::abs(result) <= 4e-16 * std::max(std::abs(x), std::abs(y)))
                result = 0; // 0.3-0.2-0.1
            Shape shape = Shape::Plain;
            if (isDayLike(first) != isDayLike(second) && (isSum || isDayLike(first)))
            {
                const bool hasTime = first.shape == Shape::Moment || second.shape == Shape::Moment || first.shape == Shape::Time || second.shape == Shape::Time;
                shape = hasTime ? Shape::Moment : Shape::Day;
            }
            else if (first.shape == Shape::Time && second.shape == Shape::Time)
                shape = Shape::Time;
            else if ((first.shape == Shape::Time && !isDayLike(second)) || (second.shape == Shape::Time && !isDayLike(first)))
                shape = Shape::Time;
            else if (first.shape == Shape::Percent && second.shape == Shape::Percent)
                shape = Shape::Percent;
            return Value::of(result, shape);
        }
    }

    std::optional<Area> Evaluation::areaOf(const Calculator& calculator, const Reference& reference, int sheet)
    {
        Area area;
        area.sheet = reference.sheet.empty() ? sheet : calculator.sheetOf(reference.sheet);
        if (area.sheet < 0)
            return std::nullopt;
        const Sheet& of = *calculator.book()[static_cast<std::size_t>(area.sheet)];
        area.top = reference.isColumns ? 0 : std::min(reference.from.row, reference.to.row);
        area.bottom = reference.isColumns ? of.rowCount() - 1 : std::max(reference.from.row, reference.to.row);
        area.left = std::min(reference.from.column, reference.to.column);
        area.right = std::max(reference.from.column, reference.to.column);
        if (reference.isRange) // a single cell outside of the sheet is an empty one
        {
            area.bottom = std::min(area.bottom, of.rowCount() - 1);
            area.right = std::min(area.right, of.columnCount() - 1);
        }
        return area;
    }

    Operand Evaluation::operand(const Term& term)
    {
        switch (term.kind)
        {
        case Term::Kind::Missing: return Value();
        case Term::Kind::Constant: return term.constant;
        case Term::Kind::Cells:
            if (const auto area = areaOf(calculator_, formula_.references[term.reference], sheet_))
                return *area;
            throw Fault{"#REF!"};
        case Term::Kind::Call:
        {
            Operand result = term.function->run(Arguments(*this, term.parts));
            if (const auto* value = std::get_if<Value>(&result); value != nullptr && value->isText() && value->text.size() > MOST_RESULT)
                throw Fault{"#VALUE!"};
            return result;
        }
        case Term::Kind::Negative:
        case Term::Kind::Percent:
        {
            const Value value = single(term.parts.front());
            if (value.isError())
                return value;
            const double number = numberOf(value);
            if (term.kind == Term::Kind::Percent)
                return Value::of(number / 100, Shape::Percent);
            return Value::of(-number, value.shape == Shape::Percent ? Shape::Percent : Shape::Plain);
        }
        case Term::Kind::Chain:
        {
            Value result = single(term.parts.front());
            for (std::size_t i = 0; i < term.operators.size() && !result.isError(); ++i)
            {
                const Value next = single(term.parts[i + 1]);
                if (next.isError())
                    return next;
                result = calculated(term.operators[i], result, next);
            }
            return result;
        }
        }
        return Value();
    }

    Value Evaluation::single(const Term& term)
    {
        const Operand found = operand(term);
        if (const auto* value = std::get_if<Value>(&found))
            return *value;
        const Area& area = std::get<Area>(found);
        if (!area.isSingle())
            throw Fault{"#VALUE!"}; // several cells where one is meant
        return cell(area.sheet, {area.top, area.left});
    }

    Value Evaluation::result()
    {
        if (!formula_.problem.empty())
            return Value::error(formula_.error);
        try
        {
            Value value = single(formula_.root);
            return value.isEmpty() ? Value::of(0.0) : value; // =A1 of an empty cell, as elsewhere
        }
        catch (const Fault& fault)
        {
            return Value::error(fault.name);
        }
    }

    int Arguments::count() const { return static_cast<int>(terms_.size()); }
    bool Arguments::has(int index) const { return index < count() && terms_[static_cast<std::size_t>(index)].kind != Term::Kind::Missing; }
    Operand Arguments::operand(int index) const { return evaluation_.operand(terms_.at(static_cast<std::size_t>(index))); }
    Value Arguments::anyValue(int index) const
    {
        try
        {
            return evaluation_.single(terms_.at(static_cast<std::size_t>(index)));
        }
        catch (const Fault& fault)
        {
            return Value::error(fault.name);
        }
    }
    namespace
    {
        /// The name of an error that is a value, for a Fault, which has no memory of its own.
        const char* lasting(const std::string& error)
        {
            for (const char* known : {"#REF!", "#N/A", "#VALUE!", "#DIV/0!", "#NAME?", "#NUM!", "#CYCLE!"})
                if (error == known)
                    return known;
            return "#ERROR!";
        }
    }
    Value Arguments::value(int index) const
    {
        Value value = evaluation_.single(terms_.at(static_cast<std::size_t>(index)));
        if (value.isError())
            throw Fault{lasting(value.text)};
        return value;
    }
    double Arguments::number(int index) const { return numberOf(value(index)); }
    int Arguments::integer(int index) const
    {
        const double number = std::trunc(this->number(index));
        if (!(std::abs(number) < 2e9))
            throw Fault{"#NUM!"};
        return static_cast<int>(number);
    }
    std::string Arguments::text(int index) const { return textOf(value(index)); }
    bool Arguments::truth(int index) const { return truthOf(value(index)); }
    Area Arguments::area(int index) const
    {
        const Operand found = operand(index);
        if (const auto* area = std::get_if<Area>(&found))
            return *area;
        throw Fault{"#VALUE!"};
    }
    const Value& Arguments::at(const Area& area, int row, int column) const
    {
        // Most functions go down a column, or along the only row.
        const Place place{area.top + row, area.left + column};
        const Area next = area.height() > 1 ? Area{area.sheet, place.row, place.column, area.bottom, place.column} : Area{area.sheet, place.row, place.column, place.row, area.right};
        return evaluation_.cell(area.sheet, place, &next);
    }
    void Arguments::each(int index, const std::function<void(const Value&, bool)>& action) const
    {
        const Operand found = operand(index);
        const auto check = [](const Value& value) -> const Value& {
            if (value.isError())
                throw Fault{lasting(value.text)};
            return value;
        };
        if (const auto* value = std::get_if<Value>(&found))
            return action(check(*value), false);
        const Area& area = std::get<Area>(found);
        for (int row = 0; row < area.height(); ++row)
            for (int column = 0; column < area.width(); ++column)
            {
                const Area next{area.sheet, area.top + row, area.left, area.bottom, area.right};
                action(check(evaluation_.cell(area.sheet, {area.top + row, area.left + column}, &next)), true);
            }
    }
    Place Arguments::place() const { return evaluation_.place(); }

    // --- the calculator -----------------------------------------------------------------------------------------------

    Calculator::Calculator(Book book) : book_(std::move(book)), slots_(book_.size()) {}
    Calculator::~Calculator() = default;

    int Calculator::sheetOf(const std::string& name) const
    {
        const std::string wanted = foldCase(name);
        for (std::size_t i = 0; i < book_.size(); ++i)
            if (foldCase(book_[i]->name) == wanted)
                return static_cast<int>(i);
        return -1;
    }

    Calculator::Slot* Calculator::slot(int sheet, const Place& place)
    {
        const Sheet& of = *book_[static_cast<std::size_t>(sheet)];
        if (place.row < 0 || place.row >= of.rowCount() || place.column < 0)
            return nullptr;
        const auto& cells = of.rows[static_cast<std::size_t>(place.row)];
        if (!cells || place.column >= static_cast<int>(cells->size()))
            return nullptr;
        auto& rows = slots_[static_cast<std::size_t>(sheet)];
        if (rows.empty())
            rows.resize(static_cast<std::size_t>(of.rowCount()));
        auto& row = rows[static_cast<std::size_t>(place.row)];
        if (row.empty())
            row.resize(cells->size());
        return &row[static_cast<std::size_t>(place.column)];
    }

    /// Ends the calculation of a formula that has asked for a cell whose value is not known yet.
    struct Calculator::Needed
    {
        Key key;
        Area next;
    };

    const Value& Calculator::value(int sheet, const Place& place, const Area* next)
    {
        static const Value nothing;
        Slot* const found = slot(sheet, place);
        if (found == nullptr)
            return nothing;
        if (found->state != Slot::State::Known)
        {
            const std::string& text = book_[static_cast<std::size_t>(sheet)]->cell(place).text;
            if (isFormula(text))
            {
                if (isCalculating_)
                    throw Needed{{sheet, place}, next != nullptr ? *next : Area()}; // it comes first, and the formula that asks for it is calculated again
                calculate({sheet, place});
            }
            else
            {
                found->value = valueOf(text);
                found->state = Slot::State::Known;
            }
        }
        return found->value;
    }

    /// A formula that is being calculated.
    struct Calculator::Step
    {
        Key key;
        std::shared_ptr<const Formula> formula;
        bool isNeeded; ///< the step before has asked for its value; else it is only calculated ahead
        std::size_t done = 0; ///< of the cells that the formula needs in any case
        /// @name The cells that it goes through, and how many of them are calculated before it is begun again
        /// @{
        Area area;
        int row = 0, column = 0, left = 0, many = 16;
        /// @}
    };

    std::optional<Calculator::Key> Calculator::ahead(Step& step)
    {
        const auto isWaiting = [&](int sheet, const Place& place) {
            const Slot* const found = slot(sheet, place);
            return found != nullptr && found->state == Slot::State::Unknown && !found->isPostponed && isFormula(book_[static_cast<std::size_t>(sheet)]->cell(place).text);
        };
        while (step.done < step.formula->needed.size())
            if (const auto area = Evaluation::areaOf(*this, step.formula->references[step.formula->needed[step.done++]], step.key.sheet))
                if (const Place place{area->top, area->left}; isWaiting(area->sheet, place))
                    return Key{area->sheet, place};
        for (; step.left > 0 && step.row <= step.area.bottom; ++step.row, step.column = step.area.left)
            while (step.left > 0 && step.column <= step.area.right)
                if (const Place place{step.row, step.column++}; isWaiting(step.area.sheet, place))
                {
                    --step.left;
                    return Key{step.area.sheet, place};
                }
        return std::nullopt;
    }

    void Calculator::calculate(const Key& key)
    {
        // The formulas that wait for others are held here and not on the stack of the program, so a chain over thousands of rows is
        // no trouble. A formula that asks for a cell without a value is begun again when the cell has one. If it goes through many cells,
        // more and more of them are calculated at once, but never many more than it has asked for: what an IF leaves out costs neither
        // time nor memory, and makes no circle.
        constexpr std::size_t MOST_TEXTS = 64'000'000, SHORT = 256;
        std::vector<Step> path;
        const auto begin = [&](const Key& next, bool isNeeded) {
            path.push_back({next, formulaOf(book_[static_cast<std::size_t>(next.sheet)]->cell(next.place).text), isNeeded, 0, {}});
            slot(next.sheet, next.place)->state = Slot::State::OnPath;
        };
        const auto slotOf = [&](const Step& step) -> Slot& { return *slot(step.key.sheet, step.key.place); };
        const auto calculated = [&](const Step& step) -> std::optional<Needed> {
            struct Mark
            {
                bool& isSet;
                explicit Mark(bool& flag) : isSet(flag) { isSet = true; }
                ~Mark() { isSet = false; }
            } const mark(isCalculating_);
            try
            {
                Slot& own = slotOf(step);
                own.value = Evaluation(*this, *step.formula, step.key.sheet, step.key.place).result();
                own.state = Slot::State::Known;
                if (own.value.isText() && own.value.text.size() > SHORT)
                {
                    if (textBytes_ + own.value.text.size() > MOST_TEXTS)
                        own.value = Value::error("#VALUE!"); // many long texts would take all memory as well
                    else
                        textBytes_ += own.value.text.size();
                }
                return std::nullopt;
            }
            catch (const Needed& needed)
            {
                return needed;
            }
        };
        begin(key, true);
        while (!path.empty())
        {
            if (const auto next = ahead(path.back()))
            {
                begin(*next, false);
                continue;
            }
            const auto needed = calculated(path.back());
            if (!needed)
            {
                path.pop_back();
                continue;
            }
            if (!needed->next.isEmpty())
            {
                Step& own = path.back();
                own.area = needed->next;
                own.row = own.area.top;
                own.column = own.area.left;
                own.left = own.many;
                own.many = std::min(own.many * 2, 1 << 24);
            }
            const Slot* const wanted = slot(needed->key.sheet, needed->key.place);
            if (wanted->state != Slot::State::OnPath)
            {
                begin(needed->key, true);
                continue;
            }
            std::size_t first = path.size() - 1;
            while (&slotOf(path[first]) != wanted)
                --first;
            const auto from = path.begin() + static_cast<std::ptrdiff_t>(first);
            if (std::all_of(from + 1, path.end(), [](const Step& step) { return step.isNeeded; }))
            {
                // All cells from there on need each other.
                std::for_each(from, path.end(), [&](const Step& step) {
                    slotOf(step).value = Value::error("#CYCLE!");
                    slotOf(step).state = Slot::State::Known;
                });
                path.erase(from, path.end());
                continue;
            }
            // One in between was only calculated ahead, and maybe nobody needs it. The wanted cell goes on without it.
            std::for_each(from + 1, path.end(), [&](const Step& step) {
                slotOf(step).state = Slot::State::Unknown;
                slotOf(step).isPostponed = true;
            });
            path.erase(from + 1, path.end());
        }
    }

    Value Calculator::evaluate(const std::string& formula, int sheet, const Place& place)
    {
        const auto parsed = formulaOf(formula);
        return Evaluation(*this, *parsed, sheet, place).result();
    }
}
