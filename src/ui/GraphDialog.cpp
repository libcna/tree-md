#include <CNAUI/scene/canvas/Canvas.hpp>
#include <CNAUI/scene/control/ComboBox.hpp>

#include "core/Graph.hpp"
#include "ui/Dialogs.hpp"
#include "ui/MarkdownView.hpp"

namespace treemd::ui::dialogs
{
    namespace
    {
        /// Draws the graph. The wheel makes it larger, dragging moves it, a click on a note chooses it.
        class GraphView : public Pane
        {
        public:
            GraphView(Host& host, std::function<void(Id)> choose) : host_(host), choose_(std::move(choose)), look_(MarkdownView::lookOf(host.settings()))
            {
                getStyleClass().add("graph");
                setPrefSize(px(860), px(520));
                canvas_ = std::make_shared<scene::canvas::Canvas>(px(860), px(520));
                canvas_->setManaged(false);
                getChildren().add(canvas_);
                const auto resized = [this](const auto&, const double&, const double&) {
                    canvas_->setWidth(std::max(1.0, getWidth()));
                    canvas_->setHeight(std::max(1.0, getHeight()));
                    show();
                };
                widthProperty().addListener(resized);
                heightProperty().addListener(resized);
                addEventHandler(MouseEvent::MOUSE_MOVED, [this](MouseEvent& event) {
                    if (const int found = at(event.getX(), event.getY()); found != pointed_)
                    {
                        pointed_ = found;
                        setCursor(found >= 0 && !graph_.nodes[static_cast<std::size_t>(found)].isRoot ? scene::Cursor::HAND : scene::Cursor::DEFAULT);
                        draw();
                    }
                });
                addEventHandler(MouseEvent::MOUSE_PRESSED, [this](MouseEvent& event) {
                    dragX_ = event.getX();
                    dragY_ = event.getY();
                    moved_ = false;
                });
                addEventHandler(MouseEvent::MOUSE_DRAGGED, [this](MouseEvent& event) {
                    if (!moved_ && std::hypot(event.getX() - dragX_, event.getY() - dragY_) < px(4))
                        return;
                    moved_ = fixed_ = true;
                    left_ += event.getX() - dragX_;
                    top_ += event.getY() - dragY_;
                    dragX_ = event.getX();
                    dragY_ = event.getY();
                    draw();
                });
                addEventHandler(MouseEvent::MOUSE_RELEASED, [this](MouseEvent& event) {
                    if (const int found = at(event.getX(), event.getY()); !moved_ && found >= 0 && !graph_.nodes[static_cast<std::size_t>(found)].isRoot && event.getButton() == MouseButton::PRIMARY)
                        choose_(graph_.nodes[static_cast<std::size_t>(found)].id);
                });
                addEventHandler(scene::input::ScrollEvent::SCROLL, [this](scene::input::ScrollEvent& event) {
                    if (event.getDeltaY() == 0)
                        return;
                    const double before = scale_;
                    scale_ = std::clamp(scale_ * (event.getDeltaY() > 0 ? 1.2 : 1 / 1.2), 0.05, 5.0);
                    // What is under the mouse stays there.
                    left_ = event.getX() - (event.getX() - left_) * scale_ / before;
                    top_ = event.getY() - (event.getY() - top_) * scale_ / before;
                    fixed_ = true;
                    draw();
                    event.consume();
                });
                timer_.setOnFinished([this] { move(); });
            }
            ~GraphView() override { timer_.stop(); }

            void set(NoteGraph graph, Id middle)
            {
                graph_ = std::move(graph);
                middle_ = middle;
                pointed_ = -1;
                fixed_ = false;
                move();
            }
            /// Shows all of it, whatever the user has moved.
            void fit()
            {
                fixed_ = false;
                show();
            }

        private:
            void move()
            {
                // As many steps as fit into a part of a frame.
                const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(10);
                bool more = true;
                do
                    more = graph_.step();
                while (more && std::chrono::steady_clock::now() < end);
                show();
                if (more)
                    timer_.playFromStart();
            }

