#include <algorithm>
#include <array>

#include <QCheckBox>
#include <QComboBox>
#include <QGridLayout>
#include <QLineEdit>
#include <QSpinBox>

#include "treemd/core/ai/AiAgent.hpp"
#include "treemd/core/Backup.hpp"
#include "treemd/core/CodeColors.hpp"
#include "treemd/core/Platform.hpp"
#include "treemd/ui/Dialogs.hpp"
#include "treemd/ui/Notify.hpp"
#include "treemd/ui/Pickers.hpp"
#include "treemd/ui/Widgets.hpp"

namespace treemd::ui::dialogs
{
    using namespace treemd::core::utils;
    namespace
    {
        /// A page with the names at the left and the fields beside them.
        struct Form
        {
            Form() : grid(new QGridLayout(page))
            {
                grid->setContentsMargins(px(14), px(14), px(14), px(14));
                grid->setHorizontalSpacing(12);
                grid->setVerticalSpacing(8);
            }
            void add(QWidget* widget, int column, int row, int columns = 1) const { grid->addWidget(widget, row, column, 1, columns, Qt::AlignLeft | Qt::AlignVCenter); }
            void add(const std::string& name, int column, int row) const { add(label(name), column, row); }
            /// What is left of the page stays empty. To be called at the end.
            [[nodiscard]] QWidget* done() const
            {
                grid->setRowStretch(grid->rowCount(), 1);
                grid->setColumnStretch(3, 1);
                return page;
            }
            QWidget* page = new QWidget;
            QGridLayout* grid;
        };

        /// A number with arrows. It can be typed, too, if @p isEditable.
        QSpinBox* number(int least, int most, int value, int width, bool isEditable, int step = 1)
        {
            auto* box = new QSpinBox;
            box->setRange(least, most);
            box->setSingleStep(step);
            box->setValue(value);
            box->setFixedWidth(width);
            box->findChild<QLineEdit*>()->setReadOnly(!isEditable);
            return box;
        }
        QSpinBox* letterBox(int value) { return number(8, 40, value, px(80), false); }

        QCheckBox* checkBox(const std::string& text, bool isChecked)
        {
            auto* box = new QCheckBox(plain(text));
            box->setChecked(isChecked);
            return box;
        }

        QLabel* explanation(const std::string& text, int width)
        {
            auto* made = wrappedLabel(text, "dim small");
            made->setFixedWidth(width);
            return made;
        }

        /// The page for the commands that run code. What is typed goes into @p runners at once.
        class RunnersPage : public QWidget
        {
        public:
            explicit RunnersPage(std::vector<code::Runner>& runners) : runners_(runners)
            {
                list_->setFixedSize(px(130), px(230));
                const Form form;
                form.grid->setColumnStretch(1, 1);
                for (int i = 0; i < static_cast<int>(parts_.size()); ++i)
                {
                    const auto& [name, part, field] = parts_[static_cast<std::size_t>(i)];
                    form.add(name, 0, i);
                    form.grid->addWidget(field, i, 1);
                    connect(field, &QLineEdit::textChanged, this, [this, part = part](const QString& text) {
                        if (auto* const runner = chosen())
                            runner->*part = str(text);
                    });
                }
                parts_[1].field->setPlaceholderText("empty for a language without a compiler");
                connect(list_, &QListWidget::itemSelectionChanged, this, [this] { showChosen(); });

                auto* name = new LineField;
                name->setPlaceholderText("another language");
                name->setFixedWidth(px(130));
                auto* add = button("Add", [this, name] {
                    const std::string language = code::languageOf(str(name->text()));
                    if (language.empty())
                        return;
                    auto found = std::ranges::find(runners_, language, &code::Runner::language);
                    if (found == runners_.end())
                        found = runners_.insert(found, code::Runner{language, "main.txt", "", ""});
                    name->clear();
                    fill(static_cast<int>(found - runners_.begin()));
                });
                auto* remove = button("Remove", [this] {
                    if (const auto* const runner = chosen())
                    {
                        const auto index = runner - runners_.data();
                        runners_.erase(runners_.begin() + index);
                        fill(static_cast<int>(index));
                    }
                });
                auto* usual = button("Default commands", [this] {
                    runners_ = code::defaultRunners();
                    fill(0);
                });
                auto* note = explanation("The button Run of a code block in the preview, or F5 in the source, runs the code with these commands. {source} is the file with the code, {program} what the compiler makes, "
                                         "{directory} the directory of both, which is deleted afterwards. A word with spaces stands in quotes.\n\n"
                                         "The code runs with all your rights: run only what you have read. The compilers and interpreters have to be installed.",
                                         px(385));

                auto* right = new QVBoxLayout;
                right->setSpacing(10);
                right->addWidget(form.page);
                right->addWidget(note);
                right->addStretch(1);
                auto* both = new QHBoxLayout;
                both->setSpacing(10);
                both->addWidget(list_, 0, Qt::AlignTop);
                both->addLayout(right, 1);
                auto* all = new QVBoxLayout(this);
                all->setContentsMargins(px(10), px(10), px(10), px(10));
                all->setSpacing(8);
                all->addLayout(both);
                all->addWidget(row(6, {name, add, remove, spring(), usual}));
                all->addStretch(1);
                const auto cpp = std::ranges::find(runners_, "cpp", &code::Runner::language);
                fill(cpp == runners_.end() ? 0 : static_cast<int>(cpp - runners_.begin()));
            }

