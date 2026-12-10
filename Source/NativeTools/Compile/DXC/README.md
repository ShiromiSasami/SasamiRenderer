Bundled DXC package for Shader Model 6.9 work.

- Source: https://github.com/microsoft/DirectXShaderCompiler/releases/tag/v1.9.2609
- Asset: `dxc_2026_09_29.zip` (sha256 `ad31b1fc8443175d204f77a611fdb3ef2ec42759bdc2f1167368de24a4a7e7f1`)
- Package version: `v1.9.2609`
- Binary version (`dxc.exe --version`): `1.9.2609.5`
- `ReleaseNotes.md` is `docs/ReleaseNotes.md` of the `release-1.9.2609` branch. `inc/hlsl/dx/linalg.h` is left over
  from 1.8.2505.1 (1.9 does not ship it).

1.9 is the first release with retail Shader Model 6.9. 1.8.2505 marked SM 6.9 as preview (container hash
`0x02` repeated), which the OS D3D12 runtime accepts but the retail Agility SDK runtime (1.620) rejects as
"unsigned or a preview shader" unless experimental shader models are on (Developer Mode).

Expected runtime files (git-ignored, install them from the asset above):

- `bin/x64/dxc.exe`
- `bin/x64/dxcompiler.dll`
- `bin/x64/dxil.dll`

After replacing DXC, touch every HLSL (`Get-ChildItem Shaders -Recurse -File | ForEach-Object { $_.LastWriteTime = Get-Date }`):
the .cso staleness check compares only source and include times, so .cso files from the old compiler stay in use.

Project defaults:

- Build-time shader compile prefers `Source/NativeTools/Compile/DXC/bin/x64/dxc.exe`
- Runtime fallback compile prefers `Source/NativeTools/Compile/DXC/bin/x64/dxcompiler.dll`

Overrides:

- `DXC_EXECUTABLE`
- `DXC_DLL`
- `RENDERER_SHADER_MODEL`

Check: `python -I .claude/scenarios/dxc-bundled-sm69.py`
