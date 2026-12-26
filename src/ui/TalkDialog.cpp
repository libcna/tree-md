// Asking Claude about the notes, and agreeing to the changes that it proposes.
#include <CNAUI/scene/control/ComboBox.hpp>
#include <CNAUI/scene/control/MenuButton.hpp>
#include <CNAUI/scene/control/ProgressIndicator.hpp>
#include <CNAUI/scene/layout/FlowPane.hpp>

#include "ui/Dialogs.hpp"
#include "ui/MarkdownView.hpp"

namespace treemd::ui::dialogs
{
    namespace
    {
        struct Preset
        {
            const char *name, *question;
        };
        constexpr Preset PRESETS[] = {
            {"Tags for this note", "Propose tags for the note that I am looking at."},
            {"Links to other notes", "Find notes that belong together with the one that I am looking at, and propose links to them in its text."},
            {"Split this note", "Propose how to split the note that I am looking at into several notes."},
            {"A better title", "Propose a better title for the note that I am looking at."},
            {"Properties", "Propose properties for the note that I am looking at, of the kind that my other notes have."},
            {"A better place", "Propose where in the trees the note that I am looking at belongs, if there is a better place for it."},
            {"Tasks out of the text", "Propose tasks for what the note that I am looking at says is still to be done, with deadlines where it names them."},
            {"Notes that say the same", "Look for notes that say the same as the one that I am looking at, and propose to merge them."},
            {"An overview", "Propose a new note below the one that I am looking at, which sums up the notes below it, with links to them."},
        };

        /// For the pages of a PDF; it needs no note that is open.
        constexpr Preset FROM_PDF = {"Pages of a PDF into the notes", "Work through the pages of the PDF that I have added. Look which of my notes are about the same subjects, and propose changes that bring what the pages teach into these notes. Propose new notes only for what has no place yet."};

