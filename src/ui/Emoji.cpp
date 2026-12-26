#include "core/Platform.hpp"
#include "ui/Emoji.hpp"

#include <map>

#include <hb-ot.h>
#include <hb.h>

#include <CNAUI/scene/image/Image.hpp>
#include <CNAUI/scene/image/ImageView.hpp>
#include <CNAUI/scene/shape/Path.hpp>

namespace treemd::ui
{
    namespace
    {
        /// The font with coloured pictures, if the system has it.
        class ColorFont
        {
        public:
            ColorFont()
            {
                std::vector<std::filesystem::path> files;
                for (const char* place : {".local/share/fonts/NotoColorEmoji.ttf", ".fonts/NotoColorEmoji.ttf"})
                    files.push_back(platform::home() / place);
                files.push_back(platform::programDirectory() / "fonts/NotoColorEmoji.ttf");
                for (const char* place : {"/usr/share/fonts/truetype/noto/NotoColorEmoji.ttf", "/usr/share/fonts/noto/NotoColorEmoji.ttf", "/usr/share/fonts/google-noto-color-emoji-fonts/NotoColorEmoji.ttf",
                                          "/usr/share/fonts/noto-emoji/NotoColorEmoji.ttf", "/usr/local/share/fonts/NotoColorEmoji.ttf"})
                    files.emplace_back(place);
                for (const auto& file : files)
                {
                    std::error_code error;
                    if (!std::filesystem::is_regular_file(file, error))
                        continue;
                    hb_blob_t* blob = hb_blob_create_from_file(file.string().c_str());
                    hb_face_t* face = hb_face_create(blob, 0);
                    hb_blob_destroy(blob);
                    if (hb_ot_color_has_png(face))
                        font_ = hb_font_create(face);
                    hb_face_destroy(face);
                    if (font_ != nullptr)
                        return;
                }
            }
            ~ColorFont() { hb_font_destroy(font_); }
            ColorFont(const ColorFont&) = delete;
            ColorFont& operator=(const ColorFont&) = delete;

            [[nodiscard]] std::shared_ptr<scene::image::Image> picture(const std::string& emoji) const
            {
                if (font_ == nullptr)
                    return nullptr;
                hb_buffer_t* buffer = hb_buffer_create();
                hb_buffer_add_utf8(buffer, emoji.data(), static_cast<int>(emoji.size()), 0, static_cast<int>(emoji.size()));
                hb_buffer_guess_segment_properties(buffer);
                hb_shape(font_, buffer, nullptr, 0);
                unsigned count = 0;
                const hb_glyph_info_t* glyphs = hb_buffer_get_glyph_infos(buffer, &count);
                // More than one glyph means that the font does not know the sequence as a whole.
                const hb_codepoint_t glyph = count == 1 ? glyphs[0].codepoint : 0;
                hb_buffer_destroy(buffer);
                if (glyph == 0)
                    return nullptr;
                hb_blob_t* png = hb_ot_color_glyph_reference_png(font_, glyph);
                unsigned length = 0;
                const char* data = hb_blob_get_data(png, &length);
                std::shared_ptr<scene::image::Image> image;
                if (length > 0)
                    image = std::make_shared<scene::image::Image>(std::span(reinterpret_cast<const unsigned char*>(data), length));
                hb_blob_destroy(png);
                return image && !image->isError() ? image : nullptr;
            }

        private:
            hb_font_t* font_ = nullptr;
        };
    }

    void loadEmojiFont()
    {
        static bool loaded = false;
        if (loaded)
            return;
        loaded = true;
        std::error_code error;
        const auto program = platform::programDirectory();
        for (const auto& directory : {program / "fonts", program / "../share/tree-md/fonts", std::filesystem::path(TREEMD_FONTS)})
        {
            const auto file = directory / "NotoEmoji-Regular.ttf";
            if (!std::filesystem::is_regular_file(file, error))
                continue;
            try
            {
                (void)Font::loadFont(file.string(), 13);
                return;
            }
            catch (const std::exception&)
            {
                // The next one, or the fonts of the system.
            }
        }
    }

    std::shared_ptr<scene::image::Image> emojiPicture(const std::string& emoji)
    {
        static const ColorFont font;
        static std::map<std::string, std::shared_ptr<scene::image::Image>> known;
        const auto found = known.find(emoji);
        return found != known.end() ? found->second : known.emplace(emoji, font.picture(emoji)).first->second;
    }

    bool LineText::contains(double x, double y) const
    {
        if (!Text::contains(x, y))
            return false;
        scene::shape::Path lines;
        lines.setFill(Color::BLACK); // only what is filled counts as inside
        lines.setStroke(nullptr);
        lines.getElements().setAll(rangeShape(0, static_cast<int>(getText().size())));
        return lines.contains(x, y);
    }

    void EmojiFlow::addText(const std::shared_ptr<Text>& text)
    {
        getChildren().add(text);
        pieces_.push_back({text->getText(), {}});
        length_ += static_cast<int>(text->getText().size());
    }

    void EmojiFlow::addPicture(const std::shared_ptr<Text>& place, const std::shared_ptr<scene::image::Image>& picture, const std::string& emoji)
    {
        auto view = std::make_shared<scene::image::ImageView>(picture);
        view->setPreserveRatio(true);
        view->setFitWidth(place->getFont().getSize() * 1.12);
        view->setMouseTransparent(true); // a click means the letter below, which may be part of a link
        view->setManaged(false);         // it lies over that letter and takes no room of its own in the line
        getChildren().addAll(place, view);
        pictures_.emplace_back(place, view);
        pieces_.push_back({place->getText(), emoji});
        length_ += static_cast<int>(place->getText().size());
    }

    std::string EmojiFlow::text(int start, int end, bool emoji) const
    {
        std::string result;
        int at = 0;
        for (const auto& piece : pieces_)
        {
            const int size = static_cast<int>(piece.shown.size());
            const int from = std::clamp(start - at, 0, size), to = std::clamp(end - at, 0, size);
            if (from < to)
                result += emoji && !piece.emoji.empty() ? piece.emoji : piece.shown.substr(static_cast<std::size_t>(from), static_cast<std::size_t>(to - from));
            at += size;
        }
        return result;
    }

    void EmojiFlow::select(int start, int end)
    {
        if (start >= end)
            start = end = 0;
        if (start == start_ && end == end_)
            return;
        start_ = start;
        end_ = end;
        if (!selection_)
        {
            selection_ = std::make_shared<scene::shape::Path>();
            selection_->setManaged(false);
            selection_->setMouseTransparent(true);
            selection_->setStroke(nullptr);
            selection_->setFill(selectionColor_);
            getChildren().add(0, selection_);
        }
        placeSelection();
    }

    void EmojiFlow::placeSelection()
    {
        if (selection_)
            selection_->getElements().setAll(start_ < end_ ? rangeShape(start_, end_) : scene::text::PathElements());
    }

    std::optional<geometry::Bounds> EmojiFlow::selectionBounds() const { return selection_ && start_ < end_ ? std::optional(selection_->getBoundsInParent()) : std::nullopt; }

    void EmojiFlow::layoutChildren()
    {
        TextFlow::layoutChildren();
        for (const auto& [weakPlace, weakView] : pictures_)
        {
            const auto place = weakPlace.lock();
            const auto view = weakView.lock();
            if (!place || !view)
                continue;
            const auto box = place->getBoundsInParent();
            const auto size = view->getLayoutBounds();
            view->relocate(box.getCenterX() - size.getWidth() / 2, box.getCenterY() - size.getHeight() / 2);
        }
        placeSelection(); // the lines may have been broken in other places
    }
}
