#!/usr/bin/env bash
# barpush.sh - talk to the RSVP bar's Pager (Lab > Pager) from a shell.
# Full notes: docs/lab/pager.md. Suggested alias:  alias bar=/path/to/tools/barpush.sh
#
#   bar say [-p quiet|normal|urgent] [-t TITLE] [-f FROM] TEXT...   (or TEXT on stdin)
#   bar meter [-l LABEL] [-n NOTE] [-s running|waiting|done|failed] ID [VALUE [MAX]]
#   bar meter -r ID                              remove a lane
#   bar ask [-T SECONDS] [-N] QUESTION [A [B]]   exit 0 = A, 1 = B, 2 = expired / unreachable
#                                                (-N: tap only, a tilt never answers)
#   bar run [-i ID] [-l LABEL] -- COMMAND...     lane while it runs; exits with COMMAND's status
#                                                (says "still running" every 4 minutes, however long)
#   bar hook                                     a Claude Code hook: event JSON on stdin
#                                                (lane per project; see docs/lab/pager.md)
#   bar status | bar debug
#   bar --dry-run ...                            print the curl command instead of sending
#
# Environment: BAR_HOST (default rsvp-bar.local; use the IP on the idle screen
# if .local names do not resolve), BAR_KEY (the key= value from
# /config/pager.conf on the card, when one is set).
#
# Nothing here can hang or fail a build: every request is capped at 2 seconds
# and an unreachable bar is reported (stderr, plus a notification on macOS),
# never fatal.
set -u

BAR_HOST="${BAR_HOST:-rsvp-bar.local}"
BAR_KEY="${BAR_KEY:-}"
DRY_RUN=0
CURL=(curl -4 -s -m 2 --connect-timeout 1)
# `bar run` repeats "running" this often. Keep it well under the bar's
# kMeterStaleMs (10 minutes): a lane that hears nothing goes grey after 10
# minutes and is reported STALLED after 15.
RUN_HEARTBEAT_S=240
REPLY_TEXT=""
QUIET=0  # 1: never post a desktop notification (bar hook)
HOOK_STAMP=""

usage() {
  sed -n '2,23s/^# \{0,1\}//p' "$0" >&2
}

# Letters, digits and - . _ ~ as they are, every other byte as %XX: right for
# any text in any locale, and still readable in --dry-run.
urlencode() {
  printf '%s' "$1" | od -An -v -tx1 | tr -s ' \n' '  ' | awk '{
    for (i = 1; i <= NF; i++) {
      n = index("0123456789abcdef", substr($i, 1, 1)) * 16 + index("0123456789abcdef", substr($i, 2, 1)) - 17
      if ((n >= 48 && n <= 57) || (n >= 65 && n <= 90) || (n >= 97 && n <= 122) || n == 45 || n == 46 || n == 95 || n == 126)
        printf "%c", n
      else
        printf "%%%s", toupper($i)
    }
  }'
}

