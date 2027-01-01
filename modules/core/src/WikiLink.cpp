#include "treemd/core/WikiLink.hpp"

#include <algorithm>
#include <cstdint>

#include <md4c.h>

#include "treemd/core/Markdown.hpp"
#include "treemd/core/utils/Utils.hpp"

namespace treemd::core
{
    using namespace treemd::core::utils;
    namespace
    {
        /// Notes where in the text the parser shows something of a link, and what it takes for its target.
        struct Finder
        {
            std::string_view text;
            bool waiting = false; ///< inside of a link whose first letters have not come yet
            std::string target;   ///< of this link
            std::vector<std::pair<std::size_t, std::string>> places; ///< of a letter inside of each link
        };

        std::vector<std::pair<std::size_t, std::string>> placesInLinks(std::string_view text)
        {
            Finder finder{text, false, {}, {}};
            MD_PARSER parser{};
            parser.flags = MD_DIALECT_GITHUB | MD_FLAG_WIKILINKS; // those of md::parse()
            parser.enter_block = [](MD_BLOCKTYPE, void*, void*) { return 0; };
            parser.leave_block = [](MD_BLOCKTYPE, void*, void*) { return 0; };
            parser.enter_span = [](MD_SPANTYPE type, void* detail, void* user) {
                if (type == MD_SPAN_WIKILINK)
                {
                    const MD_ATTRIBUTE& target = static_cast<MD_SPAN_WIKILINK_DETAIL*>(detail)->target;
                    static_cast<Finder*>(user)->waiting = true;
                    static_cast<Finder*>(user)->target.assign(target.text != nullptr ? target.text : "", target.text != nullptr ? target.size : 0);
                }
                return 0;
            };
            parser.leave_span = [](MD_SPANTYPE type, void*, void* user) {
                if (type == MD_SPAN_WIKILINK)
                    static_cast<Finder*>(user)->waiting = false;
                return 0;
            };
            parser.text = [](MD_TEXTTYPE, const MD_CHAR* letters, MD_SIZE, void* user) {
                // The parser hands out pieces of the text itself, so their address tells where they stand.
                auto& found = *static_cast<Finder*>(user);
                const auto address = reinterpret_cast<std::uintptr_t>(letters), begin = reinterpret_cast<std::uintptr_t>(found.text.data());
                if (found.waiting && address >= begin && address < begin + found.text.size())
                {
                    found.places.emplace_back(address - begin, found.target);
                    found.waiting = false;
                }
                return 0;
            };
            md_parse(text.data(), static_cast<MD_SIZE>(text.size()), &parser, &finder);
            return std::move(finder.places);
        }
    }

    std::string WikiLink::text() const { return !label.empty() ? label : isRawTarget(target) ? nameInRaw(target) : target; }

    std::string rawTarget(std::string_view name) { return "[[" + std::string(name) + "]]"; }
    bool isRawTarget(std::string_view target) { return target.size() > 4 && target.starts_with("[[") && target.ends_with("]]"); }
    std::string nameInRaw(std::string_view target) { return trim(target.substr(2, target.size() - 4)); }

    std::optional<std::string> withoutRawLinks(std::string_view text)
    {
        constexpr std::string_view OPEN = "[[[[", CLOSE = "]]]]";
        std::vector<std::pair<std::size_t, std::size_t>> names; // where what is to be hidden begins and ends
        for (std::size_t open = text.find(OPEN); open != std::string_view::npos;)
        {
            const auto lineEnd = std::min(text.find('\n', open), text.size());
            const std::size_t inside = open + OPEN.size();
            const auto close = text.substr(0, lineEnd).find(CLOSE, inside);
            if (close == std::string_view::npos)
            {
                open = text.find(OPEN, lineEnd);
                continue;
            }
            // Further brackets belong to the name, at its begin as at its end.
            const std::size_t letters = std::min(text.find_first_not_of('[', inside), text.size()), end = std::min(text.find_first_not_of(']', close), text.size());
            if (const auto next = text.substr(0, close).find(OPEN, letters); next != std::string_view::npos)
            {
                open = next;
                continue;
            }
            const std::string_view name = text.substr(inside, end - CLOSE.size() - inside);
            // The parser has to take what is left for the target of a link. A code span may begin or end at a "`".
            if (!trim(name).empty() && name.size() + 4 <= MAX_LINK_TARGET && name.find_first_of("`\r") == std::string_view::npos && !isUuid(trim(name)))
                names.emplace_back(open + 2, end - 2);
            open = text.find(OPEN, end);
        }
        // Only the parser knows whether it is a link there, or a part of an address or of code, which has to stay as it is.
        while (!names.empty())
        {
            std::string plain(text);
            for (const auto& [begin, end] : names)
                std::fill(plain.begin() + static_cast<std::ptrdiff_t>(begin), plain.begin() + static_cast<std::ptrdiff_t>(end), 'x');
            auto places = placesInLinks(plain);
            std::ranges::sort(places);
            const auto isNone = [&places](const auto& name) {
                const auto place = std::ranges::lower_bound(places, name.first, {}, &std::pair<std::size_t, std::string>::first);
                return place == places.end() || place->first >= name.second;
            };
            if (std::erase_if(names, isNone) == 0)
                return plain;
        }
        return std::nullopt;
    }

