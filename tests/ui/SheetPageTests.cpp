#include "WindowFixture.hpp"
#include <CNAUI/scene/chart/BarChart.hpp>

using namespace treemd;
using namespace treemd::test;
using sheet::Place;

namespace
{
    class SheetPageTest : public WindowTest
    {
    protected:
        std::shared_ptr<SheetPage> sheets;

        void openSheets()
        {
            menu("Sheets of this tree");
            frames(4);
            sheets = shown();
            ASSERT_NE(sheets, nullptr);
        }
        [[nodiscard]] std::shared_ptr<SheetPage> shown() const { return lookup<SheetPage>(window->root(), ".sheet-page"); }
        [[nodiscard]] SheetGrid& grid() const { return *sheets->grid(); }
        [[nodiscard]] std::string text(int row, int column) const { return grid().sheet().cell({row, column}).text; }
        [[nodiscard]] geometry::Point2D placeOf(int line, int column) const
        {
            const auto box = grid().localToScreen(grid().boundsOf(line, column));
            return {box.getCenterX(), box.getCenterY()};
        }
        [[nodiscard]] std::shared_ptr<TabPane> names() const { return lookup<TabPane>(sheets, ".sheet-tabs"); }
        [[nodiscard]] std::string namesText() const
        {
            std::string all;
            for (const auto& tab : names()->getTabs())
                all += tab->getText() + "|";
            return all;
        }
        void write(const Place& place, const std::string& what)
        {
            grid().go(place);
            grid().requestFocus();
            type(what);
            key(KeyCode::ENTER);
        }
        void clipboard(const std::string& content) { scene::input::Clipboard::getSystemClipboard().setContent(scene::input::ClipboardContent().putString(content)); }
        [[nodiscard]] std::string clipboard() const { return scene::input::Clipboard::getSystemClipboard().getString(); }
    };
}

TEST_F(SheetPageTest, OpensBesideTheNotesAndComesBackAfterARestart)
{
    openSheets();
    EXPECT_EQ(tabs().size(), 2u);
    EXPECT_EQ(namesText(), "Sheet 1|");
    EXPECT_EQ(grid().sheet().rowCount(), 10);
    EXPECT_EQ(window->currentPage(), nullptr);
    EXPECT_NE(stage->getTitle().find("Sheets of"), std::string::npos);
    write({0, 0}, "Name");
    write({1, 0}, "Apples");
    menu("Sheets of this tree"); // once is enough
    EXPECT_EQ(tabs().size(), 2u);

    restart();
    EXPECT_EQ(tabs().size(), 2u);
    sheets = shown();
    ASSERT_NE(sheets, nullptr);
    EXPECT_EQ(text(1, 0), "Apples");
    key(KeyCode::W, ctrl());
    EXPECT_EQ(tabs().size(), 1u);
    EXPECT_NE(window->currentPage(), nullptr);
}

TEST_F(SheetPageTest, CellsAreWrittenWithTheKeys)
{
    openSheets();
    EXPECT_TRUE(grid().isFocused());
    type("Name");
    EXPECT_TRUE(grid().isEditing());
    key(KeyCode::TAB);
    type("Price");
    key(KeyCode::ENTER); // to the column where Tab has begun
    EXPECT_EQ(grid().place(), (Place{1, 0}));
    type("žluť");
    key(KeyCode::RIGHT); // leaves the cell, as it was begun by typing
    type("12,5");
    key(KeyCode::ENTER);
    EXPECT_EQ(text(0, 0) + text(0, 1) + text(1, 0) + text(1, 1), "NamePricežluť12,5");
    // F2 goes on with what is there; the arrows move in the text then.
    key(KeyCode::UP);
    key(KeyCode::F2);
    key(KeyCode::LEFT);
    type("0");
    key(KeyCode::ESCAPE);
    EXPECT_EQ(text(1, 1), "12,5");
    key(KeyCode::F2);
    type("1");
    key(KeyCode::ENTER);
    EXPECT_EQ(text(1, 1), "12,51");
    key(KeyCode::Z, ctrl());
    EXPECT_EQ(text(1, 1), "12,5");
    key(KeyCode::Y, ctrl());
    EXPECT_EQ(text(1, 1), "12,51");
    key(KeyCode::UP);
    key(KeyCode::DELETE);
    EXPECT_EQ(text(1, 1), "");
    // The heading is the first row, and nothing is above it.
    for (int i = 0; i < 5; ++i)
        key(KeyCode::UP);
    EXPECT_EQ(grid().place(), (Place{0, 1}));
    key(KeyCode::END, ctrl());
    EXPECT_EQ(grid().place(), (Place{1, 1}));
}

