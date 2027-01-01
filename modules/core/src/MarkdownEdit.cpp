#include "treemd/core/MarkdownEdit.hpp"

#include <algorithm>
#include <vector>

#include "treemd/core/utils/Utils.hpp"

namespace treemd::core::edit
{
    using namespace treemd::core::utils;
    namespace
    {
        constexpr std::string_view INDENT = "    ";

        int len(std::string_view text) { return static_cast<int>(text.size()); }

        int lineStart(std::string_view text, int at)
        {
            while (at > 0 && text[static_cast<std::size_t>(at - 1)] != '\n')
                --at;
            return at;
        }

        int lineEnd(std::string_view text, int at)
        {
            while (at < len(text) && text[static_cast<std::size_t>(at)] != '\n')
                ++at;
            return at;
        }

        bool isBlank(std::string_view line) { return line.find_first_not_of(" \t") == std::string_view::npos; }

        /// What a line starts with, apart from its text.
        struct Marker
        {
            enum class Kind
            {
                None,
                Bullet,
                Numbered,
                Task,
                Quote
            };
            Kind kind = Kind::None;
            int indent = 0;        ///< bytes of blanks before the marker
            int length = 0;        ///< bytes of the marker with the blank behind it, without the indent
            int heading = 0;       ///< the level if the line (behind a list marker, if any) is a heading
            int headingLength = 0; ///< bytes of "## "
            int number = 0;        ///< of a numbered item
            char character = '-';  ///< of a bullet, or the delimiter of a number
            bool checked = false;

            /// Where the text of the line begins.
            [[nodiscard]] int contentStart() const { return indent + length + headingLength; }
        };

        Marker parseMarker(std::string_view line)
        {
            Marker marker;
            std::size_t at = 0;
            while (at < line.size() && (line[at] == ' ' || line[at] == '\t'))
                ++at;
            marker.indent = static_cast<int>(at);
            const std::string_view rest = line.substr(at);
            const auto blankAt = [&rest](std::size_t index) { return index == rest.size() || rest[index] == ' '; };
            std::size_t used = 0;
            if (!rest.empty() && (rest[0] == '-' || rest[0] == '*' || rest[0] == '+') && rest.size() >= 2 && rest[1] == ' ')
            {
                marker.kind = Marker::Kind::Bullet;
                marker.character = rest[0];
                used = 2;
                if (rest.size() >= 5 && rest[2] == '[' && (rest[3] == ' ' || rest[3] == 'x' || rest[3] == 'X') && rest[4] == ']' && blankAt(5))
                {
                    marker.kind = Marker::Kind::Task;
                    marker.checked = rest[3] != ' ';
                    used = std::min<std::size_t>(6, rest.size());
                }
            }
            else if (!rest.empty() && rest[0] >= '0' && rest[0] <= '9')
            {
                std::size_t digits = 0;
                int number = 0;
                while (digits < rest.size() && digits < 9 && rest[digits] >= '0' && rest[digits] <= '9')
                    number = number * 10 + (rest[digits++] - '0');
                if (digits < rest.size() && (rest[digits] == '.' || rest[digits] == ')') && digits + 1 < rest.size() && rest[digits + 1] == ' ')
                {
                    marker.kind = Marker::Kind::Numbered;
                    marker.number = number;
                    marker.character = rest[digits];
                    used = digits + 2;
                }
            }
            else if (!rest.empty() && rest[0] == '>')
            {
                marker.kind = Marker::Kind::Quote;
                used = rest.size() >= 2 && rest[1] == ' ' ? 2 : 1;
            }
            marker.length = static_cast<int>(used);
            const std::string_view text = rest.substr(used);
            std::size_t hashes = 0;
            while (hashes < text.size() && text[hashes] == '#')
                ++hashes;
            if (hashes >= 1 && hashes <= 6 && (hashes == text.size() || text[hashes] == ' '))
            {
                marker.heading = static_cast<int>(hashes);
                marker.headingLength = static_cast<int>(std::min(hashes + 1, text.size()));
            }
            return marker;
        }

