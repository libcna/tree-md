#include "treemd/ui/SheetPage.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

#include <QBoxLayout>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QScrollBar>
#include <QTabBar>

#include "treemd/core/sheet/SheetFormula.hpp"
#include "treemd/ui/CellField.hpp"
#include "treemd/ui/SheetDialogs.hpp"
#include "treemd/ui/Widgets.hpp"

namespace treemd::ui
{
    namespace
    {
        /// "ROUND(number; [digits])" for the innermost function in a formula whose bracket is still open.
        std::string openFunction(const std::string& text)
        {
            if (!core::sheet::isFormula(text))
                return {};
            std::vector<std::string> names;
            std::string name;
            bool isText = false;
            for (const char c : text)
            {
                if (c == '"')
                    isText = !isText;
                if (isText)
                    continue;
                if (c == '(')
                    names.push_back(core::utils::foldCase(name));
                else if (c == ')' && !names.empty())
                    names.pop_back();
                (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' ? name += c : name = {};
            }
            for (auto open = names.rbegin(); open != names.rend(); ++open)
                for (const auto& each : core::sheet::functionList())
                    if (core::utils::foldCase(each.name) == *open)
                        return each.name + "(" + each.arguments + ")";
            return {};
        }

        std::string counted(std::size_t count, const std::string& what) { return count == 1 ? "the " + what : std::to_string(count) + " " + what + "s"; }

        /// What is said about the present cell, on one line that is cut at its end if there is no room for it.
        class Hint : public QLabel
        {
        public:
            Hint() { setTextFormat(Qt::PlainText); }
            [[nodiscard]] QSize sizeHint() const override { return {std::min(px(460), QLabel::sizeHint().width()), QLabel::sizeHint().height()}; }
            [[nodiscard]] QSize minimumSizeHint() const override { return {0, QLabel::minimumSizeHint().height()}; }

        protected:
            void paintEvent(QPaintEvent*) override
            {
                QPainter painter(this);
                painter.setPen(hasClass(this, "error-text") ? theme().error : theme().dim);
                painter.drawText(rect(), Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine, fontMetrics().elidedText(text(), Qt::ElideRight, width()));
            }
        };
    }

    SheetPage::SheetPage(Host& host, Id treeId) : host_(host), book_(host.vault().store(), treeId)
    {
        setClass(this, "sheet-page");
        if (const auto tree = host.vault().store().tree(treeId))
            treeUuid_ = tree->uuid;
        SheetGrid::Callbacks callbacks;
        callbacks.changed = [this] { refresh(); };
        callbacks.moved = [this] { moved(); };
        callbacks.fillMenu = [this](QMenu& menu) { fillMenu(menu); };
        callbacks.filter = [this](int column) { filter(column); };
        callbacks.isFree = [this] {
            if (finishLine())
                return true;
            line_->setFocus(); // to be put right there
            return false;
        };
        grid_ = new SheetGrid(host, book_, std::move(callbacks));

        empty_ = column(10, {styledLabel("This tree has no sheets.", "dim"), button("New sheet", [this] { addSheet(); })});
        for (int i = 0; i < 2; ++i)
            empty_->layout()->setAlignment(empty_->layout()->itemAt(i)->widget(), Qt::AlignHCenter);
        auto* middle = new QWidget;
        auto* both = new QVBoxLayout(middle);
        both->setContentsMargins(0, 0, 0, 0);
        both->addWidget(grid_, 1);
        both->addWidget(empty_, 0, Qt::AlignCenter);

        charts_ = new SheetCharts(host_, {[this] { editChart(); }, [this] { showCharts(false); }, [this](const std::string& uuid) { editChart(uuid); },
                                          [this](const std::string& uuid) { removeChart(uuid); }});
        charts_->hide();
        split_ = new Splitter;
        split_->addWidget(middle);
        split_->addWidget(charts_);
        split_->setStretchFactor(0, 1); // the charts keep their width
        split_->setStretchFactor(1, 0);

        auto* all = new QVBoxLayout(this);
        all->setContentsMargins(0, 0, 0, 0);
        all->setSpacing(0);
        all->addWidget(tools_ = buildTools());
        all->addWidget(lineBar_ = buildLine());
        all->addWidget(findBar_ = buildFindBar());
        all->addWidget(split_, 1);
        all->addWidget(tabsBar_ = buildTabs());
        applySettings();
        refresh();
    }

    std::string SheetPage::title() const
    {
        const auto tree = host_.vault().store().tree(treeId());
        return "Sheets of " + (tree ? tree->name : std::string("a tree"));
    }

    // --- the parts ----------------------------------------------------------------------------------------------------

