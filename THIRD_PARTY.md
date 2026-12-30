# Third-party software

Phantasy Star Nova Recomp's own code is free software under the GNU General Public License, version 2 or (at your
option) any later version (`LICENSE`). Its engine began as [Project Nativ](https://github.com/TheLostPantheon/nativ) by
TheLostPantheon, under the same licence. It includes or installs the software below, and parts of it are ported from the projects
listed under "Ported from". Each keeps its own licence, whose text travels with it.

## In this repository

| Software | Version | Licence | Where |
|---|---|---|---|
| [Dear ImGui](https://github.com/ocornut/imgui) | 1.92.9b | MIT | `third_party/imgui/` (`LICENSE.txt`) |
| [stb_image and stb_image_write](https://github.com/nothings/stb) | 2.28 and 1.16 | MIT or public domain, your choice | `third_party/stb/` (the licence closes each header) |
| [LibAtrac9](https://github.com/Thealexbarney/LibAtrac9) | | MIT | `third_party/libatrac9/` (`LICENSE`) |
| [Monocypher](https://monocypher.org) | 4.0.2 | BSD 2-clause or CC0, your choice | `third_party/monocypher/` (`LICENCE.md`) |
| [AMD FidelityFX SDK](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK): FSR 3.1's upscaler shaders | v1.1.4 | MIT | `third_party/fidelityfx/` (`LICENSE.txt`); compiled into `runtime/gfx/fsr_shaders.h` |
| HE-VAG coefficients from [vgmstream](https://github.com/vgmstream/vgmstream) | | ISC | `third_party/hevag/hevag_coefs.h` (in its header) |
| [Input Prompts](https://kenney.nl/assets/input-prompts) by Kenney: the touch card's button icons | 1.5A | CC0 1.0 | `third_party/kenney-prompts/` (`License.txt`; `make.py` packs `prompts.png` from it) |
| [Noto Sans](https://github.com/notofonts/latin-greek-cyrillic) ExtraCondensed Medium (Phantasy Star Nova's English font) and Medium (its boot notice) | 2.015 | SIL Open Font License 1.1 | `packs/PCSG00351/english/fonts/` (`OFL.txt`) |
| [PSNova PC Overhaul](https://github.com/caesarnothere/PSNova-PC-Overhaul) by caesarnothere: Phantasy Star Nova's keyboard and mouse controls, mouse camera, weapon wheel, mouse in menus and PC HUD (its mouse camera, weapon actions, weapon wheel, key pictures and mouse in menus are built into the game: `packs/PCSG00351/pcplay.c`, `wheel.c`, `key_icons.c`, `nova_menu.c`, `nova_layout.c`, docs/psnova/controls.md and pc-overhaul.md) | 0.1.0 beta, commit `94e0fa5` | GPL 2.0 | `third_party/psnova-pc-overhaul/` (`LICENSE`, `SOURCE.md`) |

## Ported from

Written after these projects' code, which the files credit in their headers.

| Here | Ported from | Licence |
|---|---|---|
| `decrypt/vitadecrypt/` `keys.py`, `sce_self.py`, `pkg.py`, `pup.py`, `sfo.py` | [Vita3K](https://github.com/Vita3K/Vita3K)'s `packages/` | GPL 2.0 or later |
| the key values and SELF/PUP handling Vita3K credits | [TeamMolecule's sceutils](https://github.com/TeamMolecule/sceutils) | MIT |
| the PKG format Vita3K credits | [pkg2zip](https://github.com/mmozeiko/pkg2zip) | Unlicense |
| `decrypt/vitadecrypt/pfs.py` | [psvpfstools](https://github.com/motoharu-gosuto/psvpfstools) and Vita3K's [psvpfsparser](https://github.com/Vita3K/psvpfsparser) | none published |
| `decrypt/nidmap.tsv` (function names by NID) | [VitaSDK's NID database](https://github.com/vitasdk/vita-headers) | MIT |
| the F1 panel: `runtime/platform/load_win32.c` (the PC's load and the GPU's sensors) and its arrangement in `runtime/ui/overlay.cpp` | [TOTK-recomp](https://github.com/valentderah/totk-pc-recomp) by Valiantsin Dzerakh | MIT (`third_party/f1-panel/LICENSE.txt`) |
| the NVIDIA sensor calls TOTK-recomp credits | [SavageWindRecomp](https://github.com/Revivedx/SavageWindRecomp) by Revivedx, its contributors and Peiikai | MIT (same file) |
| the AMD sensor declarations TOTK-recomp credits | [AMD Display Library](https://github.com/GPUOpen-LibrariesAndSDKs/display-library) | MIT (same file) |

## Installed with it

The install scripts (`dev/macos-install.sh`, `dev/linux-install.sh`, `dev/windows-install.sh`) add these, so a
player's machine needs nothing else. Each sits in the install with its licence (on a Mac the install is inside the app:
`Phantasy Star Nova Recomp.app/Contents/Resources/`).

| Software | Version | Licence | Where in an install |
|---|---|---|---|
| [SDL](https://libsdl.org) | 3.4.16 | zlib | `toolchain/SDL3/share/licenses/SDL3/` |
| [FFmpeg](https://ffmpeg.org): libavcodec and libavutil, the H.264 decoder only | 7.1.1 | LGPL 2.1 or later | `toolchain/ffmpeg/share/licenses/`, with where its unmodified source is |
| [SPIRV-Cross](https://github.com/KhronosGroup/SPIRV-Cross) (macOS) | vulkan-sdk-1.4.363.0 | Apache 2.0 | `toolchain/spirv-cross/share/licenses/` |
| [Zig](https://ziglang.org), its Clang and LLVM (Linux) | 0.15.2 | MIT; LLVM: Apache 2.0 with LLVM exceptions | `toolchain/zig/` |
| [zlib](https://zlib.net) (Linux, Windows) | 1.3.1 | zlib | `toolchain/zlib/share/licenses/` |
| [llvm-mingw](https://github.com/mstorsjo/llvm-mingw), its Clang, LLVM and mingw-w64 (Windows) | 20261006 | ISC; LLVM: Apache 2.0 with LLVM exceptions; mingw-w64: ZPL and public domain | `toolchain/llvm-mingw/` |
| [AppImage's runtime](https://github.com/AppImage/type2-runtime) (Linux) | 20251108 | MIT; it includes libfuse 3 (LGPL 2.1) and squashfuse (BSD 2-clause) | the start of the `.AppImage` file |
| [Python](https://www.python.org), from [python-build-standalone](https://github.com/astral-sh/python-build-standalone) | 3.13.17 | PSF, and its parts' own | `python/` |
| [Capstone](https://www.capstone-engine.org) | 5.0.9 | BSD 3-clause | `python/`, installed by pip with its licence |
| [PyCryptodome](https://www.pycryptodome.org) | 3.24.0 | BSD 2-clause, parts public domain | `python/`, installed by pip with its licence |

The build links FFmpeg's libraries into each game on your own machine, from these unmodified builds. On macOS,
Apple's Command Line Tools (the compiler and SDK) come from Apple and are not part of it.
