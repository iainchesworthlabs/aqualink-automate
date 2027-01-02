# Security policy

*For persons who install or evaluate Aqualink Automate. This page tells you which versions get security fixes, how to report a vulnerability, and which default settings to know before you connect the app to a network.*

## Supported versions

There are only beta releases at this time. We put security fixes in the next release, and do **not** add them to older betas. Always use the [latest release](https://github.com/iainchesworthlabs/aqualink-automate/releases).

This page will have a table of supported versions after the first stable release.

## Reporting a vulnerability

Report security vulnerabilities **privately**. Do **not** open a public GitHub issue, pull request, or discussion, because a public report tells all persons about the problem before there is a fix.

Use one of these methods:

1. **GitHub private vulnerability reporting (recommended).** Open the **Security** tab of the repository and select **Report a vulnerability**. Only you and the maintainers can see the report. If the option is not there, use the second method.
2. **Email.** Send an email to the maintainer. The address is on the GitHub profile of the repository owner. Do not copy public lists.

**Important:** If you do not know whether a problem is a security problem, report it privately. We can move it to a public [issue](CONTRIBUTING.md) later.

The maintainers answer in the private advisory. They publish the advisory when a fix is available.

## What to include in a report

Include this data in your report:

- **Affected component** — for example, the HTTP API, the WebSocket, MQTT, or the RS-485 protocol parser.
- **Version or commit** — the release, or the branch and commit (`git rev-parse HEAD`).
- **Configuration** — the applicable options. The most important are `--address`, `--auth-mode`, `--api-auth-token`, and `--mqtt-tls`.
- **Steps** — the shortest sequence, request, or input that causes the problem.
- **Effect** — what an attacker can read, change, or stop.
- **Solution** — if you know one.

Do not include real passwords, tokens, or private keys in the report.

## Deployment security defaults

Read this table before you make the app available on a network. For all the options, see the [Configuration reference](configuration.md). For the request authentication, see [Usage and API](usage-and-api.md).

| Default | Behavior | How to harden |
| ------- | -------- | ------------- |
| Bind address `127.0.0.1` | The network cannot connect to the web server. | Change this only if you want remote access. Set `--address 0.0.0.0` or a specific interface, and also use authentication and TLS. |
| API authentication **off** | The HTTP API, the metrics, and the WebSocket are open. | Enable the identity system with `--auth-mode enabled` (see below). For a simple installation, you can use one shared token (`--api-auth-token <token>`). |
| MQTT credentials **without encryption** | Without `--mqtt-tls`, the app sends the MQTT username and password without encryption, and writes a warning at startup. | Enable `--mqtt-tls`. |
| `--mqtt-tls-skip-verify` available | If you set it, the app does not verify the TLS certificate of the broker. | Do not use it, except for tests with a self-signed broker. Without verification, an attacker can intercept the connection. |
| Serial captures only in `--capture-directory` | The app writes the captures that you start from the web UI or the API **only** to this directory (default: `captures`). The file name must be a `*.cap` name without a path. The app rejects path separators, drive letters, `..`, control characters, and quotes, and it does not use symlinks that go out of the directory. The API thus cannot read or write other files. With `--auth-mode enabled`, a user must have `diagnostics.view` to see captures, and `system.admin` to start or stop a recording. | With authentication off, all persons who can connect to the API can download the captures. Enable authentication, and use a directory that only the service user can read. |
| Tracy profiler **off** in a release | Each build contains the [Tracy profiler](profiling.md). While it is off, its port is closed. While it is on, it accepts connections on a TCP port from `8086` to `8105`, **without a password and without encryption**. A person who connects can read data of the app, also from its memory. In a debug build, it is on, but only for the same machine unless you set `--tracy`. | Turn it on only on a network that you trust, and turn it off after use. To accept only connections from the same machine, set the environment variables `TRACY_ONLY_LOCALHOST=1` and `TRACY_ONLY_IPV4=1`. With `--auth-mode enabled`, a user must have `system.admin` to turn it on. |
| HTTPS certificate **made for each installation** | If you do not set a certificate, the app makes a self-signed certificate and a private key at the first start. It writes the SHA-256 fingerprint in the log. Only the owner can read the key (`0600`) and its directory (`0700`). If the installation directory is read-only, the app uses a **private** directory: `$STATE_DIRECTORY`, then `$XDG_RUNTIME_DIR`, then `$HOME/.local/state` on Linux, or `%LOCALAPPDATA%` on Windows. It does **not** use the temporary directory of the system. Before it uses the directory, the app makes sure that it is not a symlink and that it has the correct owner. The package and the repository do not include a private key. | Use your own certificate with `--cert` and `--cert-key`. We recommend a CA that your clients trust. |

**Security:** If you set `--address 0.0.0.0`, also enable authentication and HTTPS. Without authentication, **all persons on the network can control the pool**. The app writes a warning at startup in this condition. If you want an open installation (for example, behind a trusted reverse proxy), use `--insecure-no-auth` to stop the warning.

**Security:** Put passwords and tokens in the configuration file or the environment, and not on the command line. Other users of the machine can see the command line in the process table and the shell history. Make sure that only the service user can read the configuration file.

### How auth enforcement behaves

If you set `--api-auth-token`, the server requires `Authorization: Bearer <token>` on all API requests, on `/metrics`, and on the WebSocket upgrade. If the token is missing or incorrect, the server returns HTTP 401.

```http
GET /api/equipment HTTP/1.1
Host: 127.0.0.1
Authorization: Bearer your-secret-token
```

More data about this check:

- **Static files are open**, so that the login screen can load. The token is necessary only for `/api`, `/metrics`, and the WebSocket upgrade.
- **WebSocket upgrades** from a browser cannot have an `Authorization` header. The client can send the token as `bearer.<token>` in the `Sec-WebSocket-Protocol` header.
- **There are two more checks**, which are off by default:
  - `--api-allowed-origin <origin>` rejects requests from all other origins with HTTP 403. This prevents attacks from other websites. You can use the option more than one time.
  - `--api-require-csrf-header` requires an `X-Requested-With` header on requests that change state (`POST`/`PUT`/`PATCH`/`DELETE`). This prevents cross-site request forgery.
- **There is a limit on incorrect tokens.** After 10 failures from one IP address in 60 seconds, the server returns HTTP 429 to that address until the 60 seconds end. A correct token resets the limit. The server compares tokens in constant time.
- **Use a long random token** (a minimum of 32 characters). If the token has fewer than 16 characters, the app writes a warning at startup.

For TLS on the API, see `--cert` and `--cert-key` in the [Configuration reference](configuration.md).

### Identity system (`--auth-mode`)

The identity system replaces the shared token above. It has these functions:

- local user accounts with sessions
- groups and entitlements
- API keys
- guest access without a login
- a kiosk PIN for shared devices
- an audit trail
- sign-in through a [reverse proxy](#sign-in-through-a-reverse-proxy) or [OpenID Connect](#sign-in-through-openid-connect).

You control it in the web UI. For the design, see [auth-redesign.md](auth-redesign.md).

If you set `--auth-mode enabled` and there are no users, the web UI helps you create the first administrator:

![The first-run setup wizard creates the administrator account](assets/webui-auth-setup-wizard.png)

After that, visitors sign in on the login card. Visitors who do not sign in get the entitlements of the Guest group:

![The login card shown to unauthenticated visitors](assets/webui-auth-login.png)

The `--auth-mode` option has two values (see the [Configuration reference](configuration.md)):

- **`disabled` (default)** — there are no users, and the app permits all requests. The optional shared token (`--api-auth-token`) still applies.
- **`enabled`** — the app identifies the user of each request, and examines the entitlement that the route requires. If the user does not have the entitlement, the app rejects the request. A request without a login gets the entitlements of the **Guest** group, which has **none** by default. `--api-auth-token` then becomes an API key (see below). The origin check and the CSRF header check do not change.

With `--auth-mode enabled`, these rules apply to a rejected request:

- The server returns **`401 Unauthorized`** if there is no login, and **`403 Forbidden`** if the user does not have the entitlement.
- For an unknown `/api/*` path without a login, the server returns `401`, and not `404`. An attacker thus cannot find the routes.
- `GET /api/auth/me` requires no entitlement, so all clients can find their own entitlements. See [Usage and API](usage-and-api.md).

Other parts of the identity system:

- **Client address behind a proxy.** The app uses `X-Forwarded-For` only from an address block of a trusted proxy (`--auth-proxy-trusted-cidr`). By default there are no trusted proxies, and the app always ignores this header. Each proxy adds the address that it sees to the end of the header, and the client can write all the addresses before that. The app thus uses the **last** address that is not a trusted proxy. An untrusted client cannot use the header to go around the limits for its address.
- **Signing keys.** The app signs the session tokens with the keys in `jwt-signing.key`. This file is in the `--auth-state-dir` directory, or by default in an `auth/` directory in the secure state directory of the platform. Only the owner can read it. Each key has a `kid`. When the app makes a new key, the previous key stays valid, so tokens that already exist continue to operate until they expire.
- **Audit trail.** The security audit trail is **separate from the usual log**, so there is no `--loglevel-audit`. The app writes each event to two destinations:
    1. The log of the operating system. On POSIX, this is syslog with the **`LOG_AUTHPRIV`** facility. On Windows, it is a separate source in the Application log. This is the **primary** copy. Send it to a different machine, because the app cannot change it there.
    2. A JSONL file in the state directory, which only the owner can read. This is a **local copy**. It is not proof against changes, because the user of the app can write to it.

    Rejected requests have a higher priority (`warning`) than permitted requests (`notice`). The audit trail includes control actions, logins, failures, lockouts, tokens, keys, and changes to entitlements and groups. For the design, see [Logging sinks](logging-sinks-redesign.md).
- **Service account on Windows.** With `--install-service`, the app uses the **`NT AUTHORITY\LocalService`** account, which has few rights. On Linux, the equivalent is the `aqualink` user. The service reads its configuration from `%ProgramData%\Aqualink Automate\`. If LocalService cannot open the serial device on your machine, use an account with more rights until you correct the permission.

### Sessions and local accounts (Slice 2)

With `--auth-mode enabled`, `POST /api/auth/login` examines the username and password and starts a session. For the endpoints, see [Usage and API](usage-and-api.md). An administrator controls the users, groups, entitlements, API keys, and the kiosk PIN in the Administration view:

![The Administration overlay — users, groups, entitlements, API keys, and kiosk tabs](assets/webui-admin-users.png)

- **Sessions.** After a login, the client gets an **access token** and a **refresh token**. The access token expires after 15 minutes by default (`--jwt-access-ttl`). The client sends it as `Authorization: Bearer <jwt>` with each request. To get new tokens, the client sends the refresh token to `POST /api/auth/refresh`. The client can use each refresh token **only one time**. If a refresh token is used again, a person possibly stole it. The app then **stops the full session** and writes an event to the audit trail. The app stores only the SHA-256 digest of a refresh token.
- **Immediate stop of access.** Each account has a counter (`tokver`). A password change, a disabled account, or a logout from all devices increases this counter. All the access tokens of that user then become invalid immediately, and the app closes the open **WebSocket connections** in less than 5 seconds. Changes to entitlements or groups also increase the counter, but the user does not have to sign in again.
- **Passwords.** The app stores passwords as an **argon2id** hash (libsodium `crypto_pwhash_str`). The calculation is slow, so it does not occur on the thread that controls the RS-485 bus. The login takes the same time for unknown usernames, so an attacker cannot find which accounts exist.
- **Login lockout.** After 5 failures, each less than 15 minutes after the one before, the app locks the login of that **account** for 15 minutes (`429`, `Retry-After: 900`). This applies to all IP addresses.
- **Password rule.** A password must have a **minimum of 12 characters**. There are no other rules.
- **First administrator.** If there are no users, create the first administrator on the setup screen (`POST /api/auth/setup`) or with `--bootstrap-admin <username>`. **After a user exists, the two methods have no effect.** `/api/auth/setup` then returns `403`. The app reads the password from `--bootstrap-admin-password-file` or `AQUALINK_BOOTSTRAP_ADMIN_PASSWORD`, and **not from the command line**.
- **API keys.** An administrator creates API keys for other software. Each key has its own **entitlements** and an optional expiry date. The app **shows the key only one time** (`aak_...`), and stores only its SHA-256 digest. If you lose a key, revoke it and create a new one. If you set `--api-auth-token` with `--auth-mode enabled`, that token becomes an API key with `system.admin`. The app removes this key at the first start without the option.
- **Stored data.** The signing keys, users, groups, API keys, sessions, and user preferences are files in the authentication state directory. Only the owner can read them. The app keeps the authorization of the alert webhook (`--alert-webhook-authorization`) in the preferences file, with `0600` permissions. `GET /api/preferences` tells only if there is a value.
- **Backups.** `--backup-to` includes users, API keys, the kiosk PIN, the URL of the alert webhook, and the full configuration file only if you set a passphrase. The app then encrypts the backup with XChaCha20-Poly1305, and uses argon2id to make the key from the passphrase. A backup never includes signing keys, sessions, or TLS keys. A restore keeps the old files in a `before-restore-<time>` folder that only the owner can read. Delete this folder when it is not necessary. In the web UI, a restore or a backup with secrets requires `--auth-mode enabled` and `system.admin`. The audit trail records the two actions. Until you restart the app or cancel the restore, the backup stays in the authentication state directory, in a file that only the owner can read. See [Backup and restore options](configuration.md#backup-and-restore-options).
- **Setup.** `/api/setup` changes the serial connection, the MQTT broker, and other settings for the next start. It requires `system.admin`. With `--auth-mode disabled`, it accepts changes only until the app receives the first message from a controller. Thus, set up a new installation on a network that you trust. The route never returns the MQTT password, and keeps that password only for the same broker host. It cannot change options that are on the command line.
- **Panel features.** `/api/panel-features` selects features that [depend on the revision of the panel](configuration.md#features-and-the-revision-of-the-panel) for the next start. It requires `system.admin`. With `--auth-mode disabled`, all persons who can connect to the API can use it. They can then also operate the equipment. A feature that the panel is not known to support can operate the wrong equipment, and some features can put a real iAqualink offline, so the route requires `accept_risk` for these.

Users can change their password, see their active sessions, and sign out on one device or all devices in the Account menu:

![The Account menu — change password, active sessions with revoke, sign out everywhere](assets/webui-account-menu.png)

### Guest scope and kiosk PIN (Slice 3)

- **Guest access.** A visitor without a login is in the **Guest** group. By default, this group has **no entitlements**, and the visitor sees only the login. If you give it `equipment.view`, visitors can see the dashboard but cannot control the equipment. To change the group, use the Administration view or `POST /api/groups`. You cannot delete the Guest group.
- **Kiosk PIN.** For a shared tablet or computer, where people sign in for a short time, an administrator can set a short PIN (`PUT /api/kiosk`, a minimum of 4 characters). The PIN gives the tablet the entitlements of one selected group, without the password of an account. If you disable the kiosk or change the PIN, the kiosk sessions stop immediately. After too many incorrect PINs, the app locks the PIN login (`429` with `Retry-After`). For a panel that is always on, [approve the panel](#wall-panels) as an alternative.

For the routes, see [Usage and API](usage-and-api.md).

### Wall panels

A wall panel can get its own access, so that nobody types a password on it. This is optional. On a network that you trust, a panel also operates with the authentication off.

An administrator can also upgrade an Arzopa wall panel from the web UI. This gives the app no access to the panel. The panel reports to the app and gets the request in the answer. It installs only a newer version, from the releases of this project, and with the correct signature. So a person who controls the app cannot put different software on the panel. With the authentication off, each device on the network can ask for this upgrade.

An approved panel and the kiosk PIN use the same groups, but for different purposes:

| | Kiosk PIN | Approved panel |
|---|---|---|
| Use it for | A shared tablet or computer | A panel that is always on |
| Who signs in | Each person types the PIN | The panel, by itself, also after a restart |
| Access | The selected group, until the person signs out or closes the page | The selected group, until you revoke the key |
| To stop the access | Change the PIN or disable it. This applies to all the devices. | Revoke the key of that one panel |

1. On the login screen of the panel, select **Connect a wall panel**. The panel shows a code.
2. On a different device, open **Administration → Kiosk** as an administrator. Make sure that the code and the address are correct.
3. Type a name, select the group, and approve the panel. The panel then opens the dashboard, and does the same after each restart.

![The Kiosk tab of the Administration view, with a wall panel that waits for an approval](assets/webui-panel-approval.png)

- The panel is a member of the selected **group**, and has the entitlements of that group. If you change the group, the access of the panel changes immediately. If you delete the group, the panel has no access.
- The default is the built-in group **Wall panels**. It can show and control the pool, but it cannot change the schedules or the settings of the system. For a panel that must only show the pool, make a different group with `equipment.view`, and select it.
- A panel never gets `system.admin`. The app refuses a group with that entitlement, and ignores the entitlement if the group gets it later.
- The panel gets an **API key** without an expiry date. The **API keys** tab shows it with its group. To disconnect a panel, select **Remove** in the list of panels, or revoke its key in the **API keys** tab.
- An administrator can **lock** a panel. A locked panel can show the pool, and the server refuses each of its commands. The lock stays after a restart of the app if `--preferences-file` is set. The audit trail records each lock and unlock.
- The lock of an approved panel follows its key. A panel without a key is only known by its network address. Its lock thus stops when the address changes, and it also applies to other devices that use the same address, for example through a proxy. A person who signs in with an account is not locked.
- The code is not a password. It only shows that the two screens refer to the same request. The panel collects its key with a random value that it does not show.
- A request is valid for 10 minutes. The app keeps a maximum of 8 requests, and one for each address. The audit trail records each decision and each new key.
- The panel stores the key without encryption, in the browser or on its SD card. A person who can take the panel can thus read the key. Revoke it if you lose the panel.
- Without HTTPS, a person who can read the traffic on your network can read the key. This is also true for all other logins.

### Sign-in through a reverse proxy

With `--auth-provider-proxy`, a reverse proxy signs the user in and sends the name of the user in request headers. For the options, see the [Configuration reference](configuration.md#authentication-and-identity-options). The web UI sends a request with those headers to `POST /api/auth/proxy` to get a session. No other route reads them.

**What you must make sure of.** The headers are only as safe as the network around them:

- The proxy must remove the identity headers from the client, and add its own. The app rejects a request with two copies of a header. If the proxy lets only one false copy through, the app cannot detect it.
- Trust only the address of the proxy (`/32` or `/128`), and not a full network. All programs that can connect from a trusted address can sign in as any user. If you trust `127.0.0.1`, this includes all the programs on the machine.
- Do not make the port of the app available to clients. All requests must go through the proxy.

**What the app does.**

- It examines the address of the connection, and never `X-Forwarded-For`.
- It creates an account at the first sign-in. The account has no password. The app never connects it to an existing account with the same name. If the username already exists, the new account gets the name `name (Proxy)`.
- A provider group gives only the access in `--auth-proxy-group-map`. The app replaces these groups at each sign-in. It keeps the groups and entitlements that an administrator gives to the account.
- It creates no proxy accounts until there is a first administrator. A proxy account is not sufficient as the last administrator. If the proxy does not operate, you can thus always sign in with a local account.
- A session has a maximum duration of 24 hours. If you disable a user at the provider or remove a group, the change applies here at the next sign-in. To stop access immediately, disable the account or revoke its sessions in the Administration view. If you disable the provider in the app, its sessions stop when their access tokens expire.
- A sign-out stops the session only in this app. The user stays signed in at the provider. The web UI then waits until the user selects single sign-on again.

### Sign-in through OpenID Connect

With `--auth-provider-oidc`, users sign in at an OpenID Connect provider. For the options, see the [Configuration reference](configuration.md#authentication-and-identity-options). The app uses the authorization code flow with PKCE. The tokens of the provider stay on the server, and the app deletes them after the sign-in. The browser gets a session of this app.

- The provider must use `https`, and the app must trust its certificate. To add a private authority, use `--oidc-ca-file`. You cannot disable the certificate check.
- The app compares the signature of the ID token with the keys that the provider publishes. It also examines the issuer, the audience, the expiry, and the nonce. It accepts only RSA and elliptic-curve signatures.
- The user must complete a sign-in in 10 minutes, and each sign-in operates only one time. It must end in the same browser tab. A link thus cannot sign in a person to a different account.
- The client secret comes from a file or the environment, and never from the command line.
- The accounts, the provider groups, the limit of 24 hours, and the sign-out are the same as for [a reverse proxy](#sign-in-through-a-reverse-proxy). The app identifies an account by the issuer and the user ID, and not by name or email address.

## Container hardening (AppArmor)

The container uses a serial device, opens an HTTP port, and by default starts as root before it changes to a different user. An AppArmor profile limits the container to the access that it needs: serial devices, `/data`, TCP, and its own programs. An attacker in the container then cannot get to the rest of the machine. The profile is in
[`aqualink-automate/apparmor.txt.draft`](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/aqualink-automate/apparmor.txt.draft).

- **Home Assistant add-on.** The Supervisor uses only a file with the name `apparmor.txt`. The profile has the name `apparmor.txt.draft`, so it is **not active yet**. We must first test it on a real Home Assistant OS installation. The procedure to activate it is at the start of the file.

- **Docker image.** Docker uses its own `docker-default` profile automatically. The profile above is **optional**. To use it, load it on the host, then select it for the container:

  ```bash
  sudo apparmor_parser -r -W aqualink-automate/apparmor.txt.draft
  docker run --security-opt apparmor=aqualink_automate ... ghcr.io/iainchesworthlabs/aqualink-automate
  ```



## Verifying build authenticity

You can make sure that a download came from the pipeline of this project. There are two separate checks.

### Build provenance (keyless, always present)

Each release package and the Docker image have a
[GitHub build-provenance attestation](https://docs.github.com/actions/security-guides/using-artifact-attestations).
This is a SLSA statement that the release workflow signs through Sigstore. It contains the repository, the commit, and the workflow of the build. There is no permanent signing key that a person can steal.

To verify a download, use the [GitHub CLI](https://cli.github.com/) (`gh`):

```bash
# A downloaded package
gh attestation verify aqualink-automate_<version>_amd64.deb \
  --repo iainchesworthlabs/aqualink-automate

# The container image (tag or digest)
gh attestation verify oci://ghcr.io/iainchesworthlabs/aqualink-automate:<version> \
  --repo iainchesworthlabs/aqualink-automate
```

If the check is successful, the command shows the repository, the commit, and the workflow. If the check is not successful, do not use the download.

### GPG signature (maintainer identity)

If the signing key is configured, each release also has these files:

- a GPG signature for each file (`<file>.asc`)
- a signed list of checksums (`SHA512SUMS` and `SHA512SUMS.asc`)
- the public key (`aqualink-automate-signing-key.asc`), which also signs the [APT/DNF repositories](releasing.md#package-repositories-apt--dnf).

```bash
gpg --import aqualink-automate-signing-key.asc
gpg --verify SHA512SUMS.asc SHA512SUMS && sha512sum -c SHA512SUMS
```

The GPG signature shows that the files came from the maintainer. The attestation shows which build made them. For the best protection, do the two checks. There is also an attestation for the Software Bill of Materials (SPDX SBOM) of the release files and the image.

## Policy adoption

This policy is based on common open-source policies. The licence of Aqualink Automate is the GNU General Public License v3 (see [LICENSE.txt](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/LICENSE.txt)).

To suggest a change to this policy, open an issue or a pull request (see [CONTRIBUTING.md](CONTRIBUTING.md)). For vulnerabilities, always use the private methods above.
