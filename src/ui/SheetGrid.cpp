#include "ui/SheetGrid.hpp"

#include <algorithm>
#include <cmath>

#include <CNAUI/detail/text/TextLayout.hpp>

#include "ui/Dialogs.hpp"

namespace treemd::ui
{
    namespace
    {
        using sheet::Cell;
        using sheet::Place;

        /// What was copied, with its formulas and styles, as long as the clipboard has the text of it.
        struct Copied
        {
            std::string mark; ///< stands on the clipboard with the text, until something else is copied anywhere
            std::vector<std::vector<Cell>> cells;
            std::vector<std::vector<Place>> places;
            bool isCut = false;
        };
        Copied& copied()
        {
            static Copied last;
            return last;
        }

        const scene::input::DataFormat& cellsFormat()
        {
            static const scene::input::DataFormat format("application/x-tree-md-cells");
            return format;
        }

        double widthOf(const std::string& text, const Font& font) { return cnaui::detail::TextLayout::measure(text, font); }

        Font fontOf(int style, bool isHeading)
        {
            const double size = Font().getSize() * px(100) / 100 * (isHeading ? 1.2 : 1);
            return Font::font("System", isHeading || (style & sheet::BOLD) != 0 ? FontWeight::BOLD : FontWeight::NORMAL, (style & sheet::ITALIC) != 0 ? FontPosture::ITALIC : FontPosture::REGULAR, size);
        }

        bool isArrow(const KeyCode& code) { return code == KeyCode::LEFT || code == KeyCode::RIGHT || code == KeyCode::UP || code == KeyCode::DOWN; }
    }

    SheetGrid::SheetGrid(Host& host, sheet::Workbook& book, Callbacks callbacks) : host_(host), book_(book), callbacks_(std::move(callbacks))
    {
        getStyleClass().add("sheet-grid");
        setFocusTraversable(true);
        setMinSize(0, 0);
        canvas_ = std::make_shared<scene::canvas::Canvas>(10, 10);
        across_ = std::make_shared<ScrollBar>();
        down_ = std::make_shared<ScrollBar>();
        down_->setOrientation(geometry::Orientation::VERTICAL);
        editor_ = std::make_shared<TextField>();
        editor_->getStyleClass().add("cell-editor");
        editor_->setVisible(false);
        menu_ = std::make_shared<ContextMenu>();
        choices_ = std::make_shared<ListView<std::string>>();
        choices_->getStyleClass().add("cell-choices");
        choices_->setVisible(false);
        choices_->addEventFilter(KeyEvent::KEY_PRESSED, [this](KeyEvent& event) {
            if (event.getCode() != KeyCode::ENTER && event.getCode() != KeyCode::ESCAPE && event.getCode() != KeyCode::TAB)
                return;
            event.consume();
            event.getCode() == KeyCode::ENTER ? choose() : closeChoices();
        });
        choices_->addEventHandler(MouseEvent::MOUSE_PRESSED, [](MouseEvent& event) { event.consume(); }); // it is above the cells
        choices_->addEventHandler(MouseEvent::MOUSE_CLICKED, [this](MouseEvent& event) {
            event.consume();
            if (event.getButton() == MouseButton::PRIMARY && event.getY() < choices_->getItems().size() * px(25))
                later([this] { choose(); });
        });
        for (const NodePtr& node : std::vector<NodePtr>{canvas_, across_, down_, editor_, choices_})
        {
            node->setManaged(false);
            getChildren().add(node);
        }
        across_->setFocusTraversable(false);
        down_->setFocusTraversable(false);
        across_->valueProperty().addListener([this](const auto&, const double&, const double& value) { scrollTo(value, scrollY_); });
        down_->valueProperty().addListener([this](const auto&, const double&, const double& value) { scrollTo(scrollX_, value); });

        addEventHandler(MouseEvent::MOUSE_PRESSED, [this](MouseEvent& event) { pressed(event); });
        addEventHandler(MouseEvent::MOUSE_DRAGGED, [this](MouseEvent& event) { dragged(event); });
        addEventHandler(MouseEvent::MOUSE_RELEASED, [this](MouseEvent& event) { released(event); });
        addEventHandler(MouseEvent::MOUSE_MOVED, [this](MouseEvent& event) {
            const auto zone = zoneAt(event.getX(), event.getY());
            setCursor(zone.kind == Zone::Kind::Border ? scene::Cursor::H_RESIZE : scene::Cursor::DEFAULT);
        });
        addEventHandler(scene::input::ScrollEvent::SCROLL, [this](scene::input::ScrollEvent& event) {
            if (event.isControlDown())
                return;
            scrollTo(scrollX_ - event.getDeltaX() * 1.5, scrollY_ - event.getDeltaY() * 1.8);
            event.consume();
        });
        addEventHandler(KeyEvent::KEY_PRESSED, [this](KeyEvent& event) {
            if (!isEditing())
                keyPressed(event);
        });
        addEventHandler(KeyEvent::KEY_TYPED, [this](KeyEvent& event) {
            const std::string& typed = event.getCharacter();
            if (isEditing() || typed.empty() || static_cast<unsigned char>(typed.front()) < 0x20 || typed.front() == 0x7F || event.isControlDown() != event.isAltDown() || event.isMetaDown())
                return;
            event.consume();
            if (callbacks_.isFree())
                edit(typed);
        });
        addEventHandler(scene::input::ContextMenuEvent::CONTEXT_MENU_REQUESTED, [this](scene::input::ContextMenuEvent& event) {
            if (event.isKeyboardTrigger())
            {
                const auto box = localToScreen(boundsOf(cursor_.line, cursor_.column));
                showMenu(box.getMinX() + px(10), box.getMaxY());
            }
            else
                showMenu(event.getScreenX(), event.getScreenY());
            event.consume();
        });
        focusedProperty().addListener([this, alive = lifetime()](const auto&, const bool&, const bool&) {
            if (!alive.expired())
                draw();
        });
        editor_->addEventFilter(KeyEvent::KEY_PRESSED, [this](KeyEvent& event) { editorKey(event); });
        editor_->focusedProperty().addListener([this, alive = lifetime()](const auto&, const bool&, const bool& focused) {
            if (!alive.expired() && !focused && isEditing() && !isFinishing_)
                (void)finishEdit(); // if it cannot be stored, the field stays with its text
        });
        editor_->textProperty().addListener([this](const auto&, const std::string&, const std::string&) {
            if (isEditing())
            {
                refusal_.clear();
                placeEditor();
                callbacks_.moved();
            }
        });
        applySettings();
    }

    // --- places -------------------------------------------------------------------------------------------------------

