#pragma once

#include <functional>
#include <optional>

#include "treemd/core/Markdown.hpp"
#include "treemd/core/Store.hpp"

/// The text of a note that is shown in another one: "![[Note]]" shows all of it, "![[Note#Heading]]" what stands below this
/// heading. It is read anew whenever it is shown, so there is only one text.
namespace treemd::core::noteembed
{
    /// How deep notes are shown in each other, and how many of them for one paragraph.
    inline constexpr std::size_t DEEPEST = 5, MOST = 100;

    /// What stands in the place of a paragraph of the note @p here that embeds notes: its own text before, between and behind them,
    /// and each of them as a quotation that begins with a link to it. Nothing if it embeds none, or only attachments.
    ///
    /// What the embedded text says about its own note is made true for any other one: its links lead to notes by their UUID, or tell
    /// by md::Span::from in which note they stand if they mean several notes or none; its attachments are named by fileOfNote(), its tables of notes are made, and its check boxes have an unknown place, so that
    /// nobody looks for them in the wrong text.
    ///
    /// A note that cannot be shown is only a link and tells why: it is encrypted, it would contain itself, it has no such heading.
    /// Notes that @p shown refuses are not looked into.
    [[nodiscard]] std::optional<md::Block> expand(Store& store, const md::Block& paragraph, Id here, const std::function<bool(Id)>& shown = {});
}
