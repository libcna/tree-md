#include "WindowFixture.hpp"

#include <QClipboard>

#include "treemd/ui/CellField.hpp"
#include "treemd/ui/SheetChart.hpp"
#include "treemd/ui/SheetPage.hpp"

using namespace treemd;
using namespace treemd::test;
using sheet::Place;

namespace
{
    class SheetPageTest : public WindowTest
    {
    protected:
        SheetPage* sheets = nullptr;

        void openSheets()
        {
            menu("Sheets of this tree");
            sheets = shown();
            ASSERT_NE(sheets, nullptr);
        }
        [[nodiscard]] SheetPage* shown() const
        {
            return first<SheetPage>(window, [](SheetPage* each) { return each->isVisible(); });
        }
        [[nodiscard]] SheetGrid& grid() const { return *sheets->grid(); }
        [[nodiscard]] std::string text(int row, int column) const { return grid().sheet().cell({row, column}).text; }
        [[nodiscard]] Shown placeOf(int line, int column) const { return {&grid(), grid().boundsOf(line, column).toRect()}; }
        [[nodiscard]] QTabBar* names() const { return styled<QTabBar>(sheets, "sheet-tabs"); }
        [[nodiscard]] std::string namesText() const
        {
            std::string all;
            for (int i = 0; i < names()->count(); ++i)
                all += str(names()->tabText(i)) + "|";
            return all;
        }
        /// The field above the cells, and the one that is open over a cell.
        [[nodiscard]] CellField* lineAbove() const
        {
            return first<CellField>(sheets, [](CellField* each) { return !each->placeholderText().isEmpty(); });
        }
        [[nodiscard]] CellField* cellField() const
        {
            return first<CellField>(sheets, [](CellField* each) { return each->placeholderText().isEmpty(); });
        }
        [[nodiscard]] double heightOf(int line) const { return grid().boundsOf(line, 0).height(); }
        /// The first chart beside the cells that is shown.
        [[nodiscard]] ChartView* chart() const
        {
            return first<ChartView>(sheets, [](ChartView* each) { return each->isVisible(); });
        }
        void write(const Place& place, const std::string& what)
        {
            grid().go(place);
            grid().setFocus();
            type(what);
            key(Qt::Key_Return);
        }
        /// The boxes for choices of a dialog that are shown.
        static std::vector<QComboBox*> boxesIn(QWidget* dialog)
        {
            std::vector<QComboBox*> all;
            for (QComboBox* each : dialog->findChildren<QComboBox*>())
                if (each->isVisible())
                    all.push_back(each);
            return all;
        }
        static void clipboard(const std::string& content) { QApplication::clipboard()->setText(qs(content)); }
        [[nodiscard]] static std::string clipboard() { return str(QApplication::clipboard()->text()); }
    };
}

TEST_F(SheetPageTest, OpensBesideTheNotesAndComesBackAfterARestart)
{
    openSheets();
    EXPECT_EQ(tabs().size(), 2u);
    EXPECT_EQ(namesText(), "Sheet 1|");
    EXPECT_EQ(grid().sheet().rowCount(), 10);
    EXPECT_EQ(window->currentPage(), nullptr);
    EXPECT_NE(str(window->window()->windowTitle()).find("Sheets of"), std::string::npos);
    write({0, 0}, "Name");
    write({1, 0}, "Apples");
    menu("Sheets of this tree"); // once is enough
    EXPECT_EQ(tabs().size(), 2u);

    restart();
    EXPECT_EQ(tabs().size(), 2u);
    sheets = shown();
    ASSERT_NE(sheets, nullptr);
    EXPECT_EQ(text(1, 0), "Apples");
    key(Qt::Key_W, ctrl());
    EXPECT_EQ(tabs().size(), 1u);
    EXPECT_NE(window->currentPage(), nullptr);
}

TEST_F(SheetPageTest, CellsAreWrittenWithTheKeys)
{
    openSheets();
    EXPECT_TRUE(grid().hasFocus());
    type("Name");
    EXPECT_TRUE(grid().isEditing());
    key(Qt::Key_Tab);
    type("Price");
    key(Qt::Key_Return); // to the column where Tab has begun
    EXPECT_EQ(grid().place(), (Place{1, 0}));
    type("žluť");
    key(Qt::Key_Right); // leaves the cell, as it was begun by typing
    type("12,5");
    key(Qt::Key_Return);
    EXPECT_EQ(text(0, 0) + text(0, 1) + text(1, 0) + text(1, 1), "NamePricežluť12,5");
    // F2 goes on with what is there; the arrows move in the text then.
    key(Qt::Key_Up);
    key(Qt::Key_F2);
    key(Qt::Key_Left);
    type("0");
    key(Qt::Key_Escape);
    EXPECT_EQ(text(1, 1), "12,5");
    key(Qt::Key_F2);
    type("1");
    key(Qt::Key_Return);
    EXPECT_EQ(text(1, 1), "12,51");
    key(Qt::Key_Z, ctrl());
    EXPECT_EQ(text(1, 1), "12,5");
    key(Qt::Key_Y, ctrl());
    EXPECT_EQ(text(1, 1), "12,51");
    key(Qt::Key_Up);
    key(Qt::Key_Delete);
    EXPECT_EQ(text(1, 1), "");
    // The heading is the first row, and nothing is above it.
    for (int i = 0; i < 5; ++i)
        key(Qt::Key_Up);
    EXPECT_EQ(grid().place(), (Place{0, 1}));
    key(Qt::Key_End, ctrl());
    EXPECT_EQ(grid().place(), (Place{1, 1}));
}

