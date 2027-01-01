#!/usr/bin/env bashio
# shellcheck shell=bash
#
# Add-on entrypoint. Reads the Home Assistant options form (/data/options.json) and
# the injected MQTT service, assembles the app's CLI flags, and hands off to the
# base image's docker-entrypoint.sh (which owns privilege handling + process launch).
set -euo pipefail

# The Matter bridge add-on uses this same image, and sets its role in config.yaml.
if [ "${AQUALINK_ADDON_ROLE:-app}" = "matter-bridge" ]; then
    exec /run-matter.sh
fi

# Run as root inside the add-on (the Home Assistant norm — simplest for serial-device
# and /data access), so skip the base image's PUID/PGID privilege drop.
export PUID=0 PGID=0

# No Matter bridge here: pairing needs the host network, which this add-on does not use.
# The separate Matter bridge add-on (run-matter.sh) supplies it.
export MATTER_ENABLED=false

# /data is the add-on's persistent volume — state written here survives restarts and
# add-on updates.
readonly DATA=/data

# ── https for direct access (opt-in; default OFF) ──────────────────────────────
# The sidebar needs http on port 8099 of this container, so https has its own port, 8443.
# The app stops if it cannot read the files. So examine them first, because a mistake in a
# certificate must never take the pool controller offline.
use_https=false
if bashio::config.true 'direct_access_https'; then
    cert_file="/ssl/$(bashio::config 'certfile')"
    key_file="/ssl/$(bashio::config 'keyfile')"
    cert_public="$(openssl x509 -in "${cert_file}" -noout -pubkey 2> /dev/null || true)"
    key_public="$(openssl pkey -in "${key_file}" -passin pass: -pubout 2> /dev/null || true)"
    if ! bashio::config.has_value 'certfile' || ! bashio::config.has_value 'keyfile'; then
        bashio::log.error "https is off, because certfile or keyfile is empty. Enter the names of the files in the /ssl folder of Home Assistant."
    elif [ -z "${cert_public}" ]; then
        bashio::log.error "https is off, because ${cert_file} is not there or is not a certificate in PEM format."
    elif ! openssl crl2pkcs7 -nocrl -certfile "${cert_file}" -out /dev/null 2> /dev/null; then
        bashio::log.error "https is off, because one of the certificates in ${cert_file} is damaged."
    elif [ -z "${key_public}" ]; then
        bashio::log.error "https is off, because ${key_file} is not there, has a password, or is not a private key in PEM format."
    elif [ "${cert_public}" != "${key_public}" ]; then
        bashio::log.error "https is off, because the private key ${key_file} is not the one of the certificate ${cert_file}."
    else
        use_https=true
        if ! openssl x509 -in "${cert_file}" -noout -checkend 0 > /dev/null; then
            bashio::log.warning "The certificate ${cert_file} is out of date. Browsers and wall panels do not accept it."
        fi
    fi
fi

# ── Direct access on the local network (opt-in; default OFF → ingress only) ─────
# The Supervisor publishes a port only when it creates the container. So set the port, and
# restart the add-on one time. The state file prevents a restart loop. It also records which
# port this option opened, so that a port from the Network panel stays as the user set it.
readonly DIRECT_ACCESS_STATE="${DATA}/direct-access"

# Usage: restart_with_ports <host port for 8099/tcp or null> <host port for 8443/tcp or null>
# The Supervisor closes each port that is not in the message, so keep the port of the Tracy profiler.
restart_with_ports() {
    local tracy_port
    tracy_port="$(bashio::addon.port '8086' || true)"
    bashio::var.has_value "${tracy_port}" || tracy_port=null
    bashio::api.supervisor POST "/addons/self/options" "{\"network\":{\"8099/tcp\":$1,\"8443/tcp\":$2,\"8086/tcp\":${tracy_port}}}" > /dev/null \
        && bashio::addon.restart
}

