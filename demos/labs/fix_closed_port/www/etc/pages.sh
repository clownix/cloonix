mkdir -p /srv/page
echo "the page of www" > /srv/page/index.html
python3 -m http.server -d /srv/page 80 >/tmp/log 2>&1 &
python3 -m http.server -d /srv/page 23 >/tmp/log 2>&1 &
