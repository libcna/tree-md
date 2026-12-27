#include "ui/Ui.hpp"

#include <cmath>
#include <cstdio>
#include <regex>

#include <CNAUI/detail/UserAgentStyles.hpp>

namespace treemd::ui
{
    namespace
    {
        // The colours have names, so that the rules below are the same for both looks. White and black are left to the names
        // of CNAUI, such as -fx-control-inner-background.
        constexpr const char* LIGHT = R"css(
.root {
    -tm-chart-1: #257de0; -tm-chart-2: #f47230; -tm-chart-3: #00b894; -tm-chart-4: #f2a600; -tm-chart-5: #ee7fac; -tm-chart-6: #008a17; -tm-chart-7: #6a4ce2; -tm-chart-8: #ec4647;
    -tm-area-1: #257de04d; -tm-area-2: #f472304d; -tm-area-3: #00b8944d; -tm-area-4: #f2a6004d; -tm-area-5: #ee7fac4d; -tm-area-6: #008a174d; -tm-area-7: #6a4ce24d; -tm-area-8: #ec46474d;
    -tm-hover: #dde2e9;
    -tm-pressed: #c6ced8;
    -tm-selected: #cdd9ea;
    -tm-field: #f3f6fa;
    -tm-bar: #f3f5f7;
    -tm-line: #d8dce2;
    -tm-find: #fbf6dd;
    -tm-find-line: #e5dca8;
    -tm-lock: #8a6d1d;
    -tm-lock-selected: #5c4a14;
    -tm-soft: #4b5563;
    -tm-link: #1c5fb0;
    -tm-dim: #6b7280;
    -tm-side: #f9fafc;
    -tm-tag: #dfe9f9;
    -tm-tag-hover: #c9daf5;
    -tm-error: #b42318;
    -tm-on-accent: #dbe7f7;
    -tm-added: #e3f4e4;
    -tm-removed: #fbe6e4;
    -tm-code-back: #f3f4f6;
    -tm-quote: #c3cad3;
    -tm-head: #eceef2;
    -tm-target: #cfe3f7;
}
)css";
        constexpr const char* DARK = R"css(
.root {
    -fx-base: #383d46;
    -fx-background: #23272e;
    -fx-control-inner-background: #1b1e23;
    -fx-control-inner-background-alt: #202429;
    -fx-accent: #3478c0;
    -fx-default-button: #2b5482;
    -fx-focus-color: #5a9ae0;
    -fx-selection-bar-non-focused: #3c4450;
    -tm-chart-1: #338ced; -tm-chart-2: #e76624; -tm-chart-3: #00a888; -tm-chart-4: #d28e05; -tm-chart-5: #e24d8b; -tm-chart-6: #0aac23; -tm-chart-7: #9887ef; -tm-chart-8: #eb6263;
    -tm-area-1: #338ced4d; -tm-area-2: #e766244d; -tm-area-3: #00a8884d; -tm-area-4: #d28e054d; -tm-area-5: #e24d8b4d; -tm-area-6: #0aac234d; -tm-area-7: #9887ef4d; -tm-area-8: #eb62634d;
    -tm-hover: #3a404a;
    -tm-pressed: #4a515d;
    -tm-selected: #34506f;
    -tm-field: #2a2f37;
    -tm-bar: #262a31;
    -tm-line: #3d434d;
    -tm-find: #3a3622;
    -tm-find-line: #575030;
    -tm-lock: #d9b44a;
    -tm-lock-selected: #e6c768;
    -tm-soft: #b9c0ca;
    -tm-link: #79b0f2;
    -tm-dim: #98a1ad;
    -tm-side: #20242a;
    -tm-tag: #2c405a;
    -tm-tag-hover: #38527a;
    -tm-error: #ff8a7a;
    -tm-on-accent: #dbe7f7;
    -tm-added: #1f3a27;
    -tm-removed: #472a2a;
    -tm-code-back: #262b33;
    -tm-quote: #59616d;
    -tm-head: #2d323a;
    -tm-target: #2f4a68;
}
.check-box > .box { -fx-background-color: #7b8492, -fx-control-inner-background; -fx-background-insets: 0, 1; -fx-background-radius: 3, 2; }
.check-box:selected > .box { -fx-background-color: #7b8492, #e6e9ee; }
)css";
        constexpr const char* CSS = R"css(
.tool-button { -fx-background-color: transparent; -fx-background-insets: 0; -fx-background-radius: 3; -fx-border-color: transparent; -fx-padding: 3 7 3 7; }
.tool-button:hover { -fx-background-color: -tm-hover; }
.tool-button:armed { -fx-background-color: -tm-pressed; }
.tool-button:selected { -fx-background-color: -tm-selected; }
.tool-button:focused { -fx-background-color: transparent; -fx-background-insets: 0; }
.tool-button:focused:hover { -fx-background-color: -tm-hover; }

.note-header { -fx-padding: 6 8 2 8; -fx-background-color: -fx-control-inner-background; }
.note-title { -fx-font-size: 20px; -fx-font-weight: bold; -fx-background-color: transparent; -fx-background-insets: 0; -fx-border-color: transparent; -fx-padding: 4 2 4 2; }
.note-title:focused { -fx-background-color: -tm-field; }
.markdown-bar { -fx-padding: 2 6 2 6; -fx-spacing: 1; -fx-background-color: -tm-bar; -fx-border-color: -tm-line transparent -tm-line transparent; }
.editor { -fx-background-insets: 0; -fx-background-radius: 0; -fx-border-color: transparent; }
.find-bar { -fx-padding: 4 8 4 8; -fx-spacing: 6; -fx-background-color: -tm-find; -fx-border-color: transparent transparent -tm-find-line transparent; }

.lock-icon { -fx-shape: "M2,5 L2,3.5 A3,3.5 0 0 1 8,3.5 L8,5 L9,5 L9,11 L1,11 L1,5 Z M3.4,5 L6.6,5 L6.6,3.5 A1.6,2 0 0 0 3.4,3.5 Z"; -fx-background-color: -tm-lock;
    -fx-min-width: 8; -fx-pref-width: 8; -fx-max-width: 8; -fx-min-height: 11; -fx-pref-height: 11; -fx-max-height: 11; }
.tree-cell:selected .lock-icon { -fx-background-color: -tm-lock-selected; }
.tree-view:focused .tree-cell:selected .lock-icon { -fx-background-color: white; }
.protected-text { -fx-text-fill: -tm-soft; }

.breadcrumbs { -fx-padding: 3 8 3 8; -fx-spacing: 2; -fx-background-color: -tm-bar; -fx-border-color: transparent transparent -tm-line transparent; }
.crumb { -fx-background-color: transparent; -fx-background-insets: 0; -fx-background-radius: 3; -fx-border-color: transparent; -fx-padding: 2 5 2 5; -fx-text-fill: -tm-link; }
.crumb:hover { -fx-background-color: -tm-hover; }
.crumb-tree { -fx-text-fill: -tm-soft; }
.crumb-current { -fx-font-weight: bold; -fx-padding: 2 5 2 5; }
.crumb-separator { -fx-text-fill: -tm-dim; }

.cell-line { -fx-padding: 3 6 3 6; -fx-background-color: -tm-bar; -fx-border-color: transparent transparent -tm-line transparent; }
.cell-place { -fx-text-fill: -tm-soft; -fx-font-weight: bold; }
.cell-editor { -fx-padding: 0 5 0 5; -fx-background-radius: 0; }
.sheet-bar { -fx-padding: 0 4 0 4; -fx-background-color: -tm-bar; -fx-border-color: -tm-line transparent transparent transparent; }
.sheet-chart {
    CHART_COLOR_1: -tm-chart-1; CHART_COLOR_2: -tm-chart-2; CHART_COLOR_3: -tm-chart-3; CHART_COLOR_4: -tm-chart-4; CHART_COLOR_5: -tm-chart-5; CHART_COLOR_6: -tm-chart-6; CHART_COLOR_7: -tm-chart-7; CHART_COLOR_8: -tm-chart-8;
    CHART_AREA_1: -tm-area-1; CHART_AREA_2: -tm-area-2; CHART_AREA_3: -tm-area-3; CHART_AREA_4: -tm-area-4; CHART_AREA_5: -tm-area-5; CHART_AREA_6: -tm-area-6; CHART_AREA_7: -tm-area-7; CHART_AREA_8: -tm-area-8;
    -fx-padding: 2;
}
.sheet-chart .chart-title { -fx-font-size: 1.1em; -fx-font-weight: bold; }
.sheet-chart .chart-content { -fx-padding: 4; }
.sheet-chart .chart-series-line { -fx-stroke-width: 2; }
.sheet-chart .chart-series-area-line { -fx-stroke-width: 2; }
.sheet-chart .chart-legend { -fx-background-color: transparent; }
.sheet-chart .chart-bar { -fx-background-color: -fx-bar-fill; -fx-background-insets: 0; }
.sheet-chart .chart-horizontal-grid-lines, .sheet-chart .chart-vertical-grid-lines { -fx-stroke: -tm-line; }
.sheet-charts { -fx-background-color: -tm-side; }
.sheet-charts-bar { -fx-padding: 3 6 3 10; -fx-background-color: -tm-bar; -fx-border-color: transparent transparent -tm-line transparent; }
.sheet-charts-title { -fx-font-weight: bold; }
.sheet-chart-box { -fx-padding: 6; -fx-background-color: -tm-line, -fx-control-inner-background; -fx-background-insets: 0, 1; -fx-background-radius: 4, 3; }
.sheet-split { -fx-padding: 0; -fx-background-insets: 0; -fx-box-border: transparent; }
.sheet-tabs > .tab-header-area { -fx-padding: 0 4 3 4; }
.sheet-tabs > .tab-header-area > .tab-header-background { -fx-background-color: transparent; }
.status-bar { -fx-padding: 3 10 3 10; -fx-spacing: 14; -fx-background-color: -tm-bar; -fx-border-color: -tm-line transparent transparent transparent; }
.dim { -fx-text-fill: -tm-dim; }
.notes-side { -fx-border-color: transparent; -fx-border-width: 2 0 0 0; }
.active-side { -fx-border-color: -tm-link; }
.talk { -fx-padding: 10 14 14 14; -fx-background-color: -fx-control-inner-background; }
.talk-text { -fx-padding: 2 0 6 0; }
.talk-question { -fx-background-color: -tm-tag; -fx-background-radius: 6; -fx-padding: 6 10 6 10; }
.talk-pages { -fx-background-color: -tm-tag; -fx-background-radius: 6; -fx-padding: 1 4 1 8; }
.proposal { -fx-background-color: -tm-side; -fx-background-radius: 6; -fx-border-color: -tm-line; -fx-border-radius: 6; -fx-padding: 8 10 8 10; }
.proposal-title { -fx-font-weight: bold; }
.picture-viewer { -fx-background-color: rgba(16, 18, 22, 0.88); }
.small { -fx-font-size: 11px; }

.side-bar { -fx-background-color: -tm-side; }
.side-tools { -fx-padding: 4 6 4 6; -fx-spacing: 2; }
.side-heading { -fx-font-weight: bold; -fx-text-fill: -tm-soft; -fx-padding: 8 0 2 0; }
.details { -fx-padding: 4 10 12 10; -fx-spacing: 4; -fx-background-color: -tm-side; }
.tag-chip { -fx-background-color: -tm-tag; -fx-background-radius: 9; -fx-padding: 0 2 0 8; -fx-spacing: 0; }
.chip-remove { -fx-background-color: transparent; -fx-background-insets: 0; -fx-border-color: transparent; -fx-padding: 1 5 1 4; -fx-text-fill: -tm-soft; }
.chip-remove:hover { -fx-text-fill: -tm-error; }
.tag-button { -fx-background-color: -tm-tag; -fx-background-insets: 0; -fx-background-radius: 9; -fx-border-color: transparent; -fx-padding: 2 9 2 9; }
.tag-button:hover { -fx-background-color: -tm-tag-hover; }
.link-button { -fx-background-color: transparent; -fx-background-insets: 0; -fx-border-color: transparent; -fx-padding: 1 0 1 0; -fx-text-fill: -tm-link; }
.link-button:hover { -fx-underline: true; }
.side-toggle { -fx-background-color: transparent; -fx-background-insets: 0; -fx-border-color: transparent; -fx-padding: 8 0 2 0; -fx-font-weight: bold; -fx-text-fill: -tm-soft; }
.side-toggle:hover { -fx-underline: true; }
.snippet { -fx-fill: -tm-soft; }
.list-view:focused .list-cell:selected .dim { -fx-text-fill: -tm-on-accent; }
.list-view:focused .list-cell:selected .snippet { -fx-fill: white; }
.side-tabs .tab { -fx-padding: 5 3 5 3; } /* all of them are seen at the usual width */
.hit-title { -fx-font-weight: bold; }

.preview-scroll { -fx-background: -fx-control-inner-background; }
.details-scroll { -fx-background: -tm-side; }
.diff { -fx-background-color: -fx-control-inner-background; -fx-padding: 6 0 6 0; }
.diff-line { -fx-padding: 0 8 0 8; }
.diff-added { -fx-background-color: -tm-added; }
.diff-removed { -fx-background-color: -tm-removed; }
.diff-gap { -fx-background-color: -tm-bar; -fx-padding: 2 8 2 8; }
.md-view { -fx-padding: 14 20 28 20; -fx-spacing: 10; -fx-background-color: -fx-control-inner-background; }
.md-code-block { -fx-background-color: -tm-code-back; -fx-background-radius: 4; -fx-border-color: -tm-line; -fx-border-radius: 4; -fx-padding: 8 10 8 10; }
.md-copy { -fx-font-size: 0.85em; -fx-padding: 2 7 2 7; }
.graph { -fx-background-color: -fx-control-inner-background; -fx-border-color: -tm-line; }
.run-pane { -fx-background-color: -tm-side; -fx-border-color: -tm-line transparent transparent transparent; -fx-border-width: 1 0 0 0; -fx-padding: 6 8 6 8; }
.run-title { -fx-font-weight: bold; }
.md-quote { -fx-border-color: transparent transparent transparent -tm-quote; -fx-border-width: 0 0 0 3; -fx-padding: 1 0 1 12; -fx-spacing: 8; }
.md-heading-rule { -fx-border-color: transparent transparent -tm-line transparent; -fx-border-width: 0 0 1 0; -fx-padding: 0 0 4 0; }
.md-cell { -fx-padding: 4 9 4 9; -fx-border-color: -tm-line; -fx-border-width: 0 1 1 0; }
.md-cell-header { -fx-background-color: -tm-head; }
.md-table { -fx-border-color: -tm-line; -fx-border-width: 1 0 0 1; }
.link-button { -fx-background-color: transparent; -fx-padding: 0 2 0 2; -fx-text-fill: -tm-link; -fx-cursor: hand; -fx-alignment: center-left; }
.link-button:hover { -fx-underline: true; }
.task-title { -fx-background-color: transparent; -fx-padding: 0; -fx-cursor: hand; -fx-alignment: center-left; -fx-text-fill: -fx-text-background-color; }
.task-title:hover { -fx-underline: true; }
.task-done { -fx-text-fill: -tm-dim; }
.task-row { -fx-padding: 3 0 3 0; }
.overdue { -fx-text-fill: -tm-error; -fx-font-weight: bold; }
.due-today { -fx-text-fill: -tm-lock; -fx-font-weight: bold; }
.asap { -fx-text-fill: white; -fx-background-color: #c2410c; -fx-background-radius: 3; -fx-padding: 0 4 0 4; -fx-font-size: 10px; -fx-font-weight: bold; }
.path-line { -fx-background-color: -tm-bar; -fx-padding: 0 8 0 0; }
.calendar { -fx-hgap: 3; -fx-vgap: 3; }
.calendar-month { -fx-font-size: 1.25em; -fx-font-weight: bold; -fx-padding: 0 0 0 10; }
.calendar-day { -fx-background-color: -tm-side; -fx-background-radius: 4; -fx-border-color: -tm-line; -fx-border-radius: 4; -fx-padding: 2 5 2 5; -fx-cursor: hand; }
.calendar-day:hover { -fx-background-color: -tm-hover; }
.calendar-chosen { -fx-background-color: -tm-selected; }
.calendar-number { -fx-font-weight: bold; }
.calendar-today { -fx-text-fill: white; -fx-background-color: #1c5fb0; -fx-background-radius: 8; -fx-padding: 0 6 0 6; -fx-font-weight: bold; }
.calendar-reminder { -fx-text-fill: -tm-lock; }
.overdue-badge { -fx-text-fill: white; -fx-background-color: #c62828; -fx-background-radius: 9; -fx-background-insets: 0; -fx-padding: 2 10 2 10; -fx-font-weight: bold; -fx-cursor: hand; }
.today-badge { -fx-text-fill: white; -fx-background-color: #a16207; -fx-background-radius: 9; -fx-background-insets: 0; -fx-padding: 2 10 2 10; -fx-cursor: hand; }
.reminder-bar { -fx-background-color: -tm-find-line, -tm-find; -fx-background-insets: 0, 0 0 1 0; -fx-padding: 5 10 6 10; }
.contents-scroll { -fx-background-color: transparent; -fx-background: -tm-side; -fx-padding: 0; -fx-background-insets: 0; }
.text-input { -fx-prompt-text-fill: -tm-dim; }
.error-text { -fx-text-fill: -tm-error; }
.completion { -fx-background-color: -tm-line, -fx-control-inner-background; -fx-background-insets: 0, 1; -fx-padding: 3; -fx-effect: dropshadow(gaussian, rgba(0, 0, 0, 0.3), 10, 0, 0, 2); }
.completion-row { -fx-padding: 3 10 3 8; -fx-background-radius: 3; }
.completion-chosen { -fx-background-color: -tm-selected; }
)css";
    }

    namespace
    {
        double scale = 1;

        /// The rules with all lengths in them multiplied. Colours, insets and widths of lines stay.
        std::string scaled(const std::string& css, double factor)
        {
            static const std::regex rule(R"((-fx-(?:padding|spacing|font-size|background-radius|border-radius|min-width|pref-width|max-width|min-height|pref-height|max-height)): ([0-9px. ]+);)");
            static const std::regex number(R"([0-9]+(\.[0-9]+)?)");
            std::string out;
            auto from = css.begin();
            for (std::sregex_iterator each(css.begin(), css.end(), rule), end; each != end; ++each)
            {
                out.append(from, css.begin() + each->position());
                out += (*each)[1].str() + ": ";
                const std::string lengths = (*each)[2].str();
                auto at = lengths.begin();
                for (std::sregex_iterator one(lengths.begin(), lengths.end(), number); one != end; ++one)
                {
                    out.append(at, lengths.begin() + one->position());
                    char text[32];
                    std::snprintf(text, sizeof text, "%.2f", std::stod(one->str()) * factor);
                    out += text;
                    at = lengths.begin() + one->position() + one->length();
                }
                out.append(at, lengths.end());
                out += ";";
                from = css.begin() + each->position() + each->length();
            }
            out.append(from, css.end());
            return out;
        }
    }

    double px(double length) { return std::round(length * scale); }
    void applyScale(const Settings& settings)
    {
        const double wanted = settings.scale / 100.0;
        if (wanted == scale)
            return;
        scale = wanted;
        // Not in the style sheet of the application: the size would win over every font that is set in the program then.
        // A later rule takes the place of an earlier one.
        char letters[64];
        std::snprintf(letters, sizeof letters, ".root { -fx-font-size: %.1fpx; }", Font().getSize() * scale);
        cnaui::detail::addUserAgentStylesheet(letters);
    }

    std::string stylesheet(const Settings& settings)
    {
        // A data address is decoded by percent signs, so those of the text itself are written as %25.
        std::string address = "data:text/css,";
        const double factor = settings.scale / 100.0;
        for (const char c : std::string(settings.dark ? DARK : LIGHT) + scaled(CSS, factor))
        {
            if (c == '%')
                address += "%25";
            else
                address += c;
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