    QFrame* SheetPage::buildTools()
    {
        const auto tool = [this](const std::string& text, const std::string& tip, std::function<void()> action) {
            return toolButton(text, tip, [this, action = std::move(action)] {
                action();
                focusGrid();
            });
        };
        const auto style = [&](const std::string& text, const std::string& tip, int which) {
            auto* made = tool(text, tip, [this, which] {
                grid_->toggleStyle(which);
                moved(); // the button has switched itself, whatever came of it
            });
            made->setCheckable(true);
            QFont look;
            if (which != core::sheet::STRIKETHROUGH)
                which == core::sheet::BOLD ? look.setBold(true) : look.setItalic(true);
            made->setFont(look);
            return made;
        };
        undo_ = tool("↶", "Take the last change back (Ctrl+Z)", [this] { if (finish()) grid_->undo(false); });
        redo_ = tool("↷", "Do it again (Ctrl+Y)", [this] { if (finish()) grid_->undo(true); });
        bold_ = style("B", "Bold: the whole cell (Ctrl+B)", core::sheet::BOLD);
        italic_ = style("I", "Italic: the whole cell (Ctrl+I)", core::sheet::ITALIC);
        strikethrough_ = style("S", "Strikethrough: the whole cell (Ctrl+Shift+S)", core::sheet::STRIKETHROUGH);
        auto* row = tool("+ Row", "Add a row at the end", [this] { addRows(1); });
        auto* rows = tool("+ 10 rows", "Add 10 rows at the end", [this] { addRows(10); });
        auto* column = tool("+ Column", "Add a column at the end", [this] { addColumns(1); });
        auto* columns = tool("+ 10 columns", "Add 10 columns at the end", [this] { addColumns(10); });
        frozen_ = new MenuButton("Fixed columns");
        setClass(frozen_, "tool-button");
        frozen_->setFocusPolicy(Qt::NoFocus);
        setTip(frozen_, "Columns at the left that stay in sight, as the heading does");
        frozen_->setMenu(new QMenu(frozen_));
        connect(frozen_->menu(), &QMenu::aboutToShow, this, [this] { fillFrozenMenu(); });
        auto* rule = tool("Allowed values…", "Choose what may stand in this column", [this] { editRule(); });
        auto* filters = tool("Filter…", "Choose which rows are shown by the values of this column, and sort them (Alt+Down in the heading)", [this] { filter(); });
        auto* look = toolButton("Find", "Find a text in this sheet (Ctrl+F)", [this] { showFind(); });
        allRows_ = tool("Show all rows", "Without filters and in the order of the sheet", [this] { showAllRows(); });
        arrange_ = tool("Apply again", "Filter and sort by what the cells are now", [this] { arrange(); });
        auto* chart = tool("Chart…", "Draw the selected cells as a chart", [this] { editChart(); });
        chartsButton_ = tool("Charts", "Show or hide the charts of the sheet", [this] { showCharts(chartsButton_->isChecked()); });
        chartsButton_->setCheckable(true);
        forSheet_ = {bold_, italic_, strikethrough_, row, rows, column, columns, frozen_, look, filters, rule, chart};

        auto* bar = new QFrame;
        setClass(bar, "markdown-bar");
        auto* line = new FlowLayout(bar, 1);
        for (QWidget* each : std::initializer_list<QWidget*>{undo_, redo_, separator(), bold_, italic_, strikethrough_, separator(), row, rows, column, columns, separator(),
                                                             frozen_, rule, separator(), look, filters, allRows_, arrange_, separator(), chart, chartsButton_})
            line->addWidget(each);
        return bar;
    }

    QFrame* SheetPage::buildLine()
    {
        place_ = styledLabel("", "cell-place");
        place_->setAlignment(Qt::AlignCenter);
        lineRoom_ = new QWidget;
        line_ = new CellField(false, this);
        line_->setPlaceholderText("Text of the cell");
        line_->installEventFilter(this);
        connect(line_, &QPlainTextEdit::textChanged, this, [this] {
            if (refreshing_ || !line_->hasFocus())
                return;
            isLineTyped_ = true;
            placeLine();
            showHint();
            host_.pageChanged(); // the status line tells that something is not stored yet
        });
        hint_ = new Hint;
        auto* bar = row(6, {place_, lineRoom_, hint_});
        static_cast<QBoxLayout*>(bar->layout())->setStretchFactor(lineRoom_, 1);
        setClass(bar, "cell-line");
        for (QWidget* each : {static_cast<QWidget*>(bar), lineRoom_})
            each->installEventFilter(this);
        forSheet_.push_back(bar);
        forSheet_.push_back(line_);
        return bar;
    }

