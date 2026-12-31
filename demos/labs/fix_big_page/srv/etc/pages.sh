mkdir -p /srv/page
echo "the small page" > /srv/page/small
(head -c 100000 /dev/zero | tr '\0' .; echo "end of the big page") > /srv/page/big
python3 -m http.server -d /srv/page 80 >/tmp/log 2>&1 &
