#pragma once

#include "ui/Ui.hpp"

namespace cnaui::scene::image
{
    class Image;
    class ImageView;
}

namespace treemd::ui
{
    /// Makes the signs known that the fonts of CNAUI do not have: the bundled font Noto Emoji, in one colour. CNAUI then
    /// finds it for every text, also in the editor. Called once at the start.
    void loadEmojiFont();

    /// The picture of an emoji in colours, from the font Noto Color Emoji of the system; nullptr if the font is not there
    /// or does not have it. CNAUI cannot draw such fonts itself.
    [[nodiscard]] std::shared_ptr<scene::image::Image> emojiPicture(const std::string& emoji);

    /// A paragraph of text with emoji in colours: a transparent letter keeps the place of each picture in the line.
    class EmojiFlow : public TextFlow
    {
    public:
        /// Adds a text that is no emoji, or one without a picture.
        void addText(const std::shared_ptr<Text>& text) { getChildren().add(text); }
        /// @p place is what @p picture is drawn over; its font says how large.
        void addPicture(const std::shared_ptr<Text>& place, const std::shared_ptr<scene::image::Image>& picture);

    protected:
        void layoutChildren() override;

    private:
        std::vector<std::pair<std::weak_ptr<Text>, std::weak_ptr<scene::image::ImageView>>> pictures_;
    };
}
