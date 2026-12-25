#include <CNAUI/scene/control/ComboBox.hpp>

#include "core/ApiScript.hpp"
#include "ui/Dialogs.hpp"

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

        std::shared_ptr<TextArea> codeArea(const std::string& prompt, double height)
        {
            auto area = std::make_shared<TextArea>();
            area->setFont(Font::font(monospaceFamily(), px(12)));
            area->setWrapText(true);
            area->setPromptText(prompt);
            area->setPrefSize(px(760), px(height));
            return area;
        }

        /// The fields for one request.
        class RequestForm : public VBox
        {
        public:
            RequestForm(Host& host, Id note, Id tree) : VBox(6.0)
            {
                const auto info = note != 0 ? host.vault().store().info(note) : std::nullopt;
                const auto shown = host.vault().store().tree(info ? info->treeId : tree);
                noteId_ = info ? info->uuid : "<id>";
                treeId_ = shown ? shown->uuid : "<id>";
                method_ = std::make_shared<ComboBox<std::string>>();
                method_->getItems().addAll(std::vector<std::string>{"GET", "POST", "PATCH", "DELETE"});
                method_->getSelectionModel()->select(0);
                address_ = std::make_shared<TextField>("/trees");
                address_->setPromptText("The address, such as /trees");
                HBox::setHgrow(address_, Priority::ALWAYS);
                auto examples = std::make_shared<MenuButton>("Examples");
                examples->setMinWidth(Region::USE_PREF_SIZE);
                std::shared_ptr<Menu> group;
                for (const auto& each : EXAMPLES)
                {
                    if (!group || group->getText() != each.group)
                        examples->getItems().add(group = std::make_shared<Menu>(each.group));
                    auto item = std::make_shared<MenuItem>(each.text);
                    item->setOnAction([this, &each] { show(each); });
                    group->getItems().add(item);
                }
                auto line = std::make_shared<HBox>(4.0, method_, address_, examples);
                line->setAlignment(Pos::CENTER_LEFT);
                parameters_ = std::make_shared<VBox>(3.0);
                auto more = toolButton("+ Parameter", "One more parameter, which is written behind '?' in the address", [this] { addParameter({}, {}); });
                match_ = std::make_shared<TextField>();
                match_->setPromptText("if you like: the ETag of the note as you have seen it");
                HBox::setHgrow(match_, Priority::ALWAYS);
                auto matching = std::make_shared<HBox>(6.0, more, spring(), std::make_shared<Label>("If-Match"), match_);
                matching->setAlignment(Pos::CENTER_LEFT);
                body_ = codeArea("The body in JSON, for POST and PATCH", 120);
                VBox::setVgrow(body_, Priority::ALWAYS);
                getChildren().addAll(std::vector<NodePtr>{line, parameters_, matching, body_});
                setPadding(Insets(8));
            }

            [[nodiscard]] api::Request request() const
            {
                api::Request result;
                result.method = method_->getValue();
                api::setAddress(result, address_->getText());
                for (const auto& [name, value] : fields_)
                    if (!trim(name->getText()).empty())
                        result.query[trim(name->getText())] = value->getText();
                result.ifMatch = trim(match_->getText());
                result.body = trim(body_->getText());
                return result;
            }
            void show(const api::Request& request)
            {
                method_->setValue(request.method);
                address_->setText(request.path);
                parameters_->getChildren().clear();
                fields_.clear();
                for (const auto& [name, value] : request.query)
                    addParameter(name, value);
                match_->setText(request.ifMatch);
                body_->setText(request.body);
            }
            [[nodiscard]] const std::shared_ptr<TextField>& address() const { return address_; }

        private:
            void show(const Example& example)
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
                show(request);
            }
            void addParameter(const std::string& name, const std::string& value)
            {
                auto key = std::make_shared<TextField>(name), text = std::make_shared<TextField>(value);
                key->setPromptText("Name");
                key->setPrefWidth(px(130));
                text->setPromptText("Value");
                HBox::setHgrow(text, Priority::ALWAYS);
                auto remove = std::make_shared<Button>("✕");
                remove->getStyleClass().add("chip-remove");
                remove->setFocusTraversable(false);
                auto row = std::make_shared<HBox>(4.0, key, text, remove);
                row->setAlignment(Pos::CENTER_LEFT);
                remove->setOnAction([this, row = std::weak_ptr<HBox>(row), key = key.get()] {
                    std::erase_if(fields_, [key](const auto& field) { return field.first.get() == key; });
                    application::Platform::runLater([parameters = parameters_, row] {
                        if (const auto there = row.lock())
                            parameters->getChildren().remove(there);
                    });
                });
                fields_.emplace_back(key, text);
                parameters_->getChildren().add(row);
            }

            std::string noteId_, treeId_;
            std::shared_ptr<ComboBox<std::string>> method_;
            std::shared_ptr<TextField> address_, match_;
            std::shared_ptr<VBox> parameters_;
            std::vector<std::pair<std::shared_ptr<TextField>, std::shared_ptr<TextField>>> fields_;
            std::shared_ptr<TextArea> body_;
        };
    }

    void showApiConsole(Host& host, Id note, Id tree, RequestDraft& draft, const std::function<api::Response(const api::Request&)>& ask)
    {
        Dialog<ButtonType> dialog;
        dialog.initOwner(owner(host));
        dialog.setTitle("Internal API");
        dialog.setHeaderText("Read and change the notes with requests like those of REST. They stay in Tree MD: there is no server.");
        dialog.setResizable(true);
        dialog.getDialogPane()->getButtonTypes().add(ButtonType::CLOSE);

        auto form = std::make_shared<RequestForm>(host, note, tree);
        if (draft.one)
            form->show(*draft.one);
        auto script = codeArea("", 200);
        script->setText(draft.several.empty() ? SCRIPT : draft.several);
        VBox::setVgrow(script, Priority::ALWAYS);
        auto explanation = styledLabel("They are done one after the other, up to the first that fails; what was done before it stays. '###' begins a request and may give it a name: {{name.id}} is then the id in its answer.", "dim small");
        explanation->setWrapText(true);
        auto several = std::make_shared<VBox>(6.0, explanation, script);
        several->setPadding(Insets(8));
        auto pages = std::make_shared<TabPane>(std::make_shared<Tab>("One request", form), std::make_shared<Tab>("Several requests", several));
        pages->setTabClosingPolicy(TabPane::TabClosingPolicy::UNAVAILABLE);
        pages->getSelectionModel()->select(draft.isSeveral ? 1 : 0);

        auto answer = codeArea("The answer comes here.", 230);
        answer->getStyleClass().add("api-answer");
        answer->setEditable(false);
        VBox::setVgrow(answer, Priority::ALWAYS);
        const auto send = [&, pages = pages.get(), form = form.get(), script = script.get(), answer = answer.get()] {
            std::string text;
            try
            {
                const bool isOne = pages->getSelectionModel()->getSelectedIndex() == 0;
                const auto steps = isOne ? std::vector<api::Step>{{"", form->request()}} : api::readRequests(script->getText());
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
            answer->setText(text);
            answer->positionCaret(0);
        };
        auto go = std::make_shared<Button>("Send");
        go->setTooltip(std::make_shared<Tooltip>("Do it now (Ctrl+Enter)"));
        go->setOnAction(send);
        auto add = toolButton("Add to the several requests", "Writes this request as a text behind the others", [pages = pages.get(), form = form.get(), script = script.get()] {
            const std::string before = trim(script->getText());
            script->setText((before.empty() || before == trim(SCRIPT) ? "" : before + "\n\n") + "###\n" + api::written(form->request()));
            pages->getSelectionModel()->select(1);
        });
        add->visibleProperty().bind(pages->getSelectionModel()->selectedIndexProperty().isEqualTo(0));
        auto bar = std::make_shared<HBox>(8.0, go, add, spring(), toolButton("Copy the answer", "", [answer = answer.get()] {
                                              scene::input::ClipboardContent content;
                                              content.putString(answer->getText());
                                              scene::input::Clipboard::getSystemClipboard().setContent(content);
                                          }));
        bar->setAlignment(Pos::CENTER_LEFT);
        auto content = std::make_shared<VBox>(6.0, pages, bar, answer);
        if (!host.vault().store().keepsHistory())
        {
            auto warning = styledLabel("The history is switched off (Settings, History). A text that a request replaces cannot be brought back.", "overdue");
            warning->setWrapText(true);
            content->getChildren().add(1, warning);
        }
        content->addEventFilter(KeyEvent::KEY_PRESSED, [send](KeyEvent& event) {
            if (event.getCode() != KeyCode::ENTER || !event.isShortcutDown())
                return;
            event.consume();
            send();
        });
        dialog.getDialogPane()->setContent(content);
        dialog.setOnShown([address = form->address()](DialogEvent&) { application::Platform::runLater([address] { address->requestFocus(); }); });
        (void)wait(dialog);
        draft = {form->request(), script->getText(), pages->getSelectionModel()->getSelectedIndex() == 1};
    }
}
