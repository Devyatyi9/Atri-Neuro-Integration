<!--
<p align="center">
  <img src="assets/banner.png" alt="ATRI Neuro Integration" width="480">
</p>
-->

# ATRI -My Dear Moments- Neuro-sama Integration

The purpose of this plugin is to allow Neuro-sama, the AI VTuber, to play **ATRI -My Dear Moments-**.

## About

The plugin feeds dialogue, narration, voice/audio context, and timed OP/ED lyrics to the [Neuro SDK](https://github.com/VedalAI/neuro-sdk) and lets Neuro navigate menus, make choices, manage saves, and keep notes in her own notebook - or follow along in co-play observer mode while a player controls the game.

## How to run

- Download the [latest release](https://github.com/Devyatyi9/Atri-Neuro-Integration/releases/latest) archive and extract it into the game folder (next to `ATRI-MyDearMoments-.exe`)
- Start a Neuro API server (Neuro, [Tony](https://github.com/VedalAI/neuro-sdk), [Gary](https://github.com/Govorunb/gary), or Randy)
- Launch **ATRI -My Dear Moments-** (Windows / [Steam](https://store.steampowered.com/app/1230140/))
- To uninstall, remove `version.dll`, `Neuro-Integration.dll`, `neuro-assets/`, and `neuro.ini` from the game folder

## Configuration

- Connects to `ws://localhost:8000` by default (or the `NEURO_WS_URL` environment variable)
- On first launch, creates `neuro.ini` next to the game executable (if missing) - see [integration-assets/neuro.ini.example](integration-assets/neuro.ini.example) for all options (`ws_url`, `observer`, `auto_pause`, `notebook`, `audio_context`, `song_lyrics`)
- Any option can also be passed on the command line as `-neuro-<key>=<value>`

## Building from source

- Requires CMake and Visual Studio (MSVC) with Windows **x86 (Win32)** support
- `git clone --recursive https://github.com/Devyatyi9/Atri-Neuro-Integration`
- `cmake -B build -A Win32 && cmake --build build --config Release`

## License

[MIT](LICENSE)

#
<p align="center">This mod is not affiliated with ATRI -My Dear Moments-, Aniplex, Frontwing, Makura, or VedalAI.</p>