    void SheetGrid::applySettings()
    {
        const bool dark = host_.settings().dark;
        colors_ = dark ? Colors{Color::web("#1b1e23"), Color::web("#dfe3e8"), Color::web("#343a44"), Color::web("#27486b"), Color::web("#f0f5fb"), Color::web("#262a31"), Color::web("#98a1ad"), Color::web("#3a4657"),
                                Color::web("#4a90e2", 0.24), Color::web("#5a9ae0"), Color::web("#6b7686"), Color::web("#ff8a7a")}
                       : Colors{Color::web("#ffffff"), Color::web("#1f2328"), Color::web("#d8dce2"), Color::web("#cfe0f5"), Color::web("#12304f"), Color::web("#f3f5f7"), Color::web("#6b7280"), Color::web("#dbe4f0"),
                                Color::web("#3478c0", 0.16), Color::web("#1c5fb0"), Color::web("#8a94a3"), Color::web("#c62828")};
        lettersHeight_ = px(22);
        headingHeight_ = px(32);
        lineHeight_ = px(25);
        fitted_.clear();
        if (index_ < book_.count())
            refresh();
    }

    double SheetGrid::columnWidth(int column) const { return resized_ && resized_->first == column ? resized_->second : px(sheet().columns[static_cast<std::size_t>(column)].width); }

    void SheetGrid::measure()
    {
        edges_.assign(1, 0);
        for (int column = 0; column < sheet().columnCount(); ++column)
            edges_.push_back(edges_.back() + columnWidth(column));
        numbersWidth_ = std::max(px(34), widthOf(std::to_string(sheet().rowCount()), fontOf(0, false)) + px(14));
    }

    double SheetGrid::left(int column) const { return numbersWidth_ + edges_[static_cast<std::size_t>(column)] - (column < sheet().frozen ? 0 : scrollX_); }
    double SheetGrid::top(int line) const { return line == HEADING ? lettersHeight_ : lettersHeight_ + headingHeight_ + line * lineHeight_ - scrollY_; }

    geometry::Bounds SheetGrid::boundsOf(int line, int column) const { return {left(column), top(line), columnWidth(column), line == HEADING ? headingHeight_ : lineHeight_}; }

    SheetGrid::Spot SheetGrid::spotAt(double x, double y) const
    {
        Spot spot;
        spot.line = y < lettersHeight_ + headingHeight_ ? HEADING : std::clamp(static_cast<int>((y - lettersHeight_ - headingHeight_ + scrollY_) / lineHeight_), 0, std::max(0, lineCount() - 1));
        if (lineCount() == 0)
            spot.line = HEADING;
        const double inside = x - numbersWidth_ + (x < frozenRight() ? 0 : scrollX_);
        const auto edge = std::upper_bound(edges_.begin(), edges_.end(), inside);
        spot.column = std::clamp(static_cast<int>(edge - edges_.begin()) - 1, 0, sheet().columnCount() - 1);
        return spot;
    }

    SheetGrid::Zone SheetGrid::zoneAt(double x, double y) const
    {
        using Kind = Zone::Kind;
        if (x < 0 || y < 0 || x > canvas_->getWidth() || y > canvas_->getHeight())
            return {};
        const Spot spot = spotAt(x, y);
        if (hasChoices() && choicesButton().contains(x, y))
            return {Kind::Choices, cursor_};
        if (spot.line == HEADING && x >= numbersWidth_ && filterButton(spot.column).contains(x, y))
            return {Kind::Filter, spot};
        if (y < lettersHeight_)
        {
            if (x < numbersWidth_)
                return {Kind::Corner, spot};
            const double reach = px(4), right = left(spot.column) + columnWidth(spot.column);
            if (std::abs(x - right) <= reach)
                return {Kind::Border, spot};
            if (spot.column > 0 && x - left(spot.column) <= reach)
                return {Kind::Border, {spot.line, spot.column - 1}};
            return x <= right ? Zone{Kind::Letters, spot} : Zone{};
        }
        if (spot.line != HEADING && y > top(spot.line) + lineHeight_)
            return {}; // below the last row
        if (x < numbersWidth_)
            return {Kind::Numbers, spot};
        return x <= left(spot.column) + columnWidth(spot.column) ? Zone{Kind::Cells, spot} : Zone{};
    }

    SheetGrid::Area SheetGrid::area() const { return {std::min(cursor_.line, anchor_.line), std::min(cursor_.column, anchor_.column), std::max(cursor_.line, anchor_.line), std::max(cursor_.column, anchor_.column)}; }

    std::vector<Place> SheetGrid::selected() const
    {
        std::vector<Place> places;
        const Area all = area();
        for (int line = all.top; line <= all.bottom; ++line)
            for (int column = all.left; column <= all.right; ++column)
                places.push_back({rowOf(line), column});
        return places;
    }

    std::set<int> SheetGrid::selectedRows() const
    {
        std::set<int> rows;
        const Area all = area();
        for (int line = std::max(0, all.top); line <= all.bottom; ++line)
            rows.insert(rowOf(line));
        return rows;
    }

    std::set<int> SheetGrid::selectedColumns() const
    {
        std::set<int> columns;
        const Area all = area();
        for (int column = all.left; column <= all.right; ++column)
            columns.insert(column);
        return columns;
    }

    void SheetGrid::show(int index)
    {
        if (index_ < book_.count())
            positions_[sheet().uuid] = {cursor_, anchor_, scrollX_, scrollY_};
        index_ = std::clamp(index, 0, std::max(0, book_.count() - 1));
        if (book_.count() == 0)
            return;
        const auto before = positions_.find(sheet().uuid);
        const Position position = before != positions_.end() ? before->second : Position{{HEADING, 0}, {HEADING, 0}, 0, 0};
        cursor_ = position.cursor;
        anchor_ = position.anchor;
        scrollX_ = position.left;
        scrollY_ = position.top;
        tabStart_.reset();
        refresh();
    }

    void SheetGrid::refresh(bool anew)
    {
        if (book_.count() == 0)
            return;
        Arrangement now{sheet().uuid, sheet().rowCount(), sheet().sort, {}};
        for (const auto& column : sheet().columns)
            now.filters.push_back(column.filter);
        if (anew || now != arrangement_)
        {
            // The user stays in the same row of the sheet, if it is still shown.
            const bool isSame = now.uuid == arrangement_.uuid && cursor_ == anchor_ && cursor_.line != HEADING && lines_.size() + 1 == static_cast<std::size_t>(now.rows);
            const int row = rowOf(cursor_.line);
            lines_ = sheet::shownRows(book_, index_);
            arrangement_ = std::move(now);
            if (const auto found = std::ranges::find(lines_, row); isSame && found != lines_.end())
                cursor_.line = anchor_.line = static_cast<int>(found - lines_.begin());
        }
        const auto inside = [this](Spot& spot) {
            spot.line = std::clamp(spot.line, HEADING, lineCount() - 1);
            spot.column = std::clamp(spot.column, 0, sheet().columnCount() - 1);
        };
        inside(cursor_);
        inside(anchor_);
        measure();
        scrollTo(scrollX_, scrollY_);
        callbacks_.moved();
    }

