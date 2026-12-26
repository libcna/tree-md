#include "ui/PreviewSelection.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

#include <CNAUI/detail/text/Unicode.hpp>

#include "core/MarkdownEdit.hpp"

namespace treemd::ui
{
    namespace
    {
        /// How far the mouse moves in a click that is not meant as dragging.
        constexpr double STILL = 4;
    }

    PreviewSelection::PreviewSelection(Pane& page) : page_(page)
    {
        handlers_.emplace_back(page.addEventHandler(MouseEvent::MOUSE_PRESSED, [this](MouseEvent& event) { pressed(event); }));
        handlers_.emplace_back(page.addEventHandler(MouseEvent::MOUSE_DRAGGED, [this](MouseEvent& event) { dragged(event); }));
        handlers_.emplace_back(page.addEventFilter(MouseEvent::MOUSE_RELEASED, [this](MouseEvent&) {
            held_ = false;
            tick_.stop();
        }));
        // Whoever has selected a part of a link does not want to follow it.
        handlers_.emplace_back(page.addEventFilter(MouseEvent::MOUSE_CLICKED, [this](MouseEvent& event) {
            if (std::exchange(dragging_, false))
                event.consume();
        }));
        tick_.setOnFinished([this] { scroll(); });

        menu_ = std::make_shared<ContextMenu>();
        const auto copyItem = std::make_shared<MenuItem>("Copy");
        copyItem->setAccelerator(KeyCombination::valueOf("Shortcut+C"));
        copyItem->setOnAction([this] { copy(); });
        const auto allItem = std::make_shared<MenuItem>("Select all");
        allItem->setAccelerator(KeyCombination::valueOf("Shortcut+A"));
        allItem->setOnAction([this] { selectAll(); });
        menu_->getItems().addAll(copyItem, allItem);
        page.setOnContextMenuRequested([this, copyItem](scene::input::ContextMenuEvent& event) {
            copyItem->setDisable(text().empty());
            menu_->show(page_, event.getScreenX(), event.getScreenY());
            event.consume();
        });
    }

    void PreviewSelection::forget()
    {
        select({}, {});
        paragraphs_.clear();
        anchor_ = {};
        held_ = false;
        tick_.stop();
    }

    void PreviewSelection::collect()
    {
        if (!paragraphs_.empty())
            return;
        std::string gap;
        collect(page_, gap);
    }

    void PreviewSelection::collect(const Node& node, std::string& gap)
    {
        const auto* grid = dynamic_cast<const GridPane*>(&node);
        const bool list = node.getStyleClass().contains("md-list");
        const std::string between = list || dynamic_cast<const HBox*>(&node) != nullptr || node.getStyleClass().contains("md-list-item") ? "\n" : "\n\n";
        const std::size_t first = paragraphs_.size();
        std::size_t before = first;
        bool begun = false;
        for (const auto& child : node.childNodes())
        {
            if (grid != nullptr)
            {
                // An empty cell keeps its place among the others.
                if (GridPane::getColumnIndex(*child).value_or(0) > 0)
                    gap = (paragraphs_.size() > before ? std::string() : gap) + "\t";
                else if (begun)
                    gap = "\n";
                begun = true;
                before = paragraphs_.size();
            }
            else if (paragraphs_.size() > first)
                gap = between;
            if (const auto flow = std::dynamic_pointer_cast<EmojiFlow>(child))
                paragraphs_.push_back({flow, paragraphs_.empty() ? std::string() : gap});
            else
                collect(*child, gap);
        }
    }

    PreviewSelection::Place PreviewSelection::placeAt(geometry::Point2D scene) const
    {
        Place nearest;
        std::pair<double, double> distance{std::numeric_limits<double>::max(), 0};
        for (std::size_t i = 0; i < paragraphs_.size(); ++i)
        {
            const auto flow = paragraphs_[i].flow.lock();
            if (!flow)
                continue;
            const auto box = flow->localToScene(flow->getLayoutBounds());
            const auto outside = [](double value, double low, double high) { return std::max({low - value, value - high, 0.0}); };
            // Cells of a table lie side by side; everything else has a height of its own.
            const std::pair away{outside(scene.getY(), box.getMinY(), box.getMaxY()), outside(scene.getX(), box.getMinX(), box.getMaxX())};
            if (away >= distance)
                continue;
            distance = away;
            const int at = scene.getY() < box.getMinY() ? 0 : scene.getY() > box.getMaxY() ? flow->length() : flow->hitTest(flow->sceneToLocal(scene)).getInsertionIndex();
            nearest = {i, std::clamp(at, 0, flow->length())};
        }
        return nearest;
    }