http_port="$(bashio::addon.port '8099' || true)"
https_port="$(bashio::addon.port '8443' || true)"
# "requested" or "opened", then the port of the container. Older versions did not write the port.
direct_state="" direct_port=""
if [ -s "${DIRECT_ACCESS_STATE}" ]; then
    read -r direct_state direct_port < "${DIRECT_ACCESS_STATE}" || true
fi
direct_port="${direct_port:-8099}"

if bashio::config.true 'direct_access' && bashio::config.true 'direct_access_https' && [ "${use_https}" = "false" ]; then
    # Never open a port without https if the user asked for https.
    bashio::log.error "The add-on does not change the open ports until https can operate."
elif bashio::config.true 'direct_access'; then
    if [ "${use_https}" = "true" ]; then
        wanted=8443 scheme=https wanted_port="${https_port}" other=8099 other_port="${http_port}"
    else
        wanted=8099 scheme=http wanted_port="${http_port}" other=8443 other_port="${https_port}"
    fi
    if bashio::var.has_value "${wanted_port}"; then
        if [ "${direct_state} ${direct_port}" = "requested ${wanted}" ]; then
            echo "opened ${wanted}" > "${DIRECT_ACCESS_STATE}"
        fi
        bashio::log.info "The web UI is also available on your network with ${scheme}, at port ${wanted_port} of the Home Assistant host."
        if [ "${wanted}" = "8443" ] && bashio::var.has_value "${other_port}"; then
            bashio::log.warning "Port ${other_port} is also open, without https. To close it, remove the host port for 8099/tcp in the Network panel of this add-on."
        fi
        if ! bashio::config.true 'enable_auth'; then
            bashio::log.info "There is no login on this port. To add one, set enable_auth to on."
        fi
    elif [ "${direct_state} ${direct_port}" = "requested ${wanted}" ]; then
        rm -f "${DIRECT_ACCESS_STATE}"
        bashio::log.warning "Home Assistant did not open the port. Set a host port for ${wanted}/tcp in the Network panel of this add-on."
    else
        host_port=""
        if [ "${direct_state} ${direct_port}" = "opened ${other}" ] && bashio::var.has_value "${other_port}"; then
            # Change between http and https: the port on the network stays the same.
            host_port="${other_port}"
            other_port=""
        # A port that is in use would stop this add-on from starting. 172.30.32.1 is the host.
        elif timeout 2 bash -c '< /dev/tcp/172.30.32.1/8099' 2> /dev/null; then
            bashio::log.warning "Port 8099 of the Home Assistant host is in use, so there is no direct access with ${scheme}. Set a different host port for ${wanted}/tcp in the Network panel of this add-on."
        else
            host_port=8099
        fi
        if [ -n "${host_port}" ]; then
            echo "requested ${wanted}" > "${DIRECT_ACCESS_STATE}"
            bashio::log.info "The add-on opens port ${host_port} on your network with ${scheme}, and restarts."
            bashio::var.has_value "${other_port}" || other_port=null
            if [ "${wanted}" = "8443" ]; then
                ports=("${other_port}" "${host_port}")
            else
                ports=("${host_port}" "${other_port}")
            fi
            if restart_with_ports "${ports[@]}"; then
                exit 0
            fi
            # Keep the record of a port that is still open.
            if [ "${direct_state}" = "opened" ]; then
                echo "opened ${direct_port}" > "${DIRECT_ACCESS_STATE}"
            else
                rm -f "${DIRECT_ACCESS_STATE}"
            fi
            bashio::log.warning "The add-on cannot open port ${host_port}. Set a host port for ${wanted}/tcp in the Network panel of this add-on."
        fi
    fi
elif [ -n "${direct_state}" ]; then
    rm -f "${DIRECT_ACCESS_STATE}"
    bashio::var.has_value "${http_port}" || http_port=null
    bashio::var.has_value "${https_port}" || https_port=null
    if [ "${direct_port}" = "8443" ]; then
        closing="${https_port}" https_port=null
    else
        closing="${http_port}" http_port=null
    fi
    if [ "${closing}" != "null" ]; then
        bashio::log.info "Direct access is off. The add-on closes port ${closing}, and restarts."
        if restart_with_ports "${http_port}" "${https_port}"; then
            exit 0
        fi
        bashio::log.warning "The add-on cannot close port ${closing}. Remove the host port in the Network panel of this add-on."
    fi