    QWidget* SheetPage::buildFindBar()
    {
        findField_ = new ColumnField(24);
        findField_->setPlaceholderText("Find in this sheet");
        filterKeys(findField_, [this](QKeyEvent& event) {
            const bool isEnter = event.key() == Qt::Key_Return || event.key() == Qt::Key_Enter;
            if (event.key() == Qt::Key_Escape)
                closeFind();
            else if (isEnter)
                find(!(event.modifiers() & Qt::ShiftModifier));
            else
                return false;
            return true;
        });
        findStatus_ = styledLabel("", "dim");
        auto* const bar = row(px(6), {label("Find:"), findField_, toolButton("Previous", "The cell before (Shift+Enter)", [this] { find(false); }),
                                      toolButton("Next", "The next cell (Enter)", [this] { find(true); }), findStatus_, spring(), toolButton("✕", "Close (Esc)", [this] { closeFind(); })});
        setClass(bar, "find-bar");
        bar->hide();
        forSheet_.push_back(bar);
        return bar;
    }

    QFrame* SheetPage::buildTabs()
    {
        tabs_ = new QTabBar;
        setClass(tabs_, "sheet-tabs");
        tabs_->setShape(QTabBar::RoundedSouth);
        tabs_->setDrawBase(false);
        tabs_->setExpanding(false);
        tabs_->setMovable(true);
        tabs_->setElideMode(Qt::ElideNone);
        tabs_->setUsesScrollButtons(true);
        tabs_->setFocusPolicy(Qt::NoFocus);
        tabs_->installEventFilter(this);
        connect(tabs_, &QTabBar::currentChanged, this, [this] {
            // Later: the tab may be dragged from now on.
            if (!refreshing_)
                later(this, [this] {
                    if (const int chosen = sheetOf(tabs_->currentIndex()); chosen >= 0 && chosen != sheetIndex())
                        showSheet(chosen);
                });
        });
        connect(tabs_, &QTabBar::tabBarDoubleClicked, this, [this] { later(this, [this] { renameSheet(); }); });
        tabMenu_ = new QMenu(this);
        tabMenu_->addAction("Rename…", this, [this] { renameSheet(); });
        tabMenu_->addAction("Copy the sheet", this, [this] { copySheet(); });
        tabMenu_->addSeparator();
        tabMenu_->addAction("Move to the left", this, [this] { moveSheet(-1); });
        tabMenu_->addAction("Move to the right", this, [this] { moveSheet(1); });
        tabMenu_->addSeparator();
        tabMenu_->addAction("Delete the sheet…", this, [this] { deleteSheet(); });
        tabs_->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(tabs_, &QWidget::customContextMenuRequested, this, [this](QPoint place) { showTabMenu(place); });

        auto* bar = row(2, {toolButton("+", "New sheet", [this] { addSheet(); })});
        setClass(bar, "sheet-bar");
        auto* names = static_cast<QBoxLayout*>(bar->layout());
        names->addSpacing(4);
        names->addWidget(tabs_, 1, Qt::AlignTop);
        return bar;
    }

    void SheetPage::showTabMenu(QPoint place)
    {
        const int index = sheetOf(tabs_->tabAt(place));
        if (index < 0)
            return;
        // The menu is for the sheet that was clicked.
        if (index != sheetIndex())
            showSheet(index);
        if (index == sheetIndex()) // else the text in a cell was refused
            tabMenu_->popup(tabs_->mapToGlobal(place));
    }

