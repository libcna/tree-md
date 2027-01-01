#include <QBoxLayout>
#include <QLineEdit>
#include <QRegularExpression>

#include "treemd/ui/Dialogs.hpp"

namespace treemd::ui::dialogs
{
    QLineEdit* passwordField(const std::string& prompt)
    {
        auto* made = new LineField;
        made->setPlaceholderText(qs(prompt));
        made->setEchoMode(QLineEdit::Password);
        return made;
    }

    bool askFields(QWidget* window, const std::string& header, const std::string& text, const std::vector<QLineEdit*>& fields, const std::string& action, const std::function<std::string()>& accept,
                   const std::string& other, bool* otherChosen)
    {
        Box dialog(owner(window), APP_NAME, header);
        dialog.addCancel();
        auto* agree = dialog.addButton(action, Box::Place::Accept);
        auto* another = otherChosen != nullptr ? dialog.addButton(other, Box::Place::Left) : nullptr;
        auto* explanation = wrappedLabel(text);
        explanation->setMinimumWidth(px(440));
        if (text.find("https://") != std::string::npos)
        {
            static const QRegularExpression address("(https://[\\w./-]*\\w)");
            explanation->setTextFormat(Qt::RichText);
            explanation->setText(qs(text).toHtmlEscaped().replace(address, "<a href=\"\\1\">\\1</a>").replace('\n', "<br>"));
            explanation->setOpenExternalLinks(true);
        }
        auto* wrong = wrappedLabel("", "overdue");
        auto* content = column(8, {explanation});
        for (auto* each : fields)
            content->layout()->addWidget(each);
        content->layout()->addWidget(wrong);
        dialog.setContent(content);
        dialog.setFirst(fields.front());
        bool done = false;
        // The dialog stays while something is wrong, so that not all has to be typed again.
        dialog.setCheck([&](QPushButton* pressed) {
            if (pressed != agree)
                return true;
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
                return true;
            wrong->setText(qs(problem));
            fields.front()->setFocus();
            fields.front()->selectAll();
            return false;
        });
        const auto* const pressed = dialog.wait();
        if (another != nullptr && pressed == another)
            *otherChosen = true;
        return done;
    }

    std::string problemOfPassword(const QLineEdit& chosen, const QLineEdit& repeated, int leastLetters)
    {
        if (core::utils::countCharacters(str(chosen.text())) < leastLetters)
            return "At least " + std::to_string(leastLetters) + " characters, please. A few words are better than a short one with odd signs.";
        return chosen.text() != repeated.text() ? "The two passwords are not the same." : "";
    }

    namespace
    {
        QLineEdit* field(const std::string& prompt) { return passwordField(prompt); }
        bool ask(Host& host, const std::string& header, const std::string& text, const std::vector<QLineEdit*>& fields, const std::string& action, const std::function<std::string()>& accept,
                 const std::string& other = {}, bool* otherChosen = nullptr)
        {
            return askFields(host.widget(), header, text, fields, action, accept, other, otherChosen);
        }
        std::string problemOf(const QLineEdit& chosen, const QLineEdit& repeated) { return problemOfPassword(chosen, repeated, 8); }
        std::string counted(int notes, const std::string& one, const std::string& more) { return std::to_string(notes) + (notes == 1 ? one : more); }
    }

    bool unlockNotes(Host& host)
    {
        Store& store = host.vault().store();
        if (store.isUnlocked())
            return true;
        if (!store.hasPassword())
        {
            auto *chosen = field("Password"), *repeated = field("The same again");
            return ask(host, "Choose a password for the encrypted notes",
                       "One password is for all encrypted notes of this vault. It is stored nowhere: if you forget it, nobody can bring the texts back.\n\n"
                       "The text of a note and its earlier states are encrypted. Its title, tags, properties, tasks and attached files stay readable. Encrypted texts are not found by the search and not exported.\n\n"
                       "Copies of the database that were made before still have the text as it was. Remove them yourself if they should not.",
                       {chosen, repeated}, "Encrypt", [&]() -> std::string {
                           const std::string problem = problemOf(*chosen, *repeated);
                           if (problem.empty())
                               store.choosePassword(str(chosen->text()));
                           return problem;
                       });
        }
        auto* password = field("Password");
        bool forgotten = false;
        const bool done = ask(host, "Unlock the encrypted notes", "They are locked again when they were not used for a while and when the program ends.", {password}, "Unlock",
                              [&]() -> std::string { return store.unlock(str(password->text())) ? "" : "This is not the password."; }, "Forgotten…", &forgotten);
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
        auto *chosen = field("The new password"), *repeated = field("The new one again");
        int left = 0;
        const bool open = store.isUnlocked();
        const std::string text = open ? "The notes are unlocked at this moment, so nothing is lost: all of them open with the new password from now on."
                                      : "Without the forgotten password nobody can read the texts that are encrypted now. They stay in their places, encrypted, and the new password does not open them.\n\n"
                                        "If the old password comes back to your mind, press Unlock in such a note: it is then opened and gets the new password.\n\n"
                                        "Copies of the database that were made before a note was encrypted still have its text.";
        if (!ask(host, "A new password for the encrypted notes", text, {chosen, repeated}, open ? "Change" : "Leave them encrypted", [&]() -> std::string {
                const std::string problem = problemOf(*chosen, *repeated);
                if (problem.empty())
                    left = store.replacePassword(str(chosen->text()));
                return problem;
            }))
            return false;
        host.showStatus(left == 0 ? "The password is changed." : "The new password holds. " + counted(left, " note is", " notes are") + " still encrypted with the forgotten one.");
        return true;
    }

    bool recoverNotes(Host& host)
    {
        Store& store = host.vault().store();
        auto* password = field("The earlier password");
        int count = 0;
        if (!ask(host, "This note has an earlier password", "Its text was encrypted before the password of the vault was replaced. With the earlier password it is opened, together with all others of the same password, and gets the present one.",
                 {password}, "Unlock", [&]() -> std::string {
                     count = store.recover(str(password->text()));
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
        auto *before = field("The present password"), *chosen = field("The new password"), *repeated = field("The new one again");
        if (ask(host, "Change the password of the encrypted notes", "Copies of the database that were made before still open with the present password.", {before, chosen, repeated}, "Change", [&]() -> std::string {
                const std::string problem = problemOf(*chosen, *repeated);
                return !problem.empty() ? problem : store.changePassword(str(before->text()), str(chosen->text())) ? "" : "This is not the present password.";
            }))
            host.showStatus("The password is changed.");
    }
}