        /// The lines that a selection touches.
        struct Lines
        {
            int start = 0, end = 0; ///< of the block of whole lines, without the last line break
            std::vector<std::string_view> lines;
        };

        Lines linesOf(std::string_view text, int start, int end)
        {
            Lines result;
            // A selection that ends at the start of a line does not mean that line.
            if (end > start && text[static_cast<std::size_t>(end - 1)] == '\n')
                --end;
            result.start = lineStart(text, start);
            result.end = lineEnd(text, end);
            for (int at = result.start; at <= result.end;)
            {
                const int stop = lineEnd(text, at);
                result.lines.push_back(text.substr(static_cast<std::size_t>(at), static_cast<std::size_t>(stop - at)));
                at = stop + 1;
            }
            return result;
        }

        /// Replaces the lines by new ones and says where the selection is then.
        Change replaceLines(const Lines& old, const std::vector<std::string>& lines, int start, int end, const std::vector<int>& oldContent, const std::vector<int>& newContent)
        {
            Change change;
            change.start = old.start;
            change.end = old.end;
            change.replacement = join(lines, "\n");
            if (start == end)
            {
                // The caret stays at its letter; inside a marker it goes behind the new one.
                int lineStartOld = old.start, lineStartNew = old.start;
                for (std::size_t i = 0; i < old.lines.size(); ++i)
                {
                    const int lineLength = len(old.lines[i]);
                    if (start <= lineStartOld + lineLength)
                    {
                        const int offset = start - lineStartOld;
                        const int moved = offset < oldContent[i] ? newContent[i] : offset - oldContent[i] + newContent[i];
                        change.anchor = change.caret = lineStartNew + std::min(moved, len(lines[i]));
                        return change;
                    }
                    lineStartOld += lineLength + 1;
                    lineStartNew += len(lines[i]) + 1;
                }
                change.anchor = change.caret = old.start + len(change.replacement);
                return change;
            }
            change.anchor = old.start;
            change.caret = old.start + len(change.replacement);
            return change;
        }

        /// The line breaks that a block needs before it to stand on its own.
        std::string_view before(std::string_view text, int start)
        {
            if (start == 0)
                return "";
            if (text[static_cast<std::size_t>(start - 1)] != '\n')
                return "\n\n";
            return start >= 2 && text[static_cast<std::size_t>(start - 2)] != '\n' ? "\n" : "";
        }

        std::string_view after(std::string_view text, int end)
        {
            if (end == len(text))
                return "\n";
            if (text[static_cast<std::size_t>(end)] != '\n')
                return "\n\n";
            return end + 1 < len(text) && text[static_cast<std::size_t>(end + 1)] != '\n' ? "\n" : "";
        }

        int runBefore(std::string_view text, int at, char c)
        {
            int count = 0;
            while (at - count > 0 && text[static_cast<std::size_t>(at - count - 1)] == c)
                ++count;
            return count;
        }

        int runAfter(std::string_view text, int at, char c)
        {
            int count = 0;
            while (at + count < len(text) && text[static_cast<std::size_t>(at + count)] == c)
                ++count;
            return count;
        }

        /// Whether runs of @p run marker characters at both sides mean that the marker is there.
        bool marked(std::string_view marker, int run)
        {
            if (marker.size() >= 2)
                return run >= static_cast<int>(marker.size());
            if (marker == "*" || marker == "_")
                return run == 1 || run >= 3; // two are bold, not italic
            return run >= 1;
        }

        bool looksLikeAddress(std::string_view text) { return startsWith(text, "http://") || startsWith(text, "https://") || startsWith(text, "www.") || startsWith(text, "mailto:"); }
    }