    bool SheetPage::eventFilter(QObject* watched, QEvent* event)
    {
        if (watched == tabs_ && event->type() == QEvent::MouseButtonPress)
        {
            const auto& mouse = static_cast<QMouseEvent&>(*event);
            if (const int tab = tabs_->tabAt(mouse.position().toPoint()); tab >= 0 && mouse.button() == Qt::LeftButton)
                held_ = Held{mouse.position().toPoint().x(), tabs_->tabRect(tab)};
        }
        else if (watched == tabs_ && held_ && (event->type() == QEvent::MouseButtonRelease || event->type() == QEvent::Hide))
        {
            // The tab goes where its edge is now, also if the mouse was too fast for the others to make room on the way.
            int to = tabs_->currentIndex();
            if (event->type() == QEvent::MouseButtonRelease)
            {
                const QRect box = held_->box.translated(static_cast<QMouseEvent*>(event)->position().toPoint().x() - held_->x, 0);
                while (to > 0 && box.left() < tabs_->tabRect(to - 1).center().x())
                    --to;
                while (to + 1 < tabs_->count() && box.right() > tabs_->tabRect(to + 1).center().x())
                    ++to;
            }
            later(this, [this, to] { tabMoved(to); });
        }
        else if ((watched == lineBar_ || watched == lineRoom_) && (event->type() == QEvent::Move || event->type() == QEvent::Resize))
            later(this, [this] { placeLine(); }); // when all have their places
        else if (watched == line_ && event->type() == QEvent::FocusIn)
            placeLine();
        else if (watched == line_ && event->type() == QEvent::FocusOut)
        {
            placeLine();
            const auto reason = static_cast<QFocusEvent*>(event)->reason();
            if (reason != Qt::PopupFocusReason && reason != Qt::MenuBarFocusReason) // from there it comes back
                (void)finishLine();
        }
        else if (watched == line_ && event->type() == QEvent::KeyPress)
        {
            const auto& key = static_cast<QKeyEvent&>(*event);
            const int code = key.key();
            const bool isEnter = (code == Qt::Key_Return || code == Qt::Key_Enter) && !(key.modifiers() & (Qt::AltModifier | Qt::ControlModifier));
            if (!isEnter && code != Qt::Key_Escape)
                return false;
            if (isEnter && !finishLine())
                return true;
            isLineTyped_ = false;
            grid_->cancelEdit(); // and with it what was said about the text
            focusGrid();
            return true;
        }
        return QWidget::eventFilter(watched, event);
    }

    void SheetPage::keyPressEvent(QKeyEvent* event)
    {
        const bool isBack = event->key() == Qt::Key_PageUp;
        if ((event->modifiers() & ~Qt::KeypadModifier) != Qt::ControlModifier || (!isBack && event->key() != Qt::Key_PageDown))
            return QWidget::keyPressEvent(event);
        if (const int next = sheetIndex() + (isBack ? -1 : 1); next >= 0 && next < book_.count())
        {
            showSheet(next);
            focusGrid();
        }
    }

    // --- what is shown ------------------------------------------------------------------------------------------------

    void SheetPage::refresh()
    {
        const bool isEmpty = book_.count() == 0;
        empty_->setVisible(isEmpty);
        grid_->setVisible(!isEmpty);
        for (QWidget* each : forSheet_)
            each->setEnabled(!isEmpty);
        undo_->setEnabled(book_.canUndo());
        redo_->setEnabled(book_.canRedo());
        if (!isEmpty)
        {
            if (sheetIndex() >= book_.count())
                grid_->show(book_.count() - 1);
            else
                grid_->refresh();
        }
        refreshTabs();
        const auto isFiltered = [](const core::sheet::Column& column) { return column.filter.has_value(); };
        const bool isArranged = !isEmpty && (grid_->sheet().sort || std::ranges::any_of(grid_->sheet().columns, isFiltered));
        allRows_->setVisible(isArranged);
        arrange_->setVisible(isArranged);
        refreshCharts();
        moved();
    }

    void SheetPage::fillFrozenMenu()
    {
        QMenu& menu = *frozen_->menu();
        menu.clear();
        const auto& present = grid_->sheet();
        for (int count = 0; count <= std::min(5, present.columnCount() - 1); ++count)
        {
            const std::string name = count == 0 ? "None" : count == 1 ? "A" : "A to " + core::sheet::columnName(count - 1);
            menu.addAction(qs((present.frozen == count ? "● " : "    ") + name), this, [this, count] { freeze(count); });
        }
    }

    void SheetPage::refreshCharts()
    {
        const bool hasCharts = book_.count() > 0 && !grid_->sheet().charts.empty(), isShown = hasCharts && areChartsShown_;
        chartsButton_->setVisible(hasCharts);
        chartsButton_->setChecked(isShown);
        if (isShown)
            charts_->show(book_, sheetIndex(), grid_->rows());
        if (isShown == !charts_->isHidden())
            return;
        charts_->setVisible(isShown);
        if (isShown)
            split_->setDivider(0.6);
    }

    int SheetPage::sheetOf(int tab) const
    {
        const std::string uuid = str(tabs_->tabData(tab).toString());
        for (int i = 0; i < book_.count(); ++i)
            if (book_.sheet(i).uuid == uuid)
                return i;
        return -1;
    }

