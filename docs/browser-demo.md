# Browser demo

*For contributors. To try the demo, open <https://iainchesworthlabs.com/aqualink-automate/demo/>.*

The demo is the real app in a web page. The C++ code is compiled to WebAssembly, and operates in the browser of the visitor. The web interface is also the real one. Only the pool is not real: a simulated RS-8 Combo controller takes the place of the serial port.

The demo has no server part. It cannot contact a server or a pool. The page has a content security policy with `connect-src 'none'`, and `worker.js` removes `WebSocket`, which the TCP functions of Emscripten use. When the visitor closes the page, all changes are lost.

## How it operates

| Part | Where | Function |
| --- | --- | --- |
| Simulated pool | `src/jandy/simulator/` | `SimulatedPool` has the equipment, the temperatures and the programs. `SimulatedPanel` sends the RS-485 messages of the controller, and reads the answers of the app. `SimulatedOneTouch` draws the OneTouch menus. `SimulatedSerialPortImpl` connects them to the app. |
| Simulated past | `src/jandy/simulator/simulated_past.cpp` | Fills an empty history with 30 days of temperatures, run times and energy. |
| Browser platform | `src/core/platform/emscripten/` | `service_host.cpp` gives the main loop to the page. `browser_bridge.cpp` gives requests and WebSocket messages to the HTTP routes, without a network. |
| Web Worker | `tools/demo/worker.js` | Loads the module, starts the app with its usual options, and operates the main loop. The app does not slow down the page. |
| Page | `tools/demo/page.js` | Replaces `fetch()` for `/api/` and `WebSocket` for `/ws/`. The scripts of the web interface do not change. |
| Notice | `tools/demo/notice.html` | Tells the visitor that the pool is simulated. The text is in the i18n catalogues, with the keys `demo.*`. |
| Start data | `tools/demo/preferences.json`, `schedules.json` | The preferences and the app schedules at the start. |
| Builder | `tools/demo/build_demo.py` | Copies `assets/web`, and adds the parts above and the licences of the libraries. It compresses the WebAssembly file, and `worker.js` unpacks it. It stops with an error if `index.html` no longer has a line that it must change. |

The demo has no threads and no network, so these parts do not operate: MQTT, the Matter bridge, webhooks, and sign-in with a password.

The simulated pool also operates in a normal build, for a test without hardware. See `--simulated-pool` in the [configuration reference](configuration.md#developer-and-replay-options).

!!! note
    The names, the values and the messages of the simulated controller are made for the demo. Do not add a recording of the bus of a real pool to it.

## Build and test it

You need [emsdk](https://emscripten.org/docs/getting_started/downloads.html), with the version in `.github/toolchain-versions.json`. Activate it in your shell first. On Linux, you also need `autoconf`, `autoconf-archive`, `automake` and `libtool`.

```bash
cmake --preset config-emscripten
cmake --build --preset build-emscripten
python3 tools/demo/build_demo.py                 # writes build/demo
python3 -m http.server 8000 --directory build    # then open http://localhost:8000/demo/
```

To test the demo in a browser, on a desktop and on a phone:

```bash
npx playwright test --config tools/demo/playwright.config.ts
```

## Publication

The demo is part of the site, and is always from a release. When a release moves the branch `site`, the job `demo` of `docs.yml` builds the demo from the same commit. The About page of the demo thus shows the version of the release. A change to the product pages between releases does not build it again.

The workflow `browser-demo.yml` builds and tests the demo before the release. See [CI/CD](ci-cd.md#browser-demo-browser-demoyml).
