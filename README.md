# YGO-PRO-Training

A standalone human-vs-AI training client built on YGOPro (`gframe` + `ocgcore`).

## Minimal Light appearance

**Classic** is the default appearance. Switch to **Minimal Light** at the bottom of the main menu for training, deck editing, replays, resource settings and in-duel dialogs; the selection is saved. Minimal duels use a larger orthographic top-down board, flat hands, thin LP bars along the top edge, projected status labels and matching mouse hit testing. Editable palette files ship under `themes/minimal/`. See [appearance notes](docs/ui-appearance.md).

## v0.1.1 lightweight resource linking

First launch opens a built-in resource settings panel. Select an existing original YGOPRO installation; MyCard's default location is only a suggestion. Pictures, field art and audio are read directly from that installation. Card databases, Lua scripts and expansion metadata are also read directly, including ZIP/YPK expansions. Saving the directory only writes a small path configuration. Databases load into memory at startup; scripts are read on demand and cached for the current run, including missing-script results. Restart after updating the original client to refresh loaded data. The original installation is read-only.

Use **Resource settings** on the main menu to change the directory or check whether its resources are available. Changes take effect after restarting. Update-Resources.cmd and the optional PowerShell helper use the same client implementation. See [usage notes](docs/releases/v0.1.1.md) and [implementation and headless testing](docs/resource-linking.md).

Package with `python tools/package_windows.py --version v0.1.1`. The ignored release/v0.1.1 folder contains the small portable app and upload ZIP; it excludes card images, databases, scripts and machine-specific configuration. v0.1 remains available separately.

## v0.1 portable release

The Windows x64 package uses the new character-avatar icon with card and return-arrow badges and includes the card database, images, scripts, fonts and sound effects. Extract the complete folder and start `YGO-PRO-Training.exe`. This build requires AVX2 and uses OpenGL. See [v0.1 release notes](docs/releases/v0.1.md).

After building and preparing runtime data, package the release with:

```powershell
python tools\package_windows.py --version v0.1
```

The packager copies only runtime files, applies clean defaults, includes license notices and writes SHA-256 checksums. Portable applications stay under the ignored `release/v0.1/` directory; upload ZIPs are in `release/v0.1/assets/`. See [the release guide](docs/releasing.md) for browser and GitHub CLI publishing. v0.1 is unsigned; a trusted signing certificate is required to enable the signing pipeline below.

## Current state

The client boots into five entries:

- **Training** — choose both decks, starting LP/hand, and start a local duel.
- **Deck** — the existing deck editor.
- **Replay** — browse and play saved duels.
- **Resource settings** — select the original installation and check/import updates.
- **Exit**.

LAN, single-mode puzzles, bot-list and the main-menu version label are hidden/removed from the UI.

Current opponent: an in-process **passive dummy** (`DUEL_TRAINING_PASSIVE` in `ocgcore/common.h`). It ends its main phase and does not activate optional effects or attack. Training undo is implemented; the statistics panel is planned next. See `patches/` and the project docs.

## Build

Requirements:

- Visual Studio 2022 (MSVC x64) + Windows SDK
- premake 5.0.0
- NASM 3.02 (for libjpeg-turbo)
- Dependency sources in the repository root, using the fixed directory names:
  `lua`, `event`, `freetype`, `jpeg`, `png`, `zlib`, `sqlite3`, `lzma`, `irrlicht`, `miniaudio`
  (plus `miniaudio/external/{ogg,opus,opusfile,vorbis}`)

The dependency sources are not committed. The exact archive SHA256 values and source commits used by the Windows build are pinned in `tools/windows-dependencies.json`:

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
| irrlicht | `mercury233/irrlicht` at `f213a81784a45b9adac6cec536e8f91acab1a4c0` |
| miniaudio | 0.11.26 (`miniaudio_split` + `extras/decoders`) |
| miniaudio/external | ogg 1.3.6, opus 1.6.1, opusfile 0.12, vorbis 1.3.7 |

Then run from the repository root (Python 3.11+):

```powershell
git submodule update --init script
python tools/setup_windows.py
python tools/build_windows.py

# Prepare small runtime assets; the original installation is read only.
python tools/prepare_windows_runtime.py --source 'C:\Path\To\OriginalYGOPRO'
python tools/package_windows.py --version v0.1.1 --output release/windows-preview
```

Setup installs project-local Premake/NASM and dependency sources from the lock file. Windows resources compile directly from the tracked files in `resource/gframe/`; no manual icon copies are needed. Both build and packaging verify all embedded icon images against the tracked ICO. See [the Windows build guide](docs/windows-build.md).

Output: `bin\release\x64\YGO-PRO-Training.exe`.

`--no-dxsdk` disables the DirectX 9 driver; the client runs on OpenGL. If you need D3D9, install DirectX SDK (June 2010), set `DXSDK_DIR`, and generate the solution without `--no-dxsdk`.

## Windows code signing

`tools/sign_windows.py` signs an executable with an explicitly selected certificate already installed in the Windows certificate store. The Windows SDK supplies SignTool. No private key or password is saved in this repository, exported, or passed on the command line.

