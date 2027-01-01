#include "treemd/ui/Completion.hpp"

#include <algorithm>

#include <QApplication>
#include <QBoxLayout>
#include <QGraphicsDropShadowEffect>
#include <QMouseEvent>

namespace treemd::ui
{
    /// Lies over the other widgets of the window and goes away when something else is clicked.
    class Completion::List : public QFrame
    {
    public:
        List(QWidget* window, std::function<void(std::size_t)> choose) : QFrame(window), choose_(std::move(choose))
        {
            setClass(this, "completion");
            auto* const rows = new QVBoxLayout(this);
            rows->setContentsMargins(px(3), px(3), px(3), px(3));
            rows->setSpacing(0);
            auto* const shadow = new QGraphicsDropShadowEffect(this);
            shadow->setBlurRadius(SHADOW);
            shadow->setOffset(0, 2);
            shadow->setColor(QColor(0, 0, 0, 76));
            setGraphicsEffect(shadow);
        }
        void add(const Choice& choice)
        {
            auto* const line = row(px(14), {label(choice.title), styledLabel(choice.detail, "dim small"), spring()});
            line->layout()->setContentsMargins(px(8), px(3), px(10), px(3));
            layout()->addWidget(line);
            rows_.push_back(line);
        }
        void mark(std::size_t chosen)
        {
            for (std::size_t i = 0; i < rows_.size(); ++i)
                setClass(rows_[i], i == chosen ? "completion-row completion-chosen" : "completion-row");
        }
        static constexpr int SHADOW = 14;

    protected:
        void mousePressEvent(QMouseEvent* event) override
        {
            for (std::size_t i = 0; i < rows_.size(); ++i)
                if (rows_[i]->geometry().contains(event->position().toPoint()))
                    return choose_(i);
        }
        void showEvent(QShowEvent* event) override
        {
            QFrame::showEvent(event);
            qApp->installEventFilter(this);
        }
        void hideEvent(QHideEvent* event) override
        {
            QFrame::hideEvent(event);
            qApp->removeEventFilter(this);
        }
        bool eventFilter(QObject* watched, QEvent* event) override
        {
            if (event->type() == QEvent::MouseButtonPress)
                if (const auto* const widget = qobject_cast<QWidget*>(watched); widget != nullptr && widget != this && !isAncestorOf(widget))
                    hide();
            return false;
        }

    private:
        std::function<void(std::size_t)> choose_;
        std::vector<QWidget*> rows_;
    };

    void Completion::show(QWidget& owner, const QRect& line, std::vector<Choice> choices)
    {
        hide();
        if (choices.empty() || !owner.isVisible())
            return;
        choices_ = std::move(choices);
        chosen_ = 0;
        QWidget* const window = owner.window();
        auto* const list = new List(window, [this](std::size_t i) { choose_(Choice(choices_[i])); });
        for (const auto& choice : choices_)
            list->add(choice);
        list->mark(chosen_);
        list->adjustSize();

        const QRect place(owner.mapTo(window, line.topLeft()), line.size());
        int x = place.left(), y = place.bottom() + 1 + 3;
        if (y + list->height() + List::SHADOW > window->height() && place.top() - 3 - list->height() - List::SHADOW > 0)
            y = place.top() - 3 - list->height();
        x = std::max(0, std::min(x, window->width() - list->width() - List::SHADOW));
        list->move(x, y);
        list->raise();
        list->show();
        list_ = list;
    }

    QWidget* Completion::widget() const { return list_; }
    bool Completion::isShown() const { return list_ != nullptr && list_->isVisible(); }

    void Completion::hide()
    {
        if (list_ == nullptr)
            return;
        list_->hide();
        list_->deleteLater(); // what was clicked may be inside of it
        list_ = nullptr;
    }

    void Completion::move(int by)
    {
        const auto count = static_cast<int>(choices_.size());
        chosen_ = static_cast<std::size_t>((static_cast<int>(chosen_) + by + count) % count);
        if (list_ != nullptr)
            list_->mark(chosen_);
    }
}