        /// What the user sees and does while the dialog is open.
        class TalkView : public VBox, public Deferred
        {
        public:
            TalkView(Host& host, TalkState& state, std::string note, std::string tree, const std::string& treeName, ai::Ask read, ai::Ask write, std::function<void(const std::string&, bool)> follow)
                : host_(host), state_(state), note_(std::move(note)), tree_(std::move(tree)), read_(std::move(read)), write_(std::move(write)), follow_(std::move(follow))
            {
                setSpacing(px(8));
                where_ = std::make_shared<ComboBox<std::string>>();
                where_->getItems().addAll(std::vector<std::string>{"All trees", "Only the tree '" + treeName + "'"});
                where_->setValue(where_->getItems().get(state.onlyTree ? 1 : 0));
                again_ = toolButton("New conversation", "Forgets this one. A long conversation costs more with every question.", [this] {
                    state_.talk.reset();
                    showAll();
                    input_->requestFocus();
                });
                auto top = std::make_shared<HBox>(px(10), where_, spring(), again_);
                top->setAlignment(Pos::CENTER_LEFT);

                entries_ = std::make_shared<VBox>(px(6));
                entries_->getStyleClass().add("talk");
                scroll_ = std::make_shared<ScrollPane>(entries_);
                scroll_->getStyleClass().add("preview-scroll");
                scroll_->setFitToWidth(true);
                scroll_->setHbarPolicy(ScrollPane::ScrollBarPolicy::NEVER);
                scroll_->setPrefSize(px(760), px(400));
                VBox::setVgrow(scroll_, Priority::ALWAYS);

                busy_ = std::make_shared<ProgressIndicator>();
                busy_->setMaxSize(px(18), px(18));
                progress_ = styledLabel("", "dim small");
                HBox::setHgrow(progress_, Priority::ALWAYS);
                working_ = std::make_shared<HBox>(px(8), busy_, progress_);
                working_->setAlignment(Pos::CENTER_LEFT);

                input_ = std::make_shared<TextArea>(state.draft);
                input_->setPromptText("For example: What did I decide about the roof? Which notes have something to do with soup?");
                input_->setWrapText(true);
                input_->setPrefHeight(px(64));
                input_->setMinHeight(px(48));
                input_->addEventFilter(KeyEvent::KEY_PRESSED, [this](KeyEvent& event) {
                    if (event.getCode() != KeyCode::ENTER || event.isShiftDown())
                        return;
                    event.consume();
                    ask();
                });
                ask_ = std::make_shared<Button>("Ask");
                ask_->setTooltip(std::make_shared<Tooltip>("Enter; Shift+Enter is a new line"));
                ask_->setMinWidth(Region::USE_PREF_SIZE);
                ask_->setOnAction([this] {
                    if (job_)
                        stop();
                    else
                        ask();
                });
                attached_ = std::make_shared<FlowPane>(px(6), px(4));
                HBox::setHgrow(input_, Priority::ALWAYS);
                auto line = std::make_shared<HBox>(px(8), input_, ask_);
                line->setAlignment(Pos::CENTER_LEFT);

                const ai::Choice choice = host_.aiChoice();
                model_ = aiModelBox(choice.model);
                effort_ = aiEffortBox(choice.effort);
                auto presets = std::make_shared<MenuButton>("Suggestions");
                presets->setTooltip(std::make_shared<Tooltip>("Questions about the note that is open, or about pages of a PDF"));
                for (const auto& each : PRESETS)
                {
                    auto item = std::make_shared<MenuItem>(each.name);
                    item->setOnAction([this, question = std::string(each.question)] { later([this, question] { prepare(question); }); });
                    item->setDisable(note_.empty());
                    presets->getItems().add(item);
                }
                auto fromPdf = std::make_shared<MenuItem>(FROM_PDF.name);
                fromPdf->setOnAction([this] {
                    later([this] {
                        prepare(FROM_PDF.question);
                        if (state_.pages.empty())
                            addPages();
                    });
                });
                presets->getItems().add(fromPdf);
                cost_ = styledLabel("", "dim small");
                auto choices = std::make_shared<HBox>(px(8), std::make_shared<Label>("Model"), model_, std::make_shared<Label>("Effort"), effort_, presets, spring(), cost_);
                choices->setAlignment(Pos::CENTER_LEFT);
                auto sent = styledLabel("Claude searches your notes itself. What it finds and reads is sent to Anthropic: titles, tags, properties, tasks and texts. Of encrypted notes it sees all but the text. Of a PDF only the pages are sent that you choose.", "dim small");
                sent->setWrapText(true);
                sent->setPrefWidth(px(760));
                sent->setMinHeight(Region::USE_PREF_SIZE);
                getChildren().addAll(std::vector<NodePtr>{top, scroll_, working_, attached_, line, choices, sent});
                showAll();
            }

            /// Puts a question into the field.
            void prepare(const std::string& question)
            {
                if (job_)
                    return;
                input_->setText(question);
                input_->end();
                input_->requestFocus();
            }
            void focus()
            {
                input_->requestFocus();
                input_->end();
            }
            /// At the end: what is kept for the next time.
            void leave()
            {
                if (job_)
                    stop();
                state_.draft = trim(input_->getText());
                state_.onlyTree = where_->getSelectionModel()->getSelectedIndex() == 1;
                rememberChoice();
            }

        private:
            void rememberChoice()
            {
                const ai::Choice before = host_.aiChoice();
                const std::string model = trim(model_->getEditor()->getText());
                if (const ai::Choice after{model.empty() ? before.model : model, effort_->getValue()}; after != before)
                    host_.setAiChoice(after);
            }

            void ask()
            {
                const std::string question = trim(input_->getText());
                if (job_)
                    return;
                rememberChoice();
                if (question.empty() && !state_.pages.empty())
                {
                    prepare(FROM_PDF.question); // the user sees what is asked, and can change it
                    return;
                }
                if (question.empty())
                {
                    if (state_.talk && state_.talk->again())
                    {
                        send();
                        showAll();
                    }
                    return;
                }
                const bool onlyTree = where_->getSelectionModel()->getSelectedIndex() == 1;
                if (!state_.talk)
                {
                    state_.talk = std::make_unique<ai::Talk>(read_, onlyTree ? tree_ : std::string());
                    state_.used.clear();
                }
                try
                {
                    state_.talk->question(question, note_, state_.pages);
                }
                catch (const std::exception& failure)
                {
                    showError(host_, "The question could not be asked.", failure.what());
                    return;
                }
                input_->clear();
                state_.pages.clear();
                send();
                showAll();
            }

