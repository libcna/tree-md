#include <gtest/gtest.h>

#include "RemovedDirectory.hpp"
#include "treemd/core/Api.hpp"
#include "treemd/core/Help.hpp"
#include "treemd/core/sheet/Sheets.hpp"
#include "treemd/core/utils/Utils.hpp"
#include "treemd/core/Vault.hpp"

using namespace treemd::core;
using namespace treemd::core::sheet;
using namespace treemd::core::utils;

namespace
{
    class SheetTest : public ::testing::Test
    {
    protected:
        Store store{":memory:"};
        Id tree = store.createTree("Home").id;
        Workbook book{store, tree};

        void write(int index, const std::string& place, const std::string& text) { book.change(index, {{at(place), text, std::nullopt}}); }
        static Place at(const std::string& name)
        {
            const auto digits = name.find_first_of("0123456789");
            return {std::stoi(name.substr(digits)) - 1, *columnOf(name.substr(0, digits))};
        }
        std::string text(int index, const std::string& place) { return book.sheet(index).cell(at(place)).text; }
        /// What the database has is what the window shows, whatever was done.
        void expectStored()
        {
            Workbook again(store, tree);
            ASSERT_EQ(again.count(), book.count());
            for (int i = 0; i < book.count(); ++i)
            {
                const Sheet &a = book.sheet(i), &b = again.sheet(i);
                SCOPED_TRACE(a.name);
                EXPECT_EQ(a.uuid + a.name, b.uuid + b.name);
                EXPECT_EQ(a.columns, b.columns);
                EXPECT_EQ(a.frozen, b.frozen);
                EXPECT_EQ(a.sort, b.sort);
                EXPECT_EQ(a.charts, b.charts);
                ASSERT_EQ(a.rowCount(), b.rowCount());
                for (int row = 0; row < a.rowCount(); ++row)
                    for (int column = 0; column < a.columnCount(); ++column)
                        EXPECT_EQ(a.cell({row, column}), b.cell({row, column})) << placeName({row, column});
            }
        }
    };

    std::string kindOf(const std::string& typed)
    {
        const Value value = valueOf(typed);
        switch (value.kind)
        {
        case Value::Kind::Empty: return "empty";
        case Value::Kind::Text: return "text " + value.text;
        case Value::Kind::Boolean: return "boolean " + value.shown();
        case Value::Kind::Error: return "error";
        case Value::Kind::Number: break;
        }
        const char* const shapes[] = {"number ", "percent ", "day ", "time ", "moment "};
        return shapes[static_cast<int>(value.shape)] + value.shown();
    }
}

TEST(SheetValues, ColumnsHaveLetters)
{
    EXPECT_EQ(columnName(0) + columnName(25) + columnName(26) + columnName(51) + columnName(52) + columnName(199), "AZAAAZBAGR");
    for (int i = 0; i < MOST_COLUMNS; ++i)
        EXPECT_EQ(columnOf(columnName(i)), i);
    EXPECT_EQ(columnOf("b"), 1);
    EXPECT_FALSE(columnOf("GS") || columnOf("") || columnOf("A1") || columnOf("AAAA"));
}

TEST(SheetValues, AreReadAsTheyAreWritten)
{
    EXPECT_EQ(kindOf(""), "empty");
    EXPECT_EQ(kindOf("12"), "number 12");
    EXPECT_EQ(kindOf(" -3.50 "), "number -3.5");
    EXPECT_EQ(kindOf("3,14"), "number 3.14");
    EXPECT_EQ(kindOf(",5"), "number 0.5");
    EXPECT_EQ(kindOf("-.5"), "number -0.5");
    EXPECT_EQ(kindOf("1 250 000,5"), "number 1250000.5");
    EXPECT_EQ(kindOf("1\u00a0250"), "number 1250");
    EXPECT_EQ(kindOf("2e3"), "number 2000");
    EXPECT_EQ(kindOf("20 %"), "percent 20 %");
    EXPECT_EQ(kindOf("007"), "number 7");
    EXPECT_EQ(kindOf("2026-12-27"), "day 2026-12-27");
    EXPECT_EQ(kindOf("27.12.2026"), "day 2026-12-27");
    EXPECT_EQ(kindOf("7. 2. 2024"), "day 2024-02-07");
    EXPECT_EQ(kindOf("18:05"), "time 18:05");
    EXPECT_EQ(kindOf("8:05:09"), "time 08:05:09");
    EXPECT_EQ(kindOf("2026-12-27 23:59:59"), "moment 2026-12-27 23:59:59");
    EXPECT_EQ(kindOf("true"), "boolean TRUE");
    // These are no numbers and no days.
    for (const char* each : {"12 34", "1 2500", "5.", "1,2,3", "1.2.3", "30.2.2026", "2026-13-01", "25:00", "12 kg", "-", "+", "1e", "=", "- 5", "1e999", "+420 777 123 456 789 1", "true story"})
        EXPECT_EQ(kindOf(each), "text " + std::string(each));
    EXPECT_EQ(kindOf("'12"), "text 12");
    EXPECT_EQ(shownText("'12"), "12");
    EXPECT_EQ(numberText(0.1 + 0.2), "0.3");
    EXPECT_EQ(numberText(-0.0), "0");
    EXPECT_EQ(numberText(1e21), "1E+21");
}

