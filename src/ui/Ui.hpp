// What every part of the user interface of tree-md uses: the headers of CNAUI, short names for its
// namespaces, and a few helpers that build small nodes.
#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <CNAUI/animation/PauseTransition.hpp>
#include <CNAUI/application/Application.hpp>
#include <CNAUI/application/Platform.hpp>
#include <CNAUI/beans/binding/Bindings.hpp>
#include <CNAUI/geometry/Insets.hpp>
#include <CNAUI/geometry/Pos.hpp>
#include <CNAUI/scene/Cursor.hpp>
#include <CNAUI/scene/Scene.hpp>
#include <CNAUI/scene/control/Alert.hpp>
#include <CNAUI/scene/control/Button.hpp>
#include <CNAUI/scene/control/ButtonType.hpp>
#include <CNAUI/scene/control/CheckBox.hpp>
#include <CNAUI/scene/control/ContextMenu.hpp>
#include <CNAUI/scene/control/Dialog.hpp>
#include <CNAUI/scene/control/Label.hpp>
#include <CNAUI/scene/control/ListCell.hpp>
#include <CNAUI/scene/control/ListView.hpp>
#include <CNAUI/scene/control/MenuBar.hpp>
#include <CNAUI/scene/control/MenuButton.hpp>
#include <CNAUI/scene/control/ScrollPane.hpp>
#include <CNAUI/scene/control/Separator.hpp>
#include <CNAUI/scene/control/SplitPane.hpp>
#include <CNAUI/scene/control/TabPane.hpp>
#include <CNAUI/scene/control/TextArea.hpp>
#include <CNAUI/scene/control/TextField.hpp>
#include <CNAUI/scene/control/TextInputDialog.hpp>
#include <CNAUI/scene/control/TitledPane.hpp>
#include <CNAUI/scene/control/ToggleButton.hpp>
#include <CNAUI/scene/control/ToggleGroup.hpp>
#include <CNAUI/scene/control/ToolBar.hpp>
#include <CNAUI/scene/control/Tooltip.hpp>
#include <CNAUI/scene/control/TreeCell.hpp>
#include <CNAUI/scene/control/TreeItem.hpp>
#include <CNAUI/scene/control/TreeView.hpp>
#include <CNAUI/scene/input/Clipboard.hpp>
#include <CNAUI/scene/input/DragEvent.hpp>
#include <CNAUI/scene/input/KeyCode.hpp>
#include <CNAUI/scene/input/KeyCombination.hpp>
#include <CNAUI/scene/input/KeyEvent.hpp>
#include <CNAUI/scene/input/MouseEvent.hpp>
#include <CNAUI/scene/layout/BorderPane.hpp>
#include <CNAUI/scene/layout/FlowPane.hpp>
#include <CNAUI/scene/layout/GridPane.hpp>
#include <CNAUI/scene/layout/HBox.hpp>
#include <CNAUI/scene/layout/Priority.hpp>
#include <CNAUI/scene/layout/Region.hpp>
#include <CNAUI/scene/layout/StackPane.hpp>
#include <CNAUI/scene/layout/VBox.hpp>
#include <CNAUI/scene/paint/Color.hpp>
#include <CNAUI/scene/text/Font.hpp>
#include <CNAUI/scene/text/Text.hpp>
#include <CNAUI/scene/text/TextFlow.hpp>
#include <CNAUI/stage/Stage.hpp>
#include <CNAUI/util/Duration.hpp>

#include "core/Ai.hpp"
#include "core/Settings.hpp"
#include "core/Spelling.hpp"
#include "core/Util.hpp"
#include "core/Vault.hpp"

namespace cnaui::scene::image
{
    class Image;
}