            void send()
            {
                ai::Request request = host_.settings().aiByProgram ? state_.talk->agentRequest() : state_.talk->request();
                const ai::Choice choice = host_.aiChoice();
                host_.settings().address(request);
                request.useTool = [this](int turn, const std::string& tool, const std::string& input) {
                    ai::ToolAnswer answer = state_.talk->use(turn, tool, input);
                    showState();
                    return answer;
                };
                request.model = choice.model;
                request.effort = choice.effort;
                partly_.clear();
                job_ = host_.startAi(
                    request,
                    [this](const std::string& text) {
                        partly_ = text;
                        showPartly();
                    },
                    [this](const ai::Result& result) {
                        // Not from within the job, which goes with the next one.
                        later([this, result] {
                            if (!job_)
                                return; // stopped meanwhile
                            job_.reset();
                            if (state_.talk->take(result))
                            {
                                send();
                                showState();
                                showPartly();
                            }
                            else
                                showAll();
                        });
                    });
            }

            void addPages()
            {
                if (job_)
                    return;
                std::size_t pages = state_.talk ? state_.talk->pages() : 0, bytes = state_.talk ? state_.talk->pageBytes() : 0;
                for (const auto& each : state_.pages)
                {
                    pages += each.pages.size();
                    bytes += each.data.size();
                }
                for (auto& each : choosePdfPages(host_, pages, bytes))
                    state_.pages.push_back(std::move(each));
                showState();
                focus();
            }
            /// The pages that go with the next question.
            void showPages()
            {
                auto add = toolButton("Add a PDF…", "Claude gets the pages that you choose, together with your next question.", [this] { later([this] { addPages(); }); });
                add->setDisable(job_ != nullptr);
                std::vector<NodePtr> nodes{add};
                for (std::size_t i = 0; i < state_.pages.size(); ++i)
                {
                    auto away = toolButton("✕", "Do not send these pages", [this, i] {
                        later([this, i] {
                            if (i < state_.pages.size())
                                state_.pages.erase(state_.pages.begin() + static_cast<std::ptrdiff_t>(i));
                            showState();
                        });
                    });
                    away->setDisable(job_ != nullptr);
                    auto chip = std::make_shared<HBox>(px(4), std::make_shared<Label>(state_.pages[i].text()), away);
                    chip->setAlignment(Pos::CENTER_LEFT);
                    chip->getStyleClass().add("talk-pages");
                    nodes.push_back(chip);
                }
                attached_->getChildren().setAll(nodes);
            }

            void stop()
            {
                job_.reset();
                state_.talk->stop();
                showAll();
            }

            // --- what is shown -----------------------------------------------------------------------------------------

            std::shared_ptr<MarkdownView> textView(const std::string& markdown)
            {
                auto view = std::make_shared<MarkdownView>();
                view->getStyleClass().add("talk-text");
                view->setLook(MarkdownView::lookOf(host_.settings()));
                MarkdownView::Callbacks callbacks;
                callbacks.openLink = [this](const std::string& address) { host_.openExternally(address); };
                callbacks.openWikiLink = [this](const std::string& target, bool newTab) {
                    later([this, target, newTab] { follow_(target, newTab); });
                };
                callbacks.lookUp = [this](const std::string& target) {
                    const auto notes = host_.vault().store().resolveLink(target);
                    return MarkdownView::Target{notes.empty()       ? MarkdownView::Target::State::Missing
                                                : notes.size() == 1 ? MarkdownView::Target::State::Found
                                                                    : MarkdownView::Target::State::Ambiguous,
                                                notes.size() == 1 ? notes.front().title : std::string()};
                };
                view->setCallbacks(std::move(callbacks));
                view->setMarkdown(markdown);
                return view;
            }

