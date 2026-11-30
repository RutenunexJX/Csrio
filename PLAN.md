# Csrio Plan

Current version: `0.3.5`.

Completed UI implementation and validation (2026-09-24):
[native Ela capabilities and release evidence](docs/ela-native-capabilities.md).
Release CTest passed 10/10, including 168 GUI cases and the 100%/200% native
interaction suites. The 16 main-window light/dark × size × DPI hard checks and
120 state captures retain exact-size, 10pt-font and clipping contracts.
Final delivery uses a clean Release/ELA test-OFF directory staging; no ZIP.
The coordinating task owns AppSuite replacement and shared manifests.

External disk-change accept/reject, large-map editing and semantic UI/density are implemented.
No previous competition-UI delivery remains an active task.

- Completed UI fix (2026-09-23): remove duplicate New/Open Project buttons from
  the no-project card while retaining toolbar/menu/shortcut commands and direct
  recent-project reopening. Release 0.3.4 contains this scoped fix. Full CTest
  passed 8/8, including 168 GUI cases; all 16 light/dark × 960×720/1440×900 ×
  100/125/150/200% empty-state captures passed exact-size, 10pt-font and control-bound
  assertions and were visually inspected. Evidence is under
  `build/ela-migration/release-0.3.4-empty-screenshots` and the same build directory's
  `ctest-release-0.3.4.log`.
  Protected example hashes, core/CLI behavior and file formats remain unchanged.
- Completed goal (2026-09-22): all three
  [ElaWidgetTools migration slices](docs/ela-migration.md), including status bar,
  candidate lists, read-only result tables, Type/Access editors and ElaAppBar.
  Release validation passed CTest 8/8 and 168 GUI cases. Native Windows contracts
  passed 7/7 in every light/dark × 100/125/150/200% run. The unchanged 16-case
  main-window hard checks, 120 state captures and 40 native captures are retained.
  Protected examples, models, transactions, generators and CLI remain unchanged.
  Release 0.3.3 publishes these completed slices using the repository's portable
  ZIP target; the archive must identify a clean commit and include SHA-256.
  Physical mouse drag/Snap and cross-monitor DPI transitions are not claimed as tested.
- Preserve stable object IDs, validated transactions, undo, external revision checks and managed-region ownership.
- Keep disk/CLI external decisions distinct from managed RTL three-way merge.
- Update schema, CLI and generated-output documentation when their contracts change.
- Run core/CLI/UI/integration checks appropriate to the change; record fresh evidence rather than old test totals.

## 已完成的界面调整（2026-11-30）

- [x] 移除主工具栏左侧的 `Back` 和 `Forward` 浏览历史按钮。
- [x] 将 `New Project` 和 `Open Project` 集中到左侧 `Workspace` 底部，移除 `File` 菜单和主工具栏的重复入口。
- [x] 移除工程名称、路径、同步状态、`More` 和 `Save` 所在的整行工程信息栏。
- [x] 将 `Results` 放在结果列表下方、状态栏上方的左下角。收起结果面板后仍可用同一按钮展开。
- [x] 移除主工具栏上的 `XLSX` 按钮，工作簿可通过 `File > Open XLSX` 打开。
- [x] 将全局搜索框移至窗口标题栏中央。DeskGrid 嵌入和经典样式使用菜单行中央。
- [x] 删除菜单栏下方的主工具栏及分隔线，让工作区上移。
- [x] 删除寄存器表头上方的 `No Registers yet`、说明文字和 `Create First Register` 按钮，寄存器页面空白处保持空白。
- [x] 删除寄存器状态和标签筛选行，包括 `Registers` 标题、`Fixed address` 图例、数量、`Batch Edit` 和 `Filter by tag` 控件。标签筛选可通过 `View > Filter Registers by Tag` 使用。

Windows 验证通过全部 17 组 CTest 测试，其中 GUI 回归通过 166 项。另在原生窗口验证了标题栏搜索、窗口拖动区域和结果面板，并保存了 960×720 与 1440×900 两种窗口尺寸的截图。日志与截图位于 `build/workspace-layout-20261130/`。
