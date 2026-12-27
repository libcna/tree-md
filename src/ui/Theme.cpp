#include "ui/Theme.hpp"

#include <algorithm>
#include <cmath>

#include <QApplication>
#include <QFont>
#include <QFontDatabase>
#include <QPalette>
#include <QRegularExpression>
#include <QStyleHints>
#include <QToolTip>

#include "core/Platform.hpp"
#include "core/Settings.hpp"
#include "ui/Look.hpp"

namespace treemd::ui
{
    namespace
    {
        Theme present;
        double scale = 1;

        Theme lightTheme()
        {
            Theme t;
            t.base = "#e9ecef", t.background = "#f6f7f9", t.field = "#ffffff", t.fieldAlternate = "#f3f5f8", t.accent = "#2f7dd1", t.defaultButton = "#cfe2f7";
            t.focus = "#2f7dd1", t.selectionUnfocused = "#cdd4dc", t.text = "#1f2933", t.textOnAccent = "#ffffff";
            t.hover = "#dde2e9", t.pressed = "#c6ced8", t.selected = "#cdd9ea", t.titleField = "#f3f6fa", t.bar = "#f3f5f7", t.line = "#d8dce2", t.find = "#fbf6dd", t.findLine = "#e5dca8";
            t.lock = "#8a6d1d", t.lockSelected = "#5c4a14", t.soft = "#4b5563", t.link = "#1c5fb0", t.dim = "#6b7280", t.side = "#f9fafc", t.tag = "#dfe9f9", t.tagHover = "#c9daf5";
            t.error = "#b42318", t.onAccent = "#dbe7f7", t.added = "#e3f4e4", t.removed = "#fbe6e4", t.codeBack = "#f3f4f6", t.quote = "#c3cad3", t.head = "#eceef2", t.target = "#cfe3f7";
            t.chart = {"#257de0", "#f47230", "#00b894", "#f2a600", "#ee7fac", "#008a17", "#6a4ce2", "#ec4647"};
            return t;
        }

        Theme darkTheme()
        {
            Theme t;
            t.dark = true;
            t.base = "#383d46", t.background = "#23272e", t.field = "#1b1e23", t.fieldAlternate = "#202429", t.accent = "#3478c0", t.defaultButton = "#2b5482";
            t.focus = "#5a9ae0", t.selectionUnfocused = "#3c4450", t.text = "#ffffff", t.textOnAccent = "#ffffff";
            t.hover = "#3a404a", t.pressed = "#4a515d", t.selected = "#34506f", t.titleField = "#2a2f37", t.bar = "#262a31", t.line = "#3d434d", t.find = "#3a3622", t.findLine = "#575030";
            t.lock = "#d9b44a", t.lockSelected = "#e6c768", t.soft = "#b9c0ca", t.link = "#79b0f2", t.dim = "#98a1ad", t.side = "#20242a", t.tag = "#2c405a", t.tagHover = "#38527a";
            t.error = "#ff8a7a", t.onAccent = "#dbe7f7", t.added = "#1f3a27", t.removed = "#472a2a", t.codeBack = "#262b33", t.quote = "#59616d", t.head = "#2d323a", t.target = "#2f4a68";
            t.chart = {"#338ced", "#e76624", "#00a888", "#d28e05", "#e24d8b", "#0aac23", "#9887ef", "#eb6263"};
            return t;
        }

