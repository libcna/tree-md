#include "ui/WebPictures.hpp"

#include <algorithm>
#include <span>

namespace treemd::ui
{
    std::shared_ptr<void> WebPicture::watch(std::function<void()> changed)
    {
        auto watcher = std::make_shared<std::function<void()>>(std::move(changed));
        std::erase_if(watchers_, [](const auto& each) { return each.expired(); });
        watchers_.push_back(watcher);
        return watcher;
    }

    void WebPicture::finish(const web::Loaded& loaded)
    {
        error_ = loaded.error;
        if (error_.empty())
        {
            image_ = loaded.pixels ? std::make_shared<scene::image::Image>(loaded.pixels->width, loaded.pixels->height, loaded.pixels->rgba)
                                   : std::make_shared<scene::image::Image>(std::span(reinterpret_cast<const unsigned char*>(loaded.bytes.data()), loaded.bytes.size()));
            if (image_->isError())
            {
                error_ = "The file is damaged.";
                image_.reset();
            }
            else
            {
                width_ = image_->getWidth() / (loaded.pixels ? loaded.pixels->scale : 1);
                bytes_ = loaded.bytes;
            }
        }
        state_ = image_ ? State::Shown : State::Failed;
        for (const auto& each : std::vector(watchers_))
            if (const auto watcher = each.lock())
                (*watcher)();
    }

    WebPictures::WebPictures(Load load) : load_(std::move(load))
    {
        if (!load_)
            load_ = [](const std::string& address, std::function<void(const web::Loaded&)> done) {
                return web::load(address, [](std::function<void()> action) { application::Platform::runLater(std::move(action)); }, std::move(done));
            };
        timer_.setOnFinished([this](event::ActionEvent&) { work(); });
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
            timer_.playFromStart();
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
            auto job = load_(address, [this, address](const web::Loaded& loaded) {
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
        for (const auto& [address, picture] : pictures_)
            if (picture.use_count() == 1 && picture->image())
            {
                unused.emplace_back(picture->asked_, address);
                pixels += picture->image()->getWidth() * picture->image()->getHeight();
            }
        std::ranges::sort(unused);
        for (const auto& [asked, address] : unused)
        {
            if (pixels <= MOST_PIXELS)
                return;
            const auto& image = pictures_[address]->image();
            pixels -= image->getWidth() * image->getHeight();
            pictures_.erase(address);
        }
    }
}