        private:
            struct Part
            {
                const char* name;
                std::string code::Runner::* part;
                QLineEdit* field = new LineField;
            };

            code::Runner* chosen()
            {
                const int index = list_->selectedItems().isEmpty() ? -1 : list_->currentRow();
                return index >= 0 && index < static_cast<int>(runners_.size()) ? &runners_[static_cast<std::size_t>(index)] : nullptr;
            }
            void showChosen()
            {
                const auto* const runner = chosen();
                const code::Runner shown = runner != nullptr ? *runner : code::Runner{}; // a copy: the fields write into it
                for (const auto& [name, part, field] : parts_)
                {
                    field->setText(qs(shown.*part));
                    field->setCursorPosition(0);
                    field->setEnabled(runner != nullptr);
                }
            }
            void fill(int index)
            {
                list_->clear(); // nothing is chosen then: else the fields would be written into another language
                for (const auto& each : runners_)
                    list_->add({{{{each.language}}}});
                list_->setCurrentRow(std::min(index, list_->count() - 1));
                showChosen();
            }

            std::vector<code::Runner>& runners_;
            RowList* list_ = new RowList;
            std::array<Part, 3> parts_{{{"File", &code::Runner::file}, {"Compile", &code::Runner::compile}, {"Run", &code::Runner::run}}};
        };

        class SettingsBox : public Box
        {
        public:
            SettingsBox(Host& host, const std::string& page) : Box(owner(host), "Settings", "Settings of Tree MD, for all vaults"), host_(host), before_(host.settings()), runners_(before_.runners)
            {
                addCancel();
                accept_ = addButton("OK", Place::Accept);
                auto* pages = new TabWidget;
                pages->addTab(appearance(), "Appearance");
                pages->addTab(spelling(), "Spelling");
                pages->addTab(history(), "History");
                pages->addTab(backups(), "Backups");
                pages->addTab(encryption(), "Encryption");
                pages->addTab(new RunnersPage(runners_), "Code");
                pages->addTab(claude(), "Claude");
                if (page == "Claude")
                    pages->setCurrentIndex(pages->count() - 1);
                pages->setMinimumWidth(px(588)); // all tabs beside each other
                setContent(pages);
            }

