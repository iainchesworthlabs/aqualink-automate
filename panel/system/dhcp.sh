#!/bin/sh
# The answer of the router for one adapter ($interface). METRIC is smaller for Ethernet, so Ethernet comes first.
case "$1" in
  deconfig)
    ip addr flush dev "$interface"
    ip link set "$interface" up
    ;;
  bound|renew)
    ip addr replace "$ip/${mask:-24}" dev "$interface"
    for gateway in $router; do
      ip route replace default via "$gateway" dev "$interface" metric "$METRIC"
      break
    done
    for server in $dns; do echo "nameserver $server"; done > /run/resolv.new
    cat /run/resolv.new > /etc/resolv.conf
    ;;
esac
exit 0