    void SheetPage::refreshTabs()
    {
        if (held_)
            return; // the tab may be on its way to another place: tabMoved() comes
        refreshing_ = true;
        // The tabs that stay are the same ones, so that they do not go and come again before the eyes of the user.
        for (int i = tabs_->count() - 1; i >= 0; --i)
            if (sheetOf(i) < 0)
                tabs_->removeTab(i);
        for (int i = 0; i < book_.count(); ++i)
        {
            int at = i;
            while (at < tabs_->count() && sheetOf(at) != i)
                ++at;
            if (at == tabs_->count())
                tabs_->setTabData(tabs_->insertTab(i, QString()), qs(book_.sheet(i).uuid));
            else if (at != i)
                tabs_->moveTab(at, i);
            tabs_->setTabText(i, plain(book_.sheet(i).name));
        }
        if (book_.count() > 0)
            tabs_->setCurrentIndex(sheetIndex());
        refreshing_ = false;
    }

    void SheetPage::moved()
    {
        if (grid_ == nullptr || line_ == nullptr)
            return; // it is being made
        if (book_.count() > 0)
        {
            place_->setText(qs(core::sheet::placeName(grid_->place())));
            if (!isLineTyped_)
            {
                refreshing_ = true;
                line_->setText(grid_->text());
                refreshing_ = false;
                placeLine();
            }
            const auto places = grid_->selected();
            const auto all = [&](int style) {
                return std::ranges::all_of(places, [&](const core::sheet::Place& place) { return (grid_->sheet().cell(place).style & style) != 0; });
            };
            bold_->setChecked(all(core::sheet::BOLD));
            italic_->setChecked(all(core::sheet::ITALIC));
            strikethrough_->setChecked(all(core::sheet::STRIKETHROUGH));
            showHint();
        }
        host_.pageChanged();
    }

    void SheetPage::showHint()
    {
        const auto place = grid_->place();
        const std::string text = isLineTyped_ ? line_->text() : grid_->text();
        const bool isTyping = isWriting();
        std::string hint = grid_->refusal();
        bool isWrong = !hint.empty();
        if (!isWrong && !isTyping)
        {
            hint = core::sheet::problemOfFormula(text);
            if (hint.empty())
                hint = book_.problemAt(sheetIndex(), place);
            isWrong = !hint.empty();
        }
        if (hint.empty())
            hint = openFunction(isTyping ? text : std::string());
        if (hint.empty() && place.row > 0)
            if (const auto& rule = grid_->sheet().columns[static_cast<std::size_t>(place.column)].rule; !rule.isNone())
                hint = "Takes " + core::sheet::describe(rule) + (rule.allowsEmpty ? "" : ", not empty");
        if (const auto ends = std::ranges::count(text, '\n'); hint.empty() && !isTyping && ends > 0)
            hint = std::to_string(ends + 1) + " lines"; // of which the field shows the first one
        setClass(hint_, isWrong ? "small error-text" : "small dim");
        hint_->setText(qs(hint));
        setTip(hint_, hint);
    }

    void SheetPage::applySettings()
    {
        tools_->layout()->setContentsMargins(px(6), px(2), px(6), px(2));
        lineBar_->layout()->setContentsMargins(px(6), px(3), px(6), px(3));
        findBar_->layout()->setContentsMargins(px(8), px(4), px(8), px(4));
        tabsBar_->layout()->setContentsMargins(px(4), 0, px(4), 0);
        tabsBar_->setFixedHeight(px(30) + 1);
        place_->setMinimumWidth(px(64));
        // As high as a field with one line, and the text where such a field has it.
        findField_->ensurePolished();
        line_->ensurePolished();
        lineRoom_->setFixedHeight(findField_->sizeHint().height());
        line_->setLine(lineRoom_->height(), static_cast<int>(std::lround(letterSize() * 0.583)));
        placeLine();
        charts_->applySettings();
        grid_->applySettings();
    }

    void SheetPage::placeLine()
    {
        constexpr int MOST_LINES = 12; // then it scrolls
        const bool isOpen = line_->hasFocus();
        const QPoint corner = lineRoom_->mapTo(this, QPoint(0, 0));
        const int height = isOpen ? std::max(lineRoom_->height(), std::min(line_->heightFor(MOST_LINES), this->height() - corner.y())) : lineRoom_->height();
        line_->setVerticalScrollBarPolicy(isOpen && line_->blockCount() > MOST_LINES ? Qt::ScrollBarAsNeeded : Qt::ScrollBarAlwaysOff);
        line_->setGeometry(QRect(corner, QSize(lineRoom_->width(), height)));
        line_->raise();
        if (!isOpen)
        {
            line_->verticalScrollBar()->setValue(0);
            line_->horizontalScrollBar()->setValue(0);
        }
    }

    void SheetPage::focusGrid()
    {
        if (book_.count() > 0 && !grid_->isEditing())
            grid_->setFocus();
    }

