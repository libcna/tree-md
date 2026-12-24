#include <CNAUI/scene/control/PasswordField.hpp>

#include "ui/Dialogs.hpp"

namespace treemd::ui::dialogs
{
    namespace
    {
        constexpr int LEAST_LETTERS = 8;

        std::shared_ptr<PasswordField> field(const std::string& prompt)
        {
            auto made = std::make_shared<PasswordField>();
            made->setPromptText(prompt);
            made->setPrefColumnCount(26);
            return made;
        }

        /// Asks until @p accept takes what was typed; it returns what is wrong with it, or nothing.
        bool ask(Host& host, const std::string& header, const std::string& text, const std::vector<std::shared_ptr<PasswordField>>& fields, const std::string& action,
                 const std::function<std::string()>& accept)
        {
            const ButtonType agree(action, ButtonBar::ButtonData::OK_DONE);
            Dialog<ButtonType> dialog;
            dialog.initOwner(owner(host));
            dialog.setTitle(APP_NAME);
            dialog.setHeaderText(header);
            dialog.getDialogPane()->getButtonTypes().addAll(std::vector<ButtonType>{agree, ButtonType::CANCEL});
            auto explanation = std::make_shared<Label>(text);
            explanation->setWrapText(true);
            explanation->setPrefWidth(px(440));
            auto wrong = styledLabel("", "overdue");
            wrong->setWrapText(true);
            wrong->setPrefWidth(px(440));
            auto box = std::make_shared<VBox>(8.0, explanation);
            for (const auto& each : fields)
                box->getChildren().add(each);
            box->getChildren().add(wrong);
            dialog.getDialogPane()->setContent(box);
            bool done = false;
            // The dialog stays while something is wrong, so that not all has to be typed again.
            dialog.getDialogPane()->lookupButton(agree)->addEventFilter(event::ActionEvent::ACTION, [&](event::ActionEvent& event) {
                std::string problem;
                try
                {
                    problem = accept();
                }
                catch (const std::exception& error)
                {
                    problem = error.what();
                }
                done = problem.empty();
                if (done)
                    return;
                wrong->setText(problem);
                fields.front()->requestFocus();
                fields.front()->selectAll();
                event.consume();
            });
            dialog.setOnShown([first = fields.front()](DialogEvent&) { application::Platform::runLater([first] { first->requestFocus(); }); });
            (void)wait(dialog);
            for (const auto& each : fields)
                each->clear();
            return done;
        }

        std::string problemOf(const PasswordField& chosen, const PasswordField& repeated)
        {
            if (countCharacters(chosen.getText()) < LEAST_LETTERS)
                return "At least " + std::to_string(LEAST_LETTERS) + " characters, please. A few words are better than a short one with odd signs.";
            return chosen.getText() != repeated.getText() ? "The two passwords are not the same." : "";
        }
    }

    bool unlockNotes(Host& host)
    {
        Store& store = host.vault().store();
        if (store.isUnlocked())
            return true;
        if (!store.hasPassword())
        {
            const auto chosen = field("Password"), repeated = field("The same again");
            return ask(host, "Choose a password for the encrypted notes",
                       "One password is for all encrypted notes of this vault. It is stored nowhere: if you forget it, nobody can bring the texts back.\n\n"
                       "The text of a note and its earlier states are encrypted. Its title, tags, properties, tasks and attached files stay readable. Encrypted texts are not found by the search and not exported.\n\n"
                       "Copies of the database that were made before still have the text as it was. Remove them yourself if they should not.",
                       {chosen, repeated}, "Encrypt", [&]() -> std::string {
                           const std::string problem = problemOf(*chosen, *repeated);
                           if (problem.empty())
                               store.choosePassword(chosen->getText());
                           return problem;
                       });
        }
        const auto password = field("Password");
        return ask(host, "Unlock the encrypted notes", "They are locked again when they were not used for a while and when the program ends.", {password}, "Unlock",
                   [&]() -> std::string { return store.unlock(password->getText()) ? "" : "This is not the password."; });
    }

    void changePassword(Host& host)
    {
        Store& store = host.vault().store();
        if (!store.hasPassword())
        {
            inform(host, "There is no password yet.", "It is chosen when the first note is encrypted: Note, Encrypted.");
            return;
        }
        const auto before = field("The present password"), chosen = field("The new password"), repeated = field("The new one again");
        if (ask(host, "Change the password of the encrypted notes", "Copies of the database that were made before still open with the present password.", {before, chosen, repeated}, "Change", [&]() -> std::string {
                const std::string problem = problemOf(*chosen, *repeated);
                return !problem.empty() ? problem : store.changePassword(before->getText(), chosen->getText()) ? "" : "This is not the present password.";
            }))
            host.showStatus("The password is changed.");
    }
}
