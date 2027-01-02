# Wall panels

*For users who want to show Aqualink Automate on a screen on the wall.*

A wall panel shows the web interface of your Aqualink Automate server on the full screen. The interface comes from the server, so an update of the server also updates the panel. This page helps you select a panel and connect it to the server.

![Quick Controls on a wall panel, with example data. The spa is heating](assets/webui-simple-spa.png)

## Select a panel

| Panel | Hardware | How you install it |
| --- | --- | --- |
| [Arzopa wall panel](photo-frame-panel.md) | Arzopa P156W photo frame, 15.6 inch, with touch | Write an SD card. The Android of the frame does not change. |
| [Android wall panel](wall-panel.md) | Tablet or photo frame with Android 8.0 or later | Build the app from the source code. The app is a trial. |
| A web browser | A device that can show a web page on the full screen | Open the address of the server. |

For a panel that all the family uses, start with [Quick Controls](usage-and-api.md#quick-controls). It has large buttons for the pool and the spa.

## Before you start

The panel needs an address that it can open without the login of a different program. To test an address, open it in a private window of a browser on a computer in the same network. You must see Aqualink Automate, with no login of Home Assistant or of a proxy.

If the server is a package or a container, use the same address as on your computer. By default, a package accepts connections only from its own machine. To change this, see [`--address`](configuration.md#web-server-and-security-options).

### Select http or https

Use the same start of the address as on your computer. The direct port of the Home Assistant add-on uses `http`, unless you turn on [https for direct access](homeassistant-addon.md#https-for-direct-access).

If the address starts with `https`, the server or the proxy must have a certificate that the panel trusts. The Arzopa wall panel accepts a certificate from a public authority, such as Let's Encrypt. If you have your own authority, or a self-signed certificate, you can [accept it on the panel](photo-frame-panel.md#accept-your-own-certificate) after you compare its fingerprint.

## Connect to the Home Assistant add-on

The sidebar of Home Assistant needs a Home Assistant login, so a panel cannot use it. The add-on can also open its own port on the network. This is off by default. To turn it on:

1. In Home Assistant, go to **Settings → Add-ons → Aqualink Automate → Configuration**.
2. Set **Direct access on the local network** (`direct_access`) to on, and save.
3. Restart the add-on. It opens the port, and restarts one more time.
4. On a computer, open `http://<address of Home Assistant>:8099`. Aqualink Automate opens without the Home Assistant login.
5. Enter the same address and port on the panel. Example: `192.168.1.10:8099`. On the Arzopa wall panel, select **http**.

If a different program uses port `8099`, keep the option off. In the **Network** panel, turn on **Show disabled ports**, and type a free port number next to `8099/tcp`, or next to `8443/tcp` if you use `https`. For more data, see [Direct access](homeassistant-addon.md#direct-access).

**Security:** This port has no login by default. All persons on the network can then control the pool. Read [Select who can use the panel](#select-who-can-use-the-panel) before you turn it on.

## Use a reverse proxy

A reverse proxy gives the server a name, such as `pool.example.com`, and can add HTTPS. It is optional. The proxy can be on a different machine if it can connect to the port of the server.

**Important:** The proxy must also pass WebSocket connections. Without them, the page opens, but it shows "Connection to server lost" and locks the controls.

### Nginx Proxy Manager

1. Turn on the port of the server, as above.
2. Go to **Hosts → Proxy Hosts**, and add a proxy host with these values:

    | Field | Value |
    | --- | --- |
    | Domain Names | The name for the server. Example: `pool.example.com` |
    | Scheme | `http` |
    | Forward Hostname / IP | The address of Home Assistant or of the server |
    | Forward Port | `8099`, or the port that you selected |
    | Websockets Support | On |
    | Cache Assets | Off |

3. For HTTPS, select a certificate on the **SSL** tab.
4. Make sure that the DNS server of your network knows the name, and gives the address of the proxy.
5. Open the new address on a computer, and then enter it on the panel.

### The address of the proxy

The name of a proxy goes to the machine of the proxy, and not to Home Assistant. If they are different machines, do not put the port of the add-on after the name:

| Address on the panel | Result |
| --- | --- |
| `https://pool.example.com` | Correct. The proxy sends the connection to the server. |
| `http://192.168.1.10:8099` | Correct. The panel connects to Home Assistant without the proxy. |
| `http://pool.example.com:8099` | Incorrect. The panel looks for port `8099` on the machine of the proxy, and nothing answers. |

### nginx

```nginx
location / {
    proxy_pass http://192.168.1.10:8099;
    proxy_http_version 1.1;
    proxy_set_header Host $host;
    proxy_set_header Upgrade $http_upgrade;
    proxy_set_header Connection $http_connection;
}
```

Use the root of a name. Do not put the app in a folder such as `/pool/`. If you set `--api-allowed-origin` on the server, include the address of the proxy.

A proxy does not add a login. Do not make its address available from the internet, unless the [login of the app](SECURITY.md) is on.

## Select who can use the panel

A person who can touch the panel can use all the controls that it shows. There is a second question: who can open the same address from a phone or a computer?

| Method | Result | Use it when |
| --- | --- | --- |
| No login (the default) | The panel starts and operates by itself. So does each other device that can open the address. | You trust all devices on that network, or a firewall limits them. |
| Login on, and the **Guest** group has `equipment.view` | The panel shows the pool without a login, and its controls are locked. To change something, a person signs in on a different device. | The panel must only show the pool. |
| Login on, and you approve the panel | The panel gets the access of the group that you select. It connects by itself, also after a restart. You can stop its access at any time. | You do not trust all devices on the network. |
| Login on, and a person types the [kiosk PIN](SECURITY.md#guest-scope-and-kiosk-pin-slice-3) | The device has the access of the PIN until it restarts. | People share a tablet or a computer, and use it for a short time. The device must have a keyboard. |

Before you select a method, read these points:

- The Guest group applies to all devices without a login, and not only to the panel. If you give it control entitlements, each device on the network has the same control.
- The Arzopa wall panel has no keyboard on the screen for the web interface. Approve it, and do not use a password or a PIN on it.
- In the add-on, the option **Require web UI login** turns the login on. It also applies to the sidebar. See [Require web UI login](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/aqualink-automate/DOCS.md#require-web-ui-login).

### Approve a wall panel

Do these steps one time for each panel:

1. On the login screen of the panel, select **Connect a wall panel**. The panel shows a code.
2. On a different device, sign in as an administrator. Go to **Administration → Kiosk**.
3. Make sure that the code is the same. Type a name, select the group, and approve the panel.

![The Kiosk tab of the Administration view, with a wall panel that waits for an approval](assets/webui-panel-approval.png)

The group controls what the panel can do. The usual group is **Wall panels**, which can show and control the pool. If you change a group in **Administration → Groups**, all the panels in that group follow the change. For a panel that must only show the pool, make a new group with `equipment.view` before you approve the panel, and select that group.

The Arzopa wall panel keeps the approval on its SD card. If you enter the address of a different server, you must approve the panel again. If you lose the panel or the card, revoke its key. For the details, see [Wall panels in the security guide](SECURITY.md#wall-panels).

### Find, lock, or remove a panel

In the web interface, **Settings** and **Administration → Kiosk** show the list **Kiosks and wall panels**. It contains each screen that connected, also if it is off now, with its network address, its version, and the time of its last connection. The log of the app also shows when a panel connects, goes away, or changes its address.

These screens are in the list:

- An Arzopa wall panel with version 0.18.0-rc.11 or later.
- A browser on a device that starts with Quick Controls, that uses the kiosk PIN, or that you approved as a wall panel.

You can do this with each screen:

- **Rename**: give it a name, for example the name of the room.
- **Lock**: the screen shows the pool, and cannot control it until you unlock it. If the screen has no approval, the lock follows its network address. See [the limits of the lock](SECURITY.md#wall-panels).
- **Remove**: take it out of the list. An approved panel also loses its access. A screen without an approval must be off first.

If the login of the app is on, only an administrator sees this list.

### Limit the network

If you use no login, let only the panel, the proxy, and your own computers connect to the port. The firewall of a router usually controls only the connections between networks. If the panel and the server are in the same network, the router does not see their connections. Put the devices that you do not trust in a separate network, such as a guest network or a VLAN.

A panel in a separate network needs these connections:

| To | Port | Reason |
| --- | --- | --- |
| The server or the proxy | The port in the address, such as TCP `8099` | The web interface |
| A DNS server | UDP and TCP `53` | Names, also the name of the time server |
| The internet (Arzopa wall panel) | UDP `123` | The time. The panel has no battery for its clock. |

## Solve problems

| Problem | Solution |
| --- | --- |
| The address does not open on a computer. | Make sure that `direct_access` is on, and read the log of the add-on. It shows a warning if a different program uses the port. For a package, examine `--address`. |
| The page opens, but shows "Connection to server lost". | The proxy does not pass WebSocket connections. Turn on **Websockets Support**. |
| The proxy shows "502 Bad Gateway". | The proxy cannot connect to the server. Examine the address, the port, and the scheme (`http` or `https`). |
| The panel shows a login. | The login of the app is on. See [Approve a wall panel](#approve-a-wall-panel). |
