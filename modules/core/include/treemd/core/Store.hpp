#pragma once

#include <filesystem>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "treemd/core/Database.hpp"
#include "treemd/core/Query.hpp"
#include "treemd/core/Secrets.hpp"
#include "treemd/core/WikiLink.hpp"

namespace treemd::core
{
    /// A named tree of notes. The trees of a vault are a flat list.
    struct Tree
    {
        Id id = 0;
        std::string uuid;
        std::string name;
        int position = 0;
    };

    /// A note without its text.
    struct NoteInfo
    {
        Id id = 0;
        std::string uuid;
        Id treeId = 0;
        std::optional<Id> parentId; ///< none: a root note of its tree
        int position = 0;           ///< among its siblings
        std::string title;
        bool expanded = false; ///< whether its children are shown in the tree
        bool favorite = false;
        bool deleted = false; ///< in the trash
        /// Nothing of the note can be changed: title, text, tags, properties, attachments. It cannot be put into the
        /// trash either, and no note can be added directly below it. It can still be moved, and the notes below it can be
        /// ordered, as this does not change the note itself.
        bool isProtected = false;
        /// The text is stored encrypted; see Store::unlock(). The title, tags and properties are not.
        bool isEncrypted = false;
        /// Encrypted with a password that was forgotten; see Store::replacePassword(). The present one does not open it.
        bool isLeftBehind = false;
        int childCount = 0;
        std::string icon, color; ///< how the tree shows it, from the properties of these names; filled by treeNotes() only
        std::string alias;       ///< the other name by which quickFind() or notesNamed() has found the note; empty if its title fits
        std::int64_t createdAt = 0, updatedAt = 0, deletedAt = 0;
    };

    struct Note : NoteInfo
    {
        std::string content;   ///< markdown
        bool isLocked = false; ///< the text is encrypted and its key is not there; content is empty then
    };

    /// Stands in exports for the text of an encrypted note, also while it could be read.
    inline constexpr const char* NOT_EXPORTED = "*This note is encrypted. Its text was not exported.*\n";

    /// An earlier state of a note.
    struct Property
    {
        std::string key, value;
        friend bool operator==(const Property&, const Property&) = default;
    };

    struct Version
    {
        Id id = 0;
        Id noteId = 0;
        std::string title, content;
        std::int64_t writtenAt = 0; ///< when the note was changed to this state
        bool hasDetails = false;    ///< whether its tags and properties are known: up to version 0.7.3 they were not kept
        std::vector<std::string> tags{};
        std::vector<Property> properties{};
    };

    /// A file that belongs to a note. The file itself is kept by the Vault.
    struct Attachment
    {
        Id id = 0;
        std::string uuid;
        Id noteId = 0;
        std::string fileName;
        std::int64_t size = 0;
        std::int64_t createdAt = 0;
    };

    struct TagCount
    {
        std::string name;
        int notes = 0;
    };

    /// The name of a note that is still to be made. It belongs to one tree.
    struct WantedNote
    {
        Id id = 0; ///< see Store::freshNumber()
        Id treeId = 0;
        std::string title;
        bool byLink = false; ///< it is there because of a link in a text, and goes with the last such link
        std::int64_t createdAt = 0;
        int links = 0;       ///< notes of the tree that have a link to this name
        bool exists = false; ///< a note of the tree is called so, by its title or an alias; see Store::notesNamed()
    };

    /// A search that the user has given a name.
    struct SavedSearch
    {
        Id id = 0; ///< see Store::freshNumber()
        std::string name, query;
        friend bool operator==(const SavedSearch&, const SavedSearch&) = default;
    };

    struct SearchHit
    {
        NoteInfo note;
        /// A piece of the text around the words that were found; \x01 and \x02 stand before and behind each of them.
        std::string snippet;
    };

    struct RenameResult
    {
        int changed = 0;   ///< notes whose links were changed
        int untouched = 0; ///< protected notes that still link to the old title
    };

    /// A rule of the model was broken: a parent in another tree, a note moved into itself, an empty name, a change of a
    /// protected note.
    class ModelError : public std::runtime_error
    {
    public:
        using std::runtime_error::runtime_error;
    };