    void SheetPage::showSheet(int index)
    {
        if (book_.count() == 0)
            return;
        if (!finish())
            return refreshTabs(); // the tab before is the selected one again
        grid_->show(index);
        findStatus_->clear(); // it was about the sheet before
        soughtLast_.clear();
        refresh();
    }

    bool SheetPage::finishLine()
    {
        if (!isLineTyped_)
            return true;
        const std::string text = line_->text();
        isLineTyped_ = false;
        if (grid_->write(text))
        {
            host_.pageChanged(); // also if it is the text that the cell has already
            return true;
        }
        // It stays there to be put right, wherever the user has gone.
        refreshing_ = true;
        line_->setText(text);
        line_->goToEnd();
        refreshing_ = false;
        isLineTyped_ = true;
        placeLine();
        showHint();
        host_.pageChanged();
        return false;
    }

    bool SheetPage::finish() { return book_.count() == 0 || (finishLine() && grid_->finishEdit()); }

    // --- sheets -------------------------------------------------------------------------------------------------------

    void SheetPage::addSheet()
    {
        if (!finish())
            return;
        int index = 0;
        if (grid_->attempt([&] { index = book_.addSheet(); }))
        {
            showSheet(index);
            focusGrid();
        }
    }

    void SheetPage::renameSheet()
    {
        if (book_.count() == 0 || !finish())
            return;
        const int index = sheetIndex();
        std::string name = book_.sheet(index).name;
        while (const auto wanted = dialogs::askText(host_, "Rename the sheet", "Name:", name))
        {
            name = *wanted;
            try
            {
                book_.renameSheet(index, name);
                break;
            }
            catch (const std::exception& problem)
            {
                dialogs::showError(host_, "The sheet cannot have this name.", problem.what());
            }
        }
        refresh();
        focusGrid();
    }

    void SheetPage::copySheet()
    {
        if (book_.count() == 0 || !finish())
            return;
        int index = 0;
        if (grid_->attempt([&] { index = book_.copySheet(sheetIndex()); }))
            showSheet(index);
    }

    void SheetPage::deleteSheet()
    {
        if (book_.count() == 0 || !finish())
            return;
        const int index = sheetIndex();
        if (book_.sheet(index).hasContent() &&
            !dialogs::confirm(host_, "Delete the sheet '" + book_.sheet(index).name + "'?",
                              "Everything in it goes with it. As long as this tab stays open, Ctrl+Z brings it back.", "Delete"))
            return;
        if (grid_->attempt([&] { book_.removeSheet(index); }))
            showSheet(std::min(index, book_.count() - 1));
    }

    void SheetPage::moveSheet(int by)
    {
        const int from = sheetIndex(), to = from + by;
        if (to < 0 || to >= book_.count() || !finish())
            return;
        if (grid_->attempt([&] { book_.moveSheet(from, to); }))
            showSheet(to);
    }

    void SheetPage::tabMoved(int to)
    {
        held_.reset();
        // The one that was dragged is the selected one, unless the text in a cell was refused.
        if (const int from = sheetOf(tabs_->currentIndex()); from >= 0 && from != to && finish() && grid_->attempt([&] { book_.moveSheet(from, to); }))
            return showSheet(to);
        refreshTabs();
    }

    // --- rows and columns ---------------------------------------------------------------------------------------------

    void SheetPage::addRows(int count)
    {
        if (finish() && book_.count() > 0)
            grid_->attempt([&] { book_.insertRows(sheetIndex(), grid_->sheet().rowCount(), count); });
    }

    void SheetPage::addColumns(int count)
    {
        if (finish() && book_.count() > 0)
            grid_->attempt([&] { book_.insertColumns(sheetIndex(), grid_->sheet().columnCount(), count); });
    }

    void SheetPage::insertRows(bool behind)
    {
        if (book_.count() == 0 || !finish())
            return;
        const auto rows = grid_->selectedRows();
        const int at = rows.empty() ? 1 : behind ? *rows.rbegin() + 1 : *rows.begin();
        if (grid_->attempt([&] { book_.insertRows(sheetIndex(), at, std::max(1, static_cast<int>(rows.size()))); }))
            grid_->go({at, grid_->place().column}); // with a filter or an order they are at the end
    }

    void SheetPage::insertColumns(bool behind)
    {
        if (book_.count() == 0 || !finish())
            return;
        const auto columns = grid_->selectedColumns();
        grid_->attempt([&] { book_.insertColumns(sheetIndex(), behind ? *columns.rbegin() + 1 : *columns.begin(), static_cast<int>(columns.size())); });
    }