fi

# Base flags: bind all interfaces on port 8099 (the ingress_port; also the opt-in
# direct port). Plain HTTP — TLS is terminated by Home Assistant's ingress proxy.
args=("--address" "0.0.0.0" "--http-port" "8099")
if [ "${use_https}" = "true" ]; then
    args+=("--https-port" "8443" "--cert" "${cert_file}" "--cert-key" "${key_file}")
else
    args+=("--disable-https")
fi

# Auth stays OFF: ingress fronts the UI with Home Assistant's own authentication, so
# the app's identity system is left disabled (auth-mode defaults to disabled).

# ── Persistent app state (always on /data; not surfaced in the form) ────────────
# The app UI's own preferences and the instant-restart equipment cache are app state
# HA does not replace, so always persist them under /data.
args+=("--preferences-file" "${DATA}/preferences.json")
args+=("--equipment-cache-file" "${DATA}/equipment-cache.json")
# What the setup screen saves. The options of this add-on win over it.
args+=("--settings-file" "${DATA}/settings.conf")

# ── Serial captures (always under app_config; not surfaced in the form) ────────
# On-demand RS-485 captures (started from the web UI's Diagnostics page) default to
# <cwd>/captures INSIDE the container — persisted nowhere and reachable only with a
# Docker shell, which is exactly the workflow that most needs the file afterwards.
# Point them at the add-on's own app_config map instead: it is read-write, survives
# restarts and add-on updates, AND is user-browsable on the host at
# /app_configs/aqualink_automate/captures (/addon_configs/... before Supervisor
# 2026.07) via the Samba or File editor add-ons. Deliberately NOT /share: that is a
# cross-add-on area and would mean asking for a broader mapping than this needs.
# The Diagnostics page can also download a capture directly, so neither path needs
# a shell.
readonly CAPTURES=/config/captures
# Pre-create it purely so the folder is visible in the share before the first
# recording; the app creates it on demand anyway. Non-fatal on purpose -- `set -e`
# would otherwise turn an unwritable /config into a total start-up failure.
mkdir -p "${CAPTURES}" || bashio::log.warning "Cannot make ${CAPTURES} now. The app makes it when you start a recording."
args+=("--capture-directory" "${CAPTURES}")

# ── Serial protocol (one explicit choice: usb / rfc2217 / rawtcp) ───────────────
# serial_protocol picks local (--serial-port) vs a network serial-to-ethernet adapter
# (--remote-serial-port + the transport flag); serial_port is the device path or
# host:port. Both are required. uart:true maps host TTY devices into the container so
# /dev/... paths resolve.
if ! bashio::config.has_value 'serial_port'; then
    bashio::exit.nok "serial_port is required — for USB set the device path (e.g. /dev/serial/by-id/...); for a network adapter set the address (host:port)."
fi
serial_port="$(bashio::config 'serial_port')"
case "$(bashio::config 'serial_protocol')" in
    usb)
        args+=("--serial-port" "${serial_port}")
        ;;
    rfc2217)
        args+=("--remote-serial-port" "${serial_port}" "--rfc2217")
        ;;
    rawtcp)
        args+=("--remote-serial-port" "${serial_port}" "--rawtcp")
        ;;
esac

# ── Equipment / Jandy (advanced) ───────────────────────────────────────────────
args+=("--pool-configuration" "$(bashio::config 'pool_configuration')")
# jandy_device_type=auto (default): omit --jandy-device-type so the app stands up its
# full default emulation set (OneTouch + IAQ + SerialAdapter). A specific type restricts
# emulation to that one device; jandy_device_id optionally overrides its bus address
# (blank = the type's default, e.g. OneTouch -> 0x41).
jandy_device_type="$(bashio::config 'jandy_device_type')"
if bashio::config.true 'listen_only'; then
    # The app does not accept a device type together with this flag.
    args+=("--jandy-disable-emulation")