    void SheetGrid::go(const Place& place)
    {
        const auto found = std::ranges::find(lines_, place.row);
        moveTo({place.row == 0 || found == lines_.end() ? HEADING : static_cast<int>(found - lines_.begin()), place.column}, false);
    }

    void SheetGrid::moveTo(Spot spot, bool extend)
    {
        spot.line = std::clamp(spot.line, HEADING, lineCount() - 1);
        spot.column = std::clamp(spot.column, 0, sheet().columnCount() - 1);
        cursor_ = spot;
        if (!extend)
            anchor_ = spot;
        refusal_.clear();
        reveal(spot);
        draw();
        callbacks_.moved();
    }

    void SheetGrid::reveal(const Spot& spot)
    {
        double x = scrollX_, y = scrollY_;
        if (spot.column >= sheet().frozen)
        {
            const double from = edges_[static_cast<std::size_t>(spot.column)] - edges_[static_cast<std::size_t>(sheet().frozen)], to = from + columnWidth(spot.column), room = canvas_->getWidth() - frozenRight();
            if (to - x > room)
                x = to - room;
            x = std::min(x, from);
        }
        if (spot.line != HEADING)
        {
            const double from = spot.line * lineHeight_, room = canvas_->getHeight() - lettersHeight_ - headingHeight_;
            if (from + lineHeight_ - y > room)
                y = from + lineHeight_ - room;
            y = std::min(y, from);
        }
        if (x != scrollX_ || y != scrollY_)
            scrollTo(x, y);
    }

    int SheetGrid::pageLines() const { return std::max(1, static_cast<int>((canvas_->getHeight() - lettersHeight_ - headingHeight_) / lineHeight_) - 1); }

    void SheetGrid::scrollTo(double x, double y)
    {
        const double mostX = std::max(0.0, edges_.back() + numbersWidth_ - canvas_->getWidth()), mostY = std::max(0.0, lineCount() * lineHeight_ + lettersHeight_ + headingHeight_ - canvas_->getHeight());
        scrollX_ = std::clamp(x, 0.0, mostX);
        scrollY_ = std::clamp(y, 0.0, mostY);
        updateBars();
        placeEditor();
        draw();
    }

    void SheetGrid::updateBars()
    {
        const auto set = [](ScrollBar& bar, double value, double most, double visible) {
            bar.setMax(most);
            bar.setVisibleAmount(most * std::min(1.0, visible / std::max(1.0, visible + most)));
            bar.setBlockIncrement(visible * 0.9);
            bar.setUnitIncrement(px(50));
            bar.setValue(value);
            bar.setDisable(most <= 0);
        };
        set(*across_, scrollX_, std::max(0.0, edges_.back() + numbersWidth_ - canvas_->getWidth()), canvas_->getWidth() - numbersWidth_);
        set(*down_, scrollY_, std::max(0.0, lineCount() * lineHeight_ + lettersHeight_ + headingHeight_ - canvas_->getHeight()), canvas_->getHeight() - lettersHeight_ - headingHeight_);
    }

    void SheetGrid::layoutChildren()
    {
        const double bar = px(14), width = std::max(1.0, getWidth() - bar), height = std::max(1.0, getHeight() - bar);
        down_->resizeRelocate(width, 0, bar, height);
        across_->resizeRelocate(0, height, width, bar);
        if (canvas_->getWidth() != width || canvas_->getHeight() != height)
        {
            canvas_->setWidth(width);
            canvas_->setHeight(height);
            if (!edges_.empty())
                scrollTo(scrollX_, scrollY_);
        }
    }

    // --- painting -----------------------------------------------------------------------------------------------------

