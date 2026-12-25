#include "core/WikiLink.hpp"

#include <cstdint>

#include <md4c.h>

#include "core/Util.hpp"

namespace treemd
{
    namespace
    {
        /// Notes where in the text the parser shows something of a link.
        struct Finder
        {
            std::string_view text;
            bool waiting = false;            ///< inside of a link whose first letters have not come yet
            std::vector<std::size_t> places; ///< of a letter inside of each link
        };
    }

    bool WikiLink::byUuid() const { return isUuid(linkReadings(target).front().note); }

    std::vector<LinkReading> linkReadings(std::string_view target)
    {
        constexpr std::size_t UUID = 36;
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

    std::vector<WikiLink> scanWikiLinks(std::string_view text)
    {
        Finder finder{text, false, {}};
        MD_PARSER parser{};
        parser.flags = MD_DIALECT_GITHUB | MD_FLAG_WIKILINKS; // those of md::parse()
        parser.enter_block = [](MD_BLOCKTYPE, void*, void*) { return 0; };
        parser.leave_block = [](MD_BLOCKTYPE, void*, void*) { return 0; };
        parser.enter_span = [](MD_SPANTYPE type, void*, void* user) {
            if (type == MD_SPAN_WIKILINK)
                static_cast<Finder*>(user)->waiting = true;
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
                found.places.push_back(address - begin);
                found.waiting = false;
            }
            return 0;
        };
        md_parse(text.data(), static_cast<MD_SIZE>(text.size()), &parser, &finder);

        std::vector<WikiLink> links;
        for (const std::size_t place : finder.places)
        {
            const auto begin = text.rfind("[[", place);
            const auto end = text.find("]]", place);
            if (begin == std::string_view::npos || end == std::string_view::npos)
                continue;
            const std::string_view content = text.substr(begin + 2, end - begin - 2);
            WikiLink link;
            link.begin = begin;
            link.end = end + 2;
            const auto bar = content.find('|');
            // Inside of a table the bar is written as "\|".
            const bool escaped = bar != std::string_view::npos && bar > 0 && content[bar - 1] == '\\';
            link.target = trim(content.substr(0, escaped ? bar - 1 : bar));
            if (bar != std::string_view::npos)
                link.label = trim(content.substr(bar + 1));
            if (!link.target.empty())
                links.push_back(std::move(link));
        }
        return links;
    }

    std::optional<TypedLink> linkBeingTyped(const std::string& text, std::size_t caret)
    {
        const auto lineStart = caret == 0 ? std::string::npos : text.rfind('\n', caret - 1);
        const std::size_t from = lineStart == std::string::npos ? 0 : lineStart + 1;
        const std::string line = text.substr(from, caret - from);
        const auto open = line.rfind("[[");
        if (open == std::string::npos)
            return std::nullopt;
        TypedLink link;
        link.begin = from + open + 2;
        link.query = line.substr(open + 2);
        link.embed = open > 0 && line[open - 1] == '!';
        if (link.query.find_first_of("]|[") != std::string::npos)
            return std::nullopt;
        // Would a link be one at this place? The parser knows what is code.
        const std::size_t begin = from + open;
        std::string probe = text;
        probe.replace(link.embed ? begin - 1 : begin, caret - (link.embed ? begin - 1 : begin), "[[x]]");
        for (const auto& found : scanWikiLinks(probe))
            if (found.begin == (link.embed ? begin - 1 : begin))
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

    int retargetWikiLinks(std::string& markdown, const std::function<std::optional<std::string>(const std::string&)>& change)
    {
        const auto links = scanWikiLinks(markdown);
        int changed = 0;
        // From the back, so that the places of the links before stay true.
        for (auto link = links.rbegin(); link != links.rend(); ++link)
        {
            const auto to = change(link->target);
            if (!to || *to == link->target)
                continue;
            std::string written = formatWikiLink(*to, link->label);
            if (const auto bar = written.find('|'); bar != std::string::npos && markdown.substr(link->begin, link->end - link->begin).find("\\|") != std::string::npos)
                written.insert(bar, 1, '\\'); // it stands in a table
            markdown.replace(link->begin, link->end - link->begin, written);
            ++changed;
        }
        return changed;
    }

    int retargetWikiLinks(std::string& markdown, std::string_view from, std::string_view to)
    {
        return retargetWikiLinks(markdown, [wanted = foldCase(from), to](const std::string& target) { return foldCase(target) == wanted ? std::optional<std::string>(to) : std::nullopt; });
    }
}
