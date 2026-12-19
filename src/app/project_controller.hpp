#pragma once
#include "regmap/core/references.hpp"

#include "workspace_inspection.hpp"

#include "regmap/core/diagnostic.hpp"
#include "regmap/core/external_changes.hpp"
#include "regmap/core/generation.hpp"
#include "regmap/core/manifest.hpp"
#include "regmap/core/model.hpp"
#include "regmap/core/sync_diff.hpp"
#include "regmap/core/three_way_merge.hpp"
#include "regmap/core/workspace_store.hpp"

#include <QDateTime>
#include <QByteArray>
#include <QFileSystemWatcher>
#include <QHash>
#include <QFutureWatcher>
#include <QPointer>
#include <QObject>
#include <QSet>
#include <QString>
#include <QTimer>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <set>
#include <utility>
#include <vector>

namespace regmap {
class ProjectLoadSnapshot;
}

struct RecoveryDraftInfo {
    bool mergeBaseAvailable{false};
    bool mergeBlocked{false};
    bool projectChangedSinceDraft{false};
    std::size_t conflictCount{0};
    std::vector<regmap::MergeConflict> conflicts;
    std::vector<regmap::ui::PropertyDifference> differences;
    QByteArray revision;
};

using HandbookChange = regmap::ui::HandbookChange;

class ProjectController final : public QObject {
    Q_OBJECT

public:
    explicit ProjectController(QObject* parent = nullptr);
    ~ProjectController() override;
    [[nodiscard]] bool generationPending() const noexcept { return generationPending_; }

    bool beginUntitled(bool discardCurrentDraft = false);
    [[nodiscard]] bool isUntitled() const noexcept { return workspace() && manifestPath_.empty(); }
    bool createProject(const QString& manifestPath, bool discardCurrentDraft = false);
    bool openProjectSnapshot(regmap::ProjectLoadSnapshot snapshot, const QString& deskGridOwner = {});
    [[nodiscard]] QString adoptedRevision() const;
    [[nodiscard]] QString diskRevision() const;
    QString adoptDiskRevision(const QString& expectedRevision, const QString& selectedId,
                              QString* failureReason = nullptr);
    [[nodiscard]] const regmap::ProjectManifest* manifest() const noexcept;
    [[nodiscard]] const regmap::Workspace* workspace() const noexcept;
    [[nodiscard]] std::vector<regmap::ReferenceFinding> pendingReferenceChanges() const;
    [[nodiscard]] const std::vector<regmap::Diagnostic>& diagnostics() const noexcept;
    [[nodiscard]] const std::vector<regmap::GeneratedArtifact>& artifacts() const noexcept;
    enum class ArtifactState { current, previousVersion, unverified };
    [[nodiscard]] ArtifactState generatedArtifactState(std::size_t index) const;
    [[nodiscard]] bool generatedArtifactIsCurrent(
        std::size_t index) const;
    [[nodiscard]] const std::vector<regmap::ModelChange>&
    savedChanges() const noexcept;
    [[nodiscard]] const std::vector<regmap::ModelChange>&
    externalChanges() const noexcept;
    [[nodiscard]] const std::filesystem::path& manifestPath() const noexcept;
    [[nodiscard]] bool hasProjectErrors() const noexcept;
    [[nodiscard]] bool isDirty() const;
    [[nodiscard]] bool canUndo() const noexcept;
    [[nodiscard]] bool canRedo() const noexcept;
    [[nodiscard]] QString undoText() const;
    [[nodiscard]] QString redoText() const;
    [[nodiscard]] std::size_t undoDepth() const noexcept;
    [[nodiscard]] bool recoveryDraftAvailable() const;
    [[nodiscard]] std::optional<RecoveryDraftInfo>
    recoveryDraftInfo(bool includePreview = false) const;
    void deferRecoveryDraft();
    [[nodiscard]] bool recoveryDraftDeferred() const noexcept { return recoveryDraftDeferred_; }
    [[nodiscard]] QDateTime recoveryDraftModified() const;
    [[nodiscard]] bool hasExternalProjectChange() const noexcept;
    [[nodiscard]] std::uint64_t externalChangeGeneration() const noexcept;
    [[nodiscard]] QString externalChangeDigest() const;
    [[nodiscard]] QString externalChangeStatus() const;
    [[nodiscard]] std::size_t rejectedExternalChangeCount() const noexcept;
    [[nodiscard]] regmap::WorkspaceChangePlan previewExternalChanges(
        const std::vector<std::string>& changeIds,
        std::uint64_t generation) const;
    bool acceptExternalChanges(
        const std::vector<std::string>& changeIds,
        std::uint64_t generation,
        QString* failureReason = nullptr);
    bool rejectExternalChanges(
        const std::vector<std::string>& changeIds,
        std::uint64_t generation,
        QString* failureReason = nullptr);
    enum class RecoveryMode { merge, replaceEntireDraft };
    bool restoreRecoveryDraft(
        regmap::MergePreference conflictPreference =
            regmap::MergePreference::workbench,
        const QByteArray& expectedRevision = {}, RecoveryMode mode = RecoveryMode::merge);
    bool discardRecoveryDraft();
    void discardCurrentEditBackup();
    void deferExternalProjectReload();

