# Feature Specification: Journal and event notes

**Feature Branch**: `spec-003-journal-and-event-notes`
**Status**: Draft
**Input**: "A Journal view beside Day, Week and Month: a quiet page per date with paper to
write on by hand, as many entries per day as the person likes, written exactly as tactile as
the rest of the planner. Events can carry several handwritten notes too. The journal and the
calendar point at each other. The paper can answer: it shows related journals, events and
to-dos, found by meaning, on the page for as long as the person is looking at them."
**Builds on**: [001 the planner](../001-planner/spec.md) (handwriting fields, no relayout
while writing, entries as standard calendar objects, search); [002 synced calendars](../002-synced-calendars/spec.md)
(calendars, defaults, outside entries); GlassineOS/search spec 001, the system semantic
search service ("search 001" below); GlassineOS/handwriting spec 005 (writing regions).

## Context

A paper diary is a page per day and nothing else on it. The planner's day view is built for
planning: an agenda, to-dos, notes in named slots. Writing a few paragraphs about a day
there competes with everything else on the page. The journal is the other half: a view that
is only paper, where the person writes as much or as little as they want, several times a
day if they like, and finds it again later.

Writing in the journal is the planner's writing, not a second kind: the same writing
areas, the same pen path, the same readings, the same rule that nothing moves while the pen
writes, the same rewrapping of ink when a field's width changes. This spec does not restate
them; it says where the journal uses them (001 FR-005–FR-016, FR-046, FR-047, and the
rewrapping in 001 scenario 1).

Two related things are added: an event can carry several handwritten notes of its own, and
the page can answer the person's question with related entries from everything the planner
holds, found by meaning through the system's search service (search 001). Drawings in the
journal come later; this spec only keeps room for them (FR-015).

Terms used below:

- **Journal view**: the planner's fourth view, beside day, week and month.
- **Journal page**: what the journal view shows for one date.
- **Journal entry**: one handwritten text of a date, in the person's journal, separate from
  the other entries of that date. A date has any number of them.
- **Event note**: a handwritten note that belongs to one event. An event has any number of
  them.
- **Paper**: the page's ruling: lined or blank.
- **Header bar**: the planner's one bar at the top (001 FR-003), on every journal page and
  never hidden: the date, Month | Week | Day | Journal, previous, today, next, the page marks
  (FR-009a) and the (i).
- **Tools**: the journal view's paper, New entry, Show the day's events and the day's
  entries, at the foot of the page, hidden while the person writes (FR-003).
- **Page**: what the screen shows of a long journal page below the header bar; a date whose
  paper outgrows the screen is several pages, flipped through (FR-009a).
- **Row card**: the small card a finger tap on empty paper opens (FR-039b).
- **Entry card**: the small card a finger tap on an entry opens beside it, with what can be
  done to that entry (FR-039).
- **Reply note**: the transient note in which the paper answers an entry (FR-041).
- **Journal calendar**: the calendar that holds journal entries and event notes; its place
  is a setting, on this device or in one of the person's accounts (FR-024).
- **Slot note**: a note of the planner's own, written in a named slot of a day (001 FR-022).

## User scenarios

### Scenario 1 – Write a page of the day (Priority: P1)

**Given** the journal view on today, **When** the person opens it, **Then** the screen is
paper and the first line of a new, empty entry, with nothing else on it. **When** the person
writes, **Then** the ink goes down as it does in the day view, nothing moves while the pen
writes, and a moment after a pause the entry's reading is stored. **When** the person
stops, **Then** the page keeps only paper and ink, with no control or prompt. **When** the
person comes back in the evening and writes again below, **Then** it is the same entry when written
below it; **When** the person starts a new entry (FR-008), **Then**
the day has two entries, in the order they were begun.

### Scenario 2 – The header bar stays, the tools get out of the way (Priority: P1)

**Given** the journal page with ink on it, **Then** the header bar is there with the date and
Month | Week | Day | Journal, previous, today and next, and the paper holds nothing else.
**When** the person taps a finger on the foot edge of the page reserved for it, **Then** the
tools appear (the paper, New entry, the day's events, the day's entries); **When** nothing is
touched for a short time, or the pen touches the page, or the person taps outside the tools,
**Then** they are gone again, in one refresh of only the area they covered, and the ink and
its place have not moved. The header bar is never among what goes.

### Scenario 3 – Several entries and several days (Priority: P1)

**Given** a day with three entries, **When** the person opens its journal page, **Then** the
entries are shown one after the other in the order they were begun, separated by a quiet
rule and each entry's time of day; **When** the person turns to the previous day, **Then**
its page shows its entries the same way, or an empty entry when it has none.

### Scenario 3a – A long day is several pages (Priority: P1)