    /// The notes of a vault in a SQLite database: trees, notes, tags, properties, links, the full-text index, the
    /// records of attachments and the settings of the vault.
    ///
    /// Rules that the database itself keeps: a note belongs to exactly one tree; its parent, if it has one, is a
    /// note of the same tree; removing a tree or a note removes what is below it.
    class Store
    {
    public:
        /// The format of the database that this version writes, and the mark of our databases ("TrMd"). Both are in the head of
        /// the file, as user_version and application_id of SQLite.
        static constexpr int FORMAT = 10;
        /// This one was never released. Vaults of it are left as they are; see tools/format_7_to_6.py.
        static constexpr int UNRELEASED = 7;
        static constexpr std::int64_t APPLICATION = 1416777060;

        /// Where a note goes among its siblings: at this index, or behind the last one.
        static constexpr int AT_END = -1;

        /// Opens the database and creates or upgrades its tables. ":memory:" is a store that is not kept. Before a
        /// database of an older format is upgraded, a copy of it is put next to it: "<file>.v2.bak" for format 2. Without
        /// that copy nothing is upgraded.
        explicit Store(const std::filesystem::path& databaseFile);

        /// @name Trees
        /// @{
        [[nodiscard]] std::vector<Tree> trees();
        [[nodiscard]] std::optional<Tree> tree(Id id);
        Tree createTree(const std::string& name);
        void renameTree(Id id, const std::string& name);
        /// Moves a tree to another place of the list.
        void moveTree(Id id, int position);
        /// Removes the tree with all its notes, also those in the trash. Returns the UUIDs of the removed notes,
        /// whose attachments are then without a note. Throws ModelError if the tree has a protected note.
        std::vector<std::string> deleteTree(Id id);
        /// @}

        /// @name Notes
        /// @{
        Note createNote(Id treeId, std::optional<Id> parentId, const std::string& title, int position = AT_END);
        [[nodiscard]] std::optional<Note> note(Id id);
        [[nodiscard]] std::optional<NoteInfo> info(Id id);
        [[nodiscard]] std::optional<NoteInfo> infoByUuid(std::string_view uuid);
        /// The notes of a tree that are not in the trash, grouped by their parent and siblings in their order.
        [[nodiscard]] std::vector<NoteInfo> treeNotes(Id treeId);
        [[nodiscard]] std::vector<NoteInfo> children(Id treeId, std::optional<Id> parentId);
        /// From the root note down to the note itself.
        [[nodiscard]] std::vector<NoteInfo> path(Id id);
        /// "Tree / Parent / Note", for telling notes of the same title apart.
        [[nodiscard]] std::string pathText(Id id);

        /// Renames a note. With @p updateLinks, links by title in other notes follow, as long as the old title meant
        /// this note alone. If the new title belongs to another note too, they become links by UUID.
        RenameResult setTitle(Id id, const std::string& title, bool updateLinks = true);
        void setContent(Id id, const std::string& content);
        void setExpanded(Id id, bool expanded);
        void setFavorite(Id id, bool favorite);
        /// Protects a note against changes, or takes the protection away; with @p descendants also all notes below it
        /// that are not in the trash.
        void setProtected(Id id, bool isProtected, bool descendants);
        /// Throws ModelError if the note is protected. All functions that change a note ask this first.
        void requireWritable(Id id);
        /// How many notes are below a note, on all levels, without those in the trash.
        [[nodiscard]] int descendantCount(Id id);
        /// The note and everything below it, also what is in the trash.
        [[nodiscard]] std::vector<Id> withDescendants(Id id);
        [[nodiscard]] std::vector<NoteInfo> favorites();

        /// Puts a note, with everything below it, under another parent or among the roots of a tree.
        /// Throws ModelError if the parent is in another tree than @p treeId or lies below the note, or if it is protected and
        /// the note was not below it before. With @p evenProtected that is allowed, for a move that is taken back.
        void moveNote(Id id, Id treeId, std::optional<Id> parentId, int position = AT_END, bool evenProtected = false);
        /// Exchanges the note with a sibling: -1 up, +1 down. False if there is none in that direction.
        bool moveAmongSiblings(Id id, int by);
        /// Makes the note the last child of the sibling before it. False if there is none.
        bool indentNote(Id id);
        /// Makes the note the sibling behind its parent. False for a root note.
        bool outdentNote(Id id);
        /// @}

