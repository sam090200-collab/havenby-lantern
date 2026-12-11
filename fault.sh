# Havenby Lantern - faults on cue, for the filmed demo (autopilot.txt calls this).
#   sh fault.sh kill-scored | freeze-alertd | seen
pid_of() { pidin -F "%a %n" 2>/dev/null | grep "$1" | awk '{print $1}' | head -1; }
B=/data/lantern/bin
case "$1" in
kill-scored)   kill -9 $(pid_of lantern_scored) ;;
freeze-alertd) kill -STOP $(pid_of lantern_alertd) ;;
seen)          $B/lantern_carer seen all > /dev/null ;;
*)             echo "fault.sh: unknown $1" >&2; exit 1 ;;
esac