            void showAll()
            {
                std::vector<NodePtr> nodes;
                partlyView_.reset();
                if (!state_.talk)
                {
                    auto hint = styledLabel("Ask something that your notes can answer. The answer has links to the notes that it comes from.\nYou can also ask for changes: tags, properties, links, moving, merging or splitting notes, tasks. Claude only proposes them, and nothing is changed before you agree.\nWith pages of a PDF, Claude can answer from them, or propose how to bring what they say into your notes.", "dim");
                    hint->setWrapText(true);
                    hint->setMinHeight(Region::USE_PREF_SIZE);
                    nodes.push_back(hint);
                }
                else
                {
                    for (const auto& entry : state_.talk->entries())
                    {
                        if (entry.isQuestion)
                        {
                            auto question = styledLabel(entry.text, "talk-question");
                            question->setWrapText(true);
                            question->setMinHeight(Region::USE_PREF_SIZE);
                            question->setMaxWidth(Region::MAX_VALUE);
                            nodes.push_back(question);
                        }
                        else
                            nodes.push_back(textView(entry.text));
                    }
                    if (job_)
                    {
                        partlyView_ = textView({});
                        nodes.push_back(partlyView_);
                    }
                    else if (!state_.talk->steps().empty())
                    {
                        auto steps = styledLabel(join(state_.talk->steps(), " · "), "dim small");
                        steps->setWrapText(true);
                        steps->setMinHeight(Region::USE_PREF_SIZE);
                        nodes.push_back(steps);
                    }
                    if (!job_ && !state_.talk->error().empty())
                    {
                        auto error = styledLabel(state_.talk->error() + "\nPress Ask to try it once more, or write another question.", "error-text");
                        error->setWrapText(true);
                        error->setMinHeight(Region::USE_PREF_SIZE);
                        nodes.push_back(error);
                    }
                    if (!job_ && !state_.talk->proposals().empty())
                    {
                        nodes.push_back(cardsBar());
                        for (std::size_t i = 0; i < state_.talk->proposals().size(); ++i)
                            nodes.push_back(card(i));
                    }
                }
                entries_->getChildren().setAll(nodes);
                showState();
                // After the new parts have got their places.
                later([this] {
                    later([this] { scroll_->setVvalue(scroll_->getVmax()); });
                });
            }

            void showPartly()
            {
                if (partlyView_)
                    partlyView_->setMarkdown(ai::withoutWebPictures(partly_));
            }

            void showState()
            {
                const bool isBusy = job_ != nullptr, hasBegun = state_.talk != nullptr;
                working_->setVisible(isBusy);
                working_->setManaged(isBusy);
                showPages();
                ask_->setText(isBusy ? "Stop" : "Ask");
                where_->setDisable(hasBegun);
                again_->setDisable(isBusy || !hasBegun);
                if (isBusy)
                    progress_->setText(state_.talk->steps().empty() ? "Claude is working…" : state_.talk->steps().back() + "…");
                state_.used = hasBegun ? state_.talk->usage().text() : std::string();
                cost_->setText(state_.used);
            }

            /// A proposal with what can be done about it.
            NodePtr card(std::size_t index)
            {
                using State = ai::Proposal::State;
                const ai::Proposal& proposal = state_.talk->proposals()[index];
                auto summary = styledLabel(proposal.summary(), "proposal-title");
                summary->setWrapText(true);
                summary->setMinHeight(Region::USE_PREF_SIZE);
                auto reason = styledLabel(proposal.reason + (proposal.remark.empty() ? "" : "\n" + proposal.remark), "dim");
                reason->setWrapText(true);
                reason->setMinHeight(Region::USE_PREF_SIZE);
                auto buttons = std::make_shared<HBox>(px(8));
                buttons->setAlignment(Pos::CENTER_LEFT);
                const auto button = [&](const std::string& text, void (TalkView::*action)(std::size_t)) {
                    auto made = std::make_shared<Button>(text);
                    made->setMinWidth(Region::USE_PREF_SIZE);
                    made->setOnAction([this, index, action] { later([this, index, action] { (this->*action)(index); }); });
                    buttons->getChildren().add(made);
                };
                switch (proposal.state)
                {
                case State::Open:
                    if (proposal.hasText())
                        button(proposal.kind == ai::Proposal::Kind::Trash ? "Show the note…" : "Show the change…", &TalkView::show);
                    button("Apply", &TalkView::apply);
                    button("Refuse", &TalkView::refuse);
                    break;
                case State::Applied:
                    buttons->getChildren().add(styledLabel("Applied", "dim"));
                    button("Take it back", &TalkView::takeBack);
                    break;
                case State::Refused:
                    buttons->getChildren().add(styledLabel("Refused", "dim"));
                    button("Consider it again", &TalkView::reopen);
                    break;
                case State::TakenBack:
                    buttons->getChildren().add(styledLabel("Taken back", "dim"));
                    button("Consider it again", &TalkView::reopen);
                    break;
                }
                auto box = std::make_shared<VBox>(px(4), summary, reason, buttons);
                if (const auto problem = problems_.find(index); problem != problems_.end())
                {
                    auto told = styledLabel(problem->second, "error-text");
                    told->setWrapText(true);
                    told->setMinHeight(Region::USE_PREF_SIZE);
                    box->getChildren().add(told);
                }
                box->getStyleClass().add("proposal");
                return box;
            }

