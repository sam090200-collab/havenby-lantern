# Functional run on QNX: happy path, crash, hang, export. (Latency: vm_cmd_lat.sh)
pid_of() { pidin -F "%a %n" 2>/dev/null | grep "$1" | awk '{print $1}' | head -1; }
B=/data/lantern/bin
echo "### system"; uname -a; id
echo "### binaries"; ls -l $B
echo "### clean start"
for p in lantern_watch lantern_alertd lantern_scored; do P=$(pid_of $p); [ -n "$P" ] && kill -9 $P; done
rm -f /data/lantern/*.journal /data/lantern/watch.log
$B/lantern_watch > /data/lantern/watch.log 2>&1 < /dev/null &
sleep 2
echo "### registered names"; ls /dev/name/local/
echo "### processes"; pidin -F "%a %b %p %J %n" | grep lantern

echo "### 1 happy path"
$B/lantern_ui history
$B/lantern_ui mood 4
$B/lantern_ui phq9 111111100
echo "### 2 elevated total -> SUPPORT alert"
$B/lantern_ui phq9 222222210
echo "### 3 item 9 -> HIGH alert"
$B/lantern_ui phq9 333333302
$B/lantern_ui history

echo "### 4 kill alertd, then submit at once"
kill -9 $(pid_of lantern_alertd)
$B/lantern_ui gad7 3333330
sleep 1
$B/lantern_ui history

echo "### 5 kill scored, then submit at once"
kill -9 $(pid_of lantern_scored)
$B/lantern_ui mood 2
sleep 1

echo "### 6 freeze alertd (SIGSTOP), submit a HIGH"
kill -STOP $(pid_of lantern_alertd)
$B/lantern_ui phq9 000000003
sleep 2
$B/lantern_ui history

echo "### 9 export"
$B/lantern_ui export /data/lantern/summary.txt; cat /data/lantern/summary.txt

echo "### watch.log"; cat /data/lantern/watch.log
echo "### lantern.journal"; cat /data/lantern/lantern.journal
echo "### alerts.journal"; cat /data/lantern/alerts.journal
echo "### stop"
for p in lantern_watch lantern_alertd lantern_scored; do P=$(pid_of $p); [ -n "$P" ] && kill -9 $P; done
echo "### end"
