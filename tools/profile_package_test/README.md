# Preset sharing checks

`extract.py` copies the production preset persistence functions into the isolated test translation unit (run it from the
repository root: `python tools/profile_package_test/extract.py <output>.cpp`). Build `check.cpp`, that generated unit,
`framework/apex_util.cpp`, `features/looks_preset.cpp`, `features/sky_style.cpp`, `features/sky_style_files.cpp`,
`features/sky_style_import.cpp`, `features/sky_hours.cpp`, `features/refpack_codec.cpp` and `third_party/miniz/miniz.c`
with the project C++20 Win32 toolchain and toml++ (include `.`, `framework`, `features`, `patches`, `ui` and vcpkg's
`include`; link `bcrypt.lib`, `ole32.lib` and `shell32.lib`). Run it with an empty output directory as its argument.
The fixture checks stored ZIP interoperability, checksums, malformed archives, legacy TOML, LUT and look collision
handling, rollback, preservation of existing files, the Capture part, the Shaders part (bit 10) with the migration of
3.3.0 development presets whose Color part carried `[patches.Looks]`, its `packs` names, and the player's own shader files
in the ZIP (`Shaders/Shaders/`, `Shaders/Textures/`: layout, opt-in, reuse, numbered names, unsafe and orphan entries).
It also checks preset names in other scripts, the setup captured while Turn off Apex holds effects off, the files Import takes besides Apex's own (`.ini`, `.apexsky`, `.package`), ZIPs of them and of Apex
presets (packages compressed again, damaged and unsupported entries, names in the OEM code page, equal names, the limits
on the work done), installed files that differ, `RenameProfile` when a step fails, `UpdateProfile` part by part and the
optional shortcut keys. Generated files live under the supplied test output directory.
