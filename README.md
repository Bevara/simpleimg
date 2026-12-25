# simpleimg
This filter decodes PCX, Truevision TGA, SGI/RGB, PNM (PBM/PGM/PPM), PAM, X11 XBM, XPM and XWD, Sun Raster, WBMP, Radiance HDR, FITS, DPX and ICO (icons and cursors) images.

DPX (SMPTE ST 268) is read with 8, 10, 12 and 16-bit integer and 32-bit floating
point samples, in greyscale, RGB, RGBA, ABGR and YCbCr (4:2:2 and 4:4:4), packed
or filled, in both byte orders and the eight orientations. The samples are shown
as they are stored: a logarithmic film scan looks flat, as it does in ffmpeg.
Not read: run-length encoded files, 1 and 64-bit samples, and pictures whose
colours are in separate elements.

ICO and CUR files hold one picture in several sizes: the largest one is shown,
with the most colours, laid on white. All the depths are read (1, 4, 8, 16, 24 and
32 bits, with their mask or their transparency) and the pictures stored as PNG.

## Requirements

[CMake](https://cmake.org/) is used as a build system. To install it, follow
[Debian build instructions](developing_in_debian.md).

[Emscripten SDK](https://emscripten.org/) is required for building
WebAssembly artifacts. To install it, follow the
[Download and Install](https://emscripten.org/docs/getting_started/downloads.html)
guide:

```bash
cd $OPT

# Get the emsdk repo.
git clone https://github.com/emscripten-core/emsdk.git

# Enter that directory.
cd emsdk

# Download and install the latest SDK tools.
./emsdk install latest

# Make the "latest" SDK "active" for the current user. (writes ~/.emscripten file)
./emsdk activate latest
```

## Building the accessor

```bash
# Setup EMSDK and other environment variables. In practice EMSDK is set to be
# $OPT/emsdk.
source $OPT/emsdk/emsdk_env.sh

# Assuming you are in the root level of the cloned repo :
emcmake cmake .
emmake make
```

Once built, you can use and distribute simpleimg_1.wasm with your universal tags.

## Documentation

For more details, please visit our documentation at https://bevara.com/documentation/develop/.
