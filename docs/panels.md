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

The panel needs an address that it can open without a different login. To test an address, open it in a private window of a browser on a computer in the same network. You must see Aqualink Automate, with no login of Home Assistant or of a proxy.

If the server is a package or a container, use the same address as on your computer. By default, a package accepts connections only from its own machine. To change this, see [`--address`](configuration.md#web-server-and-security-options).

If the address starts with `https://`, the server or the proxy must have a certificate that the panel trusts. The Arzopa wall panel does not accept a self-signed certificate.

## Connect to the Home Assistant add-on

The sidebar of Home Assistant needs a Home Assistant login, so a panel cannot use it. The add-on also has its own network port, which is off by default. To turn it on:

1. In Home Assistant, go to **Settings → Add-ons → Aqualink Automate → Configuration**.
2. In the **Network** panel, turn on **Show disabled ports**.
3. Type `8099` next to `8099/tcp`, and save.
4. Restart the add-on.
5. On a computer, open `http://<address of Home Assistant>:8099`. Aqualink Automate opens without the Home Assistant login.
6. Enter the same address and port on the panel. Example: `192.168.1.10:8099`.

You can use a different port number if `8099` is not free. The sidebar continues to operate as before.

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

3. For HTTPS, select a certificate on the **SSL** tab.
4. Make sure that the DNS server of your network knows the name.
5. Open the new address on a computer, and then enter it on the panel.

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
| Login on, and a person signs in on the panel | The panel has the access of that account or [kiosk PIN](SECURITY.md#guest-scope-and-kiosk-pin-slice-3). | The panel has a keyboard on its screen, as Android has. |

Before you select a method, read these points:

- The Guest group applies to all devices without a login, and not only to the panel. If you give it control entitlements, each device on the network has the same control.
- **Do not use a login on the Arzopa wall panel itself.** It has no keyboard on the screen for the web interface, and it forgets a login when it starts again.
- A panel with a kiosk PIN asks for the PIN again after it starts again.
- In the add-on, the option **Require web UI login** turns the login on. It also applies to the sidebar. See [Require web UI login](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/aqualink-automate/DOCS.md#require-web-ui-login).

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
| The address does not open on a computer. | Make sure that the add-on has a host port, and that you started it again. For a package, examine `--address`. |
| The page opens, but shows "Connection to server lost". | The proxy does not pass WebSocket connections. Turn on **Websockets Support**. |
| The proxy shows "502 Bad Gateway". | The proxy cannot connect to the server. Examine the address, the port, and the scheme `http`. |
| The panel shows a login. | The login of the app is on. See [Select who can use the panel](#select-who-can-use-the-panel). |
