#pragma once

#include "ui/Ui.hpp"

class QMimeData;

namespace treemd::ui
{
    /// What the clipboard has besides plain text: a picture, files, a page.
    [[nodiscard]] Host::Pasted readClipboard();
    /// The plain text of the clipboard; empty if it has none.
    [[nodiscard]] std::string clipboardText();
    /// The same of what is pasted or dropped. QMimeData::text() would give the addresses if there are only files.
    [[nodiscard]] std::string textOf(const QMimeData& data);
    void copyToClipboard(const std::string& text);
}
