# SPDX-License-Identifier: GPL-2.0-or-later
"""test/pim-bench.sh: N synthetic events in two calendars of the person's store"""
import base64
import re
import sys
import http.client

from gi.repository import Gio

bus = Gio.bus_get_sync(Gio.BusType.SESSION, None)
url, user, pw = bus.call_sync("org.glassine.Pim1", "/org/glassine/Pim1", "org.glassine.Pim1.Store", "GetAccess", None,
                              None, 0, 60000, None).unpack()
host = re.match(r"http://([^/]+)", url).group(1)
auth = "Basic " + base64.b64encode(("%s:%s" % (user, pw)).encode()).decode()
ZONE = ("BEGIN:VTIMEZONE\r\nTZID:Europe/Berlin\r\nBEGIN:DAYLIGHT\r\nTZOFFSETFROM:+0100\r\nTZOFFSETTO:+0200\r\n"
        "TZNAME:CEST\r\nDTSTART:19700329T020000\r\nRRULE:FREQ=YEARLY;BYMONTH=3;BYDAY=-1SU\r\nEND:DAYLIGHT\r\n"
        "BEGIN:STANDARD\r\nTZOFFSETFROM:+0200\r\nTZOFFSETTO:+0100\r\nTZNAME:CET\r\nDTSTART:19701025T030000\r\n"
        "RRULE:FREQ=YEARLY;BYMONTH=10;BYDAY=-1SU\r\nEND:STANDARD\r\nEND:VTIMEZONE\r\n")


def req(method, path, body, ctype):
    c = http.client.HTTPConnection(host)
    c.request(method, path, body.encode(), {"Authorization": auth, "Content-Type": ctype})
    r = c.getresponse()
    r.read()
    c.close()
    return r.status


cal = "/%s/synthetic/" % user
st = req("MKCALENDAR", cal, '<?xml version="1.0" encoding="utf-8"?><C:mkcalendar xmlns:D="DAV:" '
         'xmlns:C="urn:ietf:params:xml:ns:caldav"><D:set><D:prop><D:displayname>Synthetic</D:displayname></D:prop>'
         '</D:set></C:mkcalendar>', "application/xml")
assert st == 201, st
for i in range(int(sys.argv[1])):
    d = "2026%02d%02d" % (1 + i % 12, 1 + (i * 7) % 28)
    rule = "RRULE:FREQ=WEEKLY;COUNT=20\r\n" if i % 20 == 0 else ""
    st = req("PUT", cal + "ev-%04d.ics" % i,
             "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//Example//Test//EN\r\nCALSCALE:GREGORIAN\r\n" + ZONE +
             "BEGIN:VEVENT\r\nUID:ev-%d@example.org\r\nDTSTAMP:20260101T000000Z\r\nSUMMARY:Event %d <&> ä\r\n"
             "DTSTART;TZID=Europe/Berlin:%sT%02d0000\r\nDTEND;TZID=Europe/Berlin:%sT%02d3000\r\n%s"
             "DESCRIPTION:%s\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n" % (i, i, d, 8 + i % 10, d, 8 + i % 10, rule, "Notes. " * 8),
             "text/calendar; charset=utf-8")
    assert st == 201, st
