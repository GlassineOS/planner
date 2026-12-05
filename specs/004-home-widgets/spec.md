# Feature Specification: The planner's widgets on Home

**Feature Branch**: `spec-004-home-widgets`
**Status**: Draft
**Input**: "Four widgets of the planner on the Home screen: Today, This week, To-dos and
Month. They show what the person has planned, the entries written with the pen in the
person's own hand, and a tap opens the planner right there."
**Builds on**: [001 the planner](../001-planner/spec.md) (entries, handwriting fields, widgets that
truncate or compress, the opening rule of a search result, FR-050); [002 synced
calendars](../002-synced-calendars/spec.md) (entries from outside, hidden calendars);
[003 journal and event notes](../003-journal-and-event-notes/spec.md) (journal entries);
GlassineOS/home spec 001 (widgets that are modules, FR-060 to FR-068; "home 001" below);
GlassineOS/shell spec 001 (an app opened with a file, FR-046, FR-047, FR-049); GlassineOS/docs decision 0019 (apps
are started as their app id).

## Context

Home is the screen the person sees first. A planner that shows nothing there asks the person
to open it just to learn what is on today. Home already has widgets that need more than its
script widgets can draw (home 001 FR-060): they are installed with the package that provides
them. The planner provides four, installed with it, so they exist only where the planner
does. They draw the planner's own data in the planner's own way (they are the planner's mini month, week overview, to-do list and day agenda, 001 FR-040, made for Home): ink where the person wrote
with the pen, text where an entry came typed or from a synced calendar, both where an entry has both.

The design boards are `home2.widget.today`, `home2.widget.week`, `home2.widget.todo` and
`home2.widget.month` in GlassineOS/ui `designs/shell`. Where this spec and a board's sample
data differ, this spec and the board's description decide; the sample data only illustrates.

Terms used below:

- **Widget**: one of the four, as a card on a Home page. Home draws the card's frame, its name and
  its place; the planner's widget draws what is inside.
- **Row**: one line of a widget that shows one entry: an event's row is 34 px high, a to-do's
  row 48 px (design pixels, as everywhere in the planner).
- **Entry's look**: its ink when the person wrote it with the pen, its text when it came typed or
  from outside, both when it has both (FR-007).
- **The planner's data**: what the planner holds, as 001 FR-020 and 002 FR-001 say, whether it
  is in the planner's own file or in the person's store.

## User scenarios

### Scenario 1 – What is on today (Priority: P1)

**Given** a day with an all-day entry, three events and three to-dos, **When** Home is shown,
**Then** the Today widget lists the all-day entry first, the events in time order, then the
to-dos, each as a row, the events and the all-day entry with their time at the left, the
to-dos with a box that is ticked when done. **When** the person taps a row, **Then** the planner
opens on that entry.

### Scenario 2 – A small card (Priority: P1)

**Given** the same day and a card that has room for four rows, **When** Home draws it, **Then**
it shows what fits and "+n more" for the rest, dropping done to-dos first, then the oldest open
to-dos, then events from the end; no row is shrunk and no ink is scaled to fit.

### Scenario 3 – The week at a glance (Priority: P1)

**Given** a week with entries on several days, **When** Home shows This week, **Then** it shows the
seven days, today marked at the edge, every day with its entries in short: one line each when the
card is at its smallest, two when it is taller, and "+n" for what doesn't fit. A tap on a day opens
the planner on that day.

### Scenario 4 – What is left to do (Priority: P1)

**Given** open and done to-dos on the week's list, **When** Home shows To-dos, **Then** each is a
48 px row with a box showing open or done, and a tap on a row opens the planner at that
to-do. When the person has chosen another period in the widget's settings, the list is that period's.

### Scenario 5 – The month (Priority: P2)

**Given** a month with entries on some days, **When** Home shows Month, **Then** it shows its days in
rows of seven, a dot under each day that has an entry, today ringed, and the whole grid scales
down to the card. A tap on a day opens the planner on that day.

### Scenario 6 – Nothing there (Priority: P2)

**Given** a day, week or period with nothing in it, **When** Home shows a widget, **Then** the widget says
so in one line and where a tap goes (for example "Nothing planned today", "Tap to open the day in the
planner"), and Month shows its days with no dots.

### Scenario 7 – A change shows on Home (Priority: P2)

**Given** Home on screen, **When** the person has written an entry in the planner or a calendar sync
has brought one, **Then** the widgets that show that entry show it without the person doing
anything on Home, in the one refresh Home makes for any change.

### Scenario 8 – In the person's voice (Priority: P3)

**Given** any of the three voices, **When** Home shows the widgets, **Then** they are drawn in that
voice (type, rules, the box's shape, the ring of today), and the person's ink is in the pen's colour
of the planner in every voice.

## Requirements

### The widgets

- **FR-001**: The planner provides four widgets for Home: **Today**, **This week**, **To-dos** and
  **Month**, installed with the planner and removed with it. Each is named, described and
  sized in a manifest Home reads without running the planner's code (home 001 FR-062). None
  of them can be added more than once, except To-dos, which can (each with its own period).
- **FR-002**: A widget only reads. Nothing the person does on Home creates, changes or
  deletes an entry, a calendar or a setting of the planner, and no widget starts the planner by
  itself. **Ticking a to-do from Home is not part of this spec**: the box shows the state and nothing
  more.
- **FR-003**: What a widget shows is the planner's data as the planner shows it: the calendars the
  person has shown (002 FR-004, a calendar hidden in the planner stays hidden), each entry's
  title as its field holds it (the person's ink and text edits, 001 FR-014), repeating
  events as the occurrences they are on that day (002 FR-030), events in the device's time zone
  (002 FR-040). A widget draws no entry's page, no note, no journal text and no template.
- **FR-004**: Each widget's header carries, beside the name Home draws, a short tag at the right: Today
  the date ("Thu 11 March"), This week its number ("week 10"), To-dos its period ("this week",
  "today", "this month"), Month its name ("March").
- **FR-005**: A widget has a smallest size and a preferred width as the boards give them
  (Today 210 wide, rows of its content high, at least two rows and the "+n more" line; This week 262 wide
  and seven rows of 30; To-dos 220 wide, at least two rows of 48 and the "+n more" line; Month 190 wide, the
  weekday row and six rows of 24; preferred widths 340, 430, 330 and 270). What a card is taller than its smallest is
  used by its content: Today and To-dos grow towards showing every row, This week towards two lines
  a day (seven rows of 56), Month towards rows of 40. Home never gives a card less than its
  smallest (home 001 FR-062, FR-066).

### Today

- **FR-006**: Today shows the planner's day for today: first the day's all-day entries, then the
  timed events by their start time (the repeating ones as their occurrence), then the to-dos of the day
  in their order. Entries of other kinds (notes, priorities, habits, the journal) are not shown. An
  event row shows its start time (or "all day") at the left and its title; a to-do's row
  starts with its box (FR-009).
- **FR-007**: **An entry's look.** The title is drawn as the planner draws it in a row: the person's
  ink at the size written, never scaled up (001 FR-048) and, in a row too small for it, scaled down to the
  row's line as the planner's own week overview does (001 FR-040); the text of an entry from outside typed
  in the voice's face or in another hand as the person chose (002 FR-016); an entry that has both
  (outside text beside ink) with both. An entry with text and no ink (typed, or kept only as a reading) shows its text. A title that is
  longer than the row ends in the planner's fade, never in a second line.
- **FR-008**: **Truncation.** When the rows are taller than the card allows, rows give way in this
  order: done to-dos (the oldest first), then open to-dos (the oldest first), then events from the end of
  the day; "+n more" at the foot says how many gave way. Nothing is shrunk to fit, and with "+n more" shown
  the rows above it are those that fit with its line. The all-day entry is the last of the
  events to go.
- **FR-009**: A to-do's box is the planner's tick of the voice (rounded, square or round) and shows done
  with a check; done to-dos are struck through in ink and drawn as the planner draws them.
- **FR-010**: With nothing to show Today says "Nothing planned today" and, under it, "Tap to open the
  day in the planner". A tap anywhere on it opens the planner on today.
- **FR-011**: A tap on a row opens the planner on that entry (FR-030); a tap on "+n more", on
  the card's empty part or on the header opens it on today.

### This week

- **FR-012**: This week shows the seven days of the week of today, in the planner's week order, each
  as a row with its weekday and date at the left, today marked by a bar at the left edge and the
  voice's highlight.
- **FR-013**: A day's entries are its all-day entries first, then its timed events by start time, each
  as a short line with its time (or "all day") and its title in its look (FR-007). Only events and all-day
  entries are listed; to-dos and other kinds are not.
- **FR-014**: The widget truncates by rows. Each day's row is as high as the card allows for seven, from 30 up to
  58 px; at a row height of 46 px or more a day has two lines for entries, below that one. A day with more
  entries than it has lines shows its first entries and "+n" for the others (the lines it shows are
  those first in the order of FR-013).
- **FR-015**: A day without entries shows its weekday and date and nothing else; a week without any
  shows the seven days so, with no notice.
- **FR-016**: A tap on a day's row opens the planner on that day (FR-030); on the header, on the
  current week.

### To-dos

- **FR-017**: To-dos shows the to-dos on one period's list, as the planner's to-do list of that period would (001
  FR-040, FR-041: those whose period is exactly it): by default the week of today. The period is the widget's
  setting (today, this week, this month), chosen in the widget's settings sheet on Home, and is part of the
  card; it changes the tag (FR-004) and the empty message (FR-020).
- **FR-018**: Each to-do is a 48 px row: the box (FR-009) at the left, and the title in its look
  (FR-007). Rows follow the planner's order of the list.
- **FR-019**: **Truncation**: as FR-008, without events: done to-dos give way first (oldest first), then
  open ones (oldest first), "+n more" at the foot. Nothing is shrunk.
- **FR-020**: With nothing to show it says "Nothing to do this week" (or "today", "this month") and under it
  "Tap to open the week in the planner" (the period's name likewise). A tap opens the planner on that
  period.
- **FR-021**: A tap on a row opens the planner on that to-do (FR-030); elsewhere on the card, on the
  period.
- **FR-022**: To-dos from outside calendars are listed with their calendar's own order and done state (002
  FR-010); a read-only calendar's to-dos are listed as any other, ticking being no part of the widget (FR-002).

### Month

- **FR-023**: Month shows the month of today as a grid: a header row of the seven weekdays (two letters), and
  the month's days in rows of seven in the planner's week order, the first day under its weekday, the
  days around it empty. Today's number is ringed and bold.
- **FR-024**: A **dot** is drawn under a day on which something is entered for it: an event on that day (an
  occurrence of a repeating one, a multi-day event on each of its days), a to-do, note or priority on that day's own
  list, or a journal entry of that date. What is entered on a week's or month's own list marks no
  day. The dot is the same in every voice. Month draws no ink and no text of entries.
- **FR-025**: Month **compresses**: its grid scales down to the card (rows from 24 px to 40 px high, the
  numbers keeping their size) instead of leaving out days. It never shows less than a whole month.
- **FR-026**: With nothing in the month the grid shows no dots and no notice. A tap on a day (the whole cell,
  of at least the system's minimum tap size when the card allows, else the cell) opens the planner on that day
  (FR-030); on the header, on the month.

### Opening the planner

- **FR-030**: A tap answers with an action Home carries out: the planner, started or brought forward as
  the system starts any app (as its app id, GlassineOS/docs decision 0019), with the place to open as the
  one file the system hands an app (shell 001 FR-046, FR-047). The planner then shows **a day** (its day
  view), **a period** (its week or month view), or **an entry**, by the opening rule
  of a search result (001 FR-050): an event's card on its day, a to-do on its period's view with the to-do
  shown, a journal entry on its date's page. An entry that no longer exists, or that is one
  occurrence of a repeating event, opens its day instead.
- **FR-031**: The planner runs once. When it is open already, a second start hands the place to the
  running planner and ends; the running planner shows it, no second window (shell 001 FR-049). When it is not,
  it starts at that place instead of at today. A place that can't be read (no file, nothing in it, a date
  that is no date) is ignored: the planner opens as it always does.
- **FR-032**: The place is a small request kept for the planner alone: only the person's own session can write
  to it, the planner never follows a path in it, and it never decides anything but what the planner shows
  first; the planner opens nothing from it that the person could not open by hand.

### Staying current

- **FR-040**: The widgets follow the planner's data. When it changes (the person wrote, an entry came from a calendar
  sync, another instance saved), the widgets that show the change redraw, at most once a second
  (home 001 FR-065), only the cards concerned, in the one partial refresh Home makes for any change. A
  change that shows in no widget redraws nothing that is visible.
- **FR-041**: A widget reads the planner's data without the planner running, and never waits for it: with the
  planner closed, Home still shows the data as last kept. In the person's store the data is as the planner last
  kept in its cache; a change the person made in the planner is shown within a minute of the planner having
  kept it.
- **FR-042**: When Home appears, the widgets are brought up to date (home 001 FR-065). At midnight the day
  rolls over: Today, This week, To-dos and Month show the new day, week or month at the latest a quarter of an hour
  later, even if no data changed.
- **FR-043**: A widget costs Home no work while nothing changes: it reads nothing, and draws nothing new, between
  a change and the next wake.

### Drawing

- **FR-050**: The widgets use the planner's own drawing for what the planner draws, not a copy: its ink
  (the pen colour, the width of the stroke by pressure, the person's neatening and Autograph choices, 001
  FR-011), its words from outside, its tick, its fade, its "+n more", its rules and its type in each voice
  (001 FR-060). A change to how the planner draws a row changes the widget's.
- **FR-051**: The widgets' type follows the system's text size and the output's density as every
  Home widget does; the sizes in FR-005 are in design pixels at the system's default.
- **FR-052**: In Arrange Home draws the widgets dimmed and no area answers a tap (home 001 FR-063).
- **FR-053**: Every area that answers a tap is reachable with the keyboard in reading order, with the focus
  ring Home gives it, and is at least the system's minimum tap size where the card allows (home 001 FR-041).

### Installation

- **FR-060**: The widgets are installed where Home loads its system widgets (home 001 FR-061): owned by the
  system's administrator and not writable by anyone else; never into the person's folder. A Home that
  refuses one names the reason in its gallery and the planner is unaffected.
- **FR-061**: Without Home, the planner is unchanged; with Home but an older planner, nothing of
  the widgets is there. The widgets list their data's files for Home to watch (home 001 FR-065) and
  need nothing from the planner's running session: no bus, no connection to the store.

## Contracts

| Contract | Owned / consumed | Version | Spec location |
|---|---|---|---|
| Widget modules: manifest, draw, tap, wake, files | consumed | 1.1 | `GlassineOS/home` spec 001 FR-060 to FR-068, `docs/modules.md` |
| An app opened at a place: the one file argument, the app's single window | consumed | — | `GlassineOS/shell` spec 001 FR-046, FR-047, FR-049; `GlassineOS/docs` decision 0019 |
| The planner's data as a client reads it (calendar objects, the cache of the person's store) | consumed (owned by 001, 002) | — | 001 FR-020, 002 FR-001 |
| The place to open (day, period, entry) | owned | 1 | this spec FR-030 to FR-032 |

## Device scope and risk

Device-neutral. No device risk. The widgets run inside Home's process as trusted code of the system
(home 001 FR-066); they read the person's planner data (their titles and ink are the person's most personal
words on a screen others may see), which is why Home's lock screen behaviour decides who sees them, not
this spec, and why the widgets read and never write (FR-002).

## Acceptance

Host level:

- each widget is drawn offscreen at the boards' sizes in each of the three voices, with the data
  of a board's description: in the hand (ink), text only, empty, and the **later** state of To-dos has no
  working control; the pictures show the rows, the tag, "+n more", the ring of today and the dots as the board
  does (compared by eye with the board, and the measures by test: row heights 34 and 48, the "+n more"
  line, week rows between 30 and 58, grid rows between 24 and 40);
- truncation: for every card height from the smallest up, the rows shown are those of FR-008, the count in
  "+n more" is the number left out, done to-dos are the first to go, then the oldest open, then events from the
  end, and the rows plus the line fit the body (no overflow, no half row);
- the week gives one line a day at its smallest height and two from 46 px, with "+n" counting the rest;
- the month's dots are those of FR-024, in a month of the hidden calendar's entries only none, and its grid fits
  the body at every height from the smallest up;
- an empty day, week, period and month show the empty messages and the dotless grid;
- every tap area answers with the action that opens the planner at the right day, period or entry,
  and a request written for a place is read by the planner as that place (day, period, entry, an entry
  gone, an occurrence, a corrupt request);
- a change of the planner's data wakes the widget and changes what it draws, in the planner's own file and
  in the store's cache; the same data twice draws the same picture; a widget that is woken without a change
  draws the same pixels;
- a second start of the planner while one runs hands over the place and ends.

## Out of scope

- Ticking, writing or deleting from Home; widgets that take the pen; a pager inside a widget.
- Widgets for notes, priorities, habits and the journal (the boards have none).
- A widget for a person's other calendar apps; widgets on the lock screen.
- Sharing the widgets' data with other apps; widgets for devices without Home.
- Changing how Home arranges or draws a card's frame: home 001.

## Key entities

- **Widget**: a card on a Home page, one of Today, This week, To-dos, Month.
- **Row**: one entry's line in a widget: a timed event, an all-day entry or a to-do.
- **Place**: where the planner opens: a day, a period or an entry.
- **Snapshot**: what a widget has read of the planner's data, replaced whole when the data changes.

## Edge cases

- **The planner has never been started**: no data folder; every widget is empty.
- **A calendar is hidden in the planner**: its entries are not shown or counted, in any widget (FR-003).
- **An entry with a long ink title**: it is fitted to the row's height and ends in the fade at the card's
  edge; the neighbouring row is never overlapped.
- **A day with more all-day entries than rows**: they are the last to give way (FR-008); with one row left
  the first goes with "+n more".
- **A multi-day event**: it is an all-day entry on each of its days (This week, Month, Today).
- **The week of today spans two months**: This week shows the seven dates; Month shows the month of today.
- **A to-do of the planner's file with no title**: its row is its box and an empty line.
- **Two widgets of To-dos with different periods**: each has its own, in its own card.
- **The text size is raised**: rows grow with the type (home 001 FR-041); the smallest sizes are the card's
  and Home says when a page can't give them.
- **The system's clock or zone changes**: the day rolls at the next wake (FR-042); a new zone redraws as the
  planner's own agenda does (002 FR-040).
- **The request is old**: a request for an entry that is gone opens its day; a request for a day long past opens
  that day.
- **Home and the planner started together at login**: the widgets show what is kept; a planner that has
  not yet kept its data shows nothing until it has, then updates (FR-040).

## Assumptions

- Home delivers the card's size, voice, wakes and taps to the module as home 001 describes, in the
  one thread of Home; a module may keep what it has read between calls.
- The planner's data are readable by the person's own session in the places the planner keeps them (001 FR-020,
  002 FR-001, pim 001); the widgets read, never write.
- The shell starts an app opened with a file as its desktop entry says (shell 001 FR-046), by app id.
- One person, one planner on the device.

## Open questions

- None.

## Success criteria

- **SC-001**: A person sees today's entries, in their own hand, on Home without opening the planner, and
  reaches any of them in one tap.
- **SC-002**: For any card size from the smallest up, no widget draws a half row, a clipped number or an
  overlap (host test over heights).
- **SC-003**: A change to the planner's data shows on the widgets within a second of Home's wake and
  costs one partial refresh of the cards that changed (host test of the wake and the drawing).
- **SC-004**: Removing the planner removes the widgets; Home's other widgets are untouched.

## Design boards

The boards are in GlassineOS/ui `designs/shell`: `home2.widget.today`, `home2.widget.week`,
`home2.widget.todo`, `home2.widget.month`, with the page and Arrange boards of Home that place them
(`home2.page`, `home2.arrange`, `home2.add`). No further boards are needed.
