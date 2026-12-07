# YGOPro Training

A standalone human-vs-AI training client built on YGOPro (`gframe` + `ocgcore`).

## Current state

The client boots into exactly three entries:

- **Training** — choose both decks, starting LP/hand, and start a local duel.
- **Deck** — the existing deck editor.
- **Exit**.

LAN, replay, single-mode puzzles, bot-list and the main-menu version label are hidden/removed from the UI.

Current opponent: an in-process **passive dummy** (`DUEL_TRAINING_PASSIVE` in `ocgcore/common.h`). It ends its main phase and does not activate optional effects or attack. Undo and the statistics panel are planned next; see `patches/` and the project docs.

## Build

Requirements:

- Visual Studio 2022 (MSVC x64) + Windows SDK
- premake 5.0.0
- NASM 3.02 (for libjpeg-turbo)
- Dependency sources in the repository root, using the fixed directory names:
  `lua`, `event`, `freetype`, `jpeg`, `png`, `zlib`, `sqlite3`, `lzma`, `irrlicht`, `miniaudio`
  (plus `miniaudio/external/{ogg,opus,opusfile,vorbis}`)

The dependency sources are not committed. They are the versions used by the upstream CI:

| Directory | Version |
| --- | --- |
| lua | 5.4.8 |
| event | libevent 2.1.13-stable |
| freetype | 2.15.0 |
| jpeg | libjpeg-turbo 3.2.1 |
| png | libpng 1.6.59 |
| zlib | 1.4 |
| sqlite3 | sqlite-amalgamation 3.54.1 |
| lzma | xz 5.8.4 |
| irrlicht | `mercury233/irrlicht` (main) |
| miniaudio | 0.11.26 (`miniaudio_split` + `extras/decoders`) |
| miniaudio/external | ogg 1.3.6, opus 1.6.1, opusfile 0.12, vorbis 1.3.7 |

Then:

```powershell
git submodule update --init script

# Windows resources (ignored by git, copied from resource/)
Copy-Item resource\gframe\ygopro.rc gframe\
Copy-Item resource\gframe\ygopro.ico gframe\

# put premake5.exe in the repository root
.\premake5.exe vs2022 --no-dxsdk --use-simd=avx2
& 'C:\Program Files\Microsoft Visual Studio\2022\Community\MSBuild\Current\Bin\MSBuild.exe' `
  build\YGOPro.sln /m /p:Configuration=Release /p:Platform=x64
```

Output: `bin\release\x64\YGOPro.exe`.

`--no-dxsdk` disables the DirectX 9 driver; the client runs on OpenGL. If you need D3D9, install DirectX SDK (June 2010), set `DXSDK_DIR`, and generate the solution without `--no-dxsdk`.

## Runtime data

The executable expects the usual YGOPro data next to it (or in the working directory):

`cards.cdb`, `script/`, `textures/`, `fonts/`, `sound/`, `strings.conf`, `lflist.conf`, `system.conf`, `deck/`, `expansions/`, `pics/`.

The source repository only contains `cards.cdb`-less code; use the packaged runtime data to run it. Include `pics/` and `sound/` when preparing a Release folder. Sound effects require `enable_sound = 1` in `system.conf`; `sound_volume` controls their volume (0-100).

## Entry

Normal launch shows Training / Deck / Exit.

`YGOPro.exe --training` starts directly in the training setup screen.

## Training undo

During a training duel, the **返回上一步** button below Shuffle Hand rolls back the last whole operation. Summons, attacks, phase changes and effect activation (including its costs, targets and automatic opponent responses) form operations. For an opponent-started chain, the first manual player response is also a checkpoint. Automatic response skips do not create checkpoints.

Undo is available while waiting for a player decision. Repeated undo is supported; making a new choice replaces the discarded future. This version has no redo, saved-session recovery or undo after the duel ends.

The training worker records the initial seed, actual shuffled deck order, training rules, core message batches and every external response, including automatic placement. Undo silently replays a separate core and checks both messages and complete field queries before replacing the live duel. Failed or cancelled reconstruction preserves the current duel and its history. Reconstruction checks cancellation and a 30-second deadline between core calls; a single long-running script cannot be interrupted inside a core call.

Headless integration tests use the repository's `cards.cdb` and `script/`, plus one controlled cost/selection fixture. They cover summon and placement, attack and damage, phase/turn changes, nested costs and targets, actual Reload shuffle/draw, initial shuffle, Ash training rules, opponent-started chains, invalid responses, repeated undo, branching, cancellation and divergent replay. With the Windows source-build dependencies installed:

```powershell
python tests\run_training_undo.py
```

This builds `TrainingUndoTests.exe` without opening the game window. The test project is opt-in through Premake's `--training-tests` option.

## Notes

- `ocgcore/` is vendored in this repository (not a submodule) so the training AI changes are self-contained.
- `script/` remains a submodule (`moecube/ygopro-scripts`).
- The project is based on GPLv2 YGOPro code; see `LICENSE`.
