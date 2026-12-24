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

        /// Asks until @p accept takes what was typed; it returns what is wrong with it, or nothing. @p other is one more button
        /// that closes the dialog, and @p otherChosen tells that it did.
        bool ask(Host& host, const std::string& header, const std::string& text, const std::vector<std::shared_ptr<PasswordField>>& fields, const std::string& action,
                 const std::function<std::string()>& accept, const std::string& other = {}, bool* otherChosen = nullptr)
        {
            const ButtonType agree(action, ButtonBar::ButtonData::OK_DONE), another(other, ButtonBar::ButtonData::LEFT);
            Dialog<ButtonType> dialog;
            dialog.initOwner(owner(host));
            dialog.setTitle(APP_NAME);
            dialog.setHeaderText(header);
            dialog.getDialogPane()->getButtonTypes().addAll(std::vector<ButtonType>{agree, ButtonType::CANCEL});
            if (otherChosen)
            {
                dialog.getDialogPane()->getButtonTypes().add(another);
                dialog.getDialogPane()->lookupButton(another)->addEventHandler(event::ActionEvent::ACTION, [otherChosen](event::ActionEvent&) { *otherChosen = true; });
            }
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

        std::string counted(int notes, const std::string& one, const std::string& more) { return std::to_string(notes) + (notes == 1 ? one : more); }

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
        bool forgotten = false;
        const bool done = ask(host, "Unlock the encrypted notes", "They are locked again when they were not used for a while and when the program ends.", {password}, "Unlock",
                              [&]() -> std::string { return store.unlock(password->getText()) ? "" : "This is not the password."; }, "Forgotten…", &forgotten);
        return done || (forgotten && replacePassword(host));
    }

    bool replacePassword(Host& host)
    {
        Store& store = host.vault().store();
        if (!store.hasPassword())
        {
            inform(host, "There is no password yet.", "It is chosen when the first note is encrypted: Note, Encryption, Encrypted.");
            return false;
        }
        const auto chosen = field("The new password"), repeated = field("The new one again");
        int left = 0;
        const bool open = store.isUnlocked();
        const std::string text = open ? "The notes are unlocked at this moment, so nothing is lost: all of them open with the new password from now on."
                                      : "Without the forgotten password nobody can read the texts that are encrypted now. They stay in their places, encrypted, and the new password does not open them.\n\n"
                                        "If the old password comes back to your mind, press Unlock in such a note: it is then opened and gets the new password.\n\n"
                                        "Copies of the database that were made before a note was encrypted still have its text.";
        if (!ask(host, "A new password for the encrypted notes", text, {chosen, repeated}, open ? "Change" : "Leave them encrypted", [&]() -> std::string {
                const std::string problem = problemOf(*chosen, *repeated);
                if (problem.empty())
                    left = store.replacePassword(chosen->getText());
                return problem;
            }))
            return false;
        host.showStatus(left == 0 ? "The password is changed." : "The new password holds. " + counted(left, " note is", " notes are") + " still encrypted with the forgotten one.");
        return true;
    }

    bool recoverNotes(Host& host)
    {
        Store& store = host.vault().store();
        const auto password = field("The earlier password");
        int count = 0;
        if (!ask(host, "This note has an earlier password", "Its text was encrypted before the password of the vault was replaced. With the earlier password it is opened, together with all others of the same password, and gets the present one.",
                 {password}, "Unlock", [&]() -> std::string {
                     count = store.recover(password->getText());
                     return count > 0 ? "" : "This password opens none of these notes.";
                 }))
            return false;
        host.showStatus(counted(count, " note", " notes") + " can be read again, with the present password.");
        return true;
    }

    void changePassword(Host& host)
    {
        Store& store = host.vault().store();
        if (!store.hasPassword())
        {
            inform(host, "There is no password yet.", "It is chosen when the first note is encrypted: Note, Encryption, Encrypted.");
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
