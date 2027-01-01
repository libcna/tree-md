#pragma once

#include <array>

#include <QColor>
#include <QString>

namespace treemd::core
{
    struct Settings;
}

namespace treemd::ui
{
    /// The colours of the user interface. There are two sets, a light and a dark one.
    struct Theme
    {
        bool dark = false;
        // Of the controls.
        QColor base, background, field, fieldAlternate, accent, defaultButton, focus, selectionUnfocused, text, textOnAccent;
        QColor border;    ///< of buttons
        QColor boxBorder; ///< of fields, lists and panels
        // Of the parts of the window.
        QColor hover, pressed, selected, titleField, bar, line, find, findLine, lock, lockSelected, soft, link, dim, side, tag, tagHover, error, onAccent, added, removed, codeBack, quote, head, target;
        std::array<QColor, 8> chart, area;
    };
    /// The colours that are used now.
    [[nodiscard]] const Theme& theme();

    /// A length in the size that the user has chosen for the interface.
    [[nodiscard]] int px(double length);
    [[nodiscard]] double scaleFactor();
    /// The size of the letters of the interface, in pixels: 13 at 100 %.
    [[nodiscard]] double letterSize();
    /// Shows all windows in the colours and in the size of the settings.
    void applyTheme(const treemd::core::Settings& settings);

    /// Lighter by so many per cent, or darker for a negative number.
    [[nodiscard]] QColor derived(const QColor& color, double percent);
    /// @p front over @p back, with this opacity.
    [[nodiscard]] QColor blended(const QColor& front, const QColor& back, double opacity);

    /// The family of the font with letters of one width.
    [[nodiscard]] const QString& monospaceFamily();
    /// Makes the bundled font Noto Emoji known, for signs that no font of the system has. Done by applyTheme().
    void loadEmojiFont();
    /// The family of a font that has emoji as pictures in colours; empty if there is none.
    [[nodiscard]] const QString& colorEmojiFamily();
}