    bool editWorkspace(
        const QString& description,
        const regmap::WorkspaceStore::Mutation& mutation,
        std::uint64_t undoGroup = 0);
    using PreparedEdit = regmap::WorkspaceStore::PreparedEdit;
    [[nodiscard]] std::optional<PreparedEdit> prepareEdit(
        const regmap::WorkspaceStore::Mutation& mutation);
    [[nodiscard]] std::optional<PreparedEdit> prepareReplacement(
        regmap::Workspace candidate, std::uint64_t sourceRevision);
    bool commitPreparedEdit(const QString& description, PreparedEdit&& edit);
    [[nodiscard]] const std::vector<regmap::Diagnostic>& modelDiagnostics() const noexcept;
    [[nodiscard]] std::uint64_t modelRevision() const noexcept { return store_.revision(); }
    [[nodiscard]] const regmap::ui::WorkspaceInspection& currentInspection() const;
    [[nodiscard]] const std::vector<HandbookChange>& handbookChanges() const;
    [[nodiscard]] QString handbookBaselineLabel() const;
    [[nodiscard]] std::uint64_t modelValidationCount() const noexcept { return store_.validationCount(); }
    [[nodiscard]] std::uint64_t beginUndoGroup(const QString& description);
    bool endUndoGroup(std::uint64_t token);
    [[nodiscard]] std::size_t historyBytes() const noexcept { return store_.historyBytes(); }
    [[nodiscard]] std::uint64_t historyTrimCount() const noexcept { return store_.historyTrimCount(); }
    bool squashUndoSince(std::size_t startingDepth, const QString& description);

public slots:
    bool openProject(const QString& manifestPath, bool discardCurrentDraft = false);
    void reload();
    void save();
    void finishPendingWorkbookSave();
    void saveOverExternalProjectChange(const QString& confirmedRevision);
    void undo();
    void redo();
    void generateNow();

signals:
    void projectChanged();
    void diagnosticsChanged();
    void generationChanged();
    void editStateChanged();
    void comparisonChanged();
    void syncStatusChanged(const QString& message);
    void recoveryDraftStatusChanged(const QString& message);
    void externalProjectChangeChanged();
    void externalProjectSaveConflict();

private slots:
    void onWatchedFileChanged(const QString& path);
    void onWatchedDirectoryChanged(const QString& path);
    void checkPendingFiles();
    void refreshGeneratedFileState();
    void writeRecoveryDraft();

private:
    QFileSystemWatcher watcher_;
    QTimer stabilityTimer_;
    QTimer generatedFileRefreshTimer_;
    QTimer recoveryDraftTimer_;
    struct RecoveryFiles;
    std::unique_ptr<RecoveryFiles> recoveryFiles_;
    QString recoveryOwner_;
    [[nodiscard]] QByteArray recoveryRevision() const;
    QByteArray acceptedManifestDigest_;
    QByteArray recoveryBaseDigest_;
    bool recoveryDraftDeferred_{false};
    bool acceptedManifestDigestKnown_{false};
    QSet<QString> pendingFiles_;
    QHash<QString, std::pair<qint64, QDateTime>> fileSnapshots_;
    int stabilityAttempts_ {0};