            std::size_t countOf(ai::Proposal::State state) const { return static_cast<std::size_t>(std::ranges::count(state_.talk->proposals(), state, &ai::Proposal::state)); }
            /// What can be done with all proposals at once, if there are several.
            NodePtr cardsBar()
            {
                using State = ai::Proposal::State;
                auto bar = std::make_shared<HBox>(px(8));
                bar->setAlignment(Pos::CENTER_LEFT);
                const std::size_t open = countOf(State::Open), applied = countOf(State::Applied);
                const auto button = [&](const std::string& text, State from, const std::function<void(std::size_t)>& action) {
                    auto made = std::make_shared<Button>(text);
                    made->setMinWidth(Region::USE_PREF_SIZE);
                    made->setOnAction([this, from, action] {
                        later([this, from, action] {
                            // Those that build on an earlier one come after it, and go before it.
                            const std::size_t count = state_.talk->proposals().size();
                            for (std::size_t i = 0; i < count; ++i)
                                if (const std::size_t at = from == State::Applied ? count - 1 - i : i; state_.talk->proposals()[at].state == from)
                                    action(at);
                            showCards();
                        });
                    });
                    bar->getChildren().add(made);
                };
                if (open > 1)
                {
                    bar->getChildren().add(styledLabel(std::to_string(open) + " proposals wait for you", "dim"));
                    button("Apply all", State::Open, [this](std::size_t index) { problemOf(index, ai::apply(state_.talk->proposals()[index], write_)); });
                    button("Refuse all", State::Open, [this](std::size_t index) { state_.talk->proposals()[index].state = State::Refused; });
                }
                if (applied > 1)
                    button("Take all back", State::Applied, [this](std::size_t index) { problemOf(index, ai::takeBack(state_.talk->proposals()[index], write_)); });
                bar->setVisible(!bar->getChildren().isEmpty());
                bar->setManaged(!bar->getChildren().isEmpty());
                return bar;
            }
            /// Of several that are done at once, each says at its own place why it was not possible.
            void problemOf(std::size_t index, const std::string& problem)
            {
                if (problem.empty())
                    problems_.erase(index);
                else
                    problems_[index] = problem;
            }

            void apply(std::size_t index)
            {
                problems_.erase(index);
                if (const std::string problem = ai::apply(state_.talk->proposals()[index], write_); !problem.empty())
                    showError(host_, "The change was not made.", problem);
                else
                    host_.showStatus("Applied: " + state_.talk->proposals()[index].summary());
                showCards();
            }
            void takeBack(std::size_t index)
            {
                if (const std::string problem = ai::takeBack(state_.talk->proposals()[index], write_); !problem.empty())
                    showError(host_, "The change could not be taken back.", problem);
                showCards();
            }
            void refuse(std::size_t index)
            {
                problems_.erase(index);
                state_.talk->proposals()[index].state = ai::Proposal::State::Refused;
                showCards();
            }
            void reopen(std::size_t index)
            {
                state_.talk->proposals()[index].state = ai::Proposal::State::Open;
                showCards();
            }
            /// Only the proposals, which are the last of what is shown, so that the place stays where the user is.
            void showCards()
            {
                auto& children = entries_->getChildren();
                const auto count = static_cast<int>(state_.talk->proposals().size());
                children.set(children.size() - count - 1, cardsBar());
                for (int i = 0; i < count; ++i)
                    children.set(children.size() - count + i, card(static_cast<std::size_t>(i)));
            }

