#include "treemd/ui/Breadcrumbs.hpp"

#include <QHBoxLayout>
#include <QMouseEvent>

namespace treemd::ui
{
    using namespace treemd::core;
    namespace
    {
        /// A part of the path that is a note. With Ctrl or the middle button it opens a tab of its own.
        class Crumb : public QPushButton
        {
        public:
            Crumb(const std::string& title, std::function<void(bool newTab)> open) : QPushButton(plain(title)), open_(std::move(open))
            {
                setClass(this, "crumb");
                setFocusPolicy(Qt::NoFocus);
                setTip(this, "Go to this note (Ctrl+click: in a new tab)");
            }

        protected:
            void mouseReleaseEvent(QMouseEvent* event) override
            {
                const bool isPressed = isDown() || event->button() == Qt::MiddleButton;
                setDown(false);
                if (isPressed && rect().contains(event->position().toPoint()) && (event->button() == Qt::LeftButton || event->button() == Qt::MiddleButton))
                    open_(event->button() == Qt::MiddleButton || event->modifiers() & Qt::ControlModifier);
            }

        private:
            std::function<void(bool)> open_;
        };
    }

    Breadcrumbs::Breadcrumbs(Host& host, std::function<void()> back, std::function<void()> forward, std::function<void(Id)> showTree) : host_(host), showTree_(std::move(showTree))
    {
        setClass(this, "breadcrumbs");
        auto* line = new QHBoxLayout(this);
        line->setContentsMargins(px(8), px(4), px(8), px(4));
        line->setSpacing(2);
        back_ = toolButton("◀", "Back to the note shown before (Alt+Left outside of the tree)", std::move(back));
        forward_ = toolButton("▶", "Forward again (Alt+Right outside of the tree)", std::move(forward));
        line->addWidget(back_);
        line->addWidget(forward_);
        path_ = new QHBoxLayout;
        path_->setSpacing(1);
        line->addLayout(path_, 1);
        // A long path does not make the window wider.
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        setHistory(false, false);
    }

    void Breadcrumbs::setHistory(bool canGoBack, bool canGoForward)
    {
        back_->setEnabled(canGoBack);
        forward_->setEnabled(canGoForward);
    }

    QWidget* Breadcrumbs::treeCrumb(const Tree& tree)
    {
        auto* crumb = toolButton(tree.name, "Show this tree", [this, id = tree.id] { showTree_(id); });
        setClass(crumb, "crumb crumb-tree");
        return crumb;
    }

    void Breadcrumbs::show(const std::vector<QWidget*>& parts)
    {
        clear(path_);
        for (QWidget* part : parts)
        {
            if (part != parts.front())
                path_->addWidget(styledLabel("›", "crumb-separator"));
            path_->addWidget(part);
        }
        path_->addStretch(1);
    }

    void Breadcrumbs::showPart(Id treeId, const std::string& part)
    {
        if (const auto tree = host_.vault().store().tree(treeId))
            show({treeCrumb(*tree), styledLabel(part, "crumb-current")});
        else
            show(std::nullopt);
    }

    void Breadcrumbs::show(std::optional<Id> noteId)
    {
        std::vector<QWidget*> parts;
        const auto notes = noteId ? host_.vault().store().path(*noteId) : std::vector<NoteInfo>{};
        if (!notes.empty())
        {
            if (const auto tree = host_.vault().store().tree(notes.front().treeId))
                parts.push_back(treeCrumb(*tree));
            for (std::size_t i = 0; i + 1 < notes.size(); ++i)
                parts.push_back(new Crumb(notes[i].title, [this, id = notes[i].id](bool newTab) { host_.later([this, id, newTab] { host_.openNote(id, newTab); }); }));
            parts.push_back(styledLabel(notes.back().title, "crumb-current"));
        }
        show(parts);
    }
}
