# Claw Buoy: Harbour Shift

A daytime desk display for the existing 320 × 240 Claw Buoy. Each little lobster follows **one active OpenClaw thread**. Two lobsters can belong to the same agent. A running thread types; a queued one waits with three dots. When no one is working, the last lobster closes its laptop and naps.

![Harbour Shift simulator cycling through example crew, queued, solo and idle states](../assets/harbour-shift.gif)

*Simulated case and sample data. The ESP32 and browser use the same C drawing code. The case is illustrative, not a fit test or photograph.*

**Just want to try it?** [Download the standalone demo](../assets/harbour-shift.html) using GitHub's **Download raw file** button. Open the saved file locally and try **Crew**, **Solo**, **Queued**, **Idle**, **Stale** and **Offline**. It uses fictional data and needs only a browser with WebAssembly.

## Try it on a second screen

Run these commands from the repository root. The host feed needs Python 3.10+ and an authenticated `openclaw` CLI. Browser previews also use `zig cc` with WebAssembly support (tested with Zig 0.17.1). No Python packages, web service account or agent turn needed.

```sh
# Optional read-only check: print one reduced snapshot without touching a node.
python3 tools/harbour.py --once

# Live preview. This does not send data to a Buoy.
python3 tools/harbour.py --serve --alias main=Auggie
```

