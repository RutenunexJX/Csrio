#include "phase_timer.hpp"
#include "project_controller.hpp"

#include "regmap/core/project.hpp"
#include "regmap/core/project_creation.hpp"
#include "regmap/core/serialization.hpp"
#include "regmap/core/validation.hpp"

#include <QByteArray>
#include <QCryptographicHash>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QPointer>
#include <QSaveFile>
#include <QUuid>
#include <QVariant>
#include <QtConcurrentRun>

#include <algorithm>
#include <iterator>
#include <string>
#include <utility>

namespace {

[[nodiscard]] bool containsErrors(const std::vector<regmap::Diagnostic>& diagnostics)
{
    return std::ranges::any_of(diagnostics, [](const regmap::Diagnostic& diagnostic) {
        return diagnostic.severity == regmap::DiagnosticSeverity::error;
    });
}

[[nodiscard]] QString fromPath(const std::filesystem::path& path)
{
    return QString::fromStdWString(path.wstring());
}

[[nodiscard]] QString fromUtf8(std::string_view value)
{
    return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
}

[[nodiscard]] QByteArray fileDigest(const std::filesystem::path& path)
{
    if (path.empty()) {
        return {};
    }
    const auto input = regmap::readFileSnapshot(path, false);
    return input.error ? QByteArray{} : QByteArray::fromHex(QByteArray::fromStdString(input.sha256));
}

// Retain the old workbook's fingerprint across a save interrupted between
// committing the YAML and publishing its workbook. A different revision, path
// or file cannot use that authorization.
QString pendingWorkbookPath(const std::filesystem::path& project)
{
    const QFileInfo file(fromPath(project));
    return file.absoluteDir().filePath(".regmap-workbench/" + file.fileName() + ".xlsx.pending");
}

constexpr auto pendingWorkbookSignature = "Csrio XLSX v1 ";

QByteArray workbookBinding(const QByteArray& revision, const QString& output)
{
    return pendingWorkbookSignature + revision.toHex() + ' ' +
        QCryptographicHash::hash(QFileInfo(output).absoluteFilePath().toUtf8(), QCryptographicHash::Sha256).toHex() + ' ';
}

QByteArray workbookDigest(const regmap::GeneratedArtifact& artifact)
{
    const auto& bytes = artifact.binaryContent;
    return QCryptographicHash::hash(QByteArrayView(reinterpret_cast<const char*>(bytes.data()),
        static_cast<qsizetype>(bytes.size())), QCryptographicHash::Sha256);
}

void rememberPendingWorkbook(const std::filesystem::path& project, const QByteArray& revision,
                             const QString& output, const QByteArray& previous)
{
    if (previous.isEmpty()) return;
    const auto path = pendingWorkbookPath(project);
    const QFileInfo info(path);
    if (info.isSymLink() || !QDir().mkpath(info.absolutePath())) return;
    if (info.exists()) {
        QFile existing(path);
        if (!existing.open(QIODevice::ReadOnly) || !existing.read(256).startsWith(pendingWorkbookSignature)) return;
    }
    const auto data = workbookBinding(revision, output) + previous;
    QSaveFile pending(path);
    if (pending.open(QIODevice::WriteOnly) && pending.write(data) == data.size()) pending.commit();
}

[[nodiscard]] bool writeRecoveryMetadata(
    const std::filesystem::path& metadataPath,
    const QByteArray& baseDigest,
    const QByteArray& draftDigest,
    std::string_view workspaceId)
{
    if (baseDigest.isEmpty() || draftDigest.isEmpty()) {
        return false;
    }
    QSaveFile file(
        fromPath(
            metadataPath));
    if (!file.open(
            QIODevice::WriteOnly)) {
        return false;
    }
    const QJsonObject metadata{
        {QStringLiteral(
             "format_version"),
         1},
        {QStringLiteral(
             "workspace_id"),
         fromUtf8(
             workspaceId)},
        {QStringLiteral(
             "base_sha256"),
         QString::fromLatin1(
             baseDigest.toHex())},
        {QStringLiteral(
             "draft_sha256"),
         QString::fromLatin1(
             draftDigest.toHex())},
    };
    const QByteArray content =
        QJsonDocument(
            metadata)
            .toJson(
                QJsonDocument::Compact);
    if (file.write(content) !=
        content.size()) {
        file.cancelWriting();
        return false;
    }
    return file.commit();
}

void appendDiagnostics(
    std::vector<regmap::Diagnostic>& destination,
    std::vector<regmap::Diagnostic> source)
{
    destination.insert(
        destination.end(),
        std::make_move_iterator(source.begin()),
        std::make_move_iterator(source.end()));
}

void useProjectSource(
    regmap::SourceLocation& source,
    const std::filesystem::path& projectPath)
{
    if (!source.empty()) {
        source.workbook = projectPath;
    }
}

void useProjectSources(
    regmap::PropertySources& sources,
    const std::filesystem::path& projectPath)
{
    for (auto& [property, source] : sources) {
        static_cast<void>(property);
        useProjectSource(source, projectPath);
    }
}

void useProjectSources(
    regmap::EnumValue& value,
    const std::filesystem::path& projectPath)
{
    useProjectSource(value.source, projectPath);
    useProjectSources(
        value.propertySources, projectPath);
}

void useProjectSources(
    regmap::Field& field,
    const std::filesystem::path& projectPath)
{
    useProjectSource(field.source, projectPath);
    useProjectSources(
        field.propertySources, projectPath);
    for (auto& value : field.enumValues) {
        useProjectSources(value, projectPath);
    }
    for (auto& member : field.members) {
        useProjectSources(member, projectPath);
    }
}

void useProjectSources(
    regmap::Workspace& workspace,
    const std::filesystem::path& projectPath)
{
    workspace.manifestPath = projectPath;
    for (auto& page : workspace.addressSpaces) {
        useProjectSource(page.source, projectPath);
        useProjectSources(
            page.propertySources, projectPath);
        for (auto& block : page.blocks) {
            useProjectSource(
                block.source, projectPath);
            useProjectSources(
                block.propertySources, projectPath);
            for (auto& reg : block.registers) {
                useProjectSource(
                    reg.source, projectPath);
                useProjectSources(
                    reg.propertySources, projectPath);
                for (auto& value :
                     reg.enumValues) {
                    useProjectSources(
                        value, projectPath);
                }
                for (auto& field : reg.fields) {
                    useProjectSources(
                        field, projectPath);
                }
            }
        }
    }
}

} // namespace

struct ProjectController::RecoveryFiles {
    explicit RecoveryFiles(const QString& stem)
        : lock(stem + ".lock"), draft((stem + ".yaml").toStdWString()),
          base((stem + ".base.json").toStdWString()), metadata((stem + ".meta.json").toStdWString())
    {
        lock.setStaleLockTime(0);
    }

    std::optional<regmap::Workspace> differentDraft(const regmap::Workspace& current) const
    {
        auto loaded = regmap::loadWorkspaceFromProjectFile(draft);
        if (!loaded.workspace || loaded.workspace->id != current.id ||
            regmap::serializeWorkspaceState(*loaded.workspace, false) == regmap::serializeWorkspaceState(current, false))
            return std::nullopt;
        return std::move(loaded.workspace);
    }

    static std::unique_ptr<RecoveryFiles> claim(const std::filesystem::path& project,
                                                const QString& owner, const regmap::Workspace* recoverFor = nullptr)
    {
        const QFileInfo manifest(fromPath(project));
        const QDir directory(manifest.absoluteDir().filePath(".regmap-workbench"));
        QString stem = manifest.fileName() + ".autosave";
        if (!owner.isEmpty()) {
            const auto digest = QCryptographicHash::hash(owner.toUtf8(), QCryptographicHash::Sha256);
            stem += ".deskgrid-" + QString::fromLatin1(digest.toHex().left(32));
        }
        const auto tryClaim = [&](const QString& name) -> std::unique_ptr<RecoveryFiles> {
            auto files = std::make_unique<RecoveryFiles>(directory.filePath(name));
            if (!files->lock.tryLock()) return {};
            return files;
        };
        const QString secondary = stem + ".session-";
        if (recoverFor) {
            // A crashed secondary writer can leave the only draft even when the primary slot is free.
            for (const auto& filename : directory.entryList({"*.yaml"}, QDir::Files, QDir::Time)) {
                const QString name = filename.chopped(5);
                if (name.compare(stem, Qt::CaseInsensitive) != 0 &&
                    (!name.startsWith(secondary, Qt::CaseInsensitive) ||
                     QUuid(name.mid(secondary.size())).isNull())) continue;
                // Unicode case folding can equate distinct Windows files (µ and μ).
                // Check the manifest itself before locking or inspecting another spelling.
                const auto sourceName = name.left(manifest.fileName().size());
                if (sourceName != manifest.fileName()) {
                    const auto candidate = manifest.absoluteDir().filePath(sourceName);
                    std::error_code ec;
                    if (!std::filesystem::equivalent(project, candidate.toStdWString(), ec) || ec) continue;
                }
                auto files = tryClaim(name);
                if (files && files->differentDraft(*recoverFor)) return files;
            }
            return {};
        }
        if (!directory.mkpath(".")) return {};
        auto primary = tryClaim(stem);
        if (primary && !QFileInfo::exists(fromPath(primary->draft))) return primary;
        return tryClaim(secondary + QUuid::createUuid().toString(QUuid::WithoutBraces));
    }

