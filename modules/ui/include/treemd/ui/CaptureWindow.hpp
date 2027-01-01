#pragma once

#include "treemd/ui/Ui.hpp"

class QPlainTextEdit;

namespace treemd::ui
{
    /// tree-md --capture: a small window for one idea. It does not open the vault, which may be open in another window; the
    /// text is left for the Inbox.
    class CaptureWindow : public QWidget
    {
    public:
        CaptureWindow();
        /// The vault that was open last.
        [[nodiscard]] static std::filesystem::path vaultDirectory();

    private:
        void keep();
        QPlainTextEdit* text_ = nullptr;
        QLabel* message_ = nullptr;
    };
}
