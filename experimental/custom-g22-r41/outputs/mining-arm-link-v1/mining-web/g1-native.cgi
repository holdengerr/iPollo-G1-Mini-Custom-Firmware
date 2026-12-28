#!/bin/sh
# Reuse g1-admin sessions without refreshing the lifetime on a background poll.
set -f
umask 077
PATH=/usr/sbin:/usr/bin:/sbin:/bin
headers() {
    printf 'Status: %s\r\nContent-Type: %s; charset=utf-8\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nX-Frame-Options: DENY\r\nReferrer-Policy: no-referrer\r\n' "$1" "$2"
    printf "Content-Security-Policy: default-src 'self'; font-src 'self' data:; object-src 'none'; base-uri 'none'; frame-ancestors 'none'; form-action 'self'\r\n\r\n"
}
reply() { headers "$1" application/json; printf '%s\n' "$2"; exit 0; }
denied() {
    if [ "$REQUEST_METHOD" = GET ] && [ -z "$QUERY_STRING" ]; then
        headers '401 Unauthorized' text/html
        printf '%s\n' '<!doctype html><html lang="en"><title>G1 Mini</title><p><a href="/admin.html">Sign in to G1 Mini</a>, then return to the <a href="/cgi-bin/g1-native">mining dashboard</a>.</p></html>'
        exit 0
    fi
    reply '401 Unauthorized' '{"error":"login_required"}'
}
sid=$(printf '%s' "$HTTP_COOKIE" | tr ';' '\n' | sed -n 's/^ *g1m_admin_sid=\([A-Za-z0-9]*\)$/\1/p')
case "$sid" in ''|*[!A-Za-z0-9]*) denied;; esac
file="/tmp/g1m-admin-sessions/$sid.session"
[ -f "$file" ] && [ ! -L "$file" ] || denied
ts=$(sed -n '1p' "$file" 2>/dev/null)
case "$ts" in ''|*[!0-9]*) denied;; esac
now=$(date +%s)
[ "$ts" -le "$now" ] && [ "$ts" -ge "$((now - 604800))" ] || denied
bad() { reply '400 Bad Request' '{"error":"invalid_request"}'; }
unavailable() { reply '503 Service Unavailable' '{"error":"unavailable"}'; }
case "$REQUEST_METHOD:$QUERY_STRING" in
    GET:) [ -r /usr/share/g1-native/dashboard.html ] || unavailable
        headers '200 OK' text/html
        exec cat /usr/share/g1-native/dashboard.html ;;
    GET:metrics)
        status=$(/usr/bin/g1-native status 2>/dev/null) || unavailable
        [ "$(jsonfilter -s "$status" -e '@.api' 2>/dev/null)" = 1 ] || unavailable
        headers '200 OK' 'text/plain; version=0.0.4'
        running=$(jsonfilter -s "$status" -e '@.native.running' 2>/dev/null)
        case "$running" in true) echo 'g1_service_running 1';; false) echo 'g1_service_running 0';; esac
        for k in accepted rejected stale unknown accepted_difficulty verified_per_min accepted_difficulty_per_min elapsed_ms; do
            value=$(jsonfilter -s "$status" -e "@.native.sample.$k" 2>/dev/null)
            case "$value" in ''|*[!0-9.]*|*.*.*|.*|*.) continue;; esac
            printf 'g1_%s %s\n' "$k" "$value"
        done
        /usr/bin/g1-graphs metrics 2>/dev/null || :
        exit 0 ;;
    GET:status)
        status=$(/usr/bin/g1-native status 2>/dev/null) || unavailable
        case "$status" in \{*\}) ;; *) unavailable;; esac
        window=$(/usr/bin/g1-graphs 2>/dev/null) || window=null
        reply '200 OK' "${status%?},\"tuned_window\":$window}" ;;
    POST:*) ;;
    *) bad ;;
esac
# Require a non-simple same-origin browser request. No CORS or OPTIONS.
[ "$HTTP_X_G1_NATIVE" = '1' ] && [ "$CONTENT_TYPE" = 'application/x-www-form-urlencoded' ] || bad
case "$HTTP_ORIGIN" in "http://$HTTP_HOST"|"https://$HTTP_HOST") ;; *) bad ;; esac
case "$HTTP_SEC_FETCH_SITE" in ''|same-origin) ;; *) bad ;; esac
case "$QUERY_STRING" in
    pool)
        /usr/bin/g1-pool-propose 2>/dev/null || reply '409 Conflict' '{"error":"invalid_or_pending"}'
        reply '200 OK' '{"staged":true}' ;;
    command) ;;
    *) bad ;;
esac
case "$CONTENT_LENGTH" in ''|*[!0-9]*) bad;; esac
[ "$CONTENT_LENGTH" -le 32 ] || bad
body=$(dd bs=1 count="$CONTENT_LENGTH" 2>/dev/null)
[ "${#body}" = "$CONTENT_LENGTH" ] || bad
case "$body" in
    action=start) set -- start ;;
    action=stop) set -- stop ;;
    action=restart) set -- restart ;;
    'action=startup&value=mining') set -- startup mining ;;
    'action=startup&value=standby') set -- startup standby ;;
    *) bad ;;
esac
[ -x /usr/bin/g1-native ] || unavailable
if [ "$1" = startup ]; then
    /usr/bin/g1-native "$@" </dev/null >/dev/null 2>&1 || unavailable
    reply '200 OK' '{"saved":true}'
fi
# The supervisor serializes physical requests and records outcomes. A queued
# request never implies success. The browser follows status and event history.
/usr/bin/g1-native "$@" </dev/null >/dev/null 2>&1 &
reply '202 Accepted' '{"requested":true}'