TEST_F(SheetPageTest, TheLineAboveWritesIntoTheCell)
{
    openSheets();
    write({2, 1}, "abc");
    click(placeOf(1, 1));
    const auto line = field(sheets, "Text of the cell");
    EXPECT_EQ(line->getText(), "abc");
    EXPECT_NE(find(sheets, "B3"), nullptr);
    click(*line);
    line->end();
    type("def");
    key(KeyCode::ENTER);
    EXPECT_EQ(text(2, 1), "abcdef");
    EXPECT_TRUE(grid().isFocused());
    // What is written there counts also if the user clicks another cell.
    click(*line);
    line->end();
    type("!");
    click(placeOf(4, 0));
    EXPECT_EQ(text(2, 1), "abcdef!");
    EXPECT_EQ(line->getText(), "");
}

TEST_F(SheetPageTest, TheMouseSelectsAndTheKeysMakeCellsBold)
{
    openSheets();
    click(placeOf(0, 0));
    click(placeOf(1, 1), MouseButton::PRIMARY, [] { Modifiers shift; shift.shift = true; return shift; }());
    EXPECT_EQ(grid().selected().size(), 4u);
    key(KeyCode::B, ctrl());
    EXPECT_EQ(grid().sheet().cell({1, 0}).style, sheet::BOLD);
    EXPECT_EQ(grid().sheet().cell({2, 1}).style, sheet::BOLD);
    clickText(sheets, "S");
    EXPECT_EQ(grid().sheet().cell({2, 1}).style, sheet::BOLD | sheet::STRIKETHROUGH);
    key(KeyCode::B, ctrl());
    EXPECT_EQ(grid().sheet().cell({2, 1}).style, sheet::STRIKETHROUGH);
    // Double click writes into a cell.
    const auto place = placeOf(3, 2);
    host.mouseMoved(place);
    host.mousePressed(place);
    host.mouseReleased(place);
    host.mousePressed(place);
    host.mouseReleased(place);
    frames(3);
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
    click(placeOf(1, 0), MouseButton::SECONDARY);
    chooseFromMenu("Insert a row above");
    EXPECT_EQ(text(3, 0), "here");
    click(placeOf(1, 0), MouseButton::SECONDARY);
    chooseFromMenu("Delete the row");
    EXPECT_EQ(text(2, 0), "here");
    click(placeOf(1, 0), MouseButton::SECONDARY);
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
    const double heading = grid().boundsOf(SheetGrid::HEADING, 0).getMinY();
    menu("Sheets of this tree");
    click(placeOf(0, 0), MouseButton::SECONDARY);
    chooseFromMenu("Fix the column A");
    EXPECT_EQ(grid().sheet().frozen, 1);
    const double before = grid().boundsOf(0, 0).getMinX(), other = grid().boundsOf(0, 1).getMinX();
    grid().go({59, 19});
    frames(2);
    EXPECT_EQ(grid().boundsOf(SheetGrid::HEADING, 0).getMinY(), heading);
    EXPECT_EQ(grid().boundsOf(0, 0).getMinX(), before);
    EXPECT_LT(grid().boundsOf(0, 1).getMinX(), other);
    EXPECT_LT(grid().boundsOf(0, 0).getMinY(), heading);
    const auto last = grid().boundsOf(58, 19);
    EXPECT_LE(last.getMaxX(), grid().getWidth());
    EXPECT_LE(last.getMaxY(), grid().getHeight());
}

