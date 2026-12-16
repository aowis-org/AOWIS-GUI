#pragma once

#include "config/project_server_profile_storage.h"
#include "app/history_dock.h"
#include "tabs/project_revision_graph.h"
#include "projects/project_source_reader.h"
#include "projects/project_source_writer.h"

#include <QHash>
#include <QPair>
#include <QSet>
#include <QList>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <functional>
#include <memory>
#include <optional>

class QNetworkReply;
class QNetworkRequest;

#include <aowis/model/hydraulic/network_hydraulic_distribution.h>

class GroupBoxCollapsible;
struct BuiltinExampleRevision;
struct ProjectServerDuplicate;
class ProjectCloneTransfer;
class QDockWidget;
class QComboBox;
class QCheckBox;
class QColor;
class QLabel;
class QLineEdit;
class QPushButton;
class QStackedWidget;
class QTabWidget;
class QListWidget;
class QTextEdit;
class QTimer;
class ProjectsInspectorActionStack;
class ProjectsInspectorCreationForm;
class ProjectInspectorCreationForm;
class BranchInspectorCreationForm;
class DatabaseInspectorConnection;
class ProjectsInspectorRelations;
class DatabaseInspectorRelations;
class ProjectInspectorRelations;
class BranchInspectorRelations;
class RevisionInspectorRelations;
class DatabaseInspector;
class ProjectsInspectorOverview;
class DatabaseInspectorOverview;
class ProjectInspectorOverview;
class BranchInspectorOverview;
class RevisionInspectorOverview;
class RevisionNetworkOverview;
class QNetworkAccessManager;
class QJsonObject;
class RevisionInspectorBranch;
class ProjectInspector;
class BranchInspector;
class RevisionInspector;
class QTreeWidget;
class QTreeWidgetItem;

struct ProjectPreviewRevision
{
    QString id;
    QString title;
    QString description;
    QString branch;
    QStringList parents;
    QStringList tags;
    QString author;
    QString created_at;
    QString record_sha256;
    QString message; // Editable display message; hashed canonical commit message is immutable.
};

struct ProjectPreviewBranch
{
    QString id;
    QString name;
    QString description;
    QStringList tags;
    QString head;
    QString origin_branch_id; // Source branch UUIDv7 (or preview branch ID), if recorded.
    QString fork_revision_id; // Exact original fork revision; never an ancestry edge.
};

struct ProjectPreviewData
{
    QString id;
    QString backend_id; // raw DVMDB ID, distinct from globally unique GUI ID
    QString repository_id; // DVMDB root UUID; immutable source identity, not GUI profile ID.
    QString server_id;
    QString name;
    QString description;
    QString source_example_resource; // template origin, preview only: network not persisted
    bool database_backed = false;
    QStringList tags;
    QList<ProjectPreviewBranch> branches;
    QList<ProjectPreviewRevision> revisions;
};

// Data-source profiles are locally persisted; real DVMDB listings are read-only.
// The legacy example fixture is explicitly isolated from connected data.
class ProjectsWidget final : public QWidget
{
    Q_OBJECT
public:
    explicit ProjectsWidget(QWidget *parent = nullptr);
    ~ProjectsWidget() override;

public slots:
    void selectProjectByName(const QString &name);
    void selectToolbarProject(const QString &name);
    void selectToolbarBranch(const QString &name);
    void prepareNetworkOpen(const QString &project_id, const QString &branch_id);
    void selectBranchByName(const QString &name);
    void showRevisionHistory();
    void importNetworkIntoSelectedHead(NetworkHydraulicDistribution network);

public:
    HistoryDockContext historyContext(const QString &project_id = QString(),
                                      const QString &branch_id = QString()) const;

