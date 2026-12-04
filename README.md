# Quirewise Image

Image provider for Quirewise: PNG, JPEG (including Adobe CMYK/YCCK), BMP, TIFF,
GIF, WebP, JP2, PSD, PSB, TGA, QOI, PNM/PAM (including the CMYK tuple type), HDR, SGI, PCX, DCM, ICO/CUR, DDS,
PFM, Sun RAS, WBMP, XBM, XPM, MNG, JNG, MIFF, EXR, FITS, CALS, VICAR,
DPX, AVS X, MTV, device-independent bitmaps (DIB), 1-bit Palm pixmaps
X Window Dumps (XWD) and DEC SIXEL graphics. PSD/PSB decode both 8-bit and 16-bit samples in RGB, CMYK
(Photoshop's inverted CMYK), Lab and grayscale colour modes; SGI and JPEG 2000 decode both
8-bit and 16-bit samples; 16-bit is reduced to 8-bit per channel
with rounding. XPM resolves the X11 colour names ImageMagick writes; MIFF
decodes 8-bit and 16-bit samples. EXR decodes HALF and FLOAT scanline images
with NONE, RLE, ZIPS, ZIP, PIZ, PXR24, B44/B44A and DWAA/DWAB compression,
including the delta/reorder predictor; the DWA path covers the chunk header and
channel rules, the static Huffman AC stream (with its run-length escape), the
zlib DC/RLE/unknown streams, the 8x8 DCT and the 709 colour transform. BMP
covers BI_RGB, BI_BITFIELDS and
BI_RLE8/BI_RLE4 streams; HDR covers both RLE and flat RGBE scanlines and
converts through the Radiance +0.5 mantissa rule with a 2.2 display
gamma; FITS decodes 2-D primary HDUs with BITPIX 8/16/32/64 and IEEE
-32/-64, applying BSCALE/BZERO and the bottom-up row order, and 3-plane
(NAXIS3=3) planar RGB cubes as DeviceRGB; CALS decodes
the 2048-byte header plus the CCITT Group 4 bilevel raster; VICAR decodes
BYTE/HALF/WORD/FULL/REAL rasters with BSQ/BIL/BIP band order; DPX decodes
8/16-bit, 10-bit packed and 12-bit RGB/RGBA and luminance (descriptor 6)
image elements; TIFF covers striped and tiled layouts with the
NONE/PackBits/LZW/Deflate/JPEG and CCITT Group 3 (1D and 2D)/Group 4 compressions,
exposes every page of multi-page files (page ranges work),
with 8/16-bit unsigned or 16/32/64-bit IEEE float samples (predictors 1, 2 and
the floating-point predictor 3), including CMYK (photometric 5) and
CMYK JPEG-in-TIFF (4-component JPEG without an Adobe marker); DDS covers uncompressed RGB and the DXT1/DXT3/DXT5/BC4/BC5 block formats;
DICOM decodes native pixel data as well as encapsulated JPEG, JPEG 2000
and RLE transfer syntaxes, exposing every frame of multi-frame files
(native frames by offset, encapsulated frames split by the basic offset
table when present and one fragment per frame otherwise);
GIF animations expose every frame (page ranges work);
PCX and Sun RAS cover 1-bit bilevel (0 = white, matching ImageMagick) as well
as 4/8-bit indexed and 24-bit direct pixels;
ICO/CUR pick the largest entry.

62 read formats, 20 write targets (PNG, BMP, TIFF, JPEG, WebP, TGA, QOI, PPM,
GIF, HDR, SGI, PCX, PAM, MTV, AVS, DDS, farbfeld, AAI, Sun RAS, MIFF).

The v0.9 codecs are implemented in-tree with no bundled third-party decoder:

- **AVIF** (AV1 intra, 8-bit): OBU/sequence/frame parsing, tiles, intra
  prediction, CFL, palette, filter-intra, transforms, deblocking, CDEF and loop
  restoration; RGB output matches ffmpeg/aomdec byte for byte on the fixture
  corpus. 10/12-bit streams and some encoder-specific 4:2:0 bitstreams are
  still rejected or tracked as known limits (see the workspace v0.9 report).
- **HEIC** (HEVC intra, 8-bit): CABAC, intra prediction, transform/quantisation,
  deblocking and SAO; YUV and RGB match libde265/ffmpeg byte for byte.
- **JPEG XL** (lossless modular subset): container probe, ANS decoder,
  histograms and modular channel decoding; general VarDCT streams are not
  implemented yet.

The provider registers `avif`, `heic` and `jxl` format ids, the
`.avif`/`.heic`/`.heif`/`.hif`/`.jxl` extensions and the `ftyp`/`FF 0A` magic
rules, so `quirewise read` and `convert` reach them without `--format`.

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

When a Fixed page is not a single image covering the page at 1:1, the image
targets rasterize the page instead: images are composited onto a white canvas
at the page size with nearest-neighbour upscaling and bilinear downscaling,
honouring the page rotation (text is not drawn).

Part of the Quirewise 16-package source tree. See the workspace README for the full build and release instructions.
