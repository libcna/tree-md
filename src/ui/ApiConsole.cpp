#include <QComboBox>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QMenu>
#include <QShortcut>
#include <QVBoxLayout>

#include "core/ApiScript.hpp"
#include "ui/Clipboard.hpp"
#include "ui/Dialogs.hpp"
#include "ui/Widgets.hpp"

namespace treemd::ui::dialogs
{
    namespace
    {
        struct Example
        {
            const char *group, *text, *method, *address, *body;
        };
        /// {note} and {tree} are those that are shown in the window.
        constexpr Example EXAMPLES[] = {
            {"Trees", "All trees", "GET", "/trees", ""},
            {"Trees", "New tree", "POST", "/trees", R"({"name": "Recipes"})"},
            {"Trees", "Rename the tree", "PATCH", "/trees/{tree}", R"({"name": "Recipes"})"},
            {"Trees", "The notes of the tree", "GET", "/trees/{tree}/notes", ""},
            {"Notes", "The note that is shown", "GET", "/notes/{note}", ""},
            {"Notes", "New note", "POST", "/trees/{tree}/notes", "{\n  \"title\": \"Soup\",\n  \"content\": \"# Soup\\n\\nWater and salt.\",\n  \"tags\": [\"cooking\"]\n}"},
            {"Notes", "New note below the one that is shown", "POST", "/trees/{tree}/notes", "{\n  \"title\": \"Soup\",\n  \"parent\": \"{note}\"\n}"},
            {"Notes", "Change the note", "PATCH", "/notes/{note}", "{\n  \"title\": \"Another title\",\n  \"tags\": [\"cooking\", \"winter\"]\n}"},
            {"Notes", "Add a text to its end", "POST", "/notes/{note}/append", R"({"text": "One more line."})"},
            {"Notes", "Move it to the top of the tree", "POST", "/notes/{note}/move", "{\n  \"tree\": \"{tree}\",\n  \"parent\": null,\n  \"position\": 0\n}"},
            {"Notes", "Move it to the trash", "DELETE", "/notes/{note}", ""},
            {"Notes", "Its earlier states", "GET", "/notes/{note}/versions", ""},
            {"Notes", "The note of today", "POST", "/daily", ""},
            {"Notes", "An idea for the Inbox", "POST", "/inbox", R"({"text": "An idea"})"},
            {"Finding", "Notes by their title", "GET", "/notes?find=soup&limit=10", ""},
            {"Finding", "Search the texts", "GET", "/search?q=soup tag:cooking&limit=20", ""},
            {"Finding", "Notes with a tag", "GET", "/notes?tag=cooking", ""},
            {"Finding", "Favourites", "GET", "/notes?favorite=true", ""},
            {"Finding", "All tags", "GET", "/tags", ""},
            {"Finding", "Wanted notes of the tree", "GET", "/trees/{tree}/wanted", ""},
            {"Finding", "The trash", "GET", "/trash", ""},
            {"Tasks", "The open tasks", "GET", "/tasks", ""},
            {"Tasks", "New task for the note", "POST", "/tasks", "{\n  \"title\": \"Buy salt\",\n  \"note\": \"{note}\",\n  \"deadline\": \"2027-01-31\",\n  \"repeat_days\": 0,\n  \"asap\": false\n}"},
            {"Tasks", "The reminders", "GET", "/reminders", ""},
            {"Tasks", "Remind of the note in a week", "POST", "/notes/{note}/reminders", R"({"days": 7, "text": "Read it again"})"},
            {"Tasks", "A month of the calendar", "GET", "/calendar?from=2027-01-01&to=2027-01-31", ""},
        };

        constexpr const char* SCRIPT = "### tree\n"
                                       "POST /trees\n"
                                       "\n"
                                       "{\"name\": \"Recipes\"}\n"
                                       "\n"
                                       "### soup\n"
                                       "POST /trees/{{tree.id}}/notes\n"
                                       "\n"
                                       "{\"title\": \"Soup\", \"content\": \"Water and salt.\"}\n"
                                       "\n"
                                       "###\n"
                                       "POST /notes/{{soup.id}}/append\n"
                                       "\n"
                                       "{\"text\": \"More salt.\"}\n";

