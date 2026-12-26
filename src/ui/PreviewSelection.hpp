#pragma once

#include "ui/Emoji.hpp"
#include "ui/Ui.hpp"

namespace treemd::ui
{
    /// Lets the user select text with the mouse across all paragraphs of a page, and copy it. The nodes of CNAUI that
    /// show text cannot do that; they only tell which letter is where. A place is a paragraph and a byte in it.
    class PreviewSelection
    {
    public:
        /// Listens to the mouse on @p page, which outlives this object.
        explicit PreviewSelection(Pane& page);
        PreviewSelection(const PreviewSelection&) = delete;
        PreviewSelection& operator=(const PreviewSelection&) = delete;

        /// The paragraphs of the page have changed or are about to: nothing is selected any more.
        void forget();
        void selectAll();
        /// The selected text without marks of markdown: paragraphs have an empty line between them, the items of a list
        /// and the rows of a table a line each, and the cells a tab.
        [[nodiscard]] std::string text() const;
        /// Which of the places that were found is selected, from 1, and how many there are.
        struct Found
        {
            int index = 0, count = 0;
        };
        /// Selects the next place of a text behind what is selected, or the one before it, and goes on at the other end. Case does
        /// not count; a place lies in one paragraph. Nothing if the text is nowhere; what is selected stays then.
        std::optional<Found> find(const std::string& wanted, bool forward);
        /// Selects the place of this number, from 1, but only if there are @p count of them; else nothing is selected.
        void findSame(const std::string& wanted, Found place);
        /// Scrolls so that the beginning of what is selected can be seen, if it cannot be.
        void reveal();
        /// Puts the selected text on the clipboard. Returns whether there was any.
        bool copy() const;

    private:
        struct Paragraph
        {
            std::weak_ptr<EmojiFlow> flow;
            std::string gap; ///< what stands between the paragraph before and this one in a copied text
        };
        struct Place
        {
            std::size_t paragraph = 0;
            int at = 0;
            friend auto operator<=>(const Place&, const Place&) = default;
        };
        struct Range
        {
            Place start, end;
        };
        /// What a press selects at least: from the second and third click on whole words and paragraphs.
        enum class Unit { Letter, Word, Paragraph };

        void pressed(MouseEvent& event);
        void dragged(MouseEvent& event);
        void collect();
        void collect(const Node& node, std::string& gap);
        [[nodiscard]] Place placeAt(geometry::Point2D scene) const;
        /// The word or the paragraph around a place, or only the place.
        [[nodiscard]] Range around(Place place) const;
        void extendTo(geometry::Point2D scene);
        void select(Place start, Place end);
        [[nodiscard]] std::vector<Range> placesOf(const std::string& wanted);
        /// Scrolls on as long as the mouse is held above or below what is in sight.
        void scroll();
        [[nodiscard]] ScrollPane* scrollPane() const;

        Pane& page_;
        std::vector<Paragraph> paragraphs_; ///< from top to bottom; empty as long as nobody has asked
        Range range_;
        Range anchor_; ///< where the selection has begun
        Unit unit_ = Unit::Letter;
        geometry::Point2D pressedAt_, mouse_; ///< in the scene
        bool held_ = false;                   ///< the button was pressed on text and is still down
        bool dragging_ = false;               ///< the mouse has moved so far since then that this is no click
        std::shared_ptr<ContextMenu> menu_;
        animation::PauseTransition tick_{util::Duration(40)};
        std::vector<util::ScopedSubscription> handlers_;
    };
}
