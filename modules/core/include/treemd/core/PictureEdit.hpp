#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "treemd/core/Markdown.hpp"

/// Changing the pictures of a markdown text. What the parser takes for a picture counts; what only looks like one, as in
/// code, stays as it is.
namespace treemd::core::edit
{
    struct PictureInText
    {
        std::string target; ///< an address; "attachment:<name>" for "![[name]]"
        int width = 0;
        friend bool operator==(const PictureInText&, const PictureInText&) = default;
    };
    /// All pictures from the beginning to the end.
    [[nodiscard]] std::vector<PictureInText> picturesOf(std::string_view markdown);

    /// Gives a width to the picture that is the @p number th with this target, beginning with 0; the width 0 takes it away.
    /// False if there is no such picture, or if it is written in a way that cannot be changed.
    bool setPictureWidth(std::string& markdown, std::string_view target, int number, int width);
    /// Lets all pictures of an address show the attachment of this name instead. Returns how many were changed.
    int pictureToAttachment(std::string& markdown, std::string_view address, std::string_view fileName);
}