    QLockFile lock;
    std::filesystem::path draft, base, metadata;
};

ProjectController::ProjectController(QObject* parent)
    : QObject(parent)
{
    stabilityTimer_.setSingleShot(true);
    stabilityTimer_.setInterval(350);
    generatedFileRefreshTimer_.setSingleShot(true);
    generatedFileRefreshTimer_.setInterval(350);
    recoveryDraftTimer_.setSingleShot(true);
    recoveryDraftTimer_.setInterval(1200);

    connect(
        &watcher_,
        &QFileSystemWatcher::fileChanged,
        this,
        &ProjectController::onWatchedFileChanged);
    connect(
        &watcher_,
        &QFileSystemWatcher::directoryChanged,
        this,
        &ProjectController::onWatchedDirectoryChanged);
    connect(
        &stabilityTimer_,
        &QTimer::timeout,
        this,
        &ProjectController::checkPendingFiles);
    connect(
        &generatedFileRefreshTimer_,
        &QTimer::timeout,
        this,
        &ProjectController::refreshGeneratedFileState);
    connect(
        &recoveryDraftTimer_,
        &QTimer::timeout,
        this,
        &ProjectController::writeRecoveryDraft);
}

bool ProjectController::beginUntitled(bool discardCurrentDraft)
{
    if (isDirty() && !discardCurrentDraft) return false;
    finishPendingWorkbookSave();
    resetProjectState(discardCurrentDraft);
    regmap::Workspace draft;
    draft.id = regmap::makeStableObjectId(draft, "workspace");
    draft.name = "Untitled";
    store_.reset(std::move(draft));
    handbookBaseline_ = currentInspection();
    handbookChangesRevision_ = store_.revision();
    rebuildDiagnostics();
    refreshWatchPaths();
    emit projectChanged();
    emit editStateChanged();
    emit diagnosticsChanged();
    emit generationChanged();
    emit comparisonChanged();
    emit syncStatusChanged(QStringLiteral("Click + in the register table or press Insert to add the first register"));
    return true;
}

bool ProjectController::createProject(const QString& manifestPath, bool discardCurrentDraft)
{
    if (manifestPath.trimmed().isEmpty()) return false;
    const bool bindDraft = isUntitled();
    if (bindDraft && containsErrors(store_.diagnostics())) {
        emit syncStatusChanged(QStringLiteral("Correct the draft's model validation errors before saving"));
        return false;
    }
    const std::filesystem::path path =
        std::filesystem::absolute(std::filesystem::path(manifestPath.toStdWString()))
            .lexically_normal();
    QString displayName = QFileInfo(fromPath(path)).completeBaseName();
    if (displayName.endsWith(QStringLiteral(".regmap"), Qt::CaseInsensitive)) {
        displayName.chop(7);
    }
    if (displayName.trimmed().isEmpty()) {
        displayName = QStringLiteral("Register Map");
    }
    const auto defaultName = displayName.toStdString();
    auto project = regmap::makeDefaultProject(path, defaultName,
        bindDraft ? std::optional(store_.workspace()->id) : std::nullopt);
    auto& manifest = project.manifest;
    auto& workspace = project.workspace;

    for (const auto& target : manifest.targets) {
        const QFileInfo output(fromPath(target.path.resolved));
        if (output.exists() || output.isSymLink()) {
            emit syncStatusChanged(QStringLiteral(
                "Workbook already exists at %1. Choose a different project folder. No files were changed.")
                .arg(QDir::toNativeSeparators(output.absoluteFilePath())));
            return false;
        }
    }
    if (bindDraft) {
        workspace = *store_.workspace();
        workspace.manifestPath = path;
        if (workspace.name == store_.savedWorkspace()->name) workspace.name = defaultName;
        manifest.workspaceName = workspace.name;
    }
    const auto diagnostics = regmap::saveProjectFile(manifest, workspace);
    if (containsErrors(diagnostics)) {
        const auto firstError = std::ranges::find_if(
            diagnostics, [](const regmap::Diagnostic& diagnostic) {
                return diagnostic.severity ==
                    regmap::DiagnosticSeverity::error;
            });
        const QString detail =
            firstError == diagnostics.end()
                ? QString {}
                : QStringLiteral(": %1")
                      .arg(fromUtf8(firstError->message));
        QString retainedState = QStringLiteral("no project was opened");
        if (store_.workspace() != nullptr) {
            retainedState =
                store_.dirty()
                    ? QStringLiteral(
                          "current project and unsaved Csrio edits retained")
                    : QStringLiteral("current project retained");
        }
        emit syncStatusChanged(
            QStringLiteral("Could not create %1%2; %3")
                .arg(fromPath(path), detail, retainedState));
        return false;
    }
    if (bindDraft) {
        manifestPath_ = path;
        manifest_ = std::move(manifest);
        store_.markSavedAs(path, defaultName);
        lastAcceptedModelWasValid_ = true;
        finishProjectSave();
        return true;
    }
    if (!openProject(fromPath(path), discardCurrentDraft)) return false;
    return manifestPath_ == path && manifest_.has_value() &&
        store_.workspace() != nullptr &&
        store_.workspace()->id == workspace.id;
}

const regmap::ProjectManifest* ProjectController::manifest() const noexcept
{
    return manifest_ ? &*manifest_ : nullptr;
}

const regmap::Workspace* ProjectController::workspace() const noexcept
{
    return store_.workspace();
}

const std::vector<regmap::Diagnostic>& ProjectController::diagnostics() const noexcept
{
    return diagnostics_;
}

const std::vector<regmap::GeneratedArtifact>& ProjectController::artifacts() const noexcept
{
    return artifacts_;
}

ProjectController::ArtifactState ProjectController::inspectArtifact(std::size_t index) const
{
    const auto& artifact = artifacts_[index];
    const auto result = regmap::inspectGeneratedArtifact(artifact);
    if (result.synchronized()) return ArtifactState::current;
    // Adopting a new YAML revision can deliberately leave the last verified XLSX in place.
    if (result.readOnly && result.state == regmap::GeneratedArtifactState::modified) {
        const auto known = verifiedWorkbooks_.value(fromPath(artifact.path));
        if (!known.isEmpty() && fileDigest(artifact.path) == known)
            return ArtifactState::previousVersion;
    }
    return ArtifactState::unverified;
}

ProjectController::ArtifactState ProjectController::generatedArtifactState(std::size_t index) const
{
    if (generationPending_ || index >= artifacts_.size()) {
        return ArtifactState::unverified;
    }
    if (generatedStateSnapshot_ &&
        generatedStateSnapshot_->revision == artifactsRevision_) {
        return generatedStateSnapshot_->states[index];
    }
    return inspectArtifact(index);
}

bool ProjectController::generatedArtifactIsCurrent(std::size_t index) const
{
    return generatedArtifactState(index) == ArtifactState::current;
}

const std::vector<regmap::ModelChange>&
ProjectController::savedChanges() const noexcept
{
    return savedChanges_;
}

const std::vector<regmap::ModelChange>&
ProjectController::externalChanges() const noexcept
{
    return externalChanges_;
}

const std::filesystem::path& ProjectController::manifestPath() const noexcept
{
    return manifestPath_;
}

bool ProjectController::hasProjectErrors() const noexcept
{
    return containsErrors(loadDiagnostics_) || containsErrors(saveDiagnostics_)
        || containsErrors(store_.diagnostics());
}

bool ProjectController::recoveryDraftAvailable() const
{
    return recoveryDraftInfo()
        .has_value();
}

QByteArray ProjectController::recoveryRevision() const
{
    QCryptographicHash digest(QCryptographicHash::Sha256);
    digest.addData(QByteArray::number(store_.revision()));
    digest.addData(QByteArray::fromStdString(regmap::serializeWorkspaceState(*store_.workspace(), false)));
    const std::filesystem::path* files[]{&manifestPath_, &recoveryFiles_->draft,
                                         &recoveryFiles_->base, &recoveryFiles_->metadata};
    for (const auto* path : files) {
        const auto bytes = fileDigest(*path);
        digest.addData(bytes.isEmpty() ? QByteArrayLiteral("-") : bytes.toHex());
    }
    return digest.result();
}

