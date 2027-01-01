#include <algorithm>
#include <chrono>
#include <cmath>

#include <QCheckBox>
#include <QComboBox>
#include <QMouseEvent>
#include <QPainter>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QWheelEvent>

#include "treemd/core/Graph.hpp"
#include "treemd/ui/Dialogs.hpp"
#include "treemd/ui/MarkdownView.hpp"

namespace treemd::ui::dialogs
{
    namespace
    {
        QString shortened(const std::string& text, int most)
        {
            const QString all = qs(text);
            const auto characters = all.toUcs4();
            return characters.size() <= most ? all : QString::fromUcs4(reinterpret_cast<const char32_t*>(characters.constData()), most - 1) + "…";
        }

        /// Draws the graph. The wheel makes it larger, dragging moves it, a click on a note chooses it.
        class GraphView : public QFrame
        {
        public:
            GraphView(Host& host, std::function<void(Id)> choose) : choose_(std::move(choose)), look_(MarkdownView::lookOf(host.settings()))
            {
                setClass(this, "graph");
                setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
                setMouseTracking(true);
                timer_.setSingleShot(true);
                timer_.setInterval(16);
                QObject::connect(&timer_, &QTimer::timeout, this, [this] { move(); });
            }
            [[nodiscard]] QSize sizeHint() const override { return {px(860), px(520)}; }

            void set(NoteGraph graph, Id middle)
            {
                graph_ = std::move(graph);
                middle_ = middle;
                point(-1);
                isMoved_ = false;
                move();
            }
            /// Shows all of it, whatever the user has moved.
            void fit()
            {
                isMoved_ = false;
                place();
            }

        protected:
            void resizeEvent(QResizeEvent* event) override
            {
                QFrame::resizeEvent(event);
                place();
            }
            void mouseMoveEvent(QMouseEvent* event) override
            {
                const QPointF now = event->position();
                if (event->buttons() == Qt::NoButton)
                {
                    if (const int found = at(now); found != pointed_)
                        point(found);
                    return;
                }
                if (!isDragged_ && std::hypot(now.x() - dragged_.x(), now.y() - dragged_.y()) < px(4))
                    return;
                isDragged_ = isMoved_ = true;
                origin_ += now - dragged_;
                dragged_ = now;
                update();
            }
            void mousePressEvent(QMouseEvent* event) override
            {
                dragged_ = event->position();
                isDragged_ = false;
            }
            void mouseReleaseEvent(QMouseEvent* event) override
            {
                if (const int found = at(event->position()); !isDragged_ && isNote(found) && event->button() == Qt::LeftButton)
                    choose_(graph_.nodes[static_cast<std::size_t>(found)].id);
            }
            void wheelEvent(QWheelEvent* event) override
            {
                event->accept();
                const double before = scale_;
                scale_ = std::clamp(scale_ * std::pow(1.2, event->angleDelta().y() / 120.0), 0.05, 5.0);
                if (scale_ == before)
                    return;
                // What is under the mouse stays there.
                origin_ = event->position() - (event->position() - origin_) * scale_ / before;
                isMoved_ = true;
                update();
            }

            void paintEvent(QPaintEvent* event) override
            {
                QFrame::paintEvent(event);
                QPainter painter(this);
                painter.setRenderHint(QPainter::Antialiasing);
                painter.setClipRect(contentsRect());
                // The one under the mouse stands out with its neighbours.
                std::vector<bool> isBright(graph_.nodes.size(), pointed_ < 0);
                if (pointed_ >= 0)
                {
                    isBright[static_cast<std::size_t>(pointed_)] = true;
                    for (const auto& edge : graph_.edges)
                        if (edge.from == pointed_ || edge.to == pointed_)
                            isBright[static_cast<std::size_t>(edge.from)] = isBright[static_cast<std::size_t>(edge.to)] = true;
                }
                for (const auto& edge : graph_.edges)
                {
                    const bool isHere = edge.from == pointed_ || edge.to == pointed_;
                    QPen pen(isHere ? look_.link : look_.text, isHere ? 1.6 : 1, Qt::SolidLine, Qt::FlatCap);
                    if (!edge.isLink)
                        pen.setDashPattern({3 / pen.widthF(), 3 / pen.widthF()});
                    painter.setPen(pen);
                    painter.setOpacity(isHere ? 0.9 : pointed_ >= 0 ? 0.1 : edge.isLink ? 0.35 : 0.2);
                    painter.drawLine(shown(graph_.nodes[static_cast<std::size_t>(edge.from)]), shown(graph_.nodes[static_cast<std::size_t>(edge.to)]));
                }
                painter.setPen(Qt::NoPen);
                for (std::size_t i = 0; i < graph_.nodes.size(); ++i)
                {
                    const auto& node = graph_.nodes[i];
                    painter.setOpacity(isBright[i] ? 1 : 0.25);
                    painter.setBrush(node.isRoot ? look_.text : node.id == middle_ ? look_.missing : look_.link);
                    painter.drawEllipse(shown(node), radius(node), radius(node));
                }
                paintNames(painter, isBright);
            }