**Given** a day whose entries fill the screen, **When** the person writes on the last row of
the page and pauses, **Then** the paper has gained a row below, the page flips to the page
that holds it in one refresh, and the header bar's page marks read "2/2". **When** the person
swipes down on the page or taps the left page mark, **Then** the page before shows, with
everything on it where it was; swiping up or the right page mark shows the next. Nothing
written is ever out of reach.

### Scenario 3b – A tap never types (Priority: P1)

**Given** the journal page, **When** the person taps a finger on empty paper, **Then** a
small card opens at the row with "Edit" and nothing has changed on the page and no keyboard
is up; **When** the person taps "Edit", **Then** text mode opens for that row. **When** the
person taps elsewhere or puts the pen on the page, **Then** the card is gone and the pen
writes as ever. A tap on an entry opens its card as before (FR-039). Text is typed only
after tap, card, "Edit".

### Scenario 4 – A day with entries is marked in the calendar (Priority: P1)

**Given** days with journal entries and event notes, **When** the person opens the week or
month view, **Then** each such day carries a small mark; **When** the person taps the mark,
**Then** the journal page of that day opens, and the header bar's navigation returns to the view
it came from.

### Scenario 5 – Notes on an event (Priority: P1)

**Given** the card of an event, **When** the person taps "Add note", **Then** an event note
page opens, headed by the event's title (the person's ink) and date, with paper to write on.
**When** the person writes there, closes it and later adds another, **Then** the event
holds two notes, listed in the Notes row of its page in the order they were begun, each as a line of its ink
and the time it was begun; a tap on one opens it. **When** the event is moved to another
day, **Then** its notes go with it.

### Scenario 6 – The day's journal in its context (Priority: P2)

**Given** a day with two journal entries and an event with a note, **When** the person opens
that day's journal page, **Then** the event's note is among the entries, in the order begun,
marked by a small heading with the event's title; **When** the person chooses "Show the
day's events" from the tools, **Then** the day's events appear faintly in the margin,
beside the entries, in time order, and a tap on one opens its card; **When** the person
writes again, **Then** they are gone.

### Scenario 7 – The paper replies (Priority: P2)

**Given** a journal page with an entry that reads "when did I last see Anna?", **When** the
person taps that entry with a finger, **Then** its card opens beside it with what can be done
to the entry: delete it, type it, and ask. **When** the person taps "Ask", **Then** the card
closes and after a moment a note appears on the right of the page just below that entry,
like a sticky note put on the paper in answer: in the planner's own type and plainly not
the person's ink, a few related journal entries, events and to-dos, each with its date and
a short excerpt. **When** the person taps a result, **Then** it opens (a journal entry on
its page, an event on its card, a to-do in its view). **When** the person writes again,
turns the page or taps anywhere else, **Then** the note is gone and nothing of it remains
on the page, in the entry or in the store.

### Scenario 8 – Where the journal lives, by choice (Priority: P2)

**Given** a person who hasn't changed anything, **When** they write journal entries,
**Then** the entries live only on the device ("On this device"). **When** the person picks
one of their accounts as the journal's place, **Then** the planner first checks that the
account's calendar server accepts journal entries, and only an account that does is offered
(where the server doesn't say, the planner tries once and, if it is refused, says why in
plain words); the entries then sync with that account as often as the sync interval says,
which may be once a day; writing never waits for it. **When** the person picks "On this
device" again, **Then** the entries stay on the device and nothing more is sent.

### Scenario 9 – Search without the service (Priority: P3)

**Given** a system whose search service isn't there or whose index is still empty, **When**
the person taps "Ask" on an entry's card, **Then** the reply note says so in one line and
offers a keyword search over the same entries. **Given** a service that is there but is
started by the call (it exits when idle) or does not answer, **Then** the planner waits for
the start and shows nothing until the answer comes, and says "isn't there" only when
there is none.

### Scenario 10 – The paper in portrait and landscape (Priority: P3)