elif [ "${jandy_device_type}" != "auto" ]; then
    args+=("--jandy-device-type" "${jandy_device_type}")
    if bashio::config.has_value 'jandy_device_id'; then
        args+=("--jandy-device-id" "$(bashio::config 'jandy_device_id')")
    fi
fi

if bashio::config.true 'jandy_allow_network_queries'; then
    args+=("--jandy-allow-network-queries")
fi

# With `auto`, the app decides from the revision of the panel, so it gets no flag.
panel_clock="$(bashio::config 'jandy_panel_clock')"
if [ "${panel_clock}" != "auto" ]; then
    args+=("--jandy-correct-panel-clock" "${panel_clock}")
fi

spa_link_buttons="$(bashio::config 'jandy_spa_link_buttons')"
if [ "${spa_link_buttons}" != "auto" ]; then
    args+=("--jandy-spa-link-editing" "${spa_link_buttons}")
fi

fast_commands="$(bashio::config 'jandy_faster_commands')"
if [ "${fast_commands}" != "auto" ]; then
    touch_panel="on"
    setpoints="off"
    switching="off"
    notices="off"
    case "${fast_commands}" in
        off) touch_panel="off" ;;
        pages_and_notices) notices="on" ;;
        pages_and_setpoints) setpoints="on" ;;
        all) setpoints="on"; switching="on"; notices="on" ;;
    esac
    args+=("--jandy-fast-touch-panel" "${touch_panel}")
    args+=("--jandy-one-message-setpoints" "${setpoints}")
    args+=("--jandy-one-message-switching" "${switching}")
    args+=("--jandy-change-notices" "${notices}")
fi

# ── MQTT ───────────────────────────────────────────────────────────────────────
mqtt_mode="$(bashio::config 'mqtt_mode')"
# Home Assistant shows each device two times if it gets the equipment through MQTT and Matter.
if [ "$(bashio::config 'home_assistant_integration')" = "matter" ]; then
    mqtt_mode=disabled
    bashio::log.info "Home Assistant uses Matter, so MQTT is off. Install and start the Aqualink Matter Bridge add-on. The pairing code is in its log."
    bashio::log.info "If Home Assistant used MQTT before, delete the old aqualink-automate device in Settings > Devices & Services > MQTT."
fi
if [ "${mqtt_mode}" = "auto" ]; then
    if bashio::services.available 'mqtt'; then
        args+=("--mqtt")
        args+=("--mqtt-host" "$(bashio::services 'mqtt' 'host')")
        args+=("--mqtt-port" "$(bashio::services 'mqtt' 'port')")
        if bashio::var.has_value "$(bashio::services 'mqtt' 'username')"; then
            args+=("--mqtt-username" "$(bashio::services 'mqtt' 'username')")
            args+=("--mqtt-password" "$(bashio::services 'mqtt' 'password')")
        fi
        if [ "$(bashio::services 'mqtt' 'ssl')" = "true" ]; then
            args+=("--mqtt-tls")
        fi
        bashio::log.info "MQTT uses the settings of the Home Assistant broker."
    else
        bashio::log.warning "mqtt_mode is auto, but no MQTT service is available. The add-on operates without MQTT."
    fi
elif [ "${mqtt_mode}" = "manual" ]; then
    if ! bashio::config.has_value 'mqtt_host'; then
        bashio::exit.nok "mqtt_mode is 'manual' but mqtt_host is empty — enter the broker hostname or IP (or switch mqtt_mode to 'auto' to use the Home Assistant broker)."
    fi
    args+=("--mqtt" "--mqtt-host" "$(bashio::config 'mqtt_host')" "--mqtt-port" "$(bashio::config 'mqtt_port')")
    if bashio::config.has_value 'mqtt_username'; then
        args+=("--mqtt-username" "$(bashio::config 'mqtt_username')")
        args+=("--mqtt-password" "$(bashio::config 'mqtt_password')")
    fi
    if bashio::config.true 'mqtt_tls'; then
        args+=("--mqtt-tls")
    fi
