#include <CNAUI/scene/control/ProgressIndicator.hpp>

#include "ui/Dialogs.hpp"

namespace treemd::ui::dialogs
{
    std::shared_ptr<ComboBox<std::string>> aiModelBox(const std::string& model)
    {
        auto box = std::make_shared<ComboBox<std::string>>();
        for (const auto& each : ai::MODELS)
            box->getItems().add(each.id);
        box->setEditable(true); // for models that are newer than this program
        box->setValue(model);
        return box;
    }

    std::shared_ptr<ComboBox<std::string>> aiEffortBox(const std::string& effort)
    {
        auto box = std::make_shared<ComboBox<std::string>>();
        for (const char* each : ai::EFFORTS)
            box->getItems().add(each);
        box->setValue(effort);
        return box;
    }

    namespace
    {
        /// A field for an instruction with the earlier ones below it, @p more, and the model and the effort, which hold for
        /// what comes later too.
        std::optional<std::string> askFor(Host& host, const std::string& header, const std::string& examples, const std::vector<std::string>& known, const std::vector<std::shared_ptr<scene::Node>>& more)
        {
            Dialog<std::string> dialog;
            dialog.initOwner(owner(host));
            dialog.setTitle("Claude");
            dialog.setHeaderText(header);
            dialog.setResizable(true);
            const ButtonType run("Run", ButtonBar::ButtonData::OK_DONE);
            dialog.getDialogPane()->getButtonTypes().addAll(std::vector<ButtonType>{run, ButtonType::CANCEL});

            auto instruction = std::make_shared<TextArea>();
            instruction->setPromptText(examples);
            instruction->setWrapText(true);
            instruction->setPrefSize(px(520), px(90));
            auto content = std::make_shared<VBox>(8.0, instruction);
            if (!known.empty())
            {
                auto earlier = std::make_shared<ListView<std::string>>();
                earlier->getItems().setAll(known);
                earlier->setPrefSize(px(520), px(110));
                earlier->getSelectionModel()->selectedIndexProperty().addListener([list = earlier.get(), field = instruction.get()](const auto&, const int&, const int& index) {
                    if (index >= 0 && index < list->getItems().size())
                        field->setText(list->getItems().get(index));
                });
                content->getChildren().addAll(styledLabel("Earlier instructions", "dim small"), earlier);
            }
            for (const auto& each : more)
                content->getChildren().add(each);
            const ai::Choice before = host.aiChoice();
            auto model = aiModelBox(before.model), effort = aiEffortBox(before.effort);
            auto choice = std::make_shared<HBox>(8.0, std::make_shared<Label>("Model"), model, std::make_shared<Label>("Effort"), effort);
            choice->setAlignment(Pos::CENTER_LEFT);
            content->getChildren().addAll(choice, styledLabel("Another model or effort holds until Tree MD ends; then those of the settings are used again.", "dim small"));
            dialog.getDialogPane()->setContent(content);

            // Ctrl+Enter runs it, as Enter is a new line here.
            instruction->addEventFilter(KeyEvent::KEY_PRESSED, [&dialog, field = instruction.get()](KeyEvent& event) {
                if (event.getCode() != KeyCode::ENTER || !event.isShortcutDown())
                    return;
                event.consume();
                if (!trim(field->getText()).empty())
                    dialog.setResult(trim(field->getText()));
            });
            dialog.setResultConverter([run, field = instruction.get()](const std::optional<ButtonType>& button) -> std::optional<std::string> {
                const std::string wanted = trim(field->getText());
                return button == run && !wanted.empty() ? std::optional(wanted) : std::nullopt;
            });
            dialog.setOnShown([instruction](DialogEvent&) { application::Platform::runLater([instruction] { instruction->requestFocus(); }); });
            auto wanted = wait(dialog);
            if (wanted)
            {
                const std::string chosen = trim(model->getEditor()->getText());
                if (const ai::Choice after{chosen.empty() ? before.model : chosen, effort->getValue()}; after != before)
                    host.setAiChoice(after);
            }
            return wanted;
        }
    }