Open [the desk preview](http://127.0.0.1:8741/) on the same computer, or [just the LCD](http://127.0.0.1:8741/#screen). Press **F** for full screen, **Esc** to leave, or use the **Full screen** button. Use `--port` to select another loopback port. Leave the terminal open; **Ctrl+C** stops the feed. Nothing installs a service or changes your Gateway configuration.

To rebuild the [standalone demo](../assets/harbour-shift.html) from source after changing the renderer or preview, use Python and Zig:

```sh
python3 tools/harbour.py --export assets/harbour-shift.html
```

Open the resulting HTML file in a browser. It embeds the renderer and uses fictional samples; no Gateway, Internet access or Zig is required to **view** it. It cannot send a command to a device.

## Reading the screen

- **Top:** OpenClaw, feed status and local 24-hour time. The browser uses the computer clock. The board uses the site's `BUOY_TIMEZONE` and shows `--:--` until its clock syncs.
- **Pier:** up to three threads. The marker points at the thread below. Tap a lobster to select it and get a wave. Tap the lower left/right half or press ←/→ to move between threads. Selection advances every six seconds.
- **Counts:** all running and queued threads in the accepted roster, not distinct agents, open tabs or messages. The host sends six detailed rows at a time, moving through larger rosters in 36-second groups.
- **Detail:** agent ID or alias, a short thread number, and run age when available. Age is minutes:seconds, then hours H minutes, then days. Numbers are local to the host process and may be reused when threads leave.
- **Thread titles:** add `--titles` on a private screen to replace the main `THREAD #01` line with a saved title. The small number moves beside the agent. Long titles end with `...` and fit 20 characters, breaking at a space where possible. A saved label wins; the fallback is the stored display name of a direct Control UI thread, not a messaging contact, transcript preview or derived title. Untitled threads keep their number. The narrower `--labels` option sends explicit labels only. Omit both for a numbers-only display. The options also work with `--once` and `--serve`.
- **CTX:** last fresh `totalTokens` and, if available, the reported `contextTokens` window. The bar uses the unrounded values; amber starts at 75%, coral at 90%. K and M abbreviate in decimal. This is an estimate of context occupancy, **not** a token rate, bill, or cumulative spend. A missing/stale counter is `--`, not zero.
- **All quiet** requires a valid empty roster. **On standby** means linked but no sample yet. **Feed stale** hides old work after 45 seconds without a fresh sample. **No signal** means the link or data source is unavailable. Replayed and out-of-order samples cannot make old work look current.

## Use the physical Buoy

No new wiring, commands or image assets are required. See the [wiring table](../README.md#hardware-and-wiring) first. Use the original ESP32-WROOM, 4 MB flash, ILI9341/XPT2046 and ESP-IDF 5.4.2. The optional profile replaces **Home only**. Horizontal swipes still reach Today and Actions. Calibration, touch test, notifications, and the black sleep cover take priority. Home stays visible during the day and respects the existing dark schedule; a feed packet never requests wake or writes NVS.

```sh
. "$IDF_PATH/export.sh"
cd firmware/esp-openclaw-node/examples/esp32-node
idf.py -B build-harbour -D SDKCONFIG=build-harbour/sdkconfig \
  -D 'SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.claw-box.defaults;sdkconfig.harbour.defaults' build
```

Check `CONFIG_CLAW_BUOY_HARBOUR=y` in `build-harbour/sdkconfig` and confirm the image fits the 2 MiB factory partition. Keep the build directory separate from Classic. Existing `private_buoy_config.h` overrides still apply; **never distribute a site-specific firmware image**.

Building does not flash the device. Back up the board and confirm the partition layout before changing firmware. For a compatible board, replace `YOUR_SERIAL_PORT` with its verified port and run this from the same example directory:

```sh
idf.py -B build-harbour -D SDKCONFIG=build-harbour/sdkconfig -p YOUR_SERIAL_PORT flash monitor
```

Follow the [pairing instructions](../README.md#quick-start) if needed. If startup cannot read nonvolatile storage, it logs the error and stops instead of automatically erasing Wi-Fi, identity and calibration data.

## Start the crew feed

Return to the repository root on the CLI host. Find the exact paired ID with `openclaw nodes status --json`, confirm that `display.state` and `display.update` are allowed for that node, then run **one** of these commands and leave it running:

```sh
python3 tools/harbour.py --node YOUR_EXACT_PAIRED_NODE_ID --alias main=Auggie

# Alternative for a private desk: use saved thread titles. Run one sender only.
python3 tools/harbour.py --node YOUR_EXACT_PAIRED_NODE_ID --alias main=Auggie --titles
```

The sender checks the firmware release with `display.state` before sending and checks the sample timestamp in every acknowledgement. If the Buoy restarts or a connection times out, the sender waits 3, 6, 12, 24, then at most 30 seconds between attempts. It rechecks the same node and fetches a fresh roster before sending again. It never replays a failed update or substitutes an empty roster. Access errors, unknown failures, incomplete data, wrong firmware and mismatched acknowledgements still stop the sender.

**Waiting for crew data?** The screen is connected but hasn't received a sample since it linked. Allow a refresh after a reconnect. If it stays there, check that the host sender is still running and has CLI access. Use `--once` to check the roster, then start the sender above only if there isn't one already running. Stopping with Ctrl+C or restarting the host ends the foreground process. Reflashing the Buoy won't restart it.

If the feed stops, the screen expires the data on its own. An acknowledgement is not proof of physical rendering. To return to the regular firmware, rebuild the [standard profile](../README.md#build-from-source) separately.

## Data and verification

- The foreground host reads `sessions.list` with `activeOnly: true`, compact rows, and no last messages or derived titles. It requires `hasActiveRun: true` with status `running` or `queued`. Tested against OpenClaw 2026.12.24-beta.3. The display covers the sessions visible to that CLI identity. Incomplete pages, unknown states, duplicate keys and more than 200 active rows fail closed. No transcript scraping, agent turns, model calls or guessed activity from recent timestamps.
- The host requests new data about every 12 seconds while in use. Session keys stay on the host for thread numbering and identifying Control UI sessions. The reduced feed contains sanitized short agent names, optional titles or labels, thread numbers, counts, timing and context metadata. The browser server binds only to 127.0.0.1; local users on the same computer can potentially see the feed or the CLI arguments. Gateway credentials stay with the CLI. The ESP32 consumes only the existing paired node channel.
- `display.update` accepts a **standalone** `{"harbour":"HS1|epochMs|running|queued|offset;number|agent|label|tokens|window|ageSeconds"}` parameter. Repeat the semicolon-delimited row up to six times; no row for an empty roster. Unknown metrics use `-`. The parser checks the entire packet (≤512 ASCII bytes) before replacing the snapshot. Use `display.state` with `{"harbour":true}` for compact firmware, visibility, status and fresh counts without labels or family content on this profile.
- Run `python3 tools/public_checks.py` for hardware-independent regressions. The scene renders directly into the existing four-row RGB565 DMA buffer. The browser compiles [the same renderer](../firmware/esp-openclaw-node/examples/esp32-node/main/harbour_scene.c) to WebAssembly.
- Optional release check: with Node.js and `@anomaly/tear` installed, run `node --test tools/harbour/protocol.tear.test.mjs` from the root. It passes randomized Python snapshots to the C parser embedded in the offline demo and checks freshness and replay rejection.
- **On-device acceptance still required:** confirm the panel orientation and colours, tap each seat, swipe away and back, check first-touch wake and night dimming, and check that stopping the sender produces stale rather than idle. Resume with a newer sample and verify that the displayed counts match the roster. No flash or hardware test is implied by the preview.
