#pragma once

#include "core/CodeRun.hpp"
#include "ui/Ui.hpp"

namespace treemd::ui
{
    /// The terminal below a note: what a block of code writes while it runs, and a field for what it asks.
    class RunPane : public VBox
    {
    public:
        explicit RunPane(Host& host);
        ~RunPane() override;

        /// Runs code; a run that still goes on is ended first.
        void run(const code::Runner& runner, const std::string& code);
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
        std::unique_ptr<code::Run> run_;
        code::Runner runner_;
        std::string code_;
        std::shared_ptr<Label> title_, state_;
        std::shared_ptr<TextArea> output_;
        std::shared_ptr<TextField> input_;
        std::shared_ptr<Button> send_, finish_, stop_, again_;
        animation::PauseTransition timer_{util::Duration::millis(40)};
        bool cut_ = false; ///< the beginning of the output is not shown any more
    };
}
