#include "ui/Breadcrumbs.hpp"

namespace treemd::ui
{
    Breadcrumbs::Breadcrumbs(Host& host, std::function<void()> back, std::function<void()> forward, std::function<void(Id)> showTree) : host_(host), showTree_(std::move(showTree))
    {
        getStyleClass().add("breadcrumbs");
        setAlignment(Pos::CENTER_LEFT);
        back_ = toolButton("◀", "Back to the note shown before (Alt+Left outside of the tree)", std::move(back));
        forward_ = toolButton("▶", "Forward again (Alt+Right outside of the tree)", std::move(forward));
        path_ = std::make_shared<HBox>(1.0);
        path_->setAlignment(Pos::CENTER_LEFT);
        HBox::setHgrow(path_, Priority::ALWAYS);
        getChildren().addAll(std::vector<NodePtr>{back_, forward_, path_});
        setHistory(false, false);
    }

    void Breadcrumbs::setHistory(bool canGoBack, bool canGoForward)
    {
        back_->setDisable(!canGoBack);
        forward_->setDisable(!canGoForward);
    }

    void Breadcrumbs::show(std::optional<Id> noteId)
    {
        std::vector<NodePtr> parts;
        const auto notes = noteId ? host_.vault().store().path(*noteId) : std::vector<NoteInfo>{};
        if (!notes.empty())
        {
            if (const auto tree = host_.vault().store().tree(notes.front().treeId))
            {
                auto crumb = toolButton(tree->name, "Show this tree", [this, id = tree->id] { showTree_(id); });
                crumb->getStyleClass().setAll("button", "crumb", "crumb-tree");
                parts.push_back(crumb);
            }
            for (std::size_t i = 0; i < notes.size(); ++i)
            {
                parts.push_back(styledLabel("›", "crumb-separator"));
                if (i + 1 == notes.size())
                {
                    parts.push_back(styledLabel(notes[i].title, "crumb-current"));
                    break;
                }
                auto crumb = std::make_shared<Button>(notes[i].title);
                crumb->setMnemonicParsing(false);
                crumb->getStyleClass().setAll("button", "crumb");
                crumb->setFocusTraversable(false);
                crumb->setTooltip(std::make_shared<Tooltip>("Go to this note (Ctrl+click: in a new tab)"));
                // The action does not know the keys that are held, so the press before it notes them.
                auto newTab = std::make_shared<bool>(false);
                crumb->addEventFilter(MouseEvent::MOUSE_PRESSED, [newTab](MouseEvent& event) { *newTab = event.isControlDown(); });
                crumb->setOnMouseClicked([this, id = notes[i].id](MouseEvent& event) {
                    if (event.getButton() == MouseButton::MIDDLE)
                        later(*this, [this, id] { host_.openNote(id, true); });
                });
                crumb->setOnAction([this, newTab, id = notes[i].id] { later(*this, [this, id, tab = *newTab] { host_.openNote(id, tab); }); });
                parts.push_back(crumb);
            }
        }
        path_->getChildren().setAll(parts);
    }
}
