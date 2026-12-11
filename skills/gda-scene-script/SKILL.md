---
name: gda-scene-script
description: "GDA scene, script and content authoring: nodes, properties, signals, GDScript, resources, TileMap, animation, audio, UI and C#. Use when editing a Godot scene, writing or patching a script, importing resources, or building game content; not for running/debugging games or changing GDA source."
---

# GDA Scene and Script Authoring

Change project content only, never toolchain source. Discover tools and schemas, read back every write, and verify unfamiliar engine APIs with `gda docs search/class` before using them.

## Core loop

1. Observe: `gda scene tree`, `gda script read`, `gda resource inspect` to confirm the current structure, script, and resource.
2. Change: create nodes, set properties, connect signals, create/patch/compile/attach/reload scripts, and read/write/save resources. Use `--args-file` for long JSON.
3. Read back: re-read nodes, properties, script bindings, and resource references after each write. Overwrite, rename, and move need explicit confirmation.
4. Verify: `gda scene verify`, `gda script compile`, `gda script test`, reference checks; for C#, use doctor and the build tool to confirm the type is instantiable.

## References

| Task | File |
| --- | --- |
| Scene tree, nodes, properties, signals, save and verify | `references/scene.md` |
| GDScript create/patch/compile/attach/reload/delete | `references/scripting.md` |
| Resource read/write, import, rename, move, UID and references | `references/resources.md` |
| TileMap, animation, audio, UI themes | `references/content.md` |
| C# runtime and build loop | `references/csharp.md` |
| Scene plus script editing workflow | `references/recipes/scene-script.md` |
| Resource import/edit/re-save workflow | `references/recipes/asset-pipeline.md` |
| New-session connection and discovery prerequisites | `references/recipes/bootstrap.md` |

This skill changes project content only. Use `godot-autopilot` for connection and discovery, `gda-workflow-safety` for confirmation, and `gda-runtime-debug` for running or debugging games.