        private:
            /// Lets the notes find their places, as many steps as fit into a part of a frame.
            void move()
            {
                const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(10);
                bool more = true;
                do
                    more = graph_.step();
                while (more && std::chrono::steady_clock::now() < end);
                place();
                if (more)
                    timer_.start();
            }

            void point(int node)
            {
                pointed_ = node;
                setCursor(isNote(node) ? Qt::PointingHandCursor : Qt::ArrowCursor);
                update();
            }

            /// Fits it into the window, unless the user has moved it.
            void place()
            {
                if (!isMoved_ && !graph_.nodes.empty())
                {
                    const auto [left, right] = std::ranges::minmax(graph_.nodes, {}, &NoteGraph::Node::x);
                    const auto [top, bottom] = std::ranges::minmax(graph_.nodes, {}, &NoteGraph::Node::y);
                    const double margin = px(50);
                    scale_ = std::clamp(std::min((width() - 2 * margin) / std::max(1.0, right.x - left.x), (height() - 2 * margin) / std::max(1.0, bottom.y - top.y)), 0.05, static_cast<double>(px(1.4)));
                    origin_ = QPointF(width() / 2.0 - (left.x + right.x) / 2 * scale_, height() / 2.0 - (top.y + bottom.y) / 2 * scale_);
                }
                update();
            }

            [[nodiscard]] double radius(const NoteGraph::Node& node) const { return node.isRoot ? px(7) : px(3.5 + std::min(6.0, std::sqrt(static_cast<double>(node.links)) * 1.6)); }
            [[nodiscard]] QPointF shown(const NoteGraph::Node& node) const { return origin_ + QPointF(node.x, node.y) * scale_; }
            /// The node at a place; -1 if there is none.
            [[nodiscard]] int at(QPointF place) const
            {
                int found = -1;
                double nearest = 1e9;
                for (std::size_t i = 0; i < graph_.nodes.size(); ++i)
                {
                    const QPointF way = shown(graph_.nodes[i]) - place;
                    const double away = std::hypot(way.x(), way.y());
                    if (away < nearest && away < radius(graph_.nodes[i]) + px(5))
                    {
                        nearest = away;
                        found = static_cast<int>(i);
                    }
                }
                return found;
            }
            [[nodiscard]] bool isNote(int node) const { return node >= 0 && !graph_.nodes[static_cast<std::size_t>(node)].isRoot; }

            /// The names, that of the node under the mouse first, as long as they do not lie on each other.
            void paintNames(QPainter& painter, const std::vector<bool>& isBright)
            {
                std::vector<QRectF> taken;
                QFont letters = font();
                const int size = px(11.5);
                letters.setPixelSize(size);
                painter.setFont(letters);
                painter.setPen(look_.text);
                painter.setOpacity(1);
                const QFontMetricsF metrics(letters);
                const auto name = [&](std::size_t i, bool always) {
                    const auto& node = graph_.nodes[i];
                    const QPointF place = shown(node) + QPointF(0, radius(node) + size);
                    if (place.x() < 0 || place.x() > width() || place.y() < 0 || place.y() > height() + size)
                        return;
                    const QString title = shortened(node.title, 32);
                    const double wide = metrics.horizontalAdvance(title);
                    const QRectF box(place.x() - wide / 2, place.y() - size, wide, size * 1.3);
                    if (!always && std::ranges::any_of(taken, [&](const QRectF& each) { return each.intersects(box); }))
                        return;
                    taken.push_back(box);
                    painter.drawText(QPointF(box.left(), place.y()), title);
                };
                if (pointed_ >= 0)
                    name(static_cast<std::size_t>(pointed_), true);
                for (std::size_t i = 0; i < graph_.nodes.size(); ++i)
                    if (static_cast<int>(i) != pointed_ && isBright[i])
                        name(i, graph_.nodes[i].isRoot || graph_.nodes[i].id == middle_);
            }