TEST(SheetValues, DaysAreNumbers)
{
    EXPECT_EQ(serialOf({1900, 1, 1}), 2);
    EXPECT_EQ(serialOf({2026, 12, 27}), 46383);
    EXPECT_EQ(Value::of(46383, Value::Shape::Day).shown(), "2026-12-27");
    EXPECT_FALSE(serialOf({2025, 2, 29}));
    EXPECT_FALSE(dayOf(1e9));
}

TEST(SheetValues, HaveAnOrder)
{
    const auto less = [](const char* a, const char* b) { return compareForOrder(valueOf(a), valueOf(b)) < 0 && compareForOrder(valueOf(b), valueOf(a)) > 0; };
    EXPECT_TRUE(less("9", "10"));
    EXPECT_TRUE(less("10", "apple"));
    EXPECT_TRUE(less("Jablko", "šiška"));
    EXPECT_TRUE(less("zebra", "TRUE"));
    EXPECT_TRUE(less("zebra", ""));
    EXPECT_EQ(compareForOrder(valueOf("5"), valueOf("5.0")), 0);
}

TEST_F(SheetTest, ANewSheetHasTenColumnsAndRows)
{
    EXPECT_EQ(book.count(), 0);
    EXPECT_EQ(book.addSheet(), 0);
    EXPECT_EQ(book.sheet(0).name, "Sheet 1");
    EXPECT_EQ(book.sheet(0).columnCount(), 10);
    EXPECT_EQ(book.sheet(0).rowCount(), 10);
    EXPECT_FALSE(book.sheet(0).hasContent());
    write(0, "A1", "Name");
    write(0, "J10", "last\r\nline");
    EXPECT_EQ(text(0, "J10"), "last\nline");
    EXPECT_TRUE(book.sheet(0).hasContent());
    EXPECT_EQ(book.sheet(0).nameOf(0) + book.sheet(0).nameOf(1), "NameB");
    EXPECT_THROW(write(0, "K1", "x"), ModelError);
    EXPECT_THROW(write(0, "A11", "x"), ModelError);
    EXPECT_THROW(write(0, "A2", std::string(MOST_BYTES + 1, 'x')), ModelError);
    expectStored();
}

TEST_F(SheetTest, SheetsAreNamedMovedCopiedAndRemoved)
{
    book.addSheet("Money");
    book.addSheet();
    book.addSheet();
    EXPECT_EQ(book.sheet(2).name, "Sheet 2");
    EXPECT_THROW(book.renameSheet(1, " money "), ModelError);
    EXPECT_THROW(book.renameSheet(1, "  "), ModelError);
    EXPECT_THROW(book.renameSheet(1, "It's"), ModelError);
    book.renameSheet(1, "Garden");
    write(0, "B2", "12");
    book.moveSheet(0, 2);
    EXPECT_EQ(book.sheet(0).name + book.sheet(1).name + book.sheet(2).name, "GardenSheet 2Money");
    EXPECT_EQ(book.copySheet(2), 3);
    EXPECT_EQ(book.sheet(3).name, "Money 2");
    EXPECT_EQ(text(3, "B2"), "12");
    write(3, "B2", "13");
    EXPECT_EQ(text(2, "B2"), "12");
    book.removeSheet(1);
    EXPECT_EQ(book.count(), 3);
    expectStored();
    // Another tree has its own ones.
    const Id other = store.createTree("Work").id;
    EXPECT_EQ(Workbook(store, other).count(), 0);
}

