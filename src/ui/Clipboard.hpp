#pragma once

#include "ui/Ui.hpp"

namespace treemd::ui
{
    /// What the clipboard has besides plain text: a picture, files, a page.
    [[nodiscard]] Host::Pasted readClipboard();
    [[nodiscard]] std::string clipboardText();
    void copyToClipboard(const std::string& text);
}
