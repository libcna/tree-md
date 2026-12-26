#pragma once

#include "ui/Ui.hpp"

namespace cnaui::scene::image
{
    class Image;
    class ImageView;
}
namespace cnaui::scene::shape
{
    class Path;
}

namespace treemd::ui
{
    /// Makes the signs known that the fonts of CNAUI do not have: the bundled font Noto Emoji, in one colour. CNAUI then
    /// finds it for every text, also in the editor. Called once at the start.
    void loadEmojiFont();

    /// The picture of an emoji in colours, from the font Noto Color Emoji of the system; nullptr if the font is not there
    /// or does not have it. CNAUI cannot draw such fonts itself.
    [[nodiscard]] std::shared_ptr<scene::image::Image> emojiPicture(const std::string& emoji);

    /// A text that is under the mouse only where its letters are. For CNAUI that is all of its bounds, and a text that is broken
    /// into several lines would lie over what stands beside it in the first and in the last one, such as a link.
    class LineText : public Text
    {
    public:
        explicit LineText(const std::string& text) : Text(text) { setPickOnBounds(false); }
        using Text::contains;
        [[nodiscard]] bool contains(double x, double y) const override;
    };

    /// A paragraph of text with emoji in colours: a transparent letter keeps the place of each picture in the line. A part
    /// of it can be shown as selected. Places in it are bytes of what is laid out, with that letter for an emoji.
    class EmojiFlow : public TextFlow
    {
    public:
        /// Adds a text that is no emoji, or one without a picture.
        void addText(const std::shared_ptr<Text>& text);
        /// @p place is what @p picture is drawn over; its font says how large. @p emoji is the text that it stands for.
        void addPicture(const std::shared_ptr<Text>& place, const std::shared_ptr<scene::image::Image>& picture, const std::string& emoji);
        [[nodiscard]] int length() const { return length_; }
        /// The text between two places, with the emoji or with the letters that keep their places.
        [[nodiscard]] std::string text(int start, int end, bool emoji = true) const;
        void select(int start, int end);
        /// Where the selected letters are, in this node; nothing if there are none.
        [[nodiscard]] std::optional<geometry::Bounds> selectionBounds() const;
        void setSelectionColor(const Color& color) { selectionColor_ = color; }

    protected:
        void layoutChildren() override;

    private:
        struct Piece
        {
            std::string shown, emoji; ///< the latter is empty for a text
        };
        void placeSelection();
        std::vector<Piece> pieces_;
        int length_ = 0, start_ = 0, end_ = 0;
        Color selectionColor_ = Color::web("#b5d3f7");
        std::shared_ptr<scene::shape::Path> selection_; ///< behind the letters; made with the first selection
        std::vector<std::pair<std::weak_ptr<Text>, std::weak_ptr<scene::image::ImageView>>> pictures_;
    };
}
