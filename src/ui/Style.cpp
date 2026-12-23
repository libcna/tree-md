#include "ui/Ui.hpp"

namespace treemd::ui
{
    namespace
    {
        constexpr const char* CSS = R"css(
.tool-button { -fx-background-color: transparent; -fx-background-insets: 0; -fx-background-radius: 3; -fx-border-color: transparent; -fx-padding: 3 7 3 7; }
.tool-button:hover { -fx-background-color: #dde2e9; }
.tool-button:armed { -fx-background-color: #c6ced8; }
.tool-button:selected { -fx-background-color: #cdd9ea; }
.tool-button:focused { -fx-background-color: transparent; -fx-background-insets: 0; }
.tool-button:focused:hover { -fx-background-color: #dde2e9; }

.note-header { -fx-padding: 6 8 2 8; -fx-background-color: white; }
.note-title { -fx-font-size: 20px; -fx-font-weight: bold; -fx-background-color: transparent; -fx-background-insets: 0; -fx-border-color: transparent; -fx-padding: 4 2 4 2; }
.note-title:focused { -fx-background-color: #f3f6fa; }
.markdown-bar { -fx-padding: 2 6 2 6; -fx-spacing: 1; -fx-background-color: #f6f7f9; -fx-border-color: #dcdfe4 transparent #dcdfe4 transparent; }
.editor { -fx-background-insets: 0; -fx-background-radius: 0; -fx-border-color: transparent; }
.find-bar { -fx-padding: 4 8 4 8; -fx-spacing: 6; -fx-background-color: #fbf6dd; -fx-border-color: transparent transparent #e5dca8 transparent; }

.lock-icon { -fx-shape: "M2,5 L2,3.5 A3,3.5 0 0 1 8,3.5 L8,5 L9,5 L9,11 L1,11 L1,5 Z M3.4,5 L6.6,5 L6.6,3.5 A1.6,2 0 0 0 3.4,3.5 Z"; -fx-background-color: #8a6d1d;
    -fx-min-width: 8; -fx-pref-width: 8; -fx-max-width: 8; -fx-min-height: 11; -fx-pref-height: 11; -fx-max-height: 11; }
.tree-cell:selected .lock-icon { -fx-background-color: #5c4a14; }
.tree-view:focused .tree-cell:selected .lock-icon { -fx-background-color: white; }
.protected-text { -fx-text-fill: #4b5563; }

.breadcrumbs { -fx-padding: 3 8 3 8; -fx-spacing: 2; -fx-background-color: #f1f3f6; -fx-border-color: transparent transparent #d5d9df transparent; }
.crumb { -fx-background-color: transparent; -fx-background-insets: 0; -fx-background-radius: 3; -fx-border-color: transparent; -fx-padding: 2 5 2 5; -fx-text-fill: #1c5fb0; }
.crumb:hover { -fx-background-color: #dfe6f1; }
.crumb-tree { -fx-text-fill: #4b5563; }
.crumb-current { -fx-font-weight: bold; -fx-padding: 2 5 2 5; }
.crumb-separator { -fx-text-fill: #9aa1ab; }

.status-bar { -fx-padding: 3 10 3 10; -fx-spacing: 14; -fx-background-color: #f1f3f6; -fx-border-color: #d5d9df transparent transparent transparent; }
.dim { -fx-text-fill: #6b7280; }
.small { -fx-font-size: 11px; }

.side-bar { -fx-background-color: #f8f9fb; }
.side-tools { -fx-padding: 4 6 4 6; -fx-spacing: 2; }
.side-heading { -fx-font-weight: bold; -fx-text-fill: #374151; -fx-padding: 8 0 2 0; }
.details { -fx-padding: 4 10 12 10; -fx-spacing: 4; -fx-background-color: #fafbfc; }
.tag-chip { -fx-background-color: #dfe9f9; -fx-background-radius: 9; -fx-padding: 0 2 0 8; -fx-spacing: 0; }
.chip-remove { -fx-background-color: transparent; -fx-background-insets: 0; -fx-border-color: transparent; -fx-padding: 1 5 1 4; -fx-text-fill: #55607a; }
.chip-remove:hover { -fx-text-fill: #b42318; }
.tag-button { -fx-background-color: #dfe9f9; -fx-background-insets: 0; -fx-background-radius: 9; -fx-border-color: transparent; -fx-padding: 2 9 2 9; }
.tag-button:hover { -fx-background-color: #c9daf5; }
.link-button { -fx-background-color: transparent; -fx-background-insets: 0; -fx-border-color: transparent; -fx-padding: 1 0 1 0; -fx-text-fill: #1c5fb0; }
.link-button:hover { -fx-underline: true; }
.snippet { -fx-fill: #374151; }
.list-view:focused .list-cell:selected .dim { -fx-text-fill: #dbe7f7; }
.list-view:focused .list-cell:selected .snippet { -fx-fill: white; }
.hit-title { -fx-font-weight: bold; }

.preview-scroll { -fx-background: white; }
.details-scroll { -fx-background: #fafbfc; }
.diff { -fx-background-color: white; -fx-padding: 6 0 6 0; }
.diff-line { -fx-padding: 0 8 0 8; }
.diff-added { -fx-background-color: #e3f4e4; }
.diff-removed { -fx-background-color: #fbe6e4; }
.diff-gap { -fx-background-color: #eef1f5; -fx-padding: 2 8 2 8; }
.md-view { -fx-padding: 14 20 28 20; -fx-spacing: 10; -fx-background-color: white; }
.md-code-block { -fx-background-color: #f3f4f6; -fx-background-radius: 4; -fx-border-color: #e0e3e8; -fx-border-radius: 4; -fx-padding: 8 10 8 10; }
.md-quote { -fx-border-color: transparent transparent transparent #c3cad3; -fx-border-width: 0 0 0 3; -fx-padding: 1 0 1 12; -fx-spacing: 8; }
.md-heading-rule { -fx-border-color: transparent transparent #dfe2e7 transparent; -fx-border-width: 0 0 1 0; -fx-padding: 0 0 4 0; }
.md-cell { -fx-padding: 4 9 4 9; -fx-border-color: #cdd2d9; -fx-border-width: 0 1 1 0; }
.md-cell-header { -fx-background-color: #eceef2; }
.md-table { -fx-border-color: #cdd2d9; -fx-border-width: 1 0 0 1; }
)css";
    }

    std::string stylesheet()
    {
        // A data address is decoded by percent signs, so those of the text itself are written as %25.
        std::string address = "data:text/css,";
        for (const char* c = CSS; *c != 0; ++c)
        {
            if (*c == '%')
                address += "%25";
            else
                address += *c;
        }
        return address;
    }

    const std::string& monospaceFamily()
    {
        static const std::string family = [] {
            for (const char* candidate : {"DejaVu Sans Mono", "Liberation Mono", "Noto Sans Mono", "Cascadia Mono", "Consolas", "Menlo", "Courier New"})
                if (!Font::getFontNames(candidate).empty())
                    return std::string(candidate);
            return std::string("System");
        }();
        return family;
    }

    std::shared_ptr<Button> toolButton(const std::string& text, const std::string& tooltip, std::function<void()> action)
    {
        auto button = std::make_shared<Button>(text);
        button->setMnemonicParsing(false); // the text may be a title with an underscore
        button->getStyleClass().add("tool-button");
        button->setFocusTraversable(false);
        if (!tooltip.empty())
            button->setTooltip(std::make_shared<Tooltip>(tooltip));
        if (action)
            button->setOnAction([action = std::move(action)] { action(); });
        return button;
    }

    std::shared_ptr<Region> lockIcon()
    {
        auto icon = std::make_shared<Region>();
        icon->getStyleClass().add("lock-icon");
        icon->setMouseTransparent(true);
        return icon;
    }

    void Deferred::later(std::function<void()> action)
    {
        application::Platform::runLater([alive = lifetime(), action = std::move(action)] {
            if (!alive.expired())
                action();
        });
    }

    std::shared_ptr<Region> spring()
    {
        auto region = std::make_shared<Region>();
        HBox::setHgrow(region, Priority::ALWAYS);
        return region;
    }

    std::shared_ptr<Label> styledLabel(const std::string& text, const std::string& styleClass)
    {
        auto label = std::make_shared<Label>(text);
        for (const auto& name : split(styleClass, ' '))
            if (!name.empty())
                label->getStyleClass().add(name);
        return label;
    }
}
