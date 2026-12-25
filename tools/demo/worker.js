// Runs the application (WebAssembly) in a Web Worker, so that it never holds up the page.
// page.js is the other side. See docs/browser-demo.md.
'use strict';

importScripts('aqualink-automate.js');

// Emscripten sends the TCP traffic of a program through WebSocket. Without it, the application
// cannot connect to anything, whatever the visitor puts in the settings.
delete self.WebSocket;

const DATA_DIRECTORY = '/data';

// The application gets the same options as on a real computer. It has no network: the page
// calls its HTTP routes directly, and the simulated pool takes the place of the serial port.
const OPTIONS = [
    '--dev-mode', '--simulated-pool',
    '--jandy-device-type', 'onetouch', 'serialadapter',
    '--jandy-device-id', '0x41', '0x48',
    '--disable-http', '--disable-https', '--disable-content', '--insecure-no-auth',
    '--matter', 'false',
    '--history-db', `${DATA_DIRECTORY}/history.db`,
    '--schedules-file', `${DATA_DIRECTORY}/schedules.json`,
    '--preferences-file', `${DATA_DIRECTORY}/preferences.json`,
    '--capture-directory', `${DATA_DIRECTORY}/captures`,
];

// The pause between turns when the application has nothing to do.
const IDLE_MILLISECONDS = 4;

function callWithBytes(module, call, bytes) {
    const address = module._malloc(bytes.length);
    try {
        module.HEAPU8.set(bytes, address);
        call(address, bytes.length);
    } finally {
        module._free(address);
    }
}

async function readDemoData() {
    const [preferences, schedules] = await Promise.all(['preferences.json', 'schedules.json'].map(async (name) => {
        const response = await fetch(name);
        if (!response.ok) { throw new Error(`${name}: ${response.status}`); }
        return response.json();
    }));

    // Schedules can start at sunset, which needs a location. The time zone is all that the
    // demo knows about the visitor, and it gives a longitude that fits.
    preferences.location = { latitude: 35, longitude: -new Date().getTimezoneOffset() / 4 };

    return { preferences, schedules };
}

// build_demo.py compresses the application. The browser compiles it while it arrives.
async function compileApplication() {
    const response = await fetch('aqualink-automate.wasm.packed');
    if (!response.ok) { throw new Error(`the application: ${response.status}`); }
    const unpacked = response.body.pipeThrough(new DecompressionStream('gzip'));
    return WebAssembly.compileStreaming(new Response(unpacked, { headers: { 'Content-Type': 'application/wasm' } }));
}

async function start() {
    const [data, application] = await Promise.all([readDemoData(), compileApplication()]);
    const module = {
        instantiateWasm: (imports, onInstance) => {
            const instance = new WebAssembly.Instance(application, imports);
            onInstance(instance, application);
            return instance.exports;
        },
        print: (text) => console.debug(text),
        printErr: (text) => console.debug(text),
        onResponse: (id, bytes) => postMessage({ type: 'response', id, bytes }, [bytes.buffer]),
        onSocketMessage: (id, text) => postMessage({ type: 'socket-message', id, text }),
    };
    await createAqualinkAutomate(module);

    module.FS.mkdirTree(`${DATA_DIRECTORY}/captures`);
    module.FS.writeFile(`${DATA_DIRECTORY}/preferences.json`, JSON.stringify(data.preferences));
    module.FS.writeFile(`${DATA_DIRECTORY}/schedules.json`, JSON.stringify(data.schedules));

    try {
        module.callMain(OPTIONS);
    } catch (error) {
        // The application stops here on purpose, with its main loop ready to run: see
        // src/core/platform/emscripten/service_host.cpp.
        if (!(error instanceof WebAssembly.RuntimeError)) { throw error; }
    }
    if (!module._AqualinkDemo_IsRunning()) { throw new Error('the application did not start'); }
    return module;
}

function runMainLoop(module) {
    // A message is the fastest way to come back: a timer waits for 4 ms or more.
    const { port1, port2 } = new MessageChannel();
    const turn = () => {
        if (module._AqualinkDemo_RunReadyHandlers()) {
            port2.postMessage(null);
        } else {
            setTimeout(turn, IDLE_MILLISECONDS);
        }
    };
    port1.onmessage = turn;
    turn();
}

function messageHandlers(module) {
    const encoder = new TextEncoder();
    return {
        'request': ({ id, bytes }) => callWithBytes(module, (address, size) => module._AqualinkDemo_Request(id, address, size), bytes),
        'socket-open': ({ id, target }) => {
            const isOpen = module.ccall('AqualinkDemo_SocketOpen', 'boolean', ['number', 'string'], [id, target]);
            postMessage({ type: isOpen ? 'socket-opened' : 'socket-refused', id });
        },
        'socket-send': ({ id, text }) => callWithBytes(module, (address, size) => module._AqualinkDemo_SocketMessage(id, address, size), encoder.encode(text)),
        'socket-close': ({ id }) => module._AqualinkDemo_SocketClose(id),
    };
}

// Messages that arrive before the application runs wait for it, and stay in order.
const started = start();
const handlers = started.then(messageHandlers);
onmessage = async ({ data }) => (await handlers)[data.type](data);

started.then((module) => {
    runMainLoop(module);
    postMessage({ type: 'started' });
}).catch((error) => {
    console.error('The demo could not start.', error);
    postMessage({ type: 'failed' });
});
