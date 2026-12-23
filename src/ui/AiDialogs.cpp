#include <CNAUI/scene/control/ProgressIndicator.hpp>

#include "ui/Dialogs.hpp"

namespace treemd::ui::dialogs
{
    std::optional<std::string> askInstruction(Host& host, const std::string& text)
    {
        Dialog<std::string> dialog;
        dialog.initOwner(owner(host));
        dialog.setTitle("Claude");
        dialog.setHeaderText("What should Claude do with the selected text?");
        dialog.setResizable(true);
        const ButtonType run("Run", ButtonBar::ButtonData::OK_DONE);
        dialog.getDialogPane()->getButtonTypes().addAll(std::vector<ButtonType>{run, ButtonType::CANCEL});

        auto instruction = std::make_shared<TextArea>();
        instruction->setPromptText("For example: Translate to English. Make it shorter. Turn it into a list.");
        instruction->setWrapText(true);
        instruction->setPrefSize(px(520), px(90));
        auto content = std::make_shared<VBox>(8.0, instruction);
        if (const auto& known = host.settings().aiInstructions; !known.empty())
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
        auto shown = std::make_shared<TextArea>(text);
        shown->setEditable(false);
        shown->setWrapText(true);
        shown->setPrefSize(px(520), px(110));
        content->getChildren().addAll(styledLabel("The selected text", "dim small"), shown);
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
        return wait(dialog);
    }

    std::optional<std::string> runAi(Host& host, const std::string& header, const ai::Request& request, const std::string& text)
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
        auto before = std::make_shared<TextArea>(text);
        before->setWrapText(true);
        before->setEditable(false);
        auto pages = std::make_shared<TabPane>(std::make_shared<Tab>("Result", answer), std::make_shared<Tab>("Text before", before));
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
            [&text, enable, answer = answer.get(), busy = busy.get(), state = state.get(), cost = cost.get(), used = &used](const ai::Result& result) {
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
                const std::string fitting = ai::fitted(result.text, text);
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
