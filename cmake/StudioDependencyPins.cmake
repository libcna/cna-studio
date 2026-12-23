# SPDX-License-Identifier: MS-PL
#
# The dependency revisions Studio is built and tested against.
#
# Read by CMake (for the report it prints and the default roots) and by tools/fetch-dependencies.sh,
# which is why every line below keeps the shape  set(<NAME> "<value>").  docs/DEPENDENCIES.md says
# why each pin is where it is.

# CNA: the v0.3.0 release. The commit after it on `develop` (ef352b6a0) makes the static members
# Vector2::Zero/One/UnitX/UnitY private, which stops CnaEngine::Graphics (MeshBuilder.hpp,
# MeshData.cpp, VertexLayouts.cpp) and cna-extended from compiling. v0.3.0 is also the revision
# cna-engine pins as its own baseline.
set(CNA_STUDIO_PIN_CNA "81df8645124cc370e8232a4f874d95465f6da2ed")

# CNAUI has no release yet and is under active development, so a snapshot is pinned.
set(CNA_STUDIO_PIN_CNA_UI "008e9b05ec4d6b29f16d9188b458f45ed8e17abd")

# Jolt Physics, the v5.6.0 release (MIT). Its headers are seen by gameplay/src/Physics.cpp alone.
set(CNA_STUDIO_PIN_JOLT "e77f175595e64cb44218cc9d9d56fc365ad0e36a")

# These are taken from the sibling directories as they are. Where there is no sibling, the revision that was
# tested is cloned.
set(CNA_STUDIO_TESTED_CNA_ENGINE "d151220e36d8046715f7ef2642cc4e5501186e20")
set(CNA_STUDIO_TESTED_SHARP_RUNTIME "6f59d3933417be69bfcc62159734a0ffef8a7f40")
set(CNA_STUDIO_TESTED_EASY_GL "6fde799a878298a19a5c25866a8b5e1e4db5f9fb")
set(CNA_STUDIO_TESTED_META_GL "90273513dc4962a1597b8e0a47bfccdbc6b79222")
