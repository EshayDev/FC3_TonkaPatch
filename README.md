# FC3_TonkaPatch

**TonkaPatch** is an ASI plugin for Far Cry 3 (2012) that can:

- Allow up to 4 GB of address space on 64-bit Windows.
- Skip the startup videos.
- Replace hardware detection to reduce startup time and screen flicker.
- Limit the game's worker threads on CPUs with many cores.
- Prevent startup hangs on high-thread-count CPUs.
- Spread worker threads across physical CPU cores.
- Remove the camera speed limit on fast mouse movements.
- Lower the sensitivity slider range for high-DPI mice.
- Skip the automatic online check when opening Challenges on the map.
- Sharpen textures at steep viewing angles with 16x anisotropic filtering in DirectX 11.
- Reduce excessive darkening on distant terrain in DirectX 11.
- Allow outpost resets before completing the campaign.
- Restore the Cannon revolver and Testing Unit mission offline.
- Skip animations when looting bodies, skinning animals and gathering plants.

## Installation and Config

Place `FC3_TonkaPatch.asi`, `FC3_TonkaPatch.ini` and the included DLLs beside the game's executable.

Configure settings in `FC3_TonkaPatch.ini`.

## Building

Requires CMake 3.28 or newer, Git, and Visual Studio 2026 with the C++ tools, Windows SDK and Clang (ClangCL) components.

```powershell
cmake --preset windows-x86-release
cmake --build --preset windows-x86-release
cmake --install build/x86 --config Release --prefix out
```

## Acknowledgements

- [PlayDay](https://github.com/playday3008) for [PatchFix](https://github.com/playday3008/PatchFix).
- [lnx00](https://github.com/lnx00) for [game-patches](https://github.com/lnx00/game-patches).
- [KillianModz](https://www.nexusmods.com/profile/KillianModz) for [Ambient Occlusion and Shader Fix](https://www.nexusmods.com/farcry3/mods/324).
- [iCARUS](https://www.nexusmods.com/profile/Nessuno00) for [CPU FIXER](https://www.nexusmods.com/farcry3/mods/427).
- [Jackey528](https://www.nexusmods.com/profile/Jackey528) for [SMT Fix](https://www.nexusmods.com/farcry3/mods/471) and [Reset Outposts Anytime](https://www.nexusmods.com/farcry3/mods/472).
- [Dzert14](https://www.nexusmods.com/profile/Dzert14) for [Skip Looting Animation](https://www.nexusmods.com/farcry3/mods/271).
- [Spaceman1984](https://www.nexusmods.com/profile/Spaceman1984) for [Ubisoft Connect Rewards Unlocker](https://www.nexusmods.com/farcry3/mods/234).
- [Gametism](https://www.nexusmods.com/profile/Gametism) for [No-Intro](https://www.nexusmods.com/farcry3/mods/460).
- [ThirteenAG](https://github.com/ThirteenAG) for [Ultimate ASI Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader).
- [metayeti](https://github.com/metayeti) for [mINI](https://github.com/metayeti/mINI).
- [gabime](https://github.com/gabime) for [spdlog](https://github.com/gabime/spdlog).
