# Third-party notices

OGSR Co-op is built on the [OGSR Engine](https://github.com/OGSR/OGSR-Engine), itself based on the
X-Ray engine source by GSC Game World. Its terms are in [`engine/LICENSE.md`](engine/LICENSE.md):
redistribution in source or binary form is allowed with the notice kept, **never for commercial
purposes**.

The engine uses these components. *Fetched* ones are downloaded at build time by
`tools/get_components.sh` (pinned there) and are not in this repository; the others are in
`engine/3rd_party/Src/` or the engine source, with their licence files where upstream ships one.

| Component | Licence | In the repo |
| --- | --- | --- |
| [AMD FidelityFX FSR 2](https://github.com/GPUOpen-Effects/FidelityFX-FSR2) | MIT | `engine/3rd_party/Src/AMD_FSR2/LICENSE.txt` |
| [DirectXTex](https://github.com/microsoft/DirectXTex), [DirectXMesh](https://github.com/microsoft/DirectXMesh), [DirectXMath](https://github.com/microsoft/DirectXMath) | MIT | fetched |
| Discord RPC | MIT | `engine/3rd_party/Src/DiscordRPC/` |
| [NVIDIA DLSS](https://github.com/NVIDIA/DLSS) | NVIDIA RTX SDK licence | fetched |
| [OpenAL Soft](https://github.com/kcat/openal-soft) | LGPL-2.0-or-later | `engine/3rd_party/Src/OpenAL_Soft/COPYING` |
| [RenderDoc](https://github.com/baldurk/renderdoc) API header | MIT | `engine/3rd_party/Src/RenderDoc/` |
| [Xiph](https://xiph.org/) libogg, libvorbis, libtheora | BSD-3-Clause | `engine/3rd_party/Src/Xiph/*/COPYING` |
| [concurrentqueue](https://github.com/cameron314/concurrentqueue) | BSD-2-Clause or Boost | fetched |
| [cpputils](https://github.com/tzcnt/cpputils) | see upstream | fetched |
| D3DX (DirectX SDK) | Microsoft DirectX SDK licence | `engine/3rd_party/Src/d3dx/` |
| EAX | Creative Labs EAX SDK | `engine/3rd_party/Src/eax/` |
| [Dear ImGui](https://github.com/ocornut/imgui) | MIT | `engine/3rd_party/Src/imgui/LICENSE.txt` |
| [squashfs-tools-ng](https://github.com/AgentD/squashfs-tools-ng) (libsquashfs) | LGPL-3.0-or-later | fetched |
| [LZ4](https://github.com/lz4/lz4) | BSD-2-Clause (library) | fetched |
| [LZO](https://www.oberhumer.com/opensource/lzo/) | GPL-2.0-or-later | `engine/3rd_party/Src/lzo/` |
| [mimalloc](https://github.com/microsoft/mimalloc) | MIT | fetched |
| [ODE](https://www.ode.org/) | BSD-3-Clause or LGPL-2.1 | `engine/3rd_party/Src/ode/` |
| [ReShade](https://github.com/crosire/reshade) add-on API | BSD-3-Clause | `engine/3rd_party/Src/reshade/` |
| [Tracy](https://github.com/wolfpld/tracy) | BSD-3-Clause | `engine/3rd_party/Src/tracy/LICENSE` |
| [Zstandard](https://github.com/facebook/zstd) | BSD-3-Clause or GPL-2.0 | fetched |
| [ENet](https://github.com/lsalzman/enet) | MIT | `engine/ogsr_engine/xr_3da/enet/LICENSE` |
| Steamworks API (`steam_api64.dll`, shipped) | Valve Steamworks SDK licence | `engine/redist/` |

S.T.A.L.K.E.R. and its assets belong to GSC Game World; the Gunslinger mod belongs to its authors.
This repository contains no game assets.