fi

# MQTT TLS trust material — applies whenever the broker connection is TLS (auto broker
# advertising ssl, or manual + mqtt_tls). Certificate options are FILENAMES you place in
# Home Assistant's /ssl share (mounted read-only). --mqtt-client-cert/-key are mutually
# required by the app (set both or neither).
if [ "${mqtt_mode}" != "disabled" ]; then
    if bashio::config.true 'mqtt_tls_skip_verify'; then
        args+=("--mqtt-tls-skip-verify")
    fi
    if bashio::config.has_value 'mqtt_ca_cert'; then
        args+=("--mqtt-ca-cert" "/ssl/$(bashio::config 'mqtt_ca_cert')")
    fi
    if bashio::config.has_value 'mqtt_client_cert'; then
        args+=("--mqtt-client-cert" "/ssl/$(bashio::config 'mqtt_client_cert')")
    fi
    if bashio::config.has_value 'mqtt_client_key'; then
        args+=("--mqtt-client-key" "/ssl/$(bashio::config 'mqtt_client_key')")
    fi
fi

# Home Assistant MQTT discovery rides on top of MQTT (never valid when disabled).
if [ "${mqtt_mode}" != "disabled" ] && bashio::config.true 'home_assistant_discovery'; then
    # Stable, unique device identity. HA groups all discovered entities under one
    # device keyed by --ha-device-id, and builds every entity's unique ID from it. Use the
    # ID from the options if there is one. Otherwise persist a random ID to /data on first
    # boot so it stays constant across restarts AND add-on updates (unlike anything derived
    # from the serial endpoint or container state, which would orphan the device on change),
    # and is unique per install so two add-on instances on one broker never collide. The
    # generated ID is lost if /data is wiped (a full uninstall), and each channel has its own.
    if bashio::config.has_value 'ha_device_id'; then
        ha_device_id="$(bashio::config 'ha_device_id')"
    else
        ha_device_id_file="${DATA}/ha-device-id"
        if [ ! -s "${ha_device_id_file}" ]; then
            printf 'aqualink_%s\n' "$(tr -d '-' < /proc/sys/kernel/random/uuid | cut -c1-12)" > "${ha_device_id_file}"
            bashio::log.warning "The add-on made a new Home Assistant device ID. If this is a new installation, ignore this message. If you installed the add-on again, moved it to a different computer, or changed between the stable and edge channels, you can keep the earlier entities and history. Set 'Home Assistant device ID' in the add-on configuration to the ID of the earlier installation. See the add-on documentation."
        fi
        ha_device_id="$(cat "${ha_device_id_file}")"
    fi
    bashio::log.info "Home Assistant device ID: ${ha_device_id}"
    args+=("--home-assistant" "--ha-device-id" "${ha_device_id}")
    if bashio::config.true 'ha_child_devices'; then
        args+=("--ha-child-devices")
    fi
fi

