# SPDX-License-Identifier: GPL-2.0-or-later
"""Another app of the person, for test/test_pim.c: reads and changes the person's store the way
any CalDAV client does (pim's GetAccess, then plain HTTP).
  pim_peer.py get HREF          the object's text (exit 1: not there)
  pim_peer.py put HREF FILE     the file's text at HREF
  pim_peer.py delete HREF
  pim_peer.py mkcal HREF NAME   a new calendar
  pim_peer.py list COLL         the objects' hrefs (decoded), one a line
  pim_peer.py etags COLL        "href etag" for each object
  pim_peer.py default KIND      the default collection of kind (event, todo, journal)"""
import base64
import re
import sys
import urllib.parse
import urllib.error
import urllib.request

from gi.repository import Gio

bus = Gio.bus_get_sync(Gio.BusType.SESSION, None)


def store(method):
    r = bus.call_sync("org.glassine.Pim1", "/org/glassine/Pim1", "org.glassine.Pim1.Store", method, None, None, 0, 30000,
                      None)
    return r.unpack()


url, user, pw = store("GetAccess")
base = re.match(r"(http://[^/]+)", url).group(1)
auth = "Basic " + base64.b64encode(("%s:%s" % (user, pw)).encode()).decode()


def http(method, href, body=None, headers=None):
    h = {"Authorization": auth}
    h.update(headers or {})
    req = urllib.request.Request(base + urllib.parse.quote(href, safe="/@:!$&'()*+,;="), data=body.encode() if body is not None else None, method=method, headers=h)
    try:
        with urllib.request.urlopen(req, timeout=30) as r:
            return r.status, r.read().decode()
    except urllib.error.HTTPError as e:
        return e.code, e.read().decode()


cmd = sys.argv[1]
if cmd == "get":
    st, t = http("GET", sys.argv[2])
    if st != 200:
        sys.exit(1)
    sys.stdout.write(t)
elif cmd == "put":
    with open(sys.argv[3]) as f:
        st, t = http("PUT", sys.argv[2], f.read(), {"Content-Type": "text/calendar; charset=utf-8"})
    sys.exit(0 if st in (200, 201, 204) else 1)
elif cmd == "delete":
    st, t = http("DELETE", sys.argv[2])
    sys.exit(0 if st in (200, 204) else 1)
elif cmd == "mkcal":
    body = ('<?xml version="1.0" encoding="utf-8"?><C:mkcalendar xmlns:D="DAV:" xmlns:C="urn:ietf:params:xml:ns:caldav">'
            '<D:set><D:prop><D:displayname>%s</D:displayname></D:prop></D:set></C:mkcalendar>' % sys.argv[3])
    st, t = http("MKCALENDAR", sys.argv[2], body, {"Content-Type": "application/xml"})
    sys.exit(0 if st in (200, 201) else 1)
elif cmd in ("list", "etags"):
    body = '<?xml version="1.0"?><d:propfind xmlns:d="DAV:"><d:prop><d:getetag/></d:prop></d:propfind>'
    st, t = http("PROPFIND", sys.argv[2], body, {"Depth": "1", "Content-Type": "application/xml"})
    for r in re.findall(r"<(?:\w+:)?response>(.*?)</(?:\w+:)?response>", t, re.S):
        h = urllib.parse.unquote(re.search(r"<(?:\w+:)?href>([^<]+)</", r).group(1))
        e = re.search(r"<(?:\w+:)?getetag>([^<]+)</", r)
        if not h.endswith("/"):
            print(h if cmd == "list" else "%s %s" % (h, e.group(1) if e else ""))
elif cmd == "default":
    print(store("GetDefaults")[0].get(sys.argv[2], ""))
