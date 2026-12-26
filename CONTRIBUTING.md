# Contributing

## Architectural authority

[核心设计方案](Project-Dillen核心设计方案.md) is the source of truth for architecture,
system boundaries, dependency direction and roadmap. If a change alters kernel
boundaries, authoritative-state ownership, dependency direction, ruleset
semantics or the external-compatibility architecture, update that document **in
the same change**.

Before changing save formats, stable IDs, Capability invocation or thread
contracts, read §4.2 of the design and check the matching guards in
[Project-Dillen/tests](Project-Dillen/tests). Keep migrations, format versions
and tests together. Never re-baseline a golden value just to pass a build.

Use the [engine index](Project-Dillen核心函数表.md) for source locations,
the [authoring rules](Project-Dillen游戏专语接线规则.md) for content changes,
and the [progress register](Project-Dillen游戏原生内容接入进度记录表.md)
for the scope and date of integration results.

## Commit messages

One `<area>: <imperative summary>` line (≤ 72 chars), then an optional body that
explains *why*.

```
kernel: freeze WorldTransactionResult status enum
runtime: run destroy stage after tick dispatch
persistence: reject save images whose ruleset fingerprint differs
docs: record scheduler phase contract
```

`area` ∈ `kernel`, `world`, `runtime`, `persistence`, `host`, `parser`,
`authoring`, `adapter`, `compat`, `oracle`, `demo`, `tests`, `build`, `ci`,
`docs`.

Avoid opaque numeric messages. Keep unrelated changes in separate commits.

## Before you push
Use a VS 2022 developer shell with CMake and CTest on `PATH`.
From the repository root, for a Windows x64 build without Presentation:

```powershell
Push-Location Project-Dillen
cmake --preset dillen-headless-windows-x64
cmake --build --preset dillen-headless-windows-x64-debug
ctest --preset dillen-headless-windows-x64-debug --output-on-failure
Pop-Location
```

For the desktop and offline graphics package, follow the
[native map build instructions](Project-Dillen/MAP_PORT_README.md).
The [CI workflow](.github/workflows/ci.yml) also covers Windows and Linux.
As of 2026-12-25 the Windows standalone matrix references a Release build
preset and a Debug test preset that are **not defined**. For a configured
standalone tree use `cmake --build Project-Dillen/build-dillen-core --config Debug`
and `ctest --test-dir Project-Dillen/build-dillen-core -C Debug --output-on-failure`
from the repository root instead.

## Do not commit

- Build directories (`build*/`, `out/`) — covered by `.gitignore`.
- IDE state (`.vs/`, `.idea/`, per-user `.vscode/*`).
- Local run artifacts (`*.log`, `reverse_probe_runtime.*`, …).
- Large third-party corpora. Reference engines and game-content mods do not
  belong in this repository's history — keep them out of tree (git submodule,
  sibling checkout, or a pinned release archive).

## Style

- Respect each target’s C++ standard (including C++20 for initialization, runtime
  and desktop), 4-space indent, Allman braces, ~80-column soft limit.
- Strong-typed IDs; result-type returns over exceptions in
  kernel / world / runtime.
- No gameplay semantics in the engine or renderer — a new ordinary mechanism is package
  content, not host, kernel or graphics C++.
