# Orbit Beat

Orbit Beat is an original C++20 rhythm game built with raylib. It reads `.adofai`-style JSON charts and legacy `pathData`, and natively streams `.flac`, `.mp3`, `.wav`, and `.ogg` audio. Dropped songs are analyzed with a sliding-tempo beat tracker and charted across the full duration with per-beat speed actions. FLAC Vorbis comments and Ogg tags can supply BPM, title, and artist. The built-in practice mode uses a synthesized 8-bar backing loop.

## Build on Windows

Install CMake and a C++20 compiler, then configure and build a Release executable:

```powershell
cmake -S . -B build-rewrite -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build build-rewrite --config Release --parallel
```

raylib and nlohmann/json are fetched by CMake. The executable is `build-rewrite/flac/adofai.exe`.

## Controls

- Any eligible key or mouse button: start, hit, or restart
- Tab: switch between play and editor
- F1: toggle Otto autoplay
- F2: cycle the four built-in showcase charts
- Space in the editor: chart a tile
- Click an angle or editor control to set tile properties
- Click BPM/offset controls to nudge them; use Tap BPM or press T to estimate tempo
- Use 0.5x/2x to scale the generated chart; click the grid control to cycle beats, eighth-notes, and mixed rhythms
- In the editor, drag a waveform beat marker to retime it; press B during playback to add an anchor
- Hold events: press at the start marker and release within the end window
- Drop a `.adofai` chart, audio file, or folder onto the window to load it

The editor exports to `export.adofai` beside the loaded chart (or in the working directory for a new chart).