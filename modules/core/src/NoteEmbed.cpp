#include "treemd/core/NoteEmbed.hpp"

#include <algorithm>
#include <iterator>
#include <utility>

#include "treemd/core/NoteTable.hpp"
#include "treemd/core/utils/Utils.hpp"
#include "treemd/core/WikiLink.hpp"

namespace treemd::core::noteembed
{
    using namespace treemd::core::utils;
    namespace
    {
        constexpr std::string_view SCHEME = "attachment:";
        constexpr std::size_t WHOLE = static_cast<std::size_t>(-1);

        md::Span textSpan(const std::string& text)
        {
            md::Span span;
            span.text = text;
            return span;
        }

        md::Block blockOf(md::BlockKind kind)
        {
            md::Block block;
            block.kind = kind;
            return block;
        }

        bool isBlank(const md::Span& span) { return span.kind == md::SpanKind::SoftBreak || span.kind == md::SpanKind::LineBreak || (span.kind == md::SpanKind::Text && trim(span.text).empty()); }

        /// Takes what stands below the heading of a number, up to the next one that is not below it. The numbers are those of md::outline().
        bool takeSection(const md::Block& parent, std::size_t& number, std::vector<md::Block>& section)
        {
            const auto& all = parent.children;
            for (std::size_t i = 0; i < all.size(); ++i)
            {
                if (all[i].kind != md::BlockKind::Heading)
                {
                    if (takeSection(all[i], number, section))
                        return true;
                    continue;
                }
                if (number-- > 0)
                    continue;
                for (std::size_t next = i + 1; next < all.size() && (all[next].kind != md::BlockKind::Heading || all[next].level > all[i].level); ++next)
                    section.push_back(all[next]);
                return true;
            }
            return false;
        }

        class Maker
        {
        public:
            Maker(Store& store, Id here, const std::function<bool(Id)>& shown) : store_(store), shown_(shown) { path_.emplace_back(here, WHOLE); }

            /// Whether the span shows a note in place.
            bool isNote(const md::Span& span, Id from) { return span.kind == md::SpanKind::WikiLink && span.embed && !store_.meansFile(from, span.target); }
            bool hasNote(const md::Block& paragraph, Id from)
            {
                return paragraph.kind == md::BlockKind::Paragraph && std::ranges::any_of(paragraph.spans, [&](const md::Span& span) { return isNote(span, from); });
            }

            /// The paragraph with its notes. @p isOwn is one of the note that is shown, whose text stays as it is.
            md::Block split(const md::Block& paragraph, Id from, bool isOwn)
            {
                md::Block result = blockOf(md::BlockKind::Document);
                md::Block text = blockOf(md::BlockKind::Paragraph);
                const auto endText = [&] {
                    while (!text.spans.empty() && isBlank(text.spans.back()))
                        text.spans.pop_back();
                    text.spans.erase(text.spans.begin(), std::ranges::find_if_not(text.spans, isBlank));
                    if (text.spans.empty())
                        return;
                    // The blanks between it and a note mean nothing any more.
                    if (std::string& first = text.spans.front().text; text.spans.front().kind == md::SpanKind::Text)
                        first.erase(0, first.find_first_not_of(' '));
                    if (std::string& last = text.spans.back().text; text.spans.back().kind == md::SpanKind::Text)
                        last.erase(last.find_last_not_of(' ') + 1);
                    result.children.push_back(std::exchange(text, blockOf(md::BlockKind::Paragraph)));
                };
                for (const auto& span : paragraph.spans)
                {
                    if (isNote(span, from))
                    {
                        endText();
                        result.children.push_back(embedded(span, from));
                        continue;
                    }
                    text.spans.push_back(span);
                    if (!isOwn)
                        relocate(text.spans.back(), from);
                }
                endText();
                return result;
            }

        private:
            md::Block embedded(const md::Span& span, Id from)
            {
                md::Span link = span;
                link.embed = false;
                link.width = 0;
                const auto [name, heading] = store_.readLink(span.target);
                const auto found = meant(span, from);
                relocate(link, from);
                md::Block title = blockOf(md::BlockKind::Paragraph);
                if (found.size() != 1)
                {
                    title.spans.push_back(std::move(link)); // a wanted note, or one of several, or one that is not to be told of
                    return title;
                }
                const NoteInfo& note = found.front();
                if (const std::string label = md::plainText(span.children); label.empty() || label == span.target)
                    link.children = {textSpan(shownTarget(note.title, heading))};
                md::Span strong;
                strong.kind = md::SpanKind::Strong;
                strong.children.push_back(std::move(link));
                title.spans.push_back(std::move(strong));

                md::Block box = blockOf(md::BlockKind::Quote);
                box.children.push_back(std::move(title));
                std::vector<md::Block> text;
                if (const std::string reason = read(note, heading, from, text); reason.empty())
                    std::ranges::move(text, std::back_inserter(box.children));
                else
                {
                    md::Block remark = blockOf(md::BlockKind::Paragraph);
                    md::Span words;
                    words.kind = md::SpanKind::Emphasis;
                    words.children.push_back(textSpan(reason));
                    remark.spans.push_back(std::move(words));
                    box.children.push_back(std::move(remark));
                }
                return box;
            }