        TextArea* codeArea(const std::string& prompt, double height) { return new Sized<TextArea>(QSize(px(998), px(height)), prompt, true); }

        /// The fields for one request.
        class RequestForm : public QFrame
        {
        public:
            RequestForm(Host& host, Id note, Id tree)
            {
                const auto info = note != 0 ? host.vault().store().info(note) : std::nullopt;
                const auto shown = host.vault().store().tree(info ? info->treeId : tree);
                noteId_ = info ? info->uuid : "<id>";
                treeId_ = shown ? shown->uuid : "<id>";
                method_ = new QComboBox;
                method_->addItems({"GET", "POST", "PATCH", "DELETE"});
                method_->setMinimumWidth(px(98));
                address_ = new QLineEdit("/trees");
                address_->setPlaceholderText("The address, such as /trees");
                auto* examples = new MenuButton("Examples");
                auto* groups = new QMenu(examples);
                QMenu* group = nullptr;
                for (const auto& each : EXAMPLES)
                {
                    if (group == nullptr || group->title() != each.group)
                        group = groups->addMenu(each.group);
                    group->addAction(each.text, this, [this, &each] { showExample(each); });
                }
                examples->setMenu(groups);
                auto* parameters = new QFrame;
                parameters_ = new QVBoxLayout(parameters);
                parameters_->setContentsMargins(0, 0, 0, 0);
                parameters_->setSpacing(3);
                auto* more = toolButton("+ Parameter", "One more parameter, which is written behind '?' in the address", [this] { addParameter({}, {}); });
                match_ = new Sized<QLineEdit>(QSize(px(500), address_->sizeHint().height()));
                match_->setPlaceholderText("if you like: the ETag of the note as you have seen it");
                body_ = codeArea("The body in JSON, for POST and PATCH", 120);

                auto* all = new QVBoxLayout(this);
                all->setContentsMargins(8, 8, 8, 8);
                all->setSpacing(6);
                all->addWidget(row(4, {method_, address_, examples}));
                all->addWidget(parameters);
                all->addWidget(row(6, {more, spring(), label("If-Match"), match_}));
                all->addWidget(body_, 1);
            }

            [[nodiscard]] api::Request request() const
            {
                api::Request result;
                result.method = str(method_->currentText());
                api::setAddress(result, str(address_->text()));
                for (const auto& [name, value] : fields_)
                    if (const std::string key = trim(str(name->text())); !key.empty())
                        result.query[key] = str(value->text());
                result.ifMatch = trim(str(match_->text()));
                result.body = trim(str(body_->toPlainText()));
                return result;
            }
            void showRequest(const api::Request& request)
            {
                method_->setCurrentText(qs(request.method));
                address_->setText(qs(request.path));
                clear(parameters_);
                fields_.clear();
                for (const auto& [name, value] : request.query)
                    addParameter(name, value);
                match_->setText(qs(request.ifMatch));
                body_->setPlainText(qs(request.body));
            }
            [[nodiscard]] QLineEdit* address() const { return address_; }

        private:
            void showExample(const Example& example)
            {
                const auto put = [this](std::string text) {
                    for (const auto& [name, id] : {std::pair<std::string, std::string>{"{note}", noteId_}, {"{tree}", treeId_}})
                        for (auto at = text.find(name); at != std::string::npos; at = text.find(name, at + id.size()))
                            text.replace(at, name.size(), id);
                    return text;
                };
                api::Request request;
                request.method = example.method;
                api::setAddress(request, put(example.address));
                request.body = put(example.body);
                showRequest(request);
            }
            void addParameter(const std::string& name, const std::string& value)
            {
                auto *key = new QLineEdit(qs(name)), *text = new QLineEdit(qs(value));
                key->setPlaceholderText("Name");
                key->setFixedWidth(px(130));
                text->setPlaceholderText("Value");
                auto* remove = button("✕");
                setClass(remove, "chip-remove");
                remove->setFocusPolicy(Qt::NoFocus);
                auto* line = row(4, {key, text, remove});
                QObject::connect(remove, &QPushButton::clicked, line, [this, line, key] {
                    std::erase_if(fields_, [key](const auto& field) { return field.first == key; });
                    line->hide();
                    line->deleteLater();
                });
                fields_.emplace_back(key, text);
                parameters_->addWidget(line);
            }

