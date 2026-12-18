# Skia outline reference

This offline Windows tool uses Skia's DirectWrite font manager and compares glyph IDs,
unhinted advances, tight outline bounds, and sampled contours at 16 px. It emits Skia's
path commands to standard output and reports differences on standard error. Exit
status 1 indicates a comparison difference. Exit status 2 indicates a usage or font
loading error.

Point `NORTH_SKIA_DIR` at a Skia source tree with a matching release build of `skia.lib`.
Set `NORTH_SKIA_OUT_DIR` if that build is outside `out/Release`.

```powershell
cmake -B build-ref -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang-cl -DCMAKE_CXX_COMPILER=clang-cl -DNORTH_BUILD_REFERENCE_TOOLS=ON -DNORTH_SKIA_DIR=C:/path/to/skia
cmake --build build-ref
./scripts/fetch-test-fonts.ps1
./build-ref/tools/reference/dump_skia_outlines.exe tests/fonts/corpus/InterVariable.ttf - wght=700 opsz=24
./build-ref/tools/reference/dump_skia_outlines.exe tests/fonts/corpus/InterVariable.woff2 tests/fonts/corpus/InterVariable.ttf wght=700 opsz=24
./build-ref/tools/reference/dump_skia_outlines.exe tests/fonts/corpus/SourceSans3VF-Upright.otf - wght=700
./build-ref/tools/reference/dump_skia_outlines.exe C:/Windows/Fonts/SitkaVF.ttf - @0
```

The second argument is the reference font path. Use `-` for the same file, or point
to the raw sfnt when testing a compressed font. Subsequent arguments select design
coordinates with `tag=value` or a named instance with `@index`. The two OFL reference
outputs in `tests/goldens/outlines` use Skia revision
`037779d26b1493b065e188fd09b253aa5c5cfa93` and the corpus pinned by
`tests/fonts/MANIFEST.sha256`.