# ── Home Assistant companion package (opt-in) ────────────────────────────────
# Installs the content already bundled in this image (built from
# homeassistant/companion/ — see docs/homeassistant-companion.md). The blueprints go
# directly into Home Assistant's own blueprints/ folder, so they appear under
# Settings -> Automations & Scenes -> Blueprints without a manual import. The helpers
# package and the dashboards go into aqualink-automate/, where they have no effect
# until the user includes them from configuration.yaml. Off by default:
# turning it on requires the homeassistant_config map (see config.yaml), a
# read-write view of Home Assistant's own /config. Idempotent — a restart or
# add-on update just re-syncs the current files — and additive only: it never
# touches configuration.yaml, and never removes a blueprint you've deleted.
if bashio::config.true 'install_companion_package'; then
    companion="/opt/aqualink-automate/share/aqualink-automate/web/homeassistant"
    # The Supervisor mounts an unqualified map `type:` at /<type-name> by default
    # (https://developers.home-assistant.io/docs/apps/configuration/#map)  —
    # confirmed against the same rule this add-on already relies on for `ssl`
    # (mounted at /ssl, see the mqtt_ca_cert/mqtt_client_cert/mqtt_client_key
    # handling above) — so `homeassistant_config` mounts at
    # /homeassistant_config, NOT /homeassistant.
    ha_config="/homeassistant_config"
    if [ ! -d "${ha_config}" ]; then
        bashio::log.warning "install_companion_package is on, but ${ha_config} is not available. The add-on did not install the package. Make sure that the homeassistant_config map is there."
    elif [ ! -d "${companion}/blueprints" ]; then
        bashio::log.warning "There is no companion package in ${companion}. The add-on did not install the package."
    else
        mkdir -p "${ha_config}/blueprints" "${ha_config}/aqualink-automate"
        cp -r "${companion}/blueprints/." "${ha_config}/blueprints/"
        cp -r "${companion}/packages" "${companion}/dashboards" "${ha_config}/aqualink-automate/"
        bashio::log.info "Installed the Home Assistant companion blueprints into ${ha_config}/blueprints/, and the helpers package and the dashboards into ${ha_config}/aqualink-automate/."
    fi
fi

# ── History (opt-in; default OFF → use HA's Recorder) ──────────────────────────
if bashio::config.true 'enable_history'; then
    args+=("--history-db" "${DATA}/history.db")
    bashio::log.info "App history is on (${DATA}/history.db)."
fi

# ── Scheduler (opt-in; default OFF → use HA automations) ───────────────────────
if bashio::config.true 'enable_scheduler'; then
    args+=("--schedules-file" "${DATA}/schedules.json")
    bashio::log.info "App scheduler is on (${DATA}/schedules.json)."
fi

# ── Web UI authentication (opt-in; default OFF → ingress provides login) ────────
# Enable this to protect the UI when you publish the direct LAN port (the direct
# port is otherwise unauthenticated), or if you want app-level users via ingress.
# The admin is bootstrapped on first start (a no-op once /data/auth has users); the
# password goes via env, not the command line, so it never shows in the process list.
# /api/health stays unauthenticated, so the watchdog keeps working.
if bashio::config.true 'enable_auth'; then
    auth_password="$(bashio::config 'auth_password')"
    # The app rejects a bootstrap-admin password shorter than 12 characters, which
    # would silently leave auth enabled with NO admin — a login wall nobody can pass.
    # Fail fast here instead so the reason is obvious.
    if [ "${#auth_password}" -lt 12 ]; then
        bashio::exit.nok "enable_auth is on but auth_password is missing or too short — use at least 12 characters."
    fi
    mkdir -p "${DATA}/auth"
    args+=("--auth-mode" "enabled" "--auth-state-dir" "${DATA}/auth")
    args+=("--bootstrap-admin" "$(bashio::config 'auth_username')")
    export AQUALINK_BOOTSTRAP_ADMIN_PASSWORD="${auth_password}"
    bashio::log.info "Web UI login is on (admin: $(bashio::config 'auth_username'))."

    # Sign in through ingress. The Supervisor names the signed-in Home Assistant user in
    # X-Remote-User-* and removes any copy the browser sent. 172.30.32.2 is its fixed
    # address on the add-on network, the only one ingress connects from; the direct LAN
    # port arrives from another address, so these headers are ignored there.
    if bashio::config.true 'home_assistant_sign_in'; then
        args+=("--auth-provider-proxy" "--auth-proxy-trusted-cidr" "172.30.32.2/32")
        args+=("--auth-proxy-header" "X-Remote-User-Name" "--auth-proxy-id-header" "X-Remote-User-Id")
        if bashio::config.has_value 'home_assistant_sign_in_group'; then
            args+=("--auth-proxy-default-group" "$(bashio::config 'home_assistant_sign_in_group')")
        fi
        bashio::log.info "The sidebar signs in Home Assistant users automatically."
    fi