            std::string noteId_, treeId_;
            QComboBox* method_;
            QLineEdit *address_, *match_;
            QVBoxLayout* parameters_;
            std::vector<std::pair<QLineEdit*, QLineEdit*>> fields_;
            TextArea* body_;
        };
    }

    void showApiConsole(Host& host, Id note, Id tree, RequestDraft& draft, const std::function<api::Response(const api::Request&)>& ask)
    {
        Box dialog(owner(host), "Internal API", "Read and change the notes with requests like those of REST. They stay in Tree MD: there is no server.");
        dialog.addClose();

        auto* form = new RequestForm(host, note, tree);
        if (draft.one)
            form->showRequest(*draft.one);
        auto* script = codeArea("", 200);
        script->setPlainText(qs(draft.several.empty() ? SCRIPT : draft.several));
        auto* several = column(6, {wrappedLabel("They are done one after the other, up to the first that fails; what was done before it stays. '###' begins a request and may give it a name: {{name.id}} is then the id in its answer.", "dim small"), script});
        several->layout()->setContentsMargins(8, 8, 8, 8);
        auto* pages = new TabWidget;
        pages->addTab(form, "One request");
        pages->addTab(several, "Several requests");
        pages->setCurrentIndex(draft.isSeveral ? 1 : 0);

        auto* answer = codeArea("The answer comes here.", 230);
        setClass(answer, "api-answer");
        answer->setReadOnly(true);
        const auto send = [&, pages, form, script, answer] {
            std::string text;
            try
            {
                const bool isOne = pages->currentIndex() == 0;
                const auto steps = isOne ? std::vector<api::Step>{{"", form->request()}} : api::readRequests(str(script->toPlainText()));
                const auto outcomes = api::run(steps, ask);
                for (const auto& outcome : outcomes)
                    text += (isOne ? "" : (text.empty() ? "### " : "\n### ") + outcome.request.method + " " + api::addressOf(outcome.request) + "\n") + api::described(outcome.response);
                if (outcomes.size() < steps.size())
                    text += "\n### " + std::to_string(steps.size() - outcomes.size()) + " more not done, because this one failed.\n";
                else if (outcomes.empty())
                    text = "There is no request.";
            }
            catch (const std::exception& error)
            {
                text = error.what();
            }
            answer->setPlainText(qs(text));
        };
        auto* go = button("Send", send);
        setTip(go, "Do it now (Ctrl+Enter)");
        for (const auto key : {Qt::Key_Return, Qt::Key_Enter})
            QObject::connect(new QShortcut(QKeySequence(Qt::CTRL | key), &dialog), &QShortcut::activated, go, send);
        auto* add = toolButton("Add to the several requests", "Writes this request as a text behind the others", [pages, form, script] {
            const std::string before = trim(str(script->toPlainText()));
            script->setPlainText(qs((before.empty() || before == trim(SCRIPT) ? "" : before + "\n\n") + "###\n" + api::written(form->request())));
            pages->setCurrentIndex(1);
        });
        add->setVisible(!draft.isSeveral);
        QObject::connect(pages, &QTabWidget::currentChanged, add, [add](int index) { add->setVisible(index == 0); });
        auto* bar = row(8, {go, add, spring(), toolButton("Copy the answer", "", [answer] { copyToClipboard(str(answer->toPlainText())); })});
        QWidget* warning = nullptr;
        if (!host.vault().store().keepsHistory())
            warning = wrappedLabel("The history is switched off (Settings, History). A text that a request replaces cannot be brought back.", "overdue");
        dialog.setContent(column(6, {pages, warning, bar, answer}));
        form->address()->selectAll();
        dialog.setFirst(form->address());
        (void)dialog.wait();
        draft = {form->request(), str(script->toPlainText()), pages->currentIndex() == 1};
    }
}
