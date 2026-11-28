/* SPDX-License-Identifier: GPL-2.0-or-later
 * Outside entries for the tests and renders (spec 002): calendar objects the planner didn't
 * write, in the shapes other calendar apps write them (made up here, not recordings): a GNOME
 * Calendar (Evolution Data Server) event with a time zone, a repeat rule, an exception date and
 * two reminders; a CalDAV server's to-do with a due date and a priority; a phone's journal entry;
 * a holiday calendar's all-day event. Every name and address is made up. */
#ifndef PL_OUTSIDE_H
#define PL_OUTSIDE_H

/* the outside entries on the sample's Thursday 11 March: "team call" 10:00-11:00 and the
 * all-day "Spring holiday" (board sync.outside) */
#define OUTSIDE_DAY11 \
	"BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//Example//Phone Calendar//EN\r\n" \
	"BEGIN:VEVENT\r\nUID:6f1c2b9e-4d0a-4c55-9a1e-2b7d1e0f3a44@phone.example.org\r\n" \
	"DTSTAMP:20270301T080000Z\r\nDTSTART:20270311T100000\r\nDTEND:20270311T110000\r\n" \
	"SUMMARY:team call\r\nSEQUENCE:0\r\nEND:VEVENT\r\n" \
	"BEGIN:VEVENT\r\nUID:holiday-2027-03-11@holidays.example.org\r\nDTSTAMP:20270101T000000Z\r\n" \
	"DTSTART;VALUE=DATE:20270311\r\nDTEND;VALUE=DATE:20270312\r\nSUMMARY:Spring holiday\r\n" \
	"TRANSP:TRANSPARENT\r\nCLASS:PUBLIC\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n"

/* a set of entries made elsewhere, with what the planner doesn't show */
#define OUTSIDE_SET \
	"BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//Example//Calendar Server//EN\r\n" \
	"BEGIN:VTIMEZONE\r\nTZID:Europe/Berlin\r\nBEGIN:STANDARD\r\nDTSTART:19701025T030000\r\n" \
	"RRULE:FREQ=YEARLY;BYMONTH=10;BYDAY=-1SU\r\nTZOFFSETFROM:+0200\r\nTZOFFSETTO:+0100\r\nTZNAME:CET\r\n" \
	"END:STANDARD\r\nBEGIN:DAYLIGHT\r\nDTSTART:19700329T020000\r\nRRULE:FREQ=YEARLY;BYMONTH=3;BYDAY=-1SU\r\n" \
	"TZOFFSETFROM:+0100\r\nTZOFFSETTO:+0200\r\nTZNAME:CEST\r\nEND:DAYLIGHT\r\nEND:VTIMEZONE\r\n" \
	"BEGIN:VEVENT\r\n" \
	"UID:040000008200E00074C5B7101A82E00800000000A0C3F1E2D4B5C6D7E8F90A1B2C3D4E5F60718293A4B5C6D7E8F90A1B2C3D4E5F6071829@calendar.example.org\r\n" \
	"DTSTAMP:20270301T090000Z\r\nCREATED:20270301T090000Z\r\nLAST-MODIFIED:20270302T101500Z\r\n" \
	"DTSTART;TZID=Europe/Berlin:20270311T090000\r\nDTEND;TZID=Europe/Berlin:20270311T100000\r\n" \
	"RRULE:FREQ=WEEKLY;BYDAY=TH,FR;COUNT=10\r\nEXDATE;TZID=Europe/Berlin:20270318T090000\r\n" \
	"SUMMARY;LANGUAGE=en:weekly review\r\nLOCATION:Room 3\\, second floor\r\n" \
	"DESCRIPTION:Agenda: numbers\\, then plans.\\nBring the slides.\r\n" \
	"ORGANIZER;CN=Sam Example:mailto:sam@example.org\r\n" \
	"ATTENDEE;CN=Alex Example;PARTSTAT=ACCEPTED;ROLE=REQ-PARTICIPANT:mailto:alex@example.org\r\n" \
	"URL:https://meet.example.org/review\r\nATTACH;FMTTYPE=application/pdf:https://files.example.org/slides.pdf\r\n" \
	"CATEGORIES:Work,Review\r\nSTATUS:CONFIRMED\r\nTRANSP:OPAQUE\r\nSEQUENCE:3\r\n" \
	"X-EVOLUTION-CALDAV-ETAG:\"abc123\"\r\nX-MOZ-GENERATION:4\r\n" \
	"BEGIN:VALARM\r\nACTION:DISPLAY\r\nDESCRIPTION:Reminder\r\nTRIGGER;RELATED=START:-PT15M\r\n" \
	"X-EVOLUTION-ALARM-UID:a1\r\nEND:VALARM\r\n" \
	"BEGIN:VALARM\r\nACTION:AUDIO\r\nTRIGGER:-P1D\r\nEND:VALARM\r\n" \
	"END:VEVENT\r\n" \
	"BEGIN:VTODO\r\nUID:todo-77@calendar.example.org\r\nDTSTAMP:20270301T090000Z\r\n" \
	"DUE;VALUE=DATE:20270312\r\nSUMMARY:send the invoice\r\nDESCRIPTION:to the landlord\r\n" \
	"PRIORITY:1\r\nPERCENT-COMPLETE:40\r\nSTATUS:IN-PROCESS\r\nEND:VTODO\r\n" \
	"BEGIN:VJOURNAL\r\nUID:journal-5@phone.example.org\r\nDTSTAMP:20270311T200000Z\r\n" \
	"DTSTART;VALUE=DATE:20270311\r\nSUMMARY:evening\r\nDESCRIPTION:long walk by the river\r\n" \
	"END:VJOURNAL\r\n" \
	"END:VCALENDAR\r\n"

#endif
