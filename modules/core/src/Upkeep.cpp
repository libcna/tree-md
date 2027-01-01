#include "treemd/core/Upkeep.hpp"

#include <algorithm>
#include <map>
#include <set>

#include "treemd/core/Markdown.hpp"
#include "treemd/core/utils/Utils.hpp"

namespace treemd::core
{
    using namespace treemd::core::utils;
    namespace
    {
        std::vector<NoteInfo> allNotes(Store& store)
        {
            std::vector<NoteInfo> notes;
            for (const auto& tree : store.trees())
                for (auto& note : store.treeNotes(tree.id))
                    notes.push_back(std::move(note));
            return notes;
        }

        bool isWordByte(char c) { return static_cast<unsigned char>(c) >= 0x80 || c == '_' || (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

        /// "%20" for a blank and so on, as addresses of attachments may be written.
        std::string withoutBlanks(const std::string& name)
        {
            std::string text;
            for (const char c : name)
                text += c == ' ' ? "%20" : std::string(1, c);
            return text;
        }

        std::string lineAt(std::string_view text, std::size_t at)
        {
            const auto before = text.rfind('\n', at);
            std::size_t begin = at == 0 || before == std::string_view::npos ? 0 : before + 1;
            const auto end = text.find('\n', at);
            std::string line(text.substr(begin, end == std::string_view::npos ? std::string_view::npos : end - begin));
            if (at - begin > 60) // a long paragraph: from a little before the place
            {
                std::size_t from = at - begin - 40;
                while (from < line.size() && (static_cast<unsigned char>(line[from]) & 0xC0) == 0x80)
                    ++from;
                line = "…" + line.substr(from);
            }
            return line;
        }
    }

    LinkReport checkLinks(Vault& vault)
    {
        Store& store = vault.store();
        LinkReport report;
        std::map<Id, NoteInfo> notes;
        for (auto& note : allNotes(store))
            notes.emplace(note.id, std::move(note));

        std::set<Id> linked;
        for (const auto& [source, target] : store.noteLinks())
            if (source != target)
            {
                linked.insert(source);
                linked.insert(target);
            }
        std::map<std::string, bool> isBroken; // each is looked up once
        auto links = store.database().query("SELECT DISTINCT source_id, target FROM link ORDER BY source_id, target");
        while (links.step())
        {
            const Id source = links.integer(0);
            const std::string target = links.text(1);
            const auto note = notes.find(source);
            if (note == notes.end())
                continue; // in the trash
            auto known = isBroken.find(target);
            if (known == isBroken.end())
                known = isBroken.emplace(target, store.resolveLink(target).empty()).first;
            if (known->second)
                report.broken.push_back({note->second, target});
        }
        // Headings that are not there. An encrypted note, whose headings may not be known, is not looked at.
        std::map<Id, std::vector<md::Heading>> headings;
        auto texts = store.database().query("SELECT id, content FROM note WHERE deleted_at IS NULL AND content LIKE '%[[%#%]]%'");
        while (texts.step())
        {
            const Id source = texts.integer(0);
            std::set<std::string> told;
            for (const auto& link : store.linksIn(source, texts.text(1)))
            {
                const auto [name, heading] = store.readLink(link.target);
                const auto targets = heading.empty() ? std::vector<NoteInfo>() : store.resolveLink(link.target, source);
                if (targets.size() != 1 || targets.front().isEncrypted)
                    continue;
                auto known = headings.find(targets.front().id);
                if (known == headings.end())
                    known = headings.emplace(targets.front().id, md::outline(md::parse(store.note(targets.front().id)->content))).first;
                if (!md::findHeading(known->second, heading) && told.insert(link.target).second)
                    report.broken.push_back({notes.at(source), shownTarget(isUuid(name) ? targets.front().title : name, heading)});
            }
        }
        for (const auto& [id, note] : notes)
            if (!linked.contains(id) && !note.isEncrypted)
                report.alone.push_back(note);

        for (const auto& [id, note] : notes)
        {
            const auto attachments = store.attachments(id);
            if (attachments.empty())
                continue;
            const std::string text = note.isEncrypted ? std::string() : store.note(id)->content;
            for (const auto& attachment : attachments)
            {
                std::error_code error;
                const bool missing = !std::filesystem::exists(vault.attachmentFile(attachment), error);
                const bool mentioned = note.isEncrypted || text.find(attachment.fileName) != std::string::npos || text.find(withoutBlanks(attachment.fileName)) != std::string::npos;
                if (missing || !mentioned)
                    report.attachments.push_back({note, attachment, missing});
            }
        }
        const auto byTitle = [](const NoteInfo& a, const NoteInfo& b) { return searchKey(a.title) < searchKey(b.title); };
        std::ranges::stable_sort(report.broken, [&](const auto& a, const auto& b) { return byTitle(a.source, b.source); });
        std::ranges::stable_sort(report.alone, byTitle);
        std::ranges::stable_sort(report.attachments, [&](const auto& a, const auto& b) { return byTitle(a.note, b.note); });
        return report;
    }

    std::vector<TextPlace> findAll(std::string_view text, const ReplaceOptions& options)
    {
        std::vector<TextPlace> places;
        if (options.wanted.empty())
            return places;
        const auto fits = [&](std::size_t at, std::size_t length) {
            return !options.wholeWords || ((at == 0 || !isWordByte(text[at - 1]) || !isWordByte(text[at])) &&
                                           (at + length >= text.size() || !isWordByte(text[at + length]) || !isWordByte(text[at + length - 1])));
        };
        if (options.matchCase)
        {
            for (std::size_t at = text.find(options.wanted); at != std::string_view::npos;)
            {
                const bool found = fits(at, options.wanted.size());
                if (found)
                    places.push_back({at, options.wanted.size()});
                at = text.find(options.wanted, at + (found ? options.wanted.size() : 1));
            }
            return places;
        }
        // Letter by letter: the lower case of a letter may have another number of bytes.
        const std::string wanted = foldCase(options.wanted);
        for (std::size_t at = 0; at < text.size();)
        {
            std::size_t end = at, matched = 0;
            while (end < text.size() && matched < wanted.size())
            {
                // Most letters are of ASCII, and most do not fit: without a string for each it takes a third of the time.
                if (const char c = text[end]; static_cast<unsigned char>(c) < 0x80)
                {
                    if (wanted[matched] != (c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c))
                        break;
                    ++matched;
                    ++end;
                    continue;
                }
                const auto length = static_cast<std::size_t>(utf8Length(text, end));
                const std::string letter = foldCase(text.substr(end, length));
                if (wanted.compare(matched, letter.size(), letter) != 0)
                    break;
                matched += letter.size();
                end += length;
            }
            if (matched == wanted.size() && fits(at, end - at))
            {
                places.push_back({at, end - at});
                at = end;
            }
            else
                at += static_cast<std::size_t>(utf8Length(text, at));
        }
        return places;
    }

    std::string replaceAll(std::string_view text, const ReplaceOptions& options)
    {
        std::string result;
        std::size_t from = 0;
        for (const auto& place : findAll(text, options))
        {
            result += text.substr(from, place.at - from);
            result += options.replacement;
            from = place.at + place.length;
        }
        result += text.substr(from);
        return result;
    }

    ReplacePlan planReplace(Store& store, const ReplaceOptions& options)
    {
        ReplacePlan plan;
        // All texts at once: a question for each note takes much longer.
        auto notes = store.database().query("SELECT n.id, n.secret IS NOT NULL, n.protected != 0, n.content FROM note n JOIN tree t ON t.id = n.tree_id "
                                            "WHERE n.deleted_at IS NULL AND (?1 = 0 OR n.tree_id = ?1) ORDER BY t.position, t.id, n.parent_id, n.position, n.id", options.treeId);
        while (notes.step())
        {
            if (notes.flag(1))
            {
                ++plan.encrypted;
                continue;
            }
            const std::string text = notes.text(3);
            const auto places = findAll(text, options);
            if (places.empty())
                continue;
            if (notes.flag(2))
            {
                ++plan.isProtected;
                continue;
            }
            const std::string line = lineAt(text, places.front().at);
            plan.hits.push_back({*store.info(notes.integer(0)), static_cast<int>(places.size()), line, replaceAll(line, options)});
        }
        return plan;
    }

    int applyReplace(Store& store, const ReplaceOptions& options, const std::vector<Id>& notes)
    {
        int count = 0;
        Transaction transaction(store.database());
        for (const Id id : notes)
        {
            const auto note = store.note(id);
            if (!note || note->isEncrypted)
                continue;
            const auto places = findAll(note->content, options);
            if (places.empty())
                continue;
            store.keepVersion(id);
            store.setContent(id, replaceAll(note->content, options));
            count += static_cast<int>(places.size());
        }
        transaction.commit();
        return count;
    }
}
