#include "treemd/core/PictureEdit.hpp"

#include <algorithm>
#include <optional>
#include <regex>

#include "treemd/core/utils/Utils.hpp"

namespace treemd::core::edit
{
    using namespace treemd::core::utils;
    namespace
    {
        void collect(const std::vector<md::Span>& spans, std::vector<PictureInText>& out)
        {
            for (const auto& span : spans)
            {
                if (span.kind == md::SpanKind::Image)
                    out.push_back({span.target, span.width});
                else if (span.kind == md::SpanKind::WikiLink && span.embed)
                    out.push_back({"attachment:" + span.target, span.width});
                else
                    collect(span.children, out);
            }
        }
        void collect(const md::Block& block, std::vector<PictureInText>& out)
        {
            collect(block.spans, out);
            for (const auto& child : block.children)
                collect(child, out);
        }

        /// Where the "]" is that belongs to the "[" at @p open.
        std::size_t closing(std::string_view text, std::size_t open)
        {
            int depth = 0;
            for (std::size_t i = open; i < text.size(); ++i)
            {
                if (text[i] == '\\')
                    ++i;
                else if (text[i] == '[')
                    ++depth;
                else if (text[i] == ']' && --depth == 0)
                    return i;
            }
            return std::string_view::npos;
        }

        /// "name|200" with another width. @p bar is "|", or "\|" as it has to be in a table.
        std::string withWidth(const std::string& label, int width, const std::string& bar)
        {
            static const std::regex size(R"(\s*\\?\|\s*\d{1,5}(x\d{1,5})?\s*$)");
            const std::string name = std::regex_replace(label, size, "");
            return width > 0 ? name + bar + std::to_string(width) : name;
        }

        /// The picture that begins at @p at with another width; nothing if none can begin there.
        std::optional<std::string> changed(std::string_view text, std::size_t at, int width, const std::string& bar)
        {
            const auto replaced = [&](std::size_t from, std::size_t to, const std::string& with) { return std::string(text.substr(0, from)) + with + std::string(text.substr(to)); };
            if (text[at] == '<')
            {
                const auto end = text.find('>', at);
                if (end == std::string_view::npos)
                    return std::nullopt;
                static const std::regex attribute(R"re(\s+width\s*=\s*("[^"]*"|'[^']*'|[^\s>]+))re", std::regex::icase);
                std::string tag = std::regex_replace(std::string(text.substr(at, end - at)), attribute, "");
                if (width > 0)
                    tag.insert(4, " width=\"" + std::to_string(width) + "\""); // behind "<img"
                return replaced(at, end, tag);
            }
            if (text.substr(at, 3) == "![[")
            {
                const auto end = text.find("]]", at);
                if (end == std::string_view::npos)
                    return std::nullopt;
                return replaced(at + 3, end, withWidth(std::string(text.substr(at + 3, end - at - 3)), width, bar));
            }
            const auto end = closing(text, at + 1);
            if (end == std::string_view::npos)
                return std::nullopt;
            return replaced(at + 2, end, withWidth(std::string(text.substr(at + 2, end - at - 2)), width, bar));
        }
    }

    std::vector<PictureInText> picturesOf(std::string_view markdown)
    {
        std::vector<PictureInText> pictures;
        collect(md::parse(markdown), pictures);
        return pictures;
    }

    bool setPictureWidth(std::string& markdown, std::string_view target, int number, int width)
    {
        auto wanted = picturesOf(markdown);
        auto found = wanted.end();
        for (auto each = wanted.begin(); each != wanted.end() && found == wanted.end(); ++each)
            if (each->target == target && number-- == 0)
                found = each;
        if (found == wanted.end())
            return false;
        if (found->width == width)
            return true;
        found->width = width;
        // Every place that could be the one is tried; the right one changes this picture and nothing else.
        for (std::size_t at = 0; at < markdown.size(); ++at)
        {
            if (markdown.compare(at, 2, "![") != 0 && !startsWith(foldCase(std::string_view(markdown).substr(at, 4)), "<img"))
                continue;
            // In a table a bar alone would end the cell, for other programs at least.
            const auto line = markdown.rfind('\n', at);
            const bool inTable = trim(std::string_view(markdown).substr(line == std::string::npos ? 0 : line + 1, 64)).starts_with('|');
            for (const char* bar : {inTable ? "\\|" : "|", inTable ? "|" : "\\|"})
                if (auto text = changed(markdown, at, width, bar); text && *text != markdown && picturesOf(*text) == wanted)
                {
                    markdown = std::move(*text);
                    return true;
                }
        }
        return false;
    }

    int pictureToAttachment(std::string& markdown, std::string_view address, std::string_view fileName)
    {
        // As it stands in the text, and as an address of HTML may be written.
        std::string escaped, name;
        for (const char c : address)
            escaped += c == '&' ? "&amp;" : std::string(1, c);
        for (const char c : fileName) // what would end an address or change its meaning; NotePage reads "%20" as a blank
            if (std::string_view(" ()<>\"'%&\\").find(c) != std::string_view::npos)
            {
                constexpr const char* DIGITS = "0123456789ABCDEF";
                name += '%';
                name += DIGITS[static_cast<unsigned char>(c) >> 4];
                name += DIGITS[static_cast<unsigned char>(c) & 15];
            }
            else
                name += c;
        name = "attachment:" + name;
        int count = 0;
        for (const std::string& written : std::vector<std::string>{std::string(address), escaped})
        {
            if (written.empty())
                continue;
            for (auto at = markdown.find(written); at != std::string::npos;)
            {
                const auto before = picturesOf(markdown);
                std::string text = markdown;
                text.replace(at, written.size(), name);
                const auto after = picturesOf(text);
                // One place may be the address of several pictures: "[1]: https://…".
                int changes = 0;
                bool same = before.size() == after.size();
                for (std::size_t i = 0; same && i < before.size(); ++i)
                {
                    if (before[i] == after[i])
                        continue;
                    same = before[i].target == address && after[i].target == name && before[i].width == after[i].width;
                    ++changes;
                }
                if (same && changes > 0)
                {
                    markdown = std::move(text);
                    count += changes;
                    at = markdown.find(written, at + name.size());
                }
                else
                    at = markdown.find(written, at + 1);
            }
            if (written == escaped)
                break; // there is only one way to write it
        }
        return count;
    }
}
