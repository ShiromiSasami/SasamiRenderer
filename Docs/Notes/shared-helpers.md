# 共通ヘルパー

> AGENTS.md から 2026-12-01 に移した作業記録 (原文のまま)。数値・状態は書いた時点のもので、使う前に測り直す。

- Shared helpers (refactor R1-R6, 2026-10-24): use these instead of per-app copies. `Math::Dot3` (MathUtil.h), the timers in
  `ScopedPerfTimer.h`, `RC/DebugCommandArgs.h` (ParseFloat/ParseInt/ParseOnOff/ParseFloat3/ParseKeyValues/FormatFloat ...),
  the sample material/sun/floor helpers from R3, `App::ConnectCameraInput` (`Application/Input/CameraInputBinding`; keep the
  returned scoped_connections in a member and clear them first in OnShutdown), `App::ParseIniStream` + `IniDocument`/`IniWriter`
  (`Application/Config/`; lines are trimmed before the '[' test). The Boost include path lives in `SasamiPaths.props`
  (BOOST_ROOT, else C:\local\boost_1_89_0), imported by every vcxproj after RhiBuild.props. Left unique on purpose: MakeToonMaterial,
  PBRApp's MakeMaterial/MakeTransparentMaterial, per-feature tabs, selftest result strings. Not done yet: a CameraSampleApp base and
  shared include/lib/link settings (R4/R5 remainder in TODO.md).
- 乱数は `Common::Math::Pcg32` (`Source/Common/Math/Pcg32.h`、PCG32 XSH RR、`pcg32_srandom_r` と同じシード) を使う
  (2026-12-01、WindFoliage・SurfaceSampleSet・BrickGridCase の 3 か所の個別定義をまとめた)。