    std::string apply(std::string_view text, const Change& change)
    {
        std::string result(text.substr(0, static_cast<std::size_t>(change.start)));
        result += change.replacement;
        result += text.substr(static_cast<std::size_t>(change.end));
        return result;
    }

    Change toggleInline(std::string_view text, int start, int end, std::string_view marker)
    {
        const int length = len(marker);
        const char c = marker.front();
        // Blanks at the ends of the selection stay outside: "** bold **" is not bold.
        while (start < end && (text[static_cast<std::size_t>(start)] == ' ' || text[static_cast<std::size_t>(start)] == '\n'))
            ++start;
        while (end > start && (text[static_cast<std::size_t>(end - 1)] == ' ' || text[static_cast<std::size_t>(end - 1)] == '\n'))
            --end;
        // So does the marker of a list, a quotation or a heading: "**- item**" is no item any more.
        if (start < end)
        {
            const int line = lineStart(text, start);
            const int content = line + parseMarker(text.substr(static_cast<std::size_t>(line), static_cast<std::size_t>(lineEnd(text, line) - line))).contentStart();
            if (start < content && content <= end)
                start = content;
        }
        const std::string_view selected = text.substr(static_cast<std::size_t>(start), static_cast<std::size_t>(end - start));

        // The markers are right outside of the selection (or around the caret): take them away.
        if (marked(marker, std::min(runBefore(text, start, c), runAfter(text, end, c))))
            return {start - length, end + length, std::string(selected), start - length, end - length};
        // The markers are the ends of the selection itself.
        if (len(selected) >= 2 * length && startsWith(selected, marker) && selected.substr(selected.size() - marker.size()) == marker &&
            marked(marker, std::min(runAfter(text, start, c), runBefore(text, end, c))))
            return {start, end, std::string(selected.substr(marker.size(), selected.size() - 2 * marker.size())), start, end - 2 * length};
        std::string replacement(marker);
        replacement += selected;
        replacement += marker;
        return {start, end, std::move(replacement), start + length, end + length};
    }

    Change toggleLines(std::string_view text, int start, int end, LineKind kind)
    {
        const Lines old = linesOf(text, start, end);
        const auto wanted = kind == LineKind::Bullet ? Marker::Kind::Bullet : kind == LineKind::Numbered ? Marker::Kind::Numbered : kind == LineKind::Task ? Marker::Kind::Task : Marker::Kind::Quote;
        std::vector<Marker> markers;
        for (const auto& line : old.lines)
            markers.push_back(parseMarker(line));
        const bool single = old.lines.size() == 1;
        // Blank lines between the others are left alone.
        const auto counts = [&](std::size_t i) { return single || !isBlank(old.lines[i]); };
        bool all = true;
        for (std::size_t i = 0; i < old.lines.size(); ++i)
            if (counts(i) && markers[i].kind != wanted)
                all = false;

        std::vector<std::string> lines;
        std::vector<int> oldContent, newContent;
        int number = 0;
        for (std::size_t i = 0; i < old.lines.size(); ++i)
        {
            const Marker& marker = markers[i];
            const std::string_view line = old.lines[i];
            oldContent.push_back(marker.indent + marker.length);
            if (!counts(i))
            {
                lines.emplace_back(line);
                newContent.push_back(marker.indent + marker.length);
                continue;
            }
            std::string prefix;
            if (!all)
            {
                switch (kind)
                {
                case LineKind::Bullet: prefix = "- "; break;
                case LineKind::Numbered: prefix = std::to_string(++number) + ". "; break;
                case LineKind::Task: prefix = marker.kind == Marker::Kind::Task && marker.checked ? "- [x] " : "- [ ] "; break;
                case LineKind::Quote: prefix = "> "; break;
                }
            }
            // A quotation goes around what is there; the markers of lists replace each other.
            const bool keep = kind == LineKind::Quote && !all && marker.kind != Marker::Kind::Quote;
            const int contentAt = keep ? marker.indent : marker.indent + marker.length;
            std::string result(line.substr(0, static_cast<std::size_t>(marker.indent)));
            result += prefix;
            result += line.substr(static_cast<std::size_t>(contentAt));
            if (keep)
                oldContent.back() = marker.indent;
            newContent.push_back(marker.indent + len(prefix));
            lines.push_back(std::move(result));
        }
        return replaceLines(old, lines, start, end, oldContent, newContent);
    }