# query NAME VALUE [NAME VALUE]... -> "?name=value&..." (empty values left out), plus the key.
query() {
  local out="" sep="?"
  while [ $# -ge 2 ]; do
    if [ -n "$2" ]; then
      out="$out$sep$1=$(urlencode "$2")"
      sep="&"
    fi
    shift 2
  done
  if [ -n "$BAR_KEY" ]; then
    out="$out${sep}k=$(urlencode "$BAR_KEY")"
  fi
  printf '%s' "$out"
}

# call BODY URL [curl args...]: BODY ("" = none) goes on stdin. Sets REPLY_TEXT
# and returns curl's status. With --dry-run it prints the command and returns 0.
call() {
  local body="$1" url="$2"
  shift 2
  REPLY_TEXT=""
  if [ "$DRY_RUN" = 1 ]; then
    if [ -n "$body" ]; then
      printf 'printf %%s %q | ' "$body"
    fi
    printf '%q ' "${CURL[@]}" "$@" "$url"
    printf '\n'
    return 0
  fi
  if [ -n "$body" ]; then
    REPLY_TEXT="$(printf '%s' "$body" | "${CURL[@]}" "$@" "$url")"
  else
    REPLY_TEXT="$("${CURL[@]}" "$@" "$url")"
  fi
}

# The bar did not answer: say so where a person will see it.
unreachable() {
  echo "bar: $BAR_HOST unreachable: $1" >&2
  if [ "$QUIET" = 0 ] && [ "$(uname)" = Darwin ] && command -v osascript >/dev/null 2>&1; then
    # The text travels in the environment, so nothing in it is read as AppleScript.
    BAR_NOTE="$1" osascript -e \
      'display notification (system attribute "BAR_NOTE") with title "bar (unreachable)"' \
      >/dev/null 2>&1 || true
  fi
}

# The bar answered, but not with OK (400 hint, 401, 409...): show what it said.
complain_unless_ok() {
  if [ "$DRY_RUN" = 0 ] && [ "$REPLY_TEXT" != "OK" ]; then
    echo "bar: $REPLY_TEXT" >&2
  fi
}

human() {
  local s="$1"
  if [ "$s" -lt 60 ]; then
    printf '%sS' "$s"
  elif [ "$s" -lt 3600 ]; then
    printf '%sM %sS' $((s / 60)) $((s % 60))
  else
    printf '%sH %sM' $((s / 3600)) $((s % 3600 / 60))
  fi
}

cmd_say() {
  local priority="" title="" from="" opt OPTIND=1
  while getopts "p:t:f:" opt; do
    case "$opt" in
      p) priority="$OPTARG" ;;
      t) title="$OPTARG" ;;
      f) from="$OPTARG" ;;
      *) usage; return 64 ;;
    esac
  done
  shift $((OPTIND - 1))
  local text="$*"
  if [ -z "$text" ] && [ ! -t 0 ]; then
    text="$(cat)"
  fi
  if [ -z "$text" ]; then
    usage
    return 64
  fi
  # text/plain + --data-binary: the bar's web server drops a form body with no '='.
  if call "$text" "http://$BAR_HOST/say$(query p "$priority" t "$title" from "$from")" \
    -H 'Content-Type: text/plain' --data-binary @-; then
    complain_unless_ok
  else
    unreachable "$text"
  fi
  return 0
}

# meter_send ID VALUE MAX LABEL NOTE STATE
meter_send() {
  call "" "http://$BAR_HOST/meter$(query id "$1" v "$2" max "$3" label "$4" note "$5" state "$6")"
}

cmd_meter() {
  local label="" note="" state="" remove=0 opt OPTIND=1
  while getopts "l:n:s:r" opt; do
    case "$opt" in
      l) label="$OPTARG" ;;
      n) note="$OPTARG" ;;
      s) state="$OPTARG" ;;
      r) remove=1 ;;
      *) usage; return 64 ;;
    esac
  done
  shift $((OPTIND - 1))
  if [ $# -lt 1 ]; then
    usage
    return 64
  fi
  local id="$1" value="${2:-}" max="${3:-}"
  if [ "$remove" = 1 ]; then
    value="-1"
    max=""
  fi
  if meter_send "$id" "$value" "$max" "$label" "$note" "$state"; then
    complain_unless_ok
  else
    echo "bar: $BAR_HOST unreachable (meter $id)" >&2  # too chatty for a notification
  fi
  return 0
}

cmd_ask() {
  local timeout=120 tilt=1 opt OPTIND=1
  while getopts "T:N" opt; do
    case "$opt" in
      T) timeout="$OPTARG" ;;
      N) tilt=0 ;;
      *) usage; return 64 ;;
    esac
  done
  shift $((OPTIND - 1))
  case "$timeout" in
    '' | *[!0-9]*) echo "bar: -T takes a number of seconds" >&2; return 64 ;;
  esac
  if [ $# -lt 1 ]; then
    usage
    return 64
  fi
  local question="$1" a="${2:-YES}" b="${3:-NO}"

  if ! call "" "http://$BAR_HOST/ask$(query)" --data-urlencode "q=$question" \
    --data-urlencode "a=$a" --data-urlencode "b=$b" --data-urlencode "t=$timeout" \
    --data-urlencode "tilt=$tilt"; then
    unreachable "ask: $question"
    return 2
  fi
  if [ "$DRY_RUN" = 1 ]; then
    call "" "http://$BAR_HOST/answer$(query id ID)"
    return 0
  fi
  local id
  id="$(printf '%s' "$REPLY_TEXT" | sed -n 's/.*"id":\([0-9][0-9]*\).*/\1/p')"
  if [ -z "$id" ]; then
    echo "bar: $REPLY_TEXT" >&2  # 409: another question is still waiting
    return 2
  fi

  # Once a second until answered or expired. The bar expires the question
  # itself; the extra polls only cover clock slop and a few lost requests.
  local polls=0 misses=0
  while [ "$polls" -lt $((timeout + 10)) ]; do
    sleep 1
    polls=$((polls + 1))
    if call "" "http://$BAR_HOST/answer$(query id "$id")"; then
      misses=0
      case "$REPLY_TEXT" in
        *'"side":0'*) return 0 ;;
        *'"side":1'*) return 1 ;;
        *'"state":"pending"'*) ;;
        *) return 2 ;;  # expired, or the Pager was closed and reopened
      esac
    else
      misses=$((misses + 1))
      if [ "$misses" -ge 10 ]; then
        echo "bar: $BAR_HOST stopped answering" >&2
        return 2
      fi
    fi
  done
  return 2
}