            void show()
            {
                if (!fixed_ && !graph_.nodes.empty())
                {
                    double x1 = 1e9, y1 = 1e9, x2 = -1e9, y2 = -1e9;
                    for (const auto& node : graph_.nodes)
                    {
                        x1 = std::min(x1, node.x);
                        x2 = std::max(x2, node.x);
                        y1 = std::min(y1, node.y);
                        y2 = std::max(y2, node.y);
                    }
                    const double margin = px(50);
                    scale_ = std::clamp(std::min((canvas_->getWidth() - 2 * margin) / std::max(1.0, x2 - x1), (canvas_->getHeight() - 2 * margin) / std::max(1.0, y2 - y1)), 0.05, px(1.4));
                    left_ = canvas_->getWidth() / 2 - (x1 + x2) / 2 * scale_;
                    top_ = canvas_->getHeight() / 2 - (y1 + y2) / 2 * scale_;
                }
                draw();
            }

            [[nodiscard]] double radius(const NoteGraph::Node& node) const { return node.isRoot ? px(7) : px(3.5 + std::min(6.0, std::sqrt(static_cast<double>(node.links)) * 1.6)); }
            [[nodiscard]] double shownX(const NoteGraph::Node& node) const { return left_ + node.x * scale_; }
            [[nodiscard]] double shownY(const NoteGraph::Node& node) const { return top_ + node.y * scale_; }

            [[nodiscard]] int at(double x, double y) const
            {
                int found = -1;
                double nearest = 1e9;
                for (std::size_t i = 0; i < graph_.nodes.size(); ++i)
                {
                    const double away = std::hypot(shownX(graph_.nodes[i]) - x, shownY(graph_.nodes[i]) - y);
                    if (away < nearest && away < radius(graph_.nodes[i]) + px(5))
                    {
                        nearest = away;
                        found = static_cast<int>(i);
                    }
                }
                return found;
            }

            void draw()
            {
                auto& context = canvas_->getGraphicsContext2D();
                const double width = canvas_->getWidth(), height = canvas_->getHeight();
                context.clearRect(0, 0, width, height);
                // The one under the mouse stands out with its neighbours.
                std::vector<bool> bright(graph_.nodes.size(), pointed_ < 0);
                if (pointed_ >= 0)
                {
                    bright[static_cast<std::size_t>(pointed_)] = true;
                    for (const auto& edge : graph_.edges)
                        if (edge.from == pointed_ || edge.to == pointed_)
                            bright[static_cast<std::size_t>(edge.from)] = bright[static_cast<std::size_t>(edge.to)] = true;
                }
                for (const auto& edge : graph_.edges)
                {
                    const auto &from = graph_.nodes[static_cast<std::size_t>(edge.from)], &to = graph_.nodes[static_cast<std::size_t>(edge.to)];
                    const bool here = edge.from == pointed_ || edge.to == pointed_;
                    context.setStroke(here ? look_.link : look_.text);
                    context.setGlobalAlpha(here ? 0.9 : pointed_ >= 0 ? 0.1 : edge.isLink ? 0.35 : 0.2);
                    context.setLineWidth(here ? 1.6 : 1);
                    if (edge.isLink)
                        context.setLineDashes(std::vector<double>{});
                    else
                        context.setLineDashes(3.0, 3.0);
                    context.strokeLine(shownX(from), shownY(from), shownX(to), shownY(to));
                }
                context.setLineDashes(std::vector<double>{});
                for (std::size_t i = 0; i < graph_.nodes.size(); ++i)
                {
                    const auto& node = graph_.nodes[i];
                    const double r = radius(node);
                    context.setGlobalAlpha(bright[i] ? 1 : 0.25);
                    context.setFill(node.isRoot ? look_.text : node.id == middle_ ? look_.missing : look_.link);
                    context.fillOval(shownX(node) - r, shownY(node) - r, 2 * r, 2 * r);
                }
                // Names, those with many links first, as long as they do not lie on each other.
                struct Box
                {
                    double x1, y1, x2, y2;
                };
                std::vector<Box> taken;
                const double size = px(11.5);
                context.setFont(Font::font(size));
                context.setTextAlign(scene::text::TextAlignment::CENTER);
                context.setFill(look_.text);
                const auto name = [&](std::size_t i, bool always) {
                    const auto& node = graph_.nodes[i];
                    const double x = shownX(node), y = shownY(node) + radius(node) + size;
                    if (x < 0 || x > width || y < 0 || y > height + size)
                        return;
                    const std::string title = shortened(node.title, 32);
                    const double half = countCharacters(title) * size * 0.29;
                    const Box box{x - half, y - size, x + half, y + size * 0.3};
                    if (!always && std::ranges::any_of(taken, [&](const Box& each) { return box.x1 < each.x2 && box.x2 > each.x1 && box.y1 < each.y2 && box.y2 > each.y1; }))
                        return;
                    taken.push_back(box);
                    context.fillText(title, x, y);
                };
                context.setGlobalAlpha(1);
                if (pointed_ >= 0)
                    name(static_cast<std::size_t>(pointed_), true);
                for (std::size_t i = 0; i < graph_.nodes.size(); ++i)
                    if (static_cast<int>(i) != pointed_ && bright[i])
                        name(i, graph_.nodes[i].isRoot || graph_.nodes[i].id == middle_);
            }

