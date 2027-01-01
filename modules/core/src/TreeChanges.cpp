#include "treemd/core/TreeChanges.hpp"

#include <algorithm>
#include <map>
#include <utility>

namespace treemd::core
{
    std::vector<Id> TreeChanges::topmost(const std::vector<Id>& notes)
    {
        const std::set<Id> all(notes.begin(), notes.end());
        std::vector<Id> result;
        for (const Id id : notes)
        {
            const auto path = store_.path(id); // with the note itself at its end
            if (!path.empty() && std::none_of(path.begin(), path.end() - 1, [&](const NoteInfo& above) { return all.contains(above.id); }))
                result.push_back(id);
        }
        return result;
    }

    bool TreeChanges::move(const std::vector<Id>& notes, Step step)
    {
        const auto moved = topmost(notes);
        const std::set<Id> all(moved.begin(), moved.end());
        return record("move", moved, [&] {
            // The one in front goes first, so that they do not get into each other's way; those that go behind their parent
            // come out in the other order.
            auto order = moved;
            if (step == Step::Down || step == Step::Outdent)
                std::ranges::reverse(order);
            for (const Id id : order)
            {
                if (step == Step::Outdent)
                {
                    store_.outdentNote(id);
                    continue;
                }
                // Beside one of them that could not move this one cannot either.
                const auto note = store_.info(id);
                const auto siblings = store_.children(note->treeId, note->parentId);
                const auto at = std::ranges::find(siblings, id, &NoteInfo::id) - siblings.begin(), next = at + (step == Step::Down ? 1 : -1);
                if (next < 0 || next >= std::ssize(siblings) || all.contains(siblings[static_cast<std::size_t>(next)].id))
                    continue;
                if (step == Step::Indent)
                    store_.indentNote(id);
                else
                    store_.moveAmongSiblings(id, step == Step::Down ? 1 : -1);
            }
        });
    }

    bool TreeChanges::moveTo(const std::vector<Id>& notes, Id treeId, std::optional<Id> parentId, std::optional<Id> before)
    {
        const auto moved = topmost(notes);
        return record("move", moved, [&] {
            for (const Id id : moved)
            {
                auto siblings = store_.children(treeId, parentId);
                std::erase_if(siblings, [id](const NoteInfo& each) { return each.id == id; });
                const auto at = before ? std::ranges::find(siblings, *before, &NoteInfo::id) : siblings.end();
                store_.moveNote(id, treeId, parentId, static_cast<int>(at - siblings.begin()));
            }
        });
    }

    void TreeChanges::trash(const std::vector<Id>& notes)
    {
        const auto gone = topmost(notes);
        std::set<std::string> all;
        for (const Id id : gone)
            for (const Id each : store_.withDescendants(id))
                if (const auto note = store_.info(each); !note->deleted)
                    all.insert(note->uuid);
        const bool isDone = record("delete", gone, [&] {
            for (const Id id : gone)
                store_.trashNote(id);
        });
        if (isDone)
            done_.back().trashed = std::move(all);
    }

    std::vector<TreeChanges::Place> TreeChanges::placesOf(const std::vector<Id>& notes)
    {
        std::map<std::pair<Id, std::optional<Id>>, std::shared_ptr<const std::vector<std::string>>> known;
        std::vector<Place> places;
        for (const Id id : notes)
        {
            const auto info = store_.info(id);
            if (!info)
                throw ModelError("The note does not exist.");
            Place place{info->uuid, info->title, store_.tree(info->treeId)->uuid, {}, info->deleted, false, nullptr, 0};
            if (info->parentId)
            {
                const auto parent = store_.info(*info->parentId);
                place.parent = parent->uuid;
                place.isBelowProtected = parent->isProtected;
            }
            if (!info->deleted)
            {
                auto& siblings = known[{info->treeId, info->parentId}];
                if (!siblings)
                {
                    std::vector<std::string> uuids;
                    for (const auto& each : store_.children(info->treeId, info->parentId))
                        uuids.push_back(each.uuid);
                    siblings = std::make_shared<const std::vector<std::string>>(std::move(uuids));
                }
                place.siblings = siblings;
                place.index = static_cast<int>(std::ranges::find(*siblings, info->uuid) - siblings->begin());
            }
            places.push_back(std::move(place));
        }
        return places;
    }

    bool TreeChanges::hasOtherOrder(const Place& before, const Place& now)
    {
        if (!before.siblings || !now.siblings || *before.siblings == *now.siblings)
            return false;
        const auto place = before.siblings->begin() + before.index;
        const std::set<std::string> ahead(before.siblings->begin(), place), behind(place + 1, before.siblings->end());
        for (int i = 0; i < std::ssize(*now.siblings); ++i)
            if (const std::string& each = (*now.siblings)[static_cast<std::size_t>(i)]; i < now.index ? behind.contains(each) : i > now.index && ahead.contains(each))
                return true;
        return false;
    }