# run_heartbeat ID LABEL: tells the bar the job is still running, every
# RUN_HEARTBEAT_S, until it gets TERM. Silence is how the bar notices a job that
# died without saying so; a healthy long job must not look like one.
run_heartbeat() {
  local id="$1" label="$2" nap=""
  # TERM during the sleep ends at once; during a request it waits for that
  # request (2 s at most), so none can arrive after the final DONE / FAILED.
  trap '[ -n "$nap" ] && kill "$nap" 2>/dev/null; exit 0' TERM
  while kill -0 $$ 2>/dev/null; do  # the wrapper itself was killed: stop
    sleep "$RUN_HEARTBEAT_S" &
    nap=$!
    wait "$nap"
    nap=""
    # An unreachable bar is reported once, by the final post.
    meter_send "$id" "" "" "$label" "" running
  done
}

cmd_run() {
  local id="" label="" opt OPTIND=1
  while getopts "i:l:" opt; do
    case "$opt" in
      i) id="$OPTARG" ;;
      l) label="$OPTARG" ;;
      *) usage; return 64 ;;
    esac
  done
  shift $((OPTIND - 1))
  if [ $# -lt 1 ]; then
    usage
    return 64
  fi
  if [ -z "$id" ]; then
    id="$(basename "$1" | tr -cd 'A-Za-z0-9_-' | cut -c1-15)"
    id="${id:-run}"
  fi
  label="${label:-$id}"

  if [ "$DRY_RUN" = 1 ]; then
    meter_send "$id" "" "" "$label" "" running
    printf '# then run: %s   (repeating the line above every %s s)\n' "$*" "$RUN_HEARTBEAT_S"
    meter_send "$id" "" "" "$label" "EXIT 0 AFTER 0S" done
    return 0
  fi

  meter_send "$id" "" "" "$label" "" running || echo "bar: $BAR_HOST unreachable (run $id)" >&2
  local start code elapsed state note heartbeat
  start="$(date +%s)"
  run_heartbeat "$id" "$label" &
  heartbeat=$!
  # Ctrl-C ends COMMAND, not this wrapper: the lane still gets its FAILED and
  # the heartbeat is still stopped.
  trap ':' INT TERM HUP
  "$@"
  code=$?
  trap - INT TERM HUP
  kill "$heartbeat" 2>/dev/null
  wait "$heartbeat" 2>/dev/null
  elapsed="$(human $(($(date +%s) - start)))"
  if [ "$code" -eq 0 ]; then
    state=done
    note="EXIT 0 AFTER $elapsed"
  else
    state=failed
    note="EXIT $code AFTER $elapsed"
  fi
  if meter_send "$id" "" "" "$label" "$note" "$state"; then
    complain_unless_ok
  else
    unreachable "$label $state: $note"
  fi
  return "$code"
}

# json_field NAME JSON: the string value of "NAME": "..." (no jq; hook JSON is flat enough).
json_field() {
  printf '%s' "$2" | tr -d '\n' | sed -n "s/.*\"$1\"[[:space:]]*:[[:space:]]*\"\([^\"]*\)\".*/\1/p"
}

# hook_lane ID STATE NOTE: sends the lane and remembers what it sent (and
# when) in a stamp file, so tool events can tell whether the bar needs to hear
# "running" again. The stamp is only a throttle: losing it costs one request.
hook_lane() {
  local id="$1" state="$2" note="$3"
  meter_send "$id" "" "" "" "$note" "$state"
  if [ "$DRY_RUN" = 0 ]; then
    printf '%s %s\n' "$state" "$(date +%s)" >"$HOOK_STAMP" 2>/dev/null || true
  fi
}

