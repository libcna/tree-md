#include "treemd/ui/WebPictures.hpp"

#include <algorithm>

namespace treemd::ui
{
    QImage imageOf(const core::picture::Pixels& pixels)
    {
        const QImage rows(pixels.rgba.data(), pixels.width, pixels.height, static_cast<qsizetype>(pixels.width) * 4, QImage::Format_RGBA8888);
        return rows.convertToFormat(QImage::Format_ARGB32_Premultiplied); // a copy, and the form that is painted at once
    }

    std::shared_ptr<void> WebPicture::watch(std::function<void()> changed)
    {
        auto watcher = std::make_shared<std::function<void()>>(std::move(changed));
        std::erase_if(watchers_, [](const auto& each) { return each.expired(); });
        watchers_.push_back(watcher);
        return watcher;
    }

    void WebPicture::finish(const core::web::Loaded& loaded)
    {
        error_ = loaded.error;
        if (error_.empty())
        {
            image_ = loaded.pixels ? imageOf(*loaded.pixels) : QImage::fromData(QByteArrayView(loaded.bytes));
            if (image_.isNull())
                error_ = "The file is damaged.";
            else
            {
                width_ = image_.width() / (loaded.pixels ? loaded.pixels->scale : 1);
                bytes_ = loaded.bytes;
            }
        }
        state_ = image_.isNull() ? State::Failed : State::Shown;
        for (const auto& each : std::vector(watchers_))
            if (const auto watcher = each.lock())
                (*watcher)();
    }

    WebPictures::WebPictures(Load load) : load_(std::move(load))
    {
        if (!load_)
            load_ = [](const std::string& address, std::function<void(const core::web::Loaded&)> done) {
                return core::web::load(address, [](std::function<void()> action) { post(std::move(action)); }, std::move(done));
            };
        timer_.setSingleShot(true);
        timer_.setInterval(400);
        QObject::connect(&timer_, &QTimer::timeout, &timer_, [this] { work(); });
    }

    std::shared_ptr<WebPicture> WebPictures::at(const std::string& address)
    {
        auto& picture = pictures_[address];
        if (picture && picture->state() == WebPicture::State::Failed && picture.use_count() == 1)
            picture.reset();
        if (!picture)
        {
            picture = std::make_shared<WebPicture>();
            waiting_.push_back(address);
            timer_.start();
        }
        picture->asked_ = ++count_;
        return picture;
    }

    void WebPictures::work()
    {
        while (jobs_.size() < AT_ONCE && !waiting_.empty())
        {
            const std::string address = waiting_.front();
            waiting_.pop_front();
            const auto found = pictures_.find(address);
            if (found == pictures_.end() || found->second->state() != WebPicture::State::Loading || jobs_.contains(address))
                continue;
            if (found->second.use_count() == 1) // nobody waits for it any more
            {
                pictures_.erase(found);
                continue;
            }
            jobs_[address]; // so that an answer that comes at once finds it
            auto job = load_(address, [this, address](const core::web::Loaded& loaded) {
                jobs_.erase(address);
                if (const auto at = pictures_.find(address); at != pictures_.end())
                {
                    const auto picture = at->second;
                    picture->finish(loaded);
                }
                forgetOld();
                work();
            });
            if (const auto at = jobs_.find(address); at != jobs_.end())
                at->second = std::move(job);
        }
    }

    void WebPictures::forgetOld()
    {
        std::vector<std::pair<std::uint64_t, std::string>> unused;
        double pixels = 0;
        const auto sizeOf = [](const QImage& image) { return static_cast<double>(image.width()) * image.height(); };
        for (const auto& [address, picture] : pictures_)
            if (picture.use_count() == 1 && !picture->image().isNull())
            {
                unused.emplace_back(picture->asked_, address);
                pixels += sizeOf(picture->image());
            }
        std::ranges::sort(unused);
        for (const auto& [asked, address] : unused)
        {
            if (pixels <= MOST_PIXELS)
                return;
            pixels -= sizeOf(pictures_[address]->image());
            pictures_.erase(address);
        }
    }
}
