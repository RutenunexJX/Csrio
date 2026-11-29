# Minimal example

Open `.regmap.yaml` in Csrio. The project contains a complete editable model.

Edit it through the page/block hierarchy, context bar, register and field tables, bit view, and
inline enum table, then save. The tables' final `+` rows create registers and fields. Register
context actions manage tags, reserved slots, and delete-with-offset-shift; fields can be resized
or dragged in the bit view.
Saving updates the read-only workbook in `generated/register-map.xlsx`.