TEST_F(SheetPageTest, TheLineAboveWritesIntoTheCell)
{
    openSheets();
    write({2, 1}, "abc");
    click(placeOf(1, 1));
    auto* const line = lineAbove();
    EXPECT_EQ(line->text(), "abc");
    EXPECT_TRUE(find(sheets, "B3"));
    click(line);
    line->goToEnd();
    type("def");
    key(Qt::Key_Return);
    EXPECT_EQ(text(2, 1), "abcdef");
    EXPECT_TRUE(grid().hasFocus());
    // What is written there counts also if the user clicks another cell.
    click(line);
    line->goToEnd();
    type("!");
    click(placeOf(4, 0));
    EXPECT_EQ(text(2, 1), "abcdef!");
    EXPECT_EQ(line->text(), "");
}

TEST_F(SheetPageTest, TheMouseSelectsAndTheKeysMakeCellsBold)
{
    openSheets();
    click(placeOf(0, 0));
    click(placeOf(1, 1), Qt::LeftButton, Qt::ShiftModifier);
    EXPECT_EQ(grid().selected().size(), 4u);
    key(Qt::Key_B, ctrl());
    EXPECT_EQ(grid().sheet().cell({1, 0}).style, sheet::BOLD);
    EXPECT_EQ(grid().sheet().cell({2, 1}).style, sheet::BOLD);
    clickText(sheets, "S");
    EXPECT_EQ(grid().sheet().cell({2, 1}).style, sheet::BOLD | sheet::STRIKETHROUGH);
    key(Qt::Key_B, ctrl());
    EXPECT_EQ(grid().sheet().cell({2, 1}).style, sheet::STRIKETHROUGH);
    // Double click writes into a cell.
    doubleClick(placeOf(3, 2));
    EXPECT_TRUE(grid().isEditing());
    type("x");
    click(placeOf(0, 0));
    EXPECT_EQ(text(4, 2), "x");
}

TEST_F(SheetPageTest, RowsAndColumnsAreAddedInsertedAndDeleted)
{
    openSheets();
    clickText(sheets, "+ 10 rows");
    clickText(sheets, "+ Row");
    clickText(sheets, "+ Column");
    clickText(sheets, "+ 10 columns");
    EXPECT_EQ(grid().sheet().rowCount(), 21);
    EXPECT_EQ(grid().sheet().columnCount(), 21);
    write({2, 0}, "here");
    askForMenu(placeOf(1, 0));
    chooseFromMenu("Insert a row above");
    EXPECT_EQ(text(3, 0), "here");
    askForMenu(placeOf(1, 0));
    chooseFromMenu("Delete the row");
    EXPECT_EQ(text(2, 0), "here");
    askForMenu(placeOf(1, 0));
    chooseFromMenu("Insert a column to the left");
    EXPECT_EQ(text(2, 1), "here");
    menu("Delete the selected columns");
    EXPECT_EQ(text(2, 0), "here");
    grid().go({0, 0});
    menu("Delete the selected rows"); // not the heading
    EXPECT_EQ(grid().sheet().rowCount(), 21);
}

TEST_F(SheetPageTest, TheHeadingAndFixedColumnsStayInSight)
{
    openSheets();
    clickText(sheets, "+ 10 columns");
    for (int i = 0; i < 5; ++i)
        clickText(sheets, "+ 10 rows");
    const double heading = grid().boundsOf(SheetGrid::HEADING, 0).top();
    menu("Sheets of this tree");
    askForMenu(placeOf(0, 0));
    chooseFromMenu("Fix the column A");
    EXPECT_EQ(grid().sheet().frozen, 1);
    const double before = grid().boundsOf(0, 0).left(), other = grid().boundsOf(0, 1).left();
    grid().go({59, 19});
    EXPECT_EQ(grid().boundsOf(SheetGrid::HEADING, 0).top(), heading);
    EXPECT_EQ(grid().boundsOf(0, 0).left(), before);
    EXPECT_LT(grid().boundsOf(0, 1).left(), other);
    EXPECT_LT(grid().boundsOf(0, 0).top(), heading);
    const auto last = grid().boundsOf(58, 19);
    EXPECT_LE(last.right(), grid().width());
    EXPECT_LE(last.bottom(), grid().height());
}

