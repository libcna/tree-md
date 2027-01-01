// Widgets that several parts of the window use and that Qt does not have in this form.
#pragma once

#include <QElapsedTimer>
#include <QLayout>
#include <QListWidget>
#include <QScrollArea>
#include <QSplitter>
#include <QStyledItemDelegate>
#include <QTabWidget>

#include "treemd/ui/EditorText.hpp"
#include "treemd/ui/Ui.hpp"

namespace treemd::ui
{
    /// Puts widgets beside each other and goes on in the next line when there is no room.
    class FlowLayout : public QLayout
    {
    public:
        /// @p lineSpacing is the space between the lines, if it is another one.
        explicit FlowLayout(QWidget* parent = nullptr, int spacing = 4, std::optional<int> lineSpacing = std::nullopt);
        ~FlowLayout() override;
        void addItem(QLayoutItem* item) override { items_.append(item); }
        [[nodiscard]] int count() const override { return static_cast<int>(items_.size()); }
        [[nodiscard]] QLayoutItem* itemAt(int index) const override { return items_.value(index); }
        QLayoutItem* takeAt(int index) override { return index >= 0 && index < items_.size() ? items_.takeAt(index) : nullptr; }
        [[nodiscard]] Qt::Orientations expandingDirections() const override { return {}; }
        [[nodiscard]] bool hasHeightForWidth() const override { return true; }
        [[nodiscard]] int heightForWidth(int width) const override { return arrange(QRect(0, 0, width, 0), true); }
        void setGeometry(const QRect& rect) override;
        [[nodiscard]] QSize sizeHint() const override { return minimumSize(); }
        [[nodiscard]] QSize minimumSize() const override;

    private:
        int arrange(const QRect& rect, bool isTest) const;
        QList<QLayoutItem*> items_;
        int spacing_, lineSpacing_;
    };

    /// Two or more parts with a bar between them that can be dragged.
    class Splitter : public QSplitter
    {
    public:
        explicit Splitter(Qt::Orientation orientation = Qt::Horizontal);
        /// How much of the length the first part has, from 0 to 1.
        void setDivider(double part);
        [[nodiscard]] double divider() const;

    protected:
        QSplitterHandle* createHandle() override;
        void resizeEvent(QResizeEvent* event) override;
        void showEvent(QShowEvent* event) override;

    private:
        void place();
        std::optional<double> wanted_; ///< as long as the parts have no size
        QTimer settled_;
    };

    /// Tabs with the colours of the window behind them.
    class TabWidget : public QTabWidget
    {
    public:
        explicit TabWidget(QWidget* parent = nullptr);
        /// Titles are shown as they are, also with "&".
        void setTitle(int index, const std::string& title) { setTabText(index, plain(title)); }
        [[nodiscard]] std::string title(int index) const { return str(tabText(index).replace("&&", "&")); }
        using QTabWidget::tabBar;
        /// What a click with the middle button on a tab does.
        void setOnMiddleClick(std::function<void(int index)> action) { onMiddleClick_ = std::move(action); }
        bool eventFilter(QObject* watched, QEvent* event) override;

    protected:
        void paintEvent(QPaintEvent* event) override;

    private:
        /// All tabs, for when there is no room for them side by side.
        void showList(QPoint screen);
        std::function<void(int)> onMiddleClick_;
        QWidget* listButton_ = nullptr;
    };

    /// A button with a menu and an arrow at its right side.
    class MenuButton : public QPushButton
    {
    public:
        explicit MenuButton(const std::string& text = {});
        [[nodiscard]] QSize sizeHint() const override;
        [[nodiscard]] QSize minimumSizeHint() const override;

    protected:
        void paintEvent(QPaintEvent* event) override;
    };

    /// A part of a line of a list.
    struct Run
    {
        enum class Look
        {
            Plain,
            Bold,
            Dim,
            Small, ///< dim and small
            Soft,
            SoftBold,
            Path ///< as Small, but cut in its middle when it is too long
        };
        std::string text;
        Look look = Look::Plain;
    };
    /// What a row of a list shows: some lines, each of some parts. A line that is too long is cut at its end.
    struct Row
    {
        std::vector<std::vector<Run>> lines;
        std::string end = {}; ///< small and dim, at the right side of the first line
        std::vector<Run> snippet = {}; ///< a small text below them, broken into as many lines as it needs; see snippetRuns()
    };