        /// @name The trash
        /// @{
        /// Puts the note and everything below it into the trash. Throws ModelError if one of them is protected.
        void trashNote(Id id);
        /// Takes the note and what went into the trash with it back out. If its parent is gone it becomes a root.
        void restoreNote(Id id);
        /// The notes that were put into the trash themselves, not those that went with a parent; the newest first.
        [[nodiscard]] std::vector<NoteInfo> trash();
        /// Removes a note of the trash for good, with everything below it. Returns the UUIDs of the removed notes.
        /// Throws ModelError if the note is not in the trash or one of the notes is protected.
        std::vector<std::string> purgeNote(Id id);
        std::vector<std::string> emptyTrash();
        /// @}

        /// @name History: earlier titles, texts, tags and properties of a note
        /// @{
        /// When one of them is changed, the state before is kept, unless a state was kept a short while ago (see
        /// setHistoryRules()): not every letter makes a version. Aliases, sources and attachments have no history.
        /// The newest first.
        /// Those of an encrypted note have no content while the key is not there.
        [[nodiscard]] std::vector<Version> versions(Id noteId);
        [[nodiscard]] std::optional<Version> version(Id id);
        /// Keeps the present state, also if one was kept a short while ago, before a change that the user may want to take back as a whole.
        void keepVersion(Id noteId);
        /// Gives the note the title and the text of a version, and its tags and properties if they are known. The state before
        /// is kept as a version, too.
        void restoreVersion(Id versionId);
        /// At most one version in @p minutes, and the newest @p count of every note.
        void setHistoryRules(int minutes, int count);
        /// As long as this lives, changes of the note make no versions: it is being made, or changed in several steps after
        /// keepVersion().
        class HistoryPause
        {
        public:
            HistoryPause(Store& store, Id noteId) : paused_(store.historyPausedFor_), before_(store.historyPausedFor_) { paused_ = noteId; }
            ~HistoryPause() { paused_ = before_; }
            HistoryPause(const HistoryPause&) = delete;
            HistoryPause& operator=(const HistoryPause&) = delete;

        private:
            Id& paused_;
            Id before_;
        };
        /// False if the user has switched the history off: then nothing is kept, also not by keepVersion().
        [[nodiscard]] bool keepsHistory() const { return versionCount_ > 0; }
        /// @}

        /// @name Tags
        /// @{
        [[nodiscard]] std::vector<std::string> tags(Id noteId);
        /// False if the name is empty or the note has the tag already. Tags are compared without regard to case.
        bool addTag(Id noteId, const std::string& name);
        void removeTag(Id noteId, const std::string& name);
        /// Of all notes, or of those of a tree.
        [[nodiscard]] std::vector<TagCount> allTags(Id treeId = 0);
        struct PropertyCount
        {
            std::string key;
            int notes = 0;
            std::vector<std::string> values; ///< the most frequent ones first, at most ten
        };
        [[nodiscard]] std::vector<PropertyCount> allProperties(Id treeId = 0);
        [[nodiscard]] std::vector<NoteInfo> notesWithTag(const std::string& name);
        /// @}

        /// @name Properties: pairs of a key and a value, in the order in which they were added
        /// @{
        [[nodiscard]] std::vector<Property> properties(Id noteId);
        void setProperty(Id noteId, const std::string& key, const std::string& value);
        /// @name How the tree shows a note
        /// The properties "icon", an emoji, and "color", a name or "#rrggbb", in large or small letters.
        /// @{
        [[nodiscard]] static bool isLook(const std::string& key);
        /// Icon and colour of a note; an empty one takes the property away.
        void setLook(Id noteId, const std::string& icon, const std::string& color);
        /// @}
        void removeProperty(Id noteId, const std::string& key);
        /// Gives a property another key and keeps its place. False if the new key is taken or empty.
        bool renameProperty(Id noteId, const std::string& key, const std::string& newKey);
        /// @}

        /// @name Aliases: other names of a note, in the order in which they were added, or that arrangeAliases() gave them
        /// A link by an alias leads to the note as one by its title does. Several notes may have the same name.
        /// @{
        [[nodiscard]] std::vector<std::string> aliases(Id noteId);
        /// False if the name is empty or the note is called so already. Throws ModelError if the note is protected, or if the name
        /// looks like the identifier of a note: a link with it would never mean this one.
        bool addAlias(Id noteId, const std::string& name);
        void removeAlias(Id noteId, const std::string& name);
        /// Gives the aliases of a note the order and the spelling of these names; those that are not among them come behind.
        void arrangeAliases(Id noteId, const std::vector<std::string>& names);
        /// The notes of a tree with this title or alias, compared without regard to case; those with the title come first. Of all
        /// trees with 0.
        [[nodiscard]] std::vector<NoteInfo> notesNamed(Id treeId, const std::string& name);
        /// @}

