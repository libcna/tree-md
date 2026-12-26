#include "core/MemoryGalaxy.hpp"

#include <algorithm>
#include <cstdio>
#include <set>

#include <nlohmann/json.hpp>

#include "core/Http.hpp"
#include "core/Tasks.hpp"
#include "core/Util.hpp"
#include "core/WikiLink.hpp"

namespace treemd::galaxy
{
    namespace
    {
        using nlohmann::json;
        constexpr std::size_t ID = 14; ///< digits of an identifier

        std::string textOf(const json& of, const char* key)
        {
            const auto found = of.find(key);
            return found != of.end() && found->is_string() ? found->get<std::string>() : std::string();
        }
        const json& listOf(const json& of, const char* key)
        {
            const auto found = of.find(key);
            if (found == of.end() || !found->is_array())
                throw std::runtime_error(std::string("The answer is not one of Memory Galaxy: it has no list '") + key + "'.");
            return *found;
        }

        std::string ask(const Server& server, const std::string& path, std::size_t most, const std::atomic<bool>& cancelled)
        {
            const std::string token = trim(server.token);
            if (token.empty() || token.find_first_of("\r\n \t") != std::string::npos)
                throw std::runtime_error("A token of Memory Galaxy is needed. Its settings make one; 'read only' is enough.");
            http::Question question;
            question.address = server.url() + path;
            question.headers = {"Accept: application/json", "Authorization: Bearer " + token};
            question.encryptedOnly = false; // it mostly runs on the same computer
            question.most = most;
            const auto answer = http::get(question, cancelled);
            if (!answer.error.empty())
                throw std::runtime_error("Memory Galaxy does not answer: " + answer.error);
            if (answer.status == 401)
                throw std::runtime_error("Memory Galaxy does not know this token, or its time is over.");
            if (answer.status != 200)
                throw std::runtime_error("Memory Galaxy has refused it (" + std::to_string(answer.status) + ").");
            return answer.body;
        }

        json parsed(const std::string& text)
        {
            json result = json::parse(text, nullptr, false);
            if (!result.is_object())
                throw std::runtime_error("The answer is not one of Memory Galaxy.");
            return result;
        }

        /// The time of "2026-12-21T13:07:29+00:00" in milliseconds; 0 if it is none.
        std::int64_t timeOf(const std::string& text)
        {
            int year = 0, month = 0, day = 0, hour = 0, minute = 0, second = 0, awayHours = 0, awayMinutes = 0;
            char sign = '+';
            const int read = std::sscanf(text.c_str(), "%4d-%2d-%2dT%2d:%2d:%2d%c%2d:%2d", &year, &month, &day, &hour, &minute, &second, &sign, &awayHours, &awayMinutes);
            if (read < 6 || !isDate(text.substr(0, 10)))
                return 0;
            const std::int64_t away = read == 9 ? (awayHours * 60 + awayMinutes) * (sign == '-' ? -1 : 1) : 0;
            return (((daysBetween("1970-01-01", text.substr(0, 10)) * std::int64_t{24} + hour) * 60 + minute - away) * 60 + second) * 1000;
        }

        /// The notes that cards have become before, by the identifiers of the cards. What is in the trash does not count.
        std::map<std::string, Id> notesOfCards(Store& store)
        {
            std::map<std::string, Id> result;
            auto rows = store.database().query("SELECT p.value, n.id FROM note_property p JOIN note n ON n.id = p.note_id WHERE p.key = ? AND n.deleted_at IS NULL", ID_PROPERTY);
            while (rows.step())
                result.emplace(rows.text(0), rows.integer(1));
            return result;
        }

        std::string nameOf(const Card& card)
        {
            const std::string title = trim(card.title);
            return title.empty() ? card.id : title;
        }
    }

    std::string Server::url() const
    {
        std::string text = trim(address);
        if (text.find("://") == std::string::npos)
            text = "http://" + text;
        while (text.ends_with('/'))
            text.pop_back();
        const std::string scheme = foldCase(text.substr(0, text.find("://") + 3));
        if ((scheme != "http://" && scheme != "https://") || text.size() == scheme.size() || text.find_first_of(" \t\r\n?#@") != std::string::npos)
            throw std::runtime_error("The address has to be one of http:// or https://.");
        const std::string number = trim(port);
        if (number.empty())
            return text;
        if (number.size() > 5 || number.find_first_not_of("0123456789") != std::string::npos || std::stoi(number) < 1 || std::stoi(number) > 65535)
            throw std::runtime_error("The port has to be a number from 1 to 65535.");
        const auto host = text.find("://") + 3;
        const auto end = std::min(text.find('/', host), text.size());
        if (text.find(':', text[host] == '[' ? std::min(text.find(']', host), end) : host) < end)
            throw std::runtime_error("The address has a port already. Leave one of the two out.");
        return text.insert(end, ":" + number);
    }

