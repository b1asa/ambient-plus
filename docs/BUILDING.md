# Building Ambient+

Ambient+ builds on a Mac.

```sh
source tools/dev-env.sh    # sets up the tools and paths below
./build.sh                 # makes the packages in dist/
./build.sh test            # builds, then runs every test (about 45 seconds)
```

## What it needs

- git, python3, openssl, zip, unzip, a JDK, and the Android SDK (build-tools and `platforms;android-19`).
- zig and numpy. `tools/dev-env.sh` installs both in a Python environment outside the project.
- A checkout of [HMG-API](https://github.com/Open-HMG/HMG-API) beside this folder, or at `HMGAPI_DIR`.
- Two signing keys: the author key (`HMGAPI_KEY`; `Signing keygen <file>` in HMG-API makes one) and the app keystore
  (`AP_APP_KEYSTORE`). Keep them outside the repository, and back them up: only a package signed with the same author key
  installs as an update.

tinyalsa and stb_image are fetched at fixed commits (see [NOTICE](../NOTICE)). The source package already holds them, so
building from it needs no network.

## Where things are

| Folder | What's in it |
|---|---|
| `src/` | The service, in C: sound, beats, album colours, the car's readings and the lamp. `ambientd.h` is what the files share |
| `app/` | The Android app, in Java |
| `hooks/` | The album-art hooks for the CarPlay and Android Auto apps |
| `mod/` | The HMG-API mod: `mod.json`, its settings page and scripts |
| `nemesis/` | The NEMESIS package: `NEMESIS.data`, its service and install scripts |
| `presets/` | The built-in presets, one `key=value` file each |
| `test/`, `tools/` | Tests, and build and developer tools |

The service and the app are each built twice, for HMG-API and for NEMESIS.

## More tests

| Command | What it checks |
|---|---|
| `test/safety_check.sh` | The service under strain: memory, damaged covers, nonsense settings, a failing lamp helper (about 3½ minutes) |
| `test/nemesis_emulator_test.sh` | Installing, updating and removing the NEMESIS package, in the Android emulator |
| `test/player_emulator_test.sh` | Album art from other players, in the Android emulator |
| `test/lower_emulator_test.sh` | The lower door light of cars that have one, with a pretend car service, in the Android emulator |
| `tools/linux-test.sh` | The album-art decoder on Linux (Docker or colima) |

The emulator runs Android 6 and the car Android 4.4.2, so it doesn't replace a try in the car.

## Useful tools

- `tools/preview.py` plays a song in the browser beside what the light would do.
- `tools/lamp_video.py` measures the light's delay from a phone video of the timing test.
- `tools/loadpreset.sh <name>` loads a preset onto the head unit over adb. It writes to the car.
- `build/ambientd-host --analyze SONG [SETTINGS_DIR] [COVER]` prints every lamp command a song would send. `./build.sh test`
  builds it.

## Contributing

- Turn on the commit hook once: `git config core.hooksPath .githooks`. It checks that the README still matches the app.
- Start every new source file with `SPDX-License-Identifier: GPL-3.0-or-later`.

## Releasing

1. Set the version in `VERSION`, the only place it's set.
2. If the app looks different, retake the screenshots with `tools/screenshots.sh`.
3. Run `./build.sh test`, `test/safety_check.sh` and `python3 test/readme_check.py --strict`.
4. Test it in the car.
5. Run `./build.sh`, and publish the four install files with the source package.
