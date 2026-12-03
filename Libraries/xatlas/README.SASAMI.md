# xatlas (vendored)

Upstream: https://github.com/jpcy/xatlas — MIT License (see LICENSE).
Vendored version: `master` at f700c7790aaa030e794b52ba7791a05c085faf0c (2022-07-26), copied on 2026-11-10.
Only `source/xatlas/xatlas.cpp` and `xatlas.h` are vendored, unchanged (`xatlas_c.h` and the examples are not).

Used by `Source/Renderer/Lightmap/LightmapUnwrap.cpp` to generate lightmap UVs (UV2) and pack them into
one atlas page. Compiled like the other `Libraries\` sources (no PCH, StdFirst.h force-included).