    // Lets Commit take over the writer lease of a draft this GUI is editing.
    // release(draft, done) saves the editor's queued edits and releases its
    // lease, then calls done(error) (at once when that draft is not being
    // edited). resume(draft) reopens editing after the Commit finished.
    struct DraftWriterHandoff
    {
        std::function<void(const QString &draft_id, std::function<void(const QString &error)> done)> release;
        std::function<void(const QString &draft_id)> resume;
    };
    void setDraftWriterHandoff(DraftWriterHandoff handoff);

signals:
    void languageChanged();
    void networkOpenRequested(const QString &project_id, const QString &branch_id,
                              const QString &project_name, const QString &branch_name,
                              const QString &working_name, bool remote_checkout);
    void networkOpenProgress(const QString &status, bool failed);
    void projectContextChanged(const QStringList &projects,
                               const QString &project,
                               const QStringList &branches,
                               const QString &branch);
    void builtinExampleRequested(const QString &resource_path, const QString &file_name);
    void importProjectRequested();
    // Canonical generation-verified preview; autosave is not attached.
    void draftNetworkPreviewRequested(NetworkHydraulicDistribution network, const QString &draft_id,
                                      const QString &generation);
    void draftNetworkEditRequested(const QString &draft_id, const QString &network_id);
    void immutableNetworkPreviewRequested(NetworkHydraulicDistribution network, const QString &revision);
    void selectedNetworkExportRequested(NetworkHydraulicDistribution network);
    void selectedHeadImportFileRequested();

protected:
    void changeEvent(QEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    enum class SelectionKind { None, Server, Project, Branch, Head, Revision, NewSource };
    enum class CreationKind { None, Project, Branch };
    void seedPreview();
    void refreshPreviewTranslations();
    QString serverToolTip(const ProjectServerProfile &server, const QString &status, const QString &status_details) const;
    void populateProjectTree();
    void populateEditableHeads();
    void refreshEditableHeadsLanguage();
    bool isBranchHead(const QString &revision_id) const;
    void rebuildGraph();
    void updateInspector();
    ProjectsInspectorOverview *activeOverview() const;
    void updateEmptyState();
    void updateSourceFields();
    void updateButtons();
    struct SourceSession;
    std::shared_ptr<DvmdbConnection> connectionFor(const ProjectServerProfile &profile) const;
    // How a private checkout reads its source repository: through the
    // source's own (WireGuard) connection; empty for direct sources. A
    // WireGuard source without an open connection yields null replies, so
    // the checkout fails instead of going direct.
    std::function<QNetworkReply *(const QNetworkRequest &)> checkoutSourceGet(
        const ProjectServerProfile *source) const;
    void startSource(const ProjectServerProfile &profile);
    void openRemoteSource(const ProjectServerProfile &profile);
    void startRemoteHealth(const ProjectServerProfile &profile);
    void resetSource(const QString &id);
    void loadSource(const QString &id);
    void connectSource(); // explicit refresh of selected source (inspector only)
    bool isSourceReady(const QString &id) const;
    void restoreVisibleSelection();
    void finishSourceWrite(const QString &created_id, const QString &error,
                           const QString &project_id, const QString &branch_name);

    void applySourceSnapshot(const QString &source_id, const SourceSnapshot &snapshot);
    void updateConnectionStatus();
    void refreshServerAvailability();
    ProjectServerAvailability databaseAvailability(const ProjectServerProfile &profile) const;
    bool isPreviewSource() const;
    void broadcastContext();
    void select(SelectionKind kind, const QString &id);
    // A HEAD is a writable working state: it exists only in the personal
    // database (drafts need it) and in the UI preview. Elsewhere a branch is
    // shown by the "Branch:" caption of its tip revision; only a branch
    // without commits gets a card of its own, and selecting it inspects the
    // Branch. Push will advance exactly these tips.
    bool branchHasHead(const ProjectPreviewData &project) const;
    bool branchHasHead(const QString &branch_id) const;
    // The graph card standing for a branch: its HEAD card, its tip
    // revision, or the card of a branch without commits.
    QString branchGraphCard(const QString &branch_id) const;
    void selectTreeItem(QTreeWidget *tree, const QString &key, bool reveal = true);
    void createServer();
    void saveNewSource();
    void persistNewSource(ProjectServerProfile profile);
    // Shows why the new connection duplicates a configured one and focuses the
    // form field to change. The unsaved form stays open.
    void reportDuplicateSource(const ProjectServerDuplicate &duplicate,
                               const ProjectServerProfile &candidate);
    void promoteVerifiedSource(const QString &old_id, const QString &repository_id);
    void cancelNewSource();
    void deleteConnection();
    void createProject();
    void createBranch();
    void editProjectNetwork();
    void requestNetworkOpen(const ProjectPreviewData &project, const ProjectPreviewBranch &branch);
    void beginCreation(bool branch);
    ProjectsInspectorCreationForm *currentCreationForm() const;
    void cancelCreation();
    void submitCreation();
    void validateCreation();
    void updateInspectorTabs();
    void refreshRevisionInspectorLanguage();
    void refreshCommitLabels();
    void refreshNetworkActionText();
    QString displayed_commit_state;
    void activateInspectorRelation(const QString &key);
    void deleteSelection();
    // Delete project…: a preview project in memory, or a database project
    // permanently (after confirmation, through the source writer).
    void deleteInspectedProject();
    void deleteInspectedBranch();
    void deleteInspectedRevision();
    void discardInspectedHead();
    void browseExamples();
    void createProjectFromExample(const BuiltinExampleRevision &example);
    void applyInspectorEdits();
    const ProjectPreviewBranch *inspectedRevisionBranch() const;
    void saveRevisionInspectorChanges();
    void commitSelectedHead();
    void refreshNetworkSummary();
    void refreshCommittedNetworkSummary(int epoch, const QString &project_id,
                                        const QString &branch_name, const QString &revision_id);
    void displayNetworkSummary(const QJsonObject &result, bool working_copy);
    void openInspectedNetwork();
    void exportInspectedNetwork();
    void beginInspectedNetworkImport();
    void fetchInspectedNetwork(bool export_requested);
    void createEditingBranchFromRevision(const QString &name);
    void reportServerSaveFailure();
    // Clone project / Paste clone. The clipboard lives for the session.
    struct CloneClipboard
    {
        QString server_id;    // database of the copied project (repository UUIDv7)
        QString project_id;   // DVMDB project UUIDv7, kept by the clone
        QString project_name;
    };
    void copyProjectForClone();
    void pasteClone();
    // Why Paste clone is unavailable for target, or empty. *update: target
    // already holds the clone (complete or interrupted); pasting again brings
    // its branches up to date by fast-forward only.
    QString pasteCloneBlocker(const ProjectServerProfile *target, bool *update) const;
    void updateCloneButtons(bool creating);
    // Push from the personal database to another database with the same
    // project (ProjectCloneTransfer::startPush). A HEAD pushes its branch tip,
    // so every commit the target does not have; a revision pushes up to and
    // including itself, on each branch whose first-parent history holds it.
    struct PushChoice
    {
        QString branch_id;    // GUI branch id in the personal database
        QString branch_name;
        QString target_id;    // database (repository UUIDv7) to push to
        QString target_name;
    };
    // The revision a push of the selection ends at (raw revision UUIDv7).
    QString pushRevisionId() const;
    // Why Push is unavailable for the selection, or empty with the choices.
    QString pushBlocker(QList<PushChoice> *choices) const;
    void updatePushButton(bool creating);
    // A branch outside the personal database cannot be edited there: the
    // Branch inspector says so and offers Edit in personal database, which
    // clones (or updates) the project in the personal database and selects
    // the branch's HEAD there once its catalogue is reloaded.
    void updatePersonalEditing(bool creating);
    void editInPersonalDatabase();
    QString pending_head_selection;
    void pushSelection();
    // Pushes one branch to each database in turn (Push to all or to the
    // ticked ones); one result message at the end.
    void startPush(const QList<PushChoice> &pushes, const QString &revision_id);
    std::shared_ptr<std::function<void()>> push_run;
    // Fetch (HEAD in the personal database): every other connected database
    // with the same project, one after the other, into the personal database
    // (ProjectCloneTransfer::startFetch). The result lists each branch and
    // offers to merge the selected branch's fetched remote HEAD.
    // server_ids: the databases to fetch from.
    QString fetchBlocker(QStringList *server_ids) const;
    void updateFetchButton(bool creating);
    void fetchSelection();
    std::shared_ptr<std::function<void()>> fetch_run;
    // Merge a fetched remote HEAD into a personal branch: a preview of what
    // changes and what conflicts, then the merge (conflicting entities: keep
    // the local or take the remote version).
    void mergeFetched(const QString &branch_id, const QString &branch_name, const QString &server_name,
                      const QString &local_head, const QString &remote_head);
    void setPersonalServer(bool enabled);
    // Standalone: designates the built-in database personal when none is
    // (after the designation was removed in-session) and tells the user.
    void applyBuiltinPersonalFallback();
    // Standalone: the built-in database cannot be unticked while it is the
    // personal fallback; another database is selected instead.
    void refreshPersonalCheckboxLock();
    ProjectServerProfile *currentServer();
    ProjectPreviewData *currentProject();
    const ProjectPreviewData *currentProject() const;
    ProjectPreviewBranch *currentBranch();
    ProjectPreviewRevision *selectedRevision();
    static QString makeId(const QString &prefix);
    static QStringList parseTags(const QString &text);

    QList<ProjectServerProfile> servers;
    QString server_id;
    QList<ProjectPreviewData> projects;
    QHash<QString, QString> preview_translation_baselines;
    QString project_id;
    QString branch_id;
    SelectionKind selection_kind = SelectionKind::None;
    QString selected_id;
    QTreeWidget *project_tree = nullptr;
    QHash<QString, bool> explorer_expansions;
    QTreeWidget *editable_heads_tree = nullptr;
    QLabel *no_editable_heads = nullptr;
    std::function<void()> update_sidebar_stretches;
    ProjectRevisionGraph *graph = nullptr;
    QStackedWidget *graph_stack = nullptr;
    QDockWidget *inspector_dock = nullptr;
    QLabel *inspector_heading = nullptr;
    QLabel *inspector_subtitle = nullptr;
    QWidget *inspector_health_row = nullptr;
    QLabel *inspector_health_icon = nullptr;
    QLabel *inspector_health_text = nullptr;
    QStackedWidget *inspector_content_stack = nullptr;
    QTabWidget *inspector_tabs = nullptr;
    QWidget *inspector_overview_page = nullptr;
    QStackedWidget *inspector_overview_stack = nullptr;
    DatabaseInspectorOverview *database_overview = nullptr;
    ProjectInspectorOverview *project_overview = nullptr;
    BranchInspectorOverview *branch_overview = nullptr;
    RevisionInspectorOverview *revision_overview = nullptr;
    RevisionNetworkOverview *revision_network_overview = nullptr;
    QWidget *revision_details_page = nullptr;
    QNetworkAccessManager *network_read_manager = nullptr;
    int network_read_epoch = 0;
    QString network_summary_id;
    QString network_summary_draft_id;
    QString network_summary_generation;
    bool network_summary_is_working_copy = false;
    // The selected HEAD has a saved working copy with uncommitted changes
    // (DVMDB "dirty"), so Discard uncommitted changes has something to do.
    bool head_has_uncommitted = false;
    bool head_network_import_active = false;
    int pending_head_import_epoch = -1;
    QString network_summary_revision;
    QString network_summary_branch;
    QString network_summary_project;
    int network_summary_count = -1;
    bool edit_after_branch_creation = false;
    RevisionInspectorBranch *revision_branch_page = nullptr;
    DatabaseInspectorConnection *database_connection = nullptr;
    DatabaseInspectorRelations *database_relations = nullptr;
    ProjectInspectorRelations *project_relations = nullptr;
    BranchInspectorRelations *branch_relations = nullptr;
    RevisionInspectorRelations *revision_relations = nullptr;
    QStackedWidget *creation_forms = nullptr;
    ProjectInspectorCreationForm *project_creation = nullptr;
    BranchInspectorCreationForm *branch_creation = nullptr;
    CreationKind creation_kind = CreationKind::None;
    QString creation_server_id;
    QString creation_project_id;
    SelectionKind inspector_tab_kind = SelectionKind::None;
    ProjectsInspectorActionStack *inspector_actions_stack = nullptr;
    DatabaseInspector *database_inspector = nullptr;
    ProjectInspector *project_inspector = nullptr;
    BranchInspector *branch_inspector = nullptr;
    RevisionInspector *revision_inspector = nullptr;
    QHash<QString, SourceSession *> source_sessions;
    // Cached once per source-state notification; all three views read this
    // snapshot rather than querying or interpreting connection state again.
    QHash<QString, ProjectServerAvailability> server_availability;
    QHash<QString, QPair<QString, QString>> graph_revision_lookup;
    ProjectSourceWriter *source_writer = nullptr;
    QString select_after_write_project;
    QString select_after_write_branch;
    QLabel *no_projects_description = nullptr;
    QLabel *no_projects_title = nullptr;
    enum class SourceState { Checking, Loading, Connected, Error };
    int personal_designation_request = 0;
    int source_creation_request = 0;
    QHash<QString, QString> head_commit_drafts; // Per-branch edits retained when switching Inspector.
    QSet<QString> probed_commit_intents; // Avoid repeated automatic status probes per branch.
    QTimer *revision_autosave_timer = nullptr;
    bool revision_rename_confirmation_pending = false;
    bool updating_ui = false;
    std::optional<CloneClipboard> clone_clipboard;
    ProjectCloneTransfer *clone_transfer = nullptr;
    DraftWriterHandoff draft_writer_handoff;
};