namespace treemd::ui
{
    using namespace cnaui;
    using namespace cnaui::scene::control;
    using namespace cnaui::scene::layout;
    using cnaui::geometry::Insets;
    using cnaui::geometry::Pos;
    using cnaui::scene::Node;
    using cnaui::scene::NodePtr;
    using cnaui::scene::input::KeyCode;
    using cnaui::scene::input::KeyCombination;
    using cnaui::scene::input::KeyEvent;
    using cnaui::scene::input::MouseButton;
    using cnaui::scene::input::MouseEvent;
    using cnaui::scene::paint::Color;
    using cnaui::scene::text::Font;
    using cnaui::scene::text::FontPosture;
    using cnaui::scene::text::FontWeight;
    using cnaui::scene::text::Text;
    using cnaui::scene::text::TextFlow;

    /// The style sheet of the application, as an address that a scene takes.
    [[nodiscard]] std::string stylesheet(const Settings& settings);
    inline constexpr const char* STYLESHEET_PREFIX = "data:text/css";
    /// A length in the size that the user has chosen for the interface. Set by applyScale(); 1 at first.
    [[nodiscard]] double px(double length);
    /// Controls of CNAUI measure themselves by their letters, so everything grows with the letters of all windows, which
    /// are set here. The style sheets of the scenes have to be set again after it.
    void applyScale(const Settings& settings);

    /// The family of the font with letters of one width.
    [[nodiscard]] const std::string& monospaceFamily();

    /// A flat button of a tool bar with a tooltip.
    [[nodiscard]] std::shared_ptr<Button> toolButton(const std::string& text, const std::string& tooltip, std::function<void()> action);
    /// A region that takes the room that is left in an HBox or a tool bar.
    [[nodiscard]] std::shared_ptr<Region> spring();
    /// A label with a style class.
    [[nodiscard]] std::shared_ptr<Label> styledLabel(const std::string& text, const std::string& styleClass);

    /// The name of the application as the user sees it.
    inline constexpr const char* APP_NAME = "Tree MD";

    /// Runs actions in the next frame, but only as long as the object that asked for them is there. For handlers that
    /// make the part of the window anew that they belong to.
    class Deferred
    {
    public:
        void later(std::function<void()> action);
        /// For listeners that may be called after the object is gone: expired then.
        [[nodiscard]] std::weak_ptr<int> lifetime() const { return lifetime_; }

    protected:
        ~Deferred() = default;
        /// What was asked for is forgotten, although the object still exists: it is on its way out.
        void retire() { lifetime_.reset(); }

    private:
        std::shared_ptr<int> lifetime_ = std::make_shared<int>();
    };

    class WebPicture;

    /// What the parts of the window ask of the window: going to notes and telling that something has changed.
    class Host : public Deferred
    {
    public:
        virtual ~Host() = default;
        [[nodiscard]] virtual Vault& vault() = 0;
        [[nodiscard]] virtual stage::Stage& stage() = 0;
        [[nodiscard]] virtual const Settings& settings() const = 0;
        /// Takes over other settings: they are stored, and everything is shown by them.
        virtual void setSettings(const Settings& settings) = 0;
        [[nodiscard]] virtual Spelling& spelling() = 0;
        /// Shows a note: in the tab that is open, or in a tab of its own.
        virtual void openNote(Id noteId, bool newTab) = 0;
        /// Follows a link in double brackets that stands in the note @p from.
        virtual void followLink(Id from, const std::string& target, bool newTab) = 0;
        /// Opens an address or a file with the program of the system.
        virtual void openExternally(const std::string& address) = 0;
        /// The title, the place, the tags or the star of notes changed: every view of them is brought up to date.
        virtual void notesChanged() = 0;
        /// Tasks or reminders changed.
        virtual void tasksChanged() = 0;
        /// A text was saved; what depends on texts (backlinks, the search) may have changed.
        virtual void contentSaved(Id noteId) = 0;
        virtual void showStatus(const std::string& text) = 0;
        /// Looks for notes with a tag in the search panel.
        virtual void searchFor(const std::string& query) = 0;
        /// Lets the user choose a note by its title; nothing if the dialog was closed.
        [[nodiscard]] virtual std::optional<Id> chooseNote(const std::string& prompt) = 0;
        /// Gives a note another title; links to it in other notes follow.
        virtual void renameNote(Id noteId, const std::string& title) = 0;
        /// Makes a link of the first place where the text of @p source mentions the note @p target.
        virtual void linkMention(Id source, Id target) = 0;
        /// A note was made with this title, or has got it or an alias: asks whether a wanted note of this name goes off the list.
        virtual void nameGiven(Id noteId, const std::string& name) = 0;
        /// The text of the page that is shown was edited or saved: the status line tells it.
        virtual void pageChanged() = 0;