TEST_F(SheetPageTest, CellsGoThroughTheClipboard)
{
    openSheets();
    // From another spreadsheet, larger than the sheet.
    clipboard("a\tb\n1\t\"two\nlines\"\n");
    grid().go({1, 1});
    grid().paste();
    EXPECT_EQ(text(1, 1) + text(1, 2) + text(2, 1) + text(2, 2), "ab1two\nlines");
    EXPECT_EQ(grid().selected().size(), 4u);
    key(Qt::Key_C, ctrl());
    EXPECT_EQ(clipboard(), "a\tb\n1\t\"two\nlines\"");
    grid().go({9, 9});
    answerWith("Add and paste");
    key(Qt::Key_V, ctrl());
    EXPECT_EQ(grid().sheet().rowCount(), 11);
    EXPECT_EQ(grid().sheet().columnCount(), 11);
    EXPECT_EQ(text(10, 10), "two\nlines");
    key(Qt::Key_Z, ctrl()); // all of it is one step
    EXPECT_EQ(grid().sheet().rowCount(), 10);
    EXPECT_EQ(grid().sheet().columnCount(), 10);
    EXPECT_EQ(text(9, 9), "");
}

TEST_F(SheetPageTest, SheetsAreAddedRenamedMovedAndDeleted)
{
    openSheets();
    write({1, 1}, "first");
    click(find(sheets, "+"));
    EXPECT_EQ(namesText(), "Sheet 1|Sheet 2|");
    EXPECT_EQ(sheets->sheetIndex(), 1);
    EXPECT_EQ(text(1, 1), "");
    answer([this](QWidget* dialog) {
        first<QLineEdit>(dialog)->setText("Garden");
        clickText(dialog, "OK");
    });
    menu("Rename the sheet…");
    EXPECT_EQ(namesText(), "Sheet 1|Garden|");
    menu("Move it to the left");
    EXPECT_EQ(namesText(), "Garden|Sheet 1|");
    EXPECT_EQ(sheets->sheetIndex(), 0);
    key(Qt::Key_PageDown, ctrl());
    EXPECT_EQ(text(1, 1), "first");
    // With the mouse to the other side.
    const Shown garden = find(names(), "Garden");
    ASSERT_TRUE(garden);
    drag(garden, find(names(), "Sheet 1").onScreen() + QPoint(40, 0));
    EXPECT_EQ(namesText(), "Sheet 1|Garden|");
    EXPECT_EQ(sheets->book().sheet(1).name, "Garden");
    wait(800); // else it is a double click, which renames the sheet
    clickText(names(), "Sheet 1");
    EXPECT_EQ(sheets->sheetIndex(), 0);
    answerWith("Delete");
    menu("Delete the sheet…");
    EXPECT_EQ(namesText(), "Garden|");
    grid().setFocus();
    key(Qt::Key_Z, ctrl());
    EXPECT_EQ(namesText(), "Sheet 1|Garden|");
    EXPECT_EQ(text(1, 1), "first");
}

TEST_F(SheetPageTest, EachTreeHasItsOwnSheets)
{
    openSheets();
    write({1, 1}, "here");
    const Id other = store().createTree("Work").id;
    window->command(Host::Command::Sheets, other);
    settle();
    EXPECT_EQ(tabs().size(), 3u);
    // A deleted tree takes them along, and the question says so.
    window->command(Host::Command::Sheets, treeId());
    settle();
    answer([this](QWidget* dialog) {
        EXPECT_NE(textsIn(dialog).find("its sheet"), std::string::npos) << textsIn(dialog);
        clickText(dialog, "Delete");
    });
    window->command(Host::Command::DeleteTree, treeId());
    settle();
    EXPECT_EQ(tabs().size(), 1u);
    EXPECT_EQ(store().trees().size(), 1u);
}

TEST_F(SheetPageTest, NotesAreOpenedAndMovedAsBefore)
{
    const Id first = add("First"), second = add("Second");
    show(first);
    const auto before = tabs().size();
    openSheets();
    EXPECT_EQ(tabs().size(), before + 1);
    show(second); // in the tab of the note that was shown last
    EXPECT_EQ(tabs().size(), before + 1);
    EXPECT_EQ(page()->noteId(), second);
    // Alt with an arrow does not move the note while the user is in the cells.
    menu("Sheets of this tree");
    key(Qt::Key_Up, alt());
    std::vector<std::string> order = titlesOf(store().children(treeId(), std::nullopt));
    EXPECT_EQ(order.back(), "Second");
}