        /// The rules for the widgets that have a class, see setClass(). @name is a colour of the theme, and lengths in "px" grow
        /// with the interface; those of lines are written as "1ln". Everything else is painted by Look.
        /// Fonts of widgets belong here, too: one given with setFont() is lost when Qt applies the rules to the widget again, see setLetterSize().
        constexpr const char* RULES = R"css(
.tool-button { background: transparent; border: none; border-radius: 3px; padding: 4px 8px 4px 8px; }
.tool-button:hover { background: @hover; }
.tool-button:pressed { background: @pressed; }
.tool-button:checked { background: @selected; }
.tool-button:disabled { color: @disabled; }

.note-header { background: @field; }
.note-title { font-size: 20px; font-weight: bold; background: transparent; border: none; padding: 4px 2px 4px 2px; }
.note-title:focus { background: @titleField; }
.markdown-bar { background: @bar; border: none; border-top: 1ln solid @line; border-bottom: 1ln solid @line; }
.find-bar { background: @find; border: none; border-bottom: 1ln solid @findLine; }
.editor { font-family: @monospace; }
.protected-text { color: @soft; }

.breadcrumbs { background: @bar; border: none; border-bottom: 1ln solid @line; }
.path-line { background: @bar; }
.crumb { background: transparent; border: none; border-radius: 3px; padding: 2px 5px 2px 5px; color: @link; }
.crumb:hover { background: @hover; }
.crumb-tree { color: @soft; }
.crumb-current { font-weight: bold; padding: 2px 5px 2px 5px; }
.crumb-separator { color: @dim; }

.cell-line { background: @bar; border: none; border-bottom: 1ln solid @line; }
.cell-place { color: @soft; font-weight: bold; }
.cell-editor { background: @field; border: 1ln solid @focus; border-radius: 0; padding: 0 2px 0 2px; }
.sheet-bar { background: @bar; border: none; border-top: 1ln solid @line; }
.sheet-charts { background: @side; }
.sheet-charts-bar { background: @bar; border: none; border-bottom: 1ln solid @line; }
.sheet-charts-title { font-weight: bold; }
.sheet-chart-box { background: @field; border: 1ln solid @line; border-radius: 4px; }
.status-bar { background: @bar; border: none; border-top: 1ln solid @line; }
.dim { color: @dim; }
.small { font-size: 11px; }
.notes-side { border: none; border-top: 2ln solid transparent; }
.active-side { border: none; border-top: 2ln solid @link; }
.talk { background: @field; }
.talk-question { background: @tag; border-radius: 6px; padding: 6px 10px 6px 10px; }
.talk-pages { background: @tag; border-radius: 6px; }
.proposal { background: @side; border: 1ln solid @line; border-radius: 6px; }
.proposal-title { font-weight: bold; }

.side-bar { background: @side; }
.side-heading { font-weight: bold; color: @soft; padding: 8px 0 2px 0; }
.details { background: @side; }
.tag-chip { background: @tag; border-radius: 9px; }
.chip-remove { background: transparent; border: none; padding: 2px 6px 2px 5px; color: @soft; }
.chip-remove:hover { color: @error; }
.tag-button { background: @tag; border: none; border-radius: 9px; padding: 2px 9px 2px 9px; }
.tag-button:hover { background: @tagHover; }
.link-button { background: transparent; border: none; padding: 1px 3px 1px 3px; color: @link; text-align: left; }
.link-button:hover { text-decoration: underline; }
.side-toggle { background: transparent; border: none; padding: 9px 1px 3px 1px; font-weight: bold; color: @soft; text-align: left; }
.side-toggle:hover { text-decoration: underline; }
.snippet { color: @soft; }
.hit-title { font-weight: bold; }

.diff { background: @field; }
.diff-added { background: @added; }
.diff-removed { background: @removed; }
.monospace { font-family: @monospace; font-size: 12px; }
.diff-line { padding: 0 8px 0 8px; }
.diff-gap { background: @bar; padding: 2px 8px 2px 8px; }
.graph { background: @field; border: 1ln solid @line; }
.run-pane { background: @side; border: none; border-top: 1ln solid @line; }
.run-output, .run-input { font-family: @monospace; }
.run-title { font-weight: bold; }
.task-title { background: transparent; border: none; padding: 0; text-align: left; color: @text; }
.task-title:hover { text-decoration: underline; }
.task-done { color: @dim; }
.overdue { color: @error; font-weight: bold; }
.due-today { color: @lock; font-weight: bold; }
.asap { color: white; background: #c2410c; border-radius: 3px; padding: 0 4px 0 4px; font-size: 10px; font-weight: bold; }
.calendar-month { font-size: 16px; font-weight: bold; padding: 0 0 0 10px; }
.calendar-day { background: @side; border: 1ln solid @line; border-radius: 4px; }
.calendar-day:hover { background: @hover; }
.calendar-chosen { background: @selected; }
.calendar-number { font-weight: bold; }
.calendar-today { color: white; background: #1c5fb0; border-radius: 8px; padding: 0 6px 0 6px; font-weight: bold; }
.calendar-reminder { color: @lock; }
.overdue-badge { color: white; background: #c62828; border: none; border-radius: 9px; padding: 2px 10px 2px 10px; font-weight: bold; }
.today-badge { color: white; background: #a16207; border: none; border-radius: 9px; padding: 2px 10px 2px 10px; }
.reminder-bar { background: @find; border: none; border-bottom: 1ln solid @findLine; }
.error-text { color: @error; }
.completion { background: @field; border: 1ln solid @line; }
.completion-row { border-radius: 3px; }
.completion-chosen { background: @selected; }
.locked-pane { background: @field; }
.dialog-header { background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 @field, stop:1 @headerEnd); border: none; border-bottom: 1ln solid @boxBorder; }
.dialog-heading { font-size: 15px; }
.chooser-title { font-size: 26px; font-weight: bold; }
)css";

        QString rules()
        {
            const Theme& t = present;
            const std::pair<const char*, QColor> names[] = {
                {"hover", t.hover}, {"pressed", t.pressed}, {"selected", t.selected}, {"titleField", t.titleField}, {"bar", t.bar}, {"line", t.line}, {"find", t.find}, {"findLine", t.findLine},
                {"lock", t.lock}, {"soft", t.soft}, {"link", t.link}, {"dim", t.dim}, {"side", t.side}, {"tag", t.tag}, {"tagHover", t.tagHover}, {"error", t.error}, {"added", t.added},
                {"removed", t.removed}, {"field", t.field}, {"focus", t.focus}, {"text", t.text}, {"boxBorder", t.boxBorder}, {"headerEnd", derived(t.field, -4)}, {"disabled", blended(t.text, t.background, 0.45)}};
            QString result = QString::fromLatin1(RULES);
            result.replace("@monospace", "\"" + monospaceFamily() + "\", \"Noto Emoji\"");
            static const QRegularExpression name("@([A-Za-z]+)"), length("([0-9]+)px");
            QString named;
            qsizetype at = 0;
            for (auto each = name.globalMatch(result); each.hasNext();)
            {
                const auto match = each.next();
                named += QStringView(result).mid(at, match.capturedStart() - at);
                const auto found = std::ranges::find_if(names, [&](const auto& pair) { return match.captured(1) == QLatin1String(pair.first); });
                Q_ASSERT(found != std::end(names));
                named += found->second.name();
                at = match.capturedEnd();
            }
            named += QStringView(result).mid(at);
            result.clear();
            at = 0;
            for (auto each = length.globalMatch(named); each.hasNext();)
            {
                const auto match = each.next();
                result += QStringView(named).mid(at, match.capturedStart() - at);
                result += QString::number(px(match.captured(1).toDouble())) + "px";
                at = match.capturedEnd();
            }
            result += QStringView(named).mid(at);
            return result.replace("1ln", "1px").replace("2ln", "2px");
        }

        QPalette palette()
        {
            const Theme& t = present;
            QPalette p;
            const auto set = [&p](QPalette::ColorRole role, const QColor& color) { p.setColor(QPalette::All, role, color); };
            set(QPalette::Window, t.background);
            set(QPalette::WindowText, t.text);
            set(QPalette::Base, t.field);
            set(QPalette::AlternateBase, t.fieldAlternate);
            set(QPalette::Text, t.text);
            set(QPalette::Button, t.base);
            set(QPalette::ButtonText, t.text);
            set(QPalette::BrightText, t.textOnAccent);
            set(QPalette::Highlight, t.accent);
            set(QPalette::HighlightedText, t.textOnAccent);
            p.setColor(QPalette::Inactive, QPalette::Highlight, t.selectionUnfocused);
            p.setColor(QPalette::Inactive, QPalette::HighlightedText, t.text);
            set(QPalette::Link, t.link);
            set(QPalette::LinkVisited, t.link);
            set(QPalette::PlaceholderText, t.dim);
            set(QPalette::ToolTipBase, QColor("#2d3640"));
            set(QPalette::ToolTipText, Qt::white);
            set(QPalette::Light, derived(t.background, 20));
            set(QPalette::Midlight, derived(t.background, 10));
            set(QPalette::Mid, t.boxBorder);
            set(QPalette::Dark, t.border);
            set(QPalette::Shadow, t.border);
            for (const auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText})
                p.setColor(QPalette::Disabled, role, blended(t.text, t.background, 0.45));
            return p;
        }
    }