**Given** a journal page with ink, **When** the device is turned, **Then** the page is
shown in the new orientation by the rules of 001 (ink rewrapped by its words into the new
width, each word's ink as written), once, after the pause.

### Scenario 11 – The day's slot notes on its page (Priority: P3)

**Given** a day with a note in the planner's slot "morning notes" and one journal entry,
**When** the person opens that day's journal page, **Then** the slot note shows above the
entry in a frame with the slot's name, in a lighter shade, plainly apart from the person's
entries; **When** the person writes on it with the pen or strikes it through, **Then**
nothing is kept; it is changed only in the day view.

## Requirements

### The view

- **FR-001**: The planner has a journal view beside day, week and month. The header bar's
  navigation (001 FR-003) names it alongside the others; from any period the person can open
  the journal page of a date it contains or lies in. The header bar is shown on every
  journal page, always: it is no tool and nothing hides or shows it.
- **FR-002**: A journal page shows one date. Its content is paper, the entries of that
  date and the day's slot notes set apart (FR-025a): nothing else. The person's template choices (001 FR-030) don't apply to it: there are
  no widgets and no templates for the journal.
- **FR-003**: **Header bar and tools.** The journal page's header bar (001 FR-003) is always
  shown, while the person writes too; the page lies below it and nothing is drawn under it.
  It holds the date (which opens the date picker of 001 FR-018), Month | Week | Day |
  Journal, previous day, today, next day, the page marks (FR-009a) and the (i). The journal's
  tools are hidden while the page is shown and while the person writes: the paper (FR-004),
  New entry (FR-008), Show the day's events (FR-012) and the day's entries (FR-009). They lie
  over the foot of the page and take no room from it: showing them moves nothing. A tap with a
  finger on the area reserved for it at the foot shows them; they hide again by themselves
  after a short time without touch, when the pen is put down on the page, or on a tap outside
  them. Showing or hiding them redraws only the area they cover and never moves ink (001
  FR-046, FR-047). Asking is not among them: it belongs to an entry (FR-039).
- **FR-004**: **Paper.** The person chooses lined or blank paper in the tools; the choice
  is kept with the planner's settings and applies to every page. Ruling is part of the page,
  never of the ink, and doesn't print into a reading.
- **FR-005**: The journal page has no animation, no counters and no prompts; a new page of a
  date with no entries is an empty first line of paper, not a notice (001 FR-061).

### Writing

- **FR-006**: Every journal entry is written in handwriting fields exactly as 001 says of
  every text field: the same writing region per field, the same pen path and tactile
  behaviour, ink always the person's own (001 FR-005–FR-011), the same text mode and the
  same editing of readings (001 FR-012–FR-016), the same opt-ins Neaten and Set in Autograph
  (001 FR-011), and the same erasing. One thing differs from a plain field: a finger tap never opens text mode directly (the
  same holds for every field in the period views, 001 FR-012). A tap on an entry opens its card
  (FR-039) and a tap on empty paper opens the row card (FR-039b); text mode is "Edit" on
  the card, the only way into machine text in the journal (the cog's text mode for the whole
  view excepted, 001 FR-013). The pen writes and opens nothing. The journal adds no other
  writing behaviour of its own.
- **FR-007**: Nothing moves while the person writes (001 FR-046). An entry grows only after
  the pause, in one refresh of the area it gains. Ink is anchored to its field and is never
  scaled (001 FR-047). When the width of the page changes (orientation, or the margin for the day's events
  shown or hidden, FR-012), ink is rewrapped by its words onto the lines of the new width, each
  word's ink as written, exactly as titles are in 001 scenario 1.
- **FR-008**: **Many entries per date.** A journal page shows the entries of its date in the
  order they were begun. Writing continues the entry whose field the pen goes down in. A new
  entry starts with the pen: a pen-down on the empty paper after the last entry, outside any
  existing entry, begins a new one; the tools' New entry does the same. Two entries are
  never joined by writing, and an entry the person has left empty is not kept. The person
  deletes an entry by striking it through (the strike-through of 001 scenario 2)
  and confirming on a card, as for an event; the card says how many words it holds.
- **FR-009**: **The day's entries.** The tools list the date's entries (and event notes,
  FR-020), each as a line of its ink and the time it was begun; a tap goes to it, on the
  page that holds it (FR-009a).
- **FR-009a**: **Pages.** The paper grows by rows as the person writes (FR-007) and what
  grows past the screen is never out of reach: a journal page whose slot notes, entries and
  open paper are taller than the screen below the header bar is shown as pages, one screen
  each, the way Home shows one screen of widgets at a time (Home FR-001). A page ends before
  the line, slot note or entry beginning that would not fit whole, so no line of ink or
  ruling is cut by the fold; an entry taller than a screen continues on the next page at a
  line. The header bar's page marks, "‹ 2/3 ›", show the page and the number of pages, and
  turn to the page before and after; they are there only when there are two or more pages.
  A swipe of a finger down or up on the page turns it the same way; a swipe is no writing and
  moves no ink. A page turn is one refresh of the page, shows the page as it was laid out
  and keeps what the tools or a card showed closed. When the person writes and pauses and
  the paper has gained a row that lies on a later page, that page is shown. Opening a date
  shows the first page (the one with its open paper for a date reached by "New entry"); a
  tap in the day's entries, or the reply note's result, shows the page of its entry. No page
  turn moves, rewraps or scales any ink.
- **FR-010**: An entry is kept as soon as it is written (001 FR-024). Opening the journal
  page of a date, turning to another and closing the planner lose nothing.
- **FR-011**: **Time of an entry.** Each entry carries the time of day it was begun. It is
  shown quietly at the edge of the entry, outside its writing area, and set by the planner,
  not written.
- **FR-012**: **The day's events in the margin.** On request ("Show the day's events" in the
  tools) the journal page shows that date's events faintly in its margin, one line each
  in time order, their titles as the person's ink in the lighter shade the planner uses for
  what is not being written (001 FR-060), The margin is reserved only while they are shown: the page is then narrower by it and
  the entries' ink is rewrapped by its words (FR-007); while they are hidden the writing
  area has the page's full width.
  A tap on one opens its card. They are gone when the person writes again, turns the page or
  taps the control again; whether they show is not kept.

