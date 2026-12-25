# Building Buyer's Remorse

This repository holds source only. Building it produces the files a release
archive carries; it does not produce an installed mod on its own.

## The SKSE plugin

The mod is a single SKSE plugin (C++): no `.esp` and no Papyrus scripts.

There is no code here yet. The toolchain, the CMake presets and where the DLL
lands will be described in this section together with the first source.

## What the author's own tree does differently, and why you do not need it

The author develops inside a Mod Organizer 2 instance, where this repository
sits inside the mod folder and the build copies the DLL up into it, so the game
loads a build immediately. That arrangement is convenient and entirely
optional: nothing in the source depends on it.
