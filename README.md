# Bitoscope

Bitoscope is an open-source logic analyzer application.

## Features

### Drivers and decoders isolated from the application

- A driver or decoder that crashes, hangs or leaks memory does not affect the application.
- Drivers and decoders can be installed and updated independently of the application; older and
  newer versions can work together.

### Speed

- Designed for sample data rates up to 5 Gbit/s (USB 3).
- GPU-accelerated GUI, for captures of a billion samples and more.

### Small RAM footprint

- Captures are compressed in memory: typical bus traffic needs 4 to 7 times less RAM than raw
  samples, a quiet bus up to 30 times less.

### Several logic analyzers in parallel

- Several devices at the same time, up to 32 channels each.

### Cross-platform

- Linux and Windows; macOS is not supported yet.

### Protocol decoders

- Decoders are either native, with C ABI (built-in: I2C, SPI, UART), or Lua scripts run by
  LuaJIT.
- Decoder chains: a decoder can decode another decoder's output.

### More

- Open file format (HDF5).
- Support for additional functions of logic analyzers, such as built-in signal generators.
- Search across the bytes of all decoders at once, as text or hex, and step through the matches.

## Download

Ready-to-install binary packages for Windows (setup program, msi installer, portable zip) and Linux
(AppImage), with the drivers for supported logic analyzers, are on the
[bitoscope-dist](https://github.com/megabyte1024/bitoscope-dist/releases).
To build Bitoscope from source instead, read on.

## Prerequisites

Common to every platform:

- CMake 3.30 or newer. KDE neon's own CMake is new enough; Ubuntu 24.04's own `cmake` package (3.28) is not,
  there install a newer one, for example with `sudo snap install cmake --classic`
- A C++23 compiler: GCC 13 or newer on Linux, MSVC from Visual Studio 2022 (or its Build Tools, with
  the "Desktop development with C++" workload) on Windows
- Git, to fetch the third-party libraries as submodules

All other libraries (Cap'n Proto, HDF5, zlib, LZ4, LuaJIT, Dear ImGui, plutovg, plutosvg,
nlohmann/json and, on Linux, GLFW) come as git submodules and are built with the project.

### Linux

Package names are Debian/Ubuntu ones:

- `build-essential`, `cmake`, `git`
- `pkg-config`
- For the GUI:
  - `libvulkan-dev` and a Vulkan driver (`mesa-vulkan-drivers` for AMD and Intel GPUs, or the
    vendor's driver)
  - `libdbus-1-dev`
  - for GLFW: `libwayland-dev`, `libwayland-bin`, `libxkbcommon-dev`, `libx11-dev`, `libxrandr-dev`,
    `libxinerama-dev`, `libxcursor-dev`, `libxi-dev`

```sh
sudo apt install build-essential cmake git pkg-config libvulkan-dev mesa-vulkan-drivers \
  libdbus-1-dev libwayland-dev libwayland-bin libxkbcommon-dev libx11-dev libxrandr-dev \
  libxinerama-dev libxcursor-dev libxi-dev
```

### Windows

- Visual Studio 2022 or its Build Tools (see above), CMake and Git for Windows.

## How to compile

The third-party libraries are built once into `deps/` (again only when a submodule changes), then
the application, drivers and decoders against them.

### Linux

```sh
git clone --recursive https://github.com/megabyte1024/bitoscope.git
cd bitoscope
cmake -S third_party -B build-deps -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=$PWD/deps
cmake --build build-deps --target install
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel $(cmake -P cmake/BitoscopeBuildJobs.cmake)
```

A Debug build needs Debug libraries as well: a second deps build directory with
`-DCMAKE_BUILD_TYPE=Debug`, installed into the same `deps/`.

### Windows

Command Prompt:

```bat
git clone --recursive https://github.com/megabyte1024/bitoscope.git
cd bitoscope
cmake -S third_party -B build-deps -DCMAKE_INSTALL_PREFIX=%CD%/deps
cmake --build build-deps --config Release --target install
cmake -S . -B build -DCMAKE_CONFIGURATION_TYPES=Release
cmake --build build --config Release
```

PowerShell:

```powershell
git clone --recursive https://github.com/megabyte1024/bitoscope.git
cd bitoscope
cmake -S third_party -B build-deps "-DCMAKE_INSTALL_PREFIX=$PWD/deps"
cmake --build build-deps --config Release --target install
cmake -S . -B build -DCMAKE_CONFIGURATION_TYPES=Release
cmake --build build --config Release
```

### Run

```sh
./build/gui/bitoscope_gui
```

On Windows it is `build\gui\Release\bitoscope_gui.exe`.

## Install

`cmake --install` copies everything the application needs into one folder. The application finds
`assets/`, `drivers/` and `decoders/` next to its own executable, so the folder can be moved or
copied to another machine and run from anywhere.

### Linux

```sh
cmake --install build --prefix dist
./dist/bitoscope_gui
```

### Windows

The same in Command Prompt and PowerShell:

```bat
cmake --install build --config Release --prefix dist
dist\bitoscope_gui.exe
```

A zip of the same folder, `bitoscope-<version>-win64.zip`, is made by running `cpack -C Release`
inside `build`.

### What the GUI needs

```
dist/
  bitoscope_gui          bitoscope_gui.exe on Windows
  assets/                icons, font and application icon; copy the whole folder
  drivers/
    demo                 simulated device; demo.exe on Windows
  decoders/
    decoders_lowlevel    UART, SPI and I2C; .exe on Windows
    decoders_luajit      Lua decoders; .exe on Windows
```

`bitoscope_gui` and `assets/` are required. `drivers/` holds one executable per device type:
without any driver no device can be opened. `decoders/` is needed for protocol decoding. Drivers
for real devices, built from their own repositories, go into `drivers/` too, together with any
library they ship.

The install also writes `bitoscope_cli` (the command-line program, not used by the GUI),
`licenses/` (the licences of Bitoscope and its third-party libraries: keep it when you give the
folder to someone else) and, on Linux, `share/` (a desktop entry and the application icon for a
system-wide install).

### What the target machine needs

- Windows: 64-bit Windows 10 or 11 and the Microsoft Visual C++ Redistributable (x64), which
  provides `MSVCP140.dll`, `VCRUNTIME140.dll` and `VCRUNTIME140_1.dll`. It is already present
  where Visual Studio is installed. Direct3D 11 is part of Windows.
- Linux: the Vulkan loader with a Vulkan driver, D-Bus, and an X11 or Wayland session
  (GLFW loads their libraries at run time). On Debian/Ubuntu:

  ```sh
  sudo apt install libvulkan1 mesa-vulkan-drivers libdbus-1-3
  ```

  The program is linked against the C++ library of the build machine, so the target needs the
  same or a newer distribution release.

## Architecture

```
                   bitoscope_gui
                   |
                   |  shared libraries (libs/): plugin host, acquisition,
                   |  capture memory, trigger, HDF5 files, decoder host
                   |
     stdin/stdout: Cap'n Proto control messages
     shared memory: samples
                   |
     +-------------+--------------+-------------------------+
     |                            |                         |
 driver plugin                driver plugin          decoder plugins
 (one process per device)     (another device)       (C++ and Lua)
```

- **Plugins are processes.** Drivers and decoders are plugins: executables the application starts
  itself, one process per device and one per decoder job. Drivers are found in `drivers/`, decoders
  in `decoders/`, next to the application.
- **Facets.** A plugin offers optional, independent interfaces called facets: logic analyzer
  acquisition, signal generator and decoder.
- **Versioning.** At start-up the application and the plugin negotiate the protocol version and the
  version of every facet.
- **Two channels per plugin.** Control messages (Cap'n Proto) go over the plugin's standard input
  and output; samples go through shared memory.
- **Decoding.** Decoder plugins receive a capture's samples and return decoded results; decoders can
  be chained.
- **Plugin SDK.** Drivers and decoders link a small SDK with a C interface (`bitoscope_driver.h`,
  `bitoscope_decoder.h`) and a thin C++ layer. A driver for a USB device also links the USB
  library (`libs/driver_usb_sdk`), which finds the device and talks to it through libusb.
  Bitoscope itself does not need libusb.

### Source layout

```
gui/           bitoscope_gui: app/ (shared GUI code), platform/win32 (Direct3D 11),
               platform/linux (GLFW, Vulkan), imgui/, assets/
libs/          the shared libraries:
  core/          plugin host
  plugin_ipc/    message framing and the Cap'n Proto layer every plugin uses
  driver_ipc/, decoder_ipc/          messages of the driver and decoder facets
  bulk_ring/, plugin_ring/, driver_ring/, decoder_ring/   the shared-memory rings
  plugin_c_sdk/, driver_c_sdk/, decoder_c_sdk/            the plugin SDKs (C interface)
  driver_usb_sdk/                    USB support for drivers: finder, device calls, libusb
  acquisition/   the host side of a capture
  capture/       capture memory
  trigger/       the software trigger
  decode/, decoder_host/             decoder chains and the host side of decoder plugins
  hdf5_writer/, hdf5_reader/         the capture file format
  gui_*/, waveform_*/                GUI building blocks
drivers/       driver plugins: demo/ (simulated device; signals/ holds its UART, SPI and I2C sources)
decoders/      decoder plugins: lowlevel/ (UART, SPI, I2C in C++),
               lua_gateway/ (the LuaJIT host and its built-in scripts)
proto/         the plugin protocol's Cap'n Proto schemas
cmake/         CMake helpers
third_party/   the third-party libraries, as git submodules, and their build
```

Drivers for real devices live in their own repositories and are built separately.

## Licence

MIT, see `LICENSE`. Third-party libraries keep their own licences.