TEST_F(SheetPageTest, FormulasAreCalculatedAndExplained)
{
    openSheets();
    write({1, 0}, "2");
    write({2, 0}, "=A2*3");
    EXPECT_EQ(sheets->book().shown(0, {2, 0}), "6");
    write({1, 0}, "5");
    EXPECT_EQ(sheets->book().shown(0, {2, 0}), "15");
    grid().go({2, 0});
    EXPECT_EQ(lineAbove()->text(), "=A2*3");
    key(Qt::Key_C, ctrl());
    EXPECT_EQ(clipboard(), "15");
    grid().go({3, 1});
    key(Qt::Key_V, ctrl());
    EXPECT_EQ(text(3, 1), "=B3*3") << "the formula goes along, not its value";
    // Filled down each row has its own cell.
    write({1, 2}, "=A2&\"!\"");
    grid().go({1, 2});
    key(Qt::Key_Down, Qt::ShiftModifier);
    key(Qt::Key_D, ctrl());
    EXPECT_EQ(text(2, 2), "=A3&\"!\"");
    // While a function is written, its arguments are told; a mistake is explained.
    grid().go({5, 0});
    type("=ROUND(");
    EXPECT_TRUE(find(sheets, "ROUND(number; [digits])"));
    type("1,5)");
    key(Qt::Key_Return);
    grid().go({5, 0});
    EXPECT_EQ(sheets->book().shown(0, {5, 0}), "#ERROR!");
    EXPECT_NE(textsIn(sheets).find("have a point"), std::string::npos) << textsIn(sheets);
}

TEST_F(SheetPageTest, RowsAreFilteredAndSortedWithoutChangingTheSheet)
{
    openSheets();
    clipboard("name\tn\npear\t2\napple\t3\npear\t1");
    grid().go({0, 0});
    grid().paste();
    answer([this](QWidget* dialog) {
        clickText(dialog, "Descending");
        clickText(dialog, "OK");
    });
    // The button is at the right edge of the heading.
    const QRect heading = placeOf(SheetGrid::HEADING, 1).box;
    click(Shown{&grid(), QRect(heading.right() - 13, heading.top(), 3, heading.height())});
    EXPECT_EQ(grid().rowOf(0), 2);
    EXPECT_EQ(grid().rowOf(1), 1);
    EXPECT_EQ(text(1, 0), "pear") << "the sheet stays";
    // What is written now does not jump away.
    write({3, 1}, "9");
    EXPECT_EQ(grid().rowOf(2), 3);
    clickText(sheets, "Apply again");
    EXPECT_EQ(grid().rowOf(0), 3);

    answer([this](QWidget* dialog) {
        const auto search = field(dialog, "Find a value");
        search->setText("app");
        clickText(dialog, "None");
        clickText(dialog, "OK");
    });
    grid().go({0, 0});
    grid().setFocus();
    key(Qt::Key_Down, alt());
    EXPECT_EQ(grid().lineCount(), 8) << "two rows and six empty ones";
    EXPECT_EQ(grid().sheet().columns[0].filter, (std::set<std::string>{"pear"}));
    // It is remembered with the sheet.
    restart();
    sheets = shown();
    ASSERT_NE(sheets, nullptr);
    EXPECT_EQ(grid().lineCount(), 8);
    EXPECT_EQ(grid().rowOf(0), 3);
    clickText(sheets, "Show all rows");
    EXPECT_EQ(grid().lineCount(), 9);
    EXPECT_EQ(grid().rowOf(0), 1);
    EXPECT_FALSE(find(sheets, "Show all rows"));
}

TEST_F(SheetPageTest, ATextIsFoundInTheCells)
{
    openSheets();
    clipboard("pear\tn\nPear tree\t2\napple\t3\nold pear\t1");
    grid().go({0, 0});
    grid().paste();
    grid().go({0, 0});
    key(Qt::Key_F, ctrl());
    auto* const wanted = field(sheets, "Find in this sheet");
    EXPECT_TRUE(wanted->hasFocus());
    type("pear");
    key(Qt::Key_Return);
    EXPECT_EQ(grid().place(), (Place{0, 0})) << "the present cell counts at the beginning";
    EXPECT_TRUE(find(sheets, "1 of 3"));
    key(Qt::Key_Return);
    EXPECT_EQ(grid().place(), (Place{1, 0}));
    key(Qt::Key_Return);
    EXPECT_EQ(grid().place(), (Place{3, 0}));
    key(Qt::Key_Return);
    EXPECT_EQ(grid().place(), (Place{0, 0})) << "from the beginning again";
    key(Qt::Key_Return, Qt::ShiftModifier);
    EXPECT_EQ(grid().place(), (Place{3, 0}));
    EXPECT_TRUE(find(sheets, "3 of 3"));
    EXPECT_TRUE(wanted->hasFocus());
    type("x");
    key(Qt::Key_Return);
    EXPECT_TRUE(find(sheets, "Not found"));
    EXPECT_EQ(grid().place(), (Place{3, 0}));
    // The keys are for the cells again.
    key(Qt::Key_Escape);
    EXPECT_FALSE(wanted->isVisible());
    EXPECT_TRUE(grid().hasFocus());
    type("plum");
    clickText(sheets, "Find");
    EXPECT_EQ(text(3, 0), "plum") << "what was being written is stored first";
    EXPECT_TRUE(wanted->hasFocus());
}