            /// The settings that the user agrees to, if so.
            std::optional<Settings> ask()
            {
                if (wait() != accept_)
                    return std::nullopt;
                Settings after = before_;
                for (std::size_t i = 0; i < 6; ++i)
                {
                    after.headingColors[i] = str(lightColors_[i]->color().name());
                    after.darkHeadingColors[i] = str(darkColors_[i]->color().name());
                }
                after.dark = dark_->isChecked();
                after.scale = scale_->value();
                after.updatesChecked = host_.settings().updatesChecked; // it may have changed meanwhile
                after.sound = sound_->isChecked();
                after.updates = updates_->isChecked();
                after.webPictures = webPictures_->isChecked();
                after.notifications = notifications_->isChecked();
                after.editorFontSize = editorSize_->value();
                after.previewFontSize = previewSize_->value();
                after.historyMinutes = historyMinutes_->value();
                after.historyCount = historyCount_->value();
                after.lockMinutes = lockMinutes_->value();
                after.runners = runners_;
                after.spelling.clear();
                for (const auto& [language, box] : languages_)
                    if (box->isChecked())
                        after.spelling.push_back(language);
                after.backupDays = backupDays_->value();
                after.backupKeep = backupKeep_->value();
                after.backupFolder = trim(str(backupFolder_->text()));
                after.aiByProgram = aiBy_->currentIndex() == 1;
                after.aiProgram = trim(str(aiProgram_->text()));
                after.aiKey = trim(str(aiKey_->text()));
                if (const std::string chosen = trim(str(aiModel_->currentText())); !chosen.empty())
                    after.aiModel = chosen;
                after.aiEffort = str(aiEffort_->currentText());
                const std::string prompt = trim(textOf(*aiPrompt_));
                after.aiCorrectionPrompt = prompt == ai::CORRECTION_PROMPT ? std::string() : prompt;
                return after;
            }

        private:
            /// How the preview, the editor and the window look, and how the user is told of something.
            QWidget* appearance()
            {
                const Form form;
                form.add(dark_ = checkBox("Dark look (F8)", before_.dark), 0, 0);
                form.add(styledLabel("light", "dim"), 1, 0);
                form.add(styledLabel("dark", "dim"), 2, 0);
                for (std::size_t i = 0; i < 6; ++i)
                {
                    const int row = static_cast<int>(i) + 1;
                    form.add("Colour of heading " + std::to_string(i + 1), 0, row);
                    form.add(lightColors_[i] = new ColorButton(QColor(qs(before_.headingColors[i]))), 1, row);
                    form.add(darkColors_[i] = new ColorButton(QColor(qs(before_.darkHeadingColors[i]))), 2, row);
                }
                form.add(button("Default colours", [this] {
                             for (std::size_t i = 0; i < 6; ++i)
                             {
                                 lightColors_[i]->setColor(QColor(Settings::DEFAULT_HEADING_COLORS[i]));
                                 darkColors_[i]->setColor(QColor(Settings::DEFAULT_DARK_HEADING_COLORS[i]));
                             }
                         }),
                         1, 7);
                form.add("Size of the interface (%)", 0, 10);
                form.add(scale_ = number(70, 300, before_.scale, px(80), false, 5), 1, 10);
                scale_->setObjectName("scale");
                form.add(sound_ = checkBox("A sound when a task is overdue or a reminder comes" + (canPlayChime() ? std::string() : std::string("; it needs ") + CHIME_PLAYERS + ", and none is installed"), before_.sound), 0, 11, 4);
                form.add(notifications_ = checkBox("Also a message of the system while the window is not in front", before_.notifications), 0, 12, 4);
                form.add(updates_ = checkBox("Look for a new version on GitHub once a day", before_.updates), 0, 13, 4);
                form.add(webPictures_ = checkBox("Load pictures from the web in the preview; their servers see your address then", before_.webPictures), 0, 14, 4); // these reach over the empty rest, too: else the columns would become wider
                form.add("Size of letters in the source", 0, 8);
                form.add(editorSize_ = letterBox(before_.editorFontSize), 1, 8);
                form.add("Size of letters in the preview", 0, 9);
                form.add(previewSize_ = letterBox(before_.previewFontSize), 1, 9);
                return form.done();
            }