TEST_F(SheetPageTest, CellsGoThroughTheClipboard)
{
    openSheets();
    // From another spreadsheet, larger than the sheet.
    clipboard("a\tb\n1\t\"two\nlines\"\n");
    grid().go({1, 1});
    grid().paste();
    frames(2);
    EXPECT_EQ(text(1, 1) + text(1, 2) + text(2, 1) + text(2, 2), "ab1two lines");
    EXPECT_EQ(grid().selected().size(), 4u);
    key(KeyCode::C, ctrl());
    EXPECT_EQ(clipboard(), "a\tb\n1\ttwo lines");
    grid().go({9, 9});
    answerWith("Add and paste");
    key(KeyCode::V, ctrl());
    EXPECT_EQ(grid().sheet().rowCount(), 11);
    EXPECT_EQ(grid().sheet().columnCount(), 11);
    EXPECT_EQ(text(10, 10), "two lines");
    key(KeyCode::Z, ctrl()); // all of it is one step
    EXPECT_EQ(grid().sheet().rowCount(), 10);
    EXPECT_EQ(grid().sheet().columnCount(), 10);
    EXPECT_EQ(text(9, 9), "");
}

TEST_F(SheetPageTest, SheetsAreAddedRenamedMovedAndDeleted)
{
    openSheets();
    write({1, 1}, "first");
    click(*find(sheets, "+"));
    EXPECT_EQ(namesText(), "Sheet 1|Sheet 2|");
    EXPECT_EQ(sheets->sheetIndex(), 1);
    EXPECT_EQ(text(1, 1), "");
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        std::dynamic_pointer_cast<TextField>(pane->lookup(".text-field"))->setText("Garden");
        clickText(pane, "OK");
    });
    menu("Rename the sheet…");
    EXPECT_EQ(namesText(), "Sheet 1|Garden|");
    menu("Move it to the left");
    EXPECT_EQ(namesText(), "Garden|Sheet 1|");
    EXPECT_EQ(sheets->sheetIndex(), 0);
    key(KeyCode::PAGE_DOWN, ctrl());
    EXPECT_EQ(text(1, 1), "first");
    // With the mouse to the other side.
    const auto garden = find(names(), "Garden");
    ASSERT_NE(garden, nullptr);
    drag(*garden, {center(*find(names(), "Sheet 1")).getX() + 40, center(*garden).getY()});
    EXPECT_EQ(namesText(), "Sheet 1|Garden|");
    EXPECT_EQ(sheets->book().sheet(1).name, "Garden");
    wait(800); // else it is a double click, which renames the sheet
    clickText(names(), "Sheet 1");
    EXPECT_EQ(sheets->sheetIndex(), 0);
    answerWith("Delete");
    menu("Delete the sheet…");
    EXPECT_EQ(namesText(), "Garden|");
    grid().requestFocus();
    key(KeyCode::Z, ctrl());
    EXPECT_EQ(namesText(), "Sheet 1|Garden|");
    EXPECT_EQ(text(1, 1), "first");
}

