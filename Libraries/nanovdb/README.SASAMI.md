# NanoVDB (vendored)

Upstream: https://github.com/AcademySoftwareFoundation/openvdb — Apache License 2.0 (see LICENSE).
Vendored version: OpenVDB tag `v14.0.0` (NanoVDB 32.11), copied on 2026-12-07.
Only the header-only `nanovdb/nanovdb/` part is vendored: the top-level headers (NanoVDB.h, PNanoVDB.h, CNanoVDB.h,
GridHandle.h, HostBuffer.h, NodeManager.h) and `io/ math/ tools/ util/`. The OpenVDB core (needs oneTBB and a CMake
build) and the CUDA / Python parts are not vendored.

Local change (PNanoVDB.h only): the six per-grid-type tables at lines 1165-1175 (`pnanovdb_grid_type_value_strides_bits`
... `pnanovdb_grid_type_leaf_type`) and `pnanovdb_grid_type_constants` (line 1913) are declared unsized (`[]` instead of `[PNANOVDB_GRID_TYPE_CAP]`).
Upstream lists fewer initializers than PNANOVDB_GRID_TYPE_CAP, which DXC rejects ("too few elements in vector
initialization"); the same tables are in v12.1.1 and v13.2.0. Unsized arrays keep the listed values.

Used by:
- `Source/Renderer/Voxel/SparseWindLattice.cpp`: builds one NanoVDB float grid per wind lattice
  (`nanovdb::tools::build::Grid` -> `createNanoGrid`). That file includes `tools/` headers that test `__cplusplus`
  and warn under /sdl, so it is compiled without the PCH and with `/Zc:__cplusplus` (SasamiRenderer.vcxproj) and
  silences C4146 / C4996 around the include.
- `Shaders/Compute/Voxel/WindFieldSampling.hlsli` (with `WIND_FIELD_NANOVDB`): reads those grids through PNanoVDB
  with a custom buffer (`PNANOVDB_BUF_CUSTOM`, the buffer is the lattice id).
