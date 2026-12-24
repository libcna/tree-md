#include "core/WebPicture.hpp"

#include <cstdlib>
#include <thread>

#include "core/Util.hpp"

namespace treemd::web
{
    namespace
    {
        constexpr std::size_t MOST_BYTES = 32 * 1024 * 1024;
        constexpr std::int64_t MOST_PIXELS = 50'000'000; // 200 MB when it is shown

        class ThreadJob final : public http::Job
        {
        public:
            ~ThreadJob() override { *cancelled = true; }
            std::shared_ptr<std::atomic<bool>> cancelled = std::make_shared<std::atomic<bool>>(false);
        };
    }

    bool isAddress(std::string_view source)
    {
        const std::string start = foldCase(source.substr(0, 8));
        return (startsWith(start, "https://") && source.size() > 8) || (startsWith(start, "http://") && source.size() > 7);
    }

    std::string encoded(std::string_view address)
    {
        std::string result;
        for (const char c : address)
        {
            const auto byte = static_cast<unsigned char>(c);
            if (byte > 0x20 && byte < 0x7F)
                result += c;
            else
            {
                constexpr const char* DIGITS = "0123456789ABCDEF";
                result += '%';
                result += DIGITS[byte >> 4];
                result += DIGITS[byte & 15];
            }
        }
        return result;
    }

    std::optional<Size> pictureSize(std::string_view bytes)
    {
        const auto at = [&bytes](std::size_t place) { return static_cast<std::int64_t>(static_cast<unsigned char>(bytes[place])); };
        const auto big = [&at](std::size_t place) { return at(place) << 8 | at(place + 1); };        // the highest byte first
        const auto little = [&at](std::size_t place) { return at(place) | at(place + 1) << 8; };
        if (bytes.size() >= 24 && startsWith(bytes, "\x89PNG\r\n\x1a\n"))
            return Size{big(16) << 16 | big(18), big(20) << 16 | big(22)};
        if (bytes.size() >= 10 && (startsWith(bytes, "GIF87a") || startsWith(bytes, "GIF89a")))
            return Size{little(6), little(8)};
        if (bytes.size() >= 26 && startsWith(bytes, "BM"))
        {
            if (little(14) == 12 && little(16) == 0) // the oldest form
                return Size{little(18), little(20)};
            // A negative height means that the rows begin at the top.
            const auto number = [&little](std::size_t place) { return std::abs(static_cast<std::int64_t>(static_cast<std::int32_t>(little(place) | little(place + 2) << 16))); };
            return Size{number(18), number(22)};
        }
        if (bytes.size() >= 4 && startsWith(bytes, "\xFF\xD8\xFF"))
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
    }

    Loaded read(http::Answer answer)
    {
        if (!answer.error.empty())
            return {{}, answer.error};
        if (answer.status != 200)
            return {{}, "The server has answered with the error " + std::to_string(answer.status) + "."};
        const auto size = pictureSize(answer.body);
        if (!size)
            return {{}, "It is not a PNG, JPEG, GIF or BMP file."};
        if (size->width <= 0 || size->height <= 0)
            return {{}, "The file is damaged."};
        if (size->width > MOST_PIXELS / size->height)
            return {{}, "It is too large."};
        return {std::move(answer.body), {}};
    }

    std::unique_ptr<http::Job> load(const std::string& address, std::function<void(std::function<void()>)> post, std::function<void(const Loaded&)> done)
    {
        auto job = std::make_unique<ThreadJob>();
        std::thread([cancelled = job->cancelled, address, post = std::move(post), done = std::move(done)] {
            // Some servers choose the format by what is asked for, and WebP cannot be shown.
            auto loaded = std::make_shared<const Loaded>(read(http::get({encoded(address), {"Accept: image/png, image/jpeg, image/gif, image/bmp"}, false, MOST_BYTES}, *cancelled)));
            if (*cancelled)
                return; // the window may be gone
            post([cancelled, done, loaded] {
                if (!*cancelled)
                    done(*loaded);
            });
        }).detach();
        return job;
    }
}
