#pragma once

#include "treemd/core/CodeRun.hpp"
#include "treemd/ui/Ui.hpp"

class QLineEdit;
class QPlainTextEdit;

namespace treemd::ui
{
    /// The terminal below a note: what a block of code writes while it runs, and a field for what it asks.
    class RunPane : public QFrame
    {
    public:
        explicit RunPane(Host& host);
        ~RunPane() override;

        /// Runs code; a run that still goes on is ended first.
        void run(const core::code::Runner& runner, const std::string& code);
        /// Ends the run and hides the terminal.
        void end();
        /// The font and its size.
        void applySettings();

    private:
        void poll();
        void show(std::string text);
        void showState();
        void send();

        Host& host_;
        std::unique_ptr<core::code::Run> run_;
        core::code::Runner runner_;
        std::string code_;
        QLabel *title_ = nullptr, *state_ = nullptr;
        QPlainTextEdit* output_ = nullptr;
        QLineEdit* input_ = nullptr;
        QPushButton *send_ = nullptr, *finish_ = nullptr, *stop_ = nullptr, *again_ = nullptr;
        QTimer timer_;
        std::size_t shown_ = 0; ///< bytes of the output
        bool cut_ = false;      ///< the beginning of the output is not shown any more
    };
}
