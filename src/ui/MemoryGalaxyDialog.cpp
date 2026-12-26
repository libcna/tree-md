// The import of the cards of Memory Galaxy; see core/MemoryGalaxy.hpp, which also says when to remove it.
#include <CNAUI/scene/control/PasswordField.hpp>

#include "ui/Dialogs.hpp"

namespace treemd::ui::dialogs
{
    namespace
    {
        /// Asks until @p accept does not throw. False if the user gave up.
        bool askUntil(Host& host, const std::string& header, const std::shared_ptr<VBox>& content, const std::string& action, const std::function<void()>& accept)
        {
            const ButtonType agree(action, ButtonBar::ButtonData::OK_DONE);
            Dialog<ButtonType> dialog;
            dialog.initOwner(owner(host));
            dialog.setTitle(APP_NAME);
            dialog.setHeaderText(header);
            dialog.getDialogPane()->getButtonTypes().addAll(std::vector<ButtonType>{agree, ButtonType::CANCEL});
            auto wrong = styledLabel("", "error-text");
            wrong->setWrapText(true);
            wrong->setPrefWidth(px(440));
            content->getChildren().add(wrong);
            dialog.getDialogPane()->setContent(content);
            bool done = false;
            dialog.getDialogPane()->lookupButton(agree)->addEventFilter(event::ActionEvent::ACTION, [&](event::ActionEvent& event) {
                try
                {
                    accept();
                    done = true;
                }
                catch (const std::exception& failure)
                {
                    wrong->setText(failure.what());
                    event.consume();
                }
            });
            (void)wait(dialog);
            return done;
        }

        std::shared_ptr<Label> text(const std::string& words)
        {
            auto label = std::make_shared<Label>(words);
            label->setWrapText(true);
            label->setPrefWidth(px(440));
            return label;
        }
    }

    std::optional<GalaxyChoice> chooseGalaxy(Host& host, const std::string& noteTitle)
    {
        GalaxyChoice choice;
        std::vector<galaxy::Space> spaces;
        auto address = std::make_shared<TextField>(choice.server.address), port = std::make_shared<TextField>(choice.server.port);
        address->setPrefColumnCount(26);
        port->setPrefColumnCount(6);
        auto token = std::make_shared<PasswordField>();
        token->setPromptText("mg_…");
        auto first = std::make_shared<VBox>(8.0, text("The cards of one space become notes below '" + noteTitle + "'. Memory Galaxy has to run; nothing is changed there."), std::make_shared<Label>("Address"), address,
                                            std::make_shared<Label>("Port"), port, std::make_shared<Label>("Token of its REST API (read only is enough; it is not stored)"), token);
        const bool isConnected = askUntil(host, "Import from Memory Galaxy", first, "Connect", [&] {
            choice.server = {address->getText(), port->getText(), token->getText()};
            if (!work(host.stage(), "Memory Galaxy is asked for its spaces.", [&](const WorkProgress&, const std::atomic<bool>& cancelled) {
                    spaces = galaxy::spaces(choice.server, cancelled);
                    return true;
                }))
                throw std::runtime_error("It was cancelled.");
            if (spaces.empty())
                throw std::runtime_error("There is no space in Memory Galaxy.");
        });
        token->clear();
        if (!isConnected)
            return std::nullopt;

        auto box = std::make_shared<ComboBox<std::string>>();
        for (const auto& space : spaces)
            box->getItems().add(space.name);
        box->getSelectionModel()->select(0);
        const bool isChosen = askUntil(host, "Which space do you want to import?", std::make_shared<VBox>(8.0, box), "Read the cards", [&] {
            const auto& space = spaces.at(static_cast<std::size_t>(std::max(0, box->getSelectionModel()->getSelectedIndex())));
            choice.space = space.name;
            if (!work(host.stage(), "The cards are being read.", [&](const WorkProgress&, const std::atomic<bool>& cancelled) {
                    choice.cards = galaxy::cards(choice.server, space.id, cancelled);
                    return true;
                }))
                throw std::runtime_error("It was cancelled.");
        });
        choice.server.token.clear();
        return isChosen ? std::optional(std::move(choice)) : std::nullopt;
    }

    void showNames(Host& host, const std::string& header, const std::string& words, const std::vector<std::string>& names)
    {
        Dialog<ButtonType> dialog;
        dialog.initOwner(owner(host));
        dialog.setTitle(APP_NAME);
        dialog.setHeaderText(header);
        dialog.getDialogPane()->getButtonTypes().add(ButtonType::OK);
        auto box = std::make_shared<VBox>(8.0, text(words));
        if (!names.empty())
        {
            auto list = std::make_shared<TextArea>(join(names, "\n"));
            list->setEditable(false);
            list->setPrefRowCount(12);
            box->getChildren().add(list);
        }
        dialog.getDialogPane()->setContent(box);
        (void)wait(dialog);
    }
}