    Change toggleHeading(std::string_view text, int start, int end, int level)
    {
        const Lines old = linesOf(text, start, end);
        std::vector<Marker> markers;
        for (const auto& line : old.lines)
            markers.push_back(parseMarker(line));
        const bool single = old.lines.size() == 1;
        const auto counts = [&](std::size_t i) { return single || !isBlank(old.lines[i]); };
        bool all = level > 0;
        for (std::size_t i = 0; i < old.lines.size(); ++i)
            if (counts(i) && markers[i].heading != level)
                all = false;

        std::vector<std::string> lines;
        std::vector<int> oldContent, newContent;
        for (std::size_t i = 0; i < old.lines.size(); ++i)
        {
            const Marker& marker = markers[i];
            const std::string_view line = old.lines[i];
            const int headingAt = marker.indent + marker.length;
            oldContent.push_back(marker.contentStart());
            if (!counts(i))
            {
                lines.emplace_back(line);
                newContent.push_back(marker.contentStart());
                continue;
            }
            const std::string prefix = all || level == 0 ? std::string() : std::string(static_cast<std::size_t>(level), '#') + " ";
            std::string result(line.substr(0, static_cast<std::size_t>(headingAt)));
            result += prefix;
            result += line.substr(static_cast<std::size_t>(marker.contentStart()));
            newContent.push_back(headingAt + len(prefix));
            lines.push_back(std::move(result));
        }
        return replaceLines(old, lines, start, end, oldContent, newContent);
    }

    std::vector<std::size_t> placesOf(const std::string& text, const std::string& wanted)
    {
        std::string in = foldCase(text), what = foldCase(wanted);
        if (in.size() != text.size() || what.size() != wanted.size()) // places would not be those of the text; then the case counts
        {
            in = text;
            what = wanted;
        }
        std::vector<std::size_t> places;
        if (!what.empty())
            for (auto at = in.find(what); at != std::string::npos; at = in.find(what, at + what.size()))
                places.push_back(at);
        return places;
    }

    int headingLevel(std::string_view text, int at)
    {
        const int start = lineStart(text, at);
        return parseMarker(text.substr(static_cast<std::size_t>(start), static_cast<std::size_t>(lineEnd(text, at) - start))).heading;
    }

    Change insertLink(std::string_view text, int start, int end)
    {
        const std::string selected(text.substr(static_cast<std::size_t>(start), static_cast<std::size_t>(end - start)));
        if (selected.empty())
            return {start, end, "[text](url)", start + 1, start + 5};
        if (looksLikeAddress(selected))
            return {start, end, "[](" + selected + ")", start + 1, start + 1};
        const int address = start + 1 + len(selected) + 2;
        return {start, end, "[" + selected + "](url)", address, address + 3};
    }

    Change insertBlock(std::string_view text, int start, int end, std::string_view block, int anchor, int caret)
    {
        const std::string_view lead = before(text, start), trail = after(text, end);
        Change change;
        change.start = start;
        change.end = end;
        change.replacement = std::string(lead);
        change.replacement += block;
        change.replacement += trail;
        const int blockStart = start + len(lead);
        change.anchor = anchor < 0 ? blockStart + len(block) : blockStart + anchor;
        change.caret = caret < 0 ? blockStart + len(block) : blockStart + caret;
        return change;
    }