    std::vector<Space> spaces(const Server& server, const std::atomic<bool>& cancelled)
    {
        const json all = parsed(ask(server, "/api/v1/spaces", 4 * 1024 * 1024, cancelled));
        std::vector<Space> result;
        for (const auto& each : listOf(all, "data"))
            result.push_back({textOf(each, "id"), textOf(each, "name")});
        return result;
    }

    Cards cards(const Server& server, const std::string& space, const std::atomic<bool>& cancelled) { return cardsIn(ask(server, "/api/v1/export/json", 512 * 1024 * 1024, cancelled), space); }

    Cards cardsIn(const std::string& text, const std::string& space)
    {
        const json all = parsed(text);
        Cards result;
        for (const auto& each : listOf(all, "sources"))
        {
            Source source;
            source.title = textOf(each, "title");
            const std::string kind = textOf(each, "source_type");
            source.kind = std::ranges::find(Source::KINDS, kind) != std::end(Source::KINDS) ? kind : "Other";
            source.author = textOf(each, "author");
            source.url = textOf(each, "url");
            source.description = textOf(each, "description");
            result.sources[textOf(each, "public_id")] = source;
        }
        for (const auto& each : listOf(all, "cards"))
        {
            if (textOf(each, "space_id") != space || each.value("is_deleted", false))
                continue;
            Card card;
            card.id = textOf(each, "public_id");
            if (card.id.empty())
                throw std::runtime_error("A card has no identifier.");
            card.title = textOf(each, "title");
            card.content = textOf(each, "content");
            card.disambiguation = textOf(each, "disambiguation");
            for (const auto& tag : listOf(each, "tags"))
                card.tags.push_back(textOf(tag, "name"));
            for (const auto& alias : listOf(each, "aliases"))
                card.aliases.push_back(textOf(alias, "alias"));
            for (const auto& place : listOf(each, "sources"))
                card.places.push_back({textOf(place, "public_id"), textOf(place, "page"), textOf(place, "chapter")});
            card.createdAt = timeOf(textOf(each, "created_at"));
            card.updatedAt = timeOf(textOf(each, "updated_at"));
            result.cards.push_back(std::move(card));
        }
        return result;
    }

    std::string groupOf(const std::string& title)
    {
        constexpr std::string_view STD = "std::";
        std::string name = trim(title);
        if (name.size() > STD.size() && name.starts_with(STD))
            name.erase(0, STD.size());
        std::size_t end = std::min<std::size_t>(1, name.size());
        while (end < name.size() && (static_cast<unsigned char>(name[end]) & 0xC0) == 0x80) // the rest of a letter such as "č"
            ++end;
        return foldCase(name.substr(0, end)) + "IMPORTMG";
    }

    std::string withNames(const std::string& content, const std::map<std::string, Target>& targets)
    {
        struct Token
        {
            std::size_t begin = 0, end = 0;
            std::string label, id;
        };
        std::vector<Token> tokens;
        for (std::size_t close = content.find("]]"); close != std::string::npos; close = content.find("]]", close + 2))
        {
            const std::string_view before = std::string_view(content).substr(0, close);
            const auto open = before.rfind("[[");
            if (open == std::string_view::npos)
                continue;
            const std::string_view inside = before.substr(open + 2);
            if (inside.size() < ID || inside.find_first_of("]\r\n") != std::string_view::npos)
                continue;
            const std::string_view id = inside.substr(inside.size() - ID), label = inside.substr(0, inside.size() - ID);
            if (id.find_first_not_of("0123456789") == std::string_view::npos && (label.empty() || label.back() == ' ' || label.back() == '\t'))
                tokens.push_back({open, close + 2, trim(label), std::string(id)});
        }
        // What stands in code is no link. The parser tells, and it shall not stumble over the signs in a label.
        std::string probe = content;
        for (const auto& token : tokens)
            probe.replace(token.begin, token.end - token.begin, "[[note]]" + std::string(token.end - token.begin - 8, 'x'));
        std::set<std::size_t> links;
        for (const auto& link : scanWikiLinks(probe))
            links.insert(link.begin);

        std::string result = content;
        for (auto token = tokens.rbegin(); token != tokens.rend(); ++token)
        {
            if (!links.contains(token->begin))
                continue;
            const auto known = targets.find(token->id);
            std::string written;
            if (known != targets.end())
            {
                const auto& [title, uuid, isUnique] = known->second;
                const std::string target = isUnique ? targetOfName(title) : std::string();
                written = formatWikiLink(target.empty() ? uuid : target);
                if (!token->label.empty() && foldCase(token->label) != foldCase(title))
                    written += " (" + token->label + ")";
            }
            else if (const std::string target = targetOfName(token->label); !target.empty())
                written = formatWikiLink(target) + " (" + token->id + ")";
            else
                continue;
            result.replace(token->begin, token->end - token->begin, written);
        }
        return result;
    }

