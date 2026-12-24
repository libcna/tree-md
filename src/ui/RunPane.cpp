#include "ui/RunPane.hpp"

namespace treemd::ui
{
    namespace
    {
        constexpr std::size_t MOST_SHOWN = 100'000; ///< bytes; a text area with more gets slow
        constexpr const char* CUT = "[The beginning is not shown.]\n";
    }

    RunPane::RunPane(Host& host) : VBox(4.0), host_(host)
    {
        getStyleClass().add("run-pane");
        title_ = styledLabel("", "run-title");
        state_ = styledLabel("", "dim");
        stop_ = std::make_shared<Button>("Stop");
        stop_->setOnAction([this] {
            if (run_)
                run_->stop();
        });
        again_ = std::make_shared<Button>("Run again");
        again_->setOnAction([this] { run(code::Runner(runner_), std::string(code_)); });
        auto close = std::make_shared<Button>("Close");
        close->setTooltip(std::make_shared<Tooltip>("Ends the program and hides its output"));
        close->setOnAction([this] { end(); });
        for (const auto& button : {stop_, again_, close})
            button->setMinWidth(Region::USE_PREF_SIZE);
        auto head = std::make_shared<HBox>(8.0, title_, state_, spring(), stop_, again_, close);
        head->setAlignment(Pos::CENTER_LEFT);

        output_ = std::make_shared<TextArea>();
        output_->setEditable(false);
        output_->setWrapText(true);
        output_->getStyleClass().add("run-output");
        output_->setPrefHeight(px(170));
        VBox::setVgrow(output_, Priority::ALWAYS);

        input_ = std::make_shared<TextField>();
        input_->setPromptText("Input for the program, Enter sends the line");
        input_->setOnAction([this] { send(); });
        HBox::setHgrow(input_, Priority::ALWAYS);
        send_ = std::make_shared<Button>("Send");
        send_->setOnAction([this] { send(); });
        finish_ = std::make_shared<Button>("End of input");
        finish_->setTooltip(std::make_shared<Tooltip>("Tells the program that nothing more comes, as Ctrl+D does in a terminal"));
        finish_->setOnAction([this] {
            if (run_)
                run_->closeInput();
        });
        for (const auto& button : {send_, finish_})
            button->setMinWidth(Region::USE_PREF_SIZE);
        auto line = std::make_shared<HBox>(6.0, input_, send_, finish_);
        line->setAlignment(Pos::CENTER_LEFT);

        getChildren().addAll(head, output_, line);
        setVisible(false);
        setManaged(false);
        timer_.setOnFinished([this] { poll(); });
        applySettings();
    }

    RunPane::~RunPane() { timer_.stop(); }

    void RunPane::applySettings()
    {
        const auto font = Font::font(monospaceFamily(), px(std::max(8, host_.settings().editorFontSize - 1)));
        output_->setFont(font);
        input_->setFont(font);
    }

    void RunPane::run(const code::Runner& runner, const std::string& code)
    {
        timer_.stop();
        run_.reset();
        runner_ = runner;
        code_ = code;
        cut_ = false;
        output_->clear();
        input_->clear();
        title_->setText(runner.language);
        setVisible(true);
        setManaged(true);
        try
        {
            run_ = std::make_unique<code::Run>(runner, code);
        }
        catch (const std::exception& error)
        {
            show(std::string(error.what()) + "\nHow the code of each language is run stands in File, Settings, Code.\n");
        }
        showState();
        if (run_)
            timer_.playFromStart();
    }

    void RunPane::end()
    {
        timer_.stop();
        run_.reset();
        code_.clear();
        output_->clear();
        input_->clear();
        setVisible(false);
        setManaged(false);
    }

    void RunPane::poll()
    {
        if (!run_)
            return;
        const auto before = run_->phase();
        show(run_->read());
        if (run_->phase() != before)
            showState();
        if (run_->phase() != code::Run::Phase::Ended)
            timer_.playFromStart();
    }

    void RunPane::show(std::string text)
    {
        if (text.empty())
            return;
        if (text.size() + output_->getText().size() <= MOST_SHOWN)
            output_->appendText(text);
        else
        {
            std::string whole = output_->getText();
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
            output_->setText(CUT + whole);
        }
        output_->positionCaret(output_->getLength()); // the end stays in sight
    }

    void RunPane::showState()
    {
        const bool running = run_ && run_->phase() == code::Run::Phase::Running;
        state_->setText(run_ ? run_->state() : "Not started");
        state_->getStyleClass().setAll(std::vector<std::string>{"label", !run_ || (run_->phase() == code::Run::Phase::Ended && !run_->succeeded()) ? "overdue" : "dim"});
        stop_->setDisable(!run_ || run_->phase() == code::Run::Phase::Ended);
        const bool typing = input_->isFocused();
        for (const NodePtr& each : {NodePtr(input_), NodePtr(send_), NodePtr(finish_)})
            each->setDisable(!running);
        if (running)
            input_->requestFocus(); // who runs a program that asks wants to answer
        else if (typing)
            again_->requestFocus();
    }

    void RunPane::send()
    {
        if (!run_ || run_->phase() != code::Run::Phase::Running)
            return;
        run_->write(input_->getText() + "\n");
        input_->clear();
    }
}
