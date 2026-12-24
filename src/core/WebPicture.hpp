#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "core/Http.hpp"

/// Pictures of a note that are on the web: ![name](https://…).
namespace treemd::web
{
    /// Whether this is an address of http or https.
    [[nodiscard]] bool isAddress(std::string_view source);
    /// The address as a server gets it: what may not stand in one, such as a space or a letter with an accent, as %XX.
    [[nodiscard]] std::string encoded(std::string_view address);

    struct Size
    {
        std::int64_t width = 0, height = 0;
    };
    /// The size that is written in a PNG, JPEG, GIF or BMP file; nothing for all others. The contents decide, not what the
    /// server says of them.
    [[nodiscard]] std::optional<Size> pictureSize(std::string_view bytes);

    struct Loaded
    {
        std::string bytes; ///< a file that can be shown
        std::string error; ///< why there is none, as a sentence
    };
    /// Whether an answer is a picture that can be shown. A small file may be a huge picture, so its size is looked at, too.
    [[nodiscard]] Loaded read(http::Answer answer);
    /// Loads a picture in a thread. @p post runs a function in the thread of the window; there @p done gets the picture.
    [[nodiscard]] std::unique_ptr<http::Job> load(const std::string& address, std::function<void(std::function<void()>)> post, std::function<void(const Loaded&)> done);
}