# A Claude Code hook (docs/lab/pager.md, "Coding agents"): one lane per project,
# named after the working directory (or BAR_HOOK_ID). Never blocks the agent
# for more than a request (2 s), except a permission question, which waits up
# to 30 s for a tap and otherwise leaves the decision to the terminal. Always
# exits 0 and never posts a desktop notification: a hook that fails must not
# stop the agent, and one per tool call would be noise.
cmd_hook() {
  local input="" event cwd tool id
  QUIET=1
  if [ ! -t 0 ]; then
    input="$(cat)"
  fi
  event="$(json_field hook_event_name "$input")"
  cwd="$(json_field cwd "$input")"
  tool="$(json_field tool_name "$input")"
  id="${BAR_HOOK_ID:-$(basename "${cwd:-agent}")}"
  id="$(printf '%s' "$id" | tr -cd 'A-Za-z0-9_-' | cut -c1-15)"
  id="${id:-agent}"
  HOOK_STAMP="${TMPDIR:-/tmp}"
  HOOK_STAMP="${HOOK_STAMP%/}/bar-hook-$id"
  case "$event" in
    UserPromptSubmit) hook_lane "$id" running WORKING ;;
    Notification) hook_lane "$id" waiting "NEEDS YOU" ;;
    Stop) hook_lane "$id" waiting "YOUR TURN" ;;
    SessionEnd)
      meter_send "$id" "-1" "" "" "" ""
      [ "$DRY_RUN" = 1 ] || rm -f "$HOOK_STAMP" 2>/dev/null
      ;;
    PreToolUse | PostToolUse)
      # The agent is working. Tell the bar when the lane is not running (a
      # permission prompt answered in the terminal left it "NEEDS YOU") or
      # once every RUN_HEARTBEAT_S, so a long turn is never grey, STALLED or
      # dropped. Same state, so no chime; nothing at all on most tool calls.
      local last="" since=0
      if [ -r "$HOOK_STAMP" ]; then
        read -r last since <"$HOOK_STAMP" 2>/dev/null || true
      fi
      case "$since" in '' | *[!0-9]*) since=0 ;; esac
      if [ "$DRY_RUN" = 1 ] || [ "$last" != running ] ||
        [ $(($(date +%s) - since)) -ge "$RUN_HEARTBEAT_S" ]; then
        hook_lane "$id" running WORKING
      fi
      ;;
    PermissionRequest)
      # Tap only (-N): a bump or a pick-up that dips one end must never allow
      # a tool call.
      local code=0
      cmd_ask -T 30 -N "$id: ${tool:-TOOL}?" ALLOW DENY || code=$?
      if [ "$DRY_RUN" = 1 ]; then
        return 0
      fi
      case "$code" in
        0) printf '%s\n' '{"hookSpecificOutput":{"hookEventName":"PermissionRequest","decision":{"behavior":"allow"}}}' ;;
        1) printf '%s\n' '{"hookSpecificOutput":{"hookEventName":"PermissionRequest","decision":{"behavior":"deny","message":"Denied on the bar"}}}' ;;
        *) ;;  # expired or unreachable: no decision, the terminal asks as usual
      esac
      ;;
    *) ;;
  esac
  return 0
}

cmd_get() {
  if call "" "http://$BAR_HOST/$1$(query)"; then
    printf '%s\n' "$REPLY_TEXT"
  else
    echo "bar: $BAR_HOST unreachable" >&2
    return 2
  fi
}

if [ "${1:-}" = "--dry-run" ]; then
  DRY_RUN=1
  shift
fi

case "${1:-}" in
  say) shift; cmd_say "$@" ;;
  meter) shift; cmd_meter "$@" ;;
  ask) shift; cmd_ask "$@" ;;
  run) shift; cmd_run "$@" ;;
  hook) shift; cmd_hook "$@" 2>/dev/null; exit 0 ;;
  status | debug)
    if [ "$DRY_RUN" = 1 ]; then call "" "http://$BAR_HOST/$1$(query)"; else cmd_get "$1"; fi
    ;;
  *) usage; exit 64 ;;
esac