    PreviewSelection::Range PreviewSelection::around(Place place) const
    {
        const auto flow = unit_ == Unit::Letter || place.paragraph >= paragraphs_.size() ? nullptr : paragraphs_[place.paragraph].flow.lock();
        if (!flow)
            return {place, place};
        if (unit_ == Unit::Paragraph)
            return {{place.paragraph, 0}, {place.paragraph, flow->length()}};
        const std::string text = flow->text(0, flow->length(), false);
        const int size = static_cast<int>(text.size());
        const auto isWord = [&text](int at) { return detail::isWordCharacter(detail::decodeAt(text, at).value); };
        int start = place.at, end = place.at;
        while (start > 0 && isWord(detail::previousGrapheme(text, start)))
            start = detail::previousGrapheme(text, start);
        while (end < size && isWord(end))
            end = detail::nextGrapheme(text, end);
        if (start == end && end < size) // a sign that belongs to no word
            end = detail::nextGrapheme(text, end);
        return {{place.paragraph, start}, {place.paragraph, end}};
    }

    void PreviewSelection::pressed(MouseEvent& event)
    {
        dragging_ = false;
        if (event.getButton() != MouseButton::PRIMARY)
            return;
        collect();
        pressedAt_ = mouse_ = {event.getSceneX(), event.getSceneY()};
        held_ = !paragraphs_.empty();
        if (!held_)
            return;
        page_.requestFocus(); // the keys mean this text now
        if (event.isShiftDown() && event.getClickCount() == 1 && range_.start != range_.end)
        {
            extendTo(mouse_);
            dragging_ = true; // a link below the mouse is not meant
            return;
        }
        unit_ = event.getClickCount() == 2 ? Unit::Word : event.getClickCount() >= 3 ? Unit::Paragraph : Unit::Letter;
        anchor_ = around(placeAt(mouse_));
        select(anchor_.start, anchor_.end);
    }

    void PreviewSelection::dragged(MouseEvent& event)
    {
        if (!held_ || !event.isPrimaryButtonDown())
            return;
        mouse_ = {event.getSceneX(), event.getSceneY()};
        if (!dragging_ && std::hypot(mouse_.getX() - pressedAt_.getX(), mouse_.getY() - pressedAt_.getY()) < STILL)
            return;
        dragging_ = true;
        extendTo(mouse_);
        if (tick_.getStatus() != animation::Animation::Status::RUNNING)
            scroll();
        event.consume();
    }

    void PreviewSelection::extendTo(geometry::Point2D scene)
    {
        const Range here = around(placeAt(scene));
        select(std::min(anchor_.start, here.start), std::max(anchor_.end, here.end));
    }

    ScrollPane* PreviewSelection::scrollPane() const
    {
        for (auto* parent = page_.getParent(); parent != nullptr; parent = parent->getParent())
            if (auto* pane = dynamic_cast<ScrollPane*>(parent))
                return pane;
        return nullptr;
    }

    void PreviewSelection::scroll()
    {
        auto* pane = scrollPane();
        if (!held_ || pane == nullptr)
            return;
        const auto seen = pane->localToScene(pane->getLayoutBounds());
        const double beyond = mouse_.getY() < seen.getMinY() ? mouse_.getY() - seen.getMinY() : mouse_.getY() > seen.getMaxY() ? mouse_.getY() - seen.getMaxY() : 0;
        const double hidden = page_.getLayoutBounds().getHeight() - pane->getViewportBounds().getHeight();
        if (beyond == 0 || hidden <= 0)
            return;
        // The further away the mouse is, the faster.
        const double step = std::clamp(beyond / 2, -60.0, 60.0);
        pane->setVvalue(std::clamp(pane->getVvalue() + step / hidden, 0.0, 1.0));
        extendTo(mouse_);
        tick_.playFromStart();
    }

    void PreviewSelection::select(Place start, Place end)
    {
        range_ = {start, end};
        for (std::size_t i = 0; i < paragraphs_.size(); ++i)
            if (const auto flow = paragraphs_[i].flow.lock())
            {
                if (i < start.paragraph || i > end.paragraph)
                    flow->select(0, 0);
                else
                    flow->select(i == start.paragraph ? start.at : 0, i == end.paragraph ? end.at : flow->length());
            }
    }