    /// A list whose rows have several lines, with a text for when it is empty. The text of an item (Qt::DisplayRole) is that
    /// of the first line.
    class RowList : public QListWidget
    {
    public:
        explicit RowList(const std::string& placeholder = {});
        void setPlaceholder(const std::string& text);
        /// Adds a row at the end. @p value comes back from dataAt(row).
        QListWidgetItem* add(const Row& row, const QVariant& value = {});
        /// Another content for a row that is there.
        void change(int index, const Row& row);
        [[nodiscard]] static const Row& rowOf(const QModelIndex& index);
        [[nodiscard]] QVariant dataAt(int row) const { return row >= 0 && row < count() ? item(row)->data(DATA) : QVariant(); }
        /// Of the row that is selected; invalid without one.
        [[nodiscard]] QVariant chosen() const { return selectedItems().isEmpty() ? QVariant() : selectedItems().front()->data(DATA); }
        [[nodiscard]] Id chosenId() const { return chosen().toLongLong(); }
        static constexpr int DATA = Qt::UserRole, ROW = Qt::UserRole + 1;
        /// Typing does not choose rows.
        void keyboardSearch(const QString&) override {}

    protected:
        void resizeEvent(QResizeEvent* event) override;
        void paintEvent(QPaintEvent* event) override;
        /// The whole text of a row whose lines are cut, while the pointer rests on it.
        bool viewportEvent(QEvent* event) override;

    private:
        QString placeholder_;
    };
    /// Paints the rows of a RowList.
    class RowDelegate : public QStyledItemDelegate
    {
    public:
        using QStyledItemDelegate::QStyledItemDelegate;
        void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
        [[nodiscard]] QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override;
    };
    /// The lines of a row that is this wide, if one of them has no room; else nothing.
    [[nodiscard]] std::string textOfCut(const Row& row, const QFont& font, int width);
    /// The pieces of a text as the search gives it, on one line and with what stands between \x01 and \x02 in bold letters.
    [[nodiscard]] std::vector<Run> snippetRuns(const std::string& snippet);

    /// A label whose text is cut at its end when there is no room for it.
    [[nodiscard]] QLabel* cutLabel(const std::string& text, const std::string& names = {});
    /// A text that is clicked like a link; it is cut in the same way.
    [[nodiscard]] QPushButton* linkButton(const std::string& text, std::function<void()> action = {});

    /// A field of several lines, with the round box of a field. Enter is a new line in it.
    class TextArea : public PlainField
    {
    public:
        explicit TextArea(const std::string& prompt = {}, bool isMonospaced = false);
        /// Not larger than it was told to be at least; Qt would make it larger.
        [[nodiscard]] QSize sizeHint() const override { return minimumSize().isEmpty() ? QPlainTextEdit::sizeHint() : minimumSize(); }

    protected:
        bool event(QEvent* event) override;
    };

    /// A ring of dots that turns as long as it is shown: something is being done, and nobody knows for how long.
    class Spinner : public QWidget
    {
    public:
        explicit Spinner(int size);

    protected:
        void paintEvent(QPaintEvent* event) override;
        void showEvent(QShowEvent* event) override;
        void hideEvent(QHideEvent* event) override;

    private:
        QTimer timer_;
        QElapsedTimer since_;
    };

    /// A widget of another kind that would like to have this size, such as a list in a dialog. The user can make it smaller.
    template <typename T>
    class Sized : public T
    {
    public:
        template <typename... Arguments>
        explicit Sized(QSize size, Arguments&&... arguments) : T(std::forward<Arguments>(arguments)...), size_(size)
        {
        }
        [[nodiscard]] QSize sizeHint() const override { return size_; }

    private:
        QSize size_;
    };

    /// A pane that scrolls its content upright, and is as wide as it. Without a frame.
    class ScrollColumn : public QScrollArea
    {
    public:
        explicit ScrollColumn(QWidget* content, const std::string& names = {});
        bool eventFilter(QObject* watched, QEvent* event) override;

    protected:
        void resizeEvent(QResizeEvent* event) override;

    private:
        /// Shows the bar only if the content does not fit without it. Left to itself Qt keeps one that is there, as the content is
        /// higher in the room that the bar leaves.
        void updateBar();
    };
}

Q_DECLARE_METATYPE(treemd::ui::Row)
