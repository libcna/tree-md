#include "treemd/core/Graph.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>
#include <set>

namespace treemd::core
{
    namespace
    {
        constexpr double DISTANCE = 90; ///< between linked notes, about
    }

    NoteGraph noteGraph(Store& store, const GraphWish& wish)
    {
        std::vector<NoteInfo> notes;
        for (const auto& tree : store.trees())
            if (wish.scope != GraphWish::Scope::Tree || tree.id == wish.tree)
                for (auto& note : store.treeNotes(tree.id))
                    notes.push_back(std::move(note));
        std::map<Id, std::size_t> place;
        for (std::size_t i = 0; i < notes.size(); ++i)
            place.emplace(notes[i].id, i);

        std::set<std::pair<std::size_t, std::size_t>> links, parents;
        for (const auto& [from, to] : store.noteLinks())
            if (const auto a = place.find(from), b = place.find(to); a != place.end() && b != place.end() && a != b)
                links.insert(std::minmax(a->second, b->second)); // one line for both directions
        if (wish.parents)
            for (std::size_t i = 0; i < notes.size(); ++i)
                if (notes[i].parentId)
                    if (const auto above = place.find(*notes[i].parentId); above != place.end())
                        parents.insert({above->second, i});

        std::vector<int> count(notes.size(), 0);
        std::vector<std::vector<std::size_t>> near(notes.size());
        const auto join = [&near](std::size_t a, std::size_t b) {
            near[a].push_back(b);
            near[b].push_back(a);
        };
        for (const auto& [a, b] : links)
        {
            ++count[a];
            ++count[b];
            join(a, b);
        }
        for (const auto& [a, b] : parents)
            join(a, b);

        const auto middle = place.find(wish.note);
        std::vector<std::size_t> chosen;
        if (wish.scope == GraphWish::Scope::Around)
        {
            if (middle == place.end())
                return {};
            std::vector<int> far(notes.size(), -1);
            far[middle->second] = 0;
            chosen.push_back(middle->second);
            for (std::size_t i = 0; i < chosen.size(); ++i)
                if (far[chosen[i]] < wish.depth)
                    for (const std::size_t other : near[chosen[i]])
                        if (far[other] < 0)
                        {
                            far[other] = far[chosen[i]] + 1;
                            chosen.push_back(other);
                        }
        }
        else
            for (std::size_t i = 0; i < notes.size(); ++i)
                chosen.push_back(i);

        NoteGraph graph;
        if (chosen.size() > static_cast<std::size_t>(std::max(1, wish.most)))
        {
            // Around a note they are in the order of their distance from it already.
            if (wish.scope != GraphWish::Scope::Around)
                std::ranges::stable_sort(chosen, [&](std::size_t a, std::size_t b) {
                    const bool first = middle != place.end() && a == middle->second, second = middle != place.end() && b == middle->second;
                    return first != second ? first : count[a] > count[b];
                });
            graph.leftOut = static_cast<int>(chosen.size()) - std::max(1, wish.most);
            chosen.resize(static_cast<std::size_t>(std::max(1, wish.most)));
        }
        // Those with many links begin in the middle. The places are the same each time, so the picture is, too.
        std::ranges::stable_sort(chosen, [&](std::size_t a, std::size_t b) { return count[a] > count[b]; });
        const auto put = [&graph](NoteGraph::Node node) {
            const auto i = static_cast<double>(graph.nodes.size());
            const double angle = i * std::numbers::pi * (3 - std::sqrt(5.0)), radius = DISTANCE * 0.7 * std::sqrt(i);
            node.x = radius * std::cos(angle);
            node.y = radius * std::sin(angle);
            graph.nodes.push_back(std::move(node));
            return static_cast<int>(graph.nodes.size()) - 1;
        };
        // They join the notes that are chosen already: that two notes have no parent does not make them neighbours.
        std::map<Id, int> roots;
        if (wish.parents)
            for (const auto& tree : store.trees())
                if (std::ranges::any_of(chosen, [&](std::size_t each) { return notes[each].treeId == tree.id && !notes[each].parentId; }))
                    roots.emplace(tree.id, put({.treeId = tree.id, .title = wish.scope == GraphWish::Scope::All ? "Root of " + tree.name : "Root", .isRoot = true}));
        std::map<std::size_t, int> index;
        for (const std::size_t each : chosen)
        {
            const auto& note = notes[each];
            index.emplace(each, put({.id = note.id, .treeId = note.treeId, .title = note.title, .links = count[each]}));
            if (wish.parents && !note.parentId)
                graph.edges.push_back({roots.at(note.treeId), index.at(each), false});
        }
        const auto add = [&](const auto& pairs, bool isLink) {
            for (const auto& [a, b] : pairs)
                if (const auto from = index.find(a), to = index.find(b); from != index.end() && to != index.end())
                    if (isLink || !links.contains(std::minmax(a, b)))
                        graph.edges.push_back({from->second, to->second, isLink});
        };
        add(links, true);
        add(parents, false);
        return graph;
    }

    bool NoteGraph::step()
    {
        if (heat_ <= 0 || nodes.size() < 2)
        {
            heat_ = 0;
            return false;
        }
        // The usual way to draw graphs (Fruchterman and Reingold): all push each other away, lines pull, and the steps get
        // smaller. A weak pull to the middle keeps notes without lines in sight.
        std::vector<std::pair<double, double>> force(nodes.size());
        for (std::size_t i = 0; i < nodes.size(); ++i)
            for (std::size_t j = i + 1; j < nodes.size(); ++j)
            {
                double dx = nodes[i].x - nodes[j].x, dy = nodes[i].y - nodes[j].y;
                const double square = std::max(1.0, dx * dx + dy * dy);
                const double push = DISTANCE * DISTANCE / square;
                dx *= push;
                dy *= push;
                force[i].first += dx;
                force[i].second += dy;
                force[j].first -= dx;
                force[j].second -= dy;
            }
        for (const auto& edge : edges)
        {
            const auto from = static_cast<std::size_t>(edge.from), to = static_cast<std::size_t>(edge.to);
            const double dx = nodes[from].x - nodes[to].x, dy = nodes[from].y - nodes[to].y;
            const double pull = std::sqrt(dx * dx + dy * dy) / DISTANCE * (edge.isLink ? 1 : 0.6);
            force[from].first -= dx * pull;
            force[from].second -= dy * pull;
            force[to].first += dx * pull;
            force[to].second += dy * pull;
        }
        const double most = DISTANCE * heat_ * 0.5;
        for (std::size_t i = 0; i < nodes.size(); ++i)
        {
            const double x = force[i].first - nodes[i].x * 0.6, y = force[i].second - nodes[i].y * 0.6;
            const double length = std::sqrt(x * x + y * y);
            if (length < 1e-9)
                continue;
            const double way = std::min(length, most) / length;
            nodes[i].x += x * way;
            nodes[i].y += y * way;
        }
        heat_ -= 1.0 / 220;
        return heat_ > 0;
    }
}
