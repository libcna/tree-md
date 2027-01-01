#include "treemd/ui/RunPane.hpp"

#include <algorithm>

#include <QBoxLayout>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QScrollBar>

#include "treemd/ui/EditorText.hpp"
#include "treemd/ui/Widgets.hpp"

namespace treemd::ui
{
    namespace
    {
        constexpr std::size_t MOST_SHOWN = 100'000; ///< bytes; a text area with more gets slow
        constexpr const char* CUT = "[The beginning is not shown.]\n";
    }

    RunPane::RunPane(Host& host) : host_(host)
    {
        setClass(this, "run-pane");
        title_ = styledLabel("", "run-title");
        state_ = styledLabel("", "dim");
        stop_ = button("Stop", [this] {
            if (run_)
                run_->stop();
        });
        again_ = button("Run again", [this] { run(core::code::Runner(runner_), std::string(code_)); });
        auto* const close = button("Close", [this] { end(); });
        setTip(close, "Ends the program and hides its output");
        auto* const head = row(8, {title_, state_, spring(), stop_, again_, close});

        output_ = new TextArea;
        output_->setReadOnly(true);
        output_->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
        output_->setUndoRedoEnabled(false);
        setClass(output_, "run-output");

        input_ = new LineField;
        setClass(input_, "run-input");
        input_->setPlaceholderText("Input for the program, Enter sends the line");
        connect(input_, &QLineEdit::returnPressed, this, &RunPane::send);
        send_ = button("Send", [this] { send(); });
        finish_ = button("End of input", [this] {
            if (run_)
                run_->closeInput();
        });
        setTip(finish_, "Tells the program that nothing more comes, as Ctrl+D does in a terminal");
        auto* const line = row(6, {input_, send_, finish_});

        auto* const all = new QVBoxLayout(this);
        all->setSpacing(4);
        all->addWidget(head);
        all->addWidget(output_, 1);
        all->addWidget(line);
        hide();
        timer_.setSingleShot(true);
        timer_.setInterval(40);
        connect(&timer_, &QTimer::timeout, this, &RunPane::poll);
        applySettings();
    }

    RunPane::~RunPane() { timer_.stop(); }

    void RunPane::applySettings()
    {
        for (QWidget* const each : {static_cast<QWidget*>(output_), static_cast<QWidget*>(input_)})
            setLetterSize(each, std::max(8, host_.settings().editorFontSize - 1));
        output_->setFixedHeight(px(170));
        layout()->setContentsMargins(px(8), px(6), px(8), px(6));
    }

    void RunPane::run(const core::code::Runner& runner, const std::string& code)
    {
        timer_.stop();
        run_.reset();
        runner_ = runner;
        code_ = code;
        cut_ = false;
        shown_ = 0;
        output_->clear();
        input_->clear();
        title_->setText(qs(runner.language));
        setVisible(true);
        try
        {
            run_ = std::make_unique<core::code::Run>(runner, code);
        }
        catch (const std::exception& error)
        {
            show(std::string(error.what()) + "\nHow the code of each language is run stands in File, Settings, Code.\n");
        }
        showState();
        if (run_)
            timer_.start();
    }

    void RunPane::end()
    {
        timer_.stop();
        run_.reset();
        code_.clear();
        shown_ = 0;
        output_->clear();
        input_->clear();
        setVisible(false);
    }

    void RunPane::poll()
    {
        if (!run_)
            return;
        const auto before = run_->phase();
        show(run_->read());
        if (run_->phase() != before)
            showState();
        if (run_->phase() != core::code::Run::Phase::Ended)
            timer_.start();
    }

    void RunPane::show(std::string text)
    {
        if (text.empty())
            return;
        if (text.size() + shown_ <= MOST_SHOWN)
        {
            QTextCursor end(output_->document());
            end.movePosition(QTextCursor::End);
            end.insertText(qs(text));
            shown_ += text.size();
        }
        else
        {
            std::string whole = textOf(*output_);
            if (cut_)
                whole.erase(0, std::string_view(CUT).size());
            whole += text;
            // Half of it goes at once, so that this is not done for every line. A whole line comes first.
            whole.erase(0, whole.size() - std::min(whole.size(), MOST_SHOWN / 2));
            const auto line = whole.find('\n');
            if (line != std::string::npos && line + 1 < whole.size())
                whole.erase(0, line + 1);
            else
                while (!whole.empty() && (static_cast<unsigned char>(whole.front()) & 0xC0) == 0x80)
                    whole.erase(whole.begin());
            cut_ = true;
            whole.insert(0, CUT);
            setText(*output_, whole);
            shown_ = whole.size();
        }
        output_->moveCursor(QTextCursor::End); // the end stays in sight
    }

    void RunPane::showState()
    {
        const bool isRunning = run_ && run_->phase() == core::code::Run::Phase::Running;
        state_->setText(qs(run_ ? run_->state() : "Not started"));
        setClass(state_, !run_ || (run_->phase() == core::code::Run::Phase::Ended && !run_->succeeded()) ? "overdue" : "dim");
        stop_->setEnabled(run_ && run_->phase() != core::code::Run::Phase::Ended);
        const bool isTyping = input_->hasFocus();
        for (QWidget* const each : {static_cast<QWidget*>(input_), static_cast<QWidget*>(send_), static_cast<QWidget*>(finish_)})
            each->setEnabled(isRunning);
        if (isRunning)
            input_->setFocus(); // who runs a program that asks wants to answer
        else if (isTyping)
            again_->setFocus();
    }

    void RunPane::send()
    {
        if (!run_ || run_->phase() != core::code::Run::Phase::Running)
            return;
        run_->write(str(input_->text()) + "\n");
        input_->clear();
    }
}