            static std::string shortened(const std::string& text, int most)
            {
                if (countCharacters(text) <= most)
                    return text;
                std::size_t at = 0;
                for (int i = 0; i < most - 1; ++i)
                    at += static_cast<std::size_t>(utf8Length(text, at));
                return text.substr(0, at) + "…";
            }

            Host& host_;
            std::function<void(Id)> choose_;
            MarkdownView::Look look_;
            std::shared_ptr<scene::canvas::Canvas> canvas_;
            NoteGraph graph_;
            Id middle_ = 0;
            int pointed_ = -1;
            double scale_ = 1, left_ = 0, top_ = 0;
            double dragX_ = 0, dragY_ = 0;
            bool moved_ = false;
            bool fixed_ = false; ///< the user has moved it, so it is not fitted into the window any more
            animation::PauseTransition timer_{util::Duration::millis(16)};
        };
    }

    std::optional<Id> showGraph(Host& host, Id note, Id tree)
    {
        Dialog<Id> dialog;
        dialog.initOwner(owner(host));
        dialog.setTitle("Graph of notes");
        dialog.setResizable(true);
        dialog.getDialogPane()->getButtonTypes().add(ButtonType::CLOSE);
        dialog.setResultConverter([](const std::optional<ButtonType>&) -> std::optional<Id> { return std::nullopt; });
        auto view = std::make_shared<GraphView>(host, [&dialog](Id id) { dialog.setResult(id); });
        VBox::setVgrow(view, Priority::ALWAYS);

        auto scope = std::make_shared<ComboBox<std::string>>();
        scope->getItems().addAll(std::vector<std::string>{"This tree", "All trees"});
        if (note != 0)
            scope->getItems().add("Around this note");
        auto parents = std::make_shared<CheckBox>("Parents and children");
        parents->setSelected(host.settings().graphParents);
        auto counts = styledLabel("", "dim");
        const auto update = [&host, note, tree, view = view.get(), scope = scope.get(), parents = parents.get(), counts = counts.get()] {
            using Wanted = GraphWish::Scope;
            const int index = scope->getSelectionModel()->getSelectedIndex();
            auto graph = noteGraph(host.vault().store(), {index == 1 ? Wanted::All : index == 2 ? Wanted::Around : Wanted::Tree, note, tree, parents->isSelected()});
            const auto links = std::ranges::count_if(graph.edges, &NoteGraph::Edge::isLink);
            const auto notes = std::ranges::count(graph.nodes, false, &NoteGraph::Node::isRoot);
            counts->setText(std::to_string(notes) + (notes == 1 ? " note, " : " notes, ") + std::to_string(links) + (links == 1 ? " link" : " links") + (graph.leftOut > 0 ? ", " + std::to_string(graph.leftOut) + (index == 2 ? " more are farther away" : " with fewer links are left out") : ""));
            view->set(std::move(graph), note);
        };
        // Without a note there is nothing around it; the choice stays for the next time then.
        scope->getSelectionModel()->select(host.settings().graphScope < static_cast<int>(scope->getItems().size()) ? host.settings().graphScope : 0);
        scope->getSelectionModel()->selectedIndexProperty().addListener([update, &host](const auto&, const int&, const int& index) {
            if (index < 0)
                return;
            Settings settings = host.settings();
            settings.graphScope = index;
            host.setSettings(settings);
            update();
        });
        parents->selectedProperty().addListener([update, &host](const auto&, const bool&, const bool& isOn) {
            Settings settings = host.settings();
            settings.graphParents = isOn;
            host.setSettings(settings);
            update();
        });
        auto all = toolButton("Show all of it", "Fits the graph into the window", [view = view.get()] { view->fit(); });
        auto bar = std::make_shared<HBox>(10.0, scope, parents, all, spring(), counts);
        bar->setAlignment(Pos::CENTER_LEFT);
        dialog.getDialogPane()->setContent(std::make_shared<VBox>(6.0, bar, view, styledLabel("The wheel makes it larger or smaller, dragging moves it, a click on a note opens it.", "dim small")));
        update();
        return wait(dialog);
    }
}
