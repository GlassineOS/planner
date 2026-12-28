# GlassineOS/planner

A pen-first planner for e-ink: month, week and day views in which every text field is
written by hand. The writing stays the person's own ink; under it the planner reads it into
text for search and reminders. Times and dates are set with widgets instead of handwriting,
and each period's page is laid out from a template the person can edit, copy and swap at
any time without losing what was written.

**Early.** The first spec is [`specs/001-planner`](specs/001-planner/spec.md). Built so far:
the day, week and month views with the boards' templates and widgets (GlassineOS/ui
`designs/planner`), handwriting fields as writing regions of the pen interface (each
reading stored with its ink), events as bracket pairs in lanes, drawn down the hour margin or
written into the free time, moved and stretched in 30-minute steps by finger, deleted by a
strike-through or a held finger after a card that asks, and each with its own page (place,
notes, participants, repeat, reminder), the (i) popover, the cog's menu, the template picker and the
template editor (New, Copy, Edit), and entries from elsewhere (spec 002: typed beside the
handwritten ones, their lines kept). Not yet: text mode, search, planning ahead, reminders.

## Building

    make check        # the store and view tests, and offscreen renders in out/renders
                      # (out/renders-1.6 at 1.6 device px per design px, out/renders-2-t150
                      # at a text size of 150 %)
    make install      # PREFIX=/usr; the program, its desktop entry, named after its app id
                      # (org.glassine.Planner), which the launcher starts it under, and its
                      # translations (needs python3)

It needs cairo, pango, wayland-client, wayland-protocols, GlassineOS/ui (`test/ui.sh` clones
it; `UI_SYSTEM=1` uses an installed glassine-ui) and libglassine-handwriting (installed, or
`HW_DIR=$(sh test/hw.sh)` for a clone). Without the handwriting service's writing regions
the planner shows why and doesn't start (FR-001).

