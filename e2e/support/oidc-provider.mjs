/**
 * Minimal OpenID Connect provider for the browser tests.
 *
 * Signs every visitor in as the same user without asking, and enforces what the app
 * must get right: the registered redirect address, PKCE and single-use codes. Listens
 * on loopback, where the app accepts plain http; set OIDC_TLS_KEY and OIDC_TLS_CERT to
 * serve https (used for manual checks of --oidc-ca-file).
 *
 *   OIDC_PORT           port to listen on (default 18090)
 *   OIDC_ISSUER         issuer URL (default http://127.0.0.1:<port>)
 *   OIDC_CLIENT_ID      client id (default aqualink)
 *   OIDC_REDIRECT_URI   the one registered redirect address
 */
import { createHash, createSign, generateKeyPairSync, randomBytes } from 'node:crypto';
import { readFileSync } from 'node:fs';
import http from 'node:http';
import https from 'node:https';

const PORT = Number(process.env.OIDC_PORT ?? 18090);
const ISSUER = process.env.OIDC_ISSUER ?? `http://127.0.0.1:${PORT}`;
const CLIENT_ID = process.env.OIDC_CLIENT_ID ?? 'aqualink';
const REDIRECT_URI = process.env.OIDC_REDIRECT_URI;

const USER = { sub: 'oidc-user-1', preferred_username: 'oidc-olga', groups: ['family', 'pool-admins'] };

const { publicKey, privateKey } = generateKeyPairSync('rsa', { modulusLength: 2048 });
const codes = new Map(); // code -> { nonce, challenge }

const base64url = (value) => Buffer.from(value).toString('base64url');

function idToken(nonce) {
  const now = Math.floor(Date.now() / 1000);
  const header = base64url(JSON.stringify({ alg: 'RS256', typ: 'JWT', kid: 'k1' }));
  const payload = base64url(JSON.stringify({ iss: ISSUER, aud: CLIENT_ID, iat: now, exp: now + 300, nonce, ...USER }));
  const signature = createSign('RSA-SHA256').update(`${header}.${payload}`).sign(privateKey, 'base64url');
  return `${header}.${payload}.${signature}`;
}

function sendJson(res, status, body) {
  res.writeHead(status, { 'Content-Type': 'application/json' });
  res.end(JSON.stringify(body));
}

async function handle(req, res) {
  const url = new URL(req.url, ISSUER);

  switch (url.pathname) {
    case '/.well-known/openid-configuration':
      return sendJson(res, 200, {
        issuer: ISSUER,
        authorization_endpoint: `${ISSUER}/authorize`,
        token_endpoint: `${ISSUER}/token`,
        jwks_uri: `${ISSUER}/jwks`,
      });

    case '/jwks':
      return sendJson(res, 200, { keys: [{ ...publicKey.export({ format: 'jwk' }), use: 'sig', alg: 'RS256', kid: 'k1' }] });

    case '/authorize': {
      const query = url.searchParams;
      const redirect = query.get('redirect_uri');
      if (query.get('client_id') !== CLIENT_ID || redirect !== REDIRECT_URI || query.get('code_challenge_method') !== 'S256') {
        return sendJson(res, 400, { error: 'invalid_request' });
      }
      const code = randomBytes(16).toString('hex');
      codes.set(code, { nonce: query.get('nonce'), challenge: query.get('code_challenge') });
      const target = new URL(redirect);
      target.searchParams.set('code', code);
      target.searchParams.set('state', query.get('state'));
      res.writeHead(302, { Location: target.href });
      return res.end();
    }

    case '/token': {
      let body = '';
      for await (const chunk of req) { body += chunk; }
      const form = new URLSearchParams(body);
      const issued = codes.get(form.get('code'));
      codes.delete(form.get('code'));
      const challenge = createHash('sha256').update(form.get('code_verifier') ?? '').digest('base64url');
      if (!issued || issued.challenge !== challenge || form.get('redirect_uri') !== REDIRECT_URI) {
        return sendJson(res, 400, { error: 'invalid_grant' });
      }
      return sendJson(res, 200, { token_type: 'Bearer', access_token: randomBytes(16).toString('hex'), id_token: idToken(issued.nonce) });
    }

    default:
      return sendJson(res, 404, { error: 'not_found' });
  }
}

const tls = process.env.OIDC_TLS_KEY
  ? { key: readFileSync(process.env.OIDC_TLS_KEY), cert: readFileSync(process.env.OIDC_TLS_CERT) }
  : null;

(tls ? https.createServer(tls, handle) : http.createServer(handle)).listen(PORT, '127.0.0.1');
