---
template: landing.html
title: Aqualink Automate
title_tag: "Aqualink Automate: control your pool from your own network"
description: "Aqualink Automate connects a Jandy AquaLink RS pool controller to your own network. It has a web UI, Home Assistant, MQTT and Matter. No cloud account is necessary."
---
<section class="icl-hero icl-hero--app"><div class="icl-wrap"><div class="icl-hero__grid">
<div>
<p class="icl-eyebrow">Linux, Raspberry Pi, Windows and macOS</p>
<h1>Control your pool from your own network</h1>
<p class="icl-lead">Aqualink Automate connects to a Jandy AquaLink RS pool controller. It shows the condition of the pool and controls the equipment. No cloud account is necessary.</p>
<div class="icl-actions">
<a class="icl-button" href="#install">Install</a>
<a class="icl-button icl-button--ghost" href="demo/">Try it in your browser</a>
<a class="icl-button icl-button--ghost" href="https://github.com/iainchesworthlabs/aqualink-automate">Source on GitHub</a>
</div>
<p class="icl-hero__meta">Free and open source. Version 0.18 is a release candidate.</p>
</div>
<figure class="aa-shot"><img src="assets/aqualink-automate-dashboard.png" width="2560" height="3000" alt="The dashboard on a computer. It shows the pool, spa and air temperatures, the temperature setpoints and the water chemistry."></figure>
</div></div></section>

<section class="icl-section" id="features"><div class="icl-wrap">
<h2>Functions</h2>
<ul class="icl-points">
<li><h3>Web UI</h3><p>See the temperatures and the water chemistry. Control the pumps, heaters, lights and chlorinator. For family and guests, <a href="usage-and-api/#quick-controls">Quick Controls</a> has large buttons for the pool and the spa. The web UI operates on phones, tablets and computers, in nine languages.</p></li>
<li><h3>Home Assistant</h3><p>Home Assistant finds the pool equipment through MQTT. There is also an <a href="homeassistant-addon/">add-on</a> and a <a href="homeassistant-companion/">package of automations and dashboards</a>.</p></li>
<li><h3>Matter</h3><p>Scan a QR code to add the pool to Apple Home, Google Home, Alexa or SmartThings. <a href="MATTER/">Read about Matter</a>.</p></li>
<li><h3>Schedules and trends</h3><p>Start and stop equipment at set times, or at sunrise or sunset. Keep a history of temperatures, chemistry and equipment operation, and show it as graphs.</p></li>
<li><h3>Alerts</h3><p>See an alert when there is a fault, for example if the salt level is low or the connection to the pool stops. You can also <a href="configuration/#alerts-on-a-phone">get alerts on your phone</a>.</p></li>
<li><h3>Energy</h3><p>Enter the power of your equipment and your electricity rate to see an estimate of the <a href="usage-and-api/#energy">energy use and its cost</a>.</p></li>
<li><h3>API</h3><p>Use the HTTP and WebSocket API to connect your own software. <a href="usage-and-api/">Read the API reference</a>.</p></li>
<li><h3>User accounts</h3><p>Give each person or program only the access that is necessary. Accounts are off until you <a href="SECURITY/">enable them</a>.</p></li>
</ul>
</div></section>

<section class="icl-section icl-section--tint" id="screens"><div class="icl-wrap">
<h2>Screens</h2>
<div class="aa-shots">
<figure class="aa-shot"><img src="assets/webui-trends.png" width="2560" height="1600" loading="lazy" alt="The Trends page. Graphs show the pool and air temperatures, the salt level and the times that the filter pump and pool light operated."><figcaption>Trends shows up to one year of data, and exports it as a CSV file.</figcaption></figure>
<figure class="aa-shot"><img src="assets/webui-schedules.png" width="2560" height="1600" loading="lazy" alt="The Schedules page, with a list of schedules for the pool equipment."><figcaption>Schedules start and stop equipment. They can also have conditions, such as the air temperature.</figcaption></figure>
</div>
</div></section>

