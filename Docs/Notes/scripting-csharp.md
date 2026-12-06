# C# スクリプティング (ScriptApp)

.NET を hostfxr でプロセスに埋め込み、C++ から C# の関数を呼び、C# から C++ のログ関数を呼ぶ (タスク 20260922-todo221)。
方式は公式のネイティブホスティング (https://learn.microsoft.com/dotnet/core/tutorials/netcore-hosting) に従う。
言語・方式・.NET 11・最初の範囲・新サンプルにすることは 2026-12-06 のユーザー回答で決まった。C# の後に独自 DSL を作る予定。

## 構成

- `Sample/ScriptApp/DotNetHost.{h,cpp}`: nethost の `get_hostfxr_path` で hostfxr.dll を探し、`hostfxr_initialize_for_runtime_config` で
  ランタイムを起動し、`hdt_load_assembly_and_get_function_pointer` で `[UnmanagedCallersOnly]` のメソッドを関数ポインタとして取る。
  CoreCLR はアンロードできないので、ランタイムはプロセス終了まで残る。
- `Sample/ScriptApp/Managed/` (net11.0 のクラスライブラリ): `SasamiScript.ScriptHost` に `Initialize(logFn)` / `Add(a, b)` / `Ping(value)`。
  `EnableDynamicLoading` で runtimeconfig.json を出す。
- `Sample/ScriptApp/ScriptApp.cpp`: 起動時に `<exe dir>\ScriptApp.Managed\` を読み、C# にログ関数 (`[Script] ...` で exe.log に出す) を渡す。
  ランタイムが無くてもアプリは描画を続け、エラーを Script タブと exe.log に出す。
- `ScriptApp.vcxproj`: .NET 11 SDK の host pack (`DotNetHostPackDir`、既定 `C:\Program Files\dotnet\packs\Microsoft.NETCore.App.Host.win-x64\11.0.0\...`)
  のヘッダーと nethost.lib を使い、ビルド後に nethost.dll を exe の隣へコピーして `dotnet build` で C# 側を `ScriptApp.Managed\` に出す。
  静的な libnethost.lib は静的 CRT 向けで LNK4098 が出るため使わない。ScriptApp のビルドには .NET 11 SDK が要る (他のアプリは要らない)。
  そのため sln では ScriptApp をビルド対象から外してある (構成の割り当てだけ残す)。ソリューションビルドでは作られないので、
  `build-app.ps1 -App ScriptApp` か、VS でプロジェクトを選んでビルドする。x64 専用 (Win32 は x64 の nethost.lib とリンクできない)。

## コマンドとログ

- `script.selftest`: C# の `Add(2,3)` と `Ping(7)` を呼ぶ。`OK script add(2,3)=5 ping log="ping 7"` なら両方向が動いている。
- exe.log の行: `ScriptApp: .NET runtime start`、`ScriptApp: .NET runtime ready` か `ScriptApp: .NET runtime failed: <理由>`、`[Script] C# ready (.NET 11.x)`。

## 確認

- `python -I .claude/scenarios/script-csharp-selftest.py [--build] [--config Release|Debug]` (2026-12-06、Release で --build 込み 22 秒、PASS)。

## 未対応

- スクリプトコンポーネント (OnStart / OnUpdate)、Transform の読み書き、ホットリロードは最初の範囲の外。
- C# 内の例外は `[UnmanagedCallersOnly]` を越えるとプロセスが落ちる。今の 3 関数は例外を出さないが、スクリプトを増やすときは C# 側で捕まえる必要がある。
- .NET 11 以外の host pack のバージョンは、`DotNetHostPackDir` を指定しないとビルドできない。