The planner draws at the factor the compositor gives its surface (`wp_fractional_scale_v1`
with `wp_viewporter`, else the output's whole scale; GlassineOS/shell spec 012): a design px
is a logical px, so a smaller interface size gives a larger window. Its text follows
`~/.config/glassine/text-size`, the header bar growing with it; the minimums of text and tap
targets use the density of the output from the session's
`$XDG_RUNTIME_DIR/glassine/output-scale`.

Its entries are kept in the person's store (GlassineOS/pim) when the session has its account
service (`org.glassine.Pim1`, running or activatable), else in
`$XDG_DATA_HOME/glassine-planner/planner.ics` (iCalendar). With the store, each series with its
exceptions, each to-do, note, habit and habit mark is one calendar object in its calendar,
read and written over the store's local CalDAV server (`GetAccess`), with the calendars
(`ListCollections`, the accounts' names from `ListAccounts`), the defaults (`GetDefaults`) and
the changes other apps make (`Changed`, `CollectionsChanged`, `DefaultsChanged`) from the bus;
what arrives while the pen writes waits for its pause. A change is journalled at once
(`pim.journal.<pid>`), handed to the store after the idle time and kept in `pim-outbox/` until
the store has it, so an instance that ends or a store that doesn't answer loses nothing. A change
is put into the object's own text (`src/ics.c`): every property, parameter, component, time zone
and fold the person didn't change stays byte for byte, and only what they changed differs, with
the planner's `X-GLASSINE-*`, `DTSTAMP`, and `LAST-MODIFIED` and (no `ORGANIZER`, its times
changed) `SEQUENCE` when it has them. An object another app changed meanwhile gets the same
change put into its new text. The text a change was made to is kept with it, in the outbox and
beside the journal (`pim.orig.<pid>.*`), so this holds over a restart too. At the start the objects as they were last read are shown from `pim.cache` (0600; each object's
href, etag and text, with a checksum; none of it when it isn't whole, and none of a calendar that
isn't listed or is another account's now), then those whose etag differs are read. The cache is
never a reason to send anything. An event deleted elsewhere while its page is open stays on the
page with Keep it and Close. `planner.ics` is neither read nor written then. Where new entries
of each kind go is picked in the planner's settings and written as the store's default
(`SetDefault`).
`GLASSINE_PLANNER_PIM=off` keeps the planner's own file. The template choices are kept in
`templates.conf` in that directory, and templates made or edited on the device in
`templates/ID.tmpl` (one file each; the format is described in `src/tfile.h`; a file with a
shipped template's id replaces that template). `GLASSINE_PLANNER_DATA` sets another directory.

The entries are iCalendar objects: events are `VEVENT`, to-dos and priorities `VTODO`, notes and
habit marks `VJOURNAL` (`X-GLASSINE-KIND` says which). A handwriting field's reading is the
standard text (`SUMMARY`, `DESCRIPTION`, `LOCATION`); its ink, neatened ink, word layout and
display state are `X-GLASSINE-<field>INK`, `…NEAT`, `…WORDS`, `…SHOW` and `…STATE`.
Participants as written are `X-GLASSINE-WITH`, Repeat is `RRULE` and Remind a `VALARM`.

The journal (spec 003) is data first: a journal entry and an event note are each one `VJOURNAL`
(`X-GLASSINE-KIND:journal`, no `X-GLASSINE-SLOT`, which is what tells them from the slot notes of
spec 001) in the journal calendar. `DTSTART;VALUE=DATE` is the date of the page it was written on,
`CREATED` the moment it was begun (its time of day, and the order of the date's entries), and the
text is `DESCRIPTION` with the ink beside it in the usual `X-GLASSINE-INK`, `…NEAT`, `…WORDS`,
`…SHOW` and `…STATE`. An event note names its event with `RELATED-TO;RELTYPE=PARENT:<event uid>`
(the only thing that says it belongs to one); for a note of one occurrence of a repeating event
`X-GLASSINE-OCC:<the occurrence's key>` (its `RECURRENCE-ID` as the planner counts it) says which
occurrence, so the series' other occurrences don't show it, and a change to the series leaves it
where it is. `X-GLASSINE-HEADING` (TEXT) is the event's last known title: shown as a plain "Note on
<title>" when the note belongs to no event any more (the event was deleted with "keep notes", or
elsewhere). A journal entry made elsewhere without a slot (no `X-GLASSINE-KIND`) is shown on its
date's journal page too, typed, in the order of its `CREATED`; the Notes widget of the day view
keeps showing it (spec 002 FR-013). The journal calendar is `journal <href>` in `settings.conf`
(none: the store's local calendar that takes journal entries, "On this device"); it is never the
store's journal default, which the person may have pointed at an account.

The words of entries made elsewhere are shown typed, or, as the person picks in the settings,
in one of the handwriting fonts the planner ships (Patrick Hand, Itim; SIL OFL 1.1, installed
into `share/fonts/glassine-planner/`, see `data/fonts/NOTICE.md`).

Times follow spec 002 FR-040 to FR-044. A timed event the planner makes or moves is written in
the device's time zone (`DTSTART;TZID=…`, with a `VTIMEZONE` for that zone made from the
system's zone data when the file has none; UTC times as `…Z` when the device is on UTC). An
outside event moved in the planner keeps its own zone: a zoned one is written in its `TZID`, a
UTC one in UTC, a floating one in floating time. A `TZID` is read with the file's `VTIMEZONE`
of that name, else the system's zoneinfo (`$TZDIR`, else `/usr/share/zoneinfo`), also for
vendor-prefixed names (`/freeassociation.sourceforge.net/Europe/Berlin`) and the common
Windows names; a time in a zone neither knows shows its clock time and keeps its `TZID`. The device's zone is `TZ`,
else `/etc/localtime`; `GLASSINE_PLANNER_TZ` overrides both (tests). When it changes, zoned
events keep their moment and floating ones their clock time.

Repeats follow spec 002 FR-030 to FR-037. A series (`RRULE` in full, RFC 5545, with `EXDATE`
and `RDATE`) is never shown itself: each occurrence is an event of its own in the views, made
when a day is drawn and never written while unchanged. An occurrence changed on its own is an
exception: a calendar object with the series' `UID` and its `RECURRENCE-ID`, carrying what the
planner doesn't model of the series (attendees, other apps' properties). This and following
events ends the series (`UNTIL`, or its `COUNT` split) and starts a new one with a new `UID`;
All events changes the series, its weekdays turned with a move, and each exception keeps what
it changed on its own. Deleting one occurrence adds an `EXDATE`. Repeating to-dos show their
open occurrence; search lists a series once, at its next occurrence. The page's Repeat writes
`FREQ=…` and keeps another app's rule while it isn't changed. A series and its exceptions are
told apart by `UID` and `RECURRENCE-ID` everywhere, the journal too.

Calendars follow spec 002 FR-001 to FR-004 and FR-020. The store's calendars (pim's collections:
name, where they are, the kinds they take, read-only) are listed in the planner's settings with
a Show switch each; a hidden calendar's entries leave every view and search and aren't counted as
hidden entries, and the choice is kept in `settings.conf` (`hide <href>`). A new entry goes to its
kind's default calendar: events to the events default, to-dos and priorities to the to-dos
default, notes and habit marks to the journal default. An event's card names its calendar when
there is more than one; its page has a Calendar row that moves it (a series as a whole) to
another writable calendar that takes events. A read-only calendar's entries can't be written
into, moved, ticked or deleted; their card says "Read-only" and their page only shows. The last
row of the Calendars section opens Settings on its accounts page (`glassine-shell launch
glassine-settings new accounts`). Without the store the planner keeps its own file and shows no
Calendars section.

An entry the planner didn't write (no `X-GLASSINE-KIND`: made by another calendar app) is an
outside entry (spec 002); once the planner has written it, `X-GLASSINE-ORIGIN:elsewhere` says so. Its text is shown typed in the voice's text face, beside the
handwritten entries; the person can write after it with the pen or change it in text mode. The
words that came from elsewhere are listed in `X-GLASSINE-<field>OUTSIDE` (a TEXT value:
`start+length` in bytes of the field's text for each word, separated by spaces, such as
`0+4 5+4`): a word keeps that mark until the person changes it, and only marked words are
shown typed (or, later, in another hand); the person's ink and edited words are theirs. Every
line of an entry the planner doesn't model (links, attendees, categories, exceptions, a
duration, more reminders, other apps' `X-` properties, components inside it) is written back as
it came, and so is each line it does model (times with their time zone, a repeat rule, a status,
a text with its language) while the planner hasn't changed what it read from it. The file's time
zones (`VTIMEZONE`) are kept with it.

`settings.conf` holds `outside hand` when the person chose Another hand for outside entries
(spec 002 FR-016; Typed without it). It takes effect only while the system announces another
hand, which the pen interface doesn't yet (GlassineOS/handwriting spec 007): until then outside
entries are typed, and the planner's settings have no row for the choice (its board is still
to be made).
The file is the planner's own store until it moves to the system's calendar and contacts store
(GlassineOS/docs decision 0017): the same objects over CalDAV, with a local cache for speed.

`test/device/` holds two tools for a device check: `region-smoke.c`, a window with one
writing region that prints what reaches it, and `pen-inject.c`, a virtual screen tablet
(uinput) that draws straight lines.

GlassineOS is a hobby project, written largely with AI coding agents and not reviewed by
experts. Only what a change says was checked on hardware has been.

## Languages

The interface follows the device's language (`src/i18n.h`): English is in the source, a
translation is `po/LANG.po` (German: `po/de.po`), installed as
`share/locale/LANG/LC_MESSAGES/glassine-planner.mo`. The language is read when the planner
starts. What is stored stays English, and the person's writing is never changed. After changing a
text, `tools/i18n update` brings the catalogues up to date; `make check` fails while one lacks a
text, and renders the screens in German into `out/de/out/`.

## License

GPL-2.0-or-later (`LICENSE`).
