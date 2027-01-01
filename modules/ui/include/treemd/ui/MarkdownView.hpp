#pragma once

#include <array>
#include <filesystem>
#include <map>

#include <QElapsedTimer>
#include <QPixmap>
#include <QTextEdit>
#include <QTextTable>

#include "treemd/core/Markdown.hpp"
#include "treemd/ui/Ui.hpp"

namespace treemd::ui
{
    class WebPicture;

    /// Shows a markdown text: headings, paragraphs with styled letters, lists with check boxes, quotations, code,
    /// tables, pictures and links. The text can be selected and copied, but not changed. It is one QTextDocument; what
    /// that cannot show by itself (round boxes, the line beside a quotation, check boxes) is painted around and into it.
    ///
    /// The view scrolls itself. What is measured in pixels from the top of the whole text, as anchors() and contentHeight()
    /// are, is in the unit of verticalScrollBar(): its value is what is at the upper edge, and viewport()->height() pixels are in
    /// sight. verticalScrollBar()->valueChanged tells that the user has scrolled, and documentSizeChanged of
    /// document()->documentLayout() that the text got another height, also when a picture has come.
    ///
    /// The keys Ctrl+C and Ctrl+A and those that scroll are heard here. A wheel with Ctrl is left to whom the view belongs to.
    class MarkdownView : public QTextEdit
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
            QImage image;
            double width = 0; ///< its own
            int chosen = 0;   ///< that the text gives it; 0 if none
        };

        /// What the view asks of its owner. Every function may be missing.
        struct Callbacks
        {
            /// An address of the web or of a file was clicked.
            std::function<void(const std::string& address)> openLink;
            /// A link to a note was clicked; @p newTab with the Ctrl key or the middle button. @p from as in md::Span.
            std::function<void(const std::string& target, const std::string& from, bool newTab)> openWikiLink;
            /// The check box of a task was clicked; see md::Block::taskOffset. SourcePlace::UNKNOWN for one of another text, which
            /// stays as it is.
            std::function<void(std::size_t markOffset)> toggleTask;
            /// The file behind the address of a picture or an embedded attachment, if it is a local one.
            std::function<std::optional<std::filesystem::path>(const std::string& source)> resolveFile;
            /// The picture at an address of the web; nullptr if it shall not be loaded.
            std::function<std::shared_ptr<WebPicture>(const std::string& address)> webPicture;
            /// A picture was clicked with the left or with the right button of the mouse.
            std::function<void(const Picture& picture)> showPicture;
            std::function<void(const Picture& picture, QPoint screen)> pictureMenu;
            std::function<Target(const std::string& target, const std::string& from)> lookUp;
            /// The text of a block of code was put on the clipboard with its button.
            std::function<void()> codeCopied;
            /// What is shown in place of a block of code, or of a paragraph that embeds something, if it is not to be shown as it is.
            /// It is asked for the blocks of the text, not for those that it gives itself.
            std::function<std::optional<core::md::Block>(const core::md::Block& block)> replace;
            /// Whether a block with this word behind the ``` can be run, and what its button does.
            std::function<bool(const std::string& info)> canRun;
            std::function<void(const std::string& info, const std::string& code)> run;
        };

        MarkdownView();
        ~MarkdownView() override;
        void setCallbacks(Callbacks callbacks) { callbacks_ = std::move(callbacks); }
        /// Shows a text. Blocks at its beginning and end that are as before stay as they are, so that typing into a long
        /// text is quick and the pictures are not read again.
        void setMarkdown(std::string_view markdown);
        /// Makes everything anew.
        void renderAgain();
        /// Asks again where the links lead, which files are there and what replaces blocks, and makes anew what has changed.
        void refreshLinks();
        /// The same for what replace() gives, which is all that a text elsewhere can change.
        void refreshReplaced();
        /// Forgets the text. The next one may be that of another note, whose files are others although they have the
        /// same names.
        void reset();
        /// The text that is shown.
        [[nodiscard]] const std::string& getMarkdown() const { return markdown_; }
        struct Look
        {
            double fontSize = 14; ///< of a paragraph; headings and code follow
            QColor text, link, missing, code, codeBlock, selection;
            std::array<QColor, 6> headings;
            std::array<QColor, 10> syntax; ///< by code::Kind
            friend bool operator==(const Look&, const Look&) = default;
        };
        /// The look for the settings.
        [[nodiscard]] static Look lookOf(const core::Settings& settings);
        void setLook(const Look& look);
        /// A place in the source and how far down it is shown, in pixels from the top of the whole text.
        struct Anchor
        {
            std::size_t offset = 0;
            double y = 0;
        };
        /// The beginnings of the blocks, from top to bottom.
        [[nodiscard]] std::vector<Anchor> anchors() const;
        /// How high the whole text is, with the room around it.
        [[nodiscard]] double contentHeight() const;
        /// For a view in a column that scrolls, such as an answer in a talk: it is always as high as its text, without a frame
        /// and without a bar, and has only this room around the text. The wheel is left to the column.
        void showWhole(const QMargins& around);

        /// @name Selecting and finding
        /// The selected text is copied without marks of markdown: paragraphs have an empty line between them, the items of a list
        /// and the rows of a table a line each, and the cells a tab. A right click offers to copy and to select all.
        /// @{
        [[nodiscard]] std::string selectedText() const;
        /// Puts the selected text on the clipboard. Returns whether there was any.
        bool copySelected() const;
        /// Selects the text of all blocks. This is not the one of QTextEdit, which knows nothing of the selection of this view.
        void selectAll();
        void forgetSelection();
        /// Which of the places that were found is selected, from 1, and how many there are.
        struct Found
        {
            int index = 0, count = 0;
        };
        /// Selects the next place of a text behind what is selected, or the one before it, and goes on at the other end. Case does
        /// not count; a place lies in one paragraph. Nothing if the text is nowhere; what is selected stays then.
        std::optional<Found> findText(const std::string& wanted, bool forward);
        /// Selects the place of this number, from 1, but only if there are @p count of them; else nothing is selected.
        void findSame(const std::string& wanted, Found place);
        /// Scrolls so that the beginning of what is selected can be seen, if it cannot be.
        void reveal();
        /// @}

        /// @name Where things are
        /// What is shown and is no letters, from top to bottom, with its place in the coordinates of viewport().
        /// @{
        struct ShownPicture
        {
            QRect box;
            Picture picture;
        };
        [[nodiscard]] std::vector<ShownPicture> pictures() const;
        [[nodiscard]] std::vector<QRect> checkBoxes() const;
        [[nodiscard]] std::vector<QRect> codeBlocks() const;
        /// @}

    protected:
        void paintEvent(QPaintEvent* event) override;
        void resizeEvent(QResizeEvent* event) override;
        void scrollContentsBy(int dx, int dy) override;
        bool viewportEvent(QEvent* event) override;
        void mousePressEvent(QMouseEvent* event) override;
        void mouseDoubleClickEvent(QMouseEvent* event) override { mousePressEvent(event); }
        void mouseMoveEvent(QMouseEvent* event) override;
        void mouseReleaseEvent(QMouseEvent* event) override;
        void focusInEvent(QFocusEvent* event) override;
        void contextMenuEvent(QContextMenuEvent* event) override;
        void wheelEvent(QWheelEvent* event) override;
        void keyPressEvent(QKeyEvent* event) override;

    private:
        /// What a click on a link does, and what is told beside the pointer.
        struct Link
        {
            std::function<void(bool newTab)> click;
            std::string tip;
            bool toNote = false; ///< to one that there is, so that it can be opened in a new tab
        };
        /// What is painted and is no text: it belongs to some paragraphs of a part.
        struct Mark
        {
            enum class Kind
            {
                CodeBox,
                QuoteBar,
                HeadingRule, ///< the line below a heading
                Rule,        ///< a line between paragraphs
                Label,       ///< the dot or the number of an item
                CheckBox,
                Picture
            };
            Kind kind = Kind::Rule;
            int first = 0, last = 0;      ///< the paragraphs, counted from the beginning of the part
            double above = 0, below = 0;  ///< how much higher and lower than these it is
            double left = 0, width = 0;   ///< from the left edge of the text; a width of 0 goes to its right edge
            std::string text;             ///< of a Label; the code of a CodeBox
            std::string info;             ///< of a CodeBox: the word behind the ```
            double size = 0;              ///< of the letters of a Label
            bool checked = false;
            std::size_t taskOffset = 0;
            // Of a picture. It has a paragraph of its own, which is as high as it.
            std::string target;
            QImage image;
            double ownWidth = 0;
            int chosen = 0;
            std::optional<Link> link;     ///< what it leads to; else it is shown large
            mutable QPixmap scaled;       ///< as it was painted
        };
        /// A paragraph of the document, which may stand for a picture or for nothing.
        struct Line
        {
            bool isText = false;  ///< can be selected and found
            QString text;         ///< what is selected and found, letter for letter; the document shows other signs for some
            std::string gap;      ///< what is between it and the text before it when both are copied
            double height = 0;    ///< if it stands for something that is not text
            double low = 0;       ///< how much lower than its letters it ends
        };
        /// A table. Its columns are as wide as their contents and get narrower if the page has not enough room.
        struct Table
        {
            QPointer<QTextTable> grid;
            int first = 0, last = 0; ///< its paragraphs
            double left = 0;
            std::vector<double> wanted;          ///< how wide the columns would be for their texts
            std::vector<std::pair<std::size_t, std::size_t>> pictures; ///< columns and marks in them
            std::vector<std::vector<int>> cells; ///< by rows: the first paragraph of each cell
            int headers = 0;                     ///< how many rows at the top are the head
        };
        /// What a block of the text has become: some paragraphs that follow each other.
        struct Part
        {
            core::md::Block block;
            int first = 0; ///< the number of the first paragraph in the document
            std::vector<Line> lines;
            std::vector<Mark> marks;
            std::vector<Link> links;
            std::vector<Table> tables;
            double head = 0;     ///< the room that it wants above its first paragraph
            double margin = 0;   ///< the part of it that is outside of the block
            double tail = 0;     ///< the room that it wants below its last one
            double trailing = 0; ///< the room that Qt leaves below that by itself
            std::vector<std::shared_ptr<void>> kept; ///< the pictures of the web that it shows, and what waits for them
        };
        class Builder;
        /// Where the mouse can click something.
        struct Spot
        {
            enum class Kind
            {
                None,
                Link,
                CheckBox,
                Picture
            };
            Kind kind = Kind::None;
            const Part* part = nullptr;
            std::size_t index = 0; ///< of the link or the mark
            friend bool operator==(const Spot&, const Spot&) = default;
        };
        /// Places in the document. A selection begins and ends in paragraphs of text.
        struct Range
        {
            int start = 0, end = 0;
        };
        /// What a press selects at least: from the second and third click on whole words and paragraphs.
        enum class Unit
        {
            Letter,
            Word,
            Paragraph
        };

        // --- making the document ---
        /// Puts other blocks in the place of the parts from @p from to @p to. The others are not touched.
        void replaceParts(std::size_t from, std::size_t to, std::vector<core::md::Block> blocks);
        /// Makes a part anew out of its block.
        void remake(const Part& part);
        /// Gives the parts from @p from to @p to the right distance to what is before them, and also the one behind them.
        void joinParts(std::size_t from, std::size_t to);
        void setHeight(const QTextBlock& block, double height);
        /// The room around the text.
        void setEdges();
        /// The bar gets to know how high the text is now.
        void settle(int value);
        /// The callbacks of these names; the answers are remembered for refreshLinks().
        [[nodiscard]] Target lookUp(const std::string& target, const std::string& from);
        [[nodiscard]] std::optional<std::filesystem::path> resolveFile(const std::string& source);
        struct Drawn;
        /// The picture in a file; nullptr and perhaps a @p reason if it cannot be shown.
        [[nodiscard]] const Drawn* draw(const std::filesystem::path& file, std::string& reason);

        // --- sizes that depend on the width of the page ---
        [[nodiscard]] double fitted(const Mark& picture) const; ///< how wide it is shown
        [[nodiscard]] double heightOf(const Mark& picture) const;
        void setWidths(const Part& part, const Table& table) const;
        void fitAll();

        // --- where what is ---
        // A paragraph is told by its part and its number there. All places are in the whole text, if nothing else is said.
        [[nodiscard]] QTextBlock blockOf(const Part& part, int line) const;
        [[nodiscard]] double topOf(const Part& part, int line) const;
        [[nodiscard]] double topOf(const Part& part) const;
        [[nodiscard]] double bottomOf(const Part& part, int line) const;
        [[nodiscard]] double bottomOf(const Table& table) const;
        /// The number of the last part that begins above a height; 0 if there is none.
        [[nodiscard]] std::size_t partAt(double y) const;
        [[nodiscard]] QPointF inText(QPointF place) const;
        [[nodiscard]] QRect inView(const QRect& box) const;
        /// The place of a mark, on whole pixels.
        [[nodiscard]] QRect boxOf(const Part& part, const Mark& mark) const;
        [[nodiscard]] std::vector<QRect> boxesOf(Mark::Kind kind) const; ///< in the viewport
        [[nodiscard]] Picture pictureOf(const Part& part, std::size_t mark) const;
        [[nodiscard]] Spot spotAt(QPoint place) const; ///< in the viewport
        /// The room of a paragraph, as wide as the page or its cell.
        [[nodiscard]] QRectF textBox(const QTextBlock& block) const;
        [[nodiscard]] bool isOverText(QPointF place) const;

        void paintMarks(QPainter& painter, const Part& part) const;
        void paintTable(QPainter& painter, const Part& part, const Table& table) const;
        /// Shows what the mouse is over at a place of the viewport: the pointer, and the buttons of a block of code.
        void look(QPoint place);
        void placeButtons();
        void copyCode(const std::string& info, const std::string& code);
        void runCode(const std::string& info, const std::string& code);

        // --- selecting ---
        /// The place in the text that is nearest; -1 if there is no text.
        [[nodiscard]] int placeAt(QPointF place) const;
        /// The word or the paragraph around a place, or only the place.
        [[nodiscard]] Range around(int place) const;
        void extendTo(QPoint screen);
        void select(Range range);
        [[nodiscard]] std::vector<Range> placesOf(const std::string& wanted) const;
        /// Scrolls on as long as the mouse is held above or below what is in sight.
        void scrollOn();
        /// What scrolls: this view, or the pane around it if it is shown as a whole.
        [[nodiscard]] QAbstractScrollArea* pane() const;

        Callbacks callbacks_;
        std::string markdown_;
        std::map<std::pair<std::string, std::string>, Target> targets_; ///< by the target and the note that it stands in
        std::map<std::string, std::optional<std::filesystem::path>> files_;
        std::vector<std::pair<core::md::Block, core::md::Block>> replaced_; ///< blocks of the text, and what is shown in their places
        std::vector<std::unique_ptr<Part>> parts_;              ///< what is shown
        Look look_ = lookOf({});
        double scale_ = 0; ///< of the interface when the parts were made
        std::pair<int, int> fittedTo_; ///< the widths of the view and of its page when pictures and tables were fitted
        QMargins around_;
        std::optional<QMargins> whole_; ///< see showWhole()
        struct Drawn
        {
            std::filesystem::file_time_type changed;
            std::uintmax_t size = 0;
            QImage image;
            double width = 0;
            bool isUsed = false;
        };
        std::map<std::filesystem::path, Drawn> drawn_; ///< the files of the pictures, as long as they are shown

        Range range_;
        Range anchor_; ///< where the selection has begun
        Unit unit_ = Unit::Letter;
        QPoint pressedAt_; ///< in the viewport
        QPoint mouse_;     ///< on the screen
        QElapsedTimer sincePress_;
        int clicks_ = 0;
        Spot pressed_;
        bool held_ = false;     ///< the button was pressed on text and is still down
        bool dragging_ = false; ///< the mouse has moved so far since then that this is no click
        QTimer tick_;

        QWidget* buttons_ = nullptr; ///< of the block of code below the mouse; they lie over it
        QPushButton* run_ = nullptr;
        QPushButton* copy_ = nullptr;
        const Part* codePart_ = nullptr;
        std::size_t codeMark_ = 0;
    };
}
