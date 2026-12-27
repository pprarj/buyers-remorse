# Building Buyer's Remorse

This repository holds source only. Building it produces the files a release
archive carries; it does not produce an installed mod on its own.

## The SKSE plugin

The mod is a single SKSE plugin (C++): no `.esp` and no Papyrus scripts. One
DLL covers Skyrim SE and AE; VR is not supported.

### What you need

- Visual Studio 2022 with the C++ desktop workload
- CMake 3.21 or later
- [vcpkg](https://github.com/microsoft/vcpkg), with `VCPKG_ROOT` pointing at it
- Git

CommonLibSSE-NG is a submodule at `plugin-skse/extern/commonlibsse-ng`
([alandtse/CommonLibVR](https://github.com/alandtse/CommonLibVR), branch `ng`,
pinned to v6.7.1). Clone with submodules:

```
git clone --recurse-submodules https://github.com/pprarj/buyers-remorse.git
```

or, in an existing clone:

```
git submodule update --init --recursive
```

### Building

From a "x64 Native Tools" or "Developer" command prompt. The developer prompt
sets its own `VCPKG_ROOT`, so set yours after opening it:

```
set VCPKG_ROOT=<path to your vcpkg>
cd plugin-skse
cmake --preset vs2022-windows
cmake --build build --config Release
```

The DLL is written to `plugin-skse/build/Release/BuyersRemorse.dll`. The other
dependencies (`plugin-skse/vcpkg.json`) are installed by vcpkg during the
configure step. If that step fails on a path that is too long, give vcpkg a
short build-tree folder before configuring:

```
set VCPKG_INSTALL_OPTIONS=--x-buildtrees-root=C:\vb
```

### Tests

The rules (history, trade pairing, instance matching, experience, INI) live in
`plugin-skse/src/core/`, which includes no engine header and is tested without
the game:

```
cmake --build build --config Release --target br_core_tests
build/Release/br_core_tests.exe
```

### Copying the DLL after a build

Nothing is copied by default. To have each build copy the DLL somewhere, for
instance a mod folder's `SKSE/Plugins/`, pass the folder when configuring:

```
cmake --preset vs2022-windows -DBR_OUTPUT_FOLDER=<folder>
```

An environment variable named `BR_OUTPUT_FOLDER` works too.

## What the author's own tree does differently, and why you do not need it

The author develops inside a Mod Organizer 2 instance, where this repository
sits inside the mod folder and the DLL is copied up into it as a separate,
manual step. That arrangement is entirely optional: nothing in the source
depends on it.