TEST_F(SheetPageTest, FindingFollowsTheRowsThatAreShown)
{
    openSheets();
    clipboard("name\tn\npear\t2\npear\t3\npear\t1\napple\t4");
    grid().go({0, 0});
    grid().paste();
    sheets->book().setSort(0, sheet::Sort{1, true});
    sheets->book().setFilter(0, 1, std::set<std::string>{"1", "3", "4"});
    grid().refresh();
    grid().go({0, 0});
    key(Qt::Key_F, ctrl());
    type("pear");
    key(Qt::Key_Return);
    EXPECT_EQ(grid().place(), (Place{2, 0}));
    EXPECT_TRUE(find(sheets, "1 of 2, 1 more in rows that the filter hides"));
    key(Qt::Key_Return);
    EXPECT_EQ(grid().place(), (Place{3, 0}));
    key(Qt::Key_A, ctrl());
    type("2");
    key(Qt::Key_Return);
    EXPECT_TRUE(find(sheets, "Only in rows that the filter hides: 1"));
    // It is about one sheet.
    sheets->addSheet();
    EXPECT_FALSE(find(sheets, "Only in rows that the filter hides: 1"));
    key(Qt::Key_F, ctrl());
    key(Qt::Key_Return);
    EXPECT_TRUE(find(sheets, "Not found"));
}

TEST_F(SheetPageTest, AColumnTakesOnlyWhatIsAllowed)
{
    openSheets();
    write({1, 0}, "50");
    answer([this](QWidget* dialog) {
        boxesIn(dialog).at(0)->setCurrentText("Integer");
        const auto boxes = boxesIn(dialog);
        ASSERT_EQ(boxes.size(), 2u);
        boxes[1]->setCurrentText("less than");
        clickText(dialog, "OK"); // without a number it means nothing
        EXPECT_NE(textsIn(dialog).find("is no number"), std::string::npos) << textsIn(dialog);
        first<QLineEdit>(dialog, [](QLineEdit* each) { return each->isVisible() && each->text().isEmpty(); })->setText("10");
        clickText(dialog, "OK");
    });
    menu("Allowed values…");
    EXPECT_EQ(grid().sheet().columns[0].rule.first, "10");
    EXPECT_NE(sheets->book().problemAt(0, {1, 0}), "");
    grid().go({2, 0});
    grid().setFocus();
    type("11");
    key(Qt::Key_Return);
    EXPECT_TRUE(grid().isEditing()) << "it was refused, and the user can put it right";
    EXPECT_NE(textsIn(sheets).find("does not fit"), std::string::npos);
    EXPECT_FALSE(window->finishPages());
    key(Qt::Key_Backspace);
    key(Qt::Key_Return);
    EXPECT_EQ(text(2, 0), "1");

    answer([this](QWidget* dialog) {
        boxesIn(dialog).at(0)->setCurrentText("List");
        fieldArea(dialog)->setPlainText("open\ndone");
        clickText(dialog, "OK");
    });
    grid().go({1, 1});
    menu("Allowed values…");
    grid().setFocus();
    key(Qt::Key_Down, alt());
    key(Qt::Key_Down);
    key(Qt::Key_Return);
    EXPECT_EQ(text(1, 1), "done");
    EXPECT_TRUE(grid().hasFocus());
    // The button beside the cell does the same.
    const QRect box = placeOf(0, 1).box;
    click(Shown{&grid(), QRect(box.right() + 6, box.top(), 3, box.height())});
    clickText(sheets, "open");
    EXPECT_EQ(text(1, 1), "open");
}

TEST_F(SheetPageTest, ChartsStandBesideTheCellsAndFollowThem)
{
    openSheets();
    clipboard("Month\tIncome\tCosts\nMay\t10\t3\nJune\t12\t4\nJuly\t9\t5");
    grid().go({0, 0});
    grid().paste();
    grid().go({1, 0});
    answer([this](QWidget* dialog) {
        EXPECT_NE(first<ChartView>(dialog), nullptr) << "it is shown at once what it looks like";
        field(dialog, "Title")->setText("The year");
        clickText(dialog, "OK");
    });
    press(sheets, "Chart…");
    ASSERT_EQ(grid().sheet().charts.size(), 1u);
    EXPECT_EQ(grid().sheet().charts[0].values, (std::vector<int>{1, 2}));
    ASSERT_NE(chart(), nullptr);
    EXPECT_EQ(chart()->title(), "The year");
    EXPECT_EQ(chart()->numbers().series.size(), 2u);
    write({4, 1}, "20");
    write({4, 0}, "August");
    ASSERT_NE(chart(), nullptr);
    EXPECT_EQ(chart()->numbers().labels.size(), 4u);

    // Each kind can be drawn.
    for (const std::string kind : {"Stacked bars", "Lines", "Areas", "Pie", "Points"})
    {
        answer([this, kind](QWidget* dialog) {
            const auto boxes = boxesIn(dialog);
            ASSERT_EQ(boxes.size(), 2u);
            boxes[0]->setCurrentText(qs(kind));
            if (kind == "Points")
                boxes[1]->setCurrentText("The numbers of the rows");
            clickText(dialog, "OK");
        });
        clickText(sheets, "Edit…");
        EXPECT_NE(chart(), nullptr) << kind;
    }
    EXPECT_EQ(grid().sheet().charts[0].kind, sheet::Chart::Kind::Points);
    clickText(sheets, "✕");
    EXPECT_EQ(chart(), nullptr);
    restart();
    sheets = shown();
    ASSERT_NE(sheets, nullptr);
    EXPECT_NE(chart(), nullptr) << "a sheet with charts opens with them";
    clickText(styled(sheets, "sheet-chart-box"), "Delete");
    EXPECT_EQ(chart(), nullptr);
    grid().undo(false);
    EXPECT_EQ(grid().sheet().charts.size(), 1u);
}

