# AGENTS.md

## Tech Stack & Environment
- Language: C11 (`CMAKE_C_STANDARD 11`), `clang-cl` + Ninja + `lld-link` on Windows 10/11 (x64); Linux code written for GCC/Clang with POSIX/fontconfig/OpenGL/Vulkan.
- Build Directories: `build/` (Debug + tests), `build-release/` (Release), `build-asan/` (Debug + ASan + tests), `build-fuzz/` (libFuzzer targets). Never use `CMakePresets.json`.
- Compiler Policy: `/W4 /WX /permissive- /utf-8` on MSVC/`clang-cl`, `-Wall -Wextra -Wpedantic -Werror` on Clang/GCC; `/fp:strict` / `-ffp-contract=off` on deterministic targets.
- Testing & Tooling: Unity (`third_party/unity`) + CTest, `.clang-format` (`c-format` 4-space K&R/1TBS, `PointerAlignment: Right`, 100 cols), `.clang-tidy`.

## Key Commands
```powershell
git submodule update --init --recursive

# Debug + tests
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCMAKE_C_COMPILER=clang-cl -DBUILD_TESTING=ON
cmake --build build
ctest --test-dir build --output-on-failure

# Release
cmake -B build-release -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang-cl -DBUILD_TESTING=OFF
cmake --build build-release

# AddressSanitizer (requires LLVM sanitizer runtime DLL in PATH)
$env:PATH = "C:\Program Files\LLVM\lib\clang\23\lib\windows;" + $env:PATH
cmake -B build-asan -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCMAKE_C_COMPILER=clang-cl -DENABLE_ASAN=ON -DBUILD_TESTING=ON
cmake --build build-asan
ctest --test-dir build-asan --output-on-failure

# Format & static analysis
Get-ChildItem -Recurse -Include *.c,*.h include,src,tests | ForEach-Object { clang-format --dry-run --Werror $_.FullName }
clang-tidy -p build src/base/nt_arena.c
```

## Boundaries
- No hidden process-global or thread-local mutable state (`nt_context` owns allocators, diagnostics, pools, and scratch).
- No third-party code in the library itself (only Khronos/Windows API headers; Unity is test-only; reference engines are offline test-data generators only).
- No `TODO`, `FIXME`, stubs, warning suppressions, or unrequested `git add`/`git commit`.
