#pragma once

#include <array>
#include <filesystem>
#include <map>

#include "core/Markdown.hpp"
#include "ui/Emoji.hpp"
#include "ui/PreviewSelection.hpp"
#include "ui/Ui.hpp"

namespace cnaui::scene::image
{
    class Image;
    class ImageView;
}

namespace treemd::ui
{
    class WebPicture;

    /// Shows a markdown text: headings, paragraphs with styled letters, lists with check boxes, quotations, code,
    /// tables, pictures and links. It is built from nodes of CNAUI, a paragraph being a TextFlow. The text can be selected
    /// and copied, but not changed.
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
            std::string title; ///< of the note that was found, to show a link that has no text of its own; with the heading, if it has one
            friend bool operator==(const Target&, const Target&) = default;
        };

        /// A picture that is shown.
        struct Picture
        {
            std::string target; ///< as edit::picturesOf() tells it
            int number = 0;     ///< among those of the text with the same target
            std::shared_ptr<scene::image::Image> image;
            double width = 0; ///< its own
            int chosen = 0;   ///< that the text gives it; 0 if none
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
            /// The picture at an address of the web; nullptr if it shall not be loaded.
            std::function<std::shared_ptr<WebPicture>(const std::string& address)> webPicture;
            /// A picture was clicked with the left or with the right button of the mouse.
            std::function<void(const Picture& picture)> showPicture;
            std::function<void(const Picture& picture, double screenX, double screenY)> pictureMenu;
            std::function<Target(const std::string& target)> lookUp;
            /// The text of a block of code was put on the clipboard with its button.
            std::function<void()> codeCopied;
            /// What is shown in place of a block of code with this word behind the ```, if it is not to be shown as code.
            std::function<std::optional<md::Block>(const std::string& info, const std::string& code)> replaceCode;
            /// Whether a block with this word behind the ``` can be run, and what its button does.
            std::function<bool(const std::string& info)> canRun;
            std::function<void(const std::string& info, const std::string& code)> run;
        };

        MarkdownView();
        void setCallbacks(Callbacks callbacks) { callbacks_ = std::move(callbacks); }
        /// Shows a text. Blocks at its beginning and end that are as before stay as they are, so that typing into a long
        /// text is quick and the pictures are not read again.
        void setMarkdown(std::string_view markdown);
        /// Makes everything anew.
        void renderAgain();
        /// Asks again where the links lead, which files are there and what stands in the place of code, and makes anew what has changed.
        void refreshLinks();
        /// The same for what replaceCode() gives, which is all that a text elsewhere can change.
        void refreshCode();
        /// Forgets the text. The next one may be that of another note, whose files are others although they have the
        /// same names.
        void reset();
        /// The text that is shown.
        [[nodiscard]] const std::string& getMarkdown() const { return markdown_; }
        struct Look
        {
            double fontSize = 14; ///< of a paragraph; headings and code follow
            Color text, link, missing, code, codeBlock, selection;
            std::array<Color, 6> headings;
            std::array<Color, 10> syntax; ///< by code::Kind
            friend bool operator==(const Look&, const Look&) = default;
        };
        /// The look for the settings.
        [[nodiscard]] static Look lookOf(const Settings& settings);
        void setLook(const Look& look);
        [[nodiscard]] PreviewSelection& selection() { return selection_; }
        /// A place in the source and how far down it is shown.
        struct Anchor
        {
            std::size_t offset = 0;
            double y = 0;
        };
        /// The beginnings of the blocks, from top to bottom.
        [[nodiscard]] std::vector<Anchor> anchors() const;

    private:
        struct Style
        {
            bool bold = false, italic = false, strike = false, code = false;
            double size = 14;
            Color color;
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
        class PictureNode;
        /// @p target and @p chosen as in Picture.
        void addPicture(const std::filesystem::path& file, const std::string& target, int chosen, const Style& style, std::shared_ptr<EmojiFlow>& flow, Pane& into);
        /// A picture from the web, or a link to it until it is there. False if none shall be loaded.
        bool addWebPicture(const std::string& address, int chosen, const std::string& alt, const Style& style, std::shared_ptr<EmojiFlow>& flow, Pane& into);
        void addImage(const std::shared_ptr<scene::image::Image>& image, double width, const std::string& target, int chosen, const Style& style, Pane& into);
        [[nodiscard]] Picture pictureOf(const PictureNode& node) const;
        /// What stands for a picture that cannot be shown.
        void addPictureLink(const std::string& address, const std::string& alt, Style style, EmojiFlow& flow);
        /// Ends the paragraph: what comes next stands below it.
        void endFlow(std::shared_ptr<EmojiFlow>& flow, Pane& into);
        [[nodiscard]] std::shared_ptr<EmojiFlow> newFlow(double lineSpacing = 3) const;
        [[nodiscard]] NodePtr codeBlock(const md::Block& block, double size);
        [[nodiscard]] NodePtr list(const md::Block& block, double size);
        [[nodiscard]] NodePtr table(const md::Block& block, double size);
        void fitPictures();

        Callbacks callbacks_;
        std::string markdown_;
        std::map<std::string, Target> targets_;
        std::map<std::string, std::optional<std::filesystem::path>> files_;
        std::map<std::pair<std::string, std::string>, md::Block> replaced_; ///< what stands for a language and its code
        std::vector<md::Block> blocks_; ///< what is shown
        std::vector<int> counts_;       ///< how many nodes each of them has
        Look look_ = lookOf({});
        std::vector<std::weak_ptr<PictureNode>> pictures_;
        struct Drawn
        {
            std::filesystem::file_time_type changed;
            std::uintmax_t size = 0;
            std::weak_ptr<scene::image::Image> image;
            double width = 0;
        };
        std::map<std::filesystem::path, Drawn> drawn_; ///< the pictures that take long to read, as long as they are shown
        util::ScopedSubscription width_;
        PreviewSelection selection_{*this};
    };
}