TEST_F(SheetPageTest, TheMenuOfASheetIsForTheOneThatWasClicked)
{
    openSheets();
    write({1, 1}, "first");
    click(find(sheets, "+"));
    write({1, 1}, "second");
    ASSERT_EQ(sheets->sheetIndex(), 1);
    askForMenu(find(names(), "Sheet 1"));
    EXPECT_EQ(sheets->sheetIndex(), 0) << "the user sees what the menu is for";
    answer([this](QWidget* dialog) {
        EXPECT_NE(textsIn(dialog).find("Sheet 1"), std::string::npos) << textsIn(dialog);
        clickText(dialog, "Delete");
    });
    chooseFromMenu("Delete the sheet…");
    EXPECT_EQ(namesText(), "Sheet 2|");
    EXPECT_EQ(text(1, 1), "second");
}

TEST_F(SheetPageTest, ACellTakesSeveralLines)
{
    openSheets();
    const double usual = heightOf(0), heading = heightOf(SheetGrid::HEADING);
    grid().go({1, 1});
    grid().setFocus();
    type("one");
    key(Qt::Key_Return, alt());
    type("two");
    key(Qt::Key_Return, ctrl());
    EXPECT_TRUE(grid().isEditing());
    EXPECT_GT(cellField()->height(), 2 * usual - 10) << "the field grows with its text";
    EXPECT_EQ(cellField()->verticalScrollBar()->maximum(), 0) << "and shows all of it";
    type("three");
    key(Qt::Key_Return);
    EXPECT_FALSE(grid().isEditing());
    EXPECT_EQ(text(1, 1), "one\ntwo\nthree");
    EXPECT_EQ(grid().place(), (Place{2, 1}));

    // The row is higher, and the others are below it.
    EXPECT_GT(heightOf(0), usual + 20);
    EXPECT_EQ(heightOf(1), usual);
    EXPECT_EQ(grid().boundsOf(1, 0).top(), grid().boundsOf(0, 0).bottom());
    click(placeOf(2, 0));
    EXPECT_EQ(grid().place(), (Place{3, 0}));
    click(Shown{&grid(), QRect(grid().boundsOf(0, 0).bottomLeft().toPoint() + QPoint(10, -6), QSize(2, 2))});
    EXPECT_EQ(grid().place(), (Place{1, 0})) << "also at the lower end of the high one";

    // In a text of several lines the arrows go from line to line.
    grid().go({1, 1});
    key(Qt::Key_F2);
    key(Qt::Key_Up);
    type("!");
    key(Qt::Key_Return);
    EXPECT_EQ(text(1, 1), "one\ntwo!\nthree");
    key(Qt::Key_Z, ctrl());
    EXPECT_EQ(text(1, 1), "one\ntwo\nthree");
    grid().go({1, 1});
    key(Qt::Key_Delete);
    EXPECT_EQ(heightOf(0), usual);

    grid().go({0, 0});
    type("a");
    key(Qt::Key_Return, alt());
    type("b");
    key(Qt::Key_Return);
    EXPECT_GT(heightOf(SheetGrid::HEADING), heading + 10);
    EXPECT_EQ(grid().boundsOf(0, 0).top(), grid().boundsOf(SheetGrid::HEADING, 0).bottom());
    restart();
    sheets = shown();
    ASSERT_NE(sheets, nullptr);
    EXPECT_EQ(text(0, 0), "a\nb");
    EXPECT_GT(heightOf(SheetGrid::HEADING), heading + 10);
}

TEST_F(SheetPageTest, LineEndsStayWhenTheyArePasted)
{
    openSheets();
    clipboard("one\ntwo");
    grid().go({0, 0});
    key(Qt::Key_V, ctrl());
    EXPECT_EQ(text(0, 0) + "|" + text(1, 0), "one|two") << "into the cells below each other";
    grid().go({0, 1});
    key(Qt::Key_F2);
    key(Qt::Key_V, ctrl());
    key(Qt::Key_Return);
    EXPECT_EQ(text(0, 1), "one\ntwo") << "but into one that is being written";
    grid().go({0, 2});
    click(lineAbove());
    key(Qt::Key_V, ctrl());
    key(Qt::Key_Return);
    EXPECT_EQ(text(0, 2), "one\ntwo");

    // A cell of another spreadsheet, into a cell and into the text of one.
    clipboard("\"a \"\"b\"\"\r\nc\"\r\n");
    grid().go({3, 0});
    key(Qt::Key_V, ctrl());
    EXPECT_EQ(text(3, 0), "a \"b\"\nc");
    EXPECT_EQ(text(4, 0), "");
    grid().go({3, 1});
    type("x");
    key(Qt::Key_V, ctrl());
    key(Qt::Key_Return);
    EXPECT_EQ(text(3, 1), "xa \"b\"\nc");
    clipboard("7\r\n");
    type("1");
    key(Qt::Key_V, ctrl());
    key(Qt::Key_Return);
    EXPECT_EQ(text(4, 1), "17") << "the end of the line is not a part of the cell";

    // And back to others.
    grid().go({3, 0});
    key(Qt::Key_C, ctrl());
    EXPECT_EQ(clipboard(), "\"a \"\"b\"\"\nc\"");
    clipboard(clipboard() + "\tnext");
    grid().go({6, 0});
    key(Qt::Key_V, ctrl());
    EXPECT_EQ(text(6, 0) + "|" + text(6, 1), "a \"b\"\nc|next");
}

