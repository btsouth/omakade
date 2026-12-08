#!/bin/sh
# A hyprctl for tests: answers from files beside it and records every call, one per line.
d=$(dirname "$0")
printf '%s|' "$@" >> "$d/calls"; printf '\n' >> "$d/calls"
case "$1 $2" in
  "eval return 1") cat "$d/available" ;;
  "-j clients") [ -e "$d/stalled" ] && exit 1; cat "$d/clients" ;;
  "-j activewindow") cat "$d/active" ;;
  eval*) cat "$d/eval"
    # A tag that worked shows on the window, as it does in Hyprland.
    case "$2" in *window.tag*)
      grep -q '^ok' "$d/eval" || exit 0
      a=$(printf '%s' "$2" | sed -n 's/.*address:\(0x[0-9a-fA-F]*\).*/\1/p')
      sed -i "/\"address\":\"$a\"/{s/\"tags\":\[\]/\"tags\":[\"game\"]/;t;s/\"tags\":\[/\"tags\":[\"game\",/}" "$d/clients" ;;
    esac ;;
esac