        /// @name Wanted notes: names of notes that are still to be made, for each tree
        /// The user adds them, and so does a link in a text to a name that no note of the tree has, when it is written or when
        /// the note that had the name is gone. What the user has removed comes back only with a link that is new.
        /// @{
        /// By their names.
        [[nodiscard]] std::vector<WantedNote> wantedNotes(Id treeId);
        [[nodiscard]] std::optional<WantedNote> wantedNote(Id id);
        /// False if the name was wanted already; from then on it stays also without a link. Throws ModelError if the name is
        /// empty, or if a note of the tree has it, unless the user wants a @p separate one.
        bool addWanted(Id treeId, const std::string& name, bool separate = false);
        void removeWanted(Id id);
        /// The one of this name, compared without regard to case.
        [[nodiscard]] std::optional<WantedNote> wantedNamed(Id treeId, const std::string& name);
        /// The notes of its tree with a link to this name, by their titles.
        [[nodiscard]] std::vector<NoteInfo> wantedBy(Id id);
        /// It stays until the user removes it, also without a link.
        void keepWanted(Id id);
        /// Makes the note and takes it off the list. With @p takeAlias no other note keeps the name as an alias, in no tree,
        /// except those that are protected.
        Note createWanted(Id wantedId, std::optional<Id> parentId = std::nullopt, int position = AT_END, bool takeAlias = false);
        /// @}

        /// @name Links
        /// @{
        /// The notes that a link target means: the note with that UUID, or the notes with that title or alias. If there is a
        /// title that is exactly the same, only names that are exactly the same count, else all without regard to case. So an
        /// alias never takes a link away from the note that it has led to: the link means both then.
        /// A link in the text of the note @p source means that note itself only if no other one is called so.
        /// A heading in the target is not looked at here; see readLink().
        [[nodiscard]] std::vector<NoteInfo> resolveLink(std::string_view target, Id source = 0);
        /// Which part of a target is the name of the note and which one a heading: the longest name that a note has counts.
        [[nodiscard]] LinkReading readLink(std::string_view target);
        /// The target for a heading of the note: its name, or its UUID if that would be too long or also mean another note.
        /// Empty if there is no way to write it.
        [[nodiscard]] std::string targetOf(Id noteId, const std::string& heading, const std::string& name = {});
        /// The notes whose text has a link to this note, by UUID or by title.
        [[nodiscard]] std::vector<NoteInfo> backlinks(Id noteId);
        /// The notes that this one has links to, each once, in the order of the links.
        [[nodiscard]] std::vector<NoteInfo> linkedNotes(Id noteId);
        /// All links from note to note. One that could mean several notes leads to each of them.
        [[nodiscard]] std::vector<std::pair<Id, Id>> noteLinks();
        /// How to write a link to the note: by its title if no other note is called so, by UUID otherwise. It shows @p label,
        /// if there is one.
        [[nodiscard]] std::string linkTo(Id noteId, const std::string& label = {});
        /// @}

        /// @name Search
        /// @{
        /// Full-text search in titles and texts. Every word must occur, as a word or as the start of one; letters are
        /// compared without case and diacritics; "several words" in quotes must follow each other. Conditions such as
        /// tag:name, changed:7d or status:done keep only some of the notes; see Query. Notes whose title merely contains
        /// the query follow. The best matches come first, or the notes changed last if only a time is asked for.
        /// With a tree only those of it. @p here is the note that "this" means in conditions such as below:this.
        [[nodiscard]] std::vector<SearchHit> search(const std::string& query, int limit = 100, Id treeId = 0, Id here = 0);
        /// What in a query cannot have been meant so, as sentences for the user: a condition that there is not, the name of a note that
        /// no note has.
        [[nodiscard]] std::vector<std::string> problemsOf(const std::string& query, Id here = 0);
        /// Notes with a title or an alias that contains every word of @p text, for choosing a note quickly. Without a text: the
        /// notes that were changed last. With a tree only those of it.
        [[nodiscard]] std::vector<NoteInfo> quickFind(const std::string& text, int limit = 50, Id treeId = 0);
        /// @name Encrypted notes; see secrets
        /// One password is for all of a vault. The texts and their versions are encrypted, nothing else.
        /// @{
        [[nodiscard]] bool hasPassword() { return !setting(SECRET_KEY).empty(); }
        [[nodiscard]] bool isUnlocked() const { return key_.has_value(); }
        /// The first password. Throws if there is one already.
        void choosePassword(const std::string& password);
        /// False for a wrong password.
        bool unlock(const std::string& password);
        void lock() { key_.reset(); }
        /// False if @p before is wrong.
        bool changePassword(const std::string& before, const std::string& password);
        /// A new password for who has forgotten the present one. While the notes are unlocked, nothing is lost. Else their
        /// texts are left behind: they stay encrypted with the forgotten password, and everything that is encrypted from now
        /// on has a new key. Returns the number of notes that were left behind.
        int replacePassword(const std::string& password);
        /// Opens notes that were left behind with their password, if it comes back to mind, and encrypts them with the
        /// present one. The notes must be unlocked. Returns the number of notes; 0 for a password that opens none.
        int recover(const std::string& forgotten);
        /// Encrypts notes or makes them readable again, all or none. The notes must not be protected, and the key must be
        /// there. What was readable is also removed from the free parts of the file, but not from copies of it.
        void encrypt(const std::vector<Id>& notes);
        /// Makes a note that never had a text an encrypted one, so its text is never stored readable. The key must be there.
        void encryptNew(Id id);
        void decrypt(const std::vector<Id>& notes);
        /// @}

