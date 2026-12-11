# One deliberate fault per call: sh -s <number>. Used by demo.bat.
pid_of() { pidin -F "%a %n" 2>/dev/null | grep "$1" | awk '{print $1}' | head -1; }
B=/data/lantern/bin
case "$1" in
1) P=$(pid_of lantern_scored); kill -9 $P && echo "killed lantern_scored (pid $P)";;
2) P=$(pid_of lantern_scored); kill -STOP $P && echo "froze lantern_scored (pid $P)";;
3) P=$(pid_of lantern_alertd); kill -9 $P && echo "killed lantern_alertd (pid $P)";;
4) P=$(pid_of lantern_alertd); kill -STOP $P && echo "froze lantern_alertd (pid $P)";;
5) tail -14 /data/lantern/watch.log;;
6) $B/lantern_ui --day -2 mood 2; $B/lantern_ui --day -1 mood 2;;
*) echo "unknown action $1";;
esac
if [ "$1" -le 4 ] 2>/dev/null; then sleep 2; echo "--- two seconds later"; tail -4 /data/lantern/watch.log; fi