    void SheetPage::deleteRows()
    {
        if (book_.count() == 0 || !finish())
            return;
        const auto rows = grid_->selectedRows();
        if (rows.empty())
            return host_.showStatus("The heading cannot be deleted. Select rows below it.");
        removeWithCharts([&] { book_.removeRows(sheetIndex(), rows); });
    }

    void SheetPage::deleteColumns()
    {
        if (book_.count() > 0 && finish())
            removeWithCharts([&] { book_.removeColumns(sheetIndex(), grid_->selectedColumns()); });
    }

    void SheetPage::removeWithCharts(const std::function<void()>& change)
    {
        const std::size_t before = grid_->sheet().charts.size();
        if (grid_->attempt(change) && grid_->sheet().charts.size() < before)
            host_.showStatus("A chart had all its cells there and is gone, too. Ctrl+Z brings them back.");
    }

    void SheetPage::filter(std::optional<int> column)
    {
        if (book_.count() == 0 || !finish())
            return;
        const int index = sheetIndex(), which = column.value_or(grid_->place().column);
        const auto& present = book_.sheet(index);
        dialogs::FilterChoice choice{present.columns[static_cast<std::size_t>(which)].filter, std::nullopt};
        if (present.sort && present.sort->column == which)
            choice.isDescending = present.sort->isDescending;
        std::vector<dialogs::FilterValue> values;
        for (const auto& [text, rows] : core::sheet::valuesOf(book_, index, which))
            values.push_back({text, rows});
        const auto chosen = dialogs::chooseFilter(host_, present.nameOf(which), values, choice);
        if (chosen)
            grid_->attempt([&] {
                book_.together([&] {
                    book_.setFilter(index, which, chosen->shown);
                    if (chosen->isDescending)
                        book_.setSort(index, core::sheet::Sort{which, *chosen->isDescending});
                    else if (choice.isDescending)
                        book_.setSort(index, std::nullopt);
                });
            });
        focusGrid();
    }

    void SheetPage::showAllRows()
    {
        if (book_.count() > 0 && finish())
            grid_->attempt([&] {
                book_.together([&] {
                    book_.clearFilters(sheetIndex());
                    book_.setSort(sheetIndex(), std::nullopt);
                });
            });
    }

    void SheetPage::arrange()
    {
        if (book_.count() > 0 && finish())
            grid_->refresh(true);
        refreshCharts();
    }

    void SheetPage::editChart(const std::string& uuid)
    {
        if (book_.count() == 0 || !finish())
            return;
        const int index = sheetIndex();
        const auto& all = book_.sheet(index).charts;
        const auto present = std::ranges::find(all, uuid, &core::sheet::Chart::uuid);
        if (!uuid.empty() && present == all.end())
            return;
        const auto wanted = dialogs::editChart(host_, book_, index, grid_->rows(),
                                               uuid.empty() ? core::sheet::suggestedChart(book_, index, grid_->selectedColumns(), grid_->selectedRows()) : *present);
        if (wanted)
        {
            areChartsShown_ = true;
            grid_->attempt([&] { book_.saveChart(index, *wanted); });
        }
        focusGrid();
    }

    void SheetPage::removeChart(const std::string& uuid)
    {
        if (book_.count() > 0 && finish())
            grid_->attempt([&] { book_.removeChart(sheetIndex(), uuid); });
        focusGrid();
    }

    void SheetPage::showCharts(bool isShown)
    {
        areChartsShown_ = isShown;
        refreshCharts();
    }

    void SheetPage::editRule()
    {
        if (book_.count() == 0 || !finish())
            return;
        const int index = sheetIndex();
        const auto columns = grid_->selectedColumns();
        const int first = *columns.begin();
        const auto& present = book_.sheet(index);
        const std::string others = columns.size() > 1 ? "' and " + std::to_string(columns.size() - 1) + " more to the right of '" + present.nameOf(first) : "";
        const auto rule = dialogs::editRule(host_, present.nameOf(first) + others, present.columns[static_cast<std::size_t>(first)].rule);
        if (rule && grid_->attempt([&] {
                book_.together([&] {
                    for (const int column : columns)
                    {
                        core::sheet::Rule own = *rule;
                        if (own.kind == core::sheet::Rule::Kind::Custom)
                            own.first = core::sheet::movedText(own.first, {1, first}, {1, column});
                        book_.setRule(index, column, own);
                    }
                });
            }))
        {
            int wrong = 0;
            for (int row = 1; row < book_.sheet(index).rowCount(); ++row)
                for (const int column : columns)
                    wrong += book_.problemAt(index, {row, column}).empty() ? 0 : 1;
            if (wrong > 0)
                host_.showStatus(wrong == 1 ? "1 cell does not fit. It is marked." : std::to_string(wrong) + " cells do not fit. They are marked.");
        }
        focusGrid();
    }

