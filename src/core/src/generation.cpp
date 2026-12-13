#include "regmap/core/generation.hpp"

#include "regmap/core/xlsx_export.hpp"

#include "path_identity.hpp"
#include "atomic_file_writer.hpp"

#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QString>

#include <algorithm>
#include <chrono>
#include <iterator>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace regmap {
namespace {

constexpr std::string_view writeFailureCode = "RM4000";
constexpr std::string_view pathCollisionCode = "RM4001";
constexpr std::string_view invalidOutputOptionCode = "RM4003";
constexpr auto writePermissions = QFileDevice::WriteOwner | QFileDevice::WriteUser |
    QFileDevice::WriteGroup | QFileDevice::WriteOther;

[[nodiscard]] std::string outputWriteFailureMessage(const GeneratedArtifact& artifact,
                                                    std::string_view operation,
                                                    const QString& error)
{
    std::string message = "Cannot " + std::string(operation) + " generated output '" +
                          detail::genericPathUtf8(artifact.path) + "'";
    if (!error.isEmpty()) {
        message += ": " + error.toUtf8().toStdString();
    }
    message += '.';
    if (artifact.kind == GenerationTargetKind::xlsx) {
        message +=
            " The XLSX file may be open in Excel; close it and generate again.";
    }
    return message;
}

[[nodiscard]] std::string option(const GenerationTargetConfig& target, std::string_view name,
                                 std::string fallback)
{
    const auto iterator = target.options.find(name);
    return iterator == target.options.end() ? std::move(fallback) : iterator->second;
}

void addDiagnostic(std::vector<Diagnostic>& diagnostics, std::string_view code, std::string message,
                   const ObjectId& objectId, SourceLocation source)
{
    Diagnostic diagnostic;
    diagnostic.code = code;
    diagnostic.message = std::move(message);
    diagnostic.objectId = objectId;
    diagnostic.source = std::move(source);
    diagnostics.push_back(std::move(diagnostic));
}

[[nodiscard]] QString fromPath(const std::filesystem::path& value)
{
    return QString::fromStdWString(value.wstring());
}

} // namespace

namespace {
struct ArtifactTiming {
    const GenerationObserver& observer;
    const GeneratedArtifact& artifact;
    const std::vector<Diagnostic>& diagnostics;
    std::size_t diagnosticStart;
    std::optional<std::uint64_t> payloadBytes;
    std::string stage;
    std::chrono::steady_clock::time_point start;
    ArtifactTiming(const GenerationObserver& callback, const GeneratedArtifact& value,
                   const std::vector<Diagnostic>& errors, std::string name)
        : observer(callback), artifact(value), diagnostics(errors), diagnosticStart(errors.size()),
          stage(std::move(name)), start(callback ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{}) {}
    ~ArtifactTiming() {
        if (!observer) return;
        bool ok = true;
        for (std::size_t i = diagnosticStart; i < diagnostics.size(); ++i)
            if (diagnostics[i].severity == DiagnosticSeverity::error) ok = false;
        observer(stage, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count(),
                 payloadBytes.value_or(artifact.binaryContent.size()), ok);
    }
};
} // namespace

bool GenerationResult::hasErrors() const noexcept
{
    return std::ranges::any_of(diagnostics, [](const Diagnostic& diagnostic) {
        return diagnostic.severity == DiagnosticSeverity::error;
    });
}

GenerationResult generateArtifacts(const Workspace& workspace, const ProjectManifest& manifest,
                                   const GenerationObserver& observer, std::stop_token cancellation)
{
    GenerationResult result;
    std::set<detail::PathIdentity> paths;
    for (const auto& target : manifest.targets) {
        if (cancellation.stop_requested()) {
            addDiagnostic(result.diagnostics, "RM4100", "Generation cancelled; no outputs were written.", {}, {});
            break;
        }
        GeneratedArtifact artifact;
        artifact.kind = target.kind;
        artifact.path = target.path.resolved;
        ArtifactTiming timing(observer, artifact, result.diagnostics, "generate." + std::string(toString(target.kind)));
        if (const auto mode = target.options.find("enum_tables");
            mode != target.options.end() && mode->second != "full" && mode->second != "consecutive") {
            SourceLocation source; source.workbook = manifest.manifestPath;
            addDiagnostic(result.diagnostics, invalidOutputOptionCode,
                "enum_tables must be full or consecutive.", {}, std::move(source));
            continue;
        }
        if (!paths.insert(detail::pathIdentity(target.path.resolved)).second) {
            SourceLocation source;
            source.workbook = manifest.manifestPath;
            addDiagnostic(result.diagnostics, pathCollisionCode,
                          "Multiple generation targets resolve to '" + detail::genericPathUtf8(target.path.resolved) + "'.", {},
                          std::move(source));
            continue;
        }
        if (detail::samePathIdentity(target.path.resolved, manifest.manifestPath)) {
            SourceLocation source;
            source.workbook = manifest.manifestPath;
            addDiagnostic(result.diagnostics, pathCollisionCode,
                          "Generated output would overwrite a project source file: '" +
                              detail::genericPathUtf8(target.path.resolved) + "'.",
                          {}, std::move(source));
            continue;
        }
        auto workbook = exportReadOnlyWorkbook(workspace, option(target, "enum_tables", "full") == "consecutive", cancellation);
        artifact.binaryContent = std::move(workbook.bytes);
        for (auto& diagnostic : workbook.diagnostics) {
            if (diagnostic.source.workbook.empty()) diagnostic.source.workbook = artifact.path;
        }
        std::move(workbook.diagnostics.begin(), workbook.diagnostics.end(), std::back_inserter(result.diagnostics));
        timing.payloadBytes = artifact.binaryContent.size();
        result.artifacts.push_back(std::move(artifact));
    }
    return result;
}

