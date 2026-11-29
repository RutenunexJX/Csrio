#include "regmap/core/project_creation.hpp"

#include "regmap/core/workspace_store.hpp"

#include <utility>

namespace regmap {
NewProject makeDefaultProject(
    const std::filesystem::path& manifestPath,
    std::string workspaceName,
    std::optional<ObjectId> workspaceId)
{
    NewProject result;
    const std::filesystem::path path =
        std::filesystem::absolute(
            manifestPath)
            .lexically_normal();

    result.workspace.name =
        std::move(workspaceName);
    result.workspace.manifestPath =
        path;
    if (workspaceId &&
        !workspaceId->empty()) {
        result.workspace.id =
            std::move(*workspaceId);
    } else {
        result.workspace.id =
            makeStableObjectId(
                result.workspace,
                "workspace");
    }

    result.manifest.manifestPath =
        path;
    result.manifest.workspaceId =
        result.workspace.id;
    result.manifest.workspaceName =
        result.workspace.name;
    result.manifest.outputDirectory
        .declared = "generated";
    result.manifest.outputDirectory
        .resolved =
        (path.parent_path() /
         result.manifest.outputDirectory
             .declared)
            .lexically_normal();

    GenerationTargetConfig workbook;
    workbook.path.declared = "register-map.xlsx";
    workbook.path.resolved = result.manifest.outputDirectory.resolved / workbook.path.declared;
    result.manifest.targets.push_back(std::move(workbook));
    return result;
}

} // namespace regmap