TEST_F(SheetTest, RowsAndColumnsAreAddedAndRemoved)
{
    book.addSheet();
    for (const char* place : {"A1", "A2", "A3", "B1", "C3", "J10"})
        write(0, place, place);
    book.insertRows(0, 2, 10);
    EXPECT_EQ(book.sheet(0).rowCount(), 20);
    EXPECT_EQ(text(0, "A2") + text(0, "A3") + text(0, "A13") + text(0, "J20"), "A2A3J10");
    book.insertColumns(0, 1, 1);
    EXPECT_EQ(text(0, "A1") + text(0, "B1") + text(0, "C1") + text(0, "D13") + text(0, "K20"), "A1B1C3J10");
    expectStored();
    book.removeRows(0, {2, 3, 4, 5, 6, 7, 8, 9, 10, 11});
    book.removeColumns(0, {0, 1});
    EXPECT_EQ(book.sheet(0).columnCount(), 9);
    EXPECT_EQ(text(0, "A1") + text(0, "B3") + text(0, "I10"), "B1C3J10");
    expectStored();
    EXPECT_THROW(book.insertRows(0, 0, 1), ModelError) << "the heading is the first row";
    EXPECT_THROW(book.removeRows(0, {0}), ModelError);
    EXPECT_THROW(book.removeRows(0, {1, 2, 3, 4, 5, 6, 7, 8, 9}), ModelError);
    EXPECT_THROW(book.removeColumns(0, {0, 1, 2, 3, 4, 5, 6, 7, 8}), ModelError);
    EXPECT_THROW(book.insertColumns(0, 9, MOST_COLUMNS), ModelError);
    book.insertRows(0, 10, MOST_ROWS - 10);
    EXPECT_THROW(book.insertRows(0, 10, 1), ModelError);
    EXPECT_EQ(book.sheet(0).rowCount(), MOST_ROWS);
}

TEST_F(SheetTest, WhatBelongsToColumnsMovesWithThem)
{
    book.addSheet();
    book.setFrozen(0, 2);
    book.setSort(0, Sort{3, true});
    book.setWidths(0, {{3, 200}, {4, 5}});
    book.setRule(0, 3, {Rule::Kind::Integer, Rule::Test::Between, "1", "10", false});
    book.setFilter(0, 3, std::set<std::string>{"", "a", "b c"});
    book.setFilter(0, 5, std::set<std::string>{});
    book.saveChart(0, {"", Chart::Kind::Lines, "Money", 0, {3, 4}, 2, 5});
    expectStored();
    book.insertColumns(0, 1, 2);
    EXPECT_EQ(book.sheet(0).frozen, 4);
    EXPECT_EQ(book.sheet(0).sort, (Sort{5, true}));
    EXPECT_EQ(book.sheet(0).columns[5].width, 200);
    EXPECT_EQ(book.sheet(0).columns[6].width, LEAST_WIDTH);
    EXPECT_EQ(book.sheet(0).columns[5].filter->size(), 3u);
    EXPECT_EQ(book.sheet(0).charts[0].values, (std::vector<int>{5, 6}));
    book.insertRows(0, 1, 1);
    EXPECT_EQ(book.sheet(0).charts[0].firstRow, 3);
    EXPECT_EQ(book.sheet(0).charts[0].lastRow, 6);
    book.removeRows(0, {3, 6});
    EXPECT_EQ(book.sheet(0).charts[0].firstRow, 3);
    EXPECT_EQ(book.sheet(0).charts[0].lastRow, 4);
    expectStored();
    book.removeColumns(0, {0, 5});
    EXPECT_FALSE(book.sheet(0).sort);
    EXPECT_EQ(book.sheet(0).frozen, 3);
    EXPECT_EQ(book.sheet(0).charts[0].labels, -1);
    EXPECT_EQ(book.sheet(0).charts[0].values, (std::vector<int>{4}));
    book.removeColumns(0, {4});
    EXPECT_TRUE(book.sheet(0).charts.empty());
    expectStored();
}

TEST_F(SheetTest, EveryChangeCanBeTakenBack)
{
    EXPECT_FALSE(book.canUndo());
    EXPECT_EQ(book.undo(), -1);
    book.addSheet();
    book.addSheet();
    write(0, "A1", "one");
    write(0, "A1", "one"); // changes nothing, so there is nothing to be undone
    book.change(0, {{{0, 0}, std::nullopt, BOLD | STRIKETHROUGH}});
    const std::string uuid = book.sheet(0).uuid;
    book.removeSheet(0);
    expectStored();
    // Meanwhile another tree gets a sheet, whose number may be that of the removed one.
    Workbook(store, store.createTree("Work").id).addSheet();
    EXPECT_EQ(book.undo(), 0);
    EXPECT_EQ(book.sheet(0).uuid, uuid);
    EXPECT_EQ(book.sheet(0).cell({0, 0}), (Cell{"one", BOLD | STRIKETHROUGH}));
    expectStored();
    EXPECT_EQ(book.undo(), 0);
    EXPECT_EQ(book.sheet(0).cell({0, 0}), (Cell{"one", PLAIN}));
    EXPECT_EQ(book.undo(), 0);
    EXPECT_EQ(text(0, "A1"), "");
    EXPECT_EQ(book.redo(), 0);
    EXPECT_EQ(text(0, "A1"), "one");
    expectStored();
    write(1, "A1", "two");
    EXPECT_FALSE(book.canRedo());
    EXPECT_EQ(book.undo(), 1);
    while (book.canUndo())
        book.undo();
    EXPECT_EQ(book.count(), 0);
    expectStored();
}

