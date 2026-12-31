#include "core/TreeChanges.hpp"

#include <algorithm>
#include <set>

namespace treemd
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
        (void)record("delete", gone, [&] {
            for (const Id id : gone)
                store_.trashNote(id);
        });
    }

    TreeChanges::Place TreeChanges::placeOf(Id note)
    {
        const auto info = store_.info(note);
        if (!info)
            throw ModelError("The note does not exist.");
        Place place{info->uuid, info->title, store_.tree(info->treeId)->uuid, {}, info->deleted, false, {}, 0};
        if (info->parentId)
        {
            const auto parent = store_.info(*info->parentId);
            place.parent = parent->uuid;
            place.isBelowProtected = parent->isProtected;
        }
        if (info->deleted)
            return place;
        for (const auto& each : store_.children(info->treeId, info->parentId))
        {
            if (each.id == note)
                break;
            place.behind = each.id;
            ++place.index;
        }
        return place;
    }

    void TreeChanges::put(const Place& place)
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
        // Behind the note that was before it, also if others were made there since.
        int index = place.index;
        if (place.behind)
            if (const auto before = std::ranges::find(siblings, *place.behind, &NoteInfo::id); before != siblings.end())
                index = static_cast<int>(before - siblings.begin()) + 1;
        store_.moveNote(note->id, tree->id, parent ? std::optional(parent->id) : std::nullopt, index, place.isBelowProtected);
    }

    bool TreeChanges::record(const std::string& verb, const std::vector<Id>& notes, const std::function<void()>& change)
    {
        if (notes.empty())
            return false;
        Transaction transaction(store_.database());
        Change made;
        for (const Id id : notes)
            made.before.push_back(placeOf(id));
        change();
        bool isOther = false;
        for (std::size_t i = 0; i < notes.size(); ++i)
        {
            const Place& before = made.before[i];
            const Place after = placeOf(notes[i]);
            isOther = isOther || after.isInTrash != before.isInTrash || after.tree != before.tree || after.parent != before.parent || after.behind != before.behind;
            made.after.push_back(after);
        }
        transaction.commit();
        if (!isOther)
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
        const auto& present = isBack ? change.after : change.before;
        auto wanted = isBack ? change.before : change.after;
        Transaction transaction(store_.database());
        for (const Place& place : present)
        {
            const auto note = store_.infoByUuid(place.note);
            const auto now = note ? std::optional(placeOf(note->id)) : std::nullopt;
            if (!now || now->isInTrash != place.isInTrash || now->tree != place.tree || now->parent != place.parent)
                throw ModelError("'" + place.title + "' was moved or removed in another way since, so it stays where it is.");
        }
        // From the first place to the last: a note may have stood behind another one of them.
        std::ranges::stable_sort(wanted, {}, &Place::index);
        std::vector<Id> notes;
        for (const Place& place : wanted)
            put(place);
        for (const Place& place : change.before)
            notes.push_back(store_.infoByUuid(place.note)->id);
        transaction.commit();
        to.push_back(std::move(change));
        return notes;
    }
}
