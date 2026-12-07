# Diagnostic code ranges

Diagnostics carry a stable code, severity, message, object ID, and source location when one is
available.

`RM1106` identifies a repeated key within one YAML model mapping. Its `source` points to
the repeated key and `related_source` to the first occurrence. For overlapping register
addresses, `RM3024` supplies the two register offset locations.

| Range | Area |
|---|---|
| `RM1000`–`RM1099` | Project manifest structure and path contract |
| `RM1100`–`RM1199` | Workspace model serialization and atomic project writing |
| `RM3000`–`RM3099` | Identity, address, field, access, reset, enum, tag, reserved-slot, numeric-range, and compound-field validation |
| `RM4000`–`RM4099` | Workbook output paths, options and atomic file writes |
| `RM4100`–`RM4199` | XLSX export |
| `RM5200`–`RM5299` | Crash-recovery base snapshots |

Messages are presentation text. Workbench logic and tests use `code`, `severity`, `object_id`,
and source coordinates rather than parsing messages.
