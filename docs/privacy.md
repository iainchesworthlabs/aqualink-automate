---
template: landing.html
layout: prose
title: Privacy
title_tag: "Privacy: the data that Aqualink Automate keeps"
description: "Aqualink Automate operates on your own computer. It has no cloud account and sends no usage data. This page tells you which data it keeps and where it can send data."
---
# Privacy

Aqualink Automate operates on your own computer. It has no cloud account. It does not send usage data or fault reports to us,
and it does not look for updates. The Arzopa wall panel is the exception: it looks for a new version once each day.

## Data that it keeps

All of this data stays on the computer that runs the software. The settings control most of it.

- **Pool data.** The software can keep a history of temperatures, water chemistry and equipment operation. The history is off
  until you give it a file. The software then keeps the detailed data for 90 days and a summary of each hour for five
  years, unless you change these numbers.
- **Schedules, preferences and the equipment list.** The software keeps these in files that you select.
- **User accounts.** If you enable user accounts, the software keeps the usernames and a protected form of each password.
- **Logs.** The logs can show the network address of a device that connects, and the username of a person who signs in.
- **In your browser.** The web UI keeps your theme, your language and your sign-in status in the browser.

[Configuration](configuration.md) gives the setting for each file. [Security](SECURITY.md) describes the accounts and the logs.

## Where it can send data

The software can send data to these systems:

- **MQTT.** It sends the condition of the pool to the MQTT broker that you select.
- **Matter.** The Matter bridge is on when it is installed with the software. It gives the condition of the pool to the smart
  home systems that you pair with it. Their makers have their own privacy policies.
- **Alerts.** It sends each alert to the web address that you select.

## Downloads

The packages and downloads come from GitHub. GitHub receives your network address when you download a file or when your package
manager looks for updates. The Arzopa wall panel looks for a new version on GitHub once each day, so GitHub also
receives its network address. You can [switch off the daily look](photo-frame-panel.md#upgrade) on the panel. See the
[GitHub privacy statement](https://docs.github.com/en/site-policy/privacy-policies/github-general-privacy-statement).

## This website

The [privacy page of Iain Chesworth Labs](https://iainchesworthlabs.com/privacy/) tells you about this website.
