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

    void Breadcrumbs::showPart(Id treeId, const std::string& part)
    {
        const auto tree = host_.vault().store().tree(treeId);
        if (!tree)
            return show(std::nullopt);
        auto crumb = toolButton(tree->name, "Show this tree", [this, treeId] { showTree_(treeId); });
        crumb->getStyleClass().setAll("button", "crumb", "crumb-tree");
        path_->getChildren().setAll(std::vector<NodePtr>{crumb, styledLabel("›", "crumb-separator"), styledLabel(part, "crumb-current")});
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
                // As in JavaFX, a button does nothing when a key is held or another button of the mouse is used.
                crumb->setOnMouseClicked([this, id = notes[i].id](MouseEvent& event) {
                    if (event.getButton() == MouseButton::MIDDLE || (event.getButton() == MouseButton::PRIMARY && event.isControlDown()))
                        host_.later([this, id] { host_.openNote(id, true); });
                });
                crumb->setOnAction([this, id = notes[i].id] { host_.later([this, id] { host_.openNote(id, false); }); });
                parts.push_back(crumb);
            }
        }
        path_->getChildren().setAll(parts);
    }
}