        /// What the clipboard has besides text.
        struct Pasted
        {
            std::string pictureExtension, picture;    ///< ".png" and the contents of such a file; empty without a picture
            std::vector<std::filesystem::path> files; ///< files that were copied in a file manager
            std::string html;                         ///< what a browser or a text processor gives beside the plain text
        };
        [[nodiscard]] virtual Pasted clipboard() = 0;
        /// A picture on the web; nullptr if the user does not want such ones to be loaded.
        [[nodiscard]] virtual std::shared_ptr<WebPicture> webPicture(const std::string& address) = 0;
        /// Shows a picture over the whole window until the user clicks. @p width is how wide it is by itself.
        virtual void showPicture(const std::shared_ptr<scene::image::Image>& image, double width) = 0;
        /// The model and the effort for Claude: those that the user has chosen since the start of the application, else those of
        /// the settings.
        [[nodiscard]] virtual ai::Choice aiChoice() const = 0;
        virtual void setAiChoice(const ai::Choice& choice) = 0;
        /// Has Claude work on a request; see ai::start().
        [[nodiscard]] virtual std::unique_ptr<ai::Job> startAi(const ai::Request& request, std::function<void(const std::string&)> progress, std::function<void(const ai::Result&)> done) = 0;

        /// What can be done with a note or a tree from several places of the window.
        enum class Command
        {
            OpenInNewTab,
            OpenBeside,   ///< at the other side of the window, beside the note that is shown
            Appearance,   ///< asks for the icon and the colour of the note in the tree
            FromTemplate, ///< a note made of a template that the user chooses
            DailyNote,    ///< the note of today, which is made if it is not there
            NewSibling, ///< a note behind this one
            NewChild,   ///< a note below this one
            Duplicate,  ///< a note with the text of this one behind it, under a name that the user gives
            Rename,
            Trash,
            MoveUp,
            MoveDown,
            Indent,  ///< below the sibling before it
            Outdent, ///< behind its parent
            MoveTo,  ///< to a parent or a tree that the user chooses
            ToggleFavorite,
            CopyLink,
            ExportMarkdown,  ///< writes the note and all below it as markdown files
            ExportWeb,       ///< writes the note and all below it as web pages
            History,         ///< shows the earlier states of a note
            Sources, ///< shows all sources, with the one of this number selected, if it is not 0
            ToggleProtected, ///< asks whether the notes below are meant too, if there are any
            ToggleEncrypted, ///< the same for the encryption of the text
            Unlock,          ///< asks for the password and shows the encrypted notes that are open
            Lock,            ///< hides them again
            NewTask,     ///< for a note, or for the tree that is shown with 0
            NewNoteTask, ///< for the note that is shown
            EditTask,    ///< @p id is a task here and in the next one
            DeleteTask,
            NewReminder, ///< of a note
            CreateWanted, ///< @p id is a wanted note here and in the next two
            CreateWantedBelow, ///< below the note that is shown
            RemoveWanted,
            ShowWantedLinks, ///< the notes that have a link to it
            Sheets, ///< of a tree, in a tab
            NewTree,
            RenameTree,
            MoveTreeUp, ///< in the list of trees
            MoveTreeDown,
            DeleteTree
        };
        /// @p id is a note, or a tree for the commands on trees; 0 means the note or the tree that is shown.
        virtual void command(Command command, Id id = 0) = 0;
    };

    /// The picture of a lock, for what is protected.
    [[nodiscard]] std::shared_ptr<Region> lockIcon();
}
