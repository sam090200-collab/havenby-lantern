# Second session: look at a possibly stuck latbench, then clear it.
echo "### uptime-ish"; date
echo "### lantern processes (pid, prio, state, blocked-on, name)"
pidin -F "%a %b %p %J %B %n" | grep -e lantern -e "pid "
echo "### all latbench threads"
pidin -p lantern_latbench 2>&1 | head -20
echo "### cpu hogs: top-ish"
pidin -F "%a %b %p %J %h %n" 2>/dev/null | grep -i "ready\|running" | head -20
echo "### watch.log"; cat /data/lantern/watch.log
echo "### shells with args"
pidin -F "%a %A" | grep -e "sh" | head -20
echo "### kill latbench and the first session's shell"
for P in $(pidin -F "%a %n" | grep lantern_latbench | awk '{print $1}' | sort -u); do echo "kill latbench $P"; kill -9 $P; done
sleep 1
for P in $(pidin -F "%a %A" | grep "sh -s" | awk '{print $1}' | sort -u); do
  if [ "$P" != "$$" ]; then echo "kill shell $P"; kill -9 $P; fi
done
sleep 1
for P in $(pidin -F "%a %n" | grep lantern_latbench | awk '{print $1}' | sort -u); do echo "kill latbench $P"; kill -9 $P; done
echo "### after"
pidin -F "%a %b %p %J %B %n" | grep -e lantern
echo "### journals"
cat /data/lantern/lantern.journal; echo "--"; cat /data/lantern/alerts.journal
echo "### end"
