#pragma once

#include "regmap/core/diagnostic.hpp"
#include "regmap/core/manifest.hpp"
#include "regmap/core/model.hpp"

#include <filesystem>
#include <functional>
#include <string_view>
#include <cstdint>
#include <string>
#include <vector>
#include <stop_token>

namespace regmap {

using GenerationObserver = std::function<void(std::string_view stage, double milliseconds, std::uint64_t bytes, bool ok)>;

struct GeneratedArtifact {
    GenerationTargetKind kind {GenerationTargetKind::xlsx};
    std::filesystem::path path;
    std::vector<std::uint8_t> binaryContent;
};

struct GenerationResult {
    std::vector<GeneratedArtifact> artifacts;
    std::vector<Diagnostic> diagnostics;

    [[nodiscard]] bool hasErrors() const noexcept;
};

enum class GeneratedArtifactState {
    current,
    missing,
    modified,
    unreadable,
};

struct GeneratedArtifactInspection {
    GeneratedArtifactState state {GeneratedArtifactState::missing};
    bool readOnly {false};

    [[nodiscard]] bool contentCurrent() const noexcept
    {
        return state == GeneratedArtifactState::current;
    }

    [[nodiscard]] bool synchronized() const noexcept
    {
        return contentCurrent() && readOnly;
    }
};

[[nodiscard]] GenerationResult generateArtifacts(
    const Workspace& workspace,
    const ProjectManifest& manifest, const GenerationObserver& observer = {}, std::stop_token cancellation = {});

[[nodiscard]] GeneratedArtifactInspection inspectGeneratedArtifact(
    const GeneratedArtifact& artifact);

struct ArtifactWriteOutcome {
    bool written{false};
    bool permissionsChanged{false};
};

enum class ArtifactWriteMode { update, createOnly };

[[nodiscard]] ArtifactWriteOutcome writeGeneratedArtifact(
    const GeneratedArtifact& artifact, std::vector<Diagnostic>& diagnostics,
    const GenerationObserver& observer = {}, ArtifactWriteMode mode = ArtifactWriteMode::update,
    const std::string& expectedSha256 = {});

[[nodiscard]] std::vector<Diagnostic> writeGeneratedArtifacts(
    const std::vector<GeneratedArtifact>& artifacts, const GenerationObserver& observer = {});

} // namespace regmap