            std::function<void(Id)> choose_;
            MarkdownView::Look look_;
            NoteGraph graph_;
            Id middle_ = 0;
            int pointed_ = -1; ///< the node under the mouse
            double scale_ = 1;
            QPointF origin_;   ///< where the middle of the graph's own measure is shown
            QPointF dragged_;  ///< where the mouse was when it was dragged the last time
            bool isDragged_ = false;
            bool isMoved_ = false; ///< by the user, so it is not fitted into the window any more
            QTimer timer_;
        };
    }

    std::optional<Id> showGraph(Host& host, Id note, Id tree)
    {
        constexpr int AROUND = 2; // in the list
        int present = 0;          // what is shown of the list
        Box dialog(owner(host), "Graph of notes", "");
        auto* close = dialog.addClose();
        std::optional<Id> chosen;
        auto* view = new GraphView(host, [&](Id id) {
            chosen = id;
            dialog.finish(close);
        });

        auto* scope = new QComboBox;
        scope->addItems({"This tree", "All trees", "Around this note"});
        auto* middle = toolButton("", "Choose another note to look around");
        auto* depth = new QSpinBox;
        depth->setRange(1, GraphWish::MOST_DEPTH);
        depth->setValue(host.settings().graphDepth);
        depth->setFixedWidth(px(70));
        auto* depthName = label("Depth:");
        for (QWidget* each : std::initializer_list<QWidget*>{depthName, depth})
            setTip(each, "With 'Around this note': how many steps away from it the farthest notes are");
        auto* parents = new QCheckBox("Parents and children");
        parents->setChecked(host.settings().graphParents);
        auto* counts = styledLabel("", "dim");
        const auto update = [&, tree, view, scope, middle, depth, depthName, parents, counts] {
            using Wanted = GraphWish::Scope;
            const int index = scope->currentIndex();
            present = index;
            const auto info = host.vault().store().info(note);
            middle->setText(plain(str(shortened(info ? info->title : std::string(), 24))));
            middle->setVisible(index == AROUND);
            for (QWidget* each : std::initializer_list<QWidget*>{depthName, depth})
                each->setEnabled(index == AROUND);
            auto graph = noteGraph(host.vault().store(), {.scope = index == 1 ? Wanted::All : index == AROUND ? Wanted::Around : Wanted::Tree, .note = note, .tree = tree,
                                                          .parents = parents->isChecked(), .depth = depth->value()});
            const auto links = std::ranges::count_if(graph.edges, &NoteGraph::Edge::isLink);
            const auto notes = std::ranges::count(graph.nodes, false, &NoteGraph::Node::isRoot);
            counts->setText(qs(std::to_string(notes) + (notes == 1 ? " note, " : " notes, ") + std::to_string(links) + (links == 1 ? " link" : " links") +
                               (graph.leftOut > 0 ? ", " + std::to_string(graph.leftOut) + (index == AROUND ? " more are farther away" : " with fewer links are left out") : "")));
            view->set(std::move(graph), note);
        };
        const auto choose = [&host, &note] {
            const auto wanted = host.chooseNote("Which note do you want to look around?");
            note = wanted.value_or(note);
            return wanted.has_value();
        };
        // Without a note there is nothing around it yet; the choice stays for the next time then.
        scope->setCurrentIndex(note == 0 && host.settings().graphScope == AROUND ? 0 : host.settings().graphScope);
        const auto show = [update, scope, &host] {
            Settings settings = host.settings();
            settings.graphScope = scope->currentIndex();
            host.setSettings(settings);
            update();
        };
        QObject::connect(scope, &QComboBox::currentIndexChanged, view, [=, &note, &present](int index) {
            if (index != AROUND || note != 0)
                return show();
            // When the list is closed.
            later(view, [=, &present] {
                if (choose())
                    return show();
                const QSignalBlocker quiet(scope);
                scope->setCurrentIndex(present);
            });
        });
        QObject::connect(middle, &QPushButton::clicked, view, [choose, update] {
            if (choose())
                update();
        });
        QObject::connect(depth, &QSpinBox::valueChanged, view, [update, &host](int value) {
            Settings settings = host.settings();
            settings.graphDepth = value;
            host.setSettings(settings);
            update();
        });
        QObject::connect(parents, &QCheckBox::toggled, view, [update, &host](bool isOn) {
            Settings settings = host.settings();
            settings.graphParents = isOn;
            host.setSettings(settings);
            update();
        });
        auto* all = toolButton("Show all of it", "Fits the graph into the window", [view] { view->fit(); });
        dialog.setContent(column(6, {row(10, {scope, middle, depthName, depth, parents, all, spring(), counts}), view, styledLabel("The wheel makes it larger or smaller, dragging moves it, a click on a note opens it.", "dim small")}));
        dialog.setFirst(scope);
        update();
        (void)dialog.wait();
        return chosen;
    }
}