TEST_F(SheetPageTest, EachTreeHasItsOwnSheets)
{
    openSheets();
    write({1, 1}, "here");
    const Id other = store().createTree("Work").id;
    window->command(Host::Command::Sheets, other);
    frames(4);
    EXPECT_EQ(tabs().size(), 3u);
    // A deleted tree takes them along, and the question says so.
    window->command(Host::Command::Sheets, treeId());
    frames(4);
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        EXPECT_NE(textsIn(pane).find("its sheet"), std::string::npos) << textsIn(pane);
        clickText(pane, "Delete");
    });
    window->command(Host::Command::DeleteTree, treeId());
    frames(5);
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
    frames(3);
    key(KeyCode::UP, alt());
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
    EXPECT_EQ(field(sheets, "Text of the cell")->getText(), "=A2*3");
    key(KeyCode::C, ctrl());
    EXPECT_EQ(clipboard(), "15");
    grid().go({3, 1});
    key(KeyCode::V, ctrl());
    EXPECT_EQ(text(3, 1), "=B3*3") << "the formula goes along, not its value";
    // Filled down each row has its own cell.
    write({1, 2}, "=A2&\"!\"");
    grid().go({1, 2});
    key(KeyCode::DOWN, [] { Modifiers shift; shift.shift = true; return shift; }());
    key(KeyCode::D, ctrl());
    EXPECT_EQ(text(2, 2), "=A3&\"!\"");
    // While a function is written, its arguments are told; a mistake is explained.
    grid().go({5, 0});
    type("=ROUND(");
    EXPECT_NE(find(sheets, "ROUND(number; [digits])"), nullptr);
    type("1,5)");
    key(KeyCode::ENTER);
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
    frames(2);
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        clickText(pane, "Descending");
        clickText(pane, "OK");
    });
    // The button is at the right edge of the heading.
    const auto heading = grid().localToScreen(grid().boundsOf(SheetGrid::HEADING, 1));
    click({heading.getMaxX() - 12, heading.getCenterY()});
    frames(2);
    EXPECT_EQ(grid().rowOf(0), 2);
    EXPECT_EQ(grid().rowOf(1), 1);
    EXPECT_EQ(text(1, 0), "pear") << "the sheet stays";
    // What is written now does not jump away.
    write({3, 1}, "9");
    EXPECT_EQ(grid().rowOf(2), 3);
    clickText(sheets, "Apply again");
    EXPECT_EQ(grid().rowOf(0), 3);

    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        const auto search = field(pane, "Find a value");
        search->setText("app");
        frames(2);
        clickText(pane, "None");
        clickText(pane, "OK");
    });
    grid().go({0, 0});
    grid().requestFocus();
    key(KeyCode::DOWN, alt());
    frames(2);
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
    EXPECT_EQ(find(sheets, "Show all rows"), nullptr);
}

TEST_F(SheetPageTest, AColumnTakesOnlyWhatIsAllowed)
{
    openSheets();
    write({1, 0}, "50");
    const auto choose = [](const std::shared_ptr<scene::Parent>& pane, const std::string& name) {
        std::dynamic_pointer_cast<ComboBox<std::string>>(pane->lookup(".combo-box"))->setValue(name);
    };
    answer([this, choose](const std::shared_ptr<scene::Parent>& pane) {
        choose(pane, "Integer");
        std::vector<std::shared_ptr<ComboBox<std::string>>> boxes;
        for (const auto& node : pane->lookupAll(".combo-box"))
            boxes.push_back(std::dynamic_pointer_cast<ComboBox<std::string>>(node));
        ASSERT_EQ(boxes.size(), 2u);
        boxes[1]->setValue("less than");
        frames(2);
        clickText(pane, "OK"); // without a number it means nothing
        EXPECT_NE(textsIn(pane).find("is no number"), std::string::npos) << textsIn(pane);
        for (const auto& node : pane->lookupAll(".text-field"))
            if (const auto bound = std::dynamic_pointer_cast<TextField>(node); bound && bound->isVisible() && bound->getText().empty())
            {
                bound->setText("10");
                break;
            }
        clickText(pane, "OK");
    });
    menu("Allowed values…");
    frames(3);
    EXPECT_EQ(grid().sheet().columns[0].rule.first, "10");
    EXPECT_NE(sheets->book().problemAt(0, {1, 0}), "");
    grid().go({2, 0});
    grid().requestFocus();
    type("11");
    key(KeyCode::ENTER);
    EXPECT_TRUE(grid().isEditing()) << "it was refused, and the user can put it right";
    EXPECT_NE(textsIn(sheets).find("does not fit"), std::string::npos);
    EXPECT_FALSE(window->finishPages());
    key(KeyCode::BACK_SPACE);
    key(KeyCode::ENTER);
    EXPECT_EQ(text(2, 0), "1");

    answer([this, choose](const std::shared_ptr<scene::Parent>& pane) {
        choose(pane, "List");
        frames(2);
        fieldArea(pane)->setText("open\ndone");
        clickText(pane, "OK");
    });
    grid().go({1, 1});
    menu("Allowed values…");
    frames(3);
    grid().requestFocus();
    key(KeyCode::DOWN, alt());
    key(KeyCode::DOWN);
    key(KeyCode::ENTER);
    EXPECT_EQ(text(1, 1), "done");
    EXPECT_TRUE(grid().isFocused());
    // The button beside the cell does the same.
    const auto box = grid().localToScreen(grid().boundsOf(0, 1));
    click({box.getMaxX() + 6, box.getCenterY()});
    frames(2);
    clickText(sheets, "open");
    EXPECT_EQ(text(1, 1), "open");
}