            QWidget* spelling()
            {
                auto* page = new QWidget;
                auto* all = new QVBoxLayout(page);
                all->setContentsMargins(px(14), px(14), px(14), px(14));
                all->setSpacing(6);
                all->addWidget(styledLabel("A word is right if it is in one of these languages:", "dim"));
                auto* boxes = new QWidget;
                boxes->setMaximumWidth(px(520));
                auto* flow = new FlowLayout(boxes, 16, 6);
                for (const auto& language : host_.spelling().languages())
                {
                    auto* box = checkBox(language, std::ranges::find(before_.spelling, language) != before_.spelling.end());
                    languages_.emplace_back(language, box);
                    flow->addWidget(box);
                }
                all->addWidget(boxes);
                all->addWidget(explanation("Wrong words are underlined in the source; the right mouse button or Shift+F7 shows what could be meant. All happens on this computer. Without a language nothing is checked.\n\n"
                                           "Dictionaries of Hunspell for more languages (two files, .aff and .dic, in UTF-8) can be put into\n" + (platform::configDirectory() / "dictionaries").string(), px(520)));
                all->addStretch(1);
                return page;
            }

            /// The earlier states of notes.
            QWidget* history()
            {
                const Form form;
                form.add("Keep an earlier state at most every … minutes", 0, 0);
                form.add(historyMinutes_ = number(0, 24 * 60, before_.historyMinutes, px(90), true), 1, 0);
                form.add("Earlier states of a note that are kept", 0, 1);
                form.add(historyCount_ = number(0, 1000, before_.historyCount, px(90), true), 1, 1);
                return form.done();
            }

            /// The copies of the database.
            QWidget* backups()
            {
                const Form form;
                backupFolder_ = new LineField(qs(before_.backupFolder));
                backupFolder_->setPlaceholderText(qs((host_.vault().directory() / "backups").string()));
                auto* choose = button("Choose…", [this] {
                    if (const auto folder = chooseFolder(host_, "Where should the copies go?", str(backupFolder_->text())))
                        backupFolder_->setText(qs(folder->string()));
                });
                form.add("Copy the database after … days (0: never)", 0, 0);
                form.add(backupDays_ = number(0, 365, before_.backupDays, px(90), true), 1, 0);
                form.add("Copies that are kept", 0, 1);
                form.add(backupKeep_ = number(1, 1000, before_.backupKeep, px(90), true), 1, 1);
                form.add("Folder", 0, 2);
                form.grid->addWidget(backupFolder_, 3, 0);
                form.grid->setColumnMinimumWidth(0, px(330));
                form.add(choose, 1, 3);
                const auto copies = automaticBackups(host_.vault(), {before_.backupDays, before_.backupKeep, before_.backupFolder});
                form.add(explanation((copies.empty() ? std::string("There is no copy yet.") : "The last copy: " + copies.front().filename().string()) +
                                         "\n\nThe files of attachments are not copied. A folder on another disk also helps when this one fails.\n\n"
                                         "To use a vault on several computers, choose File, GitHub, Connection.", px(520)), 0, 4, 3);
                return form.done();
            }

            QWidget* encryption()
            {
                const Form form;
                form.add("Lock after so many idle minutes (0: never)", 0, 0);
                form.add(lockMinutes_ = number(0, 1440, before_.lockMinutes, px(90), true), 1, 0);
                form.add(explanation("Note, Encrypted (Ctrl+Shift+X) encrypts the text of a note and its earlier states with the password of the vault. The title, tags, properties, tasks and attached files stay readable. "
                                     "The password is stored nowhere, so nobody can help who has forgotten it.", px(520)), 0, 1, 3);
                return form.done();
            }

