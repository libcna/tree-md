#include "treemd/ui/CaptureWindow.hpp"

#include <QHBoxLayout>
#include <QPlainTextEdit>

#include "treemd/core/Inbox.hpp"
#include "treemd/ui/Dialogs.hpp"
#include "treemd/ui/EditorText.hpp"

namespace treemd::ui
{
    using namespace treemd::core;
    std::filesystem::path CaptureWindow::vaultDirectory()
    {
        const AppConfig config;
        return config.get("vault", AppConfig::defaultVaultDirectory().string());
    }

    CaptureWindow::CaptureWindow()
    {
        setWindowTitle(qs(std::string(APP_NAME) + ": quick note"));
        text_ = dialogs::captureField();
        message_ = styledLabel("For the Inbox of " + vaultDirectory().string(), "dim");
        auto* done = button("Keep", [this] { keep(); });
        done->setDefault(true);
        auto* line = row(8, {message_, done});
        static_cast<QBoxLayout*>(line->layout())->setStretchFactor(message_, 1);
        auto* all = new QVBoxLayout(this);
        all->setContentsMargins(10, 10, 10, 10);
        all->setSpacing(8);
        all->addWidget(text_, 1);
        all->addWidget(line);
        filterKeys(text_, [this](QKeyEvent& event) {
            const bool isEnter = event.key() == Qt::Key_Return || event.key() == Qt::Key_Enter;
            if (event.key() == Qt::Key_Escape)
                close();
            else if (isEnter && event.modifiers() & Qt::ControlModifier)
                keep();
            else
                return false;
            return true;
        });
        resize(px(480), px(210));
        text_->setFocus();
    }

    void CaptureWindow::keep()
    {
        try
        {
            leaveForInbox(vaultDirectory(), textOf(*text_));
            close();
        }
        catch (const std::exception& error)
        {
            message_->setText(error.what()); // the text stays in the window
        }
    }
}