Obtain a publicly trusted **Code Signing** certificate from a certificate authority, or configure a supported hardware-backed signing provider. Follow that provider's enrollment and key-storage instructions. A self-signed or enterprise test certificate does not establish public publisher trust. This script rejects self-signed and known test-CA chains; local chain validation alone cannot prove that every other PC will trust a certificate. Do not add development CA certificates to users' trusted roots as a distribution workaround.

Select the certificate using its thumbprint, then run a read-only preflight:

```powershell
$env:YGOPRO_SIGN_CERT_SHA1 = 'YOUR_40_CHARACTER_CERTIFICATE_THUMBPRINT'
python tools\sign_windows.py --check
```

For a certificate in the machine store, also set `YGOPRO_SIGN_CERT_STORE=LocalMachine` (the default is `CurrentUser`). `YGOPRO_SIGNTOOL` optionally specifies a SignTool path. `YGOPRO_SIGN_TIMESTAMP_URL` optionally overrides the RFC 3161 timestamp service; the default is DigiCert's timestamp service. Signing sends a digest to the timestamp service.

Sign an existing build:

```powershell
python tools\sign_windows.py bin\release\x64\YGO-PRO-Training.exe
```

Or require signing at the end of every build by generating the VS solution with:

```powershell
.\premake5.exe vs2022 --no-dxsdk --use-simd=avx2 --sign-windows
```

Build the generated solution as usual. The committed `tools/build_windows.py` wrapper also accepts `--sign`. Missing certificates, signing failures and verification failures stop a signed build; there is no unsigned fallback. Normal builds remain available without `--sign-windows`.

SignTool uses SHA-256 for the file digest and the RFC 3161 timestamp digest. The script signs a temporary copy, verifies Windows Authenticode trust, the selected signer and the timestamp, and only then replaces the original EXE. Leave signing until after the last binary/resource edit. Sign an installer separately if one is introduced. Signing identifies the publisher and protects file integrity; it does not guarantee that SmartScreen will immediately recognize a new application.

Run signing-pipeline tests without a real certificate or changes to Windows trust:

```powershell
python -m unittest discover -s tests -p test_windows_signing.py -v
```

## Runtime data

The executable expects the usual YGOPro data next to it (or in the working directory):

`cards.cdb`, `script/`, `textures/`, `fonts/`, `sound/`, `strings.conf`, `lflist.conf`, `system.conf`, `deck/`, `expansions/`, `pics/`.

The source repository only contains `cards.cdb`-less code; use the packaged runtime data to run it. Include `pics/` and `sound/` when preparing a Release folder. Sound effects require `enable_sound = 1` in `system.conf`; `sound_volume` controls their volume (0-100).

## Entry

Normal launch shows Training / Deck / Replay / Exit.

`YGO-PRO-Training.exe --training` starts directly in the training setup screen.

## Training undo

During a training duel, the **返回上一步** button below Shuffle Hand rolls back the last whole operation. Summons, attacks, phase changes and effect activation (including its costs, targets and automatic opponent responses) form operations. For an opponent-started chain, the first manual player response is also a checkpoint. Automatic response skips do not create checkpoints.

Undo is available while waiting for a player decision. Repeated undo is supported; making a new choice replaces the discarded future. This version has no redo, saved-session recovery or undo after the duel ends.

The training worker records the initial seed, actual shuffled deck order, training rules, core message batches and every external response, including automatic placement. Undo silently replays a separate core and checks both messages and complete field queries before replacing the live duel. Failed or cancelled reconstruction preserves the current duel and its history. Reconstruction checks cancellation and a 30-second deadline between core calls; a single long-running script cannot be interrupted inside a core call.

Headless integration tests use the repository's `cards.cdb` and `script/`, plus one controlled cost/selection fixture. They cover summon and placement, attack and damage, phase/turn changes, nested costs and targets, actual Reload shuffle/draw, initial shuffle, Ash training rules, opponent-started chains, invalid responses, repeated undo, branching, cancellation and divergent replay. With the Windows source-build dependencies installed:

```powershell
python tests\run_training_undo.py
```

This builds `TrainingUndoTests.exe` without opening the game window. The test project is opt-in through Premake's `--training-tests` option.

## Training replays

Leaving or finishing a training duel opens the replay save panel. Save it with a name or cancel, then return to training setup. Saved `.yrp` files appear in the main menu's Replay browser.

Training recordings preserve the initial random seed, actual deck order, each player's starting hand, training rules and the current response history. After undo, only the new branch is recorded. Playback supports the existing pause, step and restart controls. Training recordings use a versioned extension and require this training client; existing normal replays remain supported.

The headless tests also save and reopen real replay files, compare every core message and the final field, check replay restart, and cover initial surrender, asymmetric hands, shuffled decks, target selection, damage, automatic hand traps and undo branches.

## Notes

- `ocgcore/` is vendored in this repository (not a submodule) so the training AI changes are self-contained.
- `script/` remains a submodule (`moecube/ygopro-scripts`).
- The project is based on GPLv2 YGOPro code; see `LICENSE`.
