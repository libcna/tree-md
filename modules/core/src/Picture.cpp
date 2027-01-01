#include "treemd/core/Picture.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <set>
#include <stdexcept>

#include <lunasvg.h>
#include <webp/decode.h>
#include <webp/demux.h>

#include "treemd/core/utils/Utils.hpp"

namespace treemd::core::picture
{
    using namespace treemd::core::utils;
    namespace
    {
        [[noreturn]] void damaged() { throw std::runtime_error("The file is damaged."); }

        Pixels readWebP(std::string_view bytes)
        {
            const auto* const data = reinterpret_cast<const std::uint8_t*>(bytes.data());
            WebPBitstreamFeatures features;
            if (WebPGetFeatures(data, bytes.size(), &features) != VP8_STATUS_OK)
                damaged();
            Pixels pixels{features.width, features.height, {}};
            pixels.rgba.resize(static_cast<std::size_t>(features.width) * static_cast<std::size_t>(features.height) * 4);
            if (!features.has_animation)
            {
                if (WebPDecodeRGBAInto(data, bytes.size(), pixels.rgba.data(), pixels.rgba.size(), features.width * 4) == nullptr)
                    damaged();
                return pixels;
            }
            const WebPData film{data, bytes.size()};
            WebPAnimDecoderOptions options;
            WebPAnimDecoderOptionsInit(&options);
            options.color_mode = MODE_RGBA;
            const std::unique_ptr<WebPAnimDecoder, void (*)(WebPAnimDecoder*)> decoder(WebPAnimDecoderNew(&film, &options), WebPAnimDecoderDelete);
            std::uint8_t* first = nullptr;
            int time = 0;
            if (!decoder || !WebPAnimDecoderGetNext(decoder.get(), &first, &time))
                damaged();
            std::copy_n(first, pixels.rgba.size(), pixels.rgba.begin());
            return pixels;
        }

        Pixels drawSvg(std::string_view bytes)
        {
            // It keeps the fonts of the system for all pictures, and is not made for several threads.
            static std::mutex mutex;
            const std::lock_guard lock(mutex);
            const auto document = lunasvg::Document::loadFromData(bytes.data(), bytes.size());
            if (!document)
                damaged();
            const double width = document->width(), height = document->height();
            if (!(width > 0) || !(height > 0) || !std::isfinite(width) || !std::isfinite(height))
                throw std::runtime_error("The picture has no size.");
            constexpr double FINER = 2, LARGEST = 4096;
            const double scale = std::min(FINER, LARGEST / std::max(width, height));
            Pixels pixels{std::max(1, static_cast<int>(std::lround(width * scale))), std::max(1, static_cast<int>(std::lround(height * scale))), {}, scale};
            auto bitmap = document->renderToBitmap(pixels.width, pixels.height);
            if (bitmap.isNull())
                damaged();
            bitmap.convertToRGBA();
            const std::size_t row = static_cast<std::size_t>(pixels.width) * 4;
            for (int y = 0; y < pixels.height; ++y)
            {
                const unsigned char* const begin = bitmap.data() + static_cast<std::ptrdiff_t>(y) * bitmap.stride();
                pixels.rgba.insert(pixels.rgba.end(), begin, begin + row);
            }
            return pixels;
        }

        bool isSvg(std::string_view bytes)
        {
            if (startsWith(bytes, "\xEF\xBB\xBF"))
                bytes.remove_prefix(3);
            bytes = bytes.substr(0, 4096);
            while (!bytes.empty() && (bytes.front() == ' ' || bytes.front() == '\t' || bytes.front() == '\r' || bytes.front() == '\n'))
                bytes.remove_prefix(1);
            // A page of the web may have an SVG in it, too.
            return startsWith(bytes, "<svg") || ((startsWith(bytes, "<?xml") || startsWith(bytes, "<!--") || startsWith(bytes, "<!DOCTYPE svg")) && bytes.find("<svg") != std::string_view::npos && bytes.find("<html") == std::string_view::npos);
        }
    }