std::optional<RecoveryDraftInfo>
ProjectController::recoveryDraftInfo(bool includePreview) const
{
    const auto* current = store_.workspace();
    if (!recoveryFiles_ || current == nullptr) {
        return std::nullopt;
    }
    const auto& path = recoveryFiles_->draft;
    const QFileInfo draftInfo(fromPath(path));
    if (!draftInfo.exists() || !draftInfo.isFile()) {
        return std::nullopt;
    }
    RecoveryDraftInfo info;
    if (includePreview) info.revision = recoveryRevision();
    const auto draft = recoveryFiles_->differentDraft(*current);
    if (!draft) return std::nullopt;

    if (includePreview) {
        info.differences = regmap::ui::inspectDifferences(*current, *draft);
    }
    if (const auto base =
            loadRecoveryDraftBase();
        base &&
        base->id == current->id) {
        info.mergeBaseAvailable =
            true;
        info.projectChangedSinceDraft =
            regmap::serializeWorkspaceState(
                *base,
                false) !=
            regmap::serializeWorkspaceState(
                *current,
                false);
        const auto merge =
            regmap::mergeWorkspaces(
                *base,
                *draft,
                *current,
                regmap::MergePreference::
                    workbench);
        info.conflictCount = merge.conflicts.size();
        if (includePreview) info.conflicts = merge.conflicts;
        // Disjoint property edits can still leave an orphan or an invalid address map.
        if (merge.conflicts.empty() && (!merge.merged || containsErrors(regmap::validateWorkspace(*merge.merged)))) {
            info.mergeBlocked = true;
            const auto draftChanges = regmap::diffWorkspaces(*base, *draft);
            const auto diskChanges = regmap::diffWorkspaces(*base, *current);
            const auto movedIntoDeletion = [&](const auto& moves, const auto& other, bool draftMoved) {
                std::set<regmap::ObjectId> deleted;
                for (const auto& change : other)
                    if (change.change == regmap::ChangeKind::removed) deleted.insert(change.id);
                for (const auto& move : moves) {
                    if (move.change != regmap::ChangeKind::modified ||
                        move.beforeParentId == move.afterParentId || !deleted.contains(move.afterParentId)) continue;
                    ++info.conflictCount;
                    if (includePreview) info.conflicts.push_back({
                        move.id, move.objectKind, move.name, "parent", move.beforeParentId,
                        draftMoved ? move.afterParentId : move.beforeParentId,
                        draftMoved ? move.beforeParentId : move.afterParentId});
                }
            };
            movedIntoDeletion(draftChanges, diskChanges, true);
            movedIntoDeletion(diskChanges, draftChanges, false);
        }
    } else {
        // File times cannot establish a common ancestor.
        info.projectChangedSinceDraft = true;
    }
    return info;
}

void ProjectController::deferRecoveryDraft()
{
    recoveryDraftDeferred_ = true;
    recoveryDraftTimer_.stop();
    emit recoveryDraftStatusChanged(QStringLiteral(
        "Earlier recovery draft kept; right-click the project and choose Recovery Draft to review it"));
}

QDateTime ProjectController::recoveryDraftModified() const
{
    return !recoveryFiles_
        ? QDateTime {}
        : QFileInfo(fromPath(recoveryFiles_->draft)).lastModified();
}

bool ProjectController::hasExternalProjectChange() const noexcept
{
    return externalProjectChangePending_;
}

std::uint64_t ProjectController::externalChangeGeneration() const noexcept
{
    return externalChangeGeneration_;
}

QString ProjectController::externalChangeDigest() const
{
    return QString::fromLatin1(externalManifestDigest_.toHex());
}

QString ProjectController::externalChangeStatus() const
{
    return externalChangeStatus_;
}

std::size_t ProjectController::rejectedExternalChangeCount() const noexcept
{
    return rejectedExternalChangeIds_.size();
}

regmap::WorkspaceChangePlan ProjectController::previewExternalChanges(
    const std::vector<std::string>& changeIds,
    const std::uint64_t generation) const
{
    regmap::WorkspaceChangePlan unavailable;
    const auto fail = [&unavailable](std::string message) {
        unavailable.diagnostics.push_back(
            regmap::Diagnostic{
                "RM5402", regmap::DiagnosticSeverity::error,
                std::move(message), {}, {}});
        return unavailable;
    };
    const auto* current = store_.workspace();
    if (current == nullptr || !externalWorkspace_.has_value()) {
        return fail("No valid external project revision is available.");
    }
    if (generation != externalChangeGeneration_ ||
        externalManifestDigest_.isEmpty() ||
        fileDigest(manifestPath_) != externalManifestDigest_) {
        return fail("The external project revision changed; refresh the diff before deciding.");
    }
    return regmap::planWorkspaceChanges(
        *current, *externalWorkspace_, changeIds);
}

bool ProjectController::acceptExternalChanges(
    const std::vector<std::string>& changeIds,
    const std::uint64_t generation,
    QString* failureReason)
{
    const regmap::WorkspaceChangePlan plan =
        previewExternalChanges(changeIds, generation);
    if (!plan.valid()) {
        if (failureReason != nullptr) {
            const auto error = std::ranges::find_if(
                plan.diagnostics,
                [](const regmap::Diagnostic& diagnostic) {
                    return diagnostic.severity ==
                        regmap::DiagnosticSeverity::error;
                });
            *failureReason = error == plan.diagnostics.end()
                ? QStringLiteral("The external change preview failed")
                : fromUtf8(error->message);
        }
        return false;
    }
    const regmap::Workspace candidate = *plan.workspace;
    const std::size_t appliedCount = plan.changes.size();
    const bool changed = editWorkspace(
        QStringLiteral("Accept %1 external change(s)").arg(appliedCount),
        [candidate](regmap::Workspace& workspace) {
            workspace = candidate;
        });
    if (!changed) {
        if (failureReason != nullptr) {
            *failureReason = QStringLiteral(
                "The selected external changes are already present in Csrio");
        }
        return false;
    }
    externalChangeStatus_ = QStringLiteral(
        "Accepted %1 external change(s) into one undoable Csrio edit; disk is unchanged")
        .arg(appliedCount);
    emit syncStatusChanged(externalChangeStatus_);
    emit externalProjectChangeChanged();
    return true;
}

bool ProjectController::rejectExternalChanges(
    const std::vector<std::string>& changeIds,
    const std::uint64_t generation,
    QString* failureReason)
{
    const auto* current = store_.workspace();
    if (current == nullptr || !externalWorkspace_.has_value() ||
        generation != externalChangeGeneration_ ||
        externalManifestDigest_.isEmpty() ||
        fileDigest(manifestPath_) != externalManifestDigest_) {
        if (failureReason != nullptr) {
            *failureReason = QStringLiteral(
                "The external project revision changed; refresh the diff before deciding");
        }
        return false;
    }
    const regmap::WorkspaceChangePlan plan = regmap::planWorkspaceChanges(
        *current, *externalWorkspace_, changeIds);
    if (plan.changes.empty()) {
        if (failureReason != nullptr) {
            *failureReason = QStringLiteral(
                "No current external changes were selected");
        }
        return false;
    }
    for (const regmap::ModelChange& change : plan.changes) {
        rejectedExternalChangeIds_.insert(change.stableId);
    }
    rebuildExternalChanges();
    externalChangeStatus_ = QStringLiteral(
        "Rejected %1 external change(s) for disk revision %2; Csrio and disk are unchanged")
        .arg(plan.changes.size())
        .arg(QString::fromLatin1(externalManifestDigest_.toHex().left(10)));
    emit comparisonChanged();
    emit externalProjectChangeChanged();
    emit syncStatusChanged(externalChangeStatus_);
    return true;
}

void ProjectController::deferExternalProjectReload()
{
    if (externalProjectChangePending_) {
        externalProjectReloadDeferred_ =
            true;
    }
}

bool ProjectController::restoreRecoveryDraft(
    regmap::MergePreference conflictPreference, const QByteArray& expectedRevision, RecoveryMode mode)
{
    const auto* current = store_.workspace();
    if (manifestPath_.empty() || current == nullptr) {
        return false;
    }
    const auto info = recoveryDraftInfo(true);
    if (info || !expectedRevision.isEmpty()) {
        recoveryDraftDeferred_ = true;
        recoveryDraftTimer_.stop();
    }
    if (manifestChangedOnDisk() ||
        (!expectedRevision.isEmpty() && (!info || info->revision != expectedRevision))) {
        emit recoveryDraftStatusChanged(QStringLiteral(
            "Recovery preview changed; open Recovery Draft again before choosing values"));
        return false;
    }
    if (!info) {
        emit recoveryDraftStatusChanged(
            QStringLiteral(
                "Recovery draft is invalid or identical to the current model"));
        return false;
    }
    auto loaded = regmap::loadWorkspaceFromProjectFile(recoveryFiles_->draft);
    if (!loaded.workspace || loaded.workspace->id != current->id ||
        containsErrors(regmap::validateWorkspace(*loaded.workspace))) {
        emit recoveryDraftStatusChanged(
            QStringLiteral("Recovery draft is invalid or belongs to another project"));
        return false;
    }
    regmap::Workspace recovered;
    if (const auto base =
            loadRecoveryDraftBase();
        base &&
        base->id == current->id) {
        auto merged =
            regmap::mergeWorkspaces(
                *base,
                *loaded.workspace,
                *current,
                conflictPreference);
        if (!merged.merged || containsErrors(regmap::validateWorkspace(*merged.merged))) {
            emit recoveryDraftStatusChanged(
                QStringLiteral(
                    "Recovery would produce an invalid project. The draft has been kept."));
            return false;
        }
        recovered =
            std::move(
                *merged.merged);
    } else {
        if (mode != RecoveryMode::replaceEntireDraft || expectedRevision.isEmpty() ||
            conflictPreference != regmap::MergePreference::workbench || info->mergeBaseAvailable) {
            emit recoveryDraftStatusChanged(QStringLiteral(
                "No verified baseline. Review the changes and explicitly choose Restore Entire Draft."));
            return false;
        }
        recovered = std::move(*loaded.workspace);
    }
    useProjectSources(recovered, manifestPath_);
    if (manifestChangedOnDisk() || recoveryRevision() != info->revision) {
        emit recoveryDraftStatusChanged(QStringLiteral("Recovery preview changed. The draft has been kept."));
        return false;
    }
    if (regmap::serializeWorkspaceState(recovered, false) ==
        regmap::serializeWorkspaceState(*current, false)) {
        if (!discardRecoveryDraft()) return false;
        emit recoveryDraftStatusChanged(
            QStringLiteral(
                "Recovery draft resolved without model changes; the selected "
                "result is already current"));
        return true;
    }
    if (!store_.transact("Restore recovery draft", [&](regmap::Workspace& workspace) {
            workspace = std::move(recovered);
        })) {
        emit recoveryDraftStatusChanged(QStringLiteral("Restore failed. The original draft has been kept."));
        return false;
    }
    recoveryDraftDeferred_ = false;
    notifyModelEdited();
    QString message =
        info->mergeBaseAvailable &&
                info->projectChangedSinceDraft
            ? QStringLiteral(
                  "Recovery draft merged with newer project changes")
            : QStringLiteral(
                  "Recovery draft restored");
    if (info->conflictCount > 0) {
        message +=
            conflictPreference ==
                    regmap::MergePreference::
                        workbench
            ? QStringLiteral(
                  "; draft values kept for %1 conflict(s)")
                  .arg(
                      info->conflictCount)
            : QStringLiteral(
                  "; disk values kept for %1 conflict(s)")
                  .arg(
                      info->conflictCount);
    }
    message +=
        QStringLiteral(
            " with %1 pending object change(s); source links now target "
            "the project file; Save to make it permanent")
            .arg(savedChanges_.size());
    emit recoveryDraftStatusChanged(
        message);
    return true;
}

