#!/usr/bin/env bashio
# shellcheck shell=bash
#
# Starts only the Matter bridge, for the separate "Aqualink Matter Bridge" add-on
# (aqualink-matter-edge/). That add-on uses the same image as the main add-on, and its
# config.yaml sets AQUALINK_ADDON_ROLE so that run.sh hands over to this script.
#
# It is a separate add-on because Matter needs the host network. On the host network, the
# main add-on would lose its private address, and its web UI port (which has no login by
# default) would no longer be behind the Supervisor's port settings.
set -euo pipefail

# The Supervisor names a container <repository>-<slug>. Both add-ons come from the same
# repository, so the name of the main add-on follows from the name of this one.
if bashio::config.has_value 'app_url'; then
    AQUALINK_API_URL="$(bashio::config 'app_url')"
else
    own_hostname="$(bashio::addon.hostname)"
    repository="${own_hostname%aqualink-matter-edge}"
    if [ "${repository}" = "${own_hostname}" ]; then
        bashio::exit.nok "Cannot find the address of the Aqualink Automate add-on. Set app_url (example: http://192.168.1.10:8099)."
    fi
    # The bridge operates with the two channels. Use the one that answers. The main add-on
    # can start after this one, so try again for two minutes.
    AQUALINK_API_URL="http://${repository}aqualink-automate-edge:8099"
    for ((attempt = 0; attempt < 24; attempt++)); do
        for channel in aqualink-automate-edge aqualink-automate; do
            if curl --fail --silent --max-time 2 --output /dev/null "http://${repository}${channel}:8099/api/health"; then
                AQUALINK_API_URL="http://${repository}${channel}:8099"
                break 2
            fi
        done
        [ "${attempt}" -ne 0 ] || bashio::log.info "Waiting for the Aqualink Automate add-on."
        sleep 5
    done
fi
export AQUALINK_API_URL

if bashio::config.has_value 'api_token'; then
    AQUALINK_API_TOKEN="$(bashio::config 'api_token')"
    export AQUALINK_API_TOKEN
fi

MATTER_PORT="$(bashio::config 'matter_port')"
export MATTER_PORT
export MATTER_STORAGE_PATH=/data/matter
# On the host network, 8099 can be the direct LAN port of the main add-on.
export MATTER_BRIDGE_STATUS_PORT=48099

# The image's health check probes the app, which does not run in this container.
echo "http://127.0.0.1:${MATTER_BRIDGE_STATUS_PORT}/healthz" > /run/healthcheck-url

bashio::log.info "Starting the Matter bridge for ${AQUALINK_API_URL}"
exec node /opt/matter-bridge/dist/index.js