    std::filesystem::path manifestPath_;
    std::optional<regmap::ProjectManifest> manifest_;
    regmap::WorkspaceStore store_;
    std::vector<regmap::Diagnostic> loadDiagnostics_;
    std::vector<regmap::Diagnostic> saveDiagnostics_;
    std::vector<regmap::Diagnostic> generationDiagnostics_;
    std::vector<regmap::Diagnostic> diagnostics_;
    std::vector<regmap::GeneratedArtifact> artifacts_;
    struct GeneratedStateSnapshot {
        std::uint64_t revision;
        std::vector<ArtifactState> states;
    };
    [[nodiscard]] ArtifactState inspectArtifact(std::size_t index) const;
    std::uint64_t artifactsRevision_{0};
    std::uint64_t generationRequest_{0};
    std::stop_source generationCancellation_;
    bool generationPending_{false};
    QHash<QString, QByteArray> verifiedWorkbooks_;
    struct WorkbookSource {
        regmap::Workspace workspace;
        regmap::ProjectManifest manifest;
    };
    // A fast save or external reload can cancel the initial verification.
    std::shared_ptr<const WorkbookSource> openingWorkbookSource_;
    struct WorkbookRender {
        regmap::GenerationResult generation;
        QHash<QString, QByteArray> verified;
    };
    bool generatingLoadedSnapshot_{false};
    QPointer<QFutureWatcher<WorkbookRender>> savedWorkbookJob_;
    std::optional<GeneratedStateSnapshot> generatedStateSnapshot_;
    std::vector<regmap::ModelChange> savedChanges_;
    std::vector<regmap::ModelChange> externalChanges_;
    std::optional<regmap::Workspace> externalWorkspace_;
    QByteArray externalManifestDigest_;
    std::uint64_t externalChangeGeneration_{0};
    std::set<std::string, std::less<>> rejectedExternalChangeIds_;
    QString externalChangeStatus_;
    std::optional<regmap::WorkspaceDiffSnapshot> currentDiffSnapshot_;
    mutable regmap::ui::WorkspaceInspection inspection_;
    mutable std::optional<std::uint64_t> inspectionRevision_;
    regmap::ui::WorkspaceInspection handbookBaseline_;
    QString handbookBaselineRevision_;
    mutable std::vector<HandbookChange> handbookChanges_;
    mutable std::optional<std::uint64_t> handbookChangesRevision_;
    std::optional<regmap::WorkspaceDiffSnapshot> savedDiffSnapshot_;
    std::optional<regmap::WorkspaceDiffSnapshot> externalDiffSnapshot_;
    std::uint64_t currentDiffRevision_{0};
    std::uint64_t savedDiffRevision_{0};
    std::uint64_t diffSnapshotBuildCount_{0};
    std::optional<regmap::Workspace> recoveryBaseWorkspace_;
    bool lastAcceptedModelWasValid_ {false};
    bool externalProjectChangePending_ {false};
    bool externalProjectReloadDeferred_{false};

    void reloadImpl(
        bool automatic,
        regmap::ProjectLoadSnapshot* preloaded = nullptr, bool writeOutputs = true);
    bool adoptOpenedProject(const std::filesystem::path& requestedPath, regmap::ProjectLoadSnapshot&& loaded,
                            const QString& recoveryOwner, bool discardCurrentDraft);
    void generateImpl(bool automatic, bool writeOutputs = true, bool loadingSnapshot = false);
    void resetExpectedArtifacts();
    void rebuildDiagnostics();
    void refreshWatchPaths();
    void notifyModelEdited();
    void resetProjectState(bool discardCurrentDraft);
    const regmap::WorkspaceDiffSnapshot& currentDiffSnapshot();
    void rebuildSavedChanges();
    void rebuildExternalChanges();
    void clearExternalComparison();
    void refreshExternalChangesFromDisk();
    void persistProject();
    void finishProjectSave();
    [[nodiscard]] bool manifestChangedOnDisk() const;
    void setExternalProjectChangePending(bool pending);
    [[nodiscard]] std::optional<regmap::Workspace>
    loadRecoveryDraftBase() const;
};