TEST_F(SheetPageTest, TheLineAboveGrowsOverTheCells)
{
    openSheets();
    sheets->book().change(0, {{{1, 0}, "one\ntwo\nthree", std::nullopt}});
    grid().refresh();
    grid().go({1, 0});
    settle();
    CellField* const line = lineAbove();
    const int usual = line->height();
    const QPoint cells = grid().mapTo(sheets, QPoint(0, 0));
    EXPECT_EQ(line->text(), "one\ntwo\nthree");
    EXPECT_TRUE(find(sheets, "3 lines"));
    click(line);
    settle();
    EXPECT_GT(line->height(), usual + 20);
    EXPECT_EQ(grid().mapTo(sheets, QPoint(0, 0)), cells) << "the cells stay where they are";
    line->goToEnd();
    key(Qt::Key_Return, alt());
    type("four");
    EXPECT_EQ(line->verticalScrollBar()->maximum(), 0);
    key(Qt::Key_Return);
    settle();
    EXPECT_EQ(text(1, 0), "one\ntwo\nthree\nfour");
    EXPECT_EQ(line->height(), usual);
    EXPECT_EQ(line->verticalScrollBar()->value(), 0);
    EXPECT_TRUE(grid().hasFocus());
}

TEST_F(SheetPageTest, HighRowsAreScrolledAndCut)
{
    openSheets();
    std::string many = "0";
    for (int i = 1; i < 30; ++i)
        many += "\n" + std::to_string(i);
    std::vector<sheet::Change> changes;
    for (int row = 1; row < 10; ++row)
        changes.push_back({{row, 0}, row % 2 == 0 ? "short" : many, std::nullopt});
    sheets->book().change(0, changes);
    grid().refresh();
    const double top = grid().boundsOf(SheetGrid::HEADING, 0).bottom();
    EXPECT_LT(heightOf(0), 9 * heightOf(1)) << "a row does not become as high as you like";
    EXPECT_GT(heightOf(0), 4 * heightOf(1));
    // Everything can be reached with the keys and is in sight then.
    grid().go({0, 0});
    grid().setFocus();
    std::vector<int> pages;
    for (int before = -2; before != grid().place().row; key(Qt::Key_PageDown))
        pages.push_back(before = grid().place().row);
    EXPECT_EQ(pages.back(), 9);
    EXPECT_GT(pages.size(), 2u);
    EXPECT_LT(pages.size(), 7u);
    EXPECT_GE(grid().boundsOf(8, 0).top(), top);
    EXPECT_LE(grid().boundsOf(8, 0).bottom(), grid().height());
    for (int row = 8; row >= 1; --row)
    {
        key(Qt::Key_Up);
        EXPECT_EQ(grid().place().row, row);
        EXPECT_GE(grid().boundsOf(row - 1, 0).top(), top);
        EXPECT_LE(grid().boundsOf(row - 1, 0).bottom(), grid().height());
    }
    for (int i = 0; i < 10; ++i)
        key(Qt::Key_PageUp);
    EXPECT_EQ(grid().place().row, 0);
    // All of the text is there while it is changed, also near the lower edge.
    grid().go({9, 0});
    key(Qt::Key_F2);
    settle();
    EXPECT_EQ(cellField()->text(), many);
    EXPECT_GE(cellField()->y(), 0);
    EXPECT_LE(cellField()->geometry().bottom(), grid().height());
    EXPECT_GT(cellField()->height(), heightOf(8) + 50);
    key(Qt::Key_Escape);
}

TEST_F(SheetPageTest, ATextOfSeveralLinesIsFilteredAndFound)
{
    openSheets();
    sheets->book().change(0, {{{0, 0}, "The\nname", std::nullopt}, {{1, 0}, "red\napple", std::nullopt}, {{2, 0}, "pear", std::nullopt}});
    grid().refresh();
    grid().go({0, 0});
    grid().setFocus();
    answer([this](QWidget* dialog) {
        EXPECT_TRUE(find(dialog, "Which rows are shown, by the column 'The name'?"));
        field(dialog, "Find a value")->setText("red apple");
        clickText(dialog, "None");
        field(dialog, "Find a value")->setText("");
        clickText(dialog, "OK");
    });
    key(Qt::Key_Down, alt());
    settle();
    EXPECT_EQ(grid().rowOf(0), 2);
    key(Qt::Key_F, ctrl());
    type("red app");
    key(Qt::Key_Return);
    EXPECT_TRUE(find(sheets, "Only in rows that the filter hides: 1"));
}