    Outcome look(Store& store, const Cards& all)
    {
        Outcome outcome;
        const auto before = notesOfCards(store);
        std::set<std::string> groups;
        for (const auto& card : all.cards)
        {
            if (before.contains(card.id))
            {
                ++outcome.there;
                continue;
            }
            ++outcome.made;
            groups.insert(groupOf(nameOf(card)));
            auto same = store.database().query("SELECT 1 FROM note n WHERE n.deleted_at IS NULL AND (n.title_key = ?1 OR EXISTS (SELECT 1 FROM note_alias a WHERE a.note_id = n.id AND a.key = ?1)) LIMIT 1", foldCase(nameOf(card)));
            if (same.step())
                outcome.twice.push_back(nameOf(card));
        }
        outcome.groups = static_cast<int>(groups.size());
        std::ranges::sort(outcome.twice, {}, [](const std::string& name) { return searchKey(name); });
        return outcome;
    }

    Outcome bring(Store& store, Id below, const Cards& all)
    {
        Transaction transaction(store.database());
        const auto target = store.info(below);
        if (!target || target->deleted)
            throw ModelError("The note does not exist.");
        if (target->isProtected)
            throw ModelError("The note '" + target->title + "' is protected, so nothing can be put below it.");
        Outcome outcome = look(store, all);
        outcome.groups = 0;

        const auto before = notesOfCards(store);
        std::map<std::string, Target> targets; // by the identifier of the card
        for (const auto& [card, note] : before)
            if (const auto info = store.info(note))
                targets[card] = {info->title, info->uuid};
        std::map<std::string, std::vector<const Card*>> groups;
        for (const auto& card : all.cards)
            if (!before.contains(card.id))
                groups[groupOf(nameOf(card))].push_back(&card);

        // All notes are there before the first text, so that no link waits for one.
        std::vector<std::pair<const Card*, Id>> made;
        for (auto& [name, cards] : groups)
        {
            Id group = 0;
            for (const auto& child : store.children(target->treeId, below))
                if (child.title == name && !child.isProtected)
                    group = child.id;
            if (group == 0)
            {
                group = store.createNote(target->treeId, below, name).id;
                ++outcome.groups;
            }
            std::ranges::sort(cards, {}, [](const Card* card) { return std::pair(searchKey(nameOf(*card)), card->id); });
            for (const Card* card : cards)
            {
                const Note note = store.createNote(target->treeId, group, nameOf(*card));
                made.emplace_back(card, note.id);
                targets[card->id] = {note.title, note.uuid};
            }
        }

        Sources sources(store);
        std::map<std::string, Id> known;
        const auto present = sources.all();
        for (const auto& [id, source] : all.sources)
        {
            const bool isUsed = std::ranges::any_of(made, [&](const auto& each) { return std::ranges::any_of(each.first->places, [&](const Card::Place& place) { return place.source == id; }); });
            if (!isUsed)
                continue;
            const auto same = std::ranges::find_if(present, [&](const Source& each) { return each.title == trim(source.title) && each.kind == source.kind && each.author == trim(source.author) && each.url == trim(source.url); });
            known[id] = same != present.end() ? same->id : sources.save(source);
        }

        // Aliases first: they are names, too, and decide which ones are unique.
        for (const auto& [card, note] : made)
            for (const auto& alias : card->aliases)
                (void)store.addAlias(note, alias);
        for (auto& [card, to] : targets)
        {
            const auto meant = store.resolveLink(targetOfName(to.title));
            to.isUnique = meant.size() == 1 && meant.front().uuid == to.uuid;
        }
        for (const auto& [card, note] : made)
        {
            // A link by a name that others have, too, even in other letters, never means the note in which it stands.
            Target& own = targets.at(card->id);
            const bool isUnique = own.isUnique;
            const auto meant = store.resolveLink(targetOfName(own.title), note);
            own.isUnique = isUnique && meant.size() == 1 && meant.front().id == note;
            store.setContent(note, withNames(card->content, targets));
            own.isUnique = isUnique;
            for (const auto& tag : card->tags)
                store.addTag(note, tag);
            store.setProperty(note, ID_PROPERTY, card->id);
            if (!trim(card->disambiguation).empty())
                store.setProperty(note, "disambiguation", trim(card->disambiguation));
            std::set<std::tuple<std::string, std::string, std::string>> places;
            for (const auto& place : card->places)
            {
                if (!known.contains(place.source))
                    throw ModelError("The card '" + card->title + "' refers to a source that is not in the export.");
                if (!places.emplace(place.source, trim(place.page), trim(place.chapter)).second)
                    continue;
                Citation citation;
                citation.noteId = note;
                citation.source.id = known.at(place.source);
                citation.page = place.page;
                citation.chapter = place.chapter;
                (void)sources.cite(citation);
            }
        }
        // At last, because all of the above changes the time.
        for (const auto& [card, note] : made)
            if (card->createdAt > 0)
                store.database().run("UPDATE note SET created_at = ?, updated_at = ? WHERE id = ?", card->createdAt, std::max(card->createdAt, card->updatedAt), note);
        transaction.commit();
        return outcome;
    }
}