    const Theme& theme()
    {
        if (!present.base.isValid())
        {
            present = lightTheme();
            present.border = derived(present.base, -26);
            present.boxBorder = derived(present.background, -22);
        }
        return present;
    }

    int px(double length) { return static_cast<int>(std::lround(length * scale)); }
    double scaleFactor() { return scale; }
    double letterSize() { return 13 * scale; }

    QColor blended(const QColor& front, const QColor& back, double opacity)
    {
        const auto mix = [opacity](double a, double b) { return static_cast<float>(a * opacity + b * (1 - opacity)); };
        return QColor::fromRgbF(mix(front.redF(), back.redF()), mix(front.greenF(), back.greenF()), mix(front.blueF(), back.blueF()));
    }

    QColor derived(const QColor& color, double percent)
    {
        double by = percent / 100;
        const double brightness = 0.3 * color.redF() + 0.59 * color.greenF() + 0.11 * color.blueF();
        if (by > 0)
            by *= brightness > 0.85 ? 1.6 : brightness > 0.6 ? 1 : brightness > 0.5 ? 0.9 : brightness > 0.4 ? 0.8 : brightness > 0.3 ? 0.7 : 0.6;
        else if (brightness < 0.2)
            by *= 0.6;
        by = std::clamp(by, -1.0, 1.0);
        float hue = 0, saturation = 0, value = 0, alpha = 1;
        color.getHsvF(&hue, &saturation, &value, &alpha);
        if (by > 0)
        {
            saturation *= static_cast<float>(1 - by);
            value += (1 - value) * static_cast<float>(by);
        }
        else
            value *= static_cast<float>(1 + by);
        return QColor::fromHsvF(std::max(0.0f, hue), std::clamp(saturation, 0.0f, 1.0f), std::clamp(value, 0.0f, 1.0f), alpha);
    }

