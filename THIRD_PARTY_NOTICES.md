# Third-party components

Every file under `third_party/` is listed in `third_party/PROVENANCE.tsv` with its origin, licence,
version and hash, and `tests/ThirdPartyProvenanceTests.cpp` fails the build when the tree and that
list disagree — a file vendored without a record, a record for a file that has gone, or a vendored
file that has drifted from the hash it was recorded with (`plan.md` STUDIO-10012).

That file is the machine-checkable half. This one is where the *reasons* live, which is what an
audit actually needs: a licence file says what may be done with a dependency and cannot say why it
is here, or what was considered instead.

## cgltf

`third_party/cgltf/` contains cgltf version 1.15, by Johannes Kuhlmann and contributors, licensed
under the MIT License. See `third_party/cgltf/LICENSE`.

`cgltf.h` and `LICENSE` are verbatim copies of upstream, and are the same version CNA vendors at
`third_party/cgltf/`. It is copied rather than reached for across the sibling checkout because the
default build of this repository has no CNA checkout at all (ANALYSIS.md decision D-03), and the
glTF importer is in `cna-studio-assets`, which is one of the CNA-free modules. CNA's own glTF
reader is not usable here for a second reason: it lives in `CNA::Internal::GltfImport`, and D-01
forbids the editor from reaching into CNA's internals.

`cgltf_impl.cpp` is *not* upstream. cgltf is header-only and requires exactly one translation unit
to define `CGLTF_IMPLEMENTATION`; upstream ships no such file, so that file is this repository's
and carries this repository's licence.

`cgltf_prefixed.h` is not upstream either, and for a sharper reason. CNA vendors the same cgltf and
compiles its implementation, and cgltf declares its whole API inside `extern "C"` — so a build that
links both defines the same unmangled symbols twice and fails at the link with "multiple definition
of cgltf_parse". A namespace does not help: `extern "C"` is the instruction to ignore one. That
header renames cgltf's public symbols so the two copies cannot collide, and the file's own comment
explains why every caller must include it rather than `cgltf.h`.

## stb_image

`third_party/stb/stb_image.h` contains stb_image version 2.30, by Sean Barrett, dual licensed under
the MIT License and the Unlicense (public domain). See `third_party/stb/LICENSE`.

Fetched verbatim from <https://raw.githubusercontent.com/nothings/stb/master/stb_image.h>; the hash
is in `third_party/PROVENANCE.tsv` and is checked by the test suite.

It is behind `CNA/Studio/Assets/ImageDecode.hpp`, included by **exactly one** translation unit,
`src/assets/ImageDecode.cpp`, with `STB_IMAGE_STATIC` so its symbols have internal linkage: CNA and
CNAUI bring copies of their own into the same program.

### Why a CPU decoder is here at all

`plan.md` `STUDIO-10014`. The only thing in Studio that turned an image into pixels went through
CNA's `Texture2D`, and therefore through the graphics device — which is not thread-safe and belongs
to the main thread. So nothing could decode an image off the frame, and thumbnail generation as a
background job (`STUDIO-09003`) had no work to put in a job: reading the bytes on a worker and
decoding them on the main thread moves the cheap half and leaves the expensive half.

The alternatives were writing a PNG decoder — a week of work and a larger security surface than the
one being avoided — or accepting that thumbnails are a main-thread budget rather than a background
job, which is a smaller product. Vendoring one well-known header is the smallest of the three.

### What it is allowed to read

PNG, JPEG and BMP only, enabled one format at a time with `STBI_ONLY_*` rather than by taking
everything the decoder offers. Each format is a parser reading files Studio did not write, and one
nobody imports is attack surface with no user. The three are exactly what `readImageSize` already
reads headers for, which they have to be: an asset that reported a size the editor could not then
draw would be a worse bug than not reading the format at all.

`STBI_NO_STDIO` as well, so the decoder has no file access of its own — Studio reads the bytes and
hands over a buffer. A decoder that cannot open a file cannot be talked into opening one.

Dimensions are bounded at 16 384 pixels an edge before any memory is asked for. A header claiming
two billion pixels a side is a few bytes to write and an allocation nobody survives, and refusing it
by arithmetic is more reliable than hoping an allocator fails politely. Failure is always
*reported*: the input is a file somebody put in a project folder, and a decoder that aborted the
editor on a bad one would make a single broken asset cost a session.

## CNAUI, and what it brings

Not vendored: `tools/fetch-dependencies.sh` puts CNAUI at the pinned revision into `.deps/cna-ui`, and
its libraries are compiled into `cna-studio-editor`. A game made with Studio contains none of this.

| Component | What it does in the editor | How it is in the binary | Licence |
|---|---|---|---|
| CNAUI | the editor's controls, layout, CSS | static | MIT, © 2026 Robert Vokac, `.deps/cna-ui/LICENSE` |
| DejaVu Sans, DejaVu Sans Bold | its text | compiled into CNAUI | Bitstream Vera / Arev, `.deps/cna-ui/third_party/dejavu/LICENSE` |
| stb_image | its pictures | compiled into CNAUI | MIT or public domain, `.deps/cna-ui/third_party/stb/LICENSE` |
| HarfBuzz 10.2.0 | shapes text | static, when no development package is installed | "Old MIT", `COPYING` in its sources |
| FreeType | outlines and metrics of glyphs | the system's shared library | FreeType License (FTL), chosen over GPLv2 |

Whoever hands out the editor's binary hands out these notices with it. FreeType asks for this credit:

> Portions of this software are copyright © The FreeType Project (www.freetype.org). All rights reserved.

CNAUI is modelled on the way JavaFX is used. No source, style sheet or test of OpenJFX is in this project.

## stb_truetype and IBM Plex Sans

`third_party/stb/stb_truetype.h` is stb_truetype version 1.26, by Sean Barrett, under the MIT License or the
Unlicense (`third_party/stb/LICENSE`), a verbatim copy. The gameplay runtime draws the characters of texts with
it, so it is part of every game. CNA itself reads only fonts that a content pipeline has made into pictures.
stb_truetype trusts the file it reads: a game must not be made to open fonts from strangers.

`third_party/fonts/IBMPlexSans-Regular.ttf` is IBM Plex Sans, © 2017 IBM Corp., with the reserved font name
"Plex", under the SIL Open Font License 1.1 (`third_party/fonts/OFL-IBMPlex.txt`). The editor carries it to give
a project its first font, and puts the licence beside it: whoever hands out the game hands out both. A project
that has a font is not given another.

## Icons — none

Studio vendors no icon set. The few signs in the editor are characters of its font or shapes made in code.

## Jolt Physics

Not in this repository: `tools/fetch-dependencies.sh` gets it. By Jorrit Rouwe, under the MIT License. It is compiled
into the gameplay runtime and so into every game; its licence is installed with the SDK and copied beside a finished
game. Why it was chosen is in `docs/DEPENDENCIES.md`.
