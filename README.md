# JXP-Renderer

Per-app graphics optimisation for rooted Android — delivered as a Magisk module.

A small native **EGL/Vulkan shim** is injected into the apps you choose. It
forwards every call to the real driver and only intercepts the present path, so
you get:

| Feature | What it does |
|---|---|
| **Frame pacing** | throttles `eglSwapBuffers` / `vkQueuePresentKHR` to a fixed target (30–120 fps) instead of the driver's default |
| **Resolution scaling** | shrinks the app's own render buffers (`ANativeWindow_setBuffersGeometry`); the compositor upscales back to panel size — cheaper fragment work |
| **Sharpen (experimental)** | GLES3 unsharp-mask pass at present time; auto-disables itself if the driver rejects it |

Plus a **native manager daemon**, a **CLI** (`jxp`), and a **Magisk WebUI** to
drive it.

> **Scope:** frame pacing, internal resolution scaling and sharpening. It does
> not touch game data, memory or network state — it only changes how frames are
> presented and rendered, and only inside apps you explicitly enable.

---

## How it works

```
  ┌──────────── app process ─────────────┐
  │  game / app                          │
  │     │  dlopen("libEGL.so")           │
  │     ▼                                │
  │  [ libEGL.so ]  ← our shim           │  ← injected into the app's own
  │     │  forwards everything else      │     nativeLibraryDir only
  │     ▼                                │
  │  /system/lib64/libEGL.so (real)      │
  └──────────────────────────────────────┘
              ▲
              │ reads config.json (mtime+size hot reload, ≤4 checks/sec)
  ┌───────────┴───────────┐
  │  jxp-mgr (root daemon)│ ← single writer of the config, does injection
  └───────────────────────┘
        ▲                ▲
        │ @jxp_renderer  │ shell_exec
   [ jxp CLI ]      [ Magisk WebUI ]
```

**Why it is safe:**

* The shim is copied into the **target app's own lib directory**, never over
  `/system/lib64/libEGL.so`. If the shim misbehaves, only that one app is
  affected — `system_server` and `SurfaceFlinger` keep running, so there is no
  bootloop path.
* Every unintercepted symbol is forwarded to the **real driver loaded by
  absolute path**, so the graphics stack keeps working.
* Uninstalling removes the shim from every configured app. Nothing on the
  system image was ever modified.

---

## Requirements

* Android 8.0+ (`minSdk 26`), Magisk 24+
* arm64 or armv7 device (built for both)
* Root (Magisk)

---

## Install

**Ready-made module zip:** grab `JXP-Renderer-v0.1.0.zip` from the
[latest release](../../releases/latest) — it is built and verified by CI for
both `arm64-v8a` and `armeabi-v7a`.

1. Magisk app → Modules → *Install from storage* → pick the zip → reboot
2. Magisk app → JXP Renderer (WebUI), the **JXP Manager APK**, or a root shell:

```sh
su -c 'jxp help'
```

The manager APK ships in the same release (`JXP-Manager-<ver>.apk`) — install
it like any APK, grant Magisk *su* on first launch, and manage everything
without opening Magisk.

