#include "treemd/core/WebPicture.hpp"


#include "treemd/core/utils/Utils.hpp"

namespace treemd::core::web
{
    using namespace treemd::core::utils;
    namespace
    {
        constexpr std::size_t MOST_BYTES = 32 * 1024 * 1024;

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

    std::string fileNameOf(const std::string& address, picture::Format format)
    {
        std::string name = address.substr(0, address.find_first_of("?#"));
        name = percentDecoded(name.substr(std::min(name.size(), name.find("//") + 2))); // "https://" has no path without another "/"
        const auto slash = name.find_last_of('/');
        name = slash == std::string::npos ? std::string() : name.substr(slash + 1);
        if (picture::hasPictureName(name))
            name.resize(name.rfind('.'));
        std::string clean;
        for (const char c : name) // no name of a file may have these, or no link in brackets
            clean += static_cast<unsigned char>(c) < 32 || c == 127 || std::string_view("/\\:*?\"<>|[]#^%").find(c) != std::string_view::npos ? '-' : c;
        std::size_t end = 0;
        while (end < clean.size() && end + static_cast<std::size_t>(utf8Length(clean, end)) <= 80)
            end += static_cast<std::size_t>(utf8Length(clean, end));
        clean = trim(clean.substr(0, std::min(end, clean.size())));
        while (!clean.empty() && clean.front() == '.')
            clean.erase(0, 1);
        return (clean.empty() ? "picture" : clean) + picture::extensionOf(format);
    }

    Loaded read(http::Answer answer)
    {
        if (!answer.error.empty())
            return {{}, {}, answer.error};
        if (answer.status != 200)
            return {{}, {}, "The server has answered with the error " + std::to_string(answer.status) + "."};
        const auto format = picture::formatOf(answer.body);
        if (!format)
            return {{}, {}, "It is not a PNG, JPEG, GIF, BMP, WebP or SVG file."};
        if (*format != picture::Format::Svg)
        {
            const auto size = picture::sizeOf(answer.body);
            if (!size || size->width <= 0 || size->height <= 0)
                return {{}, {}, "The file is damaged."};
            if (size->width > picture::MOST_PIXELS / size->height)
                return {{}, {}, "It is too large."};
        }
        Loaded loaded{std::move(answer.body), {}, {}};
        if (*format == picture::Format::WebP || *format == picture::Format::Svg)
            try
            {
                loaded.pixels = picture::decode(loaded.bytes);
            }
            catch (const std::exception& error)
            {
                return {{}, {}, error.what()};
            }
        return loaded;
    }

    std::unique_ptr<http::Job> load(const std::string& address, std::function<void(std::function<void()>)> post, std::function<void(const Loaded&)> done)
    {
        auto job = std::make_unique<ThreadJob>();
        http::Question question{.address = encoded(address), .headers = {"Accept: image/png, image/jpeg, image/webp, image/gif, image/bmp, image/svg+xml"}, .encryptedOnly = false, .most = MOST_BYTES};
        http::inBackground(std::move(question), job->cancelled, [cancelled = job->cancelled, post = std::move(post), done = std::move(done)](http::Answer answer) {
            const auto loaded = std::make_shared<const Loaded>(read(std::move(answer)));
            if (*cancelled)
                return; // the window may be gone
            post([cancelled, done, loaded] {
                if (!*cancelled)
                    done(*loaded);
            });
        });
        return job;
    }
}
