// What Claude does with one text: asking for it, and looking at the result.
#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>

#include "ui/Dialogs.hpp"
#include "ui/Widgets.hpp"

namespace treemd::ui::dialogs
{
    QComboBox* aiModelBox(const std::string& model)
    {
        auto* box = new QComboBox;
        for (const auto& each : ai::MODELS)
            box->addItem(each.id);
        box->setEditable(true); // for models that are newer than this program
        box->setInsertPolicy(QComboBox::NoInsert);
        box->setCompleter(nullptr);
        box->setCurrentText(qs(model));
        return box;
    }

    QComboBox* aiEffortBox(const std::string& effort)
    {
        auto* box = new QComboBox;
        for (const char* each : ai::EFFORTS)
            box->addItem(each);
        box->setCurrentText(qs(effort));
        return box;
    }

    namespace
    {
        /// A field for an instruction with the earlier ones below it, @p more, and the model and the effort, which hold for
        /// what comes later too.
        std::optional<std::string> askFor(Host& host, const std::string& header, const std::string& examples, const std::vector<std::string>& known, std::initializer_list<QWidget*> more)
        {
            Box dialog(owner(host), "Claude", header);
            dialog.addCancel();
            auto* run = dialog.addButton("Run", Box::Place::Accept);

            auto* instruction = new Sized<TextArea>(QSize(px(520), px(90)), examples);
            auto* content = column(8, {instruction});
            if (!known.empty())
            {
                auto* earlier = new Sized<RowList>(QSize(px(520), px(110)));
                for (const auto& each : known)
                    earlier->add(Row{{{{each}}}});
                QObject::connect(earlier, &QListWidget::itemSelectionChanged, instruction, [earlier, instruction, known] {
                    if (const auto chosen = earlier->selectedItems(); !chosen.isEmpty())
                        instruction->setPlainText(qs(known[static_cast<std::size_t>(earlier->row(chosen.front()))]));
                });
                content->layout()->addWidget(styledLabel("Earlier instructions", "dim small"));
                content->layout()->addWidget(earlier);
            }
            for (QWidget* each : more)
                content->layout()->addWidget(each);
            const ai::Choice before = host.aiChoice();
            auto *model = aiModelBox(before.model), *effort = aiEffortBox(before.effort);
            content->layout()->addWidget(row(8, {label("Model"), model, label("Effort"), effort, spring()}));
            content->layout()->addWidget(styledLabel("Another model or effort holds until Tree MD ends; then those of the settings are used again.", "dim small"));
            dialog.setContent(content);
            dialog.setFirst(instruction);

            const auto wanted = [instruction] { return trim(str(instruction->toPlainText())); };
            // Ctrl+Enter runs it, as Enter is a new line here.
            filterKeys(instruction, [&](QKeyEvent& event) {
                if ((event.key() != Qt::Key_Return && event.key() != Qt::Key_Enter) || !(event.modifiers() & Qt::ControlModifier))
                    return false;
                if (!wanted().empty())
                    dialog.finish(run);
                return true;
            });
            if (dialog.wait() != run || wanted().empty())
                return std::nullopt;
            const std::string chosen = trim(str(model->currentText()));
            if (const ai::Choice after{chosen.empty() ? before.model : chosen, str(effort->currentText())}; after != before)
                host.setAiChoice(after);
            return wanted();
        }
    }

    std::optional<std::string> askInstruction(Host& host, const std::string& text)
    {
        auto* shown = new Sized<TextArea>(QSize(px(520), px(110)));
        shown->setPlainText(qs(text));
        shown->setReadOnly(true);
        return askFor(host, "What should Claude do with the selected text?", "For example: Translate to English. Make it shorter. Turn it into a list.", host.settings().aiInstructions,
                      {styledLabel("The selected text", "dim small"), shown});
    }

    std::optional<std::string> askNewText(Host& host, bool canRead, bool& readsNote)
    {
        auto* reads = new QCheckBox("Let Claude read this note, so that the text fits in");
        reads->setChecked(canRead && readsNote);
        reads->setEnabled(canRead);
        QObject::connect(reads, &QCheckBox::toggled, reads, [&readsNote](bool isOn) { readsNote = isOn; });
        return askFor(host, "What should Claude write where the caret is?", "For example: Explain copy on write in one paragraph. A table of the planets. A list of what to pack for a week in the mountains.",
                      host.settings().aiNewTexts, {reads, styledLabel("Without it, only the instruction is sent, and the language of the code if the caret is in a block of code.", "dim small")});
    }

    std::optional<std::string> runAi(Host& host, const std::string& header, const ai::Request& request, const std::string& text, const std::function<std::string(const std::string&)>& fit)
    {
        Box dialog(owner(host), "Claude", header);
        dialog.addCancel();
        auto* apply = dialog.addButton("Apply", Box::Place::Accept);
        apply->setEnabled(false);

        auto* busy = new Spinner(px(22));
        auto* state = wrappedLabel("Claude is working…"); // an error may have several lines
        auto* line = row(8, {busy, state});
        static_cast<QHBoxLayout*>(line->layout())->setStretchFactor(state, 1);
        // The answer can still be edited before it is used.
        auto* answer = new TextArea;
        answer->setReadOnly(true);
        auto* pages = new Sized<TabWidget>(QSize(px(640), px(360)));
        pages->addTab(answer, "Result");
        if (!text.empty())
        {
            auto* before = new TextArea;
            before->setPlainText(qs(text));
            before->setReadOnly(true);
            pages->addTab(before, "Text before");
        }
        auto* cost = styledLabel("", "dim small");
        dialog.setContent(column(8, {line, pages, cost}));
        dialog.setFirst(pages->tabBar());

        std::string used;
        // The job goes with this function; its calls stop then.
        const auto job = host.startAi(
            request, [answer](const std::string& partly) { answer->setPlainText(qs(partly)); },
            [&](const ai::Result& result) {
                used = result.usage.text();
                cost->setText(qs(used));
                busy->hide();
                if (!result.ok())
                {
                    state->setText(qs(result.error));
                    setClass(state, "error-text");
                    return;
                }
                const std::string fitting = fit(result.text);
                answer->setPlainText(qs(fitting));
                answer->setReadOnly(false);
                state->setText(fitting == text ? "Claude has found nothing to change." : "Check the result. Nothing is changed until you apply it.");
                apply->setEnabled(true);
            });
        const bool isWanted = dialog.wait() == apply;
        if (!used.empty())
            host.showStatus("Claude: " + used); // also when the answer was not used: it was paid for
        return isWanted ? std::optional(str(answer->toPlainText())) : std::nullopt;
    }
}