    void SheetPage::freeze(int columns)
    {
        if (book_.count() > 0 && finish())
            grid_->attempt([&] { book_.setFrozen(sheetIndex(), columns); });
    }

    // --- finding ------------------------------------------------------------------------------------------------------

    void SheetPage::showFind()
    {
        if (book_.count() == 0 || !finish())
            return;
        soughtLast_.clear();
        findBar_->show();
        grid_->setFinding(true);
        findField_->setFocus();
        findField_->selectAll();
    }

    void SheetPage::closeFind()
    {
        findBar_->hide();
        grid_->setFinding(false);
        focusGrid();
    }

    void SheetPage::find(bool forward)
    {
        const std::string wanted = str(findField_->text());
        findStatus_->clear();
        if (wanted.empty() || book_.count() == 0 || !finish())
            return;
        std::vector<int> rows{0}, hidden; // the heading is always there
        rows.insert(rows.end(), grid_->rows().begin(), grid_->rows().end());
        std::vector<int> lines(static_cast<std::size_t>(grid_->sheet().rowCount()), -1);
        for (std::size_t i = 0; i < rows.size(); ++i)
            lines[static_cast<std::size_t>(rows[i])] = static_cast<int>(i);
        for (std::size_t i = 0; i < lines.size(); ++i)
            if (lines[i] < 0)
                hidden.push_back(static_cast<int>(i));
        const auto places = core::sheet::cellsWith(book_, sheetIndex(), rows, wanted);
        const std::size_t others = core::sheet::cellsWith(book_, sheetIndex(), hidden, wanted).size();
        const bool isNew = std::exchange(soughtLast_, wanted) != wanted;
        if (places.empty())
            return findStatus_->setText(qs(others == 0 ? "Not found" : "Only in rows that the filter hides: " + std::to_string(others)));
        const auto spotOf = [&](const core::sheet::Place& place) { return std::pair(lines[static_cast<std::size_t>(place.row)], place.column); };
        const auto here = spotOf(grid_->place());
        // The present cell is passed over, unless nothing has been looked for yet.
        const auto border = forward == isNew ? std::ranges::lower_bound(places, here, {}, spotOf) : std::ranges::upper_bound(places, here, {}, spotOf);
        const auto chosen = forward ? (border == places.end() ? places.begin() : border) : std::prev(border == places.begin() ? places.end() : border);
        grid_->go(*chosen);
        findStatus_->setText(qs(std::to_string(chosen - places.begin() + 1) + " of " + std::to_string(places.size()) +
                                (others == 0 ? "" : ", " + std::to_string(others) + " more in rows that the filter hides")));
    }

    void SheetPage::fillMenu(QMenu& menu)
    {
        const auto rows = grid_->selectedRows(), columns = grid_->selectedColumns();
        const auto many = [](std::size_t count, const std::string& what) {
            return count == 1 ? "Insert a " + what : "Insert " + std::to_string(count) + " " + what + "s";
        };
        const auto add = [&](const std::string& text, std::function<void()> action) { menu.addAction(qs(text), this, std::move(action)); };
        add("Cut", [this] { grid_->copy(true); });
        add("Copy", [this] { grid_->copy(false); });
        add("Paste", [this] { grid_->paste(); });
        add("Fill down", [this] { grid_->fillDown(); });
        add("Clear", [this] { grid_->clear(); });
        menu.addSeparator();
        const std::string newRows = many(std::max<std::size_t>(1, rows.size()), "row");
        if (!rows.empty())
            add(newRows + " above", [this] { insertRows(false); });
        add(newRows + " below", [this] { insertRows(true); });
        if (!rows.empty())
            add("Delete " + counted(rows.size(), "row"), [this] { deleteRows(); });
        menu.addSeparator();
        add(many(columns.size(), "column") + " to the left", [this] { insertColumns(false); });
        add(many(columns.size(), "column") + " to the right", [this] { insertColumns(true); });
        add("Delete " + counted(columns.size(), "column"), [this] { deleteColumns(); });
        menu.addSeparator();
        add("Filter and order…", [this] { filter(); });
        add("Allowed values…", [this] { editRule(); });
        add("Chart…", [this] { editChart(); });
        if (const int last = *columns.rbegin(); last + 1 < grid_->sheet().columnCount())
            add(last == 0 ? "Fix the column A" : "Fix the columns A to " + core::sheet::columnName(last), [this, last] { freeze(last + 1); });
        if (grid_->sheet().frozen > 0)
            add("Fix no column", [this] { freeze(0); });
    }
}
