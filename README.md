# ZephyrDB Example

[![build](https://img.shields.io/github/actions/workflow/status/beriberikix/zephyrdb-example/build.yml?branch=main&label=build)](https://github.com/beriberikix/zephyrdb-example/actions/workflows/build.yml)

A standalone Zephyr application demonstrating
[ZephyrDB](https://github.com/beriberikix/zephyrdb) — an embedded multi-model
database for Zephyr RTOS.

This example exercises ZephyrDB features on `native_sim`:

- **KV** — set, get, delete, and iterate keys (ZMS backend)
- **Product parameters** — a defaults table seeded by `zdb_init()`, changed at
  runtime through the string API, then put back with a factory reset
  (`zdb_kv_reset_namespace`)
- **Time-series** — append, flush, and aggregate query (LittleFS backend)
- **Newest-first reads** — a descending cursor for "what happened most
  recently" without walking the whole stream
- **Resumable draining** — a consumed watermark, so a restart picks up where
  the last run stopped instead of resending everything
- **Document** — create, set fields, save, delete, and export as a FlatBuffer
  (LittleFS backend)
- **Eventing** — callback listeners for KV, TS, DOC and instance-level events
  (lifecycle and health), plus zbus channel reads
- **Shell** — the interactive `zdb` command tree over all three models
- **Health & Stats** — query, export, validate, and reset statistics

Timestamps continue where the previous run stopped: the next base is kept in
KV, because uptime restarts at zero on every boot and a device without a
real-time clock has to solve that somehow.

A `boards/native_sim.overlay` adds a 256 KB LittleFS partition on the
simulated flash and an fstab automount at `/lfs`, enabling the TS and DOC
backends without any manual mount step.

## Prerequisites

- [Zephyr SDK](https://docs.zephyrproject.org/latest/develop/getting_started/)
  installed and on your PATH
- [uv](https://docs.astral.sh/uv/) for Python environment management
- A Linux host (the `native_sim` board does not build on macOS or Windows)

Dependencies are pinned in `west.yml`: Zephyr v4.4.3, ZephyrDB
[v0.8.0](https://github.com/beriberikix/zephyrdb/releases/tag/v0.8.0), and a
fixed flatcc-zephyr revision, so builds are reproducible. Update the pins
deliberately when moving to newer releases.

The example also builds on Zephyr v4.5.1, which needs CMake 3.28 or newer: set
the `zephyr` revision in `west.yml` and run `west update`. CI runs both
versions. See ZephyrDB's
[Zephyr compatibility guide](https://github.com/beriberikix/zephyrdb/blob/main/docs/compatibility.md)
for every supported release.

## Setup

```bash
# Create a Python venv and install west
uv venv .venv
source .venv/bin/activate
uv pip install west pyelftools jsonschema

# Initialize the west workspace and fetch dependencies
west init -l .
west update
```

## Build

```bash
west build -b native_sim -p
```

## Run

```bash
./build/zephyr/zephyr.exe
```

Or build and check its output the way CI does:

```bash
python3 "$ZEPHYR_BASE/scripts/twister" -T . -p native_sim -v --inline-logs
```

After the demo output finishes, the app enters an interactive shell. Try:

```
zdb info
zdb health
zdb kv list demo
zdb ts read metrics
```

The document demo deletes `users/u100` on its way out, so make one to poke at:

```
zdb doc create users u200
zdb doc set str users u200 name ada
zdb doc get users u200
```

`zdb info` reports the enabled models, the active backends, and the bounds
this build was compiled with. Every subtree also responds to `-h`, and
`<TAB>` completes each command's keywords. The full command reference is the
[Shell Guide](https://github.com/beriberikix/zephyrdb/blob/main/docs/shell.md).

## Project Structure

```
.
├── boards/
│   └── native_sim.overlay  # Flash partition + LittleFS fstab automount
├── CMakeLists.txt           # Zephyr app build config
├── prj.conf                 # Kconfig: KV, TS, DOC, FlatBuffers, eventing, shell
├── sample.yaml              # Twister console harness used by CI
├── src/
│   └── main.c               # Demo application
├── west.yml                 # West manifest (zephyr, zephyrdb, flatcc-zephyr)
└── README.md
```

## West Manifest

The manifest pulls the modules needed for `native_sim`:

| Project | Purpose |
|---------|----------|
| `zephyr` | Zephyr RTOS (with `littlefs` allowlisted) |
| `zephyrdb` | ZephyrDB module |
| `flatcc-zephyr` | FlatCC runtime for FlatBuffer support |

## License

Apache-2.0 — see [LICENSE](LICENSE).
