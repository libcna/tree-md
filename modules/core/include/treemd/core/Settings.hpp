#pragma once

#include <array>
#include <string>
#include <vector>

#include "treemd/core/CodeRun.hpp"

namespace treemd::core
{
    class AppConfig;
    namespace ai
    {
        struct Request;
    }

    /// What the user can set. It holds for all vaults and is kept in the file of AppConfig.
    struct Settings
    {
        /// Colours of the headings of level 1 to 6 in the preview, as "#rrggbb".
        static constexpr std::array<const char*, 6> DEFAULT_HEADING_COLORS{"#1f2328", "#1c5fb0", "#2e7d32", "#c26a00", "#7b3fa0", "#00838f"};
        std::array<std::string, 6> headingColors{DEFAULT_HEADING_COLORS[0], DEFAULT_HEADING_COLORS[1], DEFAULT_HEADING_COLORS[2],
                                                 DEFAULT_HEADING_COLORS[3], DEFAULT_HEADING_COLORS[4], DEFAULT_HEADING_COLORS[5]};
        /// The same for the dark look, where other colours can be read.
        static constexpr std::array<const char*, 6> DEFAULT_DARK_HEADING_COLORS{"#e6e9ee", "#79b0f2", "#7fce8a", "#f0a85a", "#c79be8", "#5fd0d6"};
        std::array<std::string, 6> darkHeadingColors{DEFAULT_DARK_HEADING_COLORS[0], DEFAULT_DARK_HEADING_COLORS[1], DEFAULT_DARK_HEADING_COLORS[2],
                                                     DEFAULT_DARK_HEADING_COLORS[3], DEFAULT_DARK_HEADING_COLORS[4], DEFAULT_DARK_HEADING_COLORS[5]};
        bool dark = false;
        bool sound = true; ///< when a task is overdue or a reminder comes
        bool notifications = true; ///< the same told by the system, while the window is not in front
        int scale = 100; ///< per cent: how large the whole user interface is
        int editorFontSize = 13, previewFontSize = 14;
        /// See Store::setHistoryRules().
        int historyMinutes = 10, historyCount = 100;
        /// See BackupRules; an empty folder is "backups" in the vault.
        int backupDays = 1, backupKeep = 10;
        std::string backupFolder;

        bool webPictures = true; ///< show pictures that are on the web; their servers learn that from the request

        bool updates = false;   ///< look for a new version once a day
        int updatesChecked = 0; ///< the day when that was done last, counted from 1970

        bool graphParents = false; ///< the graph shows parents and children, too
        int graphScope = 0;        ///< what the graph shows: 0 the tree, 1 all trees, 2 what is around the note
        int graphDepth = 2;        ///< how far that goes; see GraphWish::depth

        int lockMinutes = 10; ///< encrypted notes are locked when nothing was typed or clicked for so long; 0: never

        std::vector<code::Runner> runners = code::defaultRunners(); ///< how blocks of code are run

        /// Languages whose words are right, such as "cs_CZ"; without one nothing is underlined. See Spelling.
        std::vector<std::string> spelling{"cs_CZ", "en_US"};

        /// @name Claude; see ai::Request
        /// @{
        bool aiByProgram = false; ///< Claude Code works on the requests, with the plan of the user, and not the API with the key
        std::string aiProgram;    ///< where that is; empty: ai::findAgent() looks for it
        std::string aiKey; ///< without one, that of the environment variable ANTHROPIC_API_KEY is used, if it is set
        std::string aiModel = "claude-opus-5-6", aiEffort = "medium";
        std::string aiCorrectionPrompt; ///< empty: ai::CORRECTION_PROMPT
        std::vector<std::string> aiInstructions; ///< that the user has given, the last one first
        std::vector<std::string> aiNewTexts;     ///< the same for new texts
        bool aiReadsNote = false;                ///< for a new text, the note is sent too
        /// @}
        [[nodiscard]] std::string effectiveAiKey() const;
        /// Whether Claude can be asked at all: there is a key, or the program.
        [[nodiscard]] bool hasClaude() const;
        /// Fills in who works on a request.
        void address(ai::Request& request) const;
        /// Puts an instruction at the front of a list, which keeps the last ten.
        void rememberInstruction(const std::string& instruction) { remember(aiInstructions, instruction); }
        void rememberNewText(const std::string& instruction) { remember(aiNewTexts, instruction); }

        /// Values that are missing or make no sense in the file are those above.
        [[nodiscard]] static Settings read(const AppConfig& config);
        void write(AppConfig& config) const;
        /// Takes out what is left of version 0.5.0, which had a server for other programs: whether it is on, and its tokens.
        static void forgetServer(AppConfig& config);
        friend bool operator==(const Settings&, const Settings&) = default;

    private:
        static void remember(std::vector<std::string>& list, const std::string& instruction);
    };
}