    bool WikiLink::byUuid() const { return isUuid(linkReadings(target).front().note); }

    std::vector<LinkReading> linkReadings(std::string_view target)
    {
        constexpr std::size_t UUID = 36;
        if (isRawTarget(target))
            return {{nameInRaw(target), {}}};
        const std::string text = trim(target);
        if (text.size() > UUID + 1 && text[UUID] == '#' && isUuid(text.substr(0, UUID)))
            return {{text.substr(0, UUID), trim(std::string_view(text).substr(UUID + 1))}};
        std::vector<LinkReading> readings{{text, {}}};
        const auto isBlank = [](char c) { return c == ' ' || c == '\t'; };
        for (std::size_t at = text.rfind('#'); at != std::string::npos; at = at == 0 ? std::string::npos : text.rfind('#', at - 1))
            if (at + 1 < text.size() && text[at + 1] != '#' && !isBlank(text[at + 1]) && (at == 0 || !isBlank(text[at - 1])))
                readings.push_back({text.substr(0, at), text.substr(at + 1)});
        return readings;
    }

    std::string linkTarget(std::string_view note, std::string_view heading) { return std::string(note) + (heading.empty() ? "" : "#") + std::string(heading); }

    bool looksLikeFile(std::string_view target)
    {
        constexpr std::size_t LONGEST = 5; // "jpeg", "xhtml"
        if (readFileOfNote(target))
            return true;
        if (linkReadings(target).size() > 1)
            return false;
        const auto dot = target.rfind('.');
        if (dot == std::string_view::npos || dot == 0 || dot + 1 == target.size() || target.size() - dot - 1 > LONGEST)
            return false;
        const std::string_view extension = target.substr(dot + 1);
        const auto isLetter = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); };
        return std::ranges::all_of(extension, [&](char c) { return isLetter(c) || (c >= '0' && c <= '9'); }) && std::ranges::any_of(extension, isLetter);
    }

    std::string fileOfNote(std::string_view uuid, std::string_view fileName) { return std::string(uuid) + "/" + std::string(fileName); }

    std::optional<std::pair<std::string, std::string>> readFileOfNote(std::string_view target)
    {
        const auto slash = target.find('/');
        if (slash == std::string_view::npos || slash + 1 == target.size() || !isUuid(target.substr(0, slash)))
            return std::nullopt;
        return std::pair(std::string(target.substr(0, slash)), std::string(target.substr(slash + 1)));
    }

    std::string linkableHeading(std::string_view text)
    {
        std::string out;
        for (const char c : text)
        {
            const bool isBlank = c == '[' || c == ']' || c == '|' || c == '\\' || static_cast<unsigned char>(c) <= ' ';
            if (!isBlank)
                out += c;
            else if (!out.empty() && out.back() != ' ')
                out += ' ';
        }
        out.erase(0, out.find_first_not_of("# "));
        return trim(out);
    }

    std::string shownTarget(std::string_view note, std::string_view heading) { return std::string(note) + (note.empty() || heading.empty() ? "" : " › ") + std::string(heading); }

    std::vector<WikiLink> scanWikiLinks(std::string_view markdown)
    {
        const auto plain = withoutRawLinks(markdown);
        const std::string_view text = plain ? std::string_view(*plain) : markdown;
        std::vector<WikiLink> links;
        // The parser says what the target is, as it reads signs behind a backslash, and entities where something is embedded.
        const auto add = [&](std::size_t begin, std::size_t end, bool embed, std::string_view target) {
            // A name may have brackets that belong together: "[[a[1]]]".
            while (!embed && begin != std::string_view::npos && end != std::string_view::npos && end > begin + 2 && std::ranges::count(text.substr(begin + 2, end - begin - 2), ']') < std::ranges::count(target, ']'))
                end = text.find("]]", end + 1);
            if (begin == std::string_view::npos || end == std::string_view::npos || trim(text.substr(begin + 2, end - begin - 2)).empty())
                return;
            const std::string_view content = markdown.substr(begin + 2, end - begin - 2);
            WikiLink link;
            link.begin = begin;
            link.end = end + 2;
            link.embed = embed;
            if (plain && content != text.substr(begin + 2, end - begin - 2))
            {
                link.target = rawTarget(nameInRaw(content));
                links.push_back(std::move(link));
                return;
            }
            const auto bar = content.find('|');
            link.target = trim(target.substr(0, target.find('|')));
            if (bar != std::string_view::npos)
                link.label = trim(content.substr(bar + 1));
            if (!link.target.empty())
                links.push_back(std::move(link));
        };
        for (const auto& [place, target] : placesInLinks(text))
            add(text.rfind("[[", place), text.find("]]", place), false, target);
        const auto linked = static_cast<std::ptrdiff_t>(links.size());
        for (const auto& [place, target] : md::placesOfTargets(markdown, "![[", "", [](const md::Span& span) { return span.kind == md::SpanKind::WikiLink && span.embed; }))
        {
            // The bracket of "\]" is a sign of the name.
            const auto isEscaped = [text](std::size_t at) {
                std::size_t signs = 0;
                while (signs < at && text[at - signs - 1] == '\\')
                    ++signs;
                return signs % 2 == 1;
            };
            std::size_t end = text.find("]]", place);
            while (end != std::string_view::npos && isEscaped(end))
                end = text.find("]]", end + 1);
            add(place + 1, end, true, target);
        }
        std::ranges::inplace_merge(links, links.begin() + linked, {}, &WikiLink::begin);
        return links;
    }

    std::optional<TypedLink> linkBeingTyped(const std::string& text, std::size_t caret)
    {
        const auto lineStart = caret == 0 ? std::string::npos : text.rfind('\n', caret - 1);
        const std::size_t from = lineStart == std::string::npos ? 0 : lineStart + 1;
        const std::string line = text.substr(from, caret - from);
        auto open = line.rfind("[[");
        if (open == std::string::npos)
            return std::nullopt;
        TypedLink link;
        // Four brackets begin a raw link, and more of them are the first signs of the name.
        if (auto four = line.rfind("[[[["); four != std::string::npos && line.find("]]]]", four) == std::string::npos)
        {
            while (four > 0 && line[four - 1] == '[')
                --four;
            open = four;
            link.raw = true;
        }
        link.begin = from + open + 2;
        link.query = line.substr(open + (link.raw ? 4 : 2));
        link.embed = open > 0 && line[open - 1] == '!';
        if (link.raw ? link.embed || link.query.find('`') != std::string::npos : link.query.find_first_of("]|[") != std::string::npos)
            return std::nullopt;
        // Would a link be one at this place? The parser knows what is code.
        const std::size_t begin = from + open;
        std::string probe = text;
        probe.replace(link.embed ? begin - 1 : begin, caret - (link.embed ? begin - 1 : begin), "[[x]]");
        for (const auto& found : scanWikiLinks(probe))
            if (!found.embed && found.begin == (link.embed ? begin - 1 : begin))
                return link;
        return std::nullopt;
    }

    std::string formatWikiLink(std::string_view target, std::string_view label)
    {
        std::string out = "[[";
        out += target;
        if (!label.empty() && label != target)
        {
            out += '|';
            out += label;
        }
        out += "]]";
        return out;
    }

    bool isLinkableTitle(std::string_view title)
    {
        return !trim(title).empty() && title.size() <= MAX_LINK_TARGET && title.back() != '\\' && title.find_first_of("[]|\n\r") == std::string_view::npos && !isUuid(trim(title));
    }

    std::string targetOfName(std::string_view name)
    {
        // Signs of markdown can have a meaning before the brackets do, such as those of a tag of HTML.
        const auto isRead = [](const std::string& target) {
            const std::string link = formatWikiLink(target);
            const auto found = scanWikiLinks(link);
            return found.size() == 1 && found.front().begin == 0 && found.front().end == link.size() && found.front().target == target;
        };
        if (const std::string plain(name); isLinkableTitle(plain) && isRead(plain))
            return plain;
        const std::string raw = rawTarget(name);
        return isRead(raw) ? raw : std::string();
    }

    bool isReadInPlace(std::string_view target, std::string_view label)
    {
        const std::string text = "!" + formatWikiLink(target, label);
        const auto found = scanWikiLinks(text);
        return found.size() == 1 && found.front().embed && found.front().end == text.size() && found.front().target == target;
    }

    int retargetWikiLinks(std::string& markdown, const std::function<std::optional<std::string>(const WikiLink&)>& change)
    {
        const auto links = scanWikiLinks(markdown);
        int changed = 0;
        // From the back, so that the places of the links before stay true.
        for (auto link = links.rbegin(); link != links.rend(); ++link)
        {
            const auto to = change(*link);
            if (!to || *to == link->target)
                continue;
            std::string written = formatWikiLink(*to, link->label);
            if (const auto bar = written.find('|'); bar != std::string::npos && !isRawTarget(*to) && markdown.substr(link->begin, link->end - link->begin).find("\\|") != std::string::npos)
                written.insert(bar, 1, '\\'); // it stands in a table
            markdown.replace(link->begin, link->end - link->begin, written);
            ++changed;
        }
        return changed;
    }

    int retargetWikiLinks(std::string& markdown, std::string_view from, std::string_view to)
    {
        return retargetWikiLinks(markdown, [wanted = foldCase(from), to](const WikiLink& link) { return foldCase(link.target) == wanted ? std::optional<std::string>(to) : std::nullopt; });
    }
}