TEST_F(SheetTest, NothingChangesIfItCannotBeStored)
{
    book.addSheet();
    write(0, "A1", "kept");
    store.database().execute("CREATE TRIGGER no_more BEFORE INSERT ON sheet_cell BEGIN SELECT RAISE(ABORT, 'the disk is full'); END");
    EXPECT_THROW(write(0, "A1", "lost"), SqlError);
    EXPECT_EQ(text(0, "A1"), "kept");
    expectStored();
}

TEST_F(SheetTest, RulesAreCheckedBeforeTheyAreKept)
{
    book.addSheet();
    using Kind = Rule::Kind;
    using Check = Rule::Test;
    EXPECT_THROW(book.setRule(0, 0, {Kind::Integer, Check::Between, "1", "ten", true}), ModelError);
    EXPECT_THROW(book.setRule(0, 0, {Kind::Date, Check::Greater, "12", "", true}), ModelError);
    EXPECT_THROW(book.setRule(0, 0, {Kind::Time, Check::Greater, "2026-01-01", "", true}), ModelError);
    EXPECT_THROW(book.setRule(0, 0, {Kind::List, Check::None, " \n", "", true}), ModelError);
    EXPECT_THROW(book.setRule(0, 0, {Kind::Length, Check::AtMost, "2.5", "", true}), ModelError);
    EXPECT_THROW(book.setRule(0, 0, {Kind::Custom, Check::None, "B2>1", "", true}), ModelError);
    const Rule list{Kind::List, Check::None, "open\n done \nopen\n", "", false};
    book.setRule(0, 0, list);
    EXPECT_EQ(list.choices(), (std::vector<std::string>{"open", "done"}));
    EXPECT_EQ(describe(list), "one of: open, done");
    EXPECT_EQ(describe({Kind::Date, Check::AtLeast, "2026-01-01", "", true}), "a day of at least 2026-01-01");
    book.setRule(0, 1, {Kind::Date, Check::NotBetween, "1.1.2026", "2026-02-01", true});
    expectStored();
}

TEST_F(SheetTest, SheetsGoWithTheirTreeButNotByAccident)
{
    book.addSheet();
    EXPECT_EQ(sheetsWithContent(store, tree), 0);
    write(0, "A1", "x");
    EXPECT_EQ(sheetsWithContent(store, tree), 1);
    (void)store.deleteTree(tree);
    auto left = store.database().query("SELECT (SELECT count(*) FROM sheet) + (SELECT count(*) FROM sheet_cell) + (SELECT count(*) FROM sheet_column)");
    left.step();
    EXPECT_EQ(left.number(0), 0);
}

TEST_F(SheetTest, CellsHaveSeveralLines)
{
    book.addSheet();
    write(0, "A1", "The\r\nname");
    write(0, "A2", "one\rtwo\n\nfour\tx");
    write(0, "B2", "12\n");
    write(0, "A3", "=A2&\"\n!\"");
    write(0, "B3", "=1\n+ 2");
    write(0, "A4", "plain");
    write(0, "A5", "1\n2\n3\n4\n5\n6");
    EXPECT_EQ(text(0, "A1"), "The\nname");
    EXPECT_EQ(text(0, "A2"), "one\ntwo\n\nfour x");
    EXPECT_EQ(book.sheet(0).nameOf(0), "The name");
    EXPECT_EQ(book.shown(0, at("A3")), "one\ntwo\n\nfour x\n!");
    EXPECT_EQ(book.value(0, at("B3")).number, 3);
    EXPECT_EQ(lineCounts(book, 0, {0, 1, 2, 3, 4, 5}, 5), (std::vector<int>{2, 4, 5, 1, 5, 1}));
    write(0, "A6", "=IF(1; A2; 0)");
    write(0, "A7", "=LEFT(A2; 5)");
    write(0, "A8", "=COUNTA(A2:A3)+1");
    write(0, "A9", "=A2=A3");
    write(0, "A10", "=IFERROR(SUM(A2); A2)");
    EXPECT_EQ(lineCounts(book, 0, {5, 6, 7, 8, 9}, 5), (std::vector<int>{4, 2, 1, 1, 1}));
    write(0, "A2", "");
    write(0, "A3", "");
    EXPECT_EQ(lineCounts(book, 0, {1, 2}, 5), (std::vector<int>{1, 1})) << "a number is on one line, whatever stands behind it";
    EXPECT_EQ(cellsWith(book, 0, {0}, "the name").size(), 1u) << "a line end is a blank";
    book.renameSheet(0, "Two\nlines");
    EXPECT_EQ(book.sheet(0).name, "Two lines");
    expectStored();
}