            void show(std::size_t index)
            {
                const ai::Proposal& proposal = state_.talk->proposals()[index];
                std::string problem;
                const auto texts = ai::textsOf(proposal, read_, problem);
                if (!texts)
                {
                    showError(host_, "The change cannot be made any more.", problem);
                    return;
                }
                Dialog<ButtonType> dialog;
                dialog.initOwner(owner(host_));
                dialog.setTitle("Claude");
                dialog.setHeaderText(proposal.summary());
                dialog.setResizable(true);
                const ButtonType agree("Apply", ButtonBar::ButtonData::OK_DONE);
                dialog.getDialogPane()->getButtonTypes().addAll(std::vector<ButtonType>{agree, ButtonType::CLOSE});
                auto pages = std::make_shared<TabPane>(std::make_shared<Tab>(proposal.kind == ai::Proposal::Kind::NewNote ? "The new note" : proposal.kind == ai::Proposal::Kind::Merge ? "The merged note" : "The note", diffView(texts->first, texts->second)));
                if (proposal.kind == ai::Proposal::Kind::Split)
                    for (const auto& part : proposal.passages)
                        pages->getTabs().add(std::make_shared<Tab>(part.title, diffView({}, part.after)));
                pages->setTabClosingPolicy(TabPane::TabClosingPolicy::UNAVAILABLE);
                pages->setPrefSize(px(660), px(420));
                dialog.getDialogPane()->setContent(pages);
                if (wait(dialog) == agree)
                    apply(index);
            }

            Host& host_;
            TalkState& state_;
            std::string note_, tree_;
            ai::Ask read_, write_;
            std::function<void(const std::string&, bool)> follow_;
            std::shared_ptr<ComboBox<std::string>> where_, model_, effort_;
            std::shared_ptr<Button> again_, ask_;
            std::shared_ptr<VBox> entries_;
            std::shared_ptr<ScrollPane> scroll_;
            std::shared_ptr<ProgressIndicator> busy_;
            std::shared_ptr<HBox> working_;
            std::shared_ptr<Label> progress_, cost_;
            std::shared_ptr<TextArea> input_;
            std::shared_ptr<FlowPane> attached_;
            std::shared_ptr<MarkdownView> partlyView_; ///< the answer that is being written
            std::string partly_;
            std::map<std::size_t, std::string> problems_; ///< why proposals could not be applied or taken back
            std::unique_ptr<ai::Job> job_;
        };
    }

    std::optional<TalkLink> showTalk(Host& host, TalkState& state, Id note, Id tree, const ai::Ask& read, const ai::Ask& write)
    {
        Store& store = host.vault().store();
        const auto info = note != 0 ? store.info(note) : std::nullopt;
        auto shown = store.tree(info ? info->treeId : tree);
        if (state.talk && !state.talk->tree().empty()) // it stays with its tree, whichever is shown now
            for (const auto& each : store.trees())
                if (each.uuid == state.talk->tree())
                    shown = each;
        std::optional<TalkLink> link;
        Dialog<ButtonType> dialog;
        dialog.initOwner(owner(host));
        dialog.setTitle("Claude");
        dialog.setHeaderText("Ask about your notes");
        dialog.setResizable(true);
        dialog.getDialogPane()->getButtonTypes().add(ButtonType::CLOSE);
        auto view = std::make_shared<TalkView>(host, state, info ? info->uuid : std::string(), shown ? shown->uuid : std::string(), shown ? shown->name : std::string(), read, write,
                                               [&](const std::string& target, bool newTab) {
                                                   link = TalkLink{target, newTab};
                                                   dialog.setResult(ButtonType::CLOSE);
                                               });
        dialog.getDialogPane()->setContent(view);
        dialog.setOnShown([view](DialogEvent&) { application::Platform::runLater([view] { view->focus(); }); });
        (void)wait(dialog);
        view->leave();
        if (!state.used.empty())
            host.showStatus("Claude: " + state.used);
        return link;
    }
}