<section class="icl-section" id="wall-panel"><div class="icl-wrap">
<h2>Wall panels</h2>
<h3>Arzopa wall panel</h3>
<p>Make an Arzopa P156W photo frame into a wall panel for the pool. Write an SD card, put it into the frame, and answer five questions on the screen. One Ethernet cable can supply the network and the power. The Android of the frame does not change. <a href="photo-frame-panel/">Read the Arzopa guide</a>.</p>
<div class="aa-shots">
<figure class="aa-shot"><img src="assets/webui-simple.png" width="2560" height="1440" loading="lazy" alt="Quick Controls on the wall panel. It shows the pool and spa temperatures and has large buttons for the spa and the equipment."><figcaption>Quick Controls has large buttons for the spa and the equipment.</figcaption></figure>
<figure class="aa-shot"><img src="assets/photo-frame-panel-setup.png" width="2560" height="1440" loading="lazy" alt="The second question on the panel: connect an Ethernet cable, or set up Wi-Fi."><figcaption>The first start asks for the language, the network, the time zone, the address and the first screen.</figcaption></figure>
</div>
<h3>Android tablets</h3>
<p>There is a <a href="wall-panel/">wall panel app</a> for Android tablets. It is a trial, and you build it from the source code.</p>
<h3>Home Assistant and reverse proxies</h3>
<p>A panel can also use the <a href="homeassistant-addon/">Home Assistant add-on</a>. Turn on the network port of the add-on, and enter its address on the panel. The address can go through a reverse proxy, such as Nginx Proxy Manager, with WebSocket support on. The port has no login by default, so read the <a href="SECURITY/">security guide</a> first.</p>
</div></section>

<section class="icl-section icl-section--tint" id="equipment"><div class="icl-wrap">
<h2>Pool equipment</h2>
<ul class="aa-cards">
<li><h3>Jandy AquaLink RS</h3><p>AquaLink RS control panels, OneTouch remotes, and AquaPure salt water chlorinators.</p></li>
<li><h3>Pentair</h3><p>The software reads the speed and the power of IntelliFlo pumps. It cannot control Pentair equipment, and it does not support other Pentair equipment yet.</p></li>
<li><h3>Connection</h3><p>Use a USB to RS-485 adapter, or a serial port on the network. The software identifies the type of controller automatically. <a href="hardware-rs485-connectivity/">Read about the wiring</a>.</p></li>
</ul>
<p>Jandy, Zodiac, Fluidra and Pentair do not make or endorse Aqualink Automate.</p>
</div></section>

<section class="icl-section" id="install"><div class="icl-wrap">
<h2>Install</h2>
<h3>Debian, Ubuntu and Raspberry Pi OS (64-bit)</h3>
<pre class="icl-install" tabindex="0"><code>curl -fsSL https://iainchesworthlabs.github.io/aqualink-automate/install-apt.sh | sh</code></pre>
<h3>Fedora, RHEL and openSUSE</h3>
<pre class="icl-install" tabindex="0"><code>curl -fsSL https://iainchesworthlabs.github.io/aqualink-automate/install-dnf.sh | sh</code></pre>
<p>Each command adds the package repository and installs the software. Your package manager then installs the updates. The packages have a signature from <a href="https://iainchesworthlabs.github.io/aqualink-automate/key.gpg">this key</a>.</p>
<h3>Other systems</h3>
<p>There are downloads for Windows and macOS on the <a href="https://github.com/iainchesworthlabs/aqualink-automate/releases">releases page</a>. You can also use Docker, the <a href="homeassistant-addon/">Home Assistant add-on</a>, or the source code. <a href="INSTALL/">Read the install guide</a>.</p>
<div class="icl-callout"><strong>Before you open it to your network</strong>
<p>By default, the web server accepts connections only from the same computer, and user accounts are off. Read the <a href="SECURITY/">security guide</a> before you change this.</p></div>
</div></section>

<section class="icl-section icl-section--tint" id="docs"><div class="icl-wrap">
<h2>Documentation</h2>
<ul class="aa-cards">
<li><h3><a href="INSTALL/">Install</a></h3><p>Packages, Docker, and the build from source.</p></li>
<li><h3><a href="configuration/">Configuration</a></h3><p>All the command line options and settings.</p></li>
<li><h3><a href="usage-and-api/">Usage and API</a></h3><p>The web UI, the HTTP API and the WebSocket.</p></li>
<li><h3><a href="mqtt-home-assistant/">MQTT and Home Assistant</a></h3><p>Topics, commands and automatic discovery.</p></li>
<li><h3><a href="photo-frame-panel/">Arzopa wall panel</a></h3><p>The hardware, the SD card, the first setup and upgrades.</p></li>
<li><h3><a href="raspberry-pi/">Raspberry Pi</a></h3><p>Which model to use, and how to set it up.</p></li>
<li><h3><a href="CONTRIBUTING/">Development</a></h3><p>How to build, test and change the software.</p></li>
</ul>
</div></section>
