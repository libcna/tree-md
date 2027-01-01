#pragma once

#include <deque>
#include <map>

#include "treemd/core/WebPicture.hpp"
#include "treemd/ui/Ui.hpp"

namespace treemd::ui
{
    /// A picture on the web that a preview shows.
    class WebPicture
    {
    public:
        enum class State
        {
            Loading,
            Shown,
            Failed
        };
        [[nodiscard]] State state() const { return state_; }
        [[nodiscard]] const QImage& image() const { return image_; }
        /// How wide it is by itself; an SVG has more pixels than that.
        [[nodiscard]] double width() const { return width_; }
        /// The file as it came.
        [[nodiscard]] const std::string& bytes() const { return bytes_; }
        /// Why it is not shown, as a sentence.
        [[nodiscard]] const std::string& error() const { return error_; }
        /// Calls @p changed when the state changes, for as long as the result is kept.
        [[nodiscard]] std::shared_ptr<void> watch(std::function<void()> changed);

    private:
        friend class WebPictures;
        void finish(const core::web::Loaded& loaded);
        State state_ = State::Loading;
        QImage image_;
        double width_ = 0;
        std::string bytes_;
        std::string error_;
        std::vector<std::weak_ptr<std::function<void()>>> watchers_;
        std::uint64_t asked_ = 0; ///< the larger, the later
    };

    /// A picture of the core as one of Qt.
    [[nodiscard]] QImage imageOf(const core::picture::Pixels& pixels);

    /// The pictures from the web of all previews. They are kept while the program runs, in memory only, so that nothing of
    /// a note, least of all of an encrypted one, stays on the disk.
    class WebPictures
    {
    public:
        using Load = std::function<std::unique_ptr<core::http::Job>(const std::string& address, std::function<void(const core::web::Loaded&)> done)>;
        /// @p load is web::load() if it is empty.
        explicit WebPictures(Load load);
        /// The picture at an address. It is loaded a moment later, and only if somebody still keeps it then: while an address is
        /// typed, the preview asks for every beginning of it. One that failed is tried again when nobody keeps it any more.
        [[nodiscard]] std::shared_ptr<WebPicture> at(const std::string& address);

    private:
        void work();
        void forgetOld();
        static constexpr std::size_t AT_ONCE = 4;
        static constexpr double MOST_PIXELS = 40'000'000; ///< of the pictures that are kept without being shown

        Load load_;
        std::map<std::string, std::shared_ptr<WebPicture>> pictures_;
        std::deque<std::string> waiting_;
        std::map<std::string, std::unique_ptr<core::http::Job>> jobs_;
        std::uint64_t count_ = 0;
        QTimer timer_;
    };
}