void ProjectController::discardCurrentEditBackup()
{
    recoveryDraftTimer_.stop();
    if (!recoveryDraftDeferred_) discardRecoveryDraft();
}

bool ProjectController::discardRecoveryDraft()
{
    if (recoveryFiles_) {
        const auto draft = fromPath(recoveryFiles_->draft);
        if (QFile::exists(draft) && !QFile::remove(draft) && QFile::exists(draft)) {
            emit recoveryDraftStatusChanged(QStringLiteral("Could not remove the recovery draft"));
            return false;
        }
        QFile::remove(fromPath(recoveryFiles_->base));
        QFile::remove(fromPath(recoveryFiles_->metadata));
        recoveryBaseDigest_.clear();
    }
    const bool resume = recoveryDraftDeferred_ && store_.dirty() && manifest_;
    recoveryDraftDeferred_ = false;
    if (resume) recoveryDraftTimer_.start();
    return true;
}

void ProjectController::writeRecoveryDraft()
{
    if (recoveryDraftDeferred_) return;
    if (!manifest_ || !store_.workspace() || !store_.dirty()) {
        return;
    }
    if (!recoveryFiles_) recoveryFiles_ = RecoveryFiles::claim(manifestPath_, recoveryOwner_);
    if (!recoveryFiles_) {
        emit recoveryDraftStatusChanged(QStringLiteral("Recovery draft could not be saved"));
        return;
    }
    regmap::ProjectManifest draftManifest = *manifest_;
    const auto& draftPath = recoveryFiles_->draft;
    const auto& basePath = recoveryFiles_->base;
    const auto& metadataPath = recoveryFiles_->metadata;
    draftManifest.manifestPath =
        draftPath;
    std::vector<regmap::Diagnostic> diagnostics;
    QByteArray baseDigest;
    if (recoveryBaseWorkspace_) {
        baseDigest = fileDigest(basePath);
        if (recoveryBaseDigest_.isEmpty() || baseDigest != recoveryBaseDigest_) {
            appendDiagnostics(
                diagnostics,
                regmap::saveSyncBaseline(basePath, *recoveryBaseWorkspace_));
            if (!containsErrors(diagnostics)) {
                baseDigest = fileDigest(basePath);
                recoveryBaseDigest_ = baseDigest;
            }
        }
    }
    appendDiagnostics(
        diagnostics,
        regmap::saveProjectFile(
            draftManifest,
            *store_.workspace()));
    const bool metadataSaved =
        !containsErrors(diagnostics) &&
        recoveryBaseWorkspace_.has_value() &&
        writeRecoveryMetadata(
            metadataPath,
            baseDigest,
            fileDigest(draftPath),
            store_.workspace()->id);
    emit recoveryDraftStatusChanged(
        containsErrors(diagnostics)
            ? QStringLiteral("Recovery draft could not be saved")
            : !metadataSaved
            ? QStringLiteral(
                  "Recovery draft saved, but its merge baseline could not be saved")
            : QStringLiteral("Recovery draft saved at %1; project remains unsaved")
                  .arg(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss"))));
}
bool ProjectController::isDirty() const
{
    return store_.dirty();
}

bool ProjectController::canUndo() const noexcept
{
    return store_.canUndo();
}

bool ProjectController::canRedo() const noexcept
{
    return store_.canRedo();
}

QString ProjectController::undoText() const
{
    return fromUtf8(store_.undoText());
}

QString ProjectController::redoText() const
{
    return fromUtf8(store_.redoText());
}

std::size_t ProjectController::undoDepth() const noexcept
{
    return store_.undoDepth();
}

bool ProjectController::editWorkspace(
    const QString& description,
    const regmap::WorkspaceStore::Mutation& mutation,
    std::uint64_t undoGroup)
{
    const bool changed = store_.transact(description.toUtf8().toStdString(), mutation, undoGroup);
    if (changed) {
        notifyModelEdited();
    }
    return changed;
}

std::optional<ProjectController::PreparedEdit> ProjectController::prepareEdit(
    const regmap::WorkspaceStore::Mutation& mutation)
{
    return store_.prepareEdit(mutation);
}

std::optional<ProjectController::PreparedEdit> ProjectController::prepareReplacement(
    regmap::Workspace candidate, std::uint64_t sourceRevision)
{
    return store_.prepareReplacement(std::move(candidate), sourceRevision);
}

bool ProjectController::commitPreparedEdit(const QString& description, PreparedEdit&& edit)
{
    const bool changed = store_.commitPreparedEdit(description.toUtf8().toStdString(), std::move(edit));
    if (changed) notifyModelEdited();
    return changed;
}

const std::vector<regmap::Diagnostic>& ProjectController::modelDiagnostics() const noexcept
{
    return store_.diagnostics();
}

std::uint64_t ProjectController::beginUndoGroup(const QString& description)
{
    return store_.beginUndoGroup(description.toUtf8().toStdString());
}

bool ProjectController::endUndoGroup(std::uint64_t token)
{
    const bool changed = store_.endUndoGroup(token);
    if (changed) emit editStateChanged();
    return changed;
}

bool ProjectController::squashUndoSince(
    std::size_t startingDepth,
    const QString& description)
{
    const bool squashed =
        store_.squashUndoSince(startingDepth, description.toUtf8().toStdString());
    if (squashed) {
        emit editStateChanged();
    }
    return squashed;
}

bool ProjectController::openProject(const QString& manifestPath, bool discardCurrentDraft)
{
    const std::filesystem::path requestedPath =
        std::filesystem::absolute(std::filesystem::path(manifestPath.toStdWString()))
            .lexically_normal();
    auto loaded = [&] {
        const PhaseTimer timer(this, "phaseLoadSnapshotMs");
        return regmap::loadProjectSnapshot(requestedPath);
    }();
    return adoptOpenedProject(requestedPath, std::move(loaded), {}, discardCurrentDraft);
}

bool ProjectController::openProjectSnapshot(regmap::ProjectLoadSnapshot loaded, const QString& deskGridOwner)
{
    if (!loaded.manifest() || !loaded.workspace()) return false;
    const auto path = loaded.manifest()->manifestPath;
    return adoptOpenedProject(path, std::move(loaded),
                              deskGridOwner.isEmpty() ? QStringLiteral("target:") : deskGridOwner, false);
}

bool ProjectController::adoptOpenedProject(const std::filesystem::path& requestedPath,
                                          regmap::ProjectLoadSnapshot&& loaded,
                                          const QString& recoveryOwner, bool discardCurrentDraft)
{
    const std::optional<std::string> requestedWorkspaceId =
        loaded.workspace() ? std::optional<std::string>(loaded.workspace()->id)
                         : std::nullopt;
    if (store_.workspace() != nullptr &&
        (!loaded.manifest().has_value() || !loaded.workspace().has_value())) {
        const auto firstError = std::ranges::find_if(
            loaded.loadDiagnostics(), [](const regmap::Diagnostic& diagnostic) {
                return diagnostic.severity == regmap::DiagnosticSeverity::error;
            });
        const QString fileName = QFileInfo(fromPath(requestedPath)).fileName();
        const QString detail = firstError == loaded.loadDiagnostics().end()
            ? QString {}
            : QStringLiteral(": %1").arg(fromUtf8(firstError->message));
        emit syncStatusChanged(
            QStringLiteral("Could not open %1%2; current project retained")
                .arg(fileName, detail));
        return false;
    }

    resetProjectState(discardCurrentDraft);
    recoveryOwner_ = recoveryOwner;
    if (loaded.workspace()) recoveryFiles_ = RecoveryFiles::claim(requestedPath, recoveryOwner_, &*loaded.workspace());
    manifestPath_ = requestedPath;
    reloadImpl(false, &loaded);
    return requestedWorkspaceId.has_value() && manifestPath_ == requestedPath &&
        store_.workspace() != nullptr &&
        store_.workspace()->id == *requestedWorkspaceId;
}

void ProjectController::resetProjectState(bool discardCurrentDraft)
{
    generationCancellation_.request_stop();
    ++generationRequest_;
    generationPending_ = false;
    generatingLoadedSnapshot_ = false;
    savedWorkbookJob_.clear();
    stabilityTimer_.stop();
    generatedFileRefreshTimer_.stop();
    pendingFiles_.clear();
    fileSnapshots_.clear();
    stabilityAttempts_ = 0;
    recoveryDraftTimer_.stop();
    if (discardCurrentDraft) discardCurrentEditBackup();
    recoveryFiles_.reset();
    recoveryOwner_.clear();
    verifiedWorkbooks_.clear();
    openingWorkbookSource_.reset();
    manifestPath_.clear();
    manifest_.reset();
    store_ = regmap::WorkspaceStore {};
    inspection_.clear();
    inspectionRevision_.reset();
    handbookBaseline_.clear();
    handbookBaselineRevision_.clear();
    handbookChanges_.clear();
    handbookChangesRevision_.reset();
    currentDiffSnapshot_.reset();
    savedDiffSnapshot_.reset();
    recoveryBaseWorkspace_.reset();
    recoveryBaseDigest_.clear();
    recoveryDraftDeferred_ = false;
    artifacts_.clear();
    ++artifactsRevision_;
    savedChanges_.clear();
    externalChanges_.clear();
    externalWorkspace_.reset();
    externalDiffSnapshot_.reset();
    externalManifestDigest_.clear();
    externalChangeGeneration_ = 0;
    rejectedExternalChangeIds_.clear();
    externalChangeStatus_.clear();
    loadDiagnostics_.clear();
    saveDiagnostics_.clear();
    generationDiagnostics_.clear();
    diagnostics_.clear();
    lastAcceptedModelWasValid_ = false;
    externalProjectChangePending_ = false;
    externalProjectReloadDeferred_ =
        false;
    acceptedManifestDigest_.clear();
    acceptedManifestDigestKnown_ =
        false;
}

QString ProjectController::adoptedRevision() const
{
    return acceptedManifestDigestKnown_ && !acceptedManifestDigest_.isEmpty()
        ? QStringLiteral("sha256:") + QString::fromLatin1(acceptedManifestDigest_.toHex())
        : QString{};
}

QString ProjectController::diskRevision() const
{
    if (manifestPath_.empty()) return {};
    const QByteArray digest = fileDigest(manifestPath_);
    return digest.isEmpty() ? QString{}
        : QStringLiteral("sha256:") + QString::fromLatin1(digest.toHex());
}

std::vector<regmap::ReferenceFinding> ProjectController::pendingReferenceChanges() const
{
    return recoveryBaseWorkspace_ && store_.workspace()
        ? regmap::checkReferenceChanges(*recoveryBaseWorkspace_,*store_.workspace())
        : std::vector<regmap::ReferenceFinding>{};
}

QString ProjectController::adoptDiskRevision(const QString& expectedRevision,
                                             const QString& selectedId,
                                             QString* failureReason)
{
    const auto fail = [failureReason](const char* code, const QString& message) {
        if (failureReason) *failureReason = message;
        return QString::fromLatin1(code);
    };
    if (isDirty())
        return fail("dirty", QStringLiteral("Save or resolve local Csrio edits before adopting disk data."));
    if (recoveryDraftAvailable())
        return fail("pending_conflict", QStringLiteral("Resolve the recovery draft in Csrio first."));
    if (expectedRevision.isEmpty() || diskRevision() != expectedRevision)
        return fail("revision_conflict", QStringLiteral("The disk revision does not match the expected revision."));
    const auto targetExists = [id = selectedId.toStdString()](const regmap::Workspace& model) {
        return id.empty() || model.id == id || regmap::findAddressSpace(model, id) ||
               regmap::findRegisterBlock(model, id) || regmap::findRegister(model, id) ||
               regmap::findField(model, id) || regmap::findEnumValue(model, id);
    };
    // A clean saved model and its diagnostics already describe these exact bytes.
    // Keep both digest checks: the file may change while the stable ID is located.
    if (const auto* current = store_.workspace(); current && manifest_ &&
        adoptedRevision() == expectedRevision && !containsErrors(loadDiagnostics_) &&
        !containsErrors(store_.diagnostics())) {
        if (!targetExists(*current))
            return fail("object_not_found", QStringLiteral("The stable ID does not exist in the requested disk revision."));
        if (diskRevision() != expectedRevision)
            return fail("revision_conflict", QStringLiteral("The project changed while its snapshot was loading."));
        return {};
    }
    auto loaded = regmap::loadProjectSnapshot(manifestPath_);
    if (!loaded.manifest() || !loaded.workspace() || containsErrors(loaded.loadDiagnostics()) ||
        containsErrors(loaded.modelDiagnostics()))
        return fail("invalid_project", QStringLiteral("The saved project cannot be adopted because it is invalid."));
    if (!targetExists(*loaded.workspace()))
        return fail("object_not_found", QStringLiteral("The stable ID does not exist in the requested disk revision."));
    if (QStringLiteral("sha256:") + QString::fromStdString(loaded.sourceSha256()) != expectedRevision ||
        diskRevision() != expectedRevision)
        return fail("revision_conflict", QStringLiteral("The project changed while its snapshot was loading."));
    if (adoptedRevision() != expectedRevision) {
        reloadImpl(false, &loaded, false);
    }
    return {};
}

void ProjectController::reload()
{
    reloadImpl(false);
}

void ProjectController::reloadImpl(
    bool automatic,
    regmap::ProjectLoadSnapshot* preloaded, bool writeOutputs)
{
    generationCancellation_.request_stop();
    if (manifestPath_.empty()) {
        return;
    }
    if (automatic && store_.dirty()) {
        emit syncStatusChanged(
            QStringLiteral("External project change detected; local Csrio edits are retained"));
        refreshWatchPaths();
        return;
    }

    emit syncStatusChanged(
        automatic ? QStringLiteral("Synchronizing saved project data...")
                  : QStringLiteral("Loading project..."));

    auto loaded =
        preloaded == nullptr
        ? regmap::loadProjectSnapshot(manifestPath_)
        : std::move(*preloaded);
    const QByteArray loadedDigest = QByteArray::fromHex(
        QByteArray::fromStdString(loaded.sourceSha256()));
    loadDiagnostics_ = loaded.loadDiagnostics();
    setProperty("projectFileReadCount", qulonglong(loaded.metrics().fileReads));
    setProperty("projectYamlParseCount", qulonglong(loaded.metrics().yamlParses));
    setProperty("projectValidationCount", qulonglong(loaded.metrics().modelValidations));
    saveDiagnostics_.clear();

    if (loaded.manifest().has_value() && loaded.workspace().has_value()) {
        const bool newReview = !workspace() || workspace()->id != loaded.workspace()->id;
        manifest_ = loaded.manifest();
        {
            const PhaseTimer timer(this, "phaseAdoptStoreMs");
            static_cast<void>(store_.resetLoadedProject(std::move(loaded)));
        }
        if (newReview) {
            verifiedWorkbooks_.clear();
            openingWorkbookSource_.reset();
            QFile pending(pendingWorkbookPath(manifestPath_));
            if (manifest_->targets.size() == 1 && !QFileInfo(pending).isSymLink() && pending.open(QIODevice::ReadOnly)) {
                const auto key = fromPath(manifest_->targets.front().path.resolved);
                const auto binding = workbookBinding(loadedDigest, key);
                const auto data = pending.read(256);
                if (data.startsWith(binding) && data.size() == binding.size() + 32 &&
                    data.last(32) == fileDigest(manifest_->targets.front().path.resolved))
                    verifiedWorkbooks_.insert(key, data.last(32));
            }
            handbookBaseline_ = currentInspection();
            handbookBaselineRevision_ = QStringLiteral("sha256:") + QString::fromLatin1(loadedDigest.toHex());
            handbookChanges_.clear();
            handbookChangesRevision_ = store_.revision();
        }
        clearExternalComparison();
        rebuildSavedChanges();
        recoveryBaseWorkspace_ =
            *store_.workspace();
        recoveryBaseDigest_.clear();
        acceptedManifestDigest_ =
            loadedDigest;
        acceptedManifestDigestKnown_ =
            true;
        setExternalProjectChangePending(
            manifestChangedOnDisk());
        if (externalProjectChangePending_) {
            refreshExternalChangesFromDisk();
        }
        lastAcceptedModelWasValid_ = true;
        resetExpectedArtifacts();
        generationDiagnostics_.clear();
        rebuildDiagnostics();
        generateImpl(true, writeOutputs, true);
        refreshWatchPaths();
        emit projectChanged();
        emit diagnosticsChanged();
        emit generationChanged();
        emit comparisonChanged();
        emit editStateChanged();

        if (externalProjectChangePending_) {
            emit syncStatusChanged(
                QStringLiteral(
                    "Project changed again while it was loading; "
                    "Csrio kept the loaded model and paused saving"));
        } else {
            emit syncStatusChanged(QStringLiteral("Project loaded from disk"));
        }
        return;
    }

    setExternalProjectChangePending(
        manifestChangedOnDisk());
    if (!lastAcceptedModelWasValid_) {
        manifest_ = loaded.manifest();
        store_ = regmap::WorkspaceStore {};
        inspection_.clear();
        inspectionRevision_.reset();
        currentDiffSnapshot_.reset();
        savedDiffSnapshot_.reset();
        emit projectChanged();
        emit editStateChanged();
    }
    rebuildDiagnostics();
    refreshWatchPaths();
    emit diagnosticsChanged();
    const auto firstError = std::ranges::find_if(
        loadDiagnostics_, [](const regmap::Diagnostic& diagnostic) {
            return diagnostic.severity ==
                regmap::DiagnosticSeverity::error;
        });
    const QString fileName =
        QFileInfo(fromPath(manifestPath_)).fileName();
    const QString detail = firstError == loadDiagnostics_.end()
        ? QString {}
        : QStringLiteral(": %1").arg(fromUtf8(firstError->message));
    emit syncStatusChanged(
        lastAcceptedModelWasValid_
            ? QStringLiteral("Synchronization rejected; retaining the last loadable model")
            : QStringLiteral("Could not open %1%2; no project loaded")
                  .arg(fileName, detail));
}

void ProjectController::save()
{
    if (!manifest_ || !store_.workspace()) {
        return;
    }
    if (containsErrors(loadDiagnostics_)) {
        rebuildDiagnostics();
        emit diagnosticsChanged();
        emit syncStatusChanged(
            QStringLiteral(
                "Save blocked by project migration errors; repair the reported source values first"));
        return;
    }
    if (manifestChangedOnDisk()) {
        setExternalProjectChangePending(
            true);
        emit syncStatusChanged(
            QStringLiteral(
                "Save paused: the project changed on disk after it was loaded; "
                "no file was overwritten"));
        emit externalProjectSaveConflict();
        return;
    }
    setExternalProjectChangePending(
        false);
    persistProject();
}

void ProjectController::finishPendingWorkbookSave()
{
    if (auto* job = savedWorkbookJob_.data()) {
        job->waitForFinished();
        // Deliver the completed workbook to its writer before closing or replacing the project.
        QCoreApplication::sendPostedEvents(job, QEvent::FutureCallOut);
    }
}

void ProjectController::saveOverExternalProjectChange(const QString& confirmedRevision)
{
    if (!manifest_ || !store_.workspace() || !hasExternalProjectChange()) return;
    const auto current = fileDigest(manifestPath_);
    if (current.isEmpty() || confirmedRevision != QStringLiteral("sha256:") + QString::fromLatin1(current.toHex())) {
        refreshExternalChangesFromDisk();
        emit syncStatusChanged(QStringLiteral("Disk revision changed during confirmation. Both versions were kept."));
        return;
    }
    acceptedManifestDigest_ = current;
    acceptedManifestDigestKnown_ =
        true;
    setExternalProjectChangePending(
        false);
    save();
}

void ProjectController::undo()
{
    if (store_.undo()) {
        notifyModelEdited();
    }
}

void ProjectController::redo()
{
    if (store_.redo()) {
        notifyModelEdited();
    }
}

void ProjectController::persistProject()
{
    const PhaseTimer phaseTimer(this, "phaseSyncPersistMs");
    if (!manifest_ || !store_.workspace()) {
        return;
    }
    if (containsErrors(loadDiagnostics_) || containsErrors(store_.diagnostics())) {
        rebuildDiagnostics();
        emit diagnosticsChanged();
        emit syncStatusChanged(
            containsErrors(loadDiagnostics_)
                ? QStringLiteral("Save blocked by project migration errors; repair the reported source values first")
                : QStringLiteral("Save blocked by model validation errors; Csrio edits remain unsaved"));
        return;
    }
    if (manifestChangedOnDisk()) {
        setExternalProjectChangePending(
            true);
        rebuildDiagnostics();
        emit diagnosticsChanged();
        emit syncStatusChanged(
            QStringLiteral(
                "Save paused: the project changed on disk during save; "
                "Csrio edits and the external file were both retained"));
        return;
    }

    if (!watcher_.files().isEmpty()) {
        watcher_.removePaths(watcher_.files());
    }
    if (!watcher_.directories().isEmpty()) {
        watcher_.removePaths(watcher_.directories());
    }
    saveDiagnostics_.clear();
    {
        const PhaseTimer timer(this, "phaseSyncSaveProjectMs");
        appendDiagnostics(
            saveDiagnostics_, regmap::saveProjectFile(*manifest_, *store_.workspace(),
                acceptedManifestDigestKnown_ ? acceptedManifestDigest_.toHex().toStdString() : std::string{}));
    }
    if (containsErrors(saveDiagnostics_)) {
        rebuildDiagnostics();
        refreshWatchPaths();
        emit diagnosticsChanged();
        emit syncStatusChanged(QStringLiteral("Project save failed; see Problems for details"));
        return;
    }

    store_.markSaved();
    finishProjectSave();
}

void ProjectController::finishProjectSave()
{
    const auto digest = fileDigest(manifestPath_);
    if (!acceptedManifestDigestKnown_ || acceptedManifestDigest_ != digest) {
        resetExpectedArtifacts();
    }
    acceptedManifestDigest_ = digest;
    acceptedManifestDigestKnown_ = true;
    setExternalProjectChangePending(false);
    clearExternalComparison();
    rebuildSavedChanges();
    recoveryBaseWorkspace_ =
        *store_.workspace();
    recoveryBaseDigest_.clear();
    discardCurrentEditBackup();
    loadDiagnostics_.clear();
    generationDiagnostics_.clear();
    if (manifest_->targets.size() == 1) {
        const auto key = fromPath(manifest_->targets.front().path.resolved);
        rememberPendingWorkbook(manifestPath_, acceptedManifestDigest_, key, verifiedWorkbooks_.value(key));
    }
    generateImpl(true);
    emit syncStatusChanged(QStringLiteral("Project saved; generating XLSX"));
    rebuildDiagnostics();
    refreshWatchPaths();
    emit projectChanged();
    emit diagnosticsChanged();
    emit editStateChanged();
    emit comparisonChanged();
}

void ProjectController::resetExpectedArtifacts()
{
    artifacts_.clear();
    for (const auto& target : manifest_->targets)
        artifacts_.push_back({target.kind, target.path.resolved, {}});
    ++artifactsRevision_;
}

bool ProjectController::manifestChangedOnDisk() const
{
    if (manifestPath_.empty() ||
        !acceptedManifestDigestKnown_) {
        return false;
    }
    return fileDigest(manifestPath_) !=
        acceptedManifestDigest_;
}

void ProjectController::setExternalProjectChangePending(
    bool pending)
{
    if (externalProjectChangePending_ ==
        pending) {
        return;
    }
    externalProjectChangePending_ =
        pending;
    if (!pending) {
        externalProjectReloadDeferred_ =
            false;
    }
    emit externalProjectChangeChanged();
}

void ProjectController::generateNow()
{
    if (isDirty()) save();
    else generateImpl(false);
}

ProjectController::~ProjectController()
{
    generationCancellation_.request_stop();
}

void ProjectController::generateImpl(bool automatic, bool writeOutputs, bool loadingSnapshot)
{
    const PhaseTimer phaseTimer(this, "phaseSyncGenerateMs");
    if (!manifest_ || !store_.workspace() || hasProjectErrors()) {
        if (!automatic) {
            emit syncStatusChanged(QStringLiteral("XLSX generation blocked by project errors"));
        }
        return;
    }

    if (!automatic) {
        emit syncStatusChanged(QStringLiteral("Generating read-only artifacts..."));
    }
    generationCancellation_.request_stop();
    generationCancellation_ = std::stop_source{};
    const auto cancellation = generationCancellation_.get_token();
    const auto request = ++generationRequest_;
    const auto revision = store_.revision();
    const auto path = manifestPath_;
    const auto digest = acceptedManifestDigest_;
    generationPending_ = true;
    generatingLoadedSnapshot_ = loadingSnapshot;
    auto source = std::make_shared<const WorkbookSource>(*store_.workspace(), *manifest_);
    if (loadingSnapshot && !openingWorkbookSource_ && verifiedWorkbooks_.isEmpty() &&
        std::ranges::any_of(manifest_->targets, [](const auto& target) {
            return QFileInfo(fromPath(target.path.resolved)).isFile();
        })) {
        openingWorkbookSource_ = source;
    }
    auto* watcher = new QFutureWatcher<WorkbookRender>(this);
    if (writeOutputs && !loadingSnapshot) savedWorkbookJob_ = watcher;
    connect(watcher, &QFutureWatcher<WorkbookRender>::finished, this,
        [this, watcher, request, revision, path, digest, cancellation, automatic, writeOutputs, loadingSnapshot] {
            if (savedWorkbookJob_ == watcher) savedWorkbookJob_.clear();
            watcher->deleteLater();
            if (request != generationRequest_) return;
            generationPending_ = false;
            generatingLoadedSnapshot_ = false;
            if (cancellation.stop_requested() || (!loadingSnapshot && revision != store_.revision()) || path != manifestPath_ ||
                digest != acceptedManifestDigest_ || manifestChangedOnDisk()) {
                const QPointer<ProjectController> guard(this);
                emit generationChanged();
                if (!guard) return;
                if (!automatic && !store_.dirty()) emit syncStatusChanged(QStringLiteral("Generation discarded: project changed; retry generation"));
                return;
            }
            auto render = watcher->result();
            auto& generation = render.generation;
            artifacts_ = std::move(generation.artifacts);
            ++artifactsRevision_;
            generationDiagnostics_ = std::move(generation.diagnostics);
            if (!containsErrors(generationDiagnostics_)) {
                openingWorkbookSource_.reset();
                verifiedWorkbooks_ = std::move(render.verified);
                for (const auto& artifact : artifacts_) {
                    const QString key = fromPath(artifact.path);
                    // Opening a project does not imply ownership of its configured output path.
                    const auto known = verifiedWorkbooks_.value(key);
                    auto status = regmap::inspectGeneratedArtifact(artifact);
                    if (writeOutputs && !status.synchronized()) {
                        const auto existing = known.isEmpty() ? QByteArray{} : fileDigest(artifact.path);
                        const bool update = !existing.isEmpty() && (!automatic || existing == known);
                        (void)regmap::writeGeneratedArtifact(artifact, generationDiagnostics_, {},
                            update ? regmap::ArtifactWriteMode::update : regmap::ArtifactWriteMode::createOnly,
                            update ? existing.toHex().toStdString() : std::string{});
                        status = regmap::inspectGeneratedArtifact(artifact);
                    }
                    if (status.synchronized()) {
                        QFile pending(pendingWorkbookPath(path));
                        if (!known.isEmpty() && pending.open(QIODevice::ReadOnly) &&
                            pending.read(256) == workbookBinding(digest, key) + known) pending.remove();
                        verifiedWorkbooks_.insert(key, workbookDigest(artifact));
                    }
                }
            }
            refreshWatchPaths();
            rebuildDiagnostics();
            const QPointer<ProjectController> guard(this);
            emit generationChanged();
            if (!guard) return;
            emit diagnosticsChanged();
            if (!guard) return;
            if (containsErrors(generationDiagnostics_))
                emit syncStatusChanged(QStringLiteral(
                    "Project saved on disk. XLSX generation failed. Review Results > Generated before using Retry outputs."));
            else if (!loadingSnapshot && (!automatic || writeOutputs))
                emit syncStatusChanged(QStringLiteral("Generated %1 read-only artifact(s)").arg(artifacts_.size()));
        });
    watcher->setFuture(QtConcurrent::run([source, opening = openingWorkbookSource_,
                                         known = verifiedWorkbooks_, cancellation] {
        WorkbookRender result{regmap::generateArtifacts(source->workspace, source->manifest, {}, cancellation), known};
        if (!opening || opening == source || result.generation.hasErrors() || cancellation.stop_requested())
            return result;
        // If a save or reload interrupted the opening render, verify the original
        // bytes against that exact snapshot before replacing an existing workbook.
        for (const auto& artifact : result.generation.artifacts) {
            const auto key = fromPath(artifact.path);
            if (!QFileInfo(key).isFile() || regmap::inspectGeneratedArtifact(artifact).synchronized()) continue;
            const auto previous = regmap::generateArtifacts(opening->workspace, opening->manifest, {}, cancellation);
            if (previous.hasErrors() || previous.artifacts.size() != 1) continue;
            const auto& original = previous.artifacts.front();
            if (original.path == artifact.path && regmap::inspectGeneratedArtifact(original).synchronized())
                result.verified.insert(key, workbookDigest(original));
        }
        return result;
    }));
}

void ProjectController::rebuildDiagnostics()
{
    diagnostics_ = loadDiagnostics_;
    diagnostics_.insert(
        diagnostics_.end(), saveDiagnostics_.begin(), saveDiagnostics_.end());
    diagnostics_.insert(
        diagnostics_.end(), store_.diagnostics().begin(), store_.diagnostics().end());
    diagnostics_.insert(
        diagnostics_.end(), generationDiagnostics_.begin(), generationDiagnostics_.end());
}

void ProjectController::refreshWatchPaths()
{
    QStringList files;
    QStringList directories;
    if (!manifestPath_.empty()) {
        const QString projectFile =
            fromPath(manifestPath_);
        const QFileInfo information(
            projectFile);
        if (information.exists()) {
            files.push_back(
                projectFile);
        }
        const QString directory =
            information.absolutePath();
        if (QFileInfo(directory).isDir()) {
            directories.push_back(
                directory);
        }
    }
    for (const auto& artifact : artifacts_) {
        const QString outputFile = fromPath(artifact.path);
        const QFileInfo information(outputFile);
        if (information.exists() && !files.contains(outputFile)) {
            files.push_back(outputFile);
        }
        const QString directory = information.absolutePath();
        if (QFileInfo(directory).isDir() &&
            !directories.contains(directory)) {
            directories.push_back(directory);
        }
    }
    // Adding generated files must not tear down source watches and lose queued
    // native file notifications while background rendering finishes.
    const QStringList wanted = files + directories;
    const QStringList current = watcher_.files() + watcher_.directories();
    QStringList removed, added;
    for (const auto& path : current)
        if (!wanted.contains(path)) removed.push_back(path);
    for (const auto& path : wanted)
        if (!current.contains(path)) added.push_back(path);
    if (!removed.isEmpty()) watcher_.removePaths(removed);
    if (!added.isEmpty()) watcher_.addPaths(added);
}

const regmap::ui::WorkspaceInspection& ProjectController::currentInspection() const
{
    if (inspectionRevision_ != store_.revision()) {
        inspection_ = workspace() ? regmap::ui::inspectWorkspace(*workspace()) : regmap::ui::WorkspaceInspection{};
        inspectionRevision_ = store_.revision();
    }
    return inspection_;
}

QString ProjectController::handbookBaselineLabel() const
{
    if (handbookBaseline_.isEmpty()) return {};
    return handbookBaselineRevision_.isEmpty() ? QStringLiteral("Initial untitled draft")
        : QStringLiteral("Project at open · %1").arg(handbookBaselineRevision_);
}

const std::vector<HandbookChange>& ProjectController::handbookChanges() const
{
    if (handbookChangesRevision_ != store_.revision()) {
        handbookChanges_ = workspace()
            ? regmap::ui::inspectHandbookChanges(handbookBaseline_, currentInspection())
            : std::vector<HandbookChange>{};
        handbookChangesRevision_ = store_.revision();
    }
    return handbookChanges_;
}

const regmap::WorkspaceDiffSnapshot& ProjectController::currentDiffSnapshot()
{
    if (!currentDiffSnapshot_ || currentDiffRevision_ != store_.revision()) {
        currentDiffSnapshot_.emplace(*store_.workspace());
        currentDiffRevision_ = store_.revision();
        setProperty("diffSnapshotBuildCount", qulonglong(++diffSnapshotBuildCount_));
    }
    return *currentDiffSnapshot_;
}

void ProjectController::notifyModelEdited()
{
    // The initial workbook belongs to the saved disk revision, independently of local edits.
    if (!generatingLoadedSnapshot_) generationCancellation_.request_stop();
    rebuildSavedChanges();
    rebuildExternalChanges();
    if (store_.dirty() && manifest_) {
        if (!recoveryDraftDeferred_) recoveryDraftTimer_.start();
    } else {
        discardCurrentEditBackup();
    }

    rebuildDiagnostics();
    emit projectChanged();
    emit diagnosticsChanged();
    emit generationChanged();
    emit editStateChanged();
    emit comparisonChanged();
    if (isUntitled()) {
        emit syncStatusChanged(store_.dirty()
            ? QStringLiteral("Unsaved draft · Ctrl+S to create the project")
            : QStringLiteral("Untitled register map"));
    } else if (!store_.dirty()) {
        if (containsErrors(generationDiagnostics_)) {
            emit syncStatusChanged(
                QStringLiteral(
                    "Saved model restored; one or more read-only outputs "
                    "remain failed"));
        } else {
            bool outputsCurrent = manifest_ && !generationPending_ && artifacts_.size() == manifest_->targets.size();
            for (std::size_t index = 0; outputsCurrent && index < artifacts_.size(); ++index) {
                outputsCurrent = generatedArtifactIsCurrent(index);
            }
            emit syncStatusChanged(
                outputsCurrent
                    ? QStringLiteral(
                          "Saved model restored; read-only outputs are current")
                    : QStringLiteral(
                          "Saved model restored; one or more read-only "
                          "outputs need regeneration"));
        }
    } else {
        emit syncStatusChanged(
            hasProjectErrors()
                ? QStringLiteral(
                      "Model edited; resolve validation errors")
                : QStringLiteral(
                      "Model edited; save to update the XLSX workbook"));
    }
}

void ProjectController::rebuildSavedChanges()
{
    const auto* saved = store_.savedWorkspace();
    const auto* current = store_.workspace();
    if (saved == nullptr || current == nullptr) {
        savedChanges_.clear();
        return;
    }
    if (!savedDiffSnapshot_ || savedDiffRevision_ != store_.savedRevision()) {
        savedDiffSnapshot_.emplace(*saved);
        savedDiffRevision_ = store_.savedRevision();
        setProperty("diffSnapshotBuildCount", qulonglong(++diffSnapshotBuildCount_));
    }
    savedChanges_ = regmap::diffWorkspaces(*savedDiffSnapshot_, currentDiffSnapshot());
}

void ProjectController::rebuildExternalChanges()
{
    const auto* current = store_.workspace();
    if (current == nullptr || !externalWorkspace_.has_value() ||
        externalWorkspace_->id != current->id) {
        externalChanges_.clear();
        return;
    }
    if (!externalDiffSnapshot_) {
        externalDiffSnapshot_.emplace(*externalWorkspace_);
        setProperty("diffSnapshotBuildCount", qulonglong(++diffSnapshotBuildCount_));
    }
    externalChanges_ = regmap::diffWorkspaces(currentDiffSnapshot(), *externalDiffSnapshot_);
    std::erase_if(
        externalChanges_,
        [this](const regmap::ModelChange& change) {
            return rejectedExternalChangeIds_.contains(change.stableId);
        });
    const QString revision = QString::fromLatin1(
        externalManifestDigest_.toHex().left(10));
    if (externalChanges_.empty() && !rejectedExternalChangeIds_.empty()) {
        externalChangeStatus_ = QStringLiteral(
            "All observed external changes are rejected for disk revision %1; Save remains paused")
            .arg(revision);
    } else if (externalChanges_.empty()) {
        externalChangeStatus_ = QStringLiteral(
            "Csrio matches disk revision %1; Save or Reload completes the reconciliation")
            .arg(revision);
    } else {
        externalChangeStatus_ = QStringLiteral(
            "%1 external change(s) pending for disk revision %2; %3 rejected")
            .arg(externalChanges_.size())
            .arg(revision)
            .arg(rejectedExternalChangeIds_.size());
    }
}

void ProjectController::clearExternalComparison()
{
    externalChanges_.clear();
    externalWorkspace_.reset();
    externalDiffSnapshot_.reset();
    externalManifestDigest_.clear();
    rejectedExternalChangeIds_.clear();
    externalChangeStatus_.clear();
}

void ProjectController::refreshExternalChangesFromDisk()
{
    const auto* current = store_.workspace();
    if (current == nullptr || manifestPath_.empty()) {
        clearExternalComparison();
        emit comparisonChanged();
        return;
    }
    const QByteArray digest = fileDigest(manifestPath_);
    if (digest != externalManifestDigest_) {
        externalManifestDigest_ = digest;
        ++externalChangeGeneration_;
        rejectedExternalChangeIds_.clear();
    }
    const auto loaded = regmap::openProject(manifestPath_);
    if (loaded.workspace.has_value() &&
        loaded.workspace->id == current->id) {
        externalWorkspace_ = *loaded.workspace;
        externalDiffSnapshot_.reset();
        rebuildExternalChanges();
    } else {
        externalWorkspace_.reset();
        externalDiffSnapshot_.reset();
        externalChanges_.clear();
        externalChangeStatus_ = QStringLiteral(
            "The observed external project revision is invalid; Accept and Reject are unavailable");
    }
    emit comparisonChanged();
    emit externalProjectChangeChanged();
}

std::optional<regmap::Workspace>
ProjectController::loadRecoveryDraftBase() const
{
    if (!recoveryFiles_) return std::nullopt;
    const auto& draftPath = recoveryFiles_->draft;
    const auto& basePath = recoveryFiles_->base;
    QFile metadataFile(fromPath(recoveryFiles_->metadata));
    if (!metadataFile.open(
            QIODevice::ReadOnly)) {
        return std::nullopt;
    }
    QJsonParseError parseError;
    const QJsonDocument document =
        QJsonDocument::fromJson(
            metadataFile.readAll(),
            &parseError);
    if (parseError.error !=
            QJsonParseError::NoError ||
        !document.isObject()) {
        return std::nullopt;
    }
    const QJsonObject metadata =
        document.object();
    const QString expectedBase =
        metadata.value(
                    QStringLiteral(
                        "base_sha256"))
            .toString();
    const QString expectedDraft =
        metadata.value(
                    QStringLiteral(
                        "draft_sha256"))
            .toString();
    if (metadata.value(
                    QStringLiteral(
                        "format_version"))
                .toInt() != 1 ||
        expectedBase.size() != 64 ||
        expectedDraft.size() != 64 ||
        expectedBase !=
            QString::fromLatin1(
                fileDigest(
                    basePath)
                    .toHex()) ||
        expectedDraft !=
            QString::fromLatin1(
                fileDigest(
                    draftPath)
                    .toHex())) {
        return std::nullopt;
    }
    auto loaded =
        regmap::loadSyncBaseline(
            basePath);
    if (!loaded.workspace ||
        containsErrors(
            loaded.diagnostics) ||
        metadata.value(
                    QStringLiteral(
                        "workspace_id"))
                .toString()
                .toUtf8()
                .toStdString() !=
            loaded.workspace->id) {
        return std::nullopt;
    }
    return std::move(
        loaded.workspace);
}

void ProjectController::onWatchedFileChanged(const QString& path)
{
    const bool generatedOutput =
        std::ranges::any_of(
            artifacts_, [&](const regmap::GeneratedArtifact& artifact) {
                return fromPath(artifact.path) == path;
            });
    if (generatedOutput) {
        generatedFileRefreshTimer_.start();
        return;
    }
    generationCancellation_.request_stop();
    pendingFiles_.insert(path);
    fileSnapshots_.remove(path);
    stabilityAttempts_ = 0;
    emit syncStatusChanged(
        path ==
                fromPath(
                    manifestPath_)
            ? QStringLiteral(
                  "Waiting for the externally saved project to become stable...")
            : QStringLiteral(
                  "Waiting for the saved editable file to become stable..."));
    stabilityTimer_.start();
}

void ProjectController::onWatchedDirectoryChanged(
    const QString&)
{
    if (manifestChangedOnDisk()) {
        const QString projectFile =
            fromPath(
                manifestPath_);
        pendingFiles_.insert(
            projectFile);
        fileSnapshots_.remove(
            projectFile);
        stabilityAttempts_ = 0;
        stabilityTimer_.start();
    }
    if (!artifacts_.empty()) {
        generatedFileRefreshTimer_.start();
    }
}

void ProjectController::refreshGeneratedFileState()
{
    refreshWatchPaths();
    std::size_t changedCount = 0;
    GeneratedStateSnapshot snapshot{artifactsRevision_, {}};
    snapshot.states.reserve(artifacts_.size());
    for (std::size_t index = 0;
         index < artifacts_.size(); ++index) {
        const auto state = inspectArtifact(index);
        snapshot.states.push_back(state);
        if (state == ArtifactState::unverified) {
            ++changedCount;
        }
    }
    // Reuse this inspection only while notifying views, never across file events.
    const QPointer<ProjectController> guard(this);
    auto previousSnapshot = std::exchange(generatedStateSnapshot_, std::move(snapshot));
    emit generationChanged();
    if (!guard) return;
    generatedStateSnapshot_ = std::move(previousSnapshot);
    if (changedCount == 0) {
        return;
    }
    emit syncStatusChanged(
        store_.dirty()
            ? QStringLiteral(
                  "Output changed outside Csrio. Save the project first. If the output is still out of date, "
                  "review Results > Generated before using Retry outputs.")
            : QStringLiteral(
                  "Output changed outside Csrio. Review Results > Generated before using Retry outputs."));
}

void ProjectController::checkPendingFiles()
{
    bool stable = true;
    for (const QString& path : std::as_const(pendingFiles_)) {
        const QFileInfo information(path);
        if (!information.exists() || !information.isFile()) {
            stable = false;
            continue;
        }

        const auto signature = std::pair {information.size(), information.lastModified()};
        const auto iterator = fileSnapshots_.constFind(path);
        if (iterator == fileSnapshots_.constEnd() || iterator.value() != signature) {
            fileSnapshots_.insert(path, signature);
            stable = false;
        }
    }

    ++stabilityAttempts_;
    if (!stable && stabilityAttempts_ < 12) {
        stabilityTimer_.start();
        return;
    }

    const QSet<QString> changedPaths = pendingFiles_;
    pendingFiles_.clear();
    fileSnapshots_.clear();
    stabilityAttempts_ = 0;

    const QString projectFile =
        fromPath(
            manifestPath_);
    if (!projectFile.isEmpty() &&
        changedPaths.contains(
            projectFile)) {
        if (!manifestChangedOnDisk()) {
            setExternalProjectChangePending(
                false);
            clearExternalComparison();
            emit comparisonChanged();
            refreshWatchPaths();
        } else {
            setExternalProjectChangePending(
                true);
            refreshExternalChangesFromDisk();
            refreshWatchPaths();
            emit syncStatusChanged(
                store_.dirty()
                    ? QStringLiteral(
                          "Project changed on disk; unsaved Csrio edits were retained and per-change decisions are available")
                    : externalProjectReloadDeferred_
                    ? QStringLiteral(
                          "Project changed on disk; the active Csrio editor was retained and per-change decisions are available")
                    : QStringLiteral(
                          "Project changed on disk; review and Accept or Reject each Disk / CLI change"));
        }
        return;
    }

}