            /// The text of a note or of a part of it. Else why it is not shown.
            std::string read(const NoteInfo& note, const std::string& heading, Id from, std::vector<md::Block>& text)
            {
                if (note.isEncrypted && note.id != from)
                    return "The text of this note is encrypted.";
                const auto whole = store_.note(note.id);
                if (!whole || whole->isLocked)
                    return "The text of this note is encrypted.";
                md::Block document = md::parse(whole->content);
                const auto place = heading.empty() ? std::optional(WHOLE) : md::findHeading(md::outline(document), heading);
                if (!place)
                    return "The note has no heading of this name.";
                if (std::ranges::find(path_, std::pair(note.id, *place)) != path_.end())
                    return "This is not shown again, as the text would contain itself.";
                if (path_.size() > DEEPEST)
                    return "Notes are not shown deeper in each other.";
                if (made_++ >= MOST)
                    return "No more notes are shown here.";
                if (std::size_t number = *place; number == WHOLE)
                    text = std::move(document.children);
                else
                    takeSection(document, number, text);
                if (text.empty())
                    return "There is no text yet.";
                path_.emplace_back(note.id, *place);
                for (auto& block : text)
                    relocate(block, note.id);
                path_.pop_back();
                return {};
            }

            /// The notes that a link leads to, without those that are not to be told of.
            std::vector<NoteInfo> meant(const md::Span& link, Id from)
            {
                auto found = store_.resolveLink(link.target, from);
                std::erase_if(found, [this](const NoteInfo& note) { return shown_ && !shown_(note.id); });
                return found;
            }

            void relocate(md::Block& block, Id from)
            {
                if (hasNote(block, from))
                {
                    block = split(block, from, false);
                    return;
                }
                if (block.kind == md::BlockKind::CodeBlock && notetable::isTable(block.info))
                {
                    block = notetable::make(store_, block.text, from, shown_);
                    return;
                }
                block.taskOffset = md::SourcePlace::UNKNOWN;
                for (auto& span : block.spans)
                    relocate(span, from);
                for (auto& child : block.children)
                    relocate(child, from);
            }

            void relocate(md::Span& span, Id from)
            {
                using Kind = md::SpanKind;
                if (span.kind == Kind::WikiLink)
                    return span.embed && store_.meansFile(from, span.target) ? relocateFile(span, from) : relocateLink(span, from);
                if (span.kind == Kind::Image || span.kind == Kind::Link)
                {
                    const bool isNamed = startsWith(span.target, SCHEME);
                    const std::string name = isNamed ? span.target.substr(SCHEME.size()) : span.target;
                    // A plain name is one of an attachment if there is one.
                    if (isNamed || (name.find_first_of(":/#") == std::string::npos && store_.attachmentMeant(from, name)))
                        span.target = std::string(SCHEME) + ofNote(name, from);
                }
                for (auto& child : span.children)
                    relocate(child, from);
            }

            void relocateFile(md::Span& span, Id from)
            {
                if (span.children.empty())
                    span.children.push_back(textSpan(span.target));
                span.target = ofNote(span.target, from);
            }

            std::string ofNote(const std::string& name, Id from) { return readFileOfNote(name) ? name : fileOfNote(store_.info(from)->uuid, name); }

            void relocateLink(md::Span& span, Id from)
            {
                const auto [name, heading] = store_.readLink(span.target);
                const auto found = meant(span, from);
                span.embed = false; // in a cell or a heading; another note may have a file of this name
                if (isUuid(name))
                    return; // means the same everywhere
                if (found.size() != 1) // is asked for when it is clicked
                {
                    if (from != path_.front().first)
                        span.from = store_.info(from)->uuid;
                    return;
                }
                if (const std::string label = md::plainText(span.children); label.empty() || label == span.target)
                    span.children = {textSpan(shownTarget(name, heading))};
                span.target = linkTarget(found.front().uuid, heading);
            }

            Store& store_;
            const std::function<bool(Id)>& shown_;
            std::vector<std::pair<Id, std::size_t>> path_; ///< the notes and headings around what is being made
            std::size_t made_ = 0;
        };
    }

    std::optional<md::Block> expand(Store& store, const md::Block& paragraph, Id here, const std::function<bool(Id)>& shown)
    {
        Maker maker(store, here, shown);
        if (!maker.hasNote(paragraph, here))
            return std::nullopt;
        return maker.split(paragraph, here, true);
    }
}
