# Graphics gate: is Screen running, and can a client draw?
echo "### system"; uname -a
echo "### screen processes"; pidin -F "%a %b %N" | grep -i -e screen -e drm -e io-hid
echo "### /dev/screen"; ls /dev/screen 2>&1 | head
echo "### screeninfo"; screeninfo 2>&1 | head -40
echo "### start software-rendered demo (sw-vsync)"
nohup sw-vsync > /tmp/swv.log 2>&1 &
sleep 3
pidin -F "%a %N" | grep sw-vsync
echo "--- sw-vsync output"; cat /tmp/swv.log
echo "### end"