        /// In the order in which they were made.
        [[nodiscard]] std::vector<SavedSearch> savedSearches();
        /// One of the same name gets the new query.
        void saveSearch(const std::string& name, const std::string& query);
        void removeSavedSearch(Id id);
        /// @}

        /// @name Records of attachments; see Vault for the files
        /// @{
        [[nodiscard]] std::vector<Attachment> attachments(Id noteId);
        /// Those of all notes, also of those in the trash.
        [[nodiscard]] std::vector<Attachment> allAttachments();
        /// Whether the index of the search has what the notes have.
        [[nodiscard]] bool isSearchSound();
        /// Makes that index anew from the notes.
        void rebuildSearch();
        [[nodiscard]] std::optional<Attachment> attachment(Id id);
        [[nodiscard]] std::optional<Attachment> attachmentByUuid(const std::string& uuid);
        [[nodiscard]] std::optional<Attachment> attachmentByName(Id noteId, const std::string& fileName);
        /// The one that a target such as that of "![[picture.png]]" means in the text of a note: of exactly this name, or of the name
        /// without "%20" and the like, or one of another note; see fileOfNote().
        [[nodiscard]] std::optional<Attachment> attachmentMeant(Id noteId, const std::string& target);
        /// Whether "![[target]]" in the text of a note means a file and not a note: an attachment of this name comes first, then a
        /// note, and if there is neither, what the target looks like.
        [[nodiscard]] bool meansFile(Id noteId, const std::string& target);
        /// What a text of the note links to and what notes it embeds, without its attachments.
        [[nodiscard]] std::vector<WikiLink> linksIn(Id noteId, const std::string& content);
        Attachment addAttachment(Id noteId, const std::string& fileName, std::int64_t size);
        void removeAttachment(Id id);
        /// @}

        /// @name Settings of the vault, such as the notes that were open
        /// @{
        [[nodiscard]] std::string setting(const std::string& key, const std::string& fallback = {});
        void setSetting(const std::string& key, const std::string& value);
        /// @}

        /// The copy that was made because the database has just been upgraded.
        [[nodiscard]] const std::optional<std::filesystem::path>& upgradeBackup() const { return upgradeBackup_; }

        /// Writes a whole copy of the database to @p file, which it replaces, and checks it.
        void copyTo(const std::filesystem::path& file);
        /// Writes a whole copy of the database to "<directory>/<name>.sqlite3", or "<name>-2.sqlite3" if that exists: it
        /// never replaces a file. The copy has been checked. Attachments are not in it, only their records.
        std::filesystem::path backUpInto(const std::filesystem::path& directory, const std::string& name);

        [[nodiscard]] int noteCount();
        [[nodiscard]] Database& database() { return database_; }

