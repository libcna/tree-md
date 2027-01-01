#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "treemd/core/Http.hpp"
#include "treemd/core/Picture.hpp"

/// Pictures of a note that are on the web: ![name](https://…).
namespace treemd::core::web
{
    /// Whether this is an address of http or https.
    [[nodiscard]] bool isAddress(std::string_view source);
    /// The address as a server gets it: what may not stand in one, such as a space or a letter with an accent, as %XX.
    [[nodiscard]] std::string encoded(std::string_view address);

    /// A name for the file of a picture, taken from its address, with the extension that its contents ask for.
    [[nodiscard]] std::string fileNameOf(const std::string& address, picture::Format format);

    struct Loaded
    {
        std::string bytes; ///< a file that can be shown
        std::optional<picture::Pixels> pixels; ///< what it shows, for the formats that picture::decode() reads
        std::string error; ///< why there is none, as a sentence
    };
    /// Whether an answer is a picture that can be shown. A small file may be a huge picture, so its size is looked at, too.
    /// WebP and SVG are read here, in the thread that calls this.
    [[nodiscard]] Loaded read(http::Answer answer);
    /// Loads a picture in a thread. @p post runs a function in the thread of the window; there @p done gets the picture.
    [[nodiscard]] std::unique_ptr<http::Job> load(const std::string& address, std::function<void(std::function<void()>)> post, std::function<void(const Loaded&)> done);
}
