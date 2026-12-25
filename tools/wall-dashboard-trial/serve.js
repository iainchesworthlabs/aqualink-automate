// Serves the web interface from this checkout with mocked pool data, for timing on a wall display.
// The style sheets are converted for Chromium 108, which has no oklch() or color-mix().
// Usage: npm install && node serve.js [port]
// Then open http://localhost:<port>/?bench on the display (for example, through `adb reverse`).
const fs = require('fs');
const http = require('http');
const path = require('path');
const postcss = require('postcss');
const presetEnv = require('postcss-preset-env');

const WEB_ROOT = path.resolve(__dirname, '../../assets/web');
const PORT = Number(process.argv[2] || 9004);
const MIME_TYPES = {
    '.js': 'application/javascript', '.css': 'text/css', '.html': 'text/html', '.json': 'application/json',
    '.svg': 'image/svg+xml', '.png': 'image/png', '.woff2': 'font/woff2'
};
const styles = postcss([presetEnv({ browsers: 'chrome 108', stage: 2, features: { 'custom-properties': false } })]);

async function readAsset(urlPath) {
    if (urlPath === '/trial.js') {
        return fs.promises.readFile(path.join(__dirname, 'trial.js'));
    }
    const file = path.join(WEB_ROOT, path.normalize(urlPath));
    if (!file.startsWith(WEB_ROOT + path.sep)) {
        throw new Error('outside the web root');
    }
    if (urlPath === '/index.html') {
        const html = await fs.promises.readFile(file, 'utf8');
        const firstScript = '<script src="scripts/base-path.js">';
        return html.replace(firstScript, `<script src="trial.js"></script>${firstScript}`);
    }
    if (urlPath.startsWith('/styles/')) {
        return (await styles.process(await fs.promises.readFile(file, 'utf8'), { from: file })).css;
    }
    return fs.promises.readFile(file);
}

const cache = new Map();
http.createServer(async (request, response) => {
    if (request.method === 'POST') {
        let body = '';
        request.on('data', (chunk) => { body += chunk; });
        request.on('end', () => { console.log(body); response.writeHead(204).end(); });
        return;
    }
    const requested = request.url.split('?')[0];
    const urlPath = requested === '/' ? '/index.html' : requested;
    try {
        if (!cache.has(urlPath)) {
            cache.set(urlPath, await readAsset(urlPath));
        }
        response.writeHead(200, { 'Content-Type': MIME_TYPES[path.extname(urlPath)] || 'text/plain' });
        response.end(cache.get(urlPath));
    } catch (_) {
        response.writeHead(404).end();
    }
}).listen(PORT, '127.0.0.1', async () => {
    for (const sheet of ['/styles/app.css', '/styles/components.css']) {
        cache.set(sheet, await readAsset(sheet));
    }
    console.log(`ready on ${PORT}`);
});