    private:
        static constexpr const char* SECRET_KEY = "secret.key";
        /// With a number behind it, the box of a key that was left behind. The texts of that key have "old:<number>:" in front.
        static constexpr const char* OLD_KEY = "secret.key.old.";
        /// The text of a row with a content and a secret, of a note with that UUID.
        [[nodiscard]] std::string readable(const std::string& uuid, const std::string& content, const std::string& secret, bool isEncrypted) const;
        void setEncrypted(const std::vector<Id>& notes, bool encrypted);
        std::optional<secrets::Key> key_;
        [[nodiscard]] Query queryOf(const std::string& text);
        /// The conditions of a query as a piece of a WHERE clause.
        [[nodiscard]] std::string clause(const Query& query, Id here);
        [[nodiscard]] std::vector<NoteInfo> notesMeant(const std::string& name, Id here);
        void migrate();
        void backUp(int format);
        /// Throws if something of the format is missing, before the user works with a damaged vault.
        void checkFormat();
        /// Tells which targets of links lead to the note and to no other; @p id must not be in the trash.
        [[nodiscard]] std::function<bool(Id source, const std::string& target)> meansOnly(Id id, const std::string& titleKey);
        [[nodiscard]] NoteInfo requireInfo(Id id);
        [[nodiscard]] std::vector<NoteInfo> infos(Statement& statement);
        /// The siblings that are not in the trash, in their order.
        [[nodiscard]] std::vector<Id> siblingIds(Id treeId, std::optional<Id> parentId);
        void renumber(const std::vector<Id>& ordered);
        /// Keeps to which notes the text has links. For [[Note#Heading]] that is "Note".
        void indexLinks(Id noteId, const std::string& content);
        /// Does it anew for the notes with a link whose reading may be another one, since a note got or lost one of these
        /// names: that is only so for names with a "#", and for those that look like a file and are embedded.
        void rereadLinks(const std::set<std::string>& names);
        /// The same for links that a version of the program has kept which did not know of headings.
        void rereadOldLinks();
        /// The same for the text of a note that has got or lost an attachment, if it may embed something.
        void rereadEmbedding(Id noteId);
        /// A name of a note that is not in the trash.
        struct Called
        {
            Id id = 0;
            std::string name;
            bool isAlias = false;
        };
        /// All names with this key, by their notes. A note may have the same name twice, as its title and as an alias.
        [[nodiscard]] std::vector<Called> called(const std::string& key);
        /// Which of them a link means; see resolveLink().
        [[nodiscard]] static std::set<Id> meantBy(const std::string& target, const std::vector<Called>& called, Id source);
        [[nodiscard]] std::set<Id> notesCalled(const std::string& key);

        /// @name The wanted notes that are there because of links
        /// Each is given the names, as keys, for which something has changed, so that nothing else is looked at.
        /// @{
        [[nodiscard]] std::set<std::string> namesOf(const std::vector<Id>& notes);
        [[nodiscard]] std::set<std::string> linkedFrom(const std::vector<Id>& notes);
        /// Puts those into the list to which a note of the tree has a link and which no note of the tree has.
        void wantLinked(Id treeId, const std::set<std::string>& keys);
        /// Takes those off to which no note of the tree has a link any more.
        void forgetUnlinked(Id treeId, const std::set<std::string>& keys);
        /// Takes those off that a note of the tree has, after it has come back.
        void forgetFulfilled(Id treeId, const std::set<std::string>& keys);
        /// @}
        /// The note and those below it that are not in the trash, or those that went there at this time.
        [[nodiscard]] std::vector<Id> subtree(Id id, std::optional<std::int64_t> deletedAt);
        [[nodiscard]] std::vector<std::string> subtreeUuids(Id id);

        /// Keeps the present state of a note as a version if the last one is old enough or @p always.
        void remember(Id noteId, bool always);
        [[nodiscard]] Version readVersion(const Statement& row);
        void readDetails(Version& version);

        std::filesystem::path file_;
        std::optional<std::filesystem::path> upgradeBackup_;
        Database database_;
        std::int64_t versionInterval_ = 10 * 60 * 1000; ///< milliseconds
        int versionCount_ = 100;
        std::string arrivingKey_; ///< the title that a note is about to get: links to it are written already
        /// A number for a new row of @p table that no row had before, also none that was removed. SQLite would give that of the
        /// last row again. It is the time, or the next one after the last that was given: many rows made at once get ahead of
        /// the clock, and a clock can be put back. Whoever uses it calls keepNumber() in the same transaction.
        [[nodiscard]] Id freshNumber(const std::string& table);
        void keepNumber(Id number);
        static constexpr const char* LAST_NUMBER = "number.last"; ///< the setting with it
        Id arrivingTree_ = 0;     ///< the tree of that note
        Id historyPausedFor_ = 0; ///< this note keeps no versions while one of them comes back
    };
}