TEST_F(SheetPageTest, WhatWasCopiedElsewhereIsPastedAsItIs)
{
    openSheets();
    write({1, 0}, "=1+1");
    grid().go({1, 0});
    key(Qt::Key_C, ctrl());
    grid().go({1, 1});
    key(Qt::Key_V, ctrl());
    EXPECT_EQ(text(1, 1), "=1+1");
    clipboard("2"); // another program, with the same text by chance
    grid().go({1, 2});
    key(Qt::Key_V, ctrl());
    EXPECT_EQ(text(1, 2), "2");
}

TEST_F(SheetPageTest, ATreeStaysIfACellCannotBeStored)
{
    openSheets();
    sheet::Rule rule;
    rule.kind = sheet::Rule::Kind::Integer;
    sheets->book().setRule(0, 0, rule);
    (void)store().createTree("Work");
    grid().go({1, 0});
    grid().setFocus();
    type("text");
    ASSERT_TRUE(grid().isEditing());
    window->command(Host::Command::DeleteTree, treeId());
    settle(); // without a question: the fixture would report it
    EXPECT_EQ(store().trees().size(), 2u);
    EXPECT_TRUE(grid().isEditing());
    EXPECT_NE(textsIn(sheets).find("does not fit"), std::string::npos);
    key(Qt::Key_Escape);
    answerWith("Delete");
    window->command(Host::Command::DeleteTree, treeId());
    settle();
    EXPECT_EQ(store().trees().size(), 1u);
}

TEST_F(SheetPageTest, ARefusedTextStaysInTheLine)
{
    openSheets();
    sheet::Rule rule;
    rule.kind = sheet::Rule::Kind::Integer;
    sheets->book().setRule(0, 0, rule);
    (void)store().createTree("Work");
    grid().go({1, 0});
    auto* const line = lineAbove();
    click(line);
    type("text");
    click(placeOf(4, 3));
    EXPECT_EQ(line->text(), "text");
    EXPECT_TRUE(line->hasFocus());
    EXPECT_EQ(grid().place(), (Place{1, 0})) << "the text is for this cell";
    EXPECT_NE(textsIn(sheets).find("does not fit"), std::string::npos);
    // The menu would be for this cell, and not for the one that is clicked.
    sheets->book().change(0, {{{1, 0}, "7", std::nullopt}});
    askForMenu(placeOf(4, 3));
    EXPECT_EQ(openMenu(), nullptr);
    EXPECT_EQ(text(1, 0), "7");
    EXPECT_EQ(line->text(), "text");
    EXPECT_TRUE(line->hasFocus());
    // Also when the user goes to another part of the window.
    click(first<QTreeView>(window)->viewport());
    EXPECT_FALSE(line->hasFocus());
    EXPECT_EQ(line->text(), "text");
    EXPECT_FALSE(window->finishPages());
    window->command(Host::Command::DeleteTree, treeId());
    settle(); // without a question
    EXPECT_EQ(store().trees().size(), 2u);
    grid().setFocus();
    key(Qt::Key_Down);
    EXPECT_TRUE(line->hasFocus());
    EXPECT_EQ(grid().place(), (Place{1, 0}));
    key(Qt::Key_Escape);
    EXPECT_EQ(line->text(), "7");
    EXPECT_TRUE(window->finishPages());
    click(placeOf(4, 3));
    EXPECT_EQ(grid().place(), (Place{5, 3}));
}

TEST_F(SheetPageTest, TheStatusLineTellsWhatIsNotStored)
{
    openSheets();
    sheet::Rule rule;
    rule.kind = sheet::Rule::Kind::Integer;
    sheets->book().setRule(0, 0, rule);
    grid().go({1, 0});
    auto* const line = lineAbove();
    click(line);
    EXPECT_TRUE(shows("Saved"));
    type("x");
    EXPECT_TRUE(shows("Being written"));
    key(Qt::Key_Return);
    EXPECT_TRUE(shows("Being written")) << "it was refused";
    key(Qt::Key_Escape);
    EXPECT_TRUE(shows("Saved"));
    // Back to what is there: nothing has to be stored.
    click(line);
    type("7");
    key(Qt::Key_Backspace);
    EXPECT_TRUE(shows("Being written"));
    click(first<QTreeView>(window)->viewport());
    EXPECT_TRUE(shows("Saved"));
    click(line);
    type("7");
    EXPECT_TRUE(shows("Being written"));
    key(Qt::Key_Return);
    EXPECT_TRUE(shows("Saved"));
    EXPECT_EQ(text(1, 0), "7");
    // The same in the cell itself.
    type("8");
    EXPECT_TRUE(shows("Being written"));
    key(Qt::Key_Return);
    EXPECT_TRUE(shows("Saved"));
}