    std::string SheetGrid::fitting(const std::string& text, const Font& font, double width, bool isNumber)
    {
        if (widthOf(text, font) <= width)
            return text;
        const std::string key = std::to_string(static_cast<int>(width)) + (isNumber ? "#" : "") + font.getName() + std::to_string(font.getSize()) + "|" + text;
        if (const auto found = fitted_.find(key); found != fitted_.end())
            return found->second;
        std::string result;
        if (isNumber) // a part of a number would be another number
            result = "###";
        else
        {
            std::vector<std::size_t> ends{0};
            while (ends.back() < text.size() && ends.size() < 400)
                ends.push_back(ends.back() + static_cast<std::size_t>(utf8Length(text, ends.back())));
            std::size_t low = 0, high = ends.size() - 1;
            while (low < high)
                if (const std::size_t middle = (low + high + 1) / 2; widthOf(text.substr(0, ends[middle]) + "…", font) <= width)
                    low = middle;
                else
                    high = middle - 1;
            result = text.substr(0, ends[low]) + "…";
        }
        if (fitted_.size() > 5'000)
            fitted_.clear();
        fitted_.emplace(key, result);
        return result;
    }

    void SheetGrid::drawCell(int line, int column)
    {
        const Place place{rowOf(line), column};
        const Cell& cell = sheet().cell(place);
        auto& context = canvas_->getGraphicsContext2D();
        const auto box = boundsOf(line, column);
        const bool isHeading = line == HEADING, isWrong = !isHeading && !book_.problemAt(index_, place).empty();
        if (!cell.text.empty() && !(isEditing() && cursor_ == Spot{line, column}))
        {
            const auto value = book_.value(index_, place);
            const Font font = fontOf(cell.style, isHeading);
            const double pad = px(6), room = box.getWidth() - 2 * pad - (isHeading ? px(16) : 0);
            const std::string text = fitting(book_.shown(index_, place), font, room, value.isNumber());
            const bool isRight = value.isNumber() && !isHeading, isMiddle = (value.isError() || value.kind == sheet::Value::Kind::Boolean) && !isHeading;
            const double x = isRight ? box.getMaxX() - pad : isMiddle ? box.getCenterX() : box.getMinX() + pad;
            context.setFont(font);
            context.setTextAlign(isRight ? scene::text::TextAlignment::RIGHT : isMiddle ? scene::text::TextAlignment::CENTER : scene::text::TextAlignment::LEFT);
            context.setTextBaseline(geometry::VPos::CENTER);
            context.setFill(isHeading ? colors_.headingText : value.isError() || isWrong ? colors_.wrong : colors_.text);
            context.fillText(text, x, box.getCenterY());
            if ((cell.style & sheet::STRIKETHROUGH) != 0)
            {
                const double width = widthOf(text, font), from = isRight ? x - width : isMiddle ? x - width / 2 : x;
                context.setStroke(isHeading ? colors_.headingText : colors_.text);
                context.setLineWidth(std::max(1.0, px(1)));
                context.strokeLine(from, std::round(box.getCenterY()) + 0.5, from + width, std::round(box.getCenterY()) + 0.5);
            }
        }
        if (isHeading)
            drawFilterButton(column);
        if (isWrong)
        {
            const double side = px(7);
            context.setFill(colors_.wrong);
            context.fillPolygon({box.getMaxX() - side, box.getMaxX(), box.getMaxX()}, {box.getMinY(), box.getMinY(), box.getMinY() + side});
        }
        context.setStroke(isHeading ? colors_.frozen : colors_.line);
        context.setLineWidth(1);
        context.strokeLine(box.getMaxX() - 0.5, box.getMinY(), box.getMaxX() - 0.5, box.getMaxY());
        context.strokeLine(box.getMinX(), box.getMaxY() - 0.5, box.getMaxX(), box.getMaxY() - 0.5);
    }

    geometry::Bounds SheetGrid::filterButton(int column) const
    {
        const auto box = boundsOf(HEADING, column);
        const double side = std::min(px(16), std::max(0.0, box.getWidth() - px(8)));
        return {box.getMaxX() - side - px(4), box.getCenterY() - side / 2, side, side};
    }

    void SheetGrid::drawArrow(const geometry::Bounds& box, bool isUp, const Color& color)
    {
        const double half = box.getWidth() * 0.26, height = half * (isUp ? -0.6 : 0.6), x = box.getCenterX(), y = box.getCenterY();
        auto& context = canvas_->getGraphicsContext2D();
        context.setFill(color);
        context.fillPolygon({x - half, x + half, x}, {y - height, y - height, y + height});
    }

    void SheetGrid::drawFilterButton(int column)
    {
        const auto box = filterButton(column);
        const bool isFiltered = sheet().columns[static_cast<std::size_t>(column)].filter.has_value(), isSorted = sheet().sort && sheet().sort->column == column;
        auto& context = canvas_->getGraphicsContext2D();
        if (isFiltered)
        {
            context.setFill(colors_.cursor);
            context.fillRoundRect(box.getMinX(), box.getMinY(), box.getWidth(), box.getHeight(), 4, 4);
        }
        else if (isSorted)
        {
            context.setStroke(colors_.cursor);
            context.setLineWidth(1);
            context.strokeRoundRect(box.getMinX() + 0.5, box.getMinY() + 0.5, box.getWidth() - 1, box.getHeight() - 1, 4, 4);
        }
        drawArrow(box, isSorted && !sheet().sort->isDescending, isFiltered ? colors_.back : isSorted ? colors_.cursor : colors_.barText);
    }

    void SheetGrid::drawCells(int firstLine, int lastLine, int firstColumn, int lastColumn)
    {
        if (firstLine > lastLine || firstColumn > lastColumn)
            return;
        auto& context = canvas_->getGraphicsContext2D();
        const auto from = boundsOf(firstLine, firstColumn), to = boundsOf(lastLine, lastColumn);
        // What scrolls lies below what does not, so each part covers what was painted before.
        context.setFill(firstLine == HEADING ? colors_.heading : colors_.back);
        context.fillRect(from.getMinX(), from.getMinY(), to.getMaxX() - from.getMinX(), to.getMaxY() - from.getMinY());
        const Area chosen = area();
        const bool isMany = !(cursor_ == anchor_);
        if (const int top = std::max(chosen.top, firstLine), bottom = std::min(chosen.bottom, lastLine), first = std::max(chosen.left, firstColumn), last = std::min(chosen.right, lastColumn);
            isMany && top <= bottom && first <= last)
        {
            const auto a = boundsOf(top, first), b = boundsOf(bottom, last);
            context.setFill(colors_.chosen);
            context.fillRect(a.getMinX(), a.getMinY(), b.getMaxX() - a.getMinX(), b.getMaxY() - a.getMinY());
        }
        for (int line = firstLine; line <= lastLine; ++line)
            for (int column = firstColumn; column <= lastColumn; ++column)
                drawCell(line, column);
        if (cursor_.line >= firstLine && cursor_.line <= lastLine && cursor_.column >= firstColumn && cursor_.column <= lastColumn)
        {
            const auto box = boundsOf(cursor_.line, cursor_.column);
            context.setStroke(isFocusWithin() ? colors_.cursor : colors_.frozen);
            context.setLineWidth(2);
            context.strokeRect(box.getMinX() + 0.5, box.getMinY() + 0.5, box.getWidth() - 2, box.getHeight() - 2);
        }
    }

    void SheetGrid::draw()
    {
        if (book_.count() == 0 || edges_.empty())
            return;
        auto& context = canvas_->getGraphicsContext2D();
        const double width = canvas_->getWidth(), height = canvas_->getHeight();
        context.setFill(colors_.bar);
        context.fillRect(0, 0, width, height);
        const int frozen = sheet().frozen, count = sheet().columnCount();
        const int firstLine = static_cast<int>(scrollY_ / lineHeight_), lastLine = std::min(lineCount() - 1, static_cast<int>((scrollY_ + height - lettersHeight_ - headingHeight_) / lineHeight_));
        int firstColumn = frozen;
        while (firstColumn < count && left(firstColumn) + columnWidth(firstColumn) <= frozenRight())
            ++firstColumn;
        int lastColumn = firstColumn - 1;
        while (lastColumn + 1 < count && left(lastColumn + 1) < width)
            ++lastColumn;
        drawCells(firstLine, lastLine, firstColumn, lastColumn);
        drawCells(firstLine, lastLine, 0, frozen - 1);
        drawCells(HEADING, HEADING, firstColumn, lastColumn);
        drawCells(HEADING, HEADING, 0, frozen - 1);

        // The letters and the numbers.
        const Area chosen = area();
        const Font font = fontOf(0, false);
        const bool isArranged = sheet().sort || lineCount() + 1 < sheet().rowCount();
        const auto label = [&](const std::string& text, double x, double y, double w, double h, bool isChosen, bool isOther = false) {
            context.setFill(isChosen ? colors_.barChosen : colors_.bar);
            context.fillRect(x, y, w, h);
            context.setStroke(colors_.line);
            context.setLineWidth(1);
            context.strokeLine(x + w - 0.5, y, x + w - 0.5, y + h);
            context.strokeLine(x, y + h - 0.5, x + w, y + h - 0.5);
            context.setFont(font);
            context.setTextAlign(scene::text::TextAlignment::CENTER);
            context.setTextBaseline(geometry::VPos::CENTER);
            context.setFill(isOther ? colors_.cursor : isChosen ? colors_.text : colors_.barText);
            context.fillText(text, x + w / 2, y + h / 2);
        };
        for (int line = firstLine; line <= lastLine; ++line)
            label(std::to_string(rowOf(line) + 1), 0, top(line), numbersWidth_, lineHeight_, line >= chosen.top && line <= chosen.bottom, isArranged); // the numbers of the sheet, in another order
        label("1", 0, top(HEADING), numbersWidth_, headingHeight_, chosen.top == HEADING);
        for (int column = firstColumn; column <= lastColumn; ++column)
            label(sheet::columnName(column), left(column), 0, columnWidth(column), lettersHeight_, column >= chosen.left && column <= chosen.right);
        for (int column = 0; column < frozen; ++column)
            label(sheet::columnName(column), left(column), 0, columnWidth(column), lettersHeight_, column >= chosen.left && column <= chosen.right);
        label("", 0, 0, numbersWidth_, lettersHeight_, false);
        if (hasChoices())
        {
            const auto box = choicesButton();
            context.setFill(colors_.bar);
            context.fillRect(box.getMinX(), box.getMinY(), box.getWidth(), box.getHeight());
            context.setStroke(colors_.cursor);
            context.setLineWidth(1);
            context.strokeRect(box.getMinX() + 0.5, box.getMinY() + 0.5, box.getWidth() - 1, box.getHeight() - 1);
            drawArrow(box, false, colors_.text);
        }
        if (frozen > 0)
        {
            const double bottom = std::min(height, lineCount() > 0 ? top(lineCount() - 1) + lineHeight_ : lettersHeight_ + headingHeight_);
            context.setStroke(colors_.frozen);
            context.setLineWidth(2);
            context.strokeLine(frozenRight(), 0, frozenRight(), bottom);
        }
        if (resized_)
        {
            const double x = left(resized_->first) + resized_->second;
            context.setStroke(colors_.cursor);
            context.setLineWidth(1);
            context.strokeLine(x, 0, x, height);
        }
    }

    // --- the mouse ----------------------------------------------------------------------------------------------------

    void SheetGrid::pressed(MouseEvent& event)
    {
        using Kind = Zone::Kind;
        if (event.getTarget() != nullptr && isEditing() && editor_->getBoundsInParent().contains(event.getX(), event.getY()))
            return;
        if (!finishEdit() || !callbacks_.isFree())
            return event.consume();
        choices_->setVisible(false);
        requestFocus();
        const Zone zone = zoneAt(event.getX(), event.getY());
        const bool isPrimary = event.getButton() == MouseButton::PRIMARY;
        event.consume();
        held_ = isPrimary ? zone : Zone{};
        tabStart_.reset();
        const int lastLine = lineCount() - 1, lastColumn = sheet().columnCount() - 1;
        const auto choose = [this](Spot anchor, Spot cursor) {
            anchor_ = anchor;
            cursor_ = cursor;
            draw();
            callbacks_.moved();
        };
        // The menu is for what is selected, if the mouse is over it.
        if (event.getButton() == MouseButton::SECONDARY)
        {
            const Area all = area();
            const bool isRow = all.left == 0 && all.right == lastColumn, isColumn = all.top == HEADING && all.bottom == lastLine;
            if ((zone.kind == Kind::Cells && all.has(zone.spot)) || (zone.kind == Kind::Numbers && isRow && zone.spot.line >= all.top && zone.spot.line <= all.bottom) ||
                (zone.kind == Kind::Letters && isColumn && zone.spot.column >= all.left && zone.spot.column <= all.right))
                return;
        }
        switch (zone.kind)
        {
        case Kind::Nothing: return;
        case Kind::Filter:
        case Kind::Choices: return; // when the button of the mouse is released
        case Kind::Corner: return choose({lastLine, lastColumn}, {HEADING, 0});
        case Kind::Border:
            if (!isPrimary)
                return;
            if (event.getClickCount() == 2)
            {
                held_ = {};
                return fitColumn(zone.spot.column);
            }
            heldX_ = event.getX();
            resized_ = {zone.spot.column, columnWidth(zone.spot.column)};
            return draw();
        case Kind::Letters: return choose({lastLine, event.isShiftDown() ? anchor_.column : zone.spot.column}, {HEADING, zone.spot.column});
        case Kind::Numbers: return choose({event.isShiftDown() ? anchor_.line : zone.spot.line, lastColumn}, {zone.spot.line, 0});
        case Kind::Cells:
            if (isPrimary && event.getClickCount() == 2)
            {
                held_ = {};
                return edit();
            }
            return moveTo(zone.spot, event.isShiftDown());
        }
    }

    void SheetGrid::dragged(MouseEvent& event)
    {
        using Kind = Zone::Kind;
        if (resized_)
        {
            const double before = px(sheet().columns[static_cast<std::size_t>(resized_->first)].width);
            resized_->second = std::clamp(before + event.getX() - heldX_, px(sheet::LEAST_WIDTH), px(sheet::MOST_WIDTH));
            measure();
            draw();
            return event.consume();
        }
        if (held_.kind != Kind::Cells && held_.kind != Kind::Letters && held_.kind != Kind::Numbers)
            return;
        event.consume();
        Spot spot = spotAt(event.getX(), event.getY());
        // Beyond the edge the cells come one after the other.
        const Area all = area();
        if (event.getY() > canvas_->getHeight() && held_.kind != Kind::Letters)
            spot.line = std::min(lineCount() - 1, std::max(all.bottom, spot.line) + 1);
        if (event.getX() > canvas_->getWidth() && held_.kind != Kind::Numbers)
            spot.column = std::min(sheet().columnCount() - 1, std::max(all.right, spot.column) + 1);
        if (event.getX() < frozenRight() && held_.kind != Kind::Numbers && held_.spot.column >= sheet().frozen && scrollX_ > 0)
            spot.column = std::max(sheet().frozen, all.left - 1);
        if (event.getY() < lettersHeight_ + headingHeight_ && held_.kind != Kind::Letters && held_.spot.line != HEADING && scrollY_ > 0)
            spot.line = std::max(0, all.top - 1);
        if (held_.kind == Kind::Letters)
            spot.line = cursor_.line;
        if (held_.kind == Kind::Numbers)
            spot.column = cursor_.column;
        if (spot == cursor_)
            return;
        const auto keep = cursor_;
        cursor_ = spot;
        reveal({held_.kind == Kind::Letters ? HEADING : spot.line, held_.kind == Kind::Numbers ? keep.column : spot.column});
        draw();
        callbacks_.moved();
    }

    void SheetGrid::released(MouseEvent& event)
    {
        const Zone held = std::exchange(held_, Zone{});
        if (held.kind == Zone::Kind::Filter || held.kind == Zone::Kind::Choices)
        {
            event.consume();
            if (const Zone zone = zoneAt(event.getX(), event.getY()); zone.kind != held.kind || zone.spot != held.spot)
                return;
            return later([this, held] { held.kind == Zone::Kind::Filter ? callbacks_.filter(held.spot.column) : openChoices(); });
        }
        if (!resized_)
            return;
        event.consume();
        const auto [column, width] = *resized_;
        resized_.reset();
        // With several whole columns selected all of them get the width.
        const Area all = area();
        std::map<int, int> widths{{column, static_cast<int>(std::lround(width / px(100) * 100))}};
        if (all.top == HEADING && all.bottom == lineCount() - 1 && column >= all.left && column <= all.right)
            for (int each = all.left; each <= all.right; ++each)
                widths[each] = widths[column];
        if (width == px(sheet().columns[static_cast<std::size_t>(column)].width))
            return refresh();
        attempt([&] { book_.setWidths(index_, widths); });
    }

    void SheetGrid::fitColumn(int column)
    {
        constexpr int MOST = 3'000; // more rows are not looked at
        double width = px(sheet::LEAST_WIDTH);
        for (int line = HEADING; line < std::min(lineCount(), MOST); ++line)
        {
            const Place place{rowOf(line), column};
            if (const Cell& cell = sheet().cell(place); !cell.text.empty())
                width = std::max(width, widthOf(book_.shown(index_, place), fontOf(cell.style, line == HEADING)) + px(14));
        }
        attempt([&] { book_.setWidths(index_, {{column, static_cast<int>(std::ceil(width / px(100) * 100))}}); });
    }

    void SheetGrid::showMenu(double screenX, double screenY)
    {
        if (!finishEdit() || !callbacks_.isFree())
            return; // it would be for another cell than the one that was clicked
        menu_->getItems().clear();
        callbacks_.fillMenu(*menu_);
        menu_->show(*this, screenX, screenY);
    }

    // --- the keys -----------------------------------------------------------------------------------------------------

    void SheetGrid::keyPressed(KeyEvent& event)
    {
        if (!event.getCode().isModifierKey() && !callbacks_.isFree())
            return event.consume();
        const KeyCode code = event.getCode();
        const bool shift = event.isShiftDown(), ctrl = event.isShortcutDown();
        if (event.isAltDown() && !ctrl && !shift && code == KeyCode::DOWN)
        {
            // In the heading for the filter, below it for the values of a list.
            event.consume();
            return cursor_.line == HEADING ? later([this] { callbacks_.filter(cursor_.column); }) : openChoices();
        }
        if (event.isAltDown())
            return;
        Spot to = cursor_;
        // With Ctrl to the end of what is written, as in other spreadsheets.
        const auto jump = [&](int byLine, int byColumn) {
            const auto isFull = [&](const Spot& spot) { return !sheet().cell({rowOf(spot.line), spot.column}).text.empty(); };
            const auto isInside = [&](const Spot& spot) { return spot.line >= HEADING && spot.line < lineCount() && spot.column >= 0 && spot.column < sheet().columnCount(); };
            Spot next{to.line + byLine, to.column + byColumn};
            if (!isInside(next))
                return;
            const bool isAlong = isFull(to) && isFull(next);
            for (; isInside(next); next = {next.line + byLine, next.column + byColumn})
            {
                if (isAlong && !isFull(next))
                    return;
                to = next;
                if (!isAlong && isFull(next))
                    return;
            }
        };
        if (isArrow(code))
        {
            const int byLine = code == KeyCode::UP ? -1 : code == KeyCode::DOWN ? 1 : 0, byColumn = code == KeyCode::LEFT ? -1 : code == KeyCode::RIGHT ? 1 : 0;
            if (ctrl)
                jump(byLine, byColumn);
            else
                to = {to.line + byLine, to.column + byColumn};
            tabStart_.reset();
            moveTo(to, shift);
        }
        else if (code == KeyCode::PAGE_UP || code == KeyCode::PAGE_DOWN)
        {
            if (ctrl)
                return; // the page goes to another sheet
            moveTo({to.line + (code == KeyCode::PAGE_UP ? -1 : 1) * pageLines(), to.column}, shift);
        }
        else if (code == KeyCode::HOME)
            moveTo({ctrl ? HEADING : to.line, 0}, shift);
        else if (code == KeyCode::END)
        {
            Spot last{ctrl ? HEADING : to.line, 0};
            for (int line = ctrl ? HEADING : to.line; line < (ctrl ? lineCount() : to.line + 1); ++line)
                for (int column = 0; column < sheet().columnCount(); ++column)
                    if (!sheet().cell({rowOf(line), column}).text.empty())
                        last = {line, std::max(last.column, column)};
            moveTo(last, shift);
        }
        else if (code == KeyCode::ENTER && !ctrl)
        {
            moveTo({to.line + (shift ? -1 : 1), tabStart_.value_or(to.column)}, false);
            tabStart_.reset();
        }
        else if (code == KeyCode::TAB && !ctrl)
        {
            if (!tabStart_)
                tabStart_ = to.column;
            moveTo({to.line, to.column + (shift ? -1 : 1)}, false);
        }
        else if (code == KeyCode::F2 && !shift && !ctrl)
            edit();
        else if ((code == KeyCode::DELETE || code == KeyCode::BACK_SPACE) && !shift && !ctrl)
            clear();
        else if (ctrl && !shift && code == KeyCode::A)
        {
            anchor_ = {lineCount() - 1, sheet().columnCount() - 1};
            cursor_ = {HEADING, 0};
            draw();
            callbacks_.moved();
        }
        else if (ctrl && !shift && (code == KeyCode::C || code == KeyCode::X))
            copy(code == KeyCode::X);
        else if (ctrl && !shift && code == KeyCode::V)
            paste();
        else if (ctrl && !shift && code == KeyCode::B)
            toggleStyle(sheet::BOLD);
        else if (ctrl && !shift && code == KeyCode::I)
            toggleStyle(sheet::ITALIC);
        else if (ctrl && shift && code == KeyCode::S)
            toggleStyle(sheet::STRIKETHROUGH);
        else if (ctrl && !shift && code == KeyCode::D)
            fillDown();
        else if (ctrl && (code == KeyCode::Z || (code == KeyCode::Y && !shift)))
            undo(code == KeyCode::Y || shift);
        else
            return;
        event.consume();
    }

    std::optional<geometry::Bounds> SheetGrid::textInputArea() const { return book_.count() > 0 && !edges_.empty() ? std::optional(boundsOf(cursor_.line, cursor_.column)) : std::nullopt; }

    // --- a list of values ---------------------------------------------------------------------------------------------

    bool SheetGrid::hasChoices() const { return cursor_.line >= 0 && cursor_ == anchor_ && !isEditing() && sheet().columns[static_cast<std::size_t>(cursor_.column)].rule.kind == sheet::Rule::Kind::List; }

    geometry::Bounds SheetGrid::choicesButton() const
    {
        const auto box = boundsOf(cursor_.line, cursor_.column);
        // What is scrolled below the heading or below the fixed columns has none.
        if (box.getMinY() < lettersHeight_ + headingHeight_ || (cursor_.column >= sheet().frozen && box.getMaxX() < frozenRight()))
            return {-100, -100, 0, 0};
        const double width = px(18);
        return {std::min(box.getMaxX(), canvas_->getWidth() - width), box.getMinY(), width, box.getHeight()};
    }

    void SheetGrid::openChoices()
    {
        if (!hasChoices())
            return host_.showStatus("The column has no list of values. 'Allowed values' in the menu Sheets makes one.");
        reveal(cursor_);
        const auto& rule = sheet().columns[static_cast<std::size_t>(cursor_.column)].rule;
        auto values = rule.choices();
        if (rule.allowsEmpty)
            values.emplace_back();
        choices_->setFixedCellSize(px(25));
        choices_->getItems().setAll(values);
        const auto box = boundsOf(cursor_.line, cursor_.column);
        const double width = std::max(box.getWidth(), px(140)), wanted = std::min<double>(static_cast<double>(values.size()), 8) * px(25) + 4;
        const double below = canvas_->getHeight() - box.getMaxY(), above = box.getMinY();
        const bool isBelow = below >= wanted || below >= above;
        const double height = std::min(wanted, std::max(px(27), isBelow ? below : above));
        choices_->resizeRelocate(std::max(0.0, std::min(box.getMinX(), canvas_->getWidth() - width)), isBelow ? box.getMaxY() : box.getMinY() - height, width, height);
        choices_->setVisible(true);
        const std::string& text = sheet().cell(place()).text;
        const auto present = std::ranges::find(values, text);
        choices_->getSelectionModel()->select(!text.empty() && present != values.end() ? static_cast<int>(present - values.begin()) : 0);
        choices_->requestFocus();
    }

    void SheetGrid::closeChoices()
    {
        if (!choices_->isVisible())
            return;
        choices_->setVisible(false);
        requestFocus();
    }

    void SheetGrid::choose()
    {
        const int index = choices_->getSelectionModel()->getSelectedIndex();
        if (!choices_->isVisible() || index < 0 || index >= choices_->getItems().size())
            return;
        const std::string value = choices_->getItems().get(index);
        closeChoices();
        (void)write(value);
    }

    // --- writing ------------------------------------------------------------------------------------------------------

    void SheetGrid::placeEditor()
    {
        if (!isEditing())
            return;
        const auto box = boundsOf(cursor_.line, cursor_.column);
        const double wanted = widthOf(editor_->getText(), editor_->getFont()) + px(24);
        const double most = std::max(box.getWidth(), canvas_->getWidth() - box.getMinX());
        editor_->resizeRelocate(box.getMinX() - 1, box.getMinY() - 1, std::clamp(wanted, box.getWidth() + 1, most), box.getHeight() + 1);
    }

    void SheetGrid::edit(const std::optional<std::string>& typed)
    {
        if (book_.count() == 0)
            return;
        reveal(cursor_);
        isOverwriting_ = typed.has_value();
        refusal_.clear();
        choices_->setVisible(false);
        const Cell& cell = sheet().cell(place());
        editor_->setFont(fontOf(cell.style, cursor_.line == HEADING));
        editor_->setText(typed.value_or(cell.text));
        editor_->setVisible(true);
        placeEditor();
        editor_->requestFocus();
        editor_->end();
        draw();
        callbacks_.moved();
    }

    void SheetGrid::editorKey(KeyEvent& event)
    {
        const KeyCode code = event.getCode();
        if (event.isAltDown())
            return;
        const auto leave = [&](int byLine, int byColumn, std::optional<int> column = std::nullopt) {
            event.consume();
            if (!finishEdit())
                return;
            requestFocus();
            moveTo({cursor_.line + byLine, column.value_or(cursor_.column) + byColumn}, false);
        };
        const bool ctrl = event.isShortcutDown(), shift = event.isShiftDown();
        if (code == KeyCode::ENTER && !ctrl)
        {
            const auto start = std::exchange(tabStart_, std::nullopt);
            leave(shift ? -1 : 1, 0, start);
        }
        else if (code == KeyCode::TAB && !ctrl)
        {
            if (!tabStart_)
                tabStart_ = cursor_.column;
            leave(0, shift ? -1 : 1);
        }
        else if (code == KeyCode::ESCAPE)
        {
            event.consume();
            cancelEdit();
            requestFocus();
        }
        else if (code == KeyCode::F2)
        {
            event.consume();
            isOverwriting_ = false;
        }
        else if (isArrow(code) && isOverwriting_ && !ctrl && !shift)
            leave(code == KeyCode::UP ? -1 : code == KeyCode::DOWN ? 1 : 0, code == KeyCode::LEFT ? -1 : code == KeyCode::RIGHT ? 1 : 0);
    }

    std::string SheetGrid::text() const { return isEditing() ? editor_->getText() : book_.count() > 0 ? sheet().cell(place()).text : std::string(); }

    bool SheetGrid::finishEdit()
    {
        if (!isEditing())
            return true;
        if (isFinishing_)
            return false;
        isFinishing_ = true;
        const bool isStored = write(editor_->getText());
        if (isStored)
            editor_->setVisible(false);
        isFinishing_ = false;
        draw();
        callbacks_.moved();
        return isStored;
    }

    void SheetGrid::cancelEdit()
    {
        isFinishing_ = true;
        editor_->setVisible(false);
        isFinishing_ = false;
        refusal_.clear();
        draw();
        callbacks_.moved();
    }

    bool SheetGrid::write(const std::string& text)
    {
        if (text == sheet().cell(place()).text)
            return true;
        return attempt([&] { book_.change(index_, {{place(), text, std::nullopt}}); });
    }

    bool SheetGrid::attempt(const std::function<void()>& change)
    {
        refusal_.clear();
        try
        {
            change();
        }
        catch (const std::exception& problem)
        {
            refusal_ = problem.what();
            host_.showStatus(problem.what());
            refresh();
            return false;
        }
        callbacks_.changed();
        return true;
    }

    void SheetGrid::undo(bool forward)
    {
        int where = -1;
        if (!attempt([&] { where = forward ? book_.redo() : book_.undo(); }))
            return;
        if (where < 0)
            host_.showStatus(forward ? "There is nothing to be done again." : "There is nothing to be undone.");
        else if (where == index_)
            refresh(true);
        else if (where != index_)
        {
            show(where);
            callbacks_.changed();
        }
    }

    void SheetGrid::toggleStyle(int style)
    {
        if (!finishEdit())
            return;
        // If one of the cells does not have it, all get it.
        const auto places = selected();
        const bool isOn = std::ranges::all_of(places, [&](const Place& place) { return (sheet().cell(place).style & style) != 0; });
        std::vector<sheet::Change> changes;
        for (const Place& place : places)
            changes.push_back({place, std::nullopt, isOn ? sheet().cell(place).style & ~style : sheet().cell(place).style | style});
        attempt([&] { book_.change(index_, changes); });
    }

    bool SheetGrid::clear()
    {
        std::vector<sheet::Change> changes;
        for (const Place& place : selected())
            if (!sheet().cell(place).text.empty())
                changes.push_back({place, std::string(), std::nullopt});
        return attempt([&] { book_.change(index_, changes); });
    }

    void SheetGrid::fillDown()
    {
        const Area all = area();
        if (all.top == all.bottom)
            return host_.showStatus("Select the cell to be repeated and those below it first.");
        std::vector<sheet::Change> changes;
        for (int column = all.left; column <= all.right; ++column)
        {
            const Place from{rowOf(all.top), column};
            for (int line = all.top + 1; line <= all.bottom; ++line)
                changes.push_back({{rowOf(line), column}, book_.textFor(index_, from, {rowOf(line), column}), sheet().cell(from).style});
        }
        attempt([&] { book_.change(index_, changes); });
    }

    void SheetGrid::copy(bool cut)
    {
        const Area all = area();
        Copied next;
        next.mark = newUuid();
        std::string text;
        for (int line = all.top; line <= all.bottom; ++line)
        {
            auto& cells = next.cells.emplace_back();
            auto& places = next.places.emplace_back();
            for (int column = all.left; column <= all.right; ++column)
            {
                const Place place{rowOf(line), column};
                cells.push_back(sheet().cell(place));
                places.push_back(place);
                text += (column > all.left ? "\t" : "") + book_.shown(index_, place);
            }
            if (line < all.bottom)
                text += "\n";
        }
        next.isCut = cut;
        scene::input::Clipboard::getSystemClipboard().setContent(scene::input::ClipboardContent().putString(text).put(cellsFormat(), next.mark));
        const std::size_t count = next.cells.size() * next.cells.front().size();
        copied() = std::move(next);
        if (cut && !clear())
            return; // the status line tells why
        host_.showStatus(std::string(cut ? "Cut: " : "Copied: ") + std::to_string(count) + (count == 1 ? " cell." : " cells."));
    }

    void SheetGrid::paste()
    {
        const auto& clipboard = scene::input::Clipboard::getSystemClipboard();
        const std::string text = clipboard.getString();
        const Copied& own = copied();
        const std::any mark = clipboard.getContent(cellsFormat());
        const auto* const present = std::any_cast<std::string>(&mark);
        const bool isOwn = present != nullptr && *present == own.mark && !own.cells.empty();
        if (text.empty() && !isOwn)
            return host_.showStatus("The clipboard has no text.");
        const auto rows = isOwn ? std::vector<std::vector<std::string>>() : sheet::cellsOf(text);
        const std::size_t height = isOwn ? own.cells.size() : rows.size();
        std::size_t width = 0;
        if (isOwn)
            width = own.cells.front().size();
        else
            for (const auto& row : rows)
                width = std::max(width, row.size());
        if (height == 0 || width == 0)
            return;
        Area to = area();
        if (height > 1 || width > 1) // one cell goes into all that are selected
        {
            to.bottom = to.top + static_cast<int>(height) - 1;
            to.right = to.left + static_cast<int>(width) - 1;
        }
        const int moreRows = std::max(0, to.bottom - (lineCount() - 1)), moreColumns = std::max(0, to.right - (sheet().columnCount() - 1));
        if (moreRows > 0 || moreColumns > 0)
        {
            const auto words = [](int count, const char* what) { return std::to_string(count) + " more " + what + (count == 1 ? "" : "s"); };
            if (!dialogs::confirm(host_, "Make the sheet larger?", "What you paste needs " + (moreRows > 0 ? words(moreRows, "row") : "") + (moreRows > 0 && moreColumns > 0 ? " and " : "") + (moreColumns > 0 ? words(moreColumns, "column") : "") + ".",
                                  "Add and paste"))
                return;
        }
        attempt([&] {
            book_.together([&] {
                std::vector<int> lines = lines_;
                for (int i = 0; i < moreRows; ++i)
                    lines.push_back(sheet().rowCount() + i);
                if (moreRows > 0)
                    book_.insertRows(index_, sheet().rowCount(), moreRows);
                if (moreColumns > 0)
                    book_.insertColumns(index_, sheet().columnCount(), moreColumns);
                std::vector<sheet::Change> changes;
                for (int line = to.top; line <= to.bottom; ++line)
                    for (int column = to.left; column <= to.right; ++column)
                    {
                        const Place place{line == HEADING ? 0 : lines[static_cast<std::size_t>(line)], column};
                        const auto y = static_cast<std::size_t>(line - to.top) % height, x = static_cast<std::size_t>(column - to.left) % width;
                        if (isOwn)
                            changes.push_back({place, own.isCut ? own.cells[y][x].text : sheet::movedText(own.cells[y][x].text, own.places[y][x], place), own.cells[y][x].style});
                        else
                            changes.push_back({place, x < rows[y].size() ? rows[y][x] : std::string(), std::nullopt});
                    }
                book_.change(index_, changes);
            });
            anchor_ = {to.top, to.left};
            cursor_ = {to.bottom, to.right};
        });
    }

    std::string SheetGrid::selectionText() const
    {
        if (book_.count() == 0)
            return {};
        const std::string size = std::to_string(sheet().rowCount()) + " rows, " + std::to_string(sheet().columnCount()) + " columns";
        const Area all = area();
        const auto count = static_cast<long>(all.bottom - all.top + 1) * (all.right - all.left + 1);
        if (count == 1)
            return size;
        double sum = 0;
        int numbers = 0;
        sheet::Value::Shape shape = sheet::Value::Shape::Plain;
        for (int line = std::max(0, all.top); line <= all.bottom; ++line)
            for (int column = all.left; column <= all.right; ++column)
                if (const Place place{rowOf(line), column}; !sheet().cell(place).text.empty())
                    if (const auto value = book_.value(index_, place); value.isNumber())
                    {
                        sum += value.number;
                        shape = value.shape;
                        ++numbers;
                    }
        const bool isPlain = shape == sheet::Value::Shape::Plain || shape == sheet::Value::Shape::Percent; // nobody adds days
        return std::to_string(count) + " cells" + (numbers > 1 && isPlain ? ", sum " + sheet::numberText(sum) + ", average " + sheet::numberText(sum / numbers) : std::string());
    }
}
