#pragma once

#include <array>
#include <filesystem>
#include <map>

#include "core/Markdown.hpp"
#include "ui/Emoji.hpp"
#include "ui/Ui.hpp"

namespace cnaui::scene::image
{
    class ImageView;
}

namespace treemd::ui
{
    /// Shows a markdown text: headings, paragraphs with styled letters, lists with check boxes, quotations, code,
    /// tables, pictures and links. It is built from nodes of CNAUI, a paragraph being a TextFlow.
    class MarkdownView : public VBox
    {
    public:
        /// What a link in double brackets leads to.
        struct Target
        {
            enum class State
            {
                Found,     ///< one note
                Ambiguous, ///< several notes of that title
                Missing    ///< no note
            };
            State state = State::Missing;
            std::string title; ///< of the note that was found, to show a link that has no text of its own
            friend bool operator==(const Target&, const Target&) = default;
        };

        /// What the view asks of its owner. Every function may be missing.
        struct Callbacks
        {
            /// An address of the web or of a file was clicked.
            std::function<void(const std::string& address)> openLink;
            /// A link to a note was clicked; @p newTab with the Ctrl key or the middle button.
            std::function<void(const std::string& target, bool newTab)> openWikiLink;
            /// The check box of a task was clicked; see md::Block::taskOffset.
            std::function<void(std::size_t markOffset)> toggleTask;
            /// The file behind the address of a picture or an embedded attachment, if it is a local one.
            std::function<std::optional<std::filesystem::path>(const std::string& source)> resolveFile;
            std::function<Target(const std::string& target)> lookUp;
        };

        MarkdownView();
        void setCallbacks(Callbacks callbacks) { callbacks_ = std::move(callbacks); }
        /// Shows a text. Blocks at its beginning and end that are as before stay as they are, so that typing into a long
        /// text is quick and the pictures are not read again.
        void setMarkdown(std::string_view markdown);
        /// Makes everything anew.
        void renderAgain();
        /// Asks again where the links lead and which files are there, and makes everything anew if that has changed.
        void refreshLinks();
        /// Forgets the text. The next one may be that of another note, whose files are others although they have the
        /// same names.
        void reset();
        /// The text that is shown.
        [[nodiscard]] const std::string& getMarkdown() const { return markdown_; }
        /// The size of the letters of a paragraph, which headings and code follow, and the colours of headings of level 1
        /// to 6.
        void setLook(double fontSize, const std::array<Color, 6>& headingColors);

    private:
        struct Style
        {
            bool bold = false, italic = false, strike = false, code = false;
            double size = 14;
            Color color = Color::web("#1f2328");
            std::function<void(bool newTab)> click; ///< what a click on the text does, if it is a link
            std::string tip;
        };
        /// The callbacks of these names; the answers are remembered for refreshLinks().
        [[nodiscard]] Target lookUp(const std::string& target);
        [[nodiscard]] std::optional<std::filesystem::path> resolveFile(const std::string& source);
        void addBlocks(const std::vector<md::Block>& blocks, Pane& into, double size);
        void addBlock(const md::Block& block, Pane& into, double size);
        /// The spans as paragraphs of text, with pictures between them.
        void addInline(const std::vector<md::Span>& spans, Pane& into, const Style& style);
        void walk(const std::vector<md::Span>& spans, const Style& style, std::shared_ptr<EmojiFlow>& flow, Pane& into);
        void addText(const std::string& content, const Style& style, EmojiFlow& flow);
        void addPicture(const std::filesystem::path& file, std::shared_ptr<EmojiFlow>& flow, Pane& into);
        [[nodiscard]] NodePtr list(const md::Block& block, double size);
        [[nodiscard]] NodePtr table(const md::Block& block, double size);
        void fitPictures();

        Callbacks callbacks_;
        std::string markdown_;
        std::map<std::string, Target> targets_;
        std::map<std::string, std::optional<std::filesystem::path>> files_;
        std::vector<md::Block> blocks_; ///< what is shown
        std::vector<int> counts_;       ///< how many nodes each of them has
        double fontSize_ = 14;
        std::array<Color, 6> headingColors_{};
        std::vector<std::weak_ptr<scene::image::ImageView>> pictures_;
        util::ScopedSubscription width_;
    };
}
