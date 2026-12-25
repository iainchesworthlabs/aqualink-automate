// Connects the web interface to the application that runs in the page (worker.js), in place
// of a server. It replaces fetch() for /api/ and WebSocket for /ws/; the web interface is
// the released one, without changes. Loads after scripts/base-path.js and before every
// other script. See docs/browser-demo.md.
(function connectToDemoApplication() {
    'use strict';

    const base = window.AquaBase;
    const worker = new Worker('demo/worker.js');

    const pendingRequests = new Map();
    const sockets = new Map();
    let lastId = 0;

    // The path that the application knows: without the folder that the demo is in.
    function targetOf(url) {
        const path = (base && url.pathname.startsWith(`${base}/`)) ? url.pathname.slice(base.length) : url.pathname;
        return path + url.search;
    }

    // ---- fetch() ------------------------------------------------------------

    // An HTTP/1.1 request, as bytes.
    async function encodeRequest(request, target) {
        const body = new Uint8Array(await request.arrayBuffer());

        const lines = [`${request.method} ${target} HTTP/1.1`, 'Host: demo'];
        request.headers.forEach((value, name) => lines.push(`${name}: ${value}`));
        if (body.length > 0) { lines.push(`Content-Length: ${body.length}`); }
        const head = new TextEncoder().encode(`${lines.join('\r\n')}\r\n\r\n`);

        const bytes = new Uint8Array(head.length + body.length);
        bytes.set(head);
        bytes.set(body, head.length);
        return bytes;
    }

    function endOfHead(bytes) {
        for (let i = 0; i + 3 < bytes.length; ++i) {
            if (bytes[i] === 13 && bytes[i + 1] === 10 && bytes[i + 2] === 13 && bytes[i + 3] === 10) { return i; }
        }
        return bytes.length;
    }

    function decodeResponse(bytes) {
        const end = endOfHead(bytes);
        const [statusLine, ...headerLines] = new TextDecoder().decode(bytes.subarray(0, end)).split('\r\n');
        const [, status, statusText = ''] = statusLine.match(/^HTTP\/\S+ (\d+) ?(.*)$/);

        const headers = new Headers();
        for (const line of headerLines) {
            const colon = line.indexOf(':');
            headers.append(line.slice(0, colon), line.slice(colon + 1).trim());
        }

        const hasNoBody = ['204', '304'].includes(status);
        return new Response(hasNoBody ? null : bytes.slice(end + 4), { status: Number(status), statusText, headers });
    }

    const nativeFetch = window.fetch.bind(window);
    window.fetch = async function demoFetch(input, init) {
        const request = new Request(input, init);
        const target = targetOf(new URL(request.url));
        if (!target.startsWith('/api/')) { return nativeFetch(input, init); }

        const bytes = await encodeRequest(request, target);
        request.signal.throwIfAborted();

        return new Promise((resolve, reject) => {
            const id = ++lastId;
            pendingRequests.set(id, resolve);
            request.signal.addEventListener('abort', () => {
                pendingRequests.delete(id);
                reject(request.signal.reason);
            }, { once: true });
            worker.postMessage({ type: 'request', id, bytes }, [bytes.buffer]);
        });
    };

    // ---- WebSocket ----------------------------------------------------------

    class DemoWebSocket extends EventTarget {
        static CONNECTING = 0;
        static OPEN = 1;
        static CLOSING = 2;
        static CLOSED = 3;

        constructor(url) {
            super();
            this.url = String(url);
            this.readyState = DemoWebSocket.CONNECTING;
            for (const type of ['open', 'message', 'close', 'error']) {
                this[`on${type}`] = null;
                this.addEventListener(type, (event) => this[`on${type}`]?.(event));
            }

            this._id = ++lastId;
            sockets.set(this._id, this);
            worker.postMessage({ type: 'socket-open', id: this._id, target: targetOf(new URL(this.url)) });
        }

        send(text) {
            worker.postMessage({ type: 'socket-send', id: this._id, text });
        }

        close() {
            if (this.readyState >= DemoWebSocket.CLOSING) { return; }
            this.readyState = DemoWebSocket.CLOSING;
            worker.postMessage({ type: 'socket-close', id: this._id });
            setTimeout(() => this._closed(1000));
        }

        _opened() {
            this.readyState = DemoWebSocket.OPEN;
            this.dispatchEvent(new Event('open'));
        }

        _closed(code) {
            this.readyState = DemoWebSocket.CLOSED;
            sockets.delete(this._id);
            this.dispatchEvent(new CloseEvent('close', { code, wasClean: code === 1000 }));
        }
    }
    window.WebSocket = DemoWebSocket;

    // ---- Start and messages from the application -----------------------------

    let setApplicationState;
    const applicationState = new Promise((resolve) => { setApplicationState = resolve; });

    // The notice (notice.html) shows this.
    document.addEventListener('alpine:init', () => {
        window.Alpine.store('demo', { state: 'starting' });
        applicationState.then((state) => { window.Alpine.store('demo').state = state; });
    });

    const handlers = {
        'started': () => setApplicationState('running'),
        'failed': () => setApplicationState('failed'),
        'response': ({ id, bytes }) => {
            pendingRequests.get(id)?.(decodeResponse(bytes));
            pendingRequests.delete(id);
        },
        'socket-opened': ({ id }) => sockets.get(id)?._opened(),
        'socket-refused': ({ id }) => sockets.get(id)?._closed(1006),
        'socket-message': ({ id, text }) => {
            const socket = sockets.get(id);
            if (socket?.readyState === DemoWebSocket.OPEN) { socket.dispatchEvent(new MessageEvent('message', { data: text })); }
        },
    };
    worker.onmessage = ({ data }) => handlers[data.type](data);
    worker.onerror = () => setApplicationState('failed');
})();