Building it yourself is optional — see [Building](#building).

---

## Usage

### WebUI

Magisk → Modules → **JXP Renderer**. Add an app (start typing the package name),
then toggle and tune each feature per app.

### APK (JXP Manager)

`JXP-Manager-<ver>.apk` — a tiny root front-end that drives the module's own
`jxp-ctl` over a persistent su shell (no permissions, no network, no service).
It shows daemon status, has an installed-apps picker with search, per-app
sliders for frame pacing (30–120 fps), resolution scale (0.25–1.0) and
sharpening (0–1), an on/off switch per target and a daemon-log viewer.
It is built in CI alongside the module and carries no Gradle/AndroidX
dependencies — `scripts/build-apk.sh` does `aapt2 → javac → d8 → zipalign →
apksigner` directly.

### CLI

```sh
jxp status                    # daemon + configured targets
jxp packages                  # list installed packages
jxp enable  com.tencent.ig    # add target + inject the shim
jxp fps     com.tencent.ig 60 # frame pacing target
jxp scale   com.tencent.ig 0.75
jxp sharpen com.tencent.ig 0.4
jxp reset   com.tencent.ig    # drop all settings for a package
jxp disable com.tencent.ig    # turn off without removing config
jxp inject  com.tencent.ig    # re-inject the shim
jxp remove  com.tencent.ig    # remove the shim from the app
jxp on | off                  # global master switch
jxp config                    # dump the config JSON
jxp log [n]                   # daemon log
jxp service restart           # restart the daemon
```

Restart the app (force-stop it) after enabling a target for the first time —
the shim is loaded at process start. `jxp enable` does this for you.

App **updates** wipe the app's native library directory, so the module runs a
small watcher (`jxp-watch.sh`) that notices package changes and re-injects the
shim automatically (log: `/data/local/tmp/jxp_renderer/watch.log`).

---

## Configuration

`/data/local/tmp/jxp_renderer/config.json` (owned by the daemon; edit it through
the CLI/WebUI, or restart the daemon after manual edits):

```jsonc
{
  "version": 1,
  "global": { "enabled": true, "log_level": 1 },
  "defaults": {
    "frame_pacing":     { "enabled": false, "target_fps": 60 },
    "resolution_scale": { "enabled": false, "scale": 0.75 },
    "postfx":           { "enabled": false, "sharpen": 0.4, "upscale": false }
  },
  "targets": {
    "com.tencent.ig": {
      "enabled": true,
      "frame_pacing":     { "enabled": true, "target_fps": 60 },
      "resolution_scale": { "enabled": true, "scale": 0.75 },
      "postfx":           { "enabled": true, "sharpen": 0.35 }
    }
  }
}
```

Rules:

* a package **not listed** (or with `"enabled": false`) runs in **pure passthrough**
* a target with **no enabled feature** also passes through
* `defaults` are inherited when a target omits a feature
* `scale` is clamped to **0.25 – 1.0**, `sharpen` to **0.0 – 1.0**
* `global.enabled: false` disables everything at once

---

## Building

### Locally (needs an NDK)

```sh
export ANDROID_NDK_HOME=/path/to/ndk
scripts/build.sh              # compiles arm64+armv7 and writes dist/*.zip
```

### APK

```sh
export ANDROID_HOME=/path/to/sdk   # platforms;android-34 + build-tools
export JAVA_HOME=/path/to/jdk-17
scripts/build-apk.sh               # writes dist/JXP-Manager-<ver>.apk
```

### Without an NDK — tests only

```sh
scripts/build.sh --host       # compiles the shim for Linux and runs the tests
```

### GitHub Actions

`.github/workflows/build.yml` runs on every push and is green:

1. **host-tests** — regenerates the trampolines (fails if they are stale),
   checks `Android.mk` is safe for ndk-build, runs the 13-case behavioural suite
   (shim + config + a 41-assertion daemon protocol test), compiles the daemon
   and smoke-tests it, drives all 16 WebUI actions through a real PHP interpreter
   against that daemon, and syntax-checks every shell script
2. **build-module** — installs the NDK 27.2.12479018, builds `arm64-v8a` +
   `armeabi-v7a`, verifies the exported entry points and the ELF machine types,
   and uploads the flashable zip (attached to the release on `v*` tags)

So: push the branch, open the *Actions* tab, download `JXP-Renderer-module`.

> A zip built **without** an NDK contains no binaries and will not work.
> `scripts/build.sh` now refuses to produce one unless you pass `--zip-only`
> or set `JXP_ALLOW_NO_BINARIES=1`.

---

## Repository layout

```
native/
  include/jxp_common.h      shared types, logging, config paths
  src/common/               minimal JSON parser + config resolver
  src/shim/                 the shim: EGL/Vulkan interception + trampolines
  src/mgr/                  jxp-mgr (daemon) and jxp-ctl (client)
  tools/                    trampoline + export-map generators, export lists
  shaders/                  GLSL for the experimental post-fx
  tests/                    host-side behavioural test suite (no NDK needed)
module/                     the Magisk module itself
  bin/                      jxp CLI, daemon control, injection
  webroot/                  WebUI (HTML/CSS/JS + PHP bridge)
apk/                        the JXP Manager APK (no Gradle; built by CI)
scripts/                    build + packaging
.github/workflows/          CI
```

---

## Testing

`native/tests` exercises the **real** shim on a normal Linux box by preloading
it in front of a fake `libEGL.so` / `libandroid.so`:

```sh
make -C native/tests check
```

13 cases, covering:

* the **shim** — forwarding of every trampoline, per-package resolution
  (active / passthrough / disabled / clamping), frame-pacing accuracy,
  resolution scaling through `ANativeWindow_setBuffersGeometry`, config hot
  reload, and survival of malformed or missing config
* the **daemon protocol** (`daemon_test.c`, 41 assertions against the real
  daemon over its real UNIX socket) — `SET` in all three quoting styles,
  rejection of 13 malformed package names, acceptance of legitimate ones, proof
  that rejected names never reach the config file, and every other command
* the **config/JSON unit tests**

```sh
php scripts/test-webui-backend.php module/webroot/backend.php /tmp/jxpweb
```

drives all 16 WebUI actions through a real PHP interpreter against a real daemon
and checks every response, including that 7 hostile package names are rejected.

---

## Troubleshooting

| Symptom | What to check |
|---|---|
| nothing changes in the app | the app must be **force-stopped** and restarted after `jxp enable` |
| `jxp: daemon not running` | `su -c 'sh /data/adb/modules/jxp_renderer/bin/jxp-service.sh start'` |
| app crashes on launch | `jxp remove <pkg>` (or uninstall the module); the crash is confined to that app |
| scaling has no effect | check `logcat -s JXP-Renderer`; some games re-create their window and need `jxp inject <pkg>` again |
| settings reset after a game update | the watcher re-injects within ~90s; force it with `jxp inject <pkg>` |
| Vulkan game ignores settings | the app may not go through `vkGetDeviceProcAddr`; report the game and we can extend the interception |

Logs: `su -c 'jxp log'`, `logcat -s JXP-Renderer`.

---

## Notes on safety

* Injection is **per app**, into that app's own directory. Nothing global is
  replaced.
* The shim forwards to the real driver by absolute path; if it cannot resolve
  the driver it returns neutral values instead of crashing.
* Post-fx is disabled automatically on the first GL error, so a driver quirk
  cannot wedge an app.
* `uninstall.sh` removes every injected copy and stops the daemon.

## License

Apache-2.0.