TEST_F(SheetPageTest, ChartsStandBesideTheCellsAndFollowThem)
{
    openSheets();
    clipboard("Month\tIncome\tCosts\nMay\t10\t3\nJune\t12\t4\nJuly\t9\t5");
    grid().go({0, 0});
    grid().paste();
    frames(2);
    grid().go({1, 0});
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        EXPECT_NE(pane->lookup(".sheet-chart"), nullptr) << "it is shown at once what it looks like";
        field(pane, "Title")->setText("The year");
        frames(2);
        clickText(pane, "OK");
    });
    press(sheets, "Chart…");
    frames(3);
    ASSERT_EQ(grid().sheet().charts.size(), 1u);
    EXPECT_EQ(grid().sheet().charts[0].values, (std::vector<int>{1, 2}));
    auto chart = std::dynamic_pointer_cast<scene::chart::BarChart<std::string, double>>(sheets->lookup(".sheet-chart"));
    ASSERT_NE(chart, nullptr);
    EXPECT_EQ(chart->getTitle(), "The year");
    EXPECT_EQ(chart->getData().size(), 2);
    write({4, 1}, "20");
    write({4, 0}, "August");
    chart = std::dynamic_pointer_cast<scene::chart::BarChart<std::string, double>>(sheets->lookup(".sheet-chart"));
    EXPECT_EQ(chart->getData().get(0)->getData().size(), 4);

    // Each kind can be drawn.
    for (const std::string kind : {"Stacked bars", "Lines", "Areas", "Pie", "Points"})
    {
        answer([this, kind](const std::shared_ptr<scene::Parent>& pane) {
            std::vector<std::shared_ptr<ComboBox<std::string>>> boxes;
            for (const auto& node : pane->lookupAll(".combo-box"))
                boxes.push_back(std::dynamic_pointer_cast<ComboBox<std::string>>(node));
            boxes[0]->setValue(kind);
            if (kind == "Points")
                boxes[1]->setValue("The numbers of the rows");
            frames(2);
            clickText(pane, "OK");
        });
        clickText(sheets, "Edit…");
        frames(4);
        EXPECT_NE(sheets->lookup(".sheet-chart"), nullptr) << kind;
    }
    EXPECT_EQ(grid().sheet().charts[0].kind, sheet::Chart::Kind::Points);
    clickText(sheets, "✕");
    EXPECT_EQ(sheets->lookup(".sheet-chart"), nullptr);
    restart();
    sheets = shown();
    ASSERT_NE(sheets, nullptr);
    EXPECT_NE(sheets->lookup(".sheet-chart"), nullptr) << "a sheet with charts opens with them";
    const auto box = std::dynamic_pointer_cast<scene::Parent>(sheets->lookup(".sheet-chart-box"));
    clickText(box, "Delete");
    frames(3);
    EXPECT_EQ(sheets->lookup(".sheet-chart"), nullptr);
    grid().undo(false);
    EXPECT_EQ(grid().sheet().charts.size(), 1u);
}

TEST_F(SheetPageTest, TheMenuOfASheetIsForTheOneThatWasClicked)
{
    openSheets();
    write({1, 1}, "first");
    click(*find(sheets, "+"));
    write({1, 1}, "second");
    ASSERT_EQ(sheets->sheetIndex(), 1);
    click(*find(names(), "Sheet 1"), MouseButton::SECONDARY);
    EXPECT_EQ(sheets->sheetIndex(), 0) << "the user sees what the menu is for";
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        EXPECT_NE(textsIn(pane).find("Sheet 1"), std::string::npos) << textsIn(pane);
        clickText(pane, "Delete");
    });
    chooseFromMenu("Delete the sheet…");
    frames(3);
    EXPECT_EQ(namesText(), "Sheet 2|");
    EXPECT_EQ(text(1, 1), "second");
}