### Ties both ways

- **FR-013**: **Day and week views.** Day and week views mark the dates that hold journal
  entries or event notes with a small mark in the date's header. The mark is the same wherever
  the date appears (a month view's day included) and doesn't change a template; it is the
  planner's own small drawing, never a widget. A tap on the mark opens that date's journal
  page; the header bar's navigation returns to the view the person came from.
- **FR-014**: **Event cards and pages.** An event's card (001 FR-018) has "Add note" and says
  how many notes the event has (FR-019). The event's page has one "Notes" row: the typed
  notes of the calendar entry (its description) first, then the event's handwritten notes
  (FR-016) in the order begun, each as a line of its ink and the time begun, with "Add note"
  in the same row. From a note, the card is one tap away.
- **FR-015**: **Room for drawings.** A journal page can hold, between and around writing
  fields, areas that are writing regions with reading off (handwriting spec 005, the same as
  the planner's drawn event blocks): the person's ink in them is kept as ink and never read
  (001 FR-009). This spec doesn't specify drawing tools, how such an area is made, or how it
  shows in a day's list of entries; nothing in this spec may stop it being added: entries
  keep their ink in a way that allows more than readings (FR-020 of 001, FR-023 below).

### Event notes

- **FR-016**: **A note belongs to its event.** An event has any number of event notes. A note
  is written like a journal entry (FR-006–FR-008, FR-010) on a page headed by the event's
  title and date; it belongs to that one event for as long as the event exists.
- **FR-017**: **Where a note shows.** A note is shown from its event's card (FR-014), and in
  the journal page of its date among the other entries, in the order begun, under a small
  heading with the event's title (FR-018). It is listed with the date's entries (FR-009).
  A note never shows in an agenda, in a template or as an event.
- **FR-018**: **Context.** A tap on the heading of a note opens the event's card. Changing
  the event's title changes the heading everywhere.
- **FR-019**: **Moving and deleting.** Moving an event to another day moves its notes with it.
  Changing an event's time within the day changes nothing about them. Deleting an event asks
  about its notes: its card says "This event has n notes" with two choices, Delete event and
  its notes, and Delete event, keep notes. The latter leaves them as journal entries of the
  date, each with the event's last title as a plain heading ("Note on <title>"), no longer
  belonging to any event.
- **FR-020**: **Repeating events.** A note written on one occurrence of a repeating event
  (002 FR-030) belongs to that occurrence: it is shown in the journal of that occurrence's
  date and on that occurrence's card, and not on the series' other occurrences. Changing the
  series (002 FR-032) doesn't move or remove its occurrences' notes. A note for every
  occurrence of a series may come later.

### Stored as calendar objects

- **FR-021**: **Journal entries are calendar journal entries.** Each journal entry and each
  event note is a standard calendar journal object (001 FR-020), kept in the system's store.
  Its date is the date of the page it was written on (the entry's day, without a time
  of day). The time it was begun is kept in the object's creation time. Its text is the
  entry's reading (001 FR-025a). Journal entries are distinguished from the planner's
  slot notes (001 FR-022) by having no slot.
- **FR-022**: **An event note names its event.** An event note carries a standard link to its
  event (related-to, parent), so an app that knows nothing of the planner still shows the
  note and the event as related objects. The link is the only thing that says a note belongs
  to an event; it follows the event when the event is moved (FR-019).
- **FR-023**: **Ink beside the entry.** The ink of an entry, its reading and the person's
  text-mode edits are kept with it, as the ink of an event is (001 FR-021, FR-025a), and
  move with it. The ink of drawings (FR-015) is kept there too. An app that doesn't know the
  ink shows the entry's text. In the store and on sync, the ink of a journal entry and of an
  event note behaves exactly as the ink of an event does (FR-028).
- **FR-024**: **The journal calendar and its place.** Journal entries and event notes are
  kept in the journal calendar, whose place is a setting in the planner's settings: "On this
  device" (the default; a calendar that is never synced) or one of the person's accounts.
  A remote place is offered only for an account whose calendar server accepts journal
  entries. The planner finds this out with a cheap check of what the server says it supports
  (for a calendar, the component types it holds) and, where the server says nothing, by
  trying once with an entry and reporting a clear reason if the server refuses it; an account
  that refuses isn't offered and says why. Changing the place moves the existing entries and
  notes to the new one, with their ink, after the person has confirmed on a card that says
  how many. An event note lives in the journal calendar, linked to its event (FR-022), not in
  the event's calendar, even when the event is in another.
- **FR-025**: **Outside journal entries.** A journal entry made by another app or arrived
  by sync (without the planner's ink) is shown in the journal page of its date in the
  order of its creation time, typed in the voice and in the font or other hand the person
  chose for outside entries (002 FR-016); when its calendar is read-only the person can write
  below it in a new entry but not into it (002 FR-020). An outside journal entry without a
  slot (002 FR-013's "Notes") is a journal entry here.
- **FR-025a**: **The day's slot notes.** The journal page of a date also shows the planner's
  slot notes (001 FR-022) of that date, above the entries, each in a frame under its slot's
  name, in the lighter shade of what is not being written (001 FR-060), plainly set apart
  from the journal's entries. They are read-only there: a pen stroke, a strike-through and a
  tap change nothing; they are changed in the day view. They are not journal entries: the
  date's list (FR-009) and the marks (FR-013) don't count them. A way to hide them may come
  later as an option.

### Sync

- **FR-026**: **Place decides what leaves the device.** With the journal calendar "On this
  device", journal entries and event notes never leave it (the calendar's events and to-dos
  sync as the person's account says, 002). With an account as its place, they sync with that
  account on the account's schedule, as the interval of FR-027 says.
- **FR-027**: **Interval.** The planner has a setting for how often the journal syncs: hourly,
  daily, or only when the person asks. Sync may be very asynchronous: the planner never
  waits for it, a person never sees a delay in writing, and an entry written just now reaches
  the account at the next sync. The default is once a day.
- **FR-028**: **What syncs: ink as for events.** An entry that syncs carries its reading as
  its text and its ink, its text-mode edits and its slot or template data beside it,
  exactly as 001 FR-025a says for every entry, and the ink of a journal entry or an event
  note travels, is kept by other apps and is shown after another app's change by that same
  rule: an app that doesn't know the ink keeps it; where another app has changed the text of a
  handwritten field, the field shows that text typed and its earlier ink no longer shows.
  The journal adds no ink rule of its own. Changing the place back to "On this device"
  sends nothing more and doesn't delete anything from the account unless the person asks on
  a card.
- **FR-029**: **Privacy.** The person's journal never leaves the device except by the sync of
  FR-026–FR-028. In particular it isn't part of any handwriting sample donation or export
  of handwriting samples unless the person chooses it, entry by entry or as an explicit
  "Include my journal" choice there; it is never preselected. Search (FR-040–FR-048) leaves nothing: it works with the system's
  on-device service (search 001) only.

### An entry's card, and the paper replies

- **FR-039**: **Entry card.** A finger tap on a journal entry or an event note (its ink, its
  lines or its time) opens its card beside it, the way a tap on an event's title opens the
  event's card (001): under the entry's last line, or above its first line where there is no
  room below. The card says when the entry was begun and its date (for a note, also the
  event's title), each as a button the card marks as touchable (FR-039a; a note's date is
  its event's day and is no button), and holds the entry's actions: "Delete entry", which
  asks first in the card itself (Keep, Delete entry); "Edit", which opens text mode for the
  entry (001 FR-012); and "Ask" (FR-040). An action is shown only when it can be done: an entry with no
  reading (only a drawing, or nothing the recognizer could read) has no "Ask". A tap outside
  the card, the pen put down, or turning the page closes it, in one refresh of its area;
  the ink has not moved. A tap on a note's heading still opens the event's card (FR-018).
- **FR-039b**: **Row card.** A finger tap on empty paper (the open paper after the last entry,
  or an empty date's first line) opens the row card beside the tapped row: under it, or above
  it where there is no room. It names what a tap on paper can do and holds "Edit", which opens
  text mode for the row (001 FR-012): an entry written in text mode is kept as any other
  (FR-008). The card holds no "Ask" and no "Delete entry": there is nothing to ask or delete.
  A tap outside the card, the pen put down, a page turn or leaving the page closes it, in one
  refresh of its area; the paper under it has not changed and no keyboard has been shown.
- **FR-039a**: **Changing an entry's time and date.** Times and dates are never written
  (001 FR-018), so the entry card's time and date open the widgets the planner already uses
  for events, in their look, at touch size and for finger or pen:
  - the time opens a picker beside the card with the hour and the minute each between − and
    +: the hour moves by 1 and the minute by 5, round the clock. The picker shows the time it
    would set, and has "Cancel" and "Set". Set moves the entry; Cancel, a tap outside it, the
    pen put down or turning the page closes it and leaves the entry as it was;
  - the date opens the month of the date picker of 001 FR-018 in the card's place (the month
    is too tall to sit beside it), below the entry: the entry's day ringed, the arrows
    stepping the month, a tap on a day moves the entry to it at once.
    Cancel, a tap outside, the pen put down or turning the page leaves it as it was;
  - an entry moved within its day takes its place among the day's entries by its new time,
    and an entry moved to another day shows on that day's page, by its time, and no longer
    on this one; two entries at the same minute keep the order they had, the moved one
    last. The page stays on the day it was on. The move changes only when the entry was
    begun and, with the date, the day it belongs to: its ink, its reading and its
    place in the entry's own lines are untouched, and nothing moves while the person
    writes (FR-007). Its search entry follows with the next batch (FR-047);
  - an event note's time is changed the same way, among its date's entries; its date is its
    event's day and is changed only by moving the event (FR-019);
  - the picker and the move are no animation: the picker appears in one refresh of its area,
    each tap on − or + changes only the time in it, and the move redraws only the entries
    between the entry's old and new place (or, on another day, the place it leaves), in
    one refresh.
- **FR-040**: **Ask.** "Ask" on an entry's card is the one deliberate way to make the paper
  answer; nothing the person writes starts it, however it reads: a written question mark
  doesn't, because ordinary question marks would set it off. A side button of the pen may
  start it too later. The entry itself is the question: the planner takes the entry's
  reading (its last 300 characters when it is longer; a trailing question mark is not
  part of it) and asks the search service (search 001) for related entries from the
  planner's collection (FR-044). The card closes when the person taps "Ask".
- **FR-041**: **The reply note.** The answer is a note laid on the page, aligned to the right
  edge just below the asked entry's last line, the way a reply stands on the right in a
  conversation and a sticky note sits on paper: a slip of its own shade with a quiet edge,
  narrower than the page, so it never reads as part of the page or of the person's ink.
  It is in the planner's type in the shade of text that is not the person's (001 FR-060).
  It shows at most 8 results; each result is a short block (kind and date, then an excerpt
  of its reading in about 80 characters, no ink), and a "More" shows the next 8. Its foot
  says when the index was last brought up to date (FR-047). It is drawn in one refresh of
  its area. It may cover the paper or ink below the entry while it is there, never the
  asked entry; where the page has too little room below the entry it shows as many
  results as fit, then More, and with More its results scroll inside it. It has no title
  and no close mark.
- **FR-042**: **Transient.** The note is not the person's ink, is not in the entry, not in
  its reading, not in the store and not in the ink the planner shares. It is not
  searchable and doesn't count as the entry changing. When it is gone, the page is as it
  was, byte for byte.
- **FR-043**: **Done.** The note is gone, in one refresh of its area, when the person
  (a) puts the pen down on the page (the stroke then begins as writing), (b) turns the page
  or leaves the journal view, (c) taps anywhere outside it, (d) asks again on any entry (then
  the new note replaces it), or (e) after a long time with no touch (default 10 minutes),
  or when the screen goes to sleep.
- **FR-044**: **What the planner asks of.** The planner gives the search service (search 001)
  one collection of its own, whose documents are the readings of: journal entries, event
  notes, events (title, description, place), and to-dos, each with its date, kind and, for a
  note, its event's id. The planner decides what to submit; it doesn't submit ink, outside
  calendars it doesn't show (002 FR-004), or a read-only calendar's entries that the person
  has hidden. It has no embedding of its own.
- **FR-045**: **Results.** A result carries the id of its entry and its score; the planner
  looks up its date, kind and reading in its own store, so that nothing stored with the
  service is needed to show the note. A result the planner no longer has is left out. The
  asked entry is never its own result.
- **FR-046**: **Opening a result.** A tap on a result opens the thing: a journal entry on its
  journal page, an event note on its page, an event on its card, a to-do in its period's
  view with the to-do visible (001 FR-050's opening rule). It closes the note.
- **FR-047**: **Index updates.** Changes to the planner's data reach the service in batches,
  never while the person writes (the pen down or paused, 001 FR-046) and never for a
  single stroke. How often is a setting: daily by default, on idle or charging, hourly or
  only when the person asks; an index that holds no documents is due at once (not when the person
  asks only), and a pass the service did not take never counts as done; there is no deadline, and an entry written today may be
  found tomorrow. When the service asks for a resubmission (search 001 FR-022), the planner
  hands over its documents when the device is idle or charging. The reply note says when the
  index was last brought up to date, in its foot, as the date of the newest entry it knows.
- **FR-048**: **Keyword fallback.** The same "Ask" without the service, with an empty index
  or with the service answering nothing gives a reply note that says so in one line and
  offers search of 001 FR-050 over the same text. "Without the service" means that none
  exists: no session bus, no running or startable service, or one that cannot answer a
  question (no model). A service that exits when idle is started by the call: the planner
  gives the start the time the bus allows (25 s) and tries once more before it reports, and
  the reply note shows nothing meanwhile (FR-041). A service that is there and does not
  answer in time, or answers with an error the planner does not know, gives its own line
  ("The search service didn't answer."), never "isn't there". Every failed call is written to
  the planner's standard error with the bus's error name and message.

### Settings

- **FR-050**: The planner's settings (001 FR-053) hold a "Journal" section: paper (FR-004),
  the journal calendar's place (FR-024: "On this device" or an account), the sync interval
  (FR-027), the index interval (FR-047), the reply note's timeout (FR-043e).

## Contracts

| Contract | Owned / consumed | Version | Spec location |
|---|---|---|---|
| Writing regions (journal fields; regions with reading off for drawings later) | consumed | 1, draft | `GlassineOS/handwriting` spec 005 |
| The planner's entries as standard calendar objects; journal entries and event notes (a journal object per entry, the link to its event, the ink beside it) | owned | 1, draft | this spec (FR-021–FR-025a); the exact properties in the README |
| The system semantic search service: a collection, documents, queries | consumed | 1, draft | `GlassineOS/search` spec 001 |
| The system's calendar and contacts store, its sync | consumed | — | `GlassineOS/docs` decision 0017; `GlassineOS/pim` spec 001 |

## Device scope and risk

Device-neutral. No device risk. User data: the person's journal is the most personal data
the planner holds; FR-010 keeps it as soon as it is written, FR-024, FR-026 and FR-029 keep it on
the device unless the person decides otherwise, and a journal entry is never part of a
sample donation by default.

## Acceptance

Host level:

- a recorded pen input for a journal field gives a stored reading; the stored object is a
  calendar journal object with a date, no slot, the reading as its text and the ink beside it;
  an app that knows nothing of ink reads the text;
- changing an entry's time to another time of its day reorders the day's entries by time
  and leaves its ink and reading byte for byte; changing its date moves it to that date's
  list, by its time, and away from the old one; a cancelled picker changes nothing; an event
  note's time can be changed and its date cannot;
- several entries on one date keep their order of beginning; a pen-down after the last
  entry begins a new one; an empty entry is not stored; deleting one leaves the others
  byte for byte;
- an event with three notes: each is a journal object linked to its event; moving the
  event moves them; Delete event and its notes removes them, Delete event, keep notes leaves
  them as journal entries with a plain heading and no link;
- a note on one occurrence of a repeating event shows only on that occurrence and in that
  date's journal;
- week and month views mark dates with entries or notes and with none otherwise; the
  mark doesn't change the stored template or entries; a tap opens that date's page;
- tools shown, tools hidden by timeout, by pen-down and by an outside tap each
  redraw only the area they cover; ink coordinates before and after are identical; the
  header bar is in every journal layout, with the tools shown and hidden;
- pages: a date with entries past the fold has the pages FR-009a describes, no ink line
  or ruling cut at a page's end, every entry on exactly one page (or continued at a line),
  the page marks right and absent for one page; a swipe or a page mark turns the page and
  changes no ink coordinate; a row gained after the pause on a later page shows that page;
  the day's entries list and a result open the page of their entry;
- a finger tap on empty paper opens the row card and no text mode; "Edit" in it opens
  text mode for that row; a tap on an entry opens its card; no tap anywhere on the journal
  page opens text mode except through "Edit" (host test over every target of a laid out
  page);
- a layout change requested while a stroke is in progress is held until the pause; a width
  change rewraps by words, each word's ink unchanged;
- with the journal calendar "On this device", a fake account receives no journal objects
  after any number of sync passes; with an account as its place, objects arrive at the
  interval and none are sent between;
- a fake server that lists journal entries among a calendar's supported components gets
  offered; one that lists only events and to-dos isn't; one that says nothing is tried once
  and, when it refuses, isn't offered and the reason is shown;
- the ink of a journal entry and of an event note passes sync, another app's text change and
  its absence of ink knowledge exactly as the ink of an event does (001 FR-025a), in the same
  recorded cases;
- an event note of an event in calendar A, with the journal calendar B, is stored in B,
  linked to its event, and not in A;
- slot notes show on their date's journal page, set apart; no stroke, strike-through or tap
  on them changes them; the date's list and marks don't count them;
- the sample donation and export flows never contain journal objects unless chosen;
- a finger tap on an entry opens its card and changes nothing stored; the card of an entry
  without a reading has no "Ask"; "Delete entry" removes the entry only after the card's
  confirmation; "Edit" opens text mode for that entry;
- "Ask" with a stand-in service: the question is the asked entry's reading (its last 300
  characters) minus a trailing question mark; the note shows at most 8 results, none of them
  the asked entry, with ids resolved from the planner's store; a result opens the right thing;
- the reply note leaves the page's stored objects and rendered ink byte for byte
  unchanged after each of the ways of FR-043 ends it;
- index updates: no submission while a stroke is in progress or paused; submissions batch at
  the set interval; the planner works with the service absent (FR-048).

Not at host level: how the page feels to write on, the card's and the reply note's look in
portrait and landscape, and the pause before the tools hide; they're judged on a device by the person.

## Out of scope

- Drawing tools, shapes, photos and attachments in the journal (FR-015 only leaves room).
- Templates, widgets and layouts for the journal; prompts, streaks or reminders to write.
- Sharing entries with other people; journal export to files.
- The embedding, the index and the model: the search service (search 001).
- Lock screens, passcodes or encryption of the journal beyond what the system gives the
  person's session.
- Handwriting recognition improvements: the handwriting service (handwriting 005).

## Key entities

- **Journal entry**: a text by hand of one date, begun at a time of day; ink, reading and
  text-mode edits beside it; a standard calendar journal object without slot.
- **Event note**: a journal entry that belongs to one event, linked to it by a standard
  related-to link; shown from the event and in the date's journal.
- **Journal page**: the view of one date; its entries in order begun, paper, the header bar, hidden tools; several pages when it is long.
- **Journal calendar**: the calendar that holds journal objects; its place is on the device or in an account.
- **Reply note**: a transient, non-ink, non-stored note of results laid on the page beside an entry.
- **Planner collection**: the planner's documents in the search service (FR-044).

## Edge cases

- **A page turn while a stroke is in progress**: the pen being down turns no page and a swipe
  of a finger does not begin one; a page the pause gained a row for is shown after the pause.
- **A date whose last entry ends exactly at a fold**: the open paper is the first row of the
  next page; the page marks then read one more page.
- **Opening a day with nothing in it**: an empty first line, no notice (FR-005); nothing is
  stored until something is written (FR-008).
- **Writing past midnight**: an entry belongs to the date of its page, not to the date it
  was written on; the page's date doesn't change while the person is on it.
- **A finger tap on an entry while the pen is writing**: the pen being down is no tap; the
  card opens after the pause, and Ask uses the paused reading (001 FR-046).
- **An entry that is only a drawing or a list of words**: with no reading its card has no
  "Ask" (FR-039); with a very short reading it still asks and may give weak answers, which
  the note doesn't hide: it shows the score order only.
- **The reply note over later entries**: it may cover them while it is there; a tap on it
  is a tap on the note, so the covered ink can't be changed by mistake; when it is gone
  they are as they were.
- **The event of a note is deleted elsewhere (another app)**: the note remains as a journal
  entry of its date with its last known heading; no loss.
- **The journal calendar is turned off or hidden (002 FR-004)**: entries in it aren't shown
  or counted in the date marks or submitted; they are not deleted.
- **Journal entries of different languages** in one date: nothing in the page depends on it;
  the search service deals with it (search 001).
- **A large journal** (years of daily entries): a page of a date loads only that date's
  entries; marks (FR-013) and lists are computed from the store without reading the ink.
- **An account whose server stops accepting journal entries after the place was chosen**:
  the entries stay on the device with a plain reason, nothing is lost, and the next sync
  tries again.
- **A write while a sync pass runs**: writing is never blocked; the entry goes in the next
  pass.

## Assumptions

- The system's store keeps journal objects, their links (related-to) and every standard and
  `X-` property (pim 001 FR-005), and can hold a calendar that is never synced.
- The search service's model is multilingual, English and German at least, chosen by measured
  retrieval quality (search 001 FR-020).
- The search service (search 001) is available on the images that have the planner but the
  planner works without it (FR-048).
- Writing regions let a stored region be handed back with its strokes and its value
  (handwriting 005, as in 001's assumptions).
- One person, one planner: the journal is the person's, in the person's own session.
- Users who want the journal on several devices pick an account as the journal calendar's place.

## Open questions

- **Reply note amount** (FR-041): at most 8 results, then More.

## Success criteria

- **SC-001**: A person can start writing a journal entry from the planner's day view in two
  taps (the journal mark or navigation, then the pen) and nothing is on the page but paper.
- **SC-002**: Writing in the journal never differs in behaviour from writing a note in the
  day view (host test of the same recorded input through both).
- **SC-003**: A day with any number of entries and event notes opens its journal page in
  one refresh and shows them in order of beginning.
- **SC-004**: With the journal calendar on the device, no journal object ever reaches a calendar
  account (host test over every sync pass of a fake account).
- **SC-005**: The reply note appears within 3 seconds of Ask on the slowest supported
  device with an up-to-date index, and leaves the stored page unchanged after every way
  of ending it (host test).
- **SC-006**: Index updates never run while the person writes (host test of the batching
  rule).
- **SC-007**: Every entry of the journal can be reached from its date's page and from the
  calendar's marks within two taps, however long the day is.
- **SC-008**: No finger tap on the journal page opens the keyboard except through the
  "Edit" of a card (host test).

## Design boards

Needed in GlassineOS/ui `designs/planner` before implementation: the journal page with the header
bar always shown, with and without the tools, in portrait and landscape; a long date as pages
(its first page, a later page, the page marks); the row card of a tap on empty paper; a date with three entries and an event note
with its heading; the day's events in the margin; the event card with its notes and "Add
note"; the delete card with the notes choice; the week and month marks; an entry's card with its time and date as buttons, the time picker, the date picker and the entry
after a move, and its delete confirmation; the reply note with results, with one result, with More, empty and
with the service missing; the "Journal" section of
the planner's settings with the place choice (on this device, accounts offered or refused
with the reason) and its interval sheet; the journal page with a slot note above the entries.