elif bashio::config.true 'home_assistant_sign_in'; then
    bashio::log.warning "home_assistant_sign_in has no effect because enable_auth is off."
fi

# ── Log level ──────────────────────────────────────────────────────────────────
# The console sink always stays on so the add-on Log tab captures stdout.
case "$(bashio::config 'log_level')" in
    debug) args+=("--debug") ;;
    trace) args+=("--trace") ;;
esac

# ── Per-channel log levels (advanced; default none) ────────────────────────────
# log_channels is a comma-separated list of `channel=level`, e.g.
# "devices=debug,navigation=trace". It raises ONE channel without turning the whole app
# to debug, which is what makes a long diagnostic session usable: at global debug the
# per-frame serial/protocol channels scroll the Supervisor's short log window in
# seconds. These are the app's own --loglevel-<channel> flags (docs/configuration.md).
# A bad entry (unknown channel/level, or a repeat — the app rejects a repeated flag) is
# skipped with a warning instead of failing the start: a typo in a debugging aid must
# never take the pool controller offline.
readonly KNOWN_LOG_CHANNELS=" certificates coroutines developer devices equipment exceptions main messages mqtt navigation options platform profiling protocol scraping serial signals web "
readonly KNOWN_LOG_LEVELS=" trace debug info notify warning error fatal "
if bashio::config.has_value 'log_channels'; then
    seen_log_channels=" "
    IFS=',' read -r -a log_channel_specs <<< "$(bashio::config 'log_channels')"
    for spec in "${log_channel_specs[@]}"; do
        spec="${spec//[[:space:]]/}"
        spec="${spec,,}"
        [ -n "${spec}" ] || continue
        channel="${spec%%=*}"
        level="${spec#*=}"
        if [ "${channel}" = "${spec}" ] \
            || [[ "${KNOWN_LOG_CHANNELS}" != *" ${channel} "* ]] \
            || [[ "${KNOWN_LOG_LEVELS}" != *" ${level} "* ]]; then
            bashio::log.warning "log_channels: '${spec}' is incorrect and has no effect. Use channel=level (channels:${KNOWN_LOG_CHANNELS}| levels:${KNOWN_LOG_LEVELS})."
            continue
        fi
        if [[ "${seen_log_channels}" == *" ${channel} "* ]]; then
            bashio::log.warning "log_channels: '${channel}' is in the list more than one time. '${spec}' has no effect."
            continue
        fi
        seen_log_channels+="${channel} "
        args+=("--loglevel-${channel}" "${level}")
        bashio::log.info "Log channel '${channel}' is set to '${level}'."
    done
fi

# ── Persistent log file (opt-in; default OFF) ──────────────────────────────────
# The Log tab keeps only a short window, and the app's text lines carry no clock time,
# so a log can't be lined up with a serial capture or a Home Assistant history graph.
# log_to_file ADDS a rotating, size-bounded JSON-lines file (a `ts` + severity +
# channel + message per record) under the add-on's app_config map, next to the
# captures: read-write, survives restarts and updates, browsable via Samba or the File
# editor. The console keeps its readable text format — only the file is JSON
# (--log-file-format). The app's rotation defaults bound it to roughly 50 MiB.
if bashio::config.true 'log_to_file'; then
    readonly LOG_DIR=/config/logs
    if mkdir -p "${LOG_DIR}"; then
        args+=("--log-file" "${LOG_DIR}/aqualink-automate.log" "--log-file-format" "json")
        bashio::log.info "The app writes a JSON log to ${LOG_DIR}/aqualink-automate.log."
    else
        bashio::log.warning "Cannot make ${LOG_DIR}. The app operates without a log file."
    fi
fi

bashio::log.info "Starting aqualink-automate..."
exec /usr/local/bin/docker-entrypoint.sh "${args[@]}"