            QWidget* claude()
            {
                const Form form;
                form.grid->setColumnStretch(1, 1);
                aiBy_ = new QComboBox;
                aiBy_->addItems({"The Claude API, with a key", "Claude Code on this computer, with your Claude plan"});
                aiBy_->setCurrentIndex(before_.aiByProgram ? 1 : 0);
                aiProgram_ = new LineField(qs(before_.aiProgram));
                const std::string found = ai::findAgent({});
                aiProgram_->setPlaceholderText(found.empty() ? "It was not found. Where is the program 'claude'?" : qs(found));
                aiKey_ = new LineField(qs(before_.aiKey));
                aiKey_->setEchoMode(QLineEdit::Password);
                aiKey_->setPlaceholderText(before_.aiKey.empty() && !before_.effectiveAiKey().empty() ? "Taken from ANTHROPIC_API_KEY" : "sk-ant-…");
                aiModel_ = aiModelBox(before_.aiModel);
                aiEffort_ = aiEffortBox(before_.aiEffort);
                aiPrompt_ = new TextArea;
                setText(*aiPrompt_, before_.aiCorrectionPrompt.empty() ? std::string(ai::CORRECTION_PROMPT) : before_.aiCorrectionPrompt);
                aiPrompt_->setMinimumSize(px(360), px(170));
                auto* note = explanation("", px(520));
                note->setMinimumHeight(px(64)); // of the longer one
                note->setAlignment(Qt::AlignLeft | Qt::AlignTop);
                const auto choose = [this, note] {
                    const bool byProgram = aiBy_->currentIndex() == 1;
                    aiKey_->setDisabled(byProgram);
                    aiProgram_->setDisabled(!byProgram);
                    note->setText(qs(byProgram ? "Tree MD starts Claude Code for each request. Install it from claude.com/claude-code, start 'claude' in a terminal once and sign in there: Tree MD does not see the sign-in. "
                                                 "What Claude does counts towards the limits of your plan, which you share with all else that you do with it. What you ask about is sent to Anthropic, as with a key."
                                               : "The text that you select is sent to Anthropic when you use this. The key is kept in " + AppConfig::defaultFile().string() + ", which only you can read. "
                                                 "Its use is billed by Anthropic; models and effort differ in price."));
                };
                connect(aiBy_, &QComboBox::currentIndexChanged, this, choose);
                choose();
                form.add("Claude is asked by", 0, 0);
                form.add(aiBy_, 1, 0);
                form.add("API key", 0, 1);
                form.grid->addWidget(aiKey_, 1, 1);
                form.add("Claude Code", 0, 2);
                form.grid->addWidget(aiProgram_, 2, 1);
                form.add("Model", 0, 3);
                form.add(aiModel_, 1, 3);
                form.add("Effort", 0, 4);
                form.add(aiEffort_, 1, 4);
                form.add("Instructions\nfor corrections", 0, 5);
                form.grid->addWidget(aiPrompt_, 5, 1);
                form.add(button("Default instructions", [this] { setText(*aiPrompt_, ai::CORRECTION_PROMPT); }), 1, 6);
                form.add(note, 0, 7, 2);
                form.grid->setRowStretch(8, 1);
                return form.page;
            }

            Host& host_;
            const Settings before_;
            std::vector<code::Runner> runners_;
            QPushButton* accept_;
            std::array<ColorButton*, 6> lightColors_{}, darkColors_{};
            QCheckBox *dark_, *sound_, *notifications_, *updates_, *webPictures_;
            QSpinBox *scale_, *editorSize_, *previewSize_, *historyMinutes_, *historyCount_, *lockMinutes_, *backupDays_, *backupKeep_;
            std::vector<std::pair<std::string, QCheckBox*>> languages_;
            QLineEdit *backupFolder_, *aiProgram_, *aiKey_;
            QComboBox *aiBy_, *aiModel_, *aiEffort_;
            TextArea* aiPrompt_;
        };
    }

    void showSettings(Host& host, const std::string& page)
    {
        std::optional<Settings> after;
        {
            SettingsBox dialog(host, page);
            after = dialog.ask();
        }
        if (after) // the dialog is gone: with another size or look all that is shown is made anew
            host.setSettings(*after);
    }
}
