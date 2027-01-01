#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

/// The files of pictures: what they are, and reading those that Qt does not read everywhere.
namespace treemd::core::picture
{
    /// Whether a file of this name is a picture that can be shown: PNG, JPEG, GIF, BMP, WebP or SVG.
    [[nodiscard]] bool hasPictureName(std::string_view name);

    enum class Format
    {
        Png,
        Jpeg,
        Gif,
        Bmp,
        WebP,
        Svg
    };
    /// What the contents are, whatever the name says. Nothing for all other files.
    [[nodiscard]] std::optional<Format> formatOf(std::string_view bytes);
    /// ".png" and so on.
    [[nodiscard]] const char* extensionOf(Format format);

    struct Size
    {
        std::int64_t width = 0, height = 0;
    };
    /// The size that is written at the beginning of the file. Nothing for SVG, and if it cannot be read.
    [[nodiscard]] std::optional<Size> sizeOf(std::string_view bytes);

    /// A small file may be a huge picture. More than this, 200 MB of memory, is not shown.
    inline constexpr std::int64_t MOST_PIXELS = 50'000'000;

    struct Pixels
    {
        int width = 0, height = 0;
        std::vector<unsigned char> rgba; ///< row by row, not premultiplied
        double scale = 1;                ///< how many pixels are one unit of the picture: an SVG is drawn finer than it is shown
    };
    /// Reads a WebP file (the first picture, if it is a film) or draws an SVG. Throws std::runtime_error with a sentence for
    /// the user if that fails. May take some seconds, but not longer. For several threads.
    [[nodiscard]] Pixels decode(std::string_view bytes);
}