TEST_F(SheetTest, FiltersKeepValuesOfSeveralLines)
{
    book.addSheet();
    write(0, "A2", "one\ntwo");
    write(0, "A3", "one");
    write(0, "A4", "two");
    EXPECT_EQ(valuesOf(book, 0, 0).size(), 3u);
    book.setFilter(0, 0, std::set<std::string>{"one\ntwo", ""});
    expectStored();
    Workbook again(store, tree);
    EXPECT_EQ(again.sheet(0).columns[0].filter, (std::set<std::string>{"one\ntwo", ""}));
    EXPECT_EQ(shownRows(again, 0).front(), 1);
    EXPECT_EQ(shownRows(again, 0).size(), 7u);
}

TEST(SheetsAround, CellsGoThroughTheClipboardAsTheyAre)
{
    using Rows = std::vector<std::vector<std::string>>;
    EXPECT_EQ(textOfCells({{"a", "say \"hi\""}, {"1", ""}}), "a\tsay \"hi\"\n1\t") << "marks only where they are needed";
    EXPECT_EQ(textOfCells({{"a\nb"}}), "\"a\nb\"");
    const Rows rows{{"a\nb", "\"quoted\"", "\"open"}, {"x\"", "", "\"\n\""}, {"last", "5\" pipe", ""}};
    EXPECT_EQ(cellsOf(textOfCells(rows)), rows);
}

TEST_F(SheetTest, CellsAreFoundByWhatTheyShow)
{
    book.addSheet();
    write(0, "A1", "Ovoce");
    write(0, "B1", "Cena");
    write(0, "A2", "Žluté hrušky");
    write(0, "B2", "12");
    write(0, "B3", "=B2*2");
    write(0, "C4", "HRUŠKA");
    const auto found = [&](const std::vector<int>& rows, const std::string& wanted) {
        std::string all;
        for (const Place& place : cellsWith(book, 0, rows, wanted))
            all += placeName(place) + " ";
        return all;
    };
    EXPECT_EQ(found({0, 1, 2, 3}, "hrusk"), "A2 C4 ");
    EXPECT_EQ(found({3, 1}, "Hrušk"), "C4 A2 ") << "in the order of the rows";
    EXPECT_EQ(found({0, 1, 2, 3}, "24"), "B3 ") << "the result of a formula";
    EXPECT_EQ(found({0, 1, 2, 3}, "B2"), "") << "and not its text";
    EXPECT_EQ(found({0, 1, 2, 3}, "ce"), "A1 B1 ");
    EXPECT_EQ(found({0, 1, 2, 3}, ""), "");
}

TEST(SheetsAround, TheHelpAndTheApiKeepTheSheetsOfTheUser)
{
    RemovedDirectory root{std::filesystem::temp_directory_path() / ("treemd-sheets-" + newUuid())};
    Vault vault{root / "vault"};
    Store& store = vault.store();
    writeHelp(vault);
    {
        Workbook book(store, helpTree(store)->id);
        book.addSheet("Mine");
        book.change(0, {{{0, 0}, "kept", std::nullopt}});
    }
    writeHelp(vault);
    Workbook after(store, helpTree(store)->id);
    ASSERT_EQ(after.count(), 1);
    EXPECT_EQ(after.sheet(0).cell({0, 0}).text, "kept");

    const Tree empty = store.createTree("Empty");
    Workbook sheets(store, empty.id);
    sheets.addSheet();
    sheets.change(0, {{{0, 0}, "x", std::nullopt}});
    const api::Request remove{"DELETE", "/trees/" + empty.uuid, {}, {}, {}};
    EXPECT_EQ(api::answer(vault, remove, api::Access::Write).status, 409);
    sheets.change(0, {{{0, 0}, "", std::nullopt}});
    EXPECT_LT(api::answer(vault, remove, api::Access::Write).status, 300);
}