GeneratedArtifactInspection inspectGeneratedArtifact(
    const GeneratedArtifact& artifact)
{
    GeneratedArtifactInspection result;
    const QString path = fromPath(artifact.path);
    const QFileInfo information(path);
    if (!information.exists()) {
        return result;
    }
    result.readOnly = !(information.permissions() & writePermissions);
    if (!information.isFile()) {
        result.state = GeneratedArtifactState::unreadable;
        return result;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        result.state = GeneratedArtifactState::unreadable;
        return result;
    }
    // A declared XLSX target without rendered bytes has no content to verify yet.
    if (artifact.binaryContent.empty() || file.size() != static_cast<qint64>(artifact.binaryContent.size())) {
        result.state = GeneratedArtifactState::modified;
        return result;
    }
    const auto expected = QByteArray::fromRawData(reinterpret_cast<const char*>(artifact.binaryContent.data()),
                                                  static_cast<qsizetype>(artifact.binaryContent.size()));
    result.state =
        file.readAll() == expected
            ? GeneratedArtifactState::current
            : GeneratedArtifactState::modified;
    return result;
}

ArtifactWriteOutcome writeGeneratedArtifact(const GeneratedArtifact& artifact,
                                           std::vector<Diagnostic>& diagnostics,
                                           const GenerationObserver& observer, ArtifactWriteMode mode,
                                           const std::string& expectedSha256)
{
    ArtifactWriteOutcome outcome;
    const QString path = fromPath(artifact.path);
    const std::string target(toString(artifact.kind));
    const auto fail = [&](std::string message) {
        SourceLocation source;
        source.workbook = artifact.path;
        addDiagnostic(diagnostics, writeFailureCode, std::move(message), {}, std::move(source));
    };
    {
        ArtifactTiming timing(observer, artifact, diagnostics, "write." + target);
        timing.payloadBytes = 0;
        const QFileInfo information(path);
        if (mode == ArtifactWriteMode::createOnly && (information.exists() || information.isSymLink())) {
            fail("The existing workbook may belong to another project: '" + path.toStdString() +
                 "'. Move it to a safe location or change the output path before retrying.");
            return outcome;
        }
        if (!QDir().mkpath(information.absolutePath())) {
            fail("Cannot create output directory for '" + path.toStdString() + "'.");
            return outcome;
        }
        const auto inspection = inspectGeneratedArtifact(artifact);
        if (inspection.synchronized()) return outcome;
        if (information.exists() && !information.isFile()) {
            fail("The generated output path is not a file: '" + path.toStdString() + "'.");
            return outcome;
        }
        if (!inspection.contentCurrent()) {
            const detail::AtomicFileWriter writer(path, QByteArray::fromStdString(expectedSha256));
            if (mode == ArtifactWriteMode::createOnly && writer.destinationExisted()) {
                fail("Another file appeared at the workbook path: '" + path.toStdString() + "'.");
                return outcome;
            }
            const auto originalPermissions = information.permissions();
            const bool unlocked = information.exists() && inspection.readOnly &&
                writer.destinationUnchanged() && QFile::setPermissions(path, originalPermissions | QFileDevice::WriteOwner);
            const auto bytes = QByteArray::fromRawData(reinterpret_cast<const char*>(artifact.binaryContent.data()),
                                                       static_cast<qsizetype>(artifact.binaryContent.size()));
            const auto write = writer.write(bytes, QIODevice::WriteOnly);
            if (!write.committed) {
                const std::string_view operation(write.operation);
                fail(outputWriteFailureMessage(artifact, operation == "commit" || operation == "changed"
                    ? "replace" : operation, write.errorText));
                diagnostics.back().fileError = write.fileError;
                if (unlocked && writer.destinationUnchanged() && !QFile::setPermissions(path, originalPermissions)) {
                    outcome.permissionsChanged = true;
                    fail("Could not restore the original permissions of '" + path.toStdString() + "'.");
                }
                return outcome;
            }
            outcome.written = true;
            timing.payloadBytes = artifact.binaryContent.size();
        }
    }

    ArtifactTiming timing(observer, artifact, diagnostics, "permissions." + target);
    timing.payloadBytes = 0;
    const QFileInfo output(path);
    if (output.isFile() && !(output.permissions() & writePermissions)) return outcome;
    if (QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::ReadGroup | QFileDevice::ReadOther)) {
        outcome.permissionsChanged = true;
    } else {
        const std::string state = outcome.written ? "was written" : "is current";
        fail("Generated output " + state + ", but could not be marked read-only: '" + path.toStdString() + "'.");
    }
    return outcome;
}

std::vector<Diagnostic> writeGeneratedArtifacts(const std::vector<GeneratedArtifact>& artifacts,
                                               const GenerationObserver& observer)
{
    std::vector<Diagnostic> diagnostics;
    for (const auto& artifact : artifacts)
        (void)writeGeneratedArtifact(artifact, diagnostics, observer);
    return diagnostics;
}

} // namespace regmap