    void applyTheme(const Settings& settings)
    {
        loadEmojiFont();
        present = settings.dark ? darkTheme() : lightTheme();
        present.border = derived(present.base, -26);
        present.boxBorder = derived(present.background, -22);
        for (std::size_t i = 0; i < present.chart.size(); ++i)
        {
            present.area[i] = present.chart[i];
            present.area[i].setAlpha(0x4d);
        }
        scale = settings.scale / 100.0;

        QFont font = QApplication::font();
        if (QFontDatabase::hasFamily("DejaVu Sans"))
            font.setFamilies({"DejaVu Sans", "Noto Emoji"});
        // The desktop may name a style such as "Regular", which this family does not have; another family would come in its place.
        font.setStyleName(QString());
        font.setPixelSize(std::max(6, static_cast<int>(std::lround(letterSize()))));
        if (dynamic_cast<Look*>(QApplication::style()) == nullptr)
            QApplication::setStyle(new Look);
        QApplication::setPalette(palette());
        QToolTip::setPalette(palette());
        QApplication::setFont(font); // before the rules, as the widgets take it over while they get these
        qApp->setStyleSheet(rules());
        // And after them: with a new style, labels, buttons and menus get the fonts of the desktop again.
        QApplication::setFont(font);
        // The desktop may have fonts of its own for some kinds of widgets, which would stay.
        for (const char* each : {"QLabel", "QAbstractButton", "QPushButton", "QToolButton", "QCheckBox", "QRadioButton", "QMenu", "QMenuBar", "QMenuItem", "QAbstractItemView", "QListView", "QListBox", "QHeaderView",
                                 "QComboMenuItem", "QComboLineEdit", "QMessageBox", "QStatusBar", "QTipLabel"})
            QApplication::setFont(font, each);
        QToolTip::setFont(font);
    }

    const QString& monospaceFamily()
    {
        static const QString family = [] {
            for (const char* candidate : {"DejaVu Sans Mono", "Liberation Mono", "Noto Sans Mono", "Cascadia Mono", "Consolas", "Menlo", "Courier New"})
                if (QFontDatabase::hasFamily(candidate))
                    return QString(candidate);
            return QFontDatabase::systemFont(QFontDatabase::FixedFont).family();
        }();
        return family;
    }

    const QString& colorEmojiFamily()
    {
        static const QString family = [] {
            // One beside the program, or that of the system.
            const auto file = platform::programDirectory() / "fonts/NotoColorEmoji.ttf";
            std::error_code error;
            if (std::filesystem::is_regular_file(file, error))
                QFontDatabase::addApplicationFont(QString::fromStdString(file.string()));
            for (const char* candidate : {"Noto Color Emoji", "Segoe UI Emoji", "Apple Color Emoji"})
                if (QFontDatabase::hasFamily(candidate))
                    return QString(candidate);
            return QString();
        }();
        return family;
    }

    void loadEmojiFont()
    {
        static bool loaded = false;
        if (loaded)
            return;
        loaded = true;
        const auto program = platform::programDirectory();
        for (const auto& directory : {program / "fonts", program / "../share/tree-md/fonts", std::filesystem::path(TREEMD_FONTS)})
        {
            std::error_code error;
            const auto file = directory / "NotoEmoji-Regular.ttf";
            if (std::filesystem::is_regular_file(file, error) && QFontDatabase::addApplicationFont(QString::fromStdString(file.string())) >= 0)
                return;
        }
    }
}
