// Asking Claude about the notes, and agreeing to the changes that it proposes.
#include <algorithm>
#include <map>

#include <QComboBox>
#include <QHBoxLayout>
#include <QMenu>
#include <QScrollBar>
#include <QVBoxLayout>

#include "treemd/ui/Dialogs.hpp"
#include "treemd/ui/MarkdownView.hpp"
#include "treemd/ui/Widgets.hpp"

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
        class TalkView : public QFrame
        {
        public:
            TalkView(Host& host, TalkState& state, std::string note, std::string tree, const std::string& treeName, ai::Ask read, ai::Ask write, std::function<void(const std::string&, bool)> follow)
                : host_(host), state_(state), note_(std::move(note)), tree_(std::move(tree)), read_(std::move(read)), write_(std::move(write)), follow_(std::move(follow))
            {
                where_ = new QComboBox;
                where_->addItems({"All trees", qs("Only the tree '" + treeName + "'")});
                where_->setCurrentIndex(state.onlyTree ? 1 : 0);
                again_ = toolButton("New conversation", "Forgets this one. A long conversation costs more with every question.", [this] {
                    state_.talk.reset();
                    showAll();
                    input_->setFocus();
                });

                auto* talk = new QFrame;
                entries_ = new QVBoxLayout(talk);
                entries_->setContentsMargins(px(14), px(10), px(14), px(14));
                entries_->setSpacing(px(6));
                entries_->addStretch(1);
                scroll_ = new Sized<ScrollColumn>(QSize(px(760), px(400)), talk, "talk");
                scroll_->setFrameShape(QFrame::StyledPanel);

                progress_ = styledLabel("", "dim small");
                working_ = row(px(8), {new Spinner(px(18)), progress_, spring()});

                input_ = new Sized<TextArea>(QSize(px(400), px(64)), "For example: What did I decide about the roof? Which notes have something to do with soup?");
                setText(*input_, state.draft);
                input_->setMinimumHeight(px(48));
                filterKeys(input_, [this](QKeyEvent& event) {
                    if ((event.key() != Qt::Key_Return && event.key() != Qt::Key_Enter) || event.modifiers() & Qt::ShiftModifier)
                        return false;
                    ask();
                    return true;
                });
                ask_ = button("Ask", [this] {
                    if (job_)
                        stop();
                    else
                        ask();
                });
                setTip(ask_, "Enter; Shift+Enter is a new line");
                attached_ = new QFrame;
                new FlowLayout(attached_, px(6));

                const ai::Choice choice = host_.aiChoice();
                model_ = aiModelBox(choice.model);
                effort_ = aiEffortBox(choice.effort);
                auto* presets = new MenuButton("Suggestions");
                setTip(presets, "Questions about the note that is open, or about pages of a PDF");
                auto* suggested = new QMenu(presets);
                for (const auto& each : PRESETS)
                    suggested->addAction(each.name, this, [this, &each] { prepare(each.question); })->setEnabled(!note_.empty());
                suggested->addAction(FROM_PDF.name, this, [this] {
                    prepare(FROM_PDF.question);
                    if (state_.pages.empty())
                        later(this, [this] { addPages(); });
                });
                presets->setMenu(suggested);
                // What it costs may be a long text; it is cut before the others get smaller.
                for (QWidget* each : std::initializer_list<QWidget*>{model_, effort_, presets})
                    each->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
                cost_ = cutLabel("", "dim small");
                auto* sent = wrappedLabel("Claude searches your notes itself. What it finds and reads is sent to Anthropic: titles, tags, properties, tasks and texts. Of encrypted notes it sees all but the text. Of a PDF only the pages are sent that you choose.", "dim small");

                auto* all = new QVBoxLayout(this);
                all->setContentsMargins(0, 0, 0, 0);
                all->setSpacing(px(8));
                all->addWidget(row(px(10), {where_, spring(), again_}));
                all->addWidget(scroll_, 1);
                all->addWidget(working_);
                all->addWidget(attached_);
                all->addWidget(row(px(8), {input_, ask_}));
                all->addWidget(row(px(8), {label("Model"), model_, label("Effort"), effort_, presets, spring(), cost_}));
                all->addWidget(sent);
                showAll();
            }

            /// Puts a question into the field.
            void prepare(const std::string& question)
            {
                if (job_)
                    return;
                setText(*input_, question);
                focus();
            }
            void focus()
            {
                input_->setFocus();
                input_->moveCursor(QTextCursor::End);
            }
            [[nodiscard]] QWidget* input() const { return input_; }
            /// At the end: what is kept for the next time.
            void leave()
            {
                if (job_)
                    stop();
                state_.draft = core::utils::trim(textOf(*input_));
                state_.onlyTree = where_->currentIndex() == 1;
                rememberChoice();
            }

        private:
            void rememberChoice()
            {
                const ai::Choice before = host_.aiChoice();
                const std::string model = core::utils::trim(str(model_->currentText()));
                if (const ai::Choice after{model.empty() ? before.model : model, str(effort_->currentText())}; after != before)
                    host_.setAiChoice(after);
            }

            void ask()
            {
                const std::string question = core::utils::trim(textOf(*input_));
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
                if (!state_.talk)
                {
                    state_.talk = std::make_unique<ai::Talk>(read_, where_->currentIndex() == 1 ? tree_ : std::string());
                    state_.used.clear();
                    problems_.clear();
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
                        later(this, [this, result] {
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
                clear(attached_->layout());
                auto* add = toolButton("Add a PDF…", "Claude gets the pages that you choose, together with your next question.", [this] { later(this, [this] { addPages(); }); });
                add->setEnabled(job_ == nullptr);
                attached_->layout()->addWidget(add);
                for (std::size_t i = 0; i < state_.pages.size(); ++i)
                {
                    auto* away = toolButton("✕", "Do not send these pages", [this, i] {
                        later(this, [this, i] {
                            if (i < state_.pages.size())
                                state_.pages.erase(state_.pages.begin() + static_cast<std::ptrdiff_t>(i));
                            showState();
                        });
                    });
                    away->setEnabled(job_ == nullptr);
                    auto* chip = row(px(4), {label(state_.pages[i].text()), away});
                    chip->layout()->setContentsMargins(px(8), px(1), px(4), px(1));
                    setClass(chip, "talk-pages");
                    attached_->layout()->addWidget(chip);
                }
            }

            void stop()
            {
                job_.reset();
                state_.talk->stop();
                showAll();
            }

            // --- what is shown -----------------------------------------------------------------------------------------

            MarkdownView* textView(const std::string& markdown)
            {
                auto* view = new MarkdownView;
                setClass(view, "talk-text");
                view->showWhole(QMargins(0, 2, 0, 6));
                view->setLook(MarkdownView::lookOf(host_.settings()));
                MarkdownView::Callbacks callbacks;
                callbacks.openLink = [this](const std::string& address) { host_.openExternally(address); };
                callbacks.openWikiLink = [this](const std::string& target, const std::string&, bool newTab) {
                    later(this, [this, target, newTab] { follow_(target, newTab); });
                };
                callbacks.lookUp = [this](const std::string& target, const std::string&) {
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

            /// Puts something behind what is shown.
            void add(QWidget* widget) { entries_->insertWidget(entries_->count() - 1, widget); }

            void showAll()
            {
                clear(entries_);
                entries_->addStretch(1);
                partlyView_ = nullptr;
                bar_ = nullptr;
                cards_.clear();
                if (!state_.talk)
                    add(wrappedLabel("Ask something that your notes can answer. The answer has links to the notes that it comes from.\nYou can also ask for changes: tags, properties, links, moving, merging or splitting notes, tasks. Claude only proposes them, and nothing is changed before you agree.\nWith pages of a PDF, Claude can answer from them, or propose how to bring what they say into your notes.", "dim"));
                else
                {
                    for (const auto& entry : state_.talk->entries())
                        add(entry.isQuestion ? static_cast<QWidget*>(wrappedLabel(entry.text, "talk-question")) : textView(entry.text));
                    if (job_)
                        add(partlyView_ = textView({}));
                    else if (!state_.talk->steps().empty())
                        add(wrappedLabel(core::utils::join(state_.talk->steps(), " · "), "dim small"));
                    if (!job_ && !state_.talk->error().empty())
                        add(wrappedLabel(state_.talk->error() + "\nPress Ask to try it once more, or write another question.", "error-text"));
                    if (!job_ && !state_.talk->proposals().empty())
                    {
                        add(bar_ = cardsBar());
                        for (std::size_t i = 0; i < state_.talk->proposals().size(); ++i)
                            add(cards_.emplace_back(card(i)));
                    }
                }
                showState();
                // After the new parts have got their places.
                later(this, [this] {
                    later(this, [this] { scroll_->verticalScrollBar()->setValue(scroll_->verticalScrollBar()->maximum()); });
                });
            }

            void showPartly()
            {
                if (partlyView_ != nullptr)
                    partlyView_->setMarkdown(ai::withoutWebPictures(partly_));
            }

            void showState()
            {
                const bool isBusy = job_ != nullptr, hasBegun = state_.talk != nullptr;
                working_->setVisible(isBusy);
                showPages();
                ask_->setText(isBusy ? "Stop" : "Ask");
                where_->setEnabled(!hasBegun);
                again_->setEnabled(!isBusy && hasBegun);
                if (isBusy)
                    progress_->setText(state_.talk->steps().empty() ? "Claude is working…" : qs(state_.talk->steps().back() + "…"));
                state_.used = hasBegun ? state_.talk->usage().text() : std::string();
                cost_->setText(qs(state_.used));
            }

            /// A proposal with what can be done about it.
            QWidget* card(std::size_t index)
            {
                using State = ai::Proposal::State;
                const ai::Proposal& proposal = state_.talk->proposals()[index];
                auto* buttons = row(px(8), {});
                const auto can = [&](const std::string& text, void (TalkView::*action)(std::size_t)) {
                    buttons->layout()->addWidget(button(text, [this, index, action] { later(this, [this, index, action] { (this->*action)(index); }); }));
                };
                const auto is = [&](const std::string& text) { buttons->layout()->addWidget(styledLabel(text, "dim")); };
                switch (proposal.state)
                {
                case State::Open:
                    if (proposal.hasText())
                        can(proposal.kind == ai::Proposal::Kind::Trash ? "Show the note…" : "Show the change…", &TalkView::showChange);
                    can("Apply", &TalkView::apply);
                    can("Refuse", &TalkView::refuse);
                    break;
                case State::Applied:
                    is("Applied");
                    can("Take it back", &TalkView::takeBack);
                    break;
                case State::Refused:
                    is("Refused");
                    can("Consider it again", &TalkView::reopen);
                    break;
                case State::TakenBack:
                    is("Taken back");
                    can("Consider it again", &TalkView::reopen);
                    break;
                }
                buttons->layout()->addWidget(spring());
                const auto problem = problems_.find(index);
                auto* box = column(px(4), {wrappedLabel(proposal.summary(), "proposal-title"), wrappedLabel(proposal.reason + (proposal.remark.empty() ? "" : "\n" + proposal.remark), "dim"), buttons,
                                           problem != problems_.end() ? wrappedLabel(problem->second, "error-text") : nullptr});
                box->layout()->setContentsMargins(px(10), px(8), px(10), px(8));
                setClass(box, "proposal");
                return box;
            }

            std::size_t countOf(ai::Proposal::State state) const { return static_cast<std::size_t>(std::ranges::count(state_.talk->proposals(), state, &ai::Proposal::state)); }
            /// What can be done with all proposals at once, if there are several.
            QWidget* cardsBar()
            {
                using State = ai::Proposal::State;
                auto* bar = row(px(8), {});
                const std::size_t open = countOf(State::Open), applied = countOf(State::Applied);
                const auto can = [&](const std::string& text, State from, const std::function<void(std::size_t)>& action) {
                    bar->layout()->addWidget(button(text, [this, from, action] {
                        later(this, [this, from, action] {
                            // Those that build on an earlier one come after it, and go before it.
                            const std::size_t count = state_.talk->proposals().size();
                            for (std::size_t i = 0; i < count; ++i)
                                if (const std::size_t at = from == State::Applied ? count - 1 - i : i; state_.talk->proposals()[at].state == from)
                                    action(at);
                            showCards();
                        });
                    }));
                };
                if (open > 1)
                {
                    bar->layout()->addWidget(styledLabel(std::to_string(open) + " proposals wait for you", "dim"));
                    can("Apply all", State::Open, [this](std::size_t index) { problemOf(index, ai::apply(state_.talk->proposals()[index], write_)); });
                    can("Refuse all", State::Open, [this](std::size_t index) { state_.talk->proposals()[index].state = State::Refused; });
                }
                if (applied > 1)
                    can("Take all back", State::Applied, [this](std::size_t index) { problemOf(index, ai::takeBack(state_.talk->proposals()[index], write_)); });
                bar->setVisible(open > 1 || applied > 1);
                bar->layout()->addWidget(spring());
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
                const auto replace = [this](QWidget*& old, QWidget* fresh) {
                    delete entries_->replaceWidget(old, fresh);
                    old->hide();
                    old->deleteLater();
                    old = fresh;
                };
                replace(bar_, cardsBar());
                for (std::size_t i = 0; i < cards_.size(); ++i)
                    replace(cards_[i], card(i));
            }

            void showChange(std::size_t index)
            {
                const ai::Proposal& proposal = state_.talk->proposals()[index];
                std::string problem;
                const auto texts = ai::textsOf(proposal, read_, problem);
                if (!texts)
                {
                    showError(host_, "The change cannot be made any more.", problem);
                    return;
                }
                using Kind = ai::Proposal::Kind;
                dialogs::Box dialog(owner(host_), "Claude", proposal.summary());
                dialog.addClose();
                auto* agree = dialog.addButton("Apply", Box::Place::Accept);
                auto* pages = new Sized<TabWidget>(QSize(px(660), px(420)));
                pages->addTab(diffView(texts->first, texts->second), proposal.kind == Kind::NewNote ? "The new note" : proposal.kind == Kind::Merge ? "The merged note" : "The note");
                if (proposal.kind == Kind::Split)
                    for (const auto& part : proposal.passages)
                        pages->addTab(diffView({}, part.after), plain(part.title));
                dialog.setContent(pages);
                dialog.setFirst(pages->tabBar());
                if (dialog.wait() == agree)
                    apply(index);
            }

            Host& host_;
            TalkState& state_;
            std::string note_, tree_;
            ai::Ask read_, write_;
            std::function<void(const std::string&, bool)> follow_;
            QComboBox *where_, *model_, *effort_;
            QPushButton *again_, *ask_;
            QVBoxLayout* entries_; ///< with a stretch at the end
            ScrollColumn* scroll_;
            QWidget *working_, *attached_;
            QLabel *progress_, *cost_;
            TextArea* input_;
            QWidget* bar_ = nullptr; ///< above the proposals
            std::vector<QWidget*> cards_;
            MarkdownView* partlyView_ = nullptr; ///< the answer that is being written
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
        Box dialog(owner(host), "Claude", "Ask about your notes");
        auto* close = dialog.addClose();
        auto* view = new TalkView(host, state, info ? info->uuid : std::string(), shown ? shown->uuid : std::string(), shown ? shown->name : std::string(), read, write, [&](const std::string& target, bool newTab) {
            link = TalkLink{target, newTab};
            dialog.finish(close);
        });
        dialog.setContent(view);
        dialog.setFirst(view->input());
        view->focus();
        (void)dialog.wait();
        view->leave();
        if (!state.used.empty())
            host.showStatus("Claude: " + state.used);
        return link;
    }
}
