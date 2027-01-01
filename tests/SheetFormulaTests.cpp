#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <map>
#include <random>
#include <set>

#include "treemd/core/sheet/SheetChart.hpp"
#include "treemd/core/sheet/SheetFormula.hpp"

using namespace treemd::core;
using namespace treemd::core::sheet;

namespace
{
    /// Sheets in memory whose cells are written as "B2".
    class FormulaTest : public ::testing::Test
    {
    protected:
        Store store{":memory:"};
        Workbook book{store, store.createTree("Home").id};
        int now = book.addSheet("Data");

        static Place at(const std::string& name)
        {
            const auto digits = name.find_first_of("0123456789");
            return {std::stoi(name.substr(digits)) - 1, *columnOf(name.substr(0, digits))};
        }
        void write(const std::string& place, const std::string& text) { book.change(now, {{at(place), text, std::nullopt}}); }
        void column(const std::string& name, const std::vector<std::string>& texts)
        {
            std::vector<Change> changes;
            for (std::size_t i = 0; i < texts.size(); ++i)
                changes.push_back({{static_cast<int>(i), *columnOf(name)}, texts[i], std::nullopt});
            book.change(now, changes);
        }
        std::string text(const std::string& place) { return book.sheet(now).cell(at(place)).text; }
        std::string shown(const std::string& place) { return book.shown(now, at(place)); }
        /// What a formula in J10 shows.
        std::string of(const std::string& formula)
        {
            Calculator calculator(book.sheets());
            return calculator.evaluate("=" + formula, now, {9, 9}).shown();
        }
    };
}

TEST_F(FormulaTest, Operators)
{
    EXPECT_EQ(of("1+2*3"), "7");
    EXPECT_EQ(of("(1+2)*3"), "9");
    EXPECT_EQ(of("10-4-3"), "3");
    EXPECT_EQ(of("2^3^2"), "64") << "from the left, as elsewhere";
    EXPECT_EQ(of("-2^2"), "4");
    EXPECT_EQ(of("2--3"), "5");
    EXPECT_EQ(of("50%*8"), "4");
    EXPECT_EQ(of("0.1+0.2"), "0.3");
    EXPECT_EQ(of("0.3-0.2-0.1"), "0");
    EXPECT_EQ(of("0.1+0.2=0.3"), "TRUE");
    EXPECT_EQ(of("\"a\"&\"b\"&1+1"), "ab2");
    EXPECT_EQ(of("\"say \"\"hi\"\"\""), "say \"hi\"");
    EXPECT_EQ(of("\"Abc\"=\"abc\""), "TRUE");
    EXPECT_EQ(of("3>\"text\""), "FALSE");
    EXPECT_EQ(of("2<>3"), "TRUE");
    EXPECT_EQ(of("\"3,5\"*2"), "7");
    EXPECT_EQ(of("TRUE+1"), "2");
    EXPECT_EQ(of("1/0"), "#DIV/0!");
    EXPECT_EQ(of("\"x\"+1"), "#VALUE!");
    EXPECT_EQ(of("1e3+.5"), "1000.5");
    EXPECT_EQ(of("(-8)^0.5"), "#NUM!");
}