    bool hasPictureName(std::string_view name)
    {
        static const std::set<std::string> extensions{".png", ".jpg", ".jpeg", ".gif", ".bmp", ".webp", ".svg"};
        const auto dot = name.rfind('.');
        return dot != std::string_view::npos && extensions.contains(foldCase(name.substr(dot)));
    }

    std::optional<Format> formatOf(std::string_view bytes)
    {
        if (startsWith(bytes, "\x89PNG\r\n\x1a\n"))
            return Format::Png;
        if (startsWith(bytes, "\xFF\xD8\xFF"))
            return Format::Jpeg;
        if (startsWith(bytes, "GIF87a") || startsWith(bytes, "GIF89a"))
            return Format::Gif;
        if (startsWith(bytes, "BM"))
            return Format::Bmp;
        if (bytes.size() >= 16 && startsWith(bytes, "RIFF") && bytes.substr(8, 4) == "WEBP")
            return Format::WebP;
        if (isSvg(bytes))
            return Format::Svg;
        return std::nullopt;
    }

    const char* extensionOf(Format format)
    {
        switch (format)
        {
        case Format::Png: return ".png";
        case Format::Jpeg: return ".jpg";
        case Format::Gif: return ".gif";
        case Format::Bmp: return ".bmp";
        case Format::WebP: return ".webp";
        case Format::Svg: return ".svg";
        }
        return "";
    }

    std::optional<Size> sizeOf(std::string_view bytes)
    {
        const auto at = [&bytes](std::size_t place) { return static_cast<std::int64_t>(static_cast<unsigned char>(bytes[place])); };
        const auto big = [&at](std::size_t place) { return at(place) << 8 | at(place + 1); }; // the highest byte first
        const auto little = [&at](std::size_t place) { return at(place) | at(place + 1) << 8; };
        const auto format = formatOf(bytes);
        if (!format)
            return std::nullopt;
        switch (*format)
        {
        case Format::Png:
            if (bytes.size() < 24)
                return std::nullopt;
            return Size{big(16) << 16 | big(18), big(20) << 16 | big(22)};
        case Format::Gif:
            if (bytes.size() < 10)
                return std::nullopt;
            return Size{little(6), little(8)};
        case Format::Bmp:
        {
            if (bytes.size() < 26)
                return std::nullopt;
            if (little(14) == 12 && little(16) == 0) // the oldest form
                return Size{little(18), little(20)};
            // A negative height means that the rows begin at the top.
            const auto number = [&little](std::size_t place) { return std::abs(static_cast<std::int64_t>(static_cast<std::int32_t>(little(place) | little(place + 2) << 16))); };
            return Size{number(18), number(22)};
        }
        case Format::Jpeg:
            // Segments: FF, a kind, a length. The one that begins the picture has its size.
            for (std::size_t place = 2; place + 9 < bytes.size() && at(place) == 0xFF;)
            {
                const auto kind = at(place + 1);
                if (kind == 0xFF) // padding
                {
                    ++place;
                    continue;
                }
                if (kind >= 0xC0 && kind <= 0xCF && kind != 0xC4 && kind != 0xC8 && kind != 0xCC)
                    return Size{big(place + 7), big(place + 5)};
                place += 2 + (kind == 0x01 || (kind >= 0xD0 && kind <= 0xD8) ? 0 : static_cast<std::size_t>(big(place + 2)));
            }
            return std::nullopt;
        case Format::WebP:
        {
            int width = 0, height = 0;
            if (!WebPGetInfo(reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size(), &width, &height))
                return std::nullopt;
            return Size{width, height};
        }
        case Format::Svg: break;
        }
        return std::nullopt;
    }

    Pixels decode(std::string_view bytes)
    {
        const auto format = formatOf(bytes);
        if (format == Format::WebP)
        {
            const auto size = sizeOf(bytes);
            if (!size || size->width <= 0 || size->height <= 0)
                damaged();
            if (size->width > MOST_PIXELS / size->height)
                throw std::runtime_error("It is too large.");
            return readWebP(bytes);
        }
        if (format == Format::Svg)
            return drawSvg(bytes);
        throw std::runtime_error("It is not a WebP or SVG file.");
    }
}
