#pragma once

#include "ui/Ui.hpp"

namespace treemd::ui
{
    /// tree-md --capture: a small window for one idea. It does not open the vault, which may be open in another window; the
    /// text is left for the Inbox.
    class CaptureApp : public application::Application
    {
    public:
        void start(stage::Stage& stage) override;
        /// The vault that was open last.
        [[nodiscard]] static std::filesystem::path vaultDirectory();
    };
}
