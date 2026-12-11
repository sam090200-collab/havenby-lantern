# Latency run. Do this on an otherwise idle host.
pid_of() { pidin -F "%a %n" 2>/dev/null | grep "$1" | awk '{print $1}' | head -1; }
B=/data/lantern/bin
if [ -z "$(pid_of lantern_watch)" ]; then
  $B/lantern_watch > /data/lantern/watch.log 2>&1 < /dev/null &
  sleep 2
fi
echo "### 0 no load at all, probe priority 50"
$B/lantern_latbench -n 500 -l 0 -p 50 -t 10
echo "### 1 one hog only (one CPU stays free), probe priority 50"
$B/lantern_latbench -n 500 -l 1 -p 50 -t 10
echo "### 2 full load WITHOUT assist, probe priority 50 (expected to stall on this VM)"
$B/lantern_latbench -n 500 -l 4 -p 50 -t 6
echo "### A full load with assist, probe priority 50"
$B/lantern_latbench -n 1000 -p 50 -t 20 -x
echo "### B full load with assist, probe priority 8 (same as load)"
$B/lantern_latbench -n 1000 -p 8 -t 20 -x
echo "### C full load with assist, probe priority 50 again"
$B/lantern_latbench -n 1000 -p 50 -t 20 -x
echo "### watch.log tail"; tail -8 /data/lantern/watch.log
echo "### end"
