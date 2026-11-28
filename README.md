# Quirewise Image

Image provider for Quirewise: PNG, JPEG, BMP, TIFF, GIF, WebP, JP2, PSD, TGA, QOI, PNM, HDR, SGI, PCX, DCM and ICO.

CMake target: `Quirewise::Image`
Public header: `quirewise/image/image.h`

## Build

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release `
  -DQUIREWISE_CORE_SOURCE_DIR=../quirewise-core `
  -DQUIREWISE_BASE_SOURCE_DIR=../quirewise-base
cmake --build build
ctest --test-dir build --output-on-failure
```

Part of the Quirewise 15-package source tree. See the workspace README for the full build and release instructions.