    void TreeChanges::put(const Place& place, const std::set<std::string>& waiting)
    {
        const auto note = store_.infoByUuid(place.note);
        if (place.isInTrash)
        {
            if (!note->deleted)
                store_.trashNote(note->id);
            return;
        }
        if (note->deleted)
            store_.restoreNote(note->id);
        const auto trees = store_.trees();
        const auto tree = std::ranges::find(trees, place.tree, &Tree::uuid);
        if (tree == trees.end())
            throw ModelError("The tree where '" + place.title + "' was does not exist any more.");
        const auto parent = place.parent.empty() ? std::nullopt : store_.infoByUuid(place.parent);
        if (!place.parent.empty() && (!parent || parent->deleted))
            throw ModelError("The note below which '" + place.title + "' was is not there any more.");
        auto siblings = store_.children(tree->id, parent ? std::optional(parent->id) : std::nullopt);
        std::erase_if(siblings, [&](const NoteInfo& each) { return each.id == note->id; });
        std::map<std::string, int> places; // of those that were beside it
        for (int i = 0; i < std::ssize(*place.siblings); ++i)
            places.emplace((*place.siblings)[static_cast<std::size_t>(i)], i);
        const auto placeOf = [&](const NoteInfo& sibling) {
            const auto known = places.find(sibling.uuid);
            return known == places.end() || waiting.contains(sibling.uuid) ? -1 : known->second;
        };
        // Others can have been made, removed or put into another order there since. It goes where the fewest of them are on the wrong side
        // of it, and of such places to the one behind its nearest neighbour.
        int wrong = 0;
        for (const auto& sibling : siblings)
            wrong += placeOf(sibling) >= 0 && placeOf(sibling) < place.index ? 1 : 0;
        int index = 0, fewest = wrong, neighbour = -1;
        for (int i = 0; i < std::ssize(siblings); ++i)
        {
            const int then = placeOf(siblings[static_cast<std::size_t>(i)]);
            if (then < 0)
                continue;
            const bool wasBefore = then < place.index;
            wrong += wasBefore ? -1 : 1;
            if (wrong < fewest || (wrong == fewest && wasBefore && then > neighbour))
            {
                index = i + 1;
                fewest = wrong;
                neighbour = wasBefore ? then : -1;
            }
        }
        store_.moveNote(note->id, tree->id, parent ? std::optional(parent->id) : std::nullopt, index, place.isBelowProtected);
    }

    bool TreeChanges::record(const std::string& verb, const std::vector<Id>& notes, const std::function<void()>& change)
    {
        if (notes.empty())
            return false;
        Transaction transaction(store_.database());
        Change made;
        made.before = placesOf(notes);
        change();
        made.after = placesOf(notes);
        transaction.commit();
        const auto isSame = [](const Place& before, const Place& after) {
            return after.isInTrash == before.isInTrash && after.tree == before.tree && after.parent == before.parent && (before.isInTrash || *after.siblings == *before.siblings);
        };
        if (std::ranges::equal(made.before, made.after, isSame))
            return false;
        made.name = verb + (notes.size() == 1 ? " '" + made.before.front().title + "'" : " " + std::to_string(notes.size()) + " notes");
        done_.push_back(std::move(made));
        if (done_.size() > MOST)
            done_.erase(done_.begin());
        undone_.clear();
        return true;
    }

    std::vector<Id> TreeChanges::go(std::vector<Change>& from, std::vector<Change>& to, bool isBack)
    {
        if (from.empty())
            return {};
        // Whatever comes of it: a change that cannot be taken back would stand in the way of those before it.
        Change change = std::move(from.back());
        from.pop_back();
        auto& present = isBack ? change.after : change.before;
        auto& wanted = isBack ? change.before : change.after;
        Transaction transaction(store_.database());
        std::vector<Id> notes;
        const auto moved = [](const Place& place) { return ModelError("'" + place.title + "' was moved or removed in another way since, so it stays where it is."); };
        for (const Place& place : present)
        {
            const auto note = store_.infoByUuid(place.note);
            if (!note)
                throw moved(place);
            notes.push_back(note->id);
        }
        auto now = placesOf(notes);
        for (std::size_t i = 0; i < notes.size(); ++i)
        {
            const Place& place = present[i];
            if (now[i].isInTrash != place.isInTrash || now[i].tree != place.tree || now[i].parent != place.parent)
                throw moved(place);
            if (hasOtherOrder(place, now[i]))
                throw ModelError("The order of '" + place.title + "' and the notes beside it was changed in another way since, so it stays where it is.");
            if (wanted[i].isInTrash && !place.isInTrash)
                for (const Id id : store_.withDescendants(notes[i]))
                    if (const auto below = store_.info(id); !below->deleted && !change.trashed.contains(below->uuid))
                        throw ModelError("'" + below->title + "' is below '" + place.title + "' now and was not when that was deleted, so nothing is deleted again.");
        }
        // From the first place to the last: a note may have stood behind another one of them.
        std::vector<Place> ordered = wanted;
        std::ranges::stable_sort(ordered, {}, &Place::index);
        std::set<std::string> waiting;
        for (const Place& place : ordered)
            waiting.insert(place.note);
        for (const Place& place : ordered)
        {
            waiting.erase(place.note);
            put(place, waiting);
        }
        // Others may have come or gone there since. With the places as they really were and are, the way back leads to what is left now, which
        // is where the next step begins.
        present = std::move(now);
        wanted = placesOf(notes);
        transaction.commit();
        to.push_back(std::move(change));
        return notes;
    }
}
