#include "core/WikiLink.hpp"

#include "core/Util.hpp"

namespace treemd
{
    namespace
    {
        /// If a fence of a code block starts at @p at, which is the start of a line: its character and length.
        bool fenceAt(std::string_view text, std::size_t at, char& character, std::size_t& length)
        {
            std::size_t i = at;
            for (int indent = 0; indent < 3 && i < text.size() && text[i] == ' '; ++indent)
                ++i;
            if (i >= text.size() || (text[i] != '`' && text[i] != '~'))
                return false;
            character = text[i];
            const std::size_t first = i;
            while (i < text.size() && text[i] == character)
                ++i;
            length = i - first;
            return length >= 3;
        }

        std::size_t lineEnd(std::string_view text, std::size_t at)
        {
            const auto end = text.find('\n', at);
            return end == std::string_view::npos ? text.size() : end;
        }
    }

    bool WikiLink::byUuid() const { return isUuid(target); }

    std::vector<WikiLink> scanWikiLinks(std::string_view text)
    {
        std::vector<WikiLink> links;
        bool lineStart = true;
        for (std::size_t at = 0; at < text.size();)
        {
            if (lineStart)
            {
                lineStart = false;
                char character = 0;
                std::size_t length = 0;
                if (fenceAt(text, at, character, length))
                {
                    // Skip to the line behind the closing fence, or to the end of the text.
                    std::size_t line = lineEnd(text, at);
                    while (line < text.size())
                    {
                        const std::size_t next = line + 1;
                        char closing = 0;
                        std::size_t closingLength = 0;
                        line = lineEnd(text, next);
                        if (fenceAt(text, next, closing, closingLength) && closing == character && closingLength >= length)
                            break;
                    }
                    at = line < text.size() ? line + 1 : text.size();
                    lineStart = true;
                    continue;
                }
            }
            const char c = text[at];
            if (c == '\n')
            {
                lineStart = true;
                ++at;
            }
            else if (c == '\\')
                at += at + 1 < text.size() && text[at + 1] != '\n' ? 2 : 1; // an escaped character is no syntax
            else if (c == '`')
            {
                // A code span ends at a run of as many backticks, within the paragraph.
                std::size_t run = at;
                while (run < text.size() && text[run] == '`')
                    ++run;
                const std::size_t length = run - at;
                const auto paragraphEnd = text.find("\n\n", run);
                const std::size_t limit = paragraphEnd == std::string_view::npos ? text.size() : paragraphEnd;
                std::size_t close = run;
                bool closed = false;
                while (close < limit)
                {
                    if (text[close] != '`')
                    {
                        ++close;
                        continue;
                    }
                    std::size_t closeEnd = close;
                    while (closeEnd < limit && text[closeEnd] == '`')
                        ++closeEnd;
                    if (closeEnd - close == length)
                    {
                        closed = true;
                        close = closeEnd;
                        break;
                    }
                    close = closeEnd;
                }
                at = closed ? close : run;
            }
            else if (c == '[' && at + 1 < text.size() && text[at + 1] == '[')
            {
                const std::size_t contentStart = at + 2;
                const std::size_t end = lineEnd(text, contentStart);
                const auto close = text.substr(0, end).find("]]", contentStart);
                const std::string_view content = close == std::string_view::npos ? std::string_view() : text.substr(contentStart, close - contentStart);
                if (close == std::string_view::npos || content.find('[') != std::string_view::npos)
                {
                    at += 2;
                    continue;
                }
                WikiLink link;
                const auto bar = content.find('|');
                // Inside of a table the bar is written as "\|".
                const bool escaped = bar != std::string_view::npos && bar > 0 && content[bar - 1] == '\\';
                link.target = trim(content.substr(0, escaped ? bar - 1 : bar));
                if (bar != std::string_view::npos)
                    link.label = trim(content.substr(bar + 1));
                if (!link.target.empty() && link.target.size() <= MAX_LINK_TARGET)
                {
                    link.embed = at > 0 && text[at - 1] == '!' && (at < 2 || text[at - 2] != '\\');
                    link.begin = link.embed ? at - 1 : at;
                    link.end = close + 2;
                    links.push_back(std::move(link));
                }
                at = close + 2;
            }
            else
                ++at;
        }
        return links;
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

    int retargetWikiLinks(std::string& markdown, std::string_view from, std::string_view to)
    {
        const std::string wanted = foldCase(from);
        const auto links = scanWikiLinks(markdown);
        int changed = 0;
        // From the back, so that the places of the links before stay true.
        for (auto link = links.rbegin(); link != links.rend(); ++link)
        {
            if (link->embed || link->byUuid() || foldCase(link->target) != wanted)
                continue;
            std::string written = formatWikiLink(to, link->label);
            if (const auto bar = written.find('|'); bar != std::string::npos && markdown.substr(link->begin, link->end - link->begin).find("\\|") != std::string::npos)
                written.insert(bar, 1, '\\'); // it stands in a table
            markdown.replace(link->begin, link->end - link->begin, written);
            ++changed;
        }
        return changed;
    }
}