    void PreviewSelection::selectAll()
    {
        collect();
        if (paragraphs_.empty())
            return;
        const auto last = paragraphs_.back().flow.lock();
        unit_ = Unit::Letter;
        anchor_ = {};
        select({}, {paragraphs_.size() - 1, last ? last->length() : 0});
    }

    std::string PreviewSelection::text() const
    {
        std::string result;
        for (std::size_t i = range_.start.paragraph; i <= range_.end.paragraph && i < paragraphs_.size(); ++i)
        {
            if (i > range_.start.paragraph)
                result += paragraphs_[i].gap;
            if (const auto flow = paragraphs_[i].flow.lock())
                result += flow->text(i == range_.start.paragraph ? range_.start.at : 0, i == range_.end.paragraph ? range_.end.at : flow->length());
        }
        return result;
    }

    std::vector<PreviewSelection::Range> PreviewSelection::placesOf(const std::string& wanted)
    {
        collect();
        std::vector<Range> places;
        for (std::size_t i = 0; i < paragraphs_.size(); ++i)
        {
            const auto flow = paragraphs_[i].flow.lock();
            if (!flow)
                continue;
            const std::string text = flow->text(0, flow->length());
            const bool hasPictures = text != flow->text(0, flow->length(), false);
            // A picture of an emoji takes other bytes in the line than in the text.
            const auto placeOf = [&](std::size_t at) {
                int low = 0, high = flow->length();
                while (hasPictures && low < high)
                {
                    const int middle = (low + high) / 2;
                    if (flow->text(0, middle).size() < at)
                        low = middle + 1;
                    else
                        high = middle;
                }
                return Place{i, hasPictures ? low : static_cast<int>(at)};
            };
            for (const std::size_t at : edit::placesOf(text, wanted))
                places.push_back({placeOf(at), placeOf(at + wanted.size())});
        }
        return places;
    }

    std::optional<PreviewSelection::Found> PreviewSelection::find(const std::string& wanted, bool forward)
    {
        const auto places = placesOf(wanted);
        if (places.empty())
            return std::nullopt;
        std::size_t index = forward ? 0 : places.size() - 1;
        if (range_.start != range_.end && forward)
        {
            const auto next = std::ranges::find_if(places, [this](const Range& each) { return each.start >= range_.end; });
            index = next == places.end() ? 0 : static_cast<std::size_t>(next - places.begin());
        }
        else if (range_.start != range_.end)
        {
            const auto before = std::ranges::count_if(places, [this](const Range& each) { return each.start < range_.start; });
            index = before == 0 ? places.size() - 1 : static_cast<std::size_t>(before - 1);
        }
        anchor_ = places[index];
        select(anchor_.start, anchor_.end);
        reveal();
        return Found{static_cast<int>(index) + 1, static_cast<int>(places.size())};
    }

    void PreviewSelection::findSame(const std::string& wanted, Found place)
    {
        const auto places = placesOf(wanted);
        const bool isSame = place.index > 0 && static_cast<int>(places.size()) == place.count;
        anchor_ = isSame ? places[static_cast<std::size_t>(place.index - 1)] : Range{};
        select(anchor_.start, anchor_.end);
    }

    void PreviewSelection::reveal()
    {
        auto* pane = scrollPane();
        const auto flow = range_.start.paragraph < paragraphs_.size() ? paragraphs_[range_.start.paragraph].flow.lock() : nullptr;
        if (pane == nullptr || !flow)
            return;
        pane->layout();
        const auto place = flow->selectionBounds();
        if (!place)
            return;
        const auto box = page_.sceneToLocal(flow->localToScene(*place));
        const double shown = pane->getViewportBounds().getHeight(), hidden = page_.getLayoutBounds().getHeight() - shown;
        const double top = pane->getVvalue() * hidden, margin = std::min(shown / 4, px(40));
        if (hidden > 0 && (box.getMinY() < top + margin || box.getMaxY() > top + shown - margin))
            pane->setVvalue(std::clamp((box.getMinY() - shown / 3) / hidden, 0.0, 1.0));
    }

    bool PreviewSelection::copy() const
    {
        const std::string selected = text();
        if (selected.empty())
            return false;
        scene::input::Clipboard::getSystemClipboard().setContent(scene::input::ClipboardContent().putString(selected));
        return true;
    }
}