    Change insertCodeBlock(std::string_view text, int start, int end)
    {
        std::string selected(text.substr(static_cast<std::size_t>(start), static_cast<std::size_t>(end - start)));
        while (!selected.empty() && selected.back() == '\n')
            selected.pop_back();
        // The caret goes behind the opening fence, where the language is written; without a selection into the block.
        const int caret = selected.empty() ? 4 : 3;
        return insertBlock(text, start, end, "```\n" + selected + "\n```", caret, caret);
    }

    Change insertTable(std::string_view text, int start, int end)
    {
        return insertBlock(text, start, end, "| Column 1 | Column 2 |\n| --- | --- |\n|  |  |", 2, 10);
    }

    Change insertRule(std::string_view text, int start, int end)
    {
        Change change = insertBlock(text, start, end, "---");
        // The caret goes to the line behind the rule, where the text goes on.
        if (static_cast<std::size_t>(change.caret - start) < change.replacement.size())
            change.anchor = ++change.caret;
        return change;
    }

    Change insertText(std::string_view, int start, int end, std::string_view inserted)
    {
        const int caret = start + len(inserted);
        return {start, end, std::string(inserted), caret, caret};
    }

    std::optional<Change> continueList(std::string_view text, int caret)
    {
        const int start = lineStart(text, caret), end = lineEnd(text, caret);
        const std::string_view line = text.substr(static_cast<std::size_t>(start), static_cast<std::size_t>(end - start));
        const Marker marker = parseMarker(line);
        if (marker.kind == Marker::Kind::None || caret - start < marker.indent + marker.length)
            return std::nullopt;
        // Enter on an item without text ends the list.
        if (isBlank(line.substr(static_cast<std::size_t>(marker.indent + marker.length))))
            return Change{start, end, "", start, start};
        std::string next = "\n";
        next += line.substr(0, static_cast<std::size_t>(marker.indent));
        switch (marker.kind)
        {
        case Marker::Kind::Bullet: next += std::string(1, marker.character) + " "; break;
        case Marker::Kind::Task: next += std::string(1, marker.character) + " [ ] "; break;
        case Marker::Kind::Numbered: next += std::to_string(marker.number + 1) + marker.character + " "; break;
        case Marker::Kind::Quote: next += "> "; break;
        case Marker::Kind::None: break;
        }
        const int after = caret + len(next);
        return Change{caret, caret, std::move(next), after, after};
    }

    Change indent(std::string_view text, int start, int end, bool outdent)
    {
        const Lines old = linesOf(text, start, end);
        if (start == end && !outdent && parseMarker(old.lines.front()).kind == Marker::Kind::None)
            return insertText(text, start, end, INDENT);
        std::vector<std::string> lines;
        std::vector<int> oldContent, newContent;
        for (const auto& line : old.lines)
        {
            int blanks = 0;
            while (blanks < len(line) && line[static_cast<std::size_t>(blanks)] == ' ')
                ++blanks;
            oldContent.push_back(blanks);
            if (!outdent)
            {
                lines.push_back(isBlank(line) && old.lines.size() > 1 ? std::string(line) : std::string(INDENT) + std::string(line));
                newContent.push_back(blanks + (len(lines.back()) - len(line)));
            }
            else
            {
                const int removed = !line.empty() && line.front() == '\t' ? 1 : std::min(blanks, len(INDENT));
                lines.emplace_back(line.substr(static_cast<std::size_t>(removed)));
                newContent.push_back(blanks - std::min(removed, blanks));
            }
        }
        return replaceLines(old, lines, start, end, oldContent, newContent);
    }

    std::optional<Change> toggleTask(std::string_view text, std::size_t markOffset)
    {
        if (markOffset == 0 || markOffset + 1 >= text.size() || text[markOffset - 1] != '[' || text[markOffset + 1] != ']')
            return std::nullopt;
        const char mark = text[markOffset];
        if (mark != ' ' && mark != 'x' && mark != 'X')
            return std::nullopt;
        const int at = static_cast<int>(markOffset);
        return Change{at, at + 1, mark == ' ' ? "x" : " ", at, at};
    }
}