TEST_F(SheetPageTest, WhatWasCopiedElsewhereIsPastedAsItIs)
{
    openSheets();
    write({1, 0}, "=1+1");
    grid().go({1, 0});
    key(KeyCode::C, ctrl());
    grid().go({1, 1});
    key(KeyCode::V, ctrl());
    EXPECT_EQ(text(1, 1), "=1+1");
    clipboard("2"); // another program, with the same text by chance
    grid().go({1, 2});
    key(KeyCode::V, ctrl());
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
    grid().requestFocus();
    type("text");
    ASSERT_TRUE(grid().isEditing());
    window->command(Host::Command::DeleteTree, treeId());
    frames(5); // without a question: the fixture would report it
    EXPECT_EQ(store().trees().size(), 2u);
    EXPECT_TRUE(grid().isEditing());
    EXPECT_NE(textsIn(sheets).find("does not fit"), std::string::npos);
    key(KeyCode::ESCAPE);
    answerWith("Delete");
    window->command(Host::Command::DeleteTree, treeId());
    frames(5);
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
    const auto line = field(sheets, "Text of the cell");
    click(*line);
    type("text");
    click(placeOf(4, 3));
    EXPECT_EQ(line->getText(), "text");
    EXPECT_TRUE(line->isFocused());
    EXPECT_EQ(grid().place(), (Place{1, 0})) << "the text is for this cell";
    EXPECT_NE(textsIn(sheets).find("does not fit"), std::string::npos);
    // The menu would be for this cell, and not for the one that is clicked.
    sheets->book().change(0, {{{1, 0}, "7", std::nullopt}});
    click(placeOf(4, 3), MouseButton::SECONDARY);
    for (stage::Window* each : std::vector<stage::Window*>(stage::Window::getWindows().asVector()))
        EXPECT_EQ(dynamic_cast<ContextMenu*>(each), nullptr);
    EXPECT_EQ(text(1, 0), "7");
    EXPECT_EQ(line->getText(), "text");
    EXPECT_TRUE(line->isFocused());
    // Also when the user goes to another part of the window.
    click(*window->root()->lookup(".tree-view"));
    EXPECT_FALSE(line->isFocused());
    EXPECT_EQ(line->getText(), "text");
    EXPECT_FALSE(window->finishPages());
    window->command(Host::Command::DeleteTree, treeId());
    frames(5); // without a question
    EXPECT_EQ(store().trees().size(), 2u);
    grid().requestFocus();
    key(KeyCode::DOWN);
    EXPECT_TRUE(line->isFocused());
    EXPECT_EQ(grid().place(), (Place{1, 0}));
    key(KeyCode::ESCAPE);
    EXPECT_EQ(line->getText(), "7");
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
    const auto line = field(sheets, "Text of the cell");
    click(*line);
    EXPECT_TRUE(shows("Saved"));
    type("x");
    EXPECT_TRUE(shows("Being written"));
    key(KeyCode::ENTER);
    EXPECT_TRUE(shows("Being written")) << "it was refused";
    key(KeyCode::ESCAPE);
    EXPECT_TRUE(shows("Saved"));
    // Back to what is there: nothing has to be stored.
    click(*line);
    type("7");
    key(KeyCode::BACK_SPACE);
    EXPECT_TRUE(shows("Being written"));
    click(*window->root()->lookup(".tree-view"));
    EXPECT_TRUE(shows("Saved"));
    click(*line);
    type("7");
    EXPECT_TRUE(shows("Being written"));
    key(KeyCode::ENTER);
    EXPECT_TRUE(shows("Saved"));
    EXPECT_EQ(text(1, 0), "7");
    // The same in the cell itself.
    type("8");
    EXPECT_TRUE(shows("Being written"));
    key(KeyCode::ENTER);
    EXPECT_TRUE(shows("Saved"));
}