    std::optional<std::string> askInstruction(Host& host, const std::string& text)
    {
        auto shown = std::make_shared<TextArea>(text);
        shown->setEditable(false);
        shown->setWrapText(true);
        shown->setPrefSize(px(520), px(110));
        return askFor(host, "What should Claude do with the selected text?", "For example: Translate to English. Make it shorter. Turn it into a list.", host.settings().aiInstructions,
                      {styledLabel("The selected text", "dim small"), shown});
    }

    std::optional<std::string> askNewText(Host& host, bool canRead, bool& readsNote)
    {
        auto reads = std::make_shared<CheckBox>("Let Claude read this note, so that the text fits in");
        reads->setSelected(canRead && readsNote);
        reads->setDisable(!canRead);
        const auto wanted = askFor(host, "What should Claude write where the caret is?", "For example: Explain copy on write in one paragraph. A table of the planets. A list of what to pack for a week in the mountains.",
                                   host.settings().aiNewTexts, {reads, styledLabel("Without it, only the instruction is sent, and the language of the code if the caret is in a block of code.", "dim small")});
        if (canRead)
            readsNote = reads->isSelected();
        return wanted;
    }

    std::optional<std::string> runAi(Host& host, const std::string& header, const ai::Request& request, const std::string& text, const std::function<std::string(const std::string&)>& fit)
    {
        Dialog<ButtonType> dialog;
        dialog.initOwner(owner(host));
        dialog.setTitle("Claude");
        dialog.setHeaderText(header);
        dialog.setResizable(true);
        const ButtonType apply("Apply", ButtonBar::ButtonData::OK_DONE);
        dialog.getDialogPane()->getButtonTypes().addAll(std::vector<ButtonType>{apply, ButtonType::CANCEL});
        const auto enable = [pane = dialog.getDialogPane().get(), apply](bool on) {
            if (const auto button = pane->lookupButton(apply))
                button->setDisable(!on);
        };
        enable(false);

        auto busy = std::make_shared<ProgressIndicator>();
        busy->setMaxSize(px(22), px(22));
        auto state = std::make_shared<Label>("Claude is working…");
        state->setWrapText(true);
        state->setMinHeight(Region::USE_PREF_SIZE); // an error may have several lines
        HBox::setHgrow(state, Priority::ALWAYS);
        auto line = std::make_shared<HBox>(8.0, busy, state);
        line->setAlignment(Pos::CENTER_LEFT);
        // The answer can still be edited before it is used.
        auto answer = std::make_shared<TextArea>();
        answer->setWrapText(true);
        answer->setEditable(false);
        auto pages = std::make_shared<TabPane>(std::make_shared<Tab>("Result", answer));
        if (!text.empty())
        {
            auto before = std::make_shared<TextArea>(text);
            before->setWrapText(true);
            before->setEditable(false);
            pages->getTabs().add(std::make_shared<Tab>("Text before", before));
        }
        pages->setTabClosingPolicy(TabPane::TabClosingPolicy::UNAVAILABLE);
        pages->setPrefSize(px(640), px(360));
        auto cost = styledLabel("", "dim small");
        auto content = std::make_shared<VBox>(8.0, line, pages, cost);
        VBox::setVgrow(pages, Priority::ALWAYS);
        dialog.getDialogPane()->setContent(content);

        std::string used;
        // The job goes with this function; its calls stop then.
        const auto job = host.startAi(
            request, [answer = answer.get()](const std::string& partly) { answer->setText(partly); },
            [&text, &fit, enable, answer = answer.get(), busy = busy.get(), state = state.get(), cost = cost.get(), used = &used](const ai::Result& result) {
                *used = result.usage.text();
                cost->setText(*used);
                busy->setVisible(false);
                busy->setManaged(false);
                if (!result.ok())
                {
                    state->setText(result.error);
                    state->getStyleClass().add("error-text");
                    return;
                }
                const std::string fitting = fit(result.text);
                answer->setText(fitting);
                answer->setEditable(true);
                state->setText(fitting == text ? "Claude has found nothing to change." : "Check the result. Nothing is changed until you apply it.");
                enable(true);
            });
        const auto button = wait(dialog);
        if (!used.empty())
            host.showStatus("Claude: " + used); // also when the answer was not used: it was paid for
        return button == apply ? std::optional(answer->getText()) : std::nullopt;
    }
}