TEST_F(FormulaTest, WhatIsWrongIsExplained)
{
    EXPECT_NE(problemOfFormula("=SUM(1,2)").find("';'"), std::string::npos);
    EXPECT_NE(problemOfFormula("=3,14").find("point"), std::string::npos);
    EXPECT_NE(problemOfFormula("=SUM(1;2").find("')' is missing"), std::string::npos);
    EXPECT_NE(problemOfFormula("=FOO(1)").find("no function 'FOO'"), std::string::npos);
    EXPECT_NE(problemOfFormula("=ROUND()").find("ROUND(number; [digits])"), std::string::npos);
    EXPECT_NE(problemOfFormula("=\"a").find("at its end"), std::string::npos);
    EXPECT_NE(problemOfFormula("=apple").find("neither"), std::string::npos);
    for (const char* wrong : {"=1+", "=)", "=1 2", "=A1:B2:C3", "=?", "=;", "=$", "='a'", "=1;2", "=(1;2)", "=#X", "=*2", "=A0", "=ROUND(1;2;3)"})
        EXPECT_NE(problemOfFormula(wrong), "") << wrong;
    for (const char* right : {"=1", "= SUM( A1 ; $B$2:C3 )", "=A:A", "=if(a1;;2)", "='My sheet'.A1+Other!B2", "=PI()", "=LOG10(5)", "=STDEV.S(A1:A5)", "=#REF!+1", "plain", "=Šíp.A1"})
        EXPECT_EQ(problemOfFormula(right), "") << right;
    EXPECT_EQ(of("FOO(1)"), "#NAME?");
    EXPECT_EQ(of("1+"), "#ERROR!");
    std::string deep(200, '(');
    EXPECT_NE(problemOfFormula("=" + deep + "1" + std::string(200, ')')), "");
    std::string longOne = "=1";
    for (int i = 0; i < 3'900; ++i)
        longOne += "+1";
    EXPECT_EQ(of(longOne.substr(1)), "3901");
}

TEST_F(FormulaTest, CellsAndRanges)
{
    column("A", {"Item", "a", "b", "c"});
    column("B", {"Price", "10", "20", "", "x", "30"});
    EXPECT_EQ(of("SUM(B2:B10)"), "60");
    EXPECT_EQ(of("SUM(B:B)"), "60");
    EXPECT_EQ(of("AVERAGE(B1:B10)"), "20");
    EXPECT_EQ(of("COUNT(B1:B10)&\"/\"&COUNTA(B1:B10)&\"/\"&COUNTBLANK(B1:B10)"), "3/5/5");
    EXPECT_EQ(of("B2+$B$3"), "30");
    EXPECT_EQ(of("B4"), "0") << "an empty cell";
    EXPECT_EQ(of("B4=\"\""), "TRUE");
    EXPECT_EQ(of("B5+1"), "#VALUE!");
    EXPECT_EQ(of("B2:B3+1"), "#VALUE!");
    EXPECT_EQ(of("SUM(B3:B2)"), "30");
    EXPECT_EQ(of("Z999"), "0") << "outside of the sheet";
    book.addSheet("My sheet");
    now = 1;
    write("A2", "5");
    EXPECT_EQ(of("Data.B2+data!B3"), "30");
    now = 0;
    EXPECT_EQ(of("'My sheet'.A2*2"), "10");
    EXPECT_EQ(of("SUM('my sheet'.A1:A10)"), "5");
    EXPECT_EQ(of("Nowhere.A1"), "#REF!");
}

TEST_F(FormulaTest, FormulasNeedEachOther)
{
    write("A1", "=B1+1");
    write("B1", "=C1*2");
    write("C1", "4");
    EXPECT_EQ(shown("A1"), "9");
    write("C1", "5");
    EXPECT_EQ(shown("A1"), "11");
    write("C1", "=1/0");
    EXPECT_EQ(shown("A1"), "#DIV/0!");
    // A circle, and what needs a cell of it.
    write("C1", "=A1");
    write("D1", "=A1+1");
    write("E1", "=IFERROR(A1;\"circle\")");
    EXPECT_EQ(shown("A1") + shown("B1") + shown("C1") + shown("D1") + shown("E1"), "#CYCLE!#CYCLE!#CYCLE!#CYCLE!circle");
    write("C1", "1");
    EXPECT_EQ(shown("D1"), "4");
    write("A2", "=SUM(A1:A3)");
    EXPECT_EQ(shown("A2"), "#CYCLE!");
}

TEST_F(FormulaTest, LongChainsAreNoTrouble)
{
    book.insertRows(now, 10, MOST_ROWS - 10);
    std::vector<Change> changes{{{0, 0}, "1", std::nullopt}};
    for (int row = 1; row < MOST_ROWS; ++row)
        changes.push_back({{row, 0}, "=A" + std::to_string(row) + "+1", std::nullopt});
    book.change(now, changes);
    EXPECT_EQ(shown("A" + std::to_string(MOST_ROWS)), std::to_string(MOST_ROWS));
}

TEST_F(FormulaTest, Numbers)
{
    column("A", {"n", "3", "1", "2", "4"});
    EXPECT_EQ(of("ROUND(2.345;2)"), "2.35");
    EXPECT_EQ(of("ROUND(1.005;2)"), "1.01");
    EXPECT_EQ(of("ROUND(-2.5)"), "-3");
    EXPECT_EQ(of("ROUND(1234;-2)"), "1200");
    EXPECT_EQ(of("ROUNDUP(1.21;1)&\" \"&ROUNDDOWN(-1.29;1)&\" \"&INT(-1.5)&\" \"&TRUNC(-1.5)"), "1.3 -1.2 -2 -1");
    EXPECT_EQ(of("MOD(-7;3)&MOD(7;3)"), "21");
    EXPECT_EQ(of("CEILING(7;5)&\" \"&FLOOR(7.3;0.5)"), "10 7");
    EXPECT_EQ(of("MEDIAN(A2:A5)"), "2.5");
    EXPECT_EQ(of("MIN(A:A)&MAX(A:A)&LARGE(A:A;2)&SMALL(A:A;2)&RANK(4;A:A)"), "14321");
    EXPECT_EQ(of("PRODUCT(A2:A5)"), "24");
    EXPECT_EQ(of("SUMPRODUCT(A2:A5;A2:A5)"), "30");
    EXPECT_EQ(of("ROUND(STDEV(A2:A5);4)&\" \"&VARP(A2:A5)"), "1.291 1.25");
    EXPECT_EQ(of("SQRT(16)+ABS(-2)+POWER(2;3)+SIGN(-5)"), "13");
    EXPECT_EQ(of("ROUND(PI();4)&\" \"&ROUND(SIN(RADIANS(30));4)&\" \"&LOG(8;2)&LOG10(1000)&LN(EXP(2))"), "3.1416 0.5 332");
    EXPECT_EQ(of("SQRT(-1)"), "#NUM!");
    EXPECT_EQ(of("AVERAGE(B1:B5)"), "#DIV/0!");
}

TEST_F(FormulaTest, Conditions)
{
    column("A", {"kind", "apple", "pear", "Apple pie", "plum", "", "apple"});
    column("B", {"price", "10", "20", "30", "40", "50", "60"});
    EXPECT_EQ(of("IF(1>2;\"yes\";\"no\")&IF(1<2;\"yes\")&IF(1>2;\"yes\")"), "noyesFALSE");
    EXPECT_EQ(of("IF(TRUE;1;1/0)"), "1");
    EXPECT_EQ(of("IFS(1>2;\"a\";2>1;\"b\")&SWITCH(3;1;\"x\";3;\"y\";\"z\")&SWITCH(9;1;\"x\";\"z\")&CHOOSE(2;\"p\";\"q\")"), "byzq");
    EXPECT_EQ(of("AND(1;2>1)&OR(0;FALSE)&XOR(1;1;1)&NOT(0)"), "TRUEFALSETRUETRUE");
    EXPECT_EQ(of("IFERROR(1/0;\"-\")&IFNA(NA();\"none\")"), "-none");
    EXPECT_EQ(of("IFNA(1/0;\"none\")"), "#DIV/0!");
    EXPECT_EQ(of("COUNTIF(A2:A7;\"apple\")&COUNTIF(A2:A7;\"apple*\")&COUNTIF(A2:A7;\"p????\")&COUNTIF(A2:A7;\"<>apple\")&COUNTIF(A2:A7;\"\")"), "23041");
    EXPECT_EQ(of("COUNTIF(B2:B7;\">=30\")&COUNTIF(B2:B7;20)"), "41");
    EXPECT_EQ(of("SUMIF(A2:A7;\"apple\";B2:B7)&\" \"&SUMIF(B2:B7;\">45\")&\" \"&AVERAGEIF(A2:A7;\"apple\";B2:B7)"), "70 110 35");
    EXPECT_EQ(of("SUMIFS(B2:B7;A2:A7;\"apple\";B2:B7;\">10\")&\" \"&COUNTIFS(A2:A7;\"apple\";B2:B7;\">10\")&\" \"&AVERAGEIFS(B2:B7;A2:A7;\"p*\")"), "60 1 30");
    EXPECT_EQ(of("COUNTIFS(A2:A7;\"a\";B2:B3;1)"), "#VALUE!");
}

TEST_F(FormulaTest, LookingUp)
{
    column("A", {"name", "ann", "bob", "cyril"});
    column("B", {"age", "10", "20", "30"});
    EXPECT_EQ(of("VLOOKUP(\"Bob\";A1:B4;2;FALSE)"), "20");
    EXPECT_EQ(of("VLOOKUP(\"bo*\";A1:B4;2;0)"), "20");
    EXPECT_EQ(of("VLOOKUP(\"dan\";A1:B4;2;FALSE)"), "#N/A");
    EXPECT_EQ(of("VLOOKUP(\"bob\";A1:B4;3;FALSE)"), "#REF!");
    EXPECT_EQ(of("INDEX(A2:A4;MATCH(25;B2:B4))"), "bob");
    EXPECT_EQ(of("INDEX(A1:B4;4;2)&INDEX(A1:B1;2)&SUM(INDEX(A1:B4;0;2))"), "30age60");
    EXPECT_EQ(of("MATCH(30;B2:B4;0)"), "3");
    EXPECT_EQ(of("HLOOKUP(\"age\";A1:B4;3;FALSE)"), "20");
    EXPECT_EQ(of("XLOOKUP(20;B2:B4;A2:A4)&XLOOKUP(5;B2:B4;A2:A4;\"nobody\")"), "bobnobody");
    EXPECT_EQ(of("ROW()&COLUMN()&ROW(B3)&COLUMN(B3)&ROWS(A1:B4)&COLUMNS(A1:B4)"), "10103242");
}

TEST_F(FormulaTest, Texts)
{
    EXPECT_EQ(of("LEN(\"žluť\")&LEFT(\"žluť\";2)&RIGHT(\"žluť\")&MID(\"žluťoučký\";5;3)"), "4žlťouč");
    EXPECT_EQ(of("UPPER(\"příliš ñ abc\")&LOWER(\"ŽLUŤ\")&PROPER(\"jan ŽIŽKA\")"), "PŘÍLIŠ Ñ ABCžluťJan Žižka");
    EXPECT_EQ(of("TRIM(\"  a   b \")&\"|\"&CONCAT(\"x\";1)&TEXTJOIN(\", \";TRUE;\"a\";\"\";\"b\")"), "a b|x1a, b");
    EXPECT_EQ(of("SUBSTITUTE(\"a-b-c\";\"-\";\"+\")&SUBSTITUTE(\"a-b-c\";\"-\";\"+\";2)&REPLACE(\"abcdef\";2;3;\"X\")"), "a+b+ca-b+caXef");
    EXPECT_EQ(of("FIND(\"b\";\"žab\")&SEARCH(\"B\";\"žab\")&SEARCH(\"?b\";\"žab\")"), "332");
    EXPECT_EQ(of("FIND(\"x\";\"abc\")"), "#VALUE!");
    EXPECT_EQ(of("EXACT(\"a\";\"A\")&REPT(\"ab\";3)&VALUE(\"3,5\")"), "FALSEababab3.5");
    EXPECT_EQ(of("REPT(\"abc\";1000000)"), "#VALUE!");
    EXPECT_EQ(of("TEXT(1234.5;\"0.00\")&\"|\"&TEXT(1234567;\"# ##0\")&\"|\"&TEXT(0.256;\"0 %\")&\"|\"&TEXT(5;\"000\")&\"|\"&TEXT(1.5;\"0.## Kč\")"), "1234.50|1 234 567|26 %|005|1.5 Kč");
}

TEST_F(FormulaTest, DaysAndTimes)
{
    column("A", {"day", "2026-12-24", "18:30", "31.1.2026"});
    EXPECT_EQ(of("A2+7"), "2026-12-31");
    EXPECT_EQ(of("DATE(2026;12;27)-A2"), "3");
    EXPECT_EQ(of("A2+A3"), "2026-12-24 18:30");
    EXPECT_EQ(of("A3+\"1:15\""), "19:45");
    EXPECT_EQ(of("A3*24"), "18.5");
    EXPECT_EQ(of("MAX(A2;A4)"), "2026-12-24");
    EXPECT_EQ(of("YEAR(A2)&MONTH(A2)&DAY(A2)&HOUR(A3)&MINUTE(A3)"), "202612241830");
    EXPECT_EQ(of("EDATE(A4;1)&\" \"&EOMONTH(A4;1)&\" \"&DATE(2026;14;1)"), "2026-02-28 2026-02-28 2027-02-01");
    EXPECT_EQ(of("WEEKDAY(A2)&WEEKDAY(A2;2)&ISOWEEKNUM(A2)&\" \"&ISOWEEKNUM(DATE(2027;1;1))"), "5452 53");
    EXPECT_EQ(of("DAYS(A2;A4)&\" \"&DATEDIF(A4;A2;\"m\")&\" \"&NETWORKDAYS(DATE(2026;12;21);DATE(2026;12;27))"), "327 10 5");
    EXPECT_EQ(of("TEXT(A2;\"DD.MM.YYYY\")&TEXT(A3;\" HH:MM\")"), "24.12.2026 18:30");
    EXPECT_EQ(of("AND(TODAY()>A4;NOW()>=TODAY();NOW()<TODAY()+1)"), "TRUE");
    EXPECT_EQ(of("A2>DATE(2026;1;1)"), "TRUE");
    EXPECT_EQ(of("ISNUMBER(A2)&ISTEXT(A1)&ISBLANK(B1)&ISERROR(1/0)&ISNA(NA())&ISEVEN(4)&ISODD(4)"), "TRUETRUETRUETRUETRUETRUEFALSE");
}

TEST_F(FormulaTest, AllFunctionsHaveTheirOwnNames)
{
    std::set<std::string> names;
    for (const auto& each : functionList())
        EXPECT_TRUE(names.insert(each.name).second) << each.name;
    EXPECT_GE(names.size(), 60u);
}

TEST_F(FormulaTest, ReferencesMoveWhenAFormulaIsCopied)
{
    EXPECT_EQ(movedText("=A1+$A$1+A$1+$A1 & \"A1\"", {0, 0}, {2, 1}), "=B3+$A$1+B$1+$A3 & \"A1\"");
    EXPECT_EQ(movedText("=SUM( b2:B5 ;A:A)", {0, 0}, {1, 1}), "=SUM( C3:C6 ;B:B)");
    EXPECT_EQ(movedText("='My sheet'.A1", {0, 0}, {1, 0}), "='My sheet'.A2");
    EXPECT_EQ(movedText("=A1", {1, 0}, {0, 0}), "=#REF!");
    EXPECT_EQ(movedText("A1", {0, 0}, {5, 5}), "A1");
    EXPECT_EQ(movedText("=A1+", {0, 0}, {1, 0}), "=A2+");
}

TEST_F(FormulaTest, ReferencesFollowTheRowsAndColumns)
{
    book.addSheet("Other");
    now = 1;
    write("A1", "=SUM(Data.B2:B5)+Data.$C$4");
    now = 0;
    write("A1", "=B5&\"B5\"");
    write("A2", "=SUM(B:B)");
    book.insertRows(0, 2, 2);
    EXPECT_EQ(text("A1"), "=B7&\"B5\"");
    now = 1;
    EXPECT_EQ(text("A1"), "=SUM(Data.B2:B7)+Data.$C$6");
    now = 0;
    book.insertColumns(0, 1, 1);
    EXPECT_EQ(text("A1") + text("A2"), "=C7&\"B5\"=SUM(C:C)");
    book.removeRows(0, {6, 7});
    EXPECT_EQ(text("A1"), "=#REF!&\"B5\"");
    now = 1;
    EXPECT_EQ(text("A1"), "=SUM(Data.C2:C6)+Data.$D$6");
    book.removeColumns(0, {2});
    EXPECT_EQ(text("A1"), "=SUM(#REF!)+Data.$C$6");
    book.renameSheet(0, "New data");
    EXPECT_EQ(text("A1"), "=SUM(#REF!)+'New data'.$C$6");
    book.removeSheet(0);
    now = 0;
    EXPECT_EQ(text("A1"), "=SUM(#REF!)+#REF!");
    book.undo();
    now = 1;
    EXPECT_EQ(text("A1"), "=SUM(#REF!)+'New data'.$C$6");
    Workbook again(store, book.treeId());
    EXPECT_EQ(again.sheet(1).cell({0, 0}).text, text("A1"));
}

TEST_F(FormulaTest, RulesAreKept)
{
    using Kind = Rule::Kind;
    using Check = Rule::Test;
    column("A", {"n", "5", "500", "7"});
    book.setRule(now, 0, {Kind::Integer, Check::Between, "1", "10", false});
    EXPECT_NE(book.problemAt(now, at("A3")), "") << "what was there before is only marked";
    EXPECT_EQ(book.problemAt(now, at("A2")) + book.problemAt(now, at("A1")) + book.problemAt(now, at("A9")), "");
    for (const char* wrong : {"11", "2.5", "x", "=5*5", "TRUE", "2026-01-01"})
        EXPECT_THROW(write("A2", wrong), ModelError) << wrong;
    EXPECT_EQ(text("A2"), "5");
    write("A2", "=2*3");
    write("A3", "10");
    write("A1", "Heading");
    // A row may be emptied, but not only the cell that has to be there.
    write("B2", "x");
    EXPECT_THROW(write("A2", ""), ModelError);
    book.change(now, {{at("A2"), "", std::nullopt}, {at("B2"), "", std::nullopt}});
    write("B2", "x"); // the other cells of the row come one after the other
    EXPECT_NE(book.problemAt(now, at("A2")), "");

    book.setRule(now, 1, {Kind::List, Check::None, "open\ndone", "", true});
    write("B3", "Done");
    EXPECT_THROW(write("B3", "maybe"), ModelError);
    book.setRule(now, 2, {Kind::Length, Check::AtMost, "4", "", true});
    write("C3", "žluť");
    EXPECT_THROW(write("C3", "yellow"), ModelError);
    book.setRule(now, 3, {Kind::Date, Check::AtLeast, "1.1.2026", "", true});
    write("D3", "2026-01-01");
    EXPECT_THROW(write("D3", "31.12.2025"), ModelError);
    EXPECT_THROW(write("D3", "46023"), ModelError) << "a number is no day";
    book.setRule(now, 4, {Kind::Time, Check::Less, "12:00", "", true});
    write("E3", "11:59");
    EXPECT_THROW(write("E3", "12:00"), ModelError);
    book.setRule(now, 5, {Kind::Decimal, Check::NotEqual, "0", "", true});
    write("F3", "3,14");
    EXPECT_THROW(write("F3", "0"), ModelError);
    // For each row its own cells.
    book.setRule(now, 6, {Kind::Custom, Check::None, "=G2>F2", "", true});
    write("G3", "4");
    EXPECT_THROW(write("G3", "3"), ModelError);
    EXPECT_THROW(book.setRule(now, 6, {Kind::Custom, Check::None, "=G2>", "", true}), ModelError);
    book.insertColumns(now, 0, 1);
    EXPECT_EQ(book.sheet(now).columns[7].rule.first, "=H2>G2");
    book.insertRows(now, 1, 1);
    EXPECT_EQ(book.sheet(now).columns[7].rule.first, "=H2>G2");
    EXPECT_EQ(book.problemAt(now, at("H4")), "");
}

TEST_F(FormulaTest, AViewShowsTheRowsInItsOwnOrder)
{
    column("A", {"name", "pear", "apple", "", "Fig", "apple"});
    column("B", {"n", "=1+2", "10", "", "2", "1"});
    EXPECT_EQ(shownRows(book, now), (std::vector<int>{1, 2, 3, 4, 5, 6, 7, 8, 9}));
    book.setSort(now, Sort{1, false});
    EXPECT_EQ(shownRows(book, now), (std::vector<int>{5, 4, 1, 2, 3, 6, 7, 8, 9}));
    book.setSort(now, Sort{1, true});
    EXPECT_EQ(shownRows(book, now), (std::vector<int>{2, 1, 4, 5, 3, 6, 7, 8, 9})) << "empty rows are always the last ones";
    book.setSort(now, Sort{0, false});
    EXPECT_EQ(shownRows(book, now), (std::vector<int>{2, 5, 4, 1, 3, 6, 7, 8, 9})) << "equal ones as in the sheet";
    book.setFilter(now, 0, std::set<std::string>{"apple"});
    EXPECT_EQ(shownRows(book, now), (std::vector<int>{2, 5, 3, 6, 7, 8, 9}));
    book.setFilter(now, 1, std::set<std::string>{"3", "10"});
    EXPECT_EQ(shownRows(book, now), (std::vector<int>{2, 3, 6, 7, 8, 9}));
    EXPECT_EQ(text("A2"), "pear") << "the sheet itself stays as it is";
    book.clearFilters(now);
    book.setSort(now, std::nullopt);
    EXPECT_EQ(shownRows(book, now), (std::vector<int>{1, 2, 3, 4, 5, 6, 7, 8, 9}));
}

TEST_F(FormulaTest, ChartsTakeTheirNumbersFromTheCells)
{
    column("A", {"Month", "May", "June", "May", "", "Sum"});
    column("B", {"Income", "10", "x", "=B2*2", "", "30"});
    column("C", {"Costs", "3", "4", "-5", "", "2"});
    Chart chart = suggestedChart(book, now, {0}, {1});
    EXPECT_EQ(chart.labels, 0);
    EXPECT_EQ(chart.values, (std::vector<int>{1, 2})) << "one cell stands for the whole sheet";
    chart.lastRow = 4;
    auto data = dataOf(book, now, chart, shownRows(book, now));
    ASSERT_EQ(data.labels.size(), 3u);
    EXPECT_NE(data.labels[0], data.labels[2]) << "a chart would draw equal names at one place";
    EXPECT_TRUE(data.labels[2].starts_with("May"));
    ASSERT_EQ(data.series.size(), 2u);
    EXPECT_EQ(data.series[0].name, "Income");
    EXPECT_EQ(data.series[0].values, (std::vector<std::optional<double>>{10, std::nullopt, 20}));
    // It follows the filter and the order.
    book.setSort(now, Sort{1, true});
    data = dataOf(book, now, chart, shownRows(book, now));
    EXPECT_EQ(data.series[1].values, (std::vector<std::optional<double>>{4, -5, 3}));
    book.setSort(now, std::nullopt);

    chart.kind = Chart::Kind::Pie;
    chart.values = {2};
    data = dataOf(book, now, chart, shownRows(book, now));
    EXPECT_EQ(data.labels.size(), 2u);
    EXPECT_NE(data.note.find("1 negative number is left out"), std::string::npos) << data.note;
    chart.kind = Chart::Kind::Points;
    data = dataOf(book, now, chart, shownRows(book, now));
    EXPECT_TRUE(data.labels.empty());
    EXPECT_NE(data.note, "");
    chart.labels = 1;
    data = dataOf(book, now, chart, shownRows(book, now));
    EXPECT_EQ(data.places, (std::vector<double>{10, 20}));
}

TEST_F(FormulaTest, SmallPartsOfAPieArePutTogether)
{
    book.insertRows(now, 10, 20);
    std::vector<std::string> names{"Name"}, parts{"Part"};
    for (int i = 1; i <= 20; ++i)
    {
        names.push_back("n" + std::to_string(i));
        parts.push_back(std::to_string(i));
    }
    column("A", names);
    column("B", parts);
    Chart chart = suggestedChart(book, now, {0, 1}, {0, 1, 2, 3});
    EXPECT_EQ(chart.firstRow, 1);
    EXPECT_EQ(chart.lastRow, 3);
    chart.lastRow = -1;
    chart.kind = Chart::Kind::Pie;
    const auto data = dataOf(book, now, chart, shownRows(book, now));
    ASSERT_EQ(data.labels.size(), 8u);
    EXPECT_EQ(data.labels.front(), "n14");
    EXPECT_EQ(data.labels.back(), "Others (13)");
    EXPECT_EQ(data.series.front().values.back(), std::optional<double>(91));
}

TEST_F(FormulaTest, ALargeSheetStaysQuick)
{
    book.insertRows(now, 10, MOST_ROWS - book.sheet(now).rowCount());
    std::vector<Change> changes;
    for (int row = 1; row < MOST_ROWS; ++row)
    {
        const std::string number = std::to_string(row + 1);
        changes.push_back({{row, 0}, std::to_string(row % 97), std::nullopt});
        changes.push_back({{row, 1}, "=A" + number + "*2", std::nullopt});
        // Each one uses the one before: a chain through the whole sheet.
        changes.push_back({{row, 2}, row == 1 ? "=B2" : "=C" + std::to_string(row) + "+B" + number, std::nullopt});
    }
    book.change(now, changes);
    book.setSort(now, Sort{2, true});
    const auto start = std::chrono::steady_clock::now();
    constexpr int TIMES = 20;
    for (int i = 0; i < TIMES; ++i)
    {
        write("A2", std::to_string(i));
        (void)shown("C10000");
        EXPECT_EQ(shownRows(book, now).size(), static_cast<std::size_t>(MOST_ROWS - 1));
    }
    const auto each = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count() / TIMES;
    std::printf("a change in a sheet with 30 000 cells took %d ms\n", static_cast<int>(each));
    EXPECT_LT(each, 1'000);
}

TEST_F(FormulaTest, OnlyWhatIsAskedForMakesACircle)
{
    write("A2", "=IF(FALSE;A2;1)");
    write("B2", "=ROW(B2)+COLUMNS(A:C)");
    EXPECT_EQ(shown("A2") + "|" + shown("B2"), "1|5");
    // Each refers to the other, but only one of them needs it; whichever is asked for first.
    for (const std::string first : {"C2", "D2"})
    {
        write("C2", "=IF(TRUE;7;D2)");
        write("D2", "=C2+1");
        (void)shown(first);
        EXPECT_EQ(shown("C2") + "|" + shown("D2"), "7|8") << first;
    }
    // A larger one: the first is needed by all others, and refers to all of them.
    write("E2", "=IF(F2=1;SUM(E3:E9);100)");
    for (int row = 3; row <= 9; ++row)
        write("E" + std::to_string(row), "=E" + std::to_string(row - 1) + "+1");
    EXPECT_EQ(shown("E2") + "|" + shown("E9"), "100|107");
    write("F2", "1");
    EXPECT_EQ(shown("E2") + "|" + shown("E9"), "#CYCLE!|#CYCLE!");
    write("F2", "2");
    EXPECT_EQ(shown("E9") + "|" + shown("E2"), "107|100");
    write("G2", "=IF(TRUE;G2;1)");
    EXPECT_EQ(shown("G2"), "#CYCLE!");
}

TEST_F(FormulaTest, ALongCircleIsFoundQuickly)
{
    book.insertRows(now, 10, MOST_ROWS - 10);
    std::vector<Change> changes{{{0, 0}, "=A" + std::to_string(MOST_ROWS), std::nullopt}, {{0, 1}, "=IF(FALSE;B" + std::to_string(MOST_ROWS) + ";1)", std::nullopt}};
    for (int row = 1; row < MOST_ROWS; ++row)
        for (const int column : {0, 1})
            changes.push_back({{row, column}, "=" + placeName({row - 1, column}) + "+1", std::nullopt});
    const auto start = std::chrono::steady_clock::now();
    book.change(now, changes);
    EXPECT_EQ(shown("A5000"), "#CYCLE!");
    EXPECT_EQ(shown("A1"), "#CYCLE!");
    EXPECT_EQ(shown("B" + std::to_string(MOST_ROWS)), std::to_string(MOST_ROWS));
    EXPECT_LT(std::chrono::steady_clock::now() - start, std::chrono::seconds(5));
}

TEST_F(FormulaTest, TextsDoNotGrowWithoutEnd)
{
    EXPECT_EQ(of("LEN(REPT(\"x\";16000)&REPT(\"x\";16000))"), "32000");
    EXPECT_EQ(of("REPT(\"x\";16000)&REPT(\"x\";16001)"), "#VALUE!");
    EXPECT_EQ(of("LEN(REPLACE(REPT(\"x\";20000);1;0;REPT(\"x\";20000)))"), "#VALUE!");
    // Each one doubles the one before.
    for (const std::string& next : {std::string("=@&@"), std::string("=REPLACE(@;1;0;@)")})
    {
        book.insertRows(now, 1, 60);
        std::vector<Change> changes{{{1, 0}, "x", std::nullopt}};
        for (int row = 2; row <= 60; ++row)
        {
            std::string formula = next;
            for (std::size_t at; (at = formula.find('@')) != std::string::npos;)
                formula.replace(at, 1, placeName({row - 1, 0}));
            changes.push_back({{row, 0}, formula, std::nullopt});
        }
        book.change(now, changes);
        EXPECT_EQ(shown("A16").size(), std::size_t{1} << 14);
        EXPECT_EQ(shown("A61"), "#VALUE!");
    }
    // Many long ones have an end, too.
    book.insertRows(now, 1, 5'000);
    std::vector<Change> changes;
    for (int row = 1; row <= 5'000; ++row)
        changes.push_back({{row, 2}, "=REPT(\"x\";32000)", std::nullopt});
    book.change(now, changes);
    std::size_t bytes = 0;
    for (int row = 1; row <= 5'000; ++row)
        bytes += book.shown(now, {row, 2}).size();
    EXPECT_LT(bytes, 65'000'000u);
}

TEST_F(FormulaTest, ChartsKeepToTheirRows)
{
    column("A", {"Name", "a", "b", "c", "d"});
    column("B", {"Part", "1", "2", "3", "4"});
    // One selected row is one row.
    Chart chart = suggestedChart(book, now, {0, 1}, {1});
    EXPECT_EQ(chart.firstRow, 1);
    EXPECT_EQ(chart.lastRow, 1);
    EXPECT_EQ(dataOf(book, now, chart, shownRows(book, now)).labels, (std::vector<std::string>{"a"}));
    // One whose rows are deleted does not show the next ones.
    chart.firstRow = chart.lastRow = 2;
    book.saveChart(now, chart);
    chart.firstRow = 1;
    chart.lastRow = 3;
    book.saveChart(now, chart);
    chart.firstRow = 4;
    chart.lastRow = -1;
    book.saveChart(now, chart);
    book.removeRows(now, {2});
    ASSERT_EQ(book.sheet(now).charts.size(), 2u);
    EXPECT_EQ(book.sheet(now).charts[0].firstRow, 1);
    EXPECT_EQ(book.sheet(now).charts[0].lastRow, 2);
    EXPECT_EQ(book.sheet(now).charts[1].firstRow, 3);
    book.removeRows(now, {3, 4, 5, 6, 7, 8});
    EXPECT_EQ(book.sheet(now).charts.size(), 1u) << "one to the end of the sheet goes with the end";
    book.undo();
    book.undo();
    EXPECT_EQ(book.sheet(now).charts.size(), 3u);
}

TEST_F(FormulaTest, WhatIsLeftOutTakesNoRoom)
{
    // More than all calculated texts together may have.
    book.insertRows(now, 1, 5'000);
    std::vector<Change> changes;
    for (int row = 1; row <= 5'000; ++row)
    {
        changes.push_back({{row, 1}, "=REPT(\"x\";32000)", std::nullopt});
        changes.push_back({{row, 2}, "=B" + std::to_string(row + 1) + "&\"\"", std::nullopt});
    }
    book.change(now, changes);
    write("A2", "=IF(FALSE;SUM(B2:B5001);\"ok\")");
    write("A3", "=IF(FALSE;SUM(C2:C5001);REPT(\"y\";1000))");
    write("A4", "=INDEX(C2:C5001;4000)");
    write("A5", "=MATCH(\"x*\";C2:C5001;0)");
    write("A6", "=IFERROR(LEN(B9);COUNTA(B2:B5001))&ROWS(C2:C5001)");
    EXPECT_EQ(shown("A2"), "ok");
    EXPECT_EQ(shown("A3").size(), 1'000u);
    EXPECT_EQ(shown("A4").size(), 32'000u);
    EXPECT_EQ(shown("A5"), "1");
    EXPECT_EQ(shown("A6"), "320005000");
    // Also when nearly everything is full, short texts have room.
    write("A7", "=COUNTA(B2:B5001)");
    EXPECT_EQ(shown("A7"), "5000");
    write("A8", "=IF(TRUE;\"short\";1)");
    (void)shown("A7");
    EXPECT_EQ(shown("A8"), "short");
}

TEST_F(FormulaTest, AreasOfFormulasAreCalculatedQuickly)
{
    book.insertRows(now, 10, MOST_ROWS - 10);
    std::vector<Change> changes;
    for (int row = 1; row < MOST_ROWS; ++row)
        for (const int column : {1, 2})
            changes.push_back({{row, column}, "=ROW()*" + std::to_string(column), std::nullopt});
    book.change(now, changes);
    write("A2", "=SUM(B2:C10000)");
    write("A3", "=COUNTIF(C:C;\">0\")");
    write("A4", "=MATCH(9999;B:B;0)");
    const auto start = std::chrono::steady_clock::now();
    EXPECT_EQ(shown("A2"), "150014997");
    EXPECT_EQ(shown("A3") + "|" + shown("A4"), "9999|9999");
    EXPECT_LT(std::chrono::steady_clock::now() - start, std::chrono::seconds(2));
}

TEST_F(FormulaTest, OnlyWhatIsReadTakesRoom)
{
    // Nearly all room is taken.
    book.insertRows(now, 1, 2'100);
    std::vector<Change> changes;
    for (int row = 1; row <= 1'999; ++row)
        changes.push_back({{row, 3}, "=REPT(\"x\";32000)", std::nullopt});
    for (int row = 1; row <= 25; ++row)
        changes.push_back({{row, 1}, "=REPT(\"" + std::string(1, static_cast<char>('a' + row - 1)) + "\";1200)", std::nullopt});
    changes.push_back({{1, 2}, "=1/0", std::nullopt});
    for (int row = 2; row <= 25; ++row)
        changes.push_back({{row, 2}, "=REPT(\"z\";1200)", std::nullopt});
    book.change(now, changes);
    const auto after = [&](const std::string& formula) {
        write("A2", "=COUNTA(D2:D2000)"); // another calculator each time
        write("A3", formula);
        EXPECT_EQ(shown("A2"), "1999");
        return shown("A3").size();
    };
    // 32 000 bytes are left: enough for what is read, and not for all that could be read.
    const std::string filler = "&IF(LEN(E2);\"\";\"\")";
    write("E2", "=REPT(\"y\";29000)");
    EXPECT_EQ(after("=IF(MATCH(\"a*\";B2:B26;0)=1;REPT(\"r\";1000);\"\")" + filler), 1'000u);
    EXPECT_EQ(after("=IFERROR(SUM(C2:C26);REPT(\"r\";1000))" + filler), 1'000u);
    EXPECT_EQ(after("=IF(INDEX(B2:B26;20)=\"\";\"\";REPT(\"r\";1000))" + filler), 1'000u);
    EXPECT_EQ(after("=IF(COUNTA(B2:B26)=25;REPT(\"r\";1000);\"\")" + filler), 7u) << "here all of them are read";
}

TEST_F(FormulaTest, LongChainsThroughFunctions)
{
    book.insertRows(now, 10, MOST_ROWS - 10);
    std::vector<Change> changes{{{0, 0}, "1", std::nullopt}, {{0, 1}, "1", std::nullopt}};
    for (int row = 1; row < MOST_ROWS; ++row)
    {
        const std::string before = std::to_string(row);
        changes.push_back({{row, 0}, "=IF(ROW()>1;MAX(A" + before + ";((((0)))))+1;A" + before + ")", std::nullopt});
        // Each one asks for two others, of which one is far away.
        changes.push_back({{row, 1}, "=B" + before + "+IF(ISODD(ROW());A" + std::to_string(MOST_ROWS) + ";0)*0+1", std::nullopt});
    }
    book.change(now, changes);
    EXPECT_EQ(shown("B" + std::to_string(MOST_ROWS)), std::to_string(MOST_ROWS));
    // A circle at the far end of a chain. Those before it only use it.
    write("A1", "=A3");
    EXPECT_EQ(shown("A" + std::to_string(MOST_ROWS)), "#CYCLE!");
    write("C1", "=IFERROR(A9000;5)");
    EXPECT_EQ(shown("C1"), "5");
    write("A1", "4");
    EXPECT_EQ(shown("A10"), "13");
}

TEST_F(FormulaTest, ItDoesNotMatterWhichCellIsAskedForFirst)
{
    std::mt19937 random(7);
    const auto below = [&](int count) { return static_cast<int>(random() % static_cast<unsigned>(count)); };
    const auto cell = [&] { return placeName({1 + below(9), below(6)}); };
    const auto area = [&] {
        const int row = 1 + below(7), column = below(6);
        return placeName({row, column}) + ":" + placeName({row + below(3), column});
    };
    int circles = 0, others = 0;
    for (int round = 0; round < 150; ++round)
    {
        std::vector<Change> changes;
        for (int row = 1; row < 10; ++row)
            for (int column = 0; column < 6; ++column)
            {
                const std::string number = std::to_string(below(4));
                const std::vector<std::string> kinds{number, number, "=" + cell() + "+1", "=" + number + "-" + cell(), "=IF(" + cell() + ">1;" + cell() + ";" + number + ")", "=SUM(" + area() + ")",
                                                     "=IFERROR(MATCH(" + number + ";" + area() + ";0);" + cell() + ")", "=ROW(" + cell() + ")"};
                changes.push_back({{row, column}, kinds[random() % kinds.size()], std::nullopt});
            }
        book.change(now, changes);
        std::vector<Place> places;
        for (const auto& each : changes)
            places.push_back(each.place);
        std::map<Place, std::string> first;
        for (int order = 0; order < 4; ++order)
        {
            Calculator calculator(book.sheets());
            for (const Place& place : places)
            {
                const std::string found = calculator.value(now, place).shown();
                if (order == 0)
                    ++(found == "#CYCLE!" ? circles : others);
                ASSERT_EQ(first.try_emplace(place, found).first->second, found) << placeName(place) << " " << text(placeName(place)) << " in round " << round;
            }
            std::ranges::shuffle(places, random);
        }
    }
    EXPECT_GT(circles, 200);
    EXPECT_GT(others, 2'000);
}
